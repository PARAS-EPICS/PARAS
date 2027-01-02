// SPDX-License-Identifier: GPL-2.0
/**
 * @file parasirq.c
 * @brief parasirq - interrupt source for the PARAS get-started tutorial.
 *
 * Creates /dev/parasirq. On every interrupt the handler captures one sample
 * (sequence number, value, timestamp) and wakes any reader blocked in read()
 * or poll(). User space - here the PARAS "Kernel IRQ" device support - reads
 * one struct parasirq_sample per interrupt (see parasirq.h).
 *
 * Interrupt source, chosen at load time:
 *   insmod parasirq.ko                    hrtimer, every period_ms (default 100)
 *   insmod parasirq.ko period_ms=20       hrtimer, 50 Hz
 *   insmod parasirq.ko irq=\<n>            real interrupt line \<n>
 *
 * The hrtimer stands in for a hardware interrupt so the tutorial runs on any
 * Linux PC; its callback runs in interrupt context exactly like an ISR. With
 * irq=\<n> the same capture code runs from a real interrupt handler. A real
 * driver would read the device's data register there instead of generating a
 * value; the generated value is a 0..1000 triangle wave with a 20 s period
 * at the default rate.
 */
#include <linux/module.h>
#include <linux/miscdevice.h>
#include <linux/fs.h>
#include <linux/hrtimer.h>
#include <linux/ktime.h>
#include <linux/interrupt.h>
#include <linux/poll.h>
#include <linux/wait.h>
#include <linux/spinlock.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/math64.h>
#include <linux/version.h>

#include "parasirq.h"

static unsigned int period_ms = 100;
module_param(period_ms, uint, 0444);
MODULE_PARM_DESC(period_ms, "hrtimer period in ms when no irq is given (default 100)");

static int irq = -1;
module_param(irq, int, 0444);
MODULE_PARM_DESC(irq, "use this interrupt line instead of the hrtimer (default -1: hrtimer)");

/**
 * @brief The whole device state: one latest sample, shared by the interrupt and
 *        by any number of readers.
 *
 * Each reader remembers the sequence number it saw last (parasirq_reader), so
 * every reader gets every new interrupt once.
 */
static struct {
	spinlock_t lock;                /* protects latest                     */
	wait_queue_head_t readers;      /* woken on every interrupt            */
	struct parasirq_sample latest;  /* sample of the most recent interrupt */
	struct hrtimer timer;
	ktime_t period;
	bool irq_requested;
} pdev;

/**
 * @brief Per open file: sequence number of the last sample this reader
 *        received.
 */
struct parasirq_reader {
	u64 last_seq;
};

/**
 * @brief Interrupt work: capture one sample and wake readers.
 *
 * Runs in hard interrupt context (from the real handler or the hrtimer
 * callback), so it must not sleep: a spinlock with interrupts disabled and
 * wake_up only.
 */
static void parasirq_capture(void)
{
	unsigned long flags;
	u32 phase;
	u64 seq;

	spin_lock_irqsave(&pdev.lock, flags);
	seq = pdev.latest.seq + 1;
	div_u64_rem(seq, 200, &phase);          /* 64-bit modulo, also on 32-bit ARM */
	pdev.latest.seq = seq;
	pdev.latest.value = phase < 100 ? phase * 10 : (200 - phase) * 10;
	pdev.latest.timestamp_ns = ktime_get_real_ns();
	spin_unlock_irqrestore(&pdev.lock, flags);

	wake_up_interruptible(&pdev.readers);
}

/**
 * @brief Two interrupt sources, the same work: a real interrupt line (irq=N),
 *        or a high-resolution timer standing in for one (period_ms=N, the
 *        default), so the tutorial runs on any Linux PC.
 */
static irqreturn_t parasirq_isr(int line, void *dev_id)
{
	parasirq_capture();
	return IRQ_HANDLED;
}

/**
 * @brief The timer that stands in for an interrupt line: capture a sample and
 *        fire again one period later.
 */
static enum hrtimer_restart parasirq_timer(struct hrtimer *timer)
{
	parasirq_capture();
	hrtimer_forward_now(timer, pdev.period);
	return HRTIMER_RESTART;
}

/**
 * @brief True if an interrupt happened since this reader last read; copies it.
 */
static bool parasirq_take(struct parasirq_reader *reader, struct parasirq_sample *out)
{
	unsigned long flags;
	bool fresh;

	spin_lock_irqsave(&pdev.lock, flags);
	fresh = pdev.latest.seq != reader->last_seq;
	if (fresh && out)
		*out = pdev.latest;
	spin_unlock_irqrestore(&pdev.lock, flags);
	return fresh;
}

