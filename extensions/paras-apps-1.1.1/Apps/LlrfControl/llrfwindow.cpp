// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file llrfwindow.cpp
 * @brief Implementation of llrfwindow.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "llrfwindow.h"

#include "ParasAnalogSlider.h"
#include "AnalogControl/analogcontrolwidget.h"
#include "AnalogControl/analogcontrolwindow.h"
#include "SelectionBar/selectionbar.h"
#include "ParasPVManager.h"
#include "waveformplot.h"

#include <QAction>
#include <QCheckBox>
#include <QDialog>
#include <QMenu>
#include <QMenuBar>
#include <QColor>
#include <QFont>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSplitter>
#include <QStatusBar>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

namespace {
const int kFirstCavityColumn = 2;      ///< Parameter, Units, then the cavities
const QColor kTraceColors[] = {QColor("#3fb950"), QColor("#f0883e"), QColor("#58a6ff"),
                               QColor("#d2a8ff"), QColor("#ffd866")};
}

/** @brief The window for `config`, with PVs through `manager`. */
LlrfWindow::LlrfWindow(ParasPVManager *manager, const LlrfConfig &config, QWidget *parent)
    : QMainWindow(parent), m_manager(manager), m_config(config), m_hub(new PvHub(manager, this))
{
    m_hub->setShowPvNames(config.showPvNames);
    setWindowTitle(config.title);
    setStyleSheet("QMainWindow, QSplitter { background:#9cc3f5; }");

    QSplitter *top = new QSplitter(Qt::Horizontal);
    top->addWidget(buildTable());
    top->addWidget(buildGraphs());
    top->setStretchFactor(0, 11);
    top->setStretchFactor(1, 9);

    QSplitter *all = new QSplitter(Qt::Vertical);
    all->addWidget(top);
    all->addWidget(buildSliders());
    all->setStretchFactor(0, 1);
    all->setStretchFactor(1, 0);
    setCentralWidget(all);
    buildConfigureMenu();

    m_status = new QLabel(this);
    m_lastWrite = new QLabel(this);
    statusBar()->addWidget(m_status);
    statusBar()->addWidget(m_lastWrite, 1);
    auto counts = [this](int connected, int total) {
        m_status->setText(QString("PVs connected %1/%2").arg(connected).arg(total));
        m_status->setStyleSheet(connected == total ? "color:#0a6b1f; font-weight:bold;"
                                                   : "color:#b00000; font-weight:bold;");
    };
    connect(m_hub, &PvHub::countsChanged, this, counts);
    connect(m_hub, &PvHub::alarmReport, this, [this](const QString &pv, int severity, const QString &message) {
        m_lastWrite->setText(QString("%1 %2: %3").arg(severity >= 3 ? "INVALID" : "ALARM", m_hub->name(pv), message));
        m_lastWrite->setStyleSheet("color:#b00000; font-weight:bold;");
    });
    connect(m_hub, &PvHub::writeReport, this, [this](const QString &pv, bool ok, const QString &message) {
        if (ok && m_hub->severity(pv) >= 2) {     // taken, but the record is in alarm: say why
            m_lastWrite->setText(QString("ALARM %1: %2").arg(m_hub->name(pv), m_hub->alarmMessage(pv)));
            m_lastWrite->setStyleSheet("color:#b00000; font-weight:bold;");
            return;
        }
        m_lastWrite->setText(ok ? QString("wrote %1").arg(m_hub->name(pv))
                                : QString("WRITE REFUSED %1: %2").arg(m_hub->name(pv), message));
        m_lastWrite->setStyleSheet(ok ? "color:#333;" : "color:#b00000; font-weight:bold;");
    });

    selectCavity(0);
    counts(m_hub->connected(), m_hub->total());
}

// ------------------------------------------------------------------ table

/** @brief The main table of all cavities. */
QWidget *LlrfWindow::buildTable()
{
    m_table = makeTable(m_config.rows);
    m_table->horizontalHeader()->setToolTip("Click a cavity to show its graphs and sliders");
    connect(m_table->horizontalHeader(), &QHeaderView::sectionClicked, this, [this](int column) {
        if (column >= kFirstCavityColumn) selectCavity(column - kFirstCavityColumn);
    });
    return m_table;
}

/** @brief The Configure menu: one table window per [configure] entry. */
void LlrfWindow::buildConfigureMenu()
{
    // Configure menu: one window per [configure] entry, a table like the main
    // one (e.g. the SRAM channel selections: ADC data, TEST1234, the SRAM ADDR
    // ramp, CORDIC outputs, ...).
    if (m_config.configure.isEmpty()) return;
    QMenu *menu = menuBar()->addMenu("&Configure");
    for (const LlrfConfigureTable &t : m_config.configure) {
        QDialog *dialog = new QDialog(this);
        dialog->setWindowTitle(m_config.title + " - " + t.title);
        dialog->setObjectName("configure:" + t.title);
        QVBoxLayout *v = new QVBoxLayout(dialog);
        QTableWidget *table = makeTable(t.rows);
        v->addWidget(table);
        dialog->resize(900, 44 + 28 * (table->rowCount() + 1));
        QAction *action = menu->addAction(t.title + "...");
        connect(action, &QAction::triggered, dialog, [dialog]() {
            dialog->show();
            dialog->raise();
            dialog->activateWindow();
        });
    }
}

