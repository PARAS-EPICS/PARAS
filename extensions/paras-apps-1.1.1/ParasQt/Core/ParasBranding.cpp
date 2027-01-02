// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasBranding.cpp
 * @brief ParasBranding implementation (ParasBranding.h): the PARAS icon and
 *        badge applied to every ParasQt program when its QApplication is
 *        created.
 */
#include "ParasBranding.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QStringList>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QMainWindow>
#include <QPointer>
#include <QPushButton>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>
#include <QVariant>
#include <QWidget>
#include <QtGlobal>

/**
 * @brief The resources are in a static library: register them explicitly.
 *
 * Q_INIT_RESOURCE must be used outside any namespace.
 */
static void parasInitBrandingResource()
{
    static bool done = false;
    if (!done) {
        done = true;
        Q_INIT_RESOURCE(parasqt_branding);
    }
}

/** @brief Referenced by ParasPVManager so this file is always linked. */
extern "C" void parasqt_branding_anchor(void) {}

namespace {

const char *const kBadgeName = "parasBadge";

/**
 * @brief Puts the PARAS icon on every window and the PARAS badge in every main
 *        window's status bar; a click on the badge opens the licences.
 */
class BrandingGuard : public QObject
{
public:
    /** @brief A guard with the PARAS icon. */
    explicit BrandingGuard(QObject *parent)
        : QObject(parent), icon_(ParasBranding::icon()) {}

    /** @brief Set the application icon. */
    void applyAppIcon()
    {
        busy_ = true;
        QApplication::setWindowIcon(icon_);
        busy_ = false;
    }

    /**
     * @brief Keep the icon and badge on windows as they are shown; open the
     *        licences on a badge click.
     */
    bool eventFilter(QObject *obj, QEvent *ev) override
    {
        if (busy_)
            return false;

        switch (ev->type()) {
        case QEvent::MouseButtonRelease: {
            // A click on the badge (or on its tile/name) opens the licences.
            QWidget *w = qobject_cast<QWidget *>(obj);
            QWidget *badge = nullptr;
            if (w && w->objectName() == QLatin1String(kBadgeName))
                badge = w;
            else if (w && w->parentWidget() &&
                     w->parentWidget()->objectName() == QLatin1String(kBadgeName))
                badge = w->parentWidget();
            if (badge) {
                ParasBranding::showLicences(badge->window());
                return true;
            }
            break;
        }

        case QEvent::ApplicationWindowIconChange:
            // Someone called QApplication::setWindowIcon(): put PARAS back.
            if (obj == QCoreApplication::instance() &&
                QApplication::windowIcon().cacheKey() != icon_.cacheKey()) {
                applyAppIcon();
                return true;     // the restore already informed every window
            }
            break;

        case QEvent::WindowIconChange: {
            // Someone called setWindowIcon() on a window.
            QWidget *w = qobject_cast<QWidget *>(obj);
            if (w && w->isWindow())
                enforceWindowIcon(w);
            break;
        }

        case QEvent::Show: {
            QWidget *w = qobject_cast<QWidget *>(obj);
            if (w && w->isWindow()) {
                enforceWindowIcon(w);
                if (QMainWindow *mw = qobject_cast<QMainWindow *>(w))
                    ensureBadge(mw);
            }
            break;
        }

        case QEvent::Hide: {
            // The badge, or a bar holding it (status bar, toolbar), was hidden
            // while its window stays open: show it again.
            QWidget *w = qobject_cast<QWidget *>(obj);
            const bool bar = qobject_cast<QStatusBar *>(obj) != nullptr ||
                             qobject_cast<QToolBar *>(obj) != nullptr;
            if (w && !w->isWindow() &&
                (w->objectName() == QLatin1String(kBadgeName) ||
                 (bar && w->findChild<QWidget *>(QLatin1String(kBadgeName)) != nullptr))) {
                QPointer<QWidget> p(w);
                QTimer::singleShot(0, this, [p]() {
                    if (p && p->window()->isVisible() && !p->isVisible())
                        p->show();
                });
            }
            break;
        }

        default:
            break;
        }
        return false;
    }

private:
    /** @brief Set the PARAS icon on `w` if it has another. */
    void enforceWindowIcon(QWidget *w)
    {
        if (w->windowIcon().cacheKey() == icon_.cacheKey())
            return;
        busy_ = true;
        w->setWindowIcon(icon_);
        busy_ = false;
    }

