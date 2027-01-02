/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file OSALSocketLinux.h
 * @brief Linux socket constructors (OSALSocket.h). createLinuxTcpSocket(fd)
 *        wraps an accepted connection's fd; with -1 the socket is created when
 *        it is first used (listen or connect).
 */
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
