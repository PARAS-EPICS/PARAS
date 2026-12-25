/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PVA_OSAL_SOCKET_LINUX_H
#define PVA_OSAL_SOCKET_LINUX_H

#include "OSALSocket.h"

namespace pva {
namespace osal {

ITcpSocket* createLinuxTcpSocket(int fd = -1);
IUdpSocket* createLinuxUdpSocket();

} // namespace osal
} // namespace pva

#endif // PVA_OSAL_SOCKET_LINUX_H
