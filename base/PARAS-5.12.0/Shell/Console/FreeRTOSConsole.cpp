// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file FreeRTOSConsole.cpp
 * @brief IOC shell console for an RTOS: FreeRTOS and uC/OS-III (RtosConsole is
 *        the same class).
 *
 * Implements FreeRTOSConsole.h.
 */
#include "FreeRTOSConsole.h"

#include "../../PVA/PVALog.h"

#include "../../OSAL/OSALTask.h"     /* sleepMilliseconds(): kernel delay */

/* ------------------------------------------------------------------------
 * Default character source / sink (weak: an application definition of
 * paras_console_read_char / paras_console_write replaces these).
 * ---------------------------------------------------------------------- */

/* __ZEPHYR__: Zephyr's native_sim is compiled by the host compiler, so
 * __linux__ is set there too, but stdin is not Zephyr's console; the Zephyr
 * application defines the hooks (Demo/PVAServerDemo/zephyr/src). */
#if (defined(__linux__) || defined(__APPLE__)) && !defined(__ZEPHYR__)

/* FreeRTOS or uC/OS-III POSIX simulator: the "board" is a Linux process. poll() with a
 * zero timeout never blocks, so the scheduler keeps running. stdin is not
 * switched to O_NONBLOCK, which would leak into the parent shell. */
#include <poll.h>
#include <unistd.h>

#define PARAS_CONSOLE_DEFAULT_BACKEND 1
#ifndef PARAS_CONSOLE_ECHO
#define PARAS_CONSOLE_ECHO 0          /* the terminal echoes in cooked mode */
#endif

extern "C" __attribute__((weak)) int paras_console_read_char(void)
{
    struct pollfd fd;
    fd.fd = 0;
    fd.events = POLLIN;
    fd.revents = 0;
    if(::poll(&fd, 1, 0) <= 0)
        return -1;
    if(fd.revents & (POLLERR | POLLNVAL))
        return -2;
    unsigned char c = 0;
    const ssize_t n = ::read(0, &c, 1);
    if(n == 1)
        return c;
    return n == 0 ? -2 : -1;           /* 0 = end of input (e.g. piped file) */
}

extern "C" __attribute__((weak)) void paras_console_write(const char* text, unsigned length)
{
    while(length > 0)
    {
        const ssize_t n = ::write(1, text, length);
        if(n <= 0)
            return;
        text += n;
        length -= static_cast<unsigned>(n);
    }
}

#elif defined(__has_include)
#  if __has_include("xparameters.h")
#    include "xparameters.h"
#    if defined(XPAR_XUARTPS_NUM_INSTANCES) && defined(STDIN_BASEADDRESS)
#      include "xuartps_hw.h"

/**
 * @brief Xilinx standalone BSP, PS UART (Zynq-7000 / Zynq UltraScale+): poll
 *        the STDIN UART's receive FIFO; write through the BSP's outbyte().
 */
#      define PARAS_CONSOLE_DEFAULT_BACKEND 1
#      ifndef PARAS_CONSOLE_ECHO
#        define PARAS_CONSOLE_ECHO 1      /* serial terminals do not echo */
#      endif

extern "C" void outbyte(char c);

extern "C" __attribute__((weak)) int paras_console_read_char(void)
{
    if(!XUartPs_IsReceiveData(STDIN_BASEADDRESS))
        return -1;
    return static_cast<int>(XUartPs_ReadReg(STDIN_BASEADDRESS, XUARTPS_FIFO_OFFSET) & 0xFFu);
}

extern "C" __attribute__((weak)) void paras_console_write(const char* text, unsigned length)
{
    for(unsigned i = 0; i < length; ++i)
        outbyte(text[i]);
}

#    endif
#  endif
#endif

#ifndef PARAS_CONSOLE_DEFAULT_BACKEND
/* No default for this target: the application must define
 * paras_console_read_char() and paras_console_write() (see
 * FreeRTOSConsole.h). Linking fails with an undefined reference if not. */
#endif

#ifndef PARAS_CONSOLE_ECHO
#define PARAS_CONSOLE_ECHO 1
#endif

namespace paras {
namespace shell {

FreeRTOSConsole::FreeRTOSConsole(unsigned pollMs)
    : editor_(256, PARAS_CONSOLE_ECHO != 0),
      pollMs_(pollMs == 0 ? 1 : pollMs)
{
}

/**
 * @brief A line from the console UART, echoed and edited by the line editor;
 *        longer lines are cut at 256 characters.
 *
 * At the end of input a last unterminated line is still returned.
 */
bool FreeRTOSConsole::readLine(std::string& line)
{
    std::string echo;
    for(;;)
    {
        const int c = paras_console_read_char();

        if(c == -2)
        {
            /* End of input: hand over a last unterminated line first. */
            if(!editor_.pending().empty() && editor_.feed('\n', line, echo))
                return true;
            return false;
        }

        if(c < 0)
        {
            pva::osal::sleepMilliseconds(pollMs_);   /* yields to other tasks */
            continue;
        }

        const bool complete = editor_.feed(static_cast<char>(c), line, echo);
        if(!echo.empty())
            write(echo);
        if(complete)
        {
            if(editor_.lastLineOverflowed())
                write("Line too long; truncated to 256 characters\n");
            return true;
        }
    }
}

/**
 * @brief Output under the log lock (prompts and log lines never interleave),
 *        with CR LF line ends for serial terminals.
 */
void FreeRTOSConsole::write(const std::string& text)
{
    /* Same lock as PVA_LOG, so prompts and log lines do not interleave. */
    pva::osal::LogGuard lock(g_logMutex);

    /* Serial terminals need CR LF. */
#if PARAS_CONSOLE_ECHO
    std::string out;
    out.reserve(text.size() + 8);
    for(std::size_t i = 0; i < text.size(); ++i)
    {
        if(text[i] == '\n' && (i == 0 || text[i - 1] != '\r'))
            out += '\r';
        out += text[i];
    }
    paras_console_write(out.data(), static_cast<unsigned>(out.size()));
#else
    paras_console_write(text.data(), static_cast<unsigned>(text.size()));
#endif
}

} // namespace shell
} // namespace paras