/**
 * @brief A table with one row per entry of `rows` and one column per cavity.
 */
QTableWidget *LlrfWindow::makeTable(const QList<LlrfRow> &rows)
{
    const int cavities = m_config.cavities.size();
    QTableWidget *table = new QTableWidget(0, kFirstCavityColumn + cavities);
    QStringList headers;
    headers << "Parameter" << "Units";
    for (const LlrfCavity &c : m_config.cavities) headers << c.title;
    table->setHorizontalHeaderLabels(headers);
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(28);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setFocusPolicy(Qt::NoFocus);
    table->setStyleSheet("QTableWidget { background:#9cc3f5; gridline-color:#7fa6d8; font-size:13px; }"
                           "QHeaderView::section { background:#e8e8e8; font-weight:bold; padding:4px; "
                           "border:1px solid #888; }");
    QHeaderView *h = table->horizontalHeader();
    h->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    h->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    for (int c = 0; c < cavities; ++c)
        h->setSectionResizeMode(kFirstCavityColumn + c, QHeaderView::Stretch);

    QString section;
    for (const LlrfRow &row : rows) {
        if (row.section != section) {             // section title, like the CSS group boxes
            section = row.section;
            const int r = table->rowCount();
            table->insertRow(r);
            QTableWidgetItem *item = new QTableWidgetItem(section.toUpper());
            QFont f = item->font();
            f.setBold(true);
            item->setFont(f);
            item->setBackground(QColor("#d4d4d4"));
            item->setFlags(Qt::ItemIsEnabled);
            table->setItem(r, 0, item);
            table->setSpan(r, 0, 1, kFirstCavityColumn + cavities);
        }
        const int r = table->rowCount();
        table->insertRow(r);
        QTableWidgetItem *label = new QTableWidgetItem(row.label);
        label->setFlags(Qt::ItemIsEnabled);
        table->setItem(r, 0, label);
        QTableWidgetItem *units = new QTableWidgetItem(row.units);
        units->setFlags(Qt::ItemIsEnabled);
        units->setTextAlignment(Qt::AlignCenter);
        table->setItem(r, 1, units);
        for (int c = 0; c < cavities; ++c)
            table->setCellWidget(r, kFirstCavityColumn + c, cellFor(row, c));

        // Units from the IOC (EGU of the first cavity's PV) when it reports one.
        if (row.kind == "value" || row.kind == "set") {
            std::unique_ptr<FnSink> sink(new FnSink);
            const QString pv = m_config.pvName(0, row.readback().isEmpty() ? row.signal : row.readback());
            sink->display = [this, pv, units, label]() {
                const QString egu = m_manager->units(pv);
                if (!egu.isEmpty()) units->setText(egu);
                label->setToolTip(m_manager->description(pv));   // DESC of the first station's PV
            };
            m_hub->add(pv, sink.get());
            m_unitSinks.push_back(std::move(sink));
        }
    }
    return table;
}

/**
 * @brief The cell of `row` for `cavity`, with its label registered for
 *        tooltips.
 */
QWidget *LlrfWindow::cellFor(const LlrfRow &row, int cavity)
{
    // Labels first: a cell's tooltip falls back to it when the PV has no DESC.
    const QString label = m_config.cavities[cavity].title + " " + row.section + ": " + row.label;
    m_hub->setLabel(m_config.pvName(cavity, row.signal), label);
    if (!row.readback().isEmpty())
        m_hub->setLabel(m_config.pvName(cavity, row.readback()), label + " (readback)");
    QWidget *cell = makeCell(row, cavity);
    cell->setObjectName(m_config.pvName(cavity, row.signal));     // find a cell by its PV
    return cell;
}

/**
 * @brief The widget for one cell: value, setpoint, toggle, LED, menu or button,
 *        by the row's kind.
 */
QWidget *LlrfWindow::makeCell(const LlrfRow &row, int cavity)
{
    const QString pv = m_config.pvName(cavity, row.signal);
    const QString rbv = row.readback().isEmpty() ? QString() : m_config.pvName(cavity, row.readback());
    if (row.kind == "set") return new SetCell(m_hub, pv, rbv);
    if (row.kind == "toggle") {
        const QString labels = row.option("labels");
        return new ToggleCell(m_hub, pv, m_config.cavities[cavity].title + " " + row.label,
                              row.flag("confirm"), rbv,
                              labels.isEmpty() ? QStringList() : labels.split('|'), !row.flag("nolamp"));
    }
    if (row.kind == "led") return new LedCell(m_hub, pv);
    if (row.kind == "menu") return new MenuCell(m_hub, pv);
    if (row.kind == "button")
        return new ButtonCell(m_hub, pv, row.option("text").isEmpty() ? QString("Load") : row.option("text"));
    return new ValueCell(m_hub, pv);
}