/**
 * @brief open(): a reader starting at the current interrupt (the first read
 *        waits for the next one).
 */
static int parasirq_open(struct inode *inode, struct file *file)
{
	struct parasirq_reader *reader = kzalloc(sizeof(*reader), GFP_KERNEL);
	unsigned long flags;

	if (!reader)
		return -ENOMEM;
	/* Start at the current interrupt: the first read waits for the next. */
	spin_lock_irqsave(&pdev.lock, flags);
	reader->last_seq = pdev.latest.seq;
	spin_unlock_irqrestore(&pdev.lock, flags);
	file->private_data = reader;
	return 0;
}

/** @brief release(): free the reader. */
static int parasirq_release(struct inode *inode, struct file *file)
{
	kfree(file->private_data);
	return 0;
}

/**
 * @brief read() blocks until there is a sample this reader has not had yet,
 *        then copies it to user space.
 *
 * This is how the IOC's device support waits for the interrupt: a blocking
 * read() in its own thread.
 */
static ssize_t parasirq_read(struct file *file, char __user *buf, size_t count, loff_t *ppos)
{
	struct parasirq_reader *reader = file->private_data;
	struct parasirq_sample sample;
	int ret;

	if (count < sizeof(sample))
		return -EINVAL;

	while (!parasirq_take(reader, &sample)) {
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		ret = wait_event_interruptible(pdev.readers, parasirq_take(reader, NULL));
		if (ret)
			return ret;     /* signal: -ERESTARTSYS */
	}

	if (copy_to_user(buf, &sample, sizeof(sample)))
		return -EFAULT;
	reader->last_seq = sample.seq;
	return sizeof(sample);
}

/**
 * @brief poll()/select() support: lets a reader wait with a timeout (the device
 *        support polls with 200 ms so it can notice shutdown).
 */
static __poll_t parasirq_poll(struct file *file, poll_table *wait)
{
	struct parasirq_reader *reader = file->private_data;

	poll_wait(file, &pdev.readers, wait);
	return parasirq_take(reader, NULL) ? (EPOLLIN | EPOLLRDNORM) : 0;
}

/** @brief What the kernel calls for each system call on /dev/parasirq. */
static const struct file_operations parasirq_fops = {
	.owner   = THIS_MODULE,
	.open    = parasirq_open,
	.release = parasirq_release,
	.read    = parasirq_read,
	.poll    = parasirq_poll,
	.llseek  = noop_llseek,
};

/**
 * @brief A "misc" device: the simplest way to get a /dev node, no major number
 *        to manage.
 */
static struct miscdevice parasirq_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name  = "parasirq",
	.fops  = &parasirq_fops,
	.mode  = 0444,                  /* readable by the IOC without root */
};

/** @brief insmod: create /dev/parasirq, then start the interrupt source. */
static int __init parasirq_init(void)
{
	int ret;

	if (irq < 0 && period_ms == 0)
		return -EINVAL;

	spin_lock_init(&pdev.lock);
	init_waitqueue_head(&pdev.readers);

	ret = misc_register(&parasirq_misc);
	if (ret)
		return ret;

	if (irq >= 0) {
		ret = request_irq(irq, parasirq_isr, 0, "parasirq", &pdev);
		if (ret) {
			pr_err("parasirq: cannot get irq %d (%d)\n", irq, ret);
			misc_deregister(&parasirq_misc);
			return ret;
		}
		pdev.irq_requested = true;
		pr_info("parasirq: /dev/parasirq on irq %d\n", irq);
	} else {
		pdev.period = ms_to_ktime(period_ms);
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 13, 0)
		hrtimer_setup(&pdev.timer, parasirq_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
#else
		hrtimer_init(&pdev.timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL);
		pdev.timer.function = parasirq_timer;
#endif
		hrtimer_start(&pdev.timer, pdev.period, HRTIMER_MODE_REL);
		pr_info("parasirq: /dev/parasirq, timer interrupt every %u ms\n", period_ms);
	}
	return 0;
}

/**
 * @brief rmmod: stop the source first, so no interrupt arrives for a device
 *        that is going away, then remove /dev/parasirq.
 */
static void __exit parasirq_exit(void)
{
	if (pdev.irq_requested)
		free_irq(irq, &pdev);
	else
		hrtimer_cancel(&pdev.timer);
	misc_deregister(&parasirq_misc);
}

module_init(parasirq_init);
module_exit(parasirq_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Interrupt source for the PARAS get-started tutorial");
