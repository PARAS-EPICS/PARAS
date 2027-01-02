/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file FreeRTOSIPConfig.h
 * @brief PARAS - FreeRTOSIPConfig.h for ZynqMP GEM (FreeRTOS+TCP
 *        xilinx_ultrascale driver)
 *
 * Merge your POSIX-build FreeRTOSIPConfig.h into this file. The settings
 * marked [ZynqMP] are required by the UltraScale+ network driver.
 */
#ifndef FREERTOS_IP_CONFIG_H
#define FREERTOS_IP_CONFIG_H

#ifndef __cplusplus
#include <stdio.h>   /* FreeRTOS_printf; not in C++ (this header is read inside extern "C") */
#endif

/* ---- Protocols ------------------------------------------------------------- */
#define ipconfigUSE_IPv4                        1
#define ipconfigUSE_IPv6                        0
#define ipconfigUSE_TCP                         1
#define ipconfigUSE_TCP_WIN                     1
#define ipconfigUSE_DHCP                        0   /* static IP (PARAS_NET_IP) */
#define ipconfigUSE_DNS                         0
#define ipconfigUSE_LLMNR                       0
#define ipconfigUSE_NBNS                        0
#define ipconfigSUPPORT_SELECT_FUNCTION         1
#define ipconfigSUPPORT_SIGNALS                 1
#define ipconfigALLOW_SOCKET_SEND_WITHOUT_BIND  1
#define ipconfigSOCKET_HAS_USER_SEMAPHORE       0
#define ipconfigUSE_CALLBACKS                   0

/* ---- [ZynqMP] Driver requirements ------------------------------------------ */
#define ipconfigBYTE_ORDER                      pdFREERTOS_LITTLE_ENDIAN
#define ipconfigZERO_COPY_RX_DRIVER             1
#define ipconfigZERO_COPY_TX_DRIVER             1
#define ipconfigDRIVER_INCLUDED_RX_IP_CHECKSUM  1
#define ipconfigDRIVER_INCLUDED_TX_IP_CHECKSUM  1
#define ipconfigNETWORK_MTU                     1500
#define nicUSE_UNCACHED_MEMORY                  0   /* packets in cached DDR + cache maintenance */
#define ipconfigBUFFER_PADDING                  14
#define ipconfigPACKET_FILLER_SIZE              2
/* Link with BufferAllocation_1.c (the driver provides the buffer RAM) */
/**
 * @brief The receive ring keeps ipconfigNIC_N_RX_DESC buffers; the rest serve
 *        TCP/UDP. 1024 x ~1.5 KiB = 1.5 MiB of DDR.
 */
#define ipconfigNUM_NETWORK_BUFFER_DESCRIPTORS  1024
#define ipconfigUSE_LINKED_RX_MESSAGES          1
#define ipconfigNIC_N_TX_DESC                   32
#define ipconfigNIC_N_RX_DESC                   256  /* absorbs bursts: hundreds of PV subscriptions at once */
#define ipconfigNIC_LINKSPEED_AUTODETECT        1   /* read speed from the PHY */

/* ---- Tasks ------------------------------------------------------------------ */
#define ipconfigIP_TASK_PRIORITY                ( configMAX_PRIORITIES - 2 )
#define ipconfigIP_TASK_STACK_SIZE_WORDS        ( configMINIMAL_STACK_SIZE * 8 )
#define niEMAC_HANDLER_TASK_PRIORITY            ( configMAX_PRIORITIES - 1 )
#define ipconfigEVENT_QUEUE_LENGTH              ( ipconfigNUM_NETWORK_BUFFER_DESCRIPTORS + 5 )

/* ---- Sockets / TCP sizing (PVA 5075, CA 5064, several clients) -------------- */
#define ipconfigTCP_MSS                         1460
#define ipconfigTCP_TX_BUFFER_LENGTH            ( 32 * ipconfigTCP_MSS )
#define ipconfigTCP_RX_BUFFER_LENGTH            ( 32 * ipconfigTCP_MSS )
#define ipconfigTCP_WIN_SEG_COUNT               256
#define ipconfigTCP_KEEP_ALIVE                  1
#define ipconfigTCP_KEEP_ALIVE_INTERVAL         20
#define ipconfigTCP_HANG_PROTECTION             1
#define ipconfigTCP_HANG_PROTECTION_TIME        30
#define ipconfigUDP_MAX_RX_PACKETS              32
#define ipconfigUDP_MAX_SEND_BLOCK_TIME_TICKS   ( 5000U / portTICK_PERIOD_MS )
#define ipconfigSOCK_DEFAULT_RECEIVE_BLOCK_TIME ( portMAX_DELAY )
#define ipconfigSOCK_DEFAULT_SEND_BLOCK_TIME    ( portMAX_DELAY )
#define ipconfigARP_CACHE_ENTRIES               16
#define ipconfigMAX_ARP_RETRANSMISSIONS         5
#define ipconfigMAX_ARP_AGE                     150
#define ipconfigREPLY_TO_INCOMING_PINGS         1
#define ipconfigSUPPORT_OUTGOING_PINGS          0
#define ipconfigFILTER_OUT_NON_ETHERNET_II_FRAMES 1
#define ipconfigETHERNET_DRIVER_FILTERS_FRAME_TYPES 0

/* ---- Hooks (port/tcp_hooks.c) ------------------------------------------------ */
#define ipconfigUSE_NETWORK_EVENT_HOOK          1

/* ---- Logging ----------------------------------------------------------------- */
#define ipconfigHAS_DEBUG_PRINTF                0   /* 1 + FreeRTOS_debug_printf for stack tracing */
#define ipconfigHAS_PRINTF                      1
/**
 * @brief Non-blocking (port/paras_netlog.c): the stack prints from its
 *        top-priority tasks, and a blocking UART printf there starves the
 *        receive path.
 */
void paras_net_printf( const char * pcFormat, ... );
#define FreeRTOS_printf( X )                    paras_net_printf X

#endif /* FREERTOS_IP_CONFIG_H */
