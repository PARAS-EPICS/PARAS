// SPDX-License-Identifier: GPL-2.0
/**
 * @file parasdma.c
 * @brief parasdma - DMA + interrupt source for the PARAS tutorial (part 2).
 *
 * A ring of frame buffers that user space maps with mmap(). Every period_ms
 * a timer starts a "DMA transfer": the DMA engine (here a work item standing
 * in for the hardware) writes one test image into the next free slot and
 * raises the "DMA complete" interrupt. The interrupt handler only does what
 * a real one does: acknowledge, post a descriptor, wake the reader, return.
 *
 *   insmod parasdma.ko                         640x480, 8 slots, 10 frames/s
 *   insmod parasdma.ko period_ms=20 nslots=4   50 frames/s, smaller ring
 *   insmod parasdma.ko width=1024 height=1024
 *   insmod parasdma.ko bpp=1                   8-bit pixels (for 8-bit viewers)
 *
 * On real hardware the work item disappears: the DMA controller fills the
 * slot (allocated with dma_alloc_coherent() or mapped with the DMA API) and
 * its interrupt line calls parasdma_complete().
 */
#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/mm.h>
#include <linux/vmalloc.h>
#include <linux/hrtimer.h>
#include <linux/ktime.h>
#include <linux/workqueue.h>
#include <linux/poll.h>
#include <linux/wait.h>
#include <linux/spinlock.h>
#include <linux/uaccess.h>
#include <linux/version.h>

#include "parasdma.h"

static unsigned int width = 640;
module_param(width, uint, 0444);
MODULE_PARM_DESC(width, "image width in pixels (default 640)");
static unsigned int height = 480;
module_param(height, uint, 0444);
MODULE_PARM_DESC(height, "image height in pixels (default 480)");
static unsigned int nslots = 8;
module_param(nslots, uint, 0444);
MODULE_PARM_DESC(nslots, "frame buffers in the ring, 2..64 (default 8)");
static unsigned int bpp = 2;
module_param(bpp, uint, 0444);
MODULE_PARM_DESC(bpp, "bytes per pixel: 2 = uint16 (default), 1 = uint8");
static unsigned int period_ms = 100;
module_param(period_ms, uint, 0444);
MODULE_PARM_DESC(period_ms, "time between frames in ms (default 100)");

#define PARASDMA_MAX_SLOTS 64

/** @brief The state of a ring slot (see the ring description). */
enum slot_state { SLOT_FREE, SLOT_FILLING, SLOT_QUEUED, SLOT_USER };

/**
 * @brief A ring of nslots frame buffers ("slots"). Each slot is in one state:
 * FREE     the engine may fill it
 * FILLING  the engine (the "DMA") is writing a frame into it
 * QUEUED   complete, waiting in the queue for the reader
 * USER     the reader holds it (mapped with mmap) until it releases it
 * Zero-copy: the reader looks at the frame where the DMA put it, through
 * mmap(), instead of having it copied with read().
 */
static struct {
	spinlock_t lock;                     /* protects everything below      */
	wait_queue_head_t readers;
	u8 *ring;                            /* nslots * slot_size, vmalloc_user */
	size_t slot_size;
	u32 image_bytes;
	enum slot_state state[PARASDMA_MAX_SLOTS];
	unsigned int next;                   /* where the engine looks first   */
	struct parasdma_frame queue[PARASDMA_MAX_SLOTS];  /* completed frames  */
	unsigned int q_head, q_count;
	u64 frame;
	u64 overruns;
	bool opened;

	struct hrtimer timer;
	ktime_t period;
	struct workqueue_struct *wq;
	struct work_struct dma_work;
} pd;

/**
 * @brief "DMA complete" interrupt handler: acknowledge, post, wake, return.
 *
 * Called with the slot already filled; must not sleep.
 */
static void parasdma_complete(unsigned int slot, u64 frame)
{
	struct parasdma_frame *d;
	unsigned long flags;

	spin_lock_irqsave(&pd.lock, flags);
	if (pd.opened && pd.state[slot] == SLOT_FILLING) {
		pd.state[slot] = SLOT_QUEUED;
		d = &pd.queue[(pd.q_head + pd.q_count) % nslots];
		d->frame = frame;
		d->timestamp_ns = ktime_get_real_ns();
		d->overruns = pd.overruns;
		d->slot = slot;
		d->bytes = pd.image_bytes;
		pd.q_count++;
	} else {
		pd.state[slot] = SLOT_FREE;     /* reader closed meanwhile */
	}
	spin_unlock_irqrestore(&pd.lock, flags);

	wake_up_interruptible(&pd.readers);
}

/* The DMA transfer: write one test image into the slot. */
/**
 * @brief The first pixels carry the frame number, so a test can check that the
 *        image it reads is the frame the descriptor names.
 */