    /** @brief Add the badge to `mw`'s status bar (again if it was deleted). */
    void ensureBadge(QMainWindow *mw)
    {
        QWidget *badge = mw->findChild<QWidget *>(QLatin1String(kBadgeName));
        if (badge == nullptr) {
            QStatusBar *bar = mw->statusBar();     // creates one if needed
            badge = ParasBranding::createBadge(bar, 18);
            bar->addPermanentWidget(badge);
        }
        if (!badge->property("parasWatched").toBool()) {
            badge->setProperty("parasWatched", true);
            // Deleted while the window lives on: add a new one.
            QPointer<QMainWindow> window(mw);
            connect(badge, &QObject::destroyed, this, [this, window]() {
                QTimer::singleShot(0, this, [this, window]() {
                    if (window && !QCoreApplication::closingDown())
                        ensureBadge(window);
                });
            });
        }
    }

    QIcon icon_;
    bool busy_ = false;
};

/** @brief At application start: install the guard (GUI programs only). */
void parasBrandingStartup()
{
    parasInitBrandingResource();
    QApplication *app = qobject_cast<QApplication *>(QCoreApplication::instance());
    if (app == nullptr)
        return;                  // console program: nothing to brand
    BrandingGuard *guard = new BrandingGuard(app);
    app->installEventFilter(guard);
    guard->applyAppIcon();
}

} // namespace

/** @brief Brand the application when it starts (parasBrandingStartup()). */
Q_COREAPP_STARTUP_FUNCTION(parasBrandingStartup)

namespace ParasBranding {

/** @brief The PARAS icon, loaded once. */
QIcon icon()
{
    parasInitBrandingResource();
    static const QIcon cached = []() {
        QIcon i;
        for (int size : {16, 32, 48, 64, 128, 256})
            i.addFile(QStringLiteral(":/parasqt/paras-icon-%1.png").arg(size), QSize(size, size));
        return i;
    }();
    return cached;
}

QWidget *createBadge(QWidget *parent, int tileHeight)
{
    QWidget *badge = new QWidget(parent);
    badge->setObjectName(QLatin1String(kBadgeName));
    badge->setToolTip(QStringLiteral("PARAS - click for licences"));
    badge->setCursor(Qt::PointingHandCursor);
    QHBoxLayout *layout = new QHBoxLayout(badge);
    layout->setContentsMargins(4, 0, 8, 0);
    layout->setSpacing(4);

    QLabel *tile = new QLabel(badge);
    tile->setPixmap(icon().pixmap(tileHeight, tileHeight));
    layout->addWidget(tile);

    QLabel *name = new QLabel(QStringLiteral("PARAS"), badge);
    name->setStyleSheet(QStringLiteral(
        "color:#b07800; font-weight:bold; font-size:13pt; letter-spacing:1px;"));
    layout->addWidget(name);
    return badge;
}

static QString parasResourceText(const QString &name)
{
    QFile f(QStringLiteral(":/parasqt/licences/") + name);
    if (!f.open(QIODevice::ReadOnly))
        return QStringLiteral("(%1 not found in this build)").arg(name);
    return QString::fromUtf8(f.readAll());
}

#ifndef PARASQT_THIRDPARTY_DIR
#define PARASQT_THIRDPARTY_DIR ""
#endif

/* paras-thirdparty (or a notices/ folder made from it): the folder holding
 * THIRD_PARTY_NOTICES.md and licenses/, or an empty string. */
static QString parasThirdPartyDir()
{
    const QString app = QCoreApplication::applicationDirPath();
    QStringList candidates;
    candidates << QString::fromLocal8Bit(qgetenv("PARAS_THIRDPARTY"))
               << app + QStringLiteral("/notices")
               << app + QStringLiteral("/../notices")
               << app + QStringLiteral("/../share/doc/paras-thirdparty")
               << QString::fromUtf8(PARASQT_THIRDPARTY_DIR);
    for (const QString &d : candidates)
        if (!d.isEmpty() && QFile::exists(d + QStringLiteral("/THIRD_PARTY_NOTICES.md")))
            return QDir(d).absolutePath();
    return QString();
}

static QString parasThirdPartyText(const QString &dir, const QString &name, const QString &missing)
{
    QFile f(dir + QLatin1Char('/') + name);
    if (dir.isEmpty() || !f.open(QIODevice::ReadOnly))
        return missing;
    return QString::fromUtf8(f.readAll());
}

static QTextBrowser *parasLicenceText(QWidget *parent, const QString &text, bool markdown)
{
    QTextBrowser *b = new QTextBrowser(parent);
    b->setOpenExternalLinks(true);
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
    if (markdown)
        b->setMarkdown(text);
    else
        b->setPlainText(text);
#else
    Q_UNUSED(markdown);
    b->setPlainText(text);
#endif
    return b;
}

void showLicences(QWidget *parent)
{
    parasInitBrandingResource();
    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("PARAS - licences"));
    dialog.resize(820, 600);
    QVBoxLayout *layout = new QVBoxLayout(&dialog);

