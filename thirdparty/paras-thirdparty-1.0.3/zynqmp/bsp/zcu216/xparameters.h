/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file xparameters.h
 * @brief PARAS - hand-written xparameters.h for the AMD/Xilinx ZCU216 (RFSoC
 *        ZU49DR, A53 #0), TIFR Linac design.
 *
 * Values taken from the Vitis platform baremetal_09_01_freertos
 * (design_1_wrapper.xsa, generated xparameters.h of freertos10_xilinx_domain):
 *   UART0 0xFF000000 @ 99.999001 MHz ref, 115200 (baud set by FSBL)
 *   GEM3  0xFF0E0000, IRQ 95, RGMII, ref clk 124.998749 MHz
 *   PHY   TI DP83867 on MDIO (auto-detected; TI path sets the RGMII delays)
 *   System counter (CNTFRQ) 99.999001 MHz (XPAR_CPU_CORTEXA53_0_TIMESTAMP_CLK_FREQ)
 *   DDR_0 0x00000000-0x7FFFFFFF, DDR_1 0x800000000-0x87FFFFFFF (4 GB PS DDR4)
 *   PL: usp_rf_data_converter_0 0x80000000 (IRQ 121), axi_gpio_0 0x80080000
 */
#ifndef XPARAMETERS_H
#define XPARAMETERS_H

/* ---- Platform ------------------------------------------------------ */
#define PLATFORM_ZYNQMP
#define XPAR_CPU_ID                               0U

/* Generic-timer frequency written to CNTFRQ_EL0 by boot.S.
 * ZCU216: TIMESTAMP_REF_CTRL = 99.999001 MHz (XPAR_CPU_CORTEXA53_0_TIMESTAMP_CLK_FREQ). */
#ifndef PARAS_CNTFRQ_HZ
#define PARAS_CNTFRQ_HZ                           99999001U
#endif
#define XPAR_CPU_CORTEXA53_0_TIMESTAMP_CLK_FREQ   PARAS_CNTFRQ_HZ
#define XPAR_CPU_CORTEXA53_0_CPU_CLK_FREQ_HZ      1199988037U
#define XPAR_PSU_CORTEXA53_0_CPU_CLK_FREQ_HZ      1199988037U

/* ---- DDR ---------------------------------------------------------------- */
#define XPAR_PSU_DDR_0_S_AXI_BASEADDR             0x00000000
#define XPAR_PSU_DDR_0_S_AXI_HIGHADDR             0x7FFFFFFF
#define XPAR_PSU_DDR_1_S_AXI_BASEADDR             0x800000000
#define XPAR_PSU_DDR_1_S_AXI_HIGHADDR             0x87FFFFFFF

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
#define XPAR_XUARTPS_0_UART_CLK_FREQ_HZ           99999001U
#define XPAR_XUARTPS_0_HAS_MODEM                  0U
#define STDIN_BASEADDRESS                         0xFF000000
#define STDOUT_BASEADDRESS                        0xFF000000

/* ---- Ethernet: GEM3 on ZCU216 ----------------------------------------- */
#ifndef PARAS_GEM_INDEX
#define PARAS_GEM_INDEX                           3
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
#define XPAR_XEMACPS_0_ENET_CLK_FREQ_HZ           124998749U

/** @brief Reference-clock divisors used by the xemacps config table. */
#define XPAR_XEMACPS_0_ENET_SLCR_1000Mbps_DIV0    12U
#define XPAR_XEMACPS_0_ENET_SLCR_1000Mbps_DIV1    1U
#define XPAR_XEMACPS_0_ENET_SLCR_100Mbps_DIV0     60U
#define XPAR_XEMACPS_0_ENET_SLCR_100Mbps_DIV1     1U
#define XPAR_XEMACPS_0_ENET_SLCR_10Mbps_DIV0      60U
#define XPAR_XEMACPS_0_ENET_SLCR_10Mbps_DIV1      10U

/* On real hardware the FreeRTOS+TCP driver re-programs CRL_APB GEMx_REF_CTRL
 * after autonegotiation; it needs these (ZCU216 xparameters.h, PSU_ETHERNET_3). */
#if PARAS_GEM_INDEX == 3
#define XPAR_PSU_ETHERNET_3_ENET_SLCR_1000MBPS_DIV0 12U
#define XPAR_PSU_ETHERNET_3_ENET_SLCR_1000MBPS_DIV1 1U
#define XPAR_PSU_ETHERNET_3_ENET_SLCR_100MBPS_DIV0  60U
#define XPAR_PSU_ETHERNET_3_ENET_SLCR_100MBPS_DIV1  1U
#define XPAR_PSU_ETHERNET_3_ENET_SLCR_10MBPS_DIV0   60U
#define XPAR_PSU_ETHERNET_3_ENET_SLCR_10MBPS_DIV1   10U
#endif

/* Fixed ZynqMP PS map: interrupt IDs, XPS_* addresses, XPAR_XEMACPS_n_INTR */
#include "xparameters_ps.h"


/* ---- PL (design_1): for board files / drivers ---------------------------- */
#define XPAR_USP_RF_DATA_CONVERTER_0_BASEADDR     0x80000000U
#define XPAR_FABRIC_USP_RF_DATA_CONVERTER_0_IRQ_INTR 121U
#define XPAR_AXI_GPIO_0_BASEADDR                  0x80080000U

/* ---- PARAS network defaults for this board ------------------------------
 * Overridden by CMake -DPARAS_NET_IP=a,b,c,d (scripts/build.sh NET_IP=...).
 * Not the BZ10V2's .10 / MAC, so both boards can share a network. */
#ifndef PARAS_NET_IP
#define PARAS_NET_IP      192, 168, 1, 20
#endif
#ifndef PARAS_NET_MASK
#define PARAS_NET_MASK    255, 255, 255, 0
#endif
#ifndef PARAS_NET_GW
#define PARAS_NET_GW      192, 168, 1, 1
#endif
#ifndef PARAS_NET_DNS
#define PARAS_NET_DNS     192, 168, 1, 1
#endif
#ifndef PARAS_NET_MAC
#define PARAS_NET_MAC     0x00, 0x0A, 0x35, 0x00, 0x02, 0x16
#endif

#endif /* XPARAMETERS_H */
