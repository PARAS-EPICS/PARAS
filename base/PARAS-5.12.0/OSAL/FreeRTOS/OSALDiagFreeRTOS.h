/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PVA_OSAL_DIAG_FREERTOS_H
#define PVA_OSAL_DIAG_FREERTOS_H
/**
 * @file OSALDiagFreeRTOS.h
 * @brief FreeRTOS diagnostics for the IOC shell: netstat, memstat, tasks.
 */
#include <string>

namespace pva {
namespace osal {
std::string freertosNetworkReport();
std::string freertosMemoryReport();
std::string freertosTaskReport();
} // namespace osal
} // namespace pva

#endif