    QTabWidget *tabs = new QTabWidget(&dialog);
    tabs->addTab(parasLicenceText(tabs,
                     parasResourceText(QStringLiteral("COPYRIGHT")) + QStringLiteral("\n") +
                     parasResourceText(QStringLiteral("LICENSE")), false),
                 QStringLiteral("PARAS"));
    const QString tp = parasThirdPartyDir();
    const QString notFound = QStringLiteral(
        "paras-thirdparty was not found (set PARAS_THIRDPARTY, or put the notices/ folder of a "
        "PARAS release next to this program). Qt is used under the GNU LGPL version 3: "
        "https://www.gnu.org/licenses/lgpl-3.0.html");
    tabs->addTab(parasLicenceText(tabs, parasThirdPartyText(tp, QStringLiteral("THIRD_PARTY_NOTICES.md"), notFound),
                                  !tp.isEmpty()),
                 QStringLiteral("Third-party notices"));
    const QString qtNote = QStringLiteral(
        "This program uses the Qt toolkit, version %1 (run time; built with %2), "
        "under the GNU Lesser General Public License version 3. Qt is linked "
        "dynamically: you may replace the Qt libraries with another (for example a "
        "modified) build of the same Qt version. Qt source code: https://download.qt.io/\n\n")
        .arg(QString::fromLatin1(qVersion()), QString::fromLatin1(QT_VERSION_STR));
    tabs->addTab(parasLicenceText(tabs, qtNote + parasThirdPartyText(tp, QStringLiteral("licenses/LGPL-3.0.txt"),
                                                                      notFound), false),
                 QStringLiteral("Qt (LGPL-3.0)"));
    tabs->addTab(parasLicenceText(tabs, parasThirdPartyText(tp, QStringLiteral("licenses/GPL-3.0.txt"), notFound),
                                  false),
                 QStringLiteral("GPL-3.0 (referenced by the LGPL)"));
    layout->addWidget(tabs);

    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    QPushButton *aboutQt = buttons->addButton(QStringLiteral("About Qt"), QDialogButtonBox::ActionRole);
    QObject::connect(aboutQt, &QPushButton::clicked, &dialog, []() { QApplication::aboutQt(); });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec();
}

} // namespace ParasBranding
