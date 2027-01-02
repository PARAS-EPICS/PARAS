/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_FREERTOS_CONSOLE_H
#define PARAS_FREERTOS_CONSOLE_H

/**
 * @file FreeRTOSConsole.h
 * @brief IOC shell console for an RTOS: FreeRTOS and uC/OS-III (RtosConsole is
 *        the same class).
 *
 * Waiting uses pva::osal::sleepMilliseconds(), i.e. vTaskDelay() or
 * OSTimeDly().
 *
 * readLine() never blocks inside the OS: it polls the character source and
 * yields with a kernel delay while no input is waiting. A blocking read would
 * hold the CPU (UART busy-wait) or, in the FreeRTOS POSIX simulator, block
 * the scheduler, stopping the PVA server tasks.
 *
 * Character source and sink are two C hooks, so any board can provide them:
 *
 *   int  paras_console_read_char(void);   // next char 0..255, -1 = none yet,
 *                                         // -2 = end of input (shell stops)
 *   void paras_console_write(const char* text, unsigned length);
 *
 * Built-in defaults (weak, so an application definition replaces them):
 *   - FreeRTOS or uC/OS-III POSIX simulator (OS=FREERTOS / OS=UCOS3):
 *     non-blocking stdin / stdout. The terminal echoes; no local echo.
 *   - Xilinx standalone BSP with a PS UART (Zynq / Zynq UltraScale+,
 *     XPAR_XUARTPS_NUM_INSTANCES and STDIN_BASEADDRESS defined):
 *     polls the STDIN UART FIFO, writes with outbyte(), echoes locally.
 *   - Anything else: no default. Define the two hooks in the application
 *     (e.g. for AXI UART Lite or a USB CDC console).
 */

#include "../IConsole.h"
#include "ConsoleLineEditor.h"

extern "C" {
int  paras_console_read_char(void);
void paras_console_write(const char* text, unsigned length);
}

namespace paras {
namespace shell {

/**
 * @brief The IOC shell console on FreeRTOS: characters from
 *        paras_console_read_char() (polled), output through
 *        paras_console_write().
 */
class FreeRTOSConsole : public IConsole
{
public:
    /** @brief pollMs: delay between polls while idle (default 20 ms). */
    explicit FreeRTOSConsole(unsigned pollMs = 20);

    virtual bool readLine(std::string& line);
    virtual void write(const std::string& text);

private:
    ConsoleLineEditor editor_;
    unsigned pollMs_;
};

typedef FreeRTOSConsole RtosConsole;

} // namespace shell
} // namespace paras

#endif
