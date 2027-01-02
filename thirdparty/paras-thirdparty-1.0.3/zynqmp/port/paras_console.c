/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file paras_console.c
 * @brief PARAS - console UART bring-up
 *
 * On the board the FSBL configures UART0 (baud rate, enable). When the ELF
 * is loaded straight into QEMU nothing has run before us and the Cadence
 * UART comes out of reset with its transmitter disabled, so for QEMU builds
 * (-DQEMU) it is reset and enabled here. Baud registers are left alone.
 *
 * outbyte()/inbyte() are the character hooks used by xil_printf() and by
 * newlib's write()/read() (standalone gcc/write.c). Vitis generates them
 * from the UART driver; here they are written out.
 */
#include "xil_io.h"
#include "xparameters.h"
#include "xuartps_hw.h"

#define UART_CR      0x00U
#define UART_MR      0x04U
#define CR_RXRST     0x01U
#define CR_TXRST     0x02U
#define CR_RXEN      0x04U
#define CR_TXEN      0x10U
#define MR_8N1       0x20U   /* 8 data bits, no parity, 1 stop */

/**
 * @brief Set up the console UART (QEMU only: hardware is set up by the FSBL).
 */
void paras_console_init( void )
{
#if defined( QEMU )
    Xil_Out32( STDOUT_BASEADDRESS + UART_CR, CR_RXRST | CR_TXRST );
    Xil_Out32( STDOUT_BASEADDRESS + UART_MR, MR_8N1 );
    Xil_Out32( STDOUT_BASEADDRESS + UART_CR, CR_RXEN | CR_TXEN );
#endif
}

/** @brief Send one character to the console (newlib/xil_printf output). */
void outbyte( char c )
{
    XUartPs_SendByte( STDOUT_BASEADDRESS, ( u8 ) c );
}

/** @brief Read one character from the console. */
char inbyte( void )
{
    return ( char ) XUartPs_RecvByte( STDIN_BASEADDRESS );
}
