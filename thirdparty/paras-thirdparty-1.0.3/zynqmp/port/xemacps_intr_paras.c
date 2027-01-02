/*
 * SPDX-License-Identifier: MIT
 * Derived from XEmacPs_IntrHandler (xemacps_intr.c, Xilinx embeddedsw):
 * Copyright (c) 2010 - 2021 Xilinx, Inc. All rights reserved.
 * Copyright (c) 2022 - 2026 Advanced Micro Devices, Inc. All rights reserved.
 * Changes for PARAS (ISR read once): Copyright 2026 BARC, DAE. Licensed, like
 * the original, under the MIT licence (licenses/MIT-Xilinx-embeddedsw.txt in paras-thirdparty).
 */
/**
 * @file xemacps_intr_paras.c
 * @brief PARAS - GEM interrupt handler (replaces XEmacPs_IntrHandler from
 *        embeddedsw).
 *
 * Why: the vendor handler reads the interrupt status register (ISR) twice -
 * once as "RegISR" and again as the queue-0 status, because for queue 0 the
 * queue status register *is* ISR. On QEMU's GEM model ISR is clear-on-read,
 * so the second read returns 0, the RX/TX-complete bits are lost and the
 * driver never sees a received frame (symptom: frames sit in the RX ring
 * with the NEW bit set, ARP is never answered).
 *
 * This is the same logic as the vendor handler with one change: ISR is read
 * exactly once and reused as the queue-0 status. On hardware where ISR is
 * not clear-on-read both versions behave identically.
 *
 * The vendor function is renamed to XEmacPs_IntrHandler_Vendor at compile
 * time (see CMakeLists.txt) so this definition takes its place.
 */
#include "xemacps.h"

/** @brief The GEM interrupt handler: the vendor logic with ISR read once. */
void XEmacPs_IntrHandler( void * XEmacPsPtr )
{
    XEmacPs * InstancePtr = ( XEmacPs * ) XEmacPsPtr;
    const UINTPTR ulBase = InstancePtr->Config.BaseAddress;
    u32 RegISR;
    u32 RegSR;
    u32 RegCtrl;
    u32 RegQiISR[ 32 ] = { 0 };
    u8 i;

    Xil_AssertVoid( InstancePtr != NULL );
    Xil_AssertVoid( InstancePtr->IsReady == ( u32 ) XIL_COMPONENT_IS_READY );

    /* Read ISR once; queue 0's status register is ISR itself. */
    RegISR = XEmacPs_ReadReg( ulBase, XEMACPS_ISR_OFFSET );
    RegQiISR[ 0 ] = RegISR;

    for( i = 1; i < InstancePtr->MaxQueues; i++ )
    {
        RegQiISR[ i ] = XEmacPs_ReadReg( ulBase, XEmacPs_GetQxOffset( INTQI_STS, i ) );
    }

    /* Clear the queue-0 bits we are about to service (no-op if clear-on-read). */
    XEmacPs_WriteReg( ulBase, XEMACPS_ISR_OFFSET, RegQiISR[ 0 ] );

    /* Receive complete, any queue */
    for( i = 0; i < InstancePtr->MaxQueues; i++ )
    {
        if( ( RegQiISR[ i ] & XEMACPS_INTQISR_RXCOMPL_MASK ) != 0U )
        {
            XEmacPs_WriteReg( ulBase, XEmacPs_GetQxOffset( INTQI_STS, i ),
                              XEMACPS_INTQISR_RXCOMPL_MASK );
            XEmacPs_WriteReg( ulBase, XEMACPS_RXSR_OFFSET,
                              ( ( u32 ) XEMACPS_RXSR_FRAMERX_MASK |
                                ( u32 ) XEMACPS_RXSR_BUFFNA_MASK ) );
            InstancePtr->RecvHandler( InstancePtr->RecvRef );
        }
    }

    /* Transmit complete, any queue */
    for( i = 0; i < InstancePtr->MaxQueues; i++ )
    {
        if( ( RegQiISR[ i ] & XEMACPS_INTQISR_TXCOMPL_MASK ) != 0U )
        {
            XEmacPs_WriteReg( ulBase, XEmacPs_GetQxOffset( INTQI_STS, i ),
                              XEMACPS_INTQISR_TXCOMPL_MASK );
            XEmacPs_WriteReg( ulBase, XEMACPS_TXSR_OFFSET,
                              ( ( u32 ) XEMACPS_TXSR_TXCOMPL_MASK |
                                ( u32 ) XEMACPS_TXSR_USEDREAD_MASK ) );
            InstancePtr->SendHandler( InstancePtr->SendRef );
        }
    }

    /* Receive errors */
    if( ( RegISR & XEMACPS_IXR_RX_ERR_MASK ) != 0U )
    {
        RegSR = XEmacPs_ReadReg( ulBase, XEMACPS_RXSR_OFFSET );
        XEmacPs_WriteReg( ulBase, XEMACPS_RXSR_OFFSET, RegSR );

        /* "Used bit read" on RX: flush the packet buffer DPRAM */
        if( ( RegISR & XEMACPS_IXR_RXUSED_MASK ) != 0U )
        {
            RegCtrl = XEmacPs_ReadReg( ulBase, XEMACPS_NWCTRL_OFFSET );
            RegCtrl |= ( u32 ) XEMACPS_NWCTRL_FLUSH_DPRAM_MASK;
            XEmacPs_WriteReg( ulBase, XEMACPS_NWCTRL_OFFSET, RegCtrl );
        }

        if( RegSR != 0U )
        {
            InstancePtr->ErrorHandler( InstancePtr->ErrorRef, XEMACPS_RECV, RegSR );
        }
    }

    /* Transmit errors on queues 1..n */
    for( i = 1; i < InstancePtr->MaxQueues; i++ )
    {
        if( ( ( RegQiISR[ i ] & XEMACPS_INTQSR_TXERR_MASK ) != 0U ) &&
            ( ( RegQiISR[ i ] & XEMACPS_INTQISR_TXCOMPL_MASK ) != 0U ) )
        {
            XEmacPs_WriteReg( ulBase, XEmacPs_GetQxOffset( INTQI_STS, i ), RegQiISR[ i ] );
            InstancePtr->ErrorHandler( InstancePtr->ErrorRef, XEMACPS_SEND, RegQiISR[ i ] );
        }
    }

    /* Transmit errors on queue 0 */
    if( ( ( RegISR & XEMACPS_IXR_TX_ERR_MASK ) != 0U ) &&
        ( ( RegISR & XEMACPS_IXR_TXCOMPL_MASK ) == 0U ) )
    {
        RegSR = XEmacPs_ReadReg( ulBase, XEMACPS_TXSR_OFFSET );
        XEmacPs_WriteReg( ulBase, XEMACPS_TXSR_OFFSET, RegSR );
        InstancePtr->ErrorHandler( InstancePtr->ErrorRef, XEMACPS_SEND, RegSR );
    }
}
