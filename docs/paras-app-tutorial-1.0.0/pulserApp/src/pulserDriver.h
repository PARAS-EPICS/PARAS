// SPDX-License-Identifier: LicenseRef-PARAS
#ifndef PULSER_DRIVER_H
#define PULSER_DRIVER_H
namespace paras { class Ioc; }
namespace pulser {
/* Register driver type "pulser" and the st.cmd command pulserConfigure. */
bool registerDriver(paras::Ioc& ioc);
}
#endif
