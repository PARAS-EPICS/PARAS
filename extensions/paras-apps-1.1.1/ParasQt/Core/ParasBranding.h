/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_BRANDING_H
#define PARAS_BRANDING_H

/**
 * @file ParasBranding.h
 * @brief PARAS branding for every ParasQt application.
 *
 * Nothing to call: linking libParasQtCore is enough. When the QApplication is
 * created the library
 *   - sets the PARAS icon as the application icon (every window, dialog,
 *     message box, the taskbar and Alt-Tab), and
 *   - puts the PARAS badge (tile + name) on every QMainWindow: in the status
 *     bar, unless the window already shows a badge made by createBadge().
 *
 * Clicking the badge opens the licences: PARAS's licence (built in), and,
 * read from paras-thirdparty at run time, the third-party notices and Qt's
 * LGPL, with the Qt version in use, as the LGPL asks of programs that use
 * Qt. paras-thirdparty is looked for in $PARAS_THIRDPARTY, in notices/ next
 * to the program, in ../share/doc/paras-thirdparty, and where it was at
 * build time. Applications may
 * also offer it from their own menu: ParasBranding::showLicences(this).
 *
 * Applications cannot replace or remove it: a later setWindowIcon() (on the
 * application or on a window) is put back to the PARAS icon, and a badge that
 * is hidden or deleted comes back. An application may choose WHERE the badge
 * goes, by placing createBadge() itself (e.g. in a toolbar); then no second
 * one is added.
 */

#include <QIcon>

class QWidget;

namespace ParasBranding
{
/** @brief The PARAS icon (16..256 px). */
QIcon icon();

/**
 * @brief The PARAS badge: tile + "PARAS".
 *
 * Object name "parasBadge". A click on it opens showLicences().
 */
QWidget *createBadge(QWidget *parent, int tileHeight = 24);

/**
 * @brief Dialog with the PARAS licence, the third-party notices and Qt's
 *        licence.
 */
void showLicences(QWidget *parent);
}

/* Link anchor: referenced so the branding is always part of the program. */
extern "C" void parasqt_branding_anchor(void);

#endif
