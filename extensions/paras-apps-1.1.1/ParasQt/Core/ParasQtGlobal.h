/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ParasQtGlobal.h
 * @brief PARASQT_EXPORT: marks ParasQt classes for export when the library is
 *        built and import when an application uses it.
 */
#ifndef PARASQTGLOBAL_H
#define PARASQTGLOBAL_H
#include <QtCore/qglobal.h>
#if defined(PARASQT_LIBRARY)
# define PARASQT_EXPORT Q_DECL_EXPORT
#else
# define PARASQT_EXPORT Q_DECL_IMPORT
#endif
#endif
