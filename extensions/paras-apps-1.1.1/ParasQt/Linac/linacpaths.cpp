// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file linacpaths.cpp
 * @brief linacpaths.h implementation.
 */
#include "linacpaths.h"
#include <QByteArray>
#include <QtGlobal>

/** @brief Moved here from RFControl's main.cpp: the LINAC widgets use it. */
QString getIniFilePath()
{
    QByteArray value = qgetenv("INI_FILE_PATH");
    QString iniFilePath=value.constData();
    return iniFilePath;
}
