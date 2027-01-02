// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file tifrwindow.cpp
 * @brief Implementation of tifrwindow.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "tifrwindow.h"
#include "tifrwidgets.h"

#include "ParasPVManager.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QPixmap>
#include <QSizePolicy>
#include <QScrollArea>
#include <QStatusBar>
#include <QStyle>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolBar>
#include <QVBoxLayout>
#include "ParasBranding.h"

namespace {
const int kHeaderRow = 0;
const int kNameColumn = 0;

/** @brief A row-name cell (outputs marked). */
QLabel *nameCell(const QString &text, bool output, QWidget *parent)
{
    QLabel *l = new QLabel(text, parent);
    l->setAlignment(Qt::AlignCenter);
    QFont f = l->font();
    f.setBold(true);
    l->setFont(f);
    // Value rows (analog and digital inputs): blue on white. Output rows: grey label.
    l->setStyleSheet(output ? "background:#c0c0c0; color:#303030;" : "background:white; color:#0000cc;");
    return l;
}
} // namespace

/** @brief The window for `config`. */
TifrWindow::TifrWindow(const TifrConfig &config, QWidget *parent)
    : QMainWindow(parent), m_cfg(config)
{
    build();
}

/** @brief Build the whole window. */
void TifrWindow::build()
{
    setWindowTitle(m_cfg.title);

    QMenu *file = menuBar()->addMenu(tr("&File"));
    file->addAction(tr("&Open configuration..."), this, &TifrWindow::openConfiguration);
    file->addAction(tr("&Reload configuration"), this, &TifrWindow::reloadConfiguration);
    file->addSeparator();
    file->addAction(tr("&Quit"), this, []() { QApplication::quit(); });
    QMenu *help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&About"), this, [this]() {
        QMessageBox box(this);
        box.setWindowTitle(tr("About TIFRLinac"));
        box.setIconPixmap(QPixmap(QStringLiteral(":/IMAGES/paras-logo.png"))
                              .scaledToHeight(128, Qt::SmoothTransformation));
        box.setTextFormat(Qt::RichText);
        box.setText(tr("<b>TIFRLinac %1</b><br>LINAC master control station<br><br>"
                       "Built on the PARAS native client (ParasQt): PV Access and Channel Access.")
                        .arg(QApplication::applicationVersion()));
        box.exec();
    });
    help->addAction(tr("&Licences"), this, [this]() { ParasBranding::showLicences(this); });

    buildToolBar();

    QWidget *central = new QWidget;
    QVBoxLayout *v = new QVBoxLayout(central);
    v->setContentsMargins(4, 4, 4, 4);
    v->setSpacing(4);

    QHBoxLayout *bar = new QHBoxLayout;
    buildResonatorBar(central, bar);
    v->addLayout(bar);

    m_table = new QTableWidget(central);
    buildTable();
    v->addWidget(m_table);

    QGridLayout *sliders = new QGridLayout;
    sliders->setSpacing(2);
    buildSliders(central, sliders);
    v->addLayout(sliders, 1);

    QTabWidget *tabs = new QTabWidget(central);
    m_pulse = new PulseTunerPanel(tabs);
    m_pulse->setConfig(m_cfg);
    connect(m_pulse, &PulseTunerPanel::message, this, &TifrWindow::showMessage);
    tabs->addTab(m_pulse, QStringLiteral("PlsTunerPanel"));
    QLabel *fcbpm = new QLabel(tr("FCBPMSelect: not configured"), tabs);
    fcbpm->setAlignment(Qt::AlignCenter);
    fcbpm->setStyleSheet("color:#808080;");
    tabs->addTab(fcbpm, QStringLiteral("FCBPMSelect"));
    tabs->setFixedHeight(150);
    v->addWidget(tabs);

    // Nothing is ever cut off: on a small screen the whole page scrolls
    // instead of the table hiding its last (DO) rows.
    QScrollArea *page = new QScrollArea(this);
    page->setWidget(central);
    page->setWidgetResizable(true);
    page->setFrameShape(QFrame::NoFrame);
    central->setMinimumHeight(central->sizeHint().height());
    setCentralWidget(page);
    registerCommandPVs();

    if (!m_cfg.pageNames.isEmpty()) {
        m_pageGroup->actions().first()->setChecked(true);
        selectPage(m_cfg.pageNames.first());
    }
    selectResonator(QString());
    showMessage(tr("Configuration: %1").arg(m_cfg.path), false);
}