// ------------------------------------------------------------------ graphs

/** @brief The waveform graphs of the selected cavity. */
QWidget *LlrfWindow::buildGraphs()
{
    QWidget *panel = new QWidget;
    QVBoxLayout *v = new QVBoxLayout(panel);
    v->setContentsMargins(4, 4, 4, 4);
    v->setSpacing(4);

    QHBoxLayout *bar = new QHBoxLayout;
    QLabel *label = new QLabel("<b>Graphs:</b>");
    bar->addWidget(label);
    for (int c = 0; c < m_config.cavities.size(); ++c) {
        QPushButton *b = new QPushButton(QString(m_config.cavities[c].title).replace("&", "&&"));
        b->setCheckable(true);
        connect(b, &QPushButton::clicked, this, [this, c]() {
            selectCavity(c);
            for (int k = 0; k < m_cavityButtons.size(); ++k)   // a click on the checked one unchecks it
                m_cavityButtons[k]->setChecked(k == m_cavity);
        });
        m_cavityButtons << b;
        bar->addWidget(b);
    }
    bar->addStretch(1);
    m_hold = new QCheckBox("Hold");
    m_hold->setToolTip("Freeze the graphs to look at them; untick to follow the IOC again");
    bar->addWidget(m_hold);
    v->addLayout(bar);

    int i = 0;
    for (const LlrfPlot &p : m_config.plots) {
        std::unique_ptr<PlotBinding> b(new PlotBinding);
        b->plot = new WaveformPlot(p.title, kTraceColors[i++ % 5]);
        b->signal = p.signal;
        b->refSignal = m_config.references.value(p.signal);
        PlotBinding *raw = b.get();
        raw->wave.value = [this, raw](const QVariant &value) {
            if (m_hold->isChecked()) return;
            if (value.type() == QVariant::List) raw->plot->setData(value.toList());
        };
        raw->wave.connection = [raw](bool c) { raw->plot->setConnected(c); };
        raw->wave.display = [this, raw]() { raw->plot->setUnits(m_manager->units(raw->wavePV)); };
        raw->ref.value = [raw](const QVariant &value) {
            bool ok = false;
            const double d = value.toDouble(&ok);
            raw->plot->setReference(d, ok);
        };
        raw->ref.connection = [raw](bool c) { if (!c) raw->plot->setReference(0, false); };
        const QString source = m_config.sources.value(p.signal);
        if (!source.isEmpty()) {             // "SRAM_3: FP1 AMP": what the channel records
            QHBoxLayout *row = new QHBoxLayout;
            row->addWidget(new QLabel(QString("<b>%1</b> records:").arg(p.signal)));
            for (int c = 0; c < m_config.cavities.size(); ++c) {
                m_hub->setLabel(m_config.pvName(c, source), m_config.cavities[c].title + " " + p.title + " source");
                MenuCell *menu = new MenuCell(m_hub, m_config.pvName(c, source));
                menu->setObjectName(m_config.pvName(c, source));
                menu->setVisible(false);
                menu->setMinimumWidth(220);
                row->addWidget(menu);
                raw->sourceMenus << menu;
            }
            row->addStretch(1);
            v->addLayout(row);
        }
        v->addWidget(raw->plot, 1);
        m_plots.push_back(std::move(b));
    }
    m_timeStep.value = [this](const QVariant &value) {
        for (auto &b : m_plots) b->plot->setTimeStep(value.toDouble());
    };
    m_timeStep.connection = [this](bool c) {
        if (!c) for (auto &b : m_plots) b->plot->setTimeStep(0);
    };
    return panel;
}

// ------------------------------------------------------------------ sliders

/** @brief The name of a slider window: cavity and parameter. */
QString LlrfWindow::sliderName(int cavity, int slider) const
{
    return m_config.cavities[cavity].key + " " + m_config.sliders[slider].label;
}

/**
 * @brief The slider buttons; each opens an RFControl-style slider window for
 *        the selected cavity.
 */
