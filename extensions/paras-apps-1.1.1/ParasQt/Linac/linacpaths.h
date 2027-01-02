/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file linacpaths.h
 * @brief Where the Linac application finds its configuration files
 *        (Settings.ini, the channel CSV files, Database/).
 */
#ifndef LINACPATHS_H
#define LINACPATHS_H
#include <QString>
/**
 * @brief The directory holding the application's configuration files
 *        (Settings.ini, the channel CSV files, Database/...).
 *
 * The application sets it once at start: qputenv("INI_FILE_PATH", ...), as
 * RFControl's main() does from its first command-line argument.
 */
QString getIniFilePath();
#endif // LINACPATHS_H