/** @brief The toolbar: pages, commands and configuration actions. */
void TifrWindow::buildToolBar()
{
    m_toolBar = addToolBar(tr("Main"));
    m_toolBar->setMovable(false);
    QStyle *st = style();
    m_toolBar->addAction(st->standardIcon(QStyle::SP_DialogOpenButton), tr("Open configuration"),
                         this, &TifrWindow::openConfiguration);
    m_toolBar->addAction(st->standardIcon(QStyle::SP_FileDialogDetailedView), tr("Copy the PV names of this page"),
                         this, &TifrWindow::copyPVList);
    m_toolBar->addAction(st->standardIcon(QStyle::SP_BrowserReload), tr("Reload configuration"),
                         this, &TifrWindow::reloadConfiguration);

    m_pageGroup = new QActionGroup(this);
    m_pageGroup->setExclusive(true);
    for (const QString &p : m_cfg.pageNames) {
        QAction *a = m_toolBar->addAction(p);
        a->setCheckable(true);
        a->setToolTip(tr("Show page %1").arg(p));
        m_pageGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, p]() { selectPage(p); });
    }
    for (int i = 0; i < m_cfg.commands.size(); ++i) {
        QAction *a = m_toolBar->addAction(m_cfg.commands.at(i).name);
        a->setToolTip(tr("Write %1 to %2").arg(m_cfg.commands.at(i).value).arg(m_cfg.commands.at(i).pvPattern));
        connect(a, &QAction::triggered, this, [this, i]() { runCommand(i); });
    }
    QAction *mcs = m_toolBar->addAction(QStringLiteral("McsConfig"));
    mcs->setToolTip(tr("Show the configuration in use"));
    connect(mcs, &QAction::triggered, this, &TifrWindow::showConfiguration);

    // PARAS logo at the right end of the toolbar.
    QWidget *spacer = new QWidget(m_toolBar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_toolBar->addWidget(spacer);
    // Badge from the library (tile + name). Placed here, so the library
    // does not add a second one in the status bar.
    const int h = qMax(24, m_toolBar->iconSize().height() + 6);
    m_toolBar->addWidget(ParasBranding::createBadge(m_toolBar, h));
}

/** @brief The resonator buttons of the current page. */
void TifrWindow::buildResonatorBar(QWidget *parent, QHBoxLayout *into)
{
    QWidget *strip = new QWidget;
    strip->setStyleSheet("background:#ffff33;");
    QHBoxLayout *h = new QHBoxLayout(strip);
    h->setContentsMargins(2, 2, 2, 2);
    h->setSpacing(1);
    m_resGroup = new QButtonGroup(this);
    m_resGroup->setExclusive(true);
    for (const QString &r : m_cfg.resonators) {
        ResonatorButton *b = new ResonatorButton(r, strip);
        m_resButtons << b;
        m_resGroup->addButton(b);
        h->addWidget(b);
        connect(b, &QAbstractButton::clicked, this, [this, r]() { selectResonator(r); });
    }
    h->addStretch(1);
    QScrollArea *scroll = new QScrollArea(parent);
    scroll->setWidget(strip);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFixedHeight(strip->sizeHint().height() + 4);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    into->addWidget(scroll);
}

