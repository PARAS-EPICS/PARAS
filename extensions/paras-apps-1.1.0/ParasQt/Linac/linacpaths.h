/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef LINACPATHS_H
#define LINACPATHS_H
#include <QString>
/*
 * The directory holding the application's configuration files (Settings.ini,
 * the channel CSV files, Database/...). The application sets it once at
 * start: qputenv("INI_FILE_PATH", ...), as RFControl's main() does from its
 * first command-line argument.
 */
QString getIniFilePath();
#endif // LINACPATHS_H