QWidget *LlrfWindow::buildSliders()
{
    // The same sliders as RFControl (Linac/AnalogControl): each window has a
    // selection bar (Assign / Release) and, for the parameter assigned, a
    // ParasAnalogSlider with rate selector, precise steps and continuous
    // up/down. The list holds every rotator of every cavity, as RFControl's
    // "Ao Channel Settings.csv" holds its channels.
    QStringList process, signal;
    QList<double> steps, majors, minors;
    for (int c = 0; c < m_config.cavities.size(); ++c) {
        for (int i = 0; i < m_config.sliders.size(); ++i) {
            const LlrfSlider &s = m_config.sliders[i];
            m_sliderNames << sliderName(c, i);
            signal << m_config.pvName(c, s.signal);
            process << m_config.pvName(c, s.process.isEmpty() ? s.signal : s.process);
            steps << s.step;
            majors << s.major;
            minors << s.minor;
        }
    }
    QWidget *panel = new QWidget;
    QVBoxLayout *v = new QVBoxLayout(panel);
    v->setContentsMargins(4, 2, 4, 2);
    QLabel *title = new QLabel("PHASE ROTATORS");
    title->setStyleSheet("font-weight:bold; color:#0040c0;");
    v->addWidget(title);
    QHBoxLayout *row = new QHBoxLayout;
    for (int w = 0; w < m_config.sliderWindows; ++w) {
        AnalogControlWindow *window = new AnalogControlWindow(w, m_sliderNames, process, signal,
                                                              steps, majors, minors, panel);
        if (SelectionBar *bar = window->findChild<SelectionBar *>())
            bar->setAllowedCharactersForName(24);       // "DTL12 PKUP ROT" in full
        for (AnalogControlWidget *acw : window->findChildren<AnalogControlWidget *>()) {
            ParasAnalogSlider *sl = acw->findChild<ParasAnalogSlider *>();
            if (!sl) continue;
            sl->setMinimum(m_config.sliderMin);         // the PV's DRVL/DRVH win when it has them
            sl->setMaximum(m_config.sliderMax);
            sl->setPrecision(1);
            // ParasAnalogSlider shows its PV name as tooltip: show the description instead.
            const QString pv = acw->objectName();
            m_hub->setLabel(pv, m_sliderNames.value(signal.indexOf(pv)));
            std::unique_ptr<FnSink> sink(new FnSink);
            auto tip = [this, sl, pv]() { sl->setToolTip(m_hub->describe(pv)); };
            sink->display = tip;
            sink->connection = [tip](bool) { tip(); };
            m_hub->add(pv, sink.get());
            m_unitSinks.push_back(std::move(sink));
        }
        m_sliderWindows << window;
        row->addWidget(window, 1);
    }
    v->addLayout(row);
    return panel;
}

// ------------------------------------------------------------------ selection

void LlrfWindow::selectCavityByKey(const QString &key)
{
    for (int c = 0; c < m_config.cavities.size(); ++c)
        if (m_config.cavities[c].key.compare(key, Qt::CaseInsensitive) == 0) selectCavity(c);
}

/** @brief Show the graphs and sliders of cavity `cavity`. */
void LlrfWindow::selectCavity(int cavity)
{
    if (cavity < 0 || cavity >= m_config.cavities.size() || cavity == m_cavity) return;
    m_cavity = cavity;
    const QString title = m_config.cavities[cavity].title;

    for (int c = 0; c < m_config.cavities.size(); ++c) {
        QTableWidgetItem *h = m_table->horizontalHeaderItem(kFirstCavityColumn + c);
        if (!h) continue;
        h->setText((c == cavity ? QString::fromUtf8("\u25B6 ") : QString()) + m_config.cavities[c].title);
        h->setForeground(c == cavity ? QColor("#0040c0") : QColor("#000000"));
    }
    for (int c = 0; c < m_cavityButtons.size(); ++c)
        m_cavityButtons[c]->setChecked(c == cavity);
    if (m_config.sliderFollow) {        // window i <- rotator i of this cavity, as if assigned
        for (int w = 0; w < m_sliderWindows.size() && w < m_config.sliders.size(); ++w)
            if (SelectionBar *bar = m_sliderWindows[w]->findChild<SelectionBar *>())
                bar->receivePvSelection(sliderName(cavity, w));
    }

    for (auto &b : m_plots) {
        for (int c = 0; c < b->sourceMenus.size(); ++c)
            b->sourceMenus[c]->setVisible(c == cavity);
        b->plot->clear();
        b->plot->setSubtitle(title);
        const QString wave = m_config.pvName(cavity, b->signal);
        m_hub->move(&b->wave, b->wavePV, wave);    // registers the cavity's waveform on first use
        b->wavePV = wave;
        if (!b->refSignal.isEmpty()) {
            const QString ref = m_config.pvName(cavity, b->refSignal);
            m_hub->move(&b->ref, b->refPV, ref);
            b->refPV = ref;
        }
    }
    if (!m_config.timeStep.isEmpty()) {
        const QString dt = m_config.pvName(cavity, m_config.timeStep);
        m_hub->move(&m_timeStep, m_timeStepPV, dt);
        m_timeStepPV = dt;
    }
}