static void parasdma_fill(unsigned int slot, u64 frame)
{
	u16 *p = (u16 *)(pd.ring + (size_t)slot * pd.slot_size);
	u8 *b = pd.ring + (size_t)slot * pd.slot_size;
	u32 x, y;

	if (bpp == 1) {
		for (y = 0; y < height; y++)
			for (x = 0; x < width; x++)
				b[y * width + x] = parasdma_pixel8(x, y, frame);
		b[0] = (u8)(frame & 0xFF);
		b[1] = (u8)((frame >> 8) & 0xFF);
		b[2] = (u8)((frame >> 16) & 0xFF);
		b[3] = (u8)((frame >> 24) & 0xFF);
		return;
	}
	for (y = 0; y < height; y++)
		for (x = 0; x < width; x++)
			p[y * width + x] = cpu_to_le16(parasdma_pixel(x, y, frame));
	p[0] = cpu_to_le16((u16)(frame & 0xFFFF));
	if (width * height > 1)
		p[1] = cpu_to_le16((u16)((frame >> 16) & 0xFFFF));
}

/* The DMA engine: pick a free slot, transfer, raise the completion interrupt. */
/**
 * @brief A work item (it runs in a kernel thread and may take time) plays the
 *        DMA engine: find a free slot, fill it, then call the completion
 *        "interrupt".
 *
 * If no slot is free the reader is too slow: the frame is dropped and counted
 * as an overrun, as real hardware would.
 */
static void parasdma_engine(struct work_struct *work)
{
	unsigned long flags;
	unsigned int i, slot = PARASDMA_MAX_SLOTS;
	u64 frame;

	spin_lock_irqsave(&pd.lock, flags);
	frame = ++pd.frame;
	if (pd.opened) {
		for (i = 0; i < nslots; i++) {
			unsigned int s = (pd.next + i) % nslots;

			if (pd.state[s] == SLOT_FREE) {
				slot = s;
				break;
			}
		}
		if (slot == PARASDMA_MAX_SLOTS)
			pd.overruns++;           /* ring full: this frame is lost */
		else {
			pd.state[slot] = SLOT_FILLING;
			pd.next = (slot + 1) % nslots;
		}
	}
	spin_unlock_irqrestore(&pd.lock, flags);

	if (slot == PARASDMA_MAX_SLOTS)
		return;
	parasdma_fill(slot, frame);
	parasdma_complete(slot, frame);
}

/**
 * @brief The frame clock (a camera's frame trigger): every period_ms, start one
 *        transfer.
 *
 * If the previous one has not finished, that frame is lost.
 */
static enum hrtimer_restart parasdma_timer(struct hrtimer *timer)
{
	unsigned long flags;

	if (!queue_work(pd.wq, &pd.dma_work)) {
		/* Previous transfer still running: the DMA engine is busy. */
		spin_lock_irqsave(&pd.lock, flags);
		pd.frame++;
		if (pd.opened)
			pd.overruns++;
		spin_unlock_irqrestore(&pd.lock, flags);
	}
	hrtimer_forward_now(timer, pd.period);
	return HRTIMER_RESTART;
}

/** @brief True when a frame is queued for the reader. */
static bool parasdma_has_frame(void)
{
	unsigned long flags;
	bool ready;

	spin_lock_irqsave(&pd.lock, flags);
	ready = pd.q_count != 0;
	spin_unlock_irqrestore(&pd.lock, flags);
	return ready;
}

/**
 * @brief open(): one reader at a time; the ring starts empty.
 *
 * @return 0, or -EBUSY when already open
 */
static int parasdma_open(struct inode *inode, struct file *file)
{
	unsigned long flags;
	unsigned int i;
	int ret = 0;

	spin_lock_irqsave(&pd.lock, flags);
	if (pd.opened) {
		ret = -EBUSY;
	} else {
		pd.opened = true;
		pd.overruns = 0;
		pd.q_head = pd.q_count = 0;
		for (i = 0; i < nslots; i++)
			if (pd.state[i] != SLOT_FILLING)
				pd.state[i] = SLOT_FREE;
	}
	spin_unlock_irqrestore(&pd.lock, flags);
	return ret;
}

/**
 * @brief release(): the reader is gone; every slot not being filled becomes
 *        free.
 */
static int parasdma_release(struct inode *inode, struct file *file)
{
	unsigned long flags;
	unsigned int i;

	spin_lock_irqsave(&pd.lock, flags);
	pd.opened = false;
	pd.q_head = pd.q_count = 0;
	for (i = 0; i < nslots; i++)
		if (pd.state[i] != SLOT_FILLING)
			pd.state[i] = SLOT_FREE;
	spin_unlock_irqrestore(&pd.lock, flags);
	return 0;
}

/**
 * @brief read(): wait for the next frame (unless O_NONBLOCK) and return its
 *        descriptor (struct parasdma_frame).
 */