/** @brief The table: one row per configured row, one column per resonator. */
void TifrWindow::buildTable()
{
    for (const QString &p : m_cfg.pageNames) m_maxColumns = qMax(m_maxColumns, m_cfg.pages.value(p).size());
    const int rows = 1 + m_cfg.valueRows.size() + m_cfg.outputRows.size();
    m_table->setRowCount(rows);
    m_table->setColumnCount(1 + m_maxColumns);
    m_table->horizontalHeader()->hide();
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->setSelectionMode(QAbstractItemView::NoSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setFocusPolicy(Qt::NoFocus);
    m_table->setShowGrid(true);
    m_table->setStyleSheet("QTableWidget { gridline-color:#b8b8b8; background:white; }");

    // Row 0: "M R" and the cavity headers (part of the table, so they always
    // line up with their columns).
    QLabel *mr = new QLabel(QStringLiteral("M  R"), m_table);
    QFont f = mr->font();
    f.setBold(true);
    f.setPointSizeF(f.pointSizeF() + 6);
    mr->setFont(f);
    mr->setStyleSheet("color:#e00000;");
    mr->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_table->setCellWidget(kHeaderRow, kNameColumn, mr);
    m_table->setRowHeight(kHeaderRow, 58);
    for (int c = 0; c < m_maxColumns; ++c) {
        CavityButton *b = new CavityButton(QString(), m_table);
        m_headers << b;
        m_table->setCellWidget(kHeaderRow, 1 + c, b);
        connect(b, &QAbstractButton::clicked, this, [this, b]() {
            if (!TifrConfig::isPlaceholder(b->text())) selectResonator(b->text());
            else b->setChecked(false);
        });
    }

    int row = 1;
    for (const QString &r : m_cfg.valueRows) {
        m_table->setCellWidget(row, kNameColumn, nameCell(m_cfg.rowLabel(r), false, m_table));
        QList<PvTextCell *> cells;
        for (int c = 0; c < m_maxColumns; ++c) {
            PvTextCell *cell = new PvTextCell(m_table);
            cells << cell;
            m_table->setCellWidget(row, 1 + c, cell);
        }
        m_valueCells << cells;
        m_table->setRowHeight(row, 22);
        ++row;
    }
    for (const QString &r : m_cfg.outputRows) {
        m_table->setCellWidget(row, kNameColumn, nameCell(m_cfg.rowLabel(r), true, m_table));
        QList<PvOutputCell *> cells;
        for (int c = 0; c < m_maxColumns; ++c) {
            PvOutputCell *cell = new PvOutputCell(m_table);
            connect(cell, &PvOutputCell::message, this, &TifrWindow::showMessage);
            cells << cell;
            m_table->setCellWidget(row, 1 + c, cell);
        }
        m_outputCells << cells;
        m_table->setRowHeight(row, 22);
        ++row;
    }

    // The table is exactly as tall as its rows, so every DI and DO row is
    // always visible (no inner vertical scroll bar hiding PHFB..LOOP).
    int h = 2 * m_table->frameWidth();
    for (int r = 0; r < m_table->rowCount(); ++r)
        h += m_table->rowHeight(r);
    m_table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_table->setFixedHeight(h + 1);
}

/** @brief The slider panels. */
void TifrWindow::buildSliders(QWidget *parent, QGridLayout *into)
{
    for (int i = 0; i < m_cfg.sliders.size(); ++i) {
        AnalogPanel *p = new AnalogPanel(m_cfg.sliders.at(i), parent);
        p->setMinimumHeight(76);
        m_panels << p;
        into->addWidget(p, i / m_cfg.sliderColumns, i % m_cfg.sliderColumns);
    }
}

/** @brief Show page `page`. */
void TifrWindow::selectPage(const QString &page)
{
    m_page = page;
    const QStringList cols = m_cfg.pages.value(page);
    for (int c = 0; c < m_maxColumns; ++c) {
        const bool used = c < cols.size();
        const QString res = used ? cols.at(c) : QString();
        m_table->setColumnHidden(1 + c, !used);
        m_headers.at(c)->setText(res);
        m_headers.at(c)->setChecked(!res.isEmpty() && res == m_res);
        m_headers.at(c)->update();
        for (int r = 0; r < m_cfg.valueRows.size(); ++r)
            m_valueCells[r][c]->setPV(used ? m_cfg.cellPV(m_cfg.valueRows.at(r), res) : QString());
        for (int r = 0; r < m_cfg.outputRows.size(); ++r)
            m_outputCells[r][c]->setPV(used ? m_cfg.cellPV(m_cfg.outputRows.at(r), res) : QString());
    }
    registerCommandPVs();
    showMessage(tr("Page %1").arg(page), false);
}

/** @brief Select resonator `res` for the sliders and pulse tuner. */
void TifrWindow::selectResonator(const QString &res)
{
    m_res = res;
    for (ResonatorButton *b : m_resButtons)
        if (b->text() == res) b->setChecked(true);
    if (res.isEmpty() && m_resGroup->checkedButton()) {
        m_resGroup->setExclusive(false);
        m_resGroup->checkedButton()->setChecked(false);
        m_resGroup->setExclusive(true);
    }
    for (CavityButton *h : m_headers) {
        h->setChecked(!res.isEmpty() && h->text() == res);
        h->update();
    }
    for (AnalogPanel *p : m_panels) p->setResonator(res, m_cfg);
    m_pulse->setResonator(res);
    if (!res.isEmpty()) showMessage(tr("Resonator %1 selected").arg(res), false);
}

/**
 * @brief The PVs command `cmd` writes: one per resonator of the page, or one.
 */
QStringList TifrWindow::commandPVs(const TifrCommand &cmd) const
{
    QStringList pvs;
    if (cmd.pvPattern.contains(QStringLiteral("{res}"))) {
        for (const QString &res : m_cfg.pages.value(m_page)) {
            const QString pv = m_cfg.expand(cmd.pvPattern, res);
            if (!pv.isEmpty()) pvs << pv;
        }
    } else {
        const QString pv = m_cfg.expand(cmd.pvPattern, QString());
        if (!pv.isEmpty()) pvs << pv;
    }
    return pvs;
}

/** @brief Register the command PVs (a write needs a connected channel). */
void TifrWindow::registerCommandPVs()
{
    // Connect them ahead of time: a write needs a connected channel.
    for (const TifrCommand &cmd : m_cfg.commands)
        for (const QString &pv : commandPVs(cmd))
            ParasPVManager::shared()->registerPV(pv);
}

/** @brief Run toolbar command `index` (after confirmation). */
void TifrWindow::runCommand(int index)
{
    const TifrCommand cmd = m_cfg.commands.value(index);
    const QStringList pvs = commandPVs(cmd);
    if (pvs.isEmpty()) {
        showMessage(tr("%1: no PV configured").arg(cmd.name), true);
        return;
    }
    if (cmd.confirm) {
        QMessageBox box(QMessageBox::Question, cmd.name,
                        tr("%1: write %2 to %3 PV(s) on page %4?")
                            .arg(cmd.name).arg(cmd.value).arg(pvs.size()).arg(m_page),
                        QMessageBox::Yes | QMessageBox::No, this);
        box.setDetailedText(pvs.join(QStringLiteral("\n")));
        box.setDefaultButton(QMessageBox::No);
        if (box.exec() != QMessageBox::Yes) return;
    }
    QStringList failed;
    for (const QString &pv : pvs)
        if (!ParasPVManager::shared()->writePV(pv, cmd.value)) failed << pv;
    if (failed.isEmpty())
        showMessage(tr("%1 sent to %2 PV(s)").arg(cmd.name).arg(pvs.size()), false);
    else
        showMessage(tr("%1: %2 of %3 PV(s) not written (not connected): %4")
                        .arg(cmd.name).arg(failed.size()).arg(pvs.size()).arg(failed.join(QStringLiteral(", "))), true);
}

/** @brief Use `config` and rebuild the window. */
void TifrWindow::applyConfig(const TifrConfig &config)
{
    // Rebuild the whole window from the new settings.
    TifrWindow *w = new TifrWindow(config);
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->showMaximized();
    close();
}

/** @brief Open another configuration file. */
void TifrWindow::openConfiguration()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Open TIFRLinac configuration"),
                                                      QFileInfo(m_cfg.path).absolutePath(),
                                                      tr("Settings (*.ini)"));
    if (path.isEmpty()) return;
    QString error;
    const TifrConfig c = TifrConfig::load(path, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("Configuration"), error);
        return;
    }
    applyConfig(c);
}

