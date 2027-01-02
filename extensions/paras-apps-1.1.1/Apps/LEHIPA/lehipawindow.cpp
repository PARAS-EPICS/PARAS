// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file lehipawindow.cpp
 * @brief Implementation of lehipawindow.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "lehipawindow.h"
#include "ParasBranding.h"
#include <Table/tablewidget.h>
#include <Meter/meterpanel.h>
#include <AnalogControl/analogcontrolpanel.h>
#include <Lts/ltseditor.h>
#include <Vacuum/vacuumgraph.h>
#include "ParasPVManager.h"
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPixmap>
#include <QProcess>
#include <QScreen>
#include <QScrollArea>
#include <QSplitter>
#include <QTimer>
#include <QGuiApplication>
#include <QSettings>
#include <QSpinBox>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>

/**
 * @brief The console for the configuration in `configDir`, instance `instance`,
 *        in operator or monitor mode.
 */
LehipaWindow::LehipaWindow(const QString &configDir, int instance, bool monitorMode, QWidget *parent)
    : QMainWindow(parent), m_dir(configDir), m_instance(instance), m_monitor(false),
      m_table(nullptr), m_sliders(nullptr), m_lts(nullptr), m_vacuum(nullptr)
{
    m_titleBase = setting("WINDOW_TITLE", "LEHIPA Operator Console");

    m_tabs = new QTabWidget(this);
    m_tabs->addTab(buildTableTab(), tr("Table"));
    const QString vacFile = m_dir + "/Database/VacuumSettings.ini";
    if (QFileInfo(vacFile).isReadable()) {
        m_vacuum = new VacuumGraph(vacFile, m_tabs);
        m_tabs->addTab(m_vacuum, tr("Vacuum Graph"));
    }
    setCentralWidget(m_tabs);
    buildMenus();

    connect(ParasPVManager::shared(), &ParasPVManager::pvWriteCompleted, this, &LehipaWindow::onWriteCompleted);
    qApp->installEventFilter(this);

    const int start = setting("START_PAGE", "0").toInt();
    m_pageSpin->setValue(qBound(0, start, qMax(0, m_table->pageCount() - 1)));
    setPage(m_pageSpin->value());
    const bool monitor = monitorMode || setting("START_MODE").trimmed().toUpper() == "MONITOR";
    setMonitorMode(monitor);
    (monitor ? m_monitorAction : m_controlAction)->setChecked(true);
}

/** @brief Setting `key` of Settings.ini, or `fallback`. */
QString LehipaWindow::setting(const QString &key, const QString &fallback) const
{
    QSettings s(m_dir + "/Settings.ini", QSettings::IniFormat);
    const QVariant v = s.value(key);
    if (!v.isValid()) return fallback;
    if (v.type() == QVariant::StringList) return v.toStringList().join(", ");   // unquoted value with commas
    return v.toString();
}

/**
 * @brief Wrap a panel so it scrolls instead of forcing the window taller/wider
 *        than the screen when there is not enough room for it.
 */
