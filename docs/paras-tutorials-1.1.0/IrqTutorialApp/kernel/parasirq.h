/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/**
 * @file parasirq.h
 * @brief parasirq.h - interface between the parasirq kernel module and user
 *        space.
 *
 * Included by the kernel module and by the PARAS device support
 * (IrqTutorialApp/src/DevIrqKernel.cpp), so both agree on the record layout.
 *
 * Every read() of /dev/parasirq returns exactly one struct parasirq_sample:
 * the sample captured by the most recent interrupt. read() blocks until an
 * interrupt has occurred since this file descriptor last read (or returns
 * -EAGAIN with O_NONBLOCK), and poll()/select() report POLLIN when one has.
 * `seq` counts interrupts since the module was loaded, so a reader that sees
 * seq jump by more than one has missed interrupts.
 */
#ifndef PARASIRQ_H
#define PARASIRQ_H

#include <linux/types.h>

#define PARASIRQ_DEVICE "/dev/parasirq"

/**
 * @brief What read() returns for one interrupt: its number, the captured value
 *        and its time.
 */
struct parasirq_sample {
	__u64 seq;            /* interrupt number, 1 for the first          */
	__s64 value;          /* value captured in the interrupt handler    */
	__u64 timestamp_ns;   /* CLOCK_REALTIME at the interrupt, in ns     */
};

#endif /* PARASIRQ_H */