/** @brief Load the configuration file again. */
void TifrWindow::reloadConfiguration()
{
    QString error;
    const TifrConfig c = TifrConfig::load(m_cfg.path, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("Configuration"), error);
        return;
    }
    applyConfig(c);
}

/** @brief Copy the PVs of the page to the clipboard. */
void TifrWindow::copyPVList()
{
    QStringList pvs;
    const QStringList cols = m_cfg.pages.value(m_page);
    for (const QString &res : cols)
        for (const QString &r : m_cfg.valueRows + m_cfg.outputRows) {
            const QString pv = m_cfg.cellPV(r, res);
            if (!pv.isEmpty()) pvs << pv;
        }
    QApplication::clipboard()->setText(pvs.join(QStringLiteral("\n")));
    showMessage(tr("%1 PV names of page %2 copied").arg(pvs.size()).arg(m_page), false);
}

/** @brief Show the loaded configuration. */
void TifrWindow::showConfiguration()
{
    QStringList lines;
    lines << tr("File: %1").arg(m_cfg.path)
          << tr("Table PV pattern: %1%2").arg(m_cfg.pvPrefix, m_cfg.pvPattern)
          << tr("Pages: %1").arg(m_cfg.pageNames.join(QStringLiteral(", ")))
          << tr("Value rows: %1").arg(m_cfg.valueRows.join(QStringLiteral(", ")))
          << tr("Output rows: %1").arg(m_cfg.outputRows.join(QStringLiteral(", ")))
          << tr("Sliders: %1").arg(m_cfg.sliders.size())
          << tr("Selected resonator: %1").arg(m_res.isEmpty() ? tr("none") : m_res);
    QMessageBox::information(this, QStringLiteral("McsConfig"), lines.join(QStringLiteral("\n")));
}

/** @brief Show `text` in the status bar (red if `error`). */
void TifrWindow::showMessage(const QString &text, bool error)
{
    statusBar()->setStyleSheet(error ? "color:#b00020;" : QString());
    statusBar()->showMessage(text, error ? 0 : 6000);
}
