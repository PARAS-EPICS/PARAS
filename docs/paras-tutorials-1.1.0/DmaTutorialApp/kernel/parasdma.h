/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/**
 * @file parasdma.h
 * @brief parasdma.h - interface between the parasdma kernel module and user
 *        space.
 *
 * Shared by the module and the PARAS "Kernel DMA" device support
 * (DmaTutorialApp/src/DevDmaKernel.cpp).
 *
 * The module owns a ring of frame buffers ("slots"). A DMA engine fills a
 * free slot with one 16-bit image and raises a completion interrupt; the
 * interrupt handler queues a struct parasdma_frame describing it.
 *
 *   ioctl(PARASDMA_GET_INFO)   image geometry, slot count and slot size
 *   mmap(0, nslots*slot_size)  the whole ring, read-only (slot n at n*slot_size)
 *   read()/poll()              one struct parasdma_frame per completed frame
 *   ioctl(PARASDMA_RELEASE, n) hand slot n back to the DMA engine
 *
 * A slot stays owned by user space from read() until PARASDMA_RELEASE. If
 * every slot is owned or waiting, the engine has nowhere to write: the frame
 * is lost and `overruns` increases, exactly as on DMA hardware.
 *
 * Only one process may open the device at a time.
 */
#ifndef PARASDMA_H
#define PARASDMA_H

#include <linux/types.h>
#include <linux/ioctl.h>

#define PARASDMA_DEVICE "/dev/parasdma"

/**
 * @brief The ring's geometry (ioctl PARASDMA_GET_INFO): image size, pixel size and
 *        the slots.
 */
struct parasdma_info {
	__u32 width;             /* pixels per row                        */
	__u32 height;            /* rows                                  */
	__u32 bytes_per_pixel;   /* 2: little-endian uint16, 1: uint8     */
	__u32 nslots;            /* buffers in the ring                   */
	__u64 slot_size;         /* bytes between slots in the mapping    */
};

/**
 * @brief What read() returns for one frame: its number, time, overruns, slot
 *        and size.
 */
struct parasdma_frame {
	__u64 frame;             /* frame number, 1 for the first         */
	__u64 timestamp_ns;      /* CLOCK_REALTIME at DMA completion      */
	__u64 overruns;          /* frames lost since open: ring was full */
	__u32 slot;              /* which slot holds the image            */
	__u32 bytes;             /* image size in bytes                   */
};

#define PARASDMA_GET_INFO _IOR('p', 1, struct parasdma_info)
#define PARASDMA_RELEASE  _IOW('p', 2, __u32)

/**
 * @brief Test image.
 *
 * Pixel (x, y) of frame f is ((x + y + f) & 0x0FFF) << 4: a gradient of 4096
 * levels spread over the full 16-bit range (so viewers that scale to 16 bits
 * show it at full contrast), moving one level per frame; pixels 0 and 1 then
 * carry the low and high 16 bits of the frame number. A reader can check that
 * an image is complete and belongs to its descriptor: pixels 0-1 must match the
 * frame number and the last pixel must match the pattern.
 *
 * 8-bit images (bytes_per_pixel 1) are made for viewing by eye: pixel (x, y)
 * of frame f is ((x + y) / 2 + 4 * f) & 0xFF, full-contrast diagonal bands
 * that move about 8 pixels per frame, so a frozen, dropped or torn frame is
 * easy to see. Pixels 0-3 carry the low 32 bits of the frame number, least
 * significant byte first.
 */
static inline __u16 parasdma_pixel(__u32 x, __u32 y, __u64 frame)
{
	return (__u16)(((x + y + (__u32)frame) & 0x0FFF) << 4);
}

/**
 * @brief The test pattern's 8-bit pixel at (x, y) of `frame` (what the driver
 *        writes, so the reader can check it).
 */
static inline __u8 parasdma_pixel8(__u32 x, __u32 y, __u64 frame)
{
	return (__u8)(((x + y) >> 1) + 4 * (__u32)frame);
}

#endif /* PARASDMA_H */