static QScrollArea *scrollable(QWidget *w, bool horizontal)
{
    QScrollArea *a = new QScrollArea;
    a->setWidget(w);
    a->setWidgetResizable(true);
    a->setFrameShape(QFrame::NoFrame);
    a->setHorizontalScrollBarPolicy(horizontal ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    a->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    return a;
}

/** @brief The main tab: the paged PV table. */
QWidget *LehipaWindow::buildTableTab()
{
    /*
     * Everything follows the screen: the table, the meter panels and the
     * slider tabs sit in splitters sized from the available screen area
     * (designed for 1920x1080 and scaled from it), and each part scrolls
     * rather than pushing the window past the screen edge. The operator can
     * drag the splitter handles; the sizes are remembered per screen size.
     */
    const QRect avail = availableScreen();
    const double sx = avail.width() / 1920.0, sy = avail.height() / 1040.0;

    m_table = new TableWidget;
    m_table->setupPages();
    m_table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_table->setMinimumSize(300, 150);
    connect(m_table, &TableWidget::pageChanged, this, [this](int p) {
        if (m_pageSpin->value() != p) m_pageSpin->setValue(p);
    });

    // table | meter panel 0 | meter panel 1
    m_topSplit = new QSplitter(Qt::Horizontal);
    m_topSplit->setChildrenCollapsible(false);
    m_topSplit->addWidget(m_table);
    const int panels = qBound(0, setting("NUMBER_OF_METER_PANELS", "2").toInt(), 4);
    const int designWidth = setting("METER_PANEL_WIDTH", "240").toInt();
    const int meterWidth = qBound(150, int(designWidth * sx), designWidth + 80);
    QList<int> topSizes;
    topSizes << avail.width() - panels * (meterWidth + 8);
    for (int i = 0; i < panels; ++i) {
        MeterPanel *mp = new MeterPanel(i);
        m_meters << mp;
        QScrollArea *sa = scrollable(mp, false);
        sa->setMinimumWidth(140);
        m_meterAreas << sa;
        m_topSplit->addWidget(sa);
        m_topSplit->setStretchFactor(1 + i, 0);
        topSizes << meterWidth;
    }
    m_topSplit->setStretchFactor(0, 1);
    m_topSplit->setSizes(topSizes);

    m_bottomTabs = new QTabWidget;
    m_sliders = new AnalogControlPanel;
    connect(this, SIGNAL(scanCode(int)), m_sliders, SIGNAL(scanCode(int)));
    m_bottomTabs->addTab(scrollable(m_sliders, true), tr("Sliders"));
    m_bottomTabs->tabBar()->setTabToolTip(0, tr("Analog Control Sliders"));
    if (setting("SHOW_LTS", "YES").trimmed().toUpper() != "NO") {
        m_lts = new LtsEditor(m_dir + "/Settings.ini");
        connect(m_lts, &LtsEditor::message, this, &LehipaWindow::showStatus);
        const int i = m_bottomTabs->addTab(scrollable(m_lts, true), tr("LTS"));
        m_bottomTabs->tabBar()->setTabToolTip(i, m_lts->toolTipText());
    }
    m_bottomTabs->setMinimumHeight(80);

    // (table + meters) over (Sliders / LTS)
    m_mainSplit = new QSplitter(Qt::Vertical);
    m_mainSplit->setChildrenCollapsible(false);
    m_mainSplit->addWidget(m_topSplit);
    m_mainSplit->addWidget(m_bottomTabs);
    m_mainSplit->setStretchFactor(0, 1);
    m_mainSplit->setStretchFactor(1, 0);
    (void)sy;
    m_mainSplit->setSizes(QList<int>() << qMax(200, avail.height() - 110 - slidersHeight()) << slidersHeight());
    connect(m_topSplit, &QSplitter::splitterMoved, this, [this]() { m_layoutDragged = true; });
    connect(m_mainSplit, &QSplitter::splitterMoved, this, [this]() { m_layoutDragged = true; });

    restoreLayout();

    // Once the window is maximized its real height is known: give the sliders
    // exactly what they need (unless the operator has dragged the handles).
    QTimer::singleShot(300, this, [this]() {
        if (m_layoutDragged) return;
        const int total = m_mainSplit->height();
        const int bottom = qMin(slidersHeight(), total - 150);
        m_mainSplit->setSizes(QList<int>() << total - bottom << bottom);
    });

    QWidget *page = new QWidget;
    QVBoxLayout *v = new QVBoxLayout(page);
    v->setContentsMargins(2, 2, 2, 2);
    v->addWidget(m_mainSplit);
    return page;
}

/** @brief The screen area the window may use. */
QRect LehipaWindow::availableScreen() const
{
    QScreen *sc = screen();
    if (!sc) sc = QGuiApplication::primaryScreen();
    return sc ? sc->availableGeometry() : QRect(0, 0, 1920, 1040);
}

/** @brief The key of the saved layout: the screen size. */
QString LehipaWindow::layoutKey() const
{
    const QRect a = availableScreen();
    return QString("layout2/%1x%2/").arg(a.width()).arg(a.height());
}

/** @brief Restore the splitter positions saved for this screen size. */
void LehipaWindow::restoreLayout()
{
    QSettings user("LEHIPA", "LEHIPA_GUI");
    const QByteArray top = user.value(layoutKey() + "top").toByteArray();
    const QByteArray main = user.value(layoutKey() + "main").toByteArray();
    if (!top.isEmpty()) m_topSplit->restoreState(top);
    if (!main.isEmpty()) m_mainSplit->restoreState(main);
    m_layoutDragged = !top.isEmpty() || !main.isEmpty();
}

/** @brief Save the splitter positions the operator dragged. */
void LehipaWindow::saveLayout()
{
    if (!m_layoutDragged) return;   // only what the operator set by dragging is kept
    QSettings user("LEHIPA", "LEHIPA_GUI");
    user.setValue(layoutKey() + "top", m_topSplit->saveState());
    user.setValue(layoutKey() + "main", m_mainSplit->saveState());
}

/** @brief The menus: page, mode, view and help. */
void LehipaWindow::buildMenus()
{
    // "Page: [n]" at the left of the menu bar, as on the console.
    QWidget *pageBox = new QWidget(menuBar());
    QHBoxLayout *ph = new QHBoxLayout(pageBox);
    ph->setContentsMargins(6, 0, 10, 0);
    QLabel *pl = new QLabel(tr("<b>Page :</b>"), pageBox);
    m_pageSpin = new QSpinBox(pageBox);
    m_pageSpin->setRange(0, qMax(0, m_table->pageCount() - 1));
    m_pageSpin->setFixedWidth(48);
    m_pageSpin->setToolTip(tr("Table page"));
    ph->addWidget(pl);
    ph->addWidget(m_pageSpin);
    menuBar()->setCornerWidget(pageBox, Qt::TopLeftCorner);
    connect(m_pageSpin, SIGNAL(valueChanged(int)), this, SLOT(setPage(int)));

    QMenu *file = menuBar()->addMenu(tr("&File"));
    file->addAction(tr("Save &screenshot"), this, &LehipaWindow::saveScreenshot, QKeySequence("Ctrl+P"));
    file->addSeparator();
    file->addAction(tr("E&xit"), this, &QWidget::close, QKeySequence("Ctrl+Q"));

    QMenu *set = menuBar()->addMenu(tr("&Setting"));
    set->addAction(tr("Reset meters to defaults"), this, [this]() {
        for (MeterPanel *mp : m_meters) mp->resetToDefaults();
    });
    set->addAction(tr("Configuration folder..."), this, [this]() {
        QMessageBox::information(this, tr("Configuration"),
                                 tr("Settings are read from\n%1\n\nSettings.ini, Ai/Ao Channel Settings.csv,\n"
                                    "Database/TableDataBase.ini, Database/VacuumSettings.ini").arg(QDir(m_dir).absolutePath()));
    });

    QMenu *help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&Manual"), this, &LehipaWindow::openHelp, QKeySequence::HelpContents);
    help->addAction(tr("Keys"), this, [this]() {
        QMessageBox::information(this, tr("Keys"),
            tr("Ctrl+PgUp / Ctrl+PgDown  previous / next table page\nCtrl+P  save a screenshot\n"
               "F11  full screen\nCtrl+Q  exit"));
    });

    QMenu *about = menuBar()->addMenu(tr("&About"));
    about->addAction(tr("About LEHIPA"), this, &LehipaWindow::showAbout);
    about->addAction(tr("Contributors"), this, &LehipaWindow::showContributors);
    about->addAction(tr("About Qt"), qApp, &QApplication::aboutQt);
    about->addAction(tr("Licences"), this, [this]() { ParasBranding::showLicences(this); });

    QMenu *pageMenu = menuBar()->addMenu(tr("&Page"));
    pageMenu->addAction(tr("Previous page"), this, [this]() { m_pageSpin->stepDown(); }, QKeySequence("Ctrl+PgUp"));
    pageMenu->addAction(tr("Next page"), this, [this]() { m_pageSpin->stepUp(); }, QKeySequence("Ctrl+PgDown"));
    pageMenu->addSeparator();
    m_pageGroup = new QActionGroup(this);
    for (int i = 0; i < m_table->pageCount(); ++i) {
        QString name = m_table->pageTitle(i).trimmed();
        if (name.isEmpty()) name = tr("Page %1").arg(i);
        QAction *a = pageMenu->addAction(QString("%1  %2").arg(i).arg(name));
        a->setCheckable(true);
        m_pageGroup->addAction(a);
        m_pageActions << a;
        connect(a, &QAction::triggered, this, [this, i]() { m_pageSpin->setValue(i); });
    }

    QMenu *user = menuBar()->addMenu(tr("&User"));
    QActionGroup *modes = new QActionGroup(this);
    m_controlAction = user->addAction(tr("Control mode"));
    m_monitorAction = user->addAction(tr("Monitor mode (read only)"));
    for (QAction *a : {m_controlAction, m_monitorAction}) { a->setCheckable(true); modes->addAction(a); }
    connect(m_controlAction, &QAction::triggered, this, [this]() { setMonitorMode(false); });
    connect(m_monitorAction, &QAction::triggered, this, [this]() { setMonitorMode(true); });

    QMenu *opt = menuBar()->addMenu(tr("&Option"));
    m_metersAction = opt->addAction(tr("Show meter panels"));
    m_metersAction->setCheckable(true);
    m_metersAction->setChecked(true);
    connect(m_metersAction, &QAction::toggled, this, [this](bool on) { for (QWidget *w : m_meterAreas) w->setVisible(on); });
    QAction *sliders = opt->addAction(tr("Show sliders"));
    sliders->setCheckable(true);
    sliders->setChecked(true);
    connect(sliders, &QAction::toggled, m_bottomTabs, &QWidget::setVisible);
    opt->addAction(tr("Fit to screen"), this, &LehipaWindow::fitToScreen);
    QAction *full = opt->addAction(tr("Full screen"));
    full->setCheckable(true);
    full->setShortcut(QKeySequence("F11"));
    connect(full, &QAction::toggled, this, [this](bool on) { on ? showFullScreen() : showMaximized(); });

    m_modeLabel = new QLabel(this);
    m_pageName = new QLabel(this);
    statusBar()->addPermanentWidget(m_pageName);
    statusBar()->addPermanentWidget(m_modeLabel);
}

/** @brief Show table page `page`. */
void LehipaWindow::setPage(int page)
{
    if (!m_table || page < 0 || page >= m_table->pageCount()) return;
    m_table->onSpinboxValueChange(page);
    if (page < m_pageActions.size()) m_pageActions.at(page)->setChecked(true);
    m_pageName->setText(tr("Page %1: %2").arg(page).arg(m_table->pageTitle(page).trimmed()));
}

/** @brief Switch monitor mode (no writes) on or off. */
void LehipaWindow::setMonitorMode(bool monitor)
{
    m_monitor = monitor;
    ParasPVManager::shared()->setWritesEnabled(!monitor);
    if (m_sliders) m_sliders->setEnabled(!monitor);
    if (m_lts) m_lts->setEnabled(!monitor);
    m_modeLabel->setText(monitor ? tr("<b><font color=darkorange>MONITOR MODE: writes disabled</font></b>")
                                 : tr("<b><font color=darkgreen>CONTROL MODE</font></b>"));
    updateTitle();
}

/** @brief The title: mode and instance number. */
void LehipaWindow::updateTitle()
{
    setWindowTitle(QString("%1-%2 Mode, Instance Number -%3")
                       .arg(m_titleBase, m_monitor ? tr("Monitor") : tr("Control")).arg(m_instance));
}

/** @brief Save a screenshot to SCREEN_SHOT_FILE_PATH. */
void LehipaWindow::saveScreenshot()
{
    QString dir = setting("SCREEN_SHOT_FILE_PATH").trimmed();
    if (dir.startsWith("~")) dir.replace(0, 1, QDir::homePath());
    if (dir.isEmpty() || !QFileInfo(dir).isDir() || !QFileInfo(dir).isWritable()) dir = QDir::homePath();
    const QString file = QDir(dir).filePath(QString("LEHIPA_%1.png")
                                                .arg(QDateTime::currentDateTime().toString("yyyyMMdd_hhmmss")));
    if (grab().save(file)) showStatus(tr("Screenshot saved: %1").arg(file));
    else QMessageBox::warning(this, tr("Screenshot"), tr("Could not write %1").arg(file));
}

/** @brief Open the help file. */
void LehipaWindow::openHelp()
{
    const QString reader = setting("HELP_FILE_READER", "xdg-open").trimmed();
    QString file = setting("HELP_FILE").trimmed();
    if (!file.isEmpty() && QFileInfo(file).isRelative()) file = QDir(m_dir).filePath(file);
    if (file.isEmpty() || !QFileInfo(file).isReadable()) {
        QMessageBox::information(this, tr("Help"), tr("No help file configured (HELP_FILE in Settings.ini)."));
        return;
    }
    if (!QProcess::startDetached(reader, QStringList() << file))
        QMessageBox::warning(this, tr("Help"), tr("Could not start %1").arg(reader));
}

/** @brief Show the About text. */
void LehipaWindow::showAbout()
{
    QString text = setting("ABOUT_LEHIPA", setting("ABOUT_APPLICATION"));
    text.replace("\\n", "<br>").replace("\n", "<br>");
    QMessageBox box(this);
    box.setWindowTitle(tr("About LEHIPA"));
    box.setIconPixmap(QPixmap(":/IMAGES/paras-icon-64.png"));
    box.setTextFormat(Qt::RichText);
    box.setText(text + tr("<br><br>Operator console on the PARAS native client (ParasQt %1).")
                           .arg(QApplication::applicationVersion()));
    box.exec();
}

/** @brief Show the contributors. */
void LehipaWindow::showContributors()
{
    QMessageBox::about(this, tr("Contributors"), setting("ABOUT_CONTRIBUTORS"));
}

/** @brief Show `text` in the status bar for 6 s. */
void LehipaWindow::showStatus(const QString &text) { statusBar()->showMessage(text, 6000); }

/** @brief Report a failed write. */
void LehipaWindow::onWriteCompleted(const QString &pv, bool ok, const QString &message)
{
    if (!ok) showStatus(tr("Write to %1 failed: %2").arg(pv, message));
}

/** @brief Report each key press's scan code (for the keyboard shortcuts). */
bool LehipaWindow::eventFilter(QObject *obj, QEvent *event)
{
    // Each key press is seen once, on its way into the top-level window.
    if (event->type() == QEvent::KeyPress && obj->inherits("QWindow") && isActiveWindow())
        emit scanCode(int(static_cast<QKeyEvent *>(event)->nativeScanCode()));
    return QMainWindow::eventFilter(obj, event);
}

/** @brief Ask before closing unless CONFIRM_EXIT is NO. */
void LehipaWindow::closeEvent(QCloseEvent *event)
{
    if (setting("CONFIRM_EXIT", "YES").trimmed().toUpper() != "NO" &&
        QMessageBox::question(this, tr("Exit"), tr("Close the LEHIPA operator console?")) != QMessageBox::Yes) {
        event->ignore();
        return;
    }
    saveLayout();
    event->accept();
}

/** @brief Forget the dragged layout for this screen and lay out again. */
void LehipaWindow::fitToScreen()
{
    // Forget the dragged splitter positions for this screen size and lay out again.
    QSettings user("LEHIPA", "LEHIPA_GUI");
    user.remove(layoutKey() + "top");
    user.remove(layoutKey() + "main");
    const QRect avail = availableScreen();
    QList<int> top;
    const int panels = m_meterAreas.size();
    const int designWidth = setting("METER_PANEL_WIDTH", "240").toInt();
    const int meterWidth = qBound(150, int(designWidth * avail.width() / 1920.0), designWidth + 80);
    top << avail.width() - panels * (meterWidth + 8);
    for (int i = 0; i < panels; ++i) top << meterWidth;
    m_topSplit->setSizes(top);
    m_mainSplit->setSizes(QList<int>() << qMax(200, avail.height() - 110 - slidersHeight()) << slidersHeight());
    m_layoutDragged = false;
    showMaximized();
}

/** @brief The height both rows of sliders need. */
int LehipaWindow::slidersHeight() const
{
    // What both rows of sliders really need (tab bar included), so they are
    // shown whole; at most half the screen, the table and meters get the rest.
    const int need = m_sliders->sizeHint().height() + m_bottomTabs->tabBar()->sizeHint().height() + 12;
    return qBound(120, need, int(availableScreen().height() * 0.5));
}
