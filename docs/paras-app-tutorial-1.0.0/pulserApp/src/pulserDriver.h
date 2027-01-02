// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file pulserDriver.h
 * @brief pulser: a pulse generator, ported from an EPICS asynPortDriver.
 */
#ifndef PULSER_DRIVER_H
#define PULSER_DRIVER_H
namespace paras { class Ioc; }
namespace pulser {
/**
 * @brief Register driver type "pulser" and the st.cmd command pulserConfigure.
 */
bool registerDriver(paras::Ioc& ioc);
}
#endif