static ssize_t parasdma_read(struct file *file, char __user *buf, size_t count, loff_t *ppos)
{
	struct parasdma_frame d;
	unsigned long flags;
	int ret;

	if (count < sizeof(d))
		return -EINVAL;

	for (;;) {
		spin_lock_irqsave(&pd.lock, flags);
		if (pd.q_count) {
			d = pd.queue[pd.q_head];
			pd.q_head = (pd.q_head + 1) % nslots;
			pd.q_count--;
			pd.state[d.slot] = SLOT_USER;
			spin_unlock_irqrestore(&pd.lock, flags);
			break;
		}
		spin_unlock_irqrestore(&pd.lock, flags);
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		ret = wait_event_interruptible(pd.readers, parasdma_has_frame());
		if (ret)
			return ret;
	}

	if (copy_to_user(buf, &d, sizeof(d)))
		return -EFAULT;
	return sizeof(d);
}

/** @brief poll(): readable when a frame is queued. */
static __poll_t parasdma_poll(struct file *file, poll_table *wait)
{
	poll_wait(file, &pd.readers, wait);
	return parasdma_has_frame() ? (EPOLLIN | EPOLLRDNORM) : 0;
}

/**
 * @brief Control calls besides read(): GET_INFO tells user space the image size
 *        and the ring layout (for mmap), RELEASE gives a slot back to the
 *        engine.
 */
static long parasdma_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct parasdma_info info;
	unsigned long flags;
	u32 slot;
	long ret = 0;

	switch (cmd) {
	case PARASDMA_GET_INFO:
		info.width = width;
		info.height = height;
		info.bytes_per_pixel = bpp;
		info.nslots = nslots;
		info.slot_size = pd.slot_size;
		return copy_to_user((void __user *)arg, &info, sizeof(info)) ? -EFAULT : 0;

	case PARASDMA_RELEASE:
		if (get_user(slot, (u32 __user *)arg))
			return -EFAULT;
		spin_lock_irqsave(&pd.lock, flags);
		if (slot >= nslots || pd.state[slot] != SLOT_USER)
			ret = -EINVAL;
		else
			pd.state[slot] = SLOT_FREE;
		spin_unlock_irqrestore(&pd.lock, flags);
		return ret;

	default:
		return -ENOTTY;
	}
}

/** @brief Maps the ring into the reader's address space, read-only. */
static int parasdma_mmap(struct file *file, struct vm_area_struct *vma)
{
	if (vma->vm_flags & VM_WRITE)
		return -EPERM;                  /* the ring is read-only to users */
	if (vma->vm_end - vma->vm_start > (size_t)nslots * pd.slot_size)
		return -EINVAL;
	return remap_vmalloc_range(vma, pd.ring, vma->vm_pgoff);
}

static const struct file_operations parasdma_fops = {
	.owner          = THIS_MODULE,
	.open           = parasdma_open,
	.release        = parasdma_release,
	.read           = parasdma_read,
	.poll           = parasdma_poll,
	.unlocked_ioctl = parasdma_ioctl,
	.mmap           = parasdma_mmap,
	.llseek         = noop_llseek,
};

static struct miscdevice parasdma_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name  = "parasdma",
	.fops  = &parasdma_fops,
	.mode  = 0444,
};

/**
 * @brief Module start: check the parameters, allocate the ring, register
 *        /dev/parasdma and start the frame timer.
 */
static int __init parasdma_init(void)
{
	int ret;

	if (width == 0 || height == 0 || width * height < 4 || period_ms == 0 ||
	    (bpp != 1 && bpp != 2) ||
	    nslots < 2 || nslots > PARASDMA_MAX_SLOTS)
		return -EINVAL;

	spin_lock_init(&pd.lock);
	init_waitqueue_head(&pd.readers);
	pd.image_bytes = width * height * bpp;
	pd.slot_size = PAGE_ALIGN(pd.image_bytes);
	pd.ring = vmalloc_user((size_t)nslots * pd.slot_size);
	if (!pd.ring)
		return -ENOMEM;

	pd.wq = alloc_workqueue("parasdma", WQ_HIGHPRI | WQ_UNBOUND, 1);
	if (!pd.wq) {
		vfree(pd.ring);
		return -ENOMEM;
	}
	INIT_WORK(&pd.dma_work, parasdma_engine);

	ret = misc_register(&parasdma_misc);
	if (ret) {
		destroy_workqueue(pd.wq);
		vfree(pd.ring);
		return ret;
	}

	pd.period = ms_to_ktime(period_ms);
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 13, 0)
	hrtimer_setup(&pd.timer, parasdma_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
#else
	hrtimer_init(&pd.timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
	pd.timer.function = parasdma_timer;
#endif
	hrtimer_start(&pd.timer, pd.period, HRTIMER_MODE_REL);
	pr_info("parasdma: /dev/parasdma, %ux%u x %u bit, %u slots, a frame every %u ms\n",
		width, height, bpp * 8, nslots, period_ms);
	return 0;
}

/**
 * @brief Module end: stop the timer, wait for a transfer in progress,
 *        unregister the device and free the ring.
 */
static void __exit parasdma_exit(void)
{
	hrtimer_cancel(&pd.timer);
	destroy_workqueue(pd.wq);       /* waits for a transfer in progress */
	misc_deregister(&parasdma_misc);
	vfree(pd.ring);
}

module_init(parasdma_init);
module_exit(parasdma_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("DMA ring and completion interrupt for the PARAS tutorial");
