/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_FRAMEWORK_H
#define PARAS_FRAMEWORK_H
/**
 * @file ParasFramework.h
 * @brief PARAS-FRAMEWORK umbrella header for applications and support modules.
 *
 *   #include \<paras/ParasFramework.h>
 *
 * Applications:   paras::Ioc, paras::iocMain()            (ParasIoc.h)
 * Modules:        PARAS_MODULE(), DeviceSupport, PVRecord  (ParasModule.h,
 *                 DeviceSupport.h, PVRecord.h)
 * Version:        PARAS_VERSION ("4.8.0"), PARAS_VERSION_MAJOR/MINOR/PATCH,
 *                 PARAS_FRAMEWORK_VERSION_AT_LEAST(4, 8, 0)
 * Configuration:  paras_config.h: PARAS_PROTO_PVA, PARAS_PROTO_CA, PARAS_SHELL,
 *                 PARAS_RECORD_*, PARAS_DEVICE_* as the framework was built
 *
 * Stability (see docs/FRAMEWORK.md): the names in ParasIoc.h, ParasModule.h,
 * DeviceSupport.h and RecordSupport.h are the public API and change only in a
 * new MAJOR version; the other installed headers are needed to implement
 * device support but may change in a MINOR version.
 */
#include "paras_config.h"
#include "ParasIoc.h"
#include "ParasModule.h"
#include "DeviceSupport.h"
#include "RecordSupport.h"

#define PARAS_FRAMEWORK_VERSION_AT_LEAST(major, minor, patch)                         \
    (PARAS_VERSION_MAJOR > (major) ||                                                 \
     (PARAS_VERSION_MAJOR == (major) && (PARAS_VERSION_MINOR > (minor) ||             \
      (PARAS_VERSION_MINOR == (minor) && PARAS_VERSION_PATCH >= (patch)))))

#endif // PARAS_FRAMEWORK_H
