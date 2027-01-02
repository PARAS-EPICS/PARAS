/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file xparameters.h
 * @brief PARAS - hand-written xparameters.h for ZynqMP PS (QEMU xlnx-zcu102)
 *
 * Replaces the file Vitis normally generates from the XSA. Only PS
 * peripherals used by the PARAS FreeRTOS build are described:
 *   Cortex-A53 #0, GIC-400, UART0 (console), one GEM (Ethernet), DDR.
 *
 * For the real BZ10V2 make a copy of this directory (bsp/bz10v2/) and
 * check every value against the board's XSA / hardware manual.
 */
#ifndef XPARAMETERS_H
#define XPARAMETERS_H

/* ---- Platform ------------------------------------------------------ */
#define PLATFORM_ZYNQMP
#define XPAR_CPU_ID                               0U

/* Generic-timer frequency written to CNTFRQ_EL0 by boot.S.
 * QEMU's Cortex-A53 counter runs at 62.5 MHz; on the real board the
 * system counter is normally 100 MHz (check the XSA / FSBL).
 * Overridable from CMake: -DPARAS_CNTFRQ_HZ=... */
#ifndef PARAS_CNTFRQ_HZ
#define PARAS_CNTFRQ_HZ                           62500000U
#endif
#define XPAR_CPU_CORTEXA53_0_TIMESTAMP_CLK_FREQ   PARAS_CNTFRQ_HZ
#define XPAR_CPU_CORTEXA53_0_CPU_CLK_FREQ_HZ      1199880000U
#define XPAR_PSU_CORTEXA53_0_CPU_CLK_FREQ_HZ      1199880000U

/* ---- DDR (QEMU: -m 2G maps the low 2 GB at 0x0) ---------------------- */
#define XPAR_PSU_DDR_0_S_AXI_BASEADDR             0x00000000U
#define XPAR_PSU_DDR_0_S_AXI_HIGHADDR             0x7FFFFFFFU

/* ---- GIC-400 (SCUGIC driver) ------------------------------------------ */
#define XPAR_XSCUGIC_NUM_INSTANCES                1U
#define XPAR_SCUGIC_0_DEVICE_ID                   0U
#define XPAR_SCUGIC_0_CPU_BASEADDR                0xF9020000U
#define XPAR_SCUGIC_0_DIST_BASEADDR               0xF9010000U
#define XPAR_SCUGIC_0_HAS_SECURITY_EXTN           1U

/* ---- UART0 (console) ---------------------------------------------------- */
#define XPAR_XUARTPS_NUM_INSTANCES                1U
#define XPAR_XUARTPS_0_DEVICE_ID                  0U
#define XPAR_XUARTPS_0_BASEADDR                   0xFF000000U
#define XPAR_XUARTPS_0_UART_CLK_FREQ_HZ           100000000U
#define XPAR_XUARTPS_0_HAS_MODEM                  0U
#define STDIN_BASEADDRESS                         0xFF000000
#define STDOUT_BASEADDRESS                        0xFF000000

/* ---- Ethernet: one GEM, selected by PARAS_GEM_INDEX (0..3) --------------
 * QEMU: GEM0 (the GEM QEMU's network back-end attaches to).
 * Board: ZCU102-style designs use GEM3 - set it in the bsp/bz10v2 copy. */
#ifndef PARAS_GEM_INDEX
#define PARAS_GEM_INDEX                           0
#endif

#if   PARAS_GEM_INDEX == 0
#define XPAR_XEMACPS_0_BASEADDR                   0xFF0B0000U
#elif PARAS_GEM_INDEX == 1
#define XPAR_XEMACPS_0_BASEADDR                   0xFF0C0000U
#elif PARAS_GEM_INDEX == 2
#define XPAR_XEMACPS_0_BASEADDR                   0xFF0D0000U
#elif PARAS_GEM_INDEX == 3
#define XPAR_XEMACPS_0_BASEADDR                   0xFF0E0000U
#else
#error "PARAS_GEM_INDEX must be 0..3"
#endif

#define XPAR_XEMACPS_NUM_INSTANCES                1U
#define XPAR_XEMACPS_0_DEVICE_ID                  0U
#define XPAR_XEMACPS_0_IS_CACHE_COHERENT          0U
#define XPAR_XEMACPS_0_ENET_CLK_FREQ_HZ           125000000U

/** @brief Reference-clock divisors used by the xemacps config table. */
#define XPAR_XEMACPS_0_ENET_SLCR_1000Mbps_DIV0    12U
#define XPAR_XEMACPS_0_ENET_SLCR_1000Mbps_DIV1    1U
#define XPAR_XEMACPS_0_ENET_SLCR_100Mbps_DIV0     60U
#define XPAR_XEMACPS_0_ENET_SLCR_100Mbps_DIV1     1U
#define XPAR_XEMACPS_0_ENET_SLCR_10Mbps_DIV0      60U
#define XPAR_XEMACPS_0_ENET_SLCR_10Mbps_DIV1      10U

/* XPAR_PSU_ETHERNET_n_ENET_SLCR_* are deliberately NOT defined for QEMU:
 * when they are missing the FreeRTOS+TCP driver skips writing CRL_APB
 * (0xFF5E0000), which QEMU does not model. Define them in the BZ10V2
 * board copy, e.g. for GEM3:
 *   #define XPAR_PSU_ETHERNET_3_ENET_SLCR_1000MBPS_DIV0 12
 *   #define XPAR_PSU_ETHERNET_3_ENET_SLCR_1000MBPS_DIV1 1   ...          */

/* Fixed ZynqMP PS map: interrupt IDs, XPS_* addresses, XPAR_XEMACPS_n_INTR */
#include "xparameters_ps.h"


/* ---- PARAS network defaults for this board ------------------------------
 * Overridden by CMake -DPARAS_NET_IP=a,b,c,d (scripts/build.sh NET_IP=...). */
#ifndef PARAS_NET_IP
#define PARAS_NET_IP      10, 0, 3, 15
#endif
#ifndef PARAS_NET_MASK
#define PARAS_NET_MASK    255, 255, 255, 0
#endif
#ifndef PARAS_NET_GW
#define PARAS_NET_GW      10, 0, 3, 2
#endif
#ifndef PARAS_NET_DNS
#define PARAS_NET_DNS     10, 0, 3, 3
#endif
#ifndef PARAS_NET_MAC
#define PARAS_NET_MAC     0x00, 0x0A, 0x35, 0x00, 0x01, 0x02
#endif

#endif /* XPARAMETERS_H */
