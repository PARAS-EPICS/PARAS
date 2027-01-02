// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file OSALDiagFreeRTOS.cpp
 * @brief FreeRTOS diagnostics for the IOC shell (netstat, memstat, tasks).
 *
 * Read-only snapshots: safe to run at any time from the console.
 */
#include "OSALDiagFreeRTOS.h"

#include <cstdio>
#include <vector>

#if defined(__NEWLIB__)                 // board images (newlib); not the POSIX simulator
#include <reent.h>
extern "C" {
void __malloc_lock(struct _reent* r);
void __malloc_unlock(struct _reent* r);
}
#endif

extern "C" {
#include "FreeRTOS.h"
#include "task.h"
#include "FreeRTOS_IP.h"
#include "FreeRTOS_Sockets.h"
#include "NetworkBufferManagement.h"
}

namespace pva {
namespace osal {

/**
 * @brief The shell's network report: address, the GEM receive and transmit ring
 *        sizes, and FreeRTOS+TCP's own socket table (FreeRTOS_netstat).
 */
std::string freertosNetworkReport()
{
    char line[200];
    std::string out;
    const unsigned total = static_cast<unsigned>(ipconfigNUM_NETWORK_BUFFER_DESCRIPTORS);
    const unsigned freeNow = static_cast<unsigned>(uxGetNumberOfFreeNetworkBuffers());
    const unsigned lowest = static_cast<unsigned>(uxGetMinimumFreeNetworkBuffers());
    std::snprintf(line, sizeof line,
                  "network buffers: %u free of %u, lowest ever %u, in use %u\n", freeNow, total, lowest,
                  total - freeNow);
    out += line;
#ifdef ipconfigNIC_N_RX_DESC
    std::snprintf(line, sizeof line, "  (the GEM receive ring holds %u, transmit ring up to %u)\n",
                  static_cast<unsigned>(ipconfigNIC_N_RX_DESC), static_cast<unsigned>(ipconfigNIC_N_TX_DESC));
    out += line;
#endif
    out += "  free falling steadily while traffic is constant = buffers not returned (leak);\n"
           "  low but recovering = bursts.\n";
#if (ipconfigUSE_TCP == 1) && (ipconfigHAS_PRINTF != 0)
    out += "socket list follows on the console (printed by the IP task):\n";
    FreeRTOS_netstat();
#endif
    return out;
}

/**
 * @brief Heap: bytes free now and the lowest ever (the margin that is left).
 */
std::string freertosMemoryReport()
{
    char line[160];
    std::snprintf(line, sizeof line, "heap: %lu bytes free, lowest %lu\n",
                  static_cast<unsigned long>(xPortGetFreeHeapSize()),
                  static_cast<unsigned long>(xPortGetMinimumEverFreeHeapSize()));
    std::string out = line;
#if defined(__NEWLIB__)
    /* malloc()/new from several tasks is only safe if newlib's malloc lock
     * really stops the other tasks: check it does. */
    __malloc_lock(_REENT);
    const bool locks = xTaskGetSchedulerState() == taskSCHEDULER_SUSPENDED;
    __malloc_unlock(_REENT);
    out += locks ? "malloc lock: FreeRTOS (thread safe)\n"
                 : "malloc lock: NO-OP - the heap is not thread safe (link without -u __malloc_lock?)\n";
#endif
    return out;
}

/**
 * @brief Every task with its state, priority and unused stack; needs
 *        configUSE_TRACE_FACILITY 1 (otherwise it says so).
 */
std::string freertosTaskReport()
{
#if !defined(configUSE_TRACE_FACILITY) || (configUSE_TRACE_FACILITY == 0)
    /* uxTaskGetSystemState() exists only with configUSE_TRACE_FACILITY 1
     * (the board's FreeRTOSConfig.h sets it; a stock POSIX demo config does
     * not). Build anyway and say what is missing. */
    char line[160];
    std::snprintf(line, sizeof line,
                  "%u task(s); per-task list needs configUSE_TRACE_FACILITY 1 in FreeRTOSConfig.h\n",
                  static_cast<unsigned>(uxTaskGetNumberOfTasks()));
    return line;
#else
    std::vector<TaskStatus_t> tasks(uxTaskGetNumberOfTasks() + 8);
    const UBaseType_t n = uxTaskGetSystemState(tasks.data(), static_cast<UBaseType_t>(tasks.size()), 0);
    std::string out = "task              state     prio  stack free (words)\n";
    for(UBaseType_t k = 0; k < n; ++k)
    {
        const TaskStatus_t& t = tasks[k];
        const char* state = "?";
        switch(t.eCurrentState)
        {
        case eRunning: state = "running"; break;
        case eReady: state = "ready"; break;
        case eBlocked: state = "blocked"; break;
        case eSuspended: state = "suspended"; break;
        case eDeleted: state = "deleted"; break;
        default: break;
        }
        char line[160];
        std::snprintf(line, sizeof line, "%-16s  %-9s %4u  %8lu\n", t.pcTaskName, state,
                      static_cast<unsigned>(t.uxCurrentPriority), static_cast<unsigned long>(t.usStackHighWaterMark));
        out += line;
    }
    return out;
#endif
}

} // namespace osal
} // namespace pva
