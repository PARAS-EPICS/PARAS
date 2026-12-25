/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARASQTGLOBAL_H
#define PARASQTGLOBAL_H
#include <QtCore/qglobal.h>
#if defined(PARASQT_LIBRARY)
# define PARASQT_EXPORT Q_DECL_EXPORT
#else
# define PARASQT_EXPORT Q_DECL_IMPORT
#endif
#endif
