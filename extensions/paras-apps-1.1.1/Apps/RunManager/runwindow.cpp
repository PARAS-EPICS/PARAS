// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file runwindow.cpp
 * @brief runwindow.cpp: the RunManager console (runwindow.h, README.md).
 */
#include "runwindow.h"

#include "ParasPVManager.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHostInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStatusBar>
#include <QTableWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

/* ---- display helpers (runlogic) --------------------------------------------- */

namespace runlogic {

QString severityStyle(int severity)
{
    switch (severity) {
    case 0: return "background:#173a26; color:#e8ecf3; border:1px solid #52c97a;";    // NO_ALARM
    case 1: return "background:#4a3c12; color:#ffe3a3; border:1px solid #e7b54d;";    // MINOR
    case 2: return "background:#4a1a1d; color:#ffd9d6; border:1px solid #f0645a;";    // MAJOR
    case 3: return "background:#3a1a4a; color:#f0d6ff; border:1px solid #c77dff;";    // INVALID
    default: return "background:#1b2233; color:#7f8aa3; border:1px dashed #4a5878;";  // not connected
    }
}

QString resultSymbol(const QString &result)
{
    const QString r = result.trimmed().toLower();
    if (r == "success") return QString::fromUtf8("\u2713");      // check mark
    if (r == "skipped") return QString::fromUtf8("\u00bb");      // >>
    if (r == "warning") return QString::fromUtf8("\u26a0");      // warning sign
    if (r == "error") return QString::fromUtf8("\u2717");        // cross: paused for the operator
    if (r == "fatal") return QString::fromUtf8("\u2716");        // heavy cross: run stopped
    if (r == "running") return QString::fromUtf8("\u25b6");      // play
    if (r == "paused") return QString::fromUtf8("\u275a\u275a"); // pause
    return QString::fromUtf8("\u25cb");                          // pending
}

/**
 * @brief The rows of the sequence tree from the step paths and their results,
 *        durations and messages.
 */
QList<TreeRow> treeRows(const QStringList &paths, const QStringList &results, const QStringList &durations,
                        const QStringList &messages)
{
    QList<TreeRow> rows;
    for (int i = 0; i < paths.size(); ++i) {
        TreeRow r;
        r.path = paths.at(i);
        r.result = i < results.size() ? results.at(i) : QString();
        r.duration = i < durations.size() ? durations.at(i) : QString();
        r.message = i < messages.size() ? messages.at(i) : QString();
        if (!r.path.trimmed().isEmpty())
            rows << r;
    }
    return rows;
}

QStringList pathSegments(const QString &path)
{
    QStringList out;
    for (const QString &s : path.split('/')) {
        const QString t = s.trimmed();
        if (!t.isEmpty())
            out << t;
    }
    return out;
}

QString controlWord(const QString &button, const QString &stepPath, bool stepHasBreakpoint)
{
    if (button == "break")
        return stepPath.isEmpty() ? QString() : (stepHasBreakpoint ? "clear " : "break ") + stepPath;
    if (button == "from")
        return stepPath.isEmpty() ? QString() : "from " + stepPath;
    return button;
}

} // namespace runlogic

/* ---- window ------------------------------------------------------------------ */

static const char *kStyle =
    "QMainWindow, QWidget { background:#0f1626; color:#e8ecf3; font-size:13px; }"
    "QGroupBox { border:1px solid #2c3854; border-radius:8px; margin-top:14px; padding:8px; background:#121a2e; }"
    "QGroupBox::title { subcontrol-origin:margin; left:10px; padding:0 4px; color:#9aa8bd; font-weight:600;"
    "  letter-spacing:1px; }"
    "QPushButton { background:#18233a; border:1px solid #2f3d5c; border-radius:6px; padding:6px 12px; }"
    "QPushButton:hover { border-color:#e7b54d; }"
    "QPushButton:disabled { color:#5c6780; border-color:#232c42; }"
    "QTreeWidget, QTableWidget, QListWidget, QLineEdit, QComboBox { background:#0b1120; border:1px solid #2c3854;"
    "  border-radius:6px; }"
    "QHeaderView::section { background:#141c33; color:#9aa8bd; border:0; padding:4px; }"
    "QTreeWidget::item:selected, QTableWidget::item:selected { background:#2a3350; }"
    "QStatusBar { background:#0b1120; color:#9aa8bd; }"
    "QCheckBox::indicator { width:16px; height:16px; border:1px solid #5c6b8c; border-radius:3px; background:#0b1120; }"
    "QCheckBox::indicator:checked { background:#52c97a; border-color:#52c97a; }"
    "QCheckBox::indicator:disabled { border-color:#2c3854; background:#141c2e; }";

/** @brief The window for `config`; it registers the run and machine PVs. */
RunWindow::RunWindow(const RunConfig &config, QWidget *parent)
    : QMainWindow(parent), m_cfg(config), m_pvs(new ParasPVManager(this))
{
    setWindowTitle("RunManager - " + m_cfg.title);
    setStyleSheet(kStyle);

    connect(m_pvs, &ParasPVManager::pvValueChanged, this, &RunWindow::onValue);
    connect(m_pvs, &ParasPVManager::pvAlarmChanged, this, &RunWindow::onAlarm);
    connect(m_pvs, &ParasPVManager::pvConnectionChanged, this, &RunWindow::onConnection);
    connect(m_pvs, &ParasPVManager::pvWriteCompleted, this, &RunWindow::onWriteCompleted);

    QWidget *central = new QWidget(this);
    QVBoxLayout *v = new QVBoxLayout(central);
    v->setContentsMargins(10, 8, 10, 8);
    v->setSpacing(8);
    v->addWidget(buildTitleBar());
    v->addWidget(buildOperationalStrip());
    v->addWidget(buildRunToolbar());

    QSplitter *middle = new QSplitter(Qt::Horizontal);
    middle->addWidget(buildTree());
    QWidget *right = new QWidget;
    QVBoxLayout *rv = new QVBoxLayout(right);
    rv->setContentsMargins(0, 0, 0, 0);
    rv->setSpacing(4);
    rv->addWidget(buildSubsystems(), 3);
    rv->addWidget(buildMachinePanel(), 2);
    rv->addWidget(buildCurrentStep(), 1);
    middle->addWidget(right);
    middle->setStretchFactor(0, 3);
    middle->setStretchFactor(1, 2);

    QSplitter *bottom = new QSplitter(Qt::Horizontal);
    bottom->addWidget(buildQueue());
    bottom->addWidget(buildResults());
    bottom->setStretchFactor(0, 3);
    bottom->setStretchFactor(1, 2);

    QSplitter *rows = new QSplitter(Qt::Vertical);
    rows->addWidget(middle);
    rows->addWidget(bottom);
    rows->setStretchFactor(0, 3);
    rows->setStretchFactor(1, 1);
    rows->setSizes(QList<int>() << 600 << 220);   // the queue shows several runs
    v->addWidget(rows, 1);
    setCentralWidget(central);

    m_statusPvs = new QLabel;
    statusBar()->addWidget(m_statusPvs);

    /* The run and queue PVs (seqApp run control). */
    for (const char *s : {"RUN:STATE", "RUN:ID", "RUN:SEQ", "RUN:MSG", "RUN:STEP", "RUN:GUARD"})
        watch(pv(s), [this](const QVariant &) { refreshRunControls(); });
    watch(pv("RUN:CTRL"), nullptr);
    watch(pv("RUN:CMDS"), [this](const QVariant &) { refreshRunControls(); });
    watch(pv("RUN:BREAK"), [this](const QVariant &) { refreshTreeMarks(); });
    for (const char *s : {"RUN:TREE:PATH", "RUN:TREE:RESULT", "RUN:TREE:DUR", "RUN:TREE:MSG"})
        watch(pv(s), [this](const QVariant &) { rebuildTree(); });
    watch(pv("RUN:COUNTS"), [this](const QVariant &v) {
        const QStringList c = toStringList(v);
        const QStringList names = {"success", "skipped", "warning", "error", "fatal"};
        QStringList parts;
        for (int i = 0; i < names.size(); ++i)
            parts << QString("%1 %2").arg(i < c.size() ? QString::number(c.at(i).toDouble()) : "-", names.at(i));
        m_counts->setText(parts.join("   "));
    });
    watch(pv("RUN:LOG"), [this](const QVariant &v) {
        m_log->clear();
        m_log->addItems(toStringList(v));
        m_log->scrollToBottom();
    });
    for (const char *s : {"QUEUE:ID", "QUEUE:SEQ", "QUEUE:MACROS", "QUEUE:WHO", "QUEUE:START", "QUEUE:STATE"})
        watch(pv(s), [this](const QVariant &) { rebuildQueue(); });
    watch(pv("QUEUE:ADD"), nullptr);
    watch(pv("QUEUE:REMOVE"), nullptr);

    /* The machines. */
    if (!m_cfg.operational.isEmpty())
        watchMachine(m_cfg.operational);
    for (const RunGroup &g : m_cfg.groups)
        for (const QString &m : g.machines)
            watchMachine(m);
    if (!m_cfg.groups.isEmpty() && !m_cfg.groups.first().machines.isEmpty())
        selectMachine(m_cfg.groups.first().machines.first());

    QTimer *timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &RunWindow::tick);
    timer->start(1000);
    tick();
    refreshRunControls();
    refreshOperational();
}

/** @brief Register PV `name`; `handler`, if given, gets its values. */
void RunWindow::watch(const QString &name, const std::function<void(const QVariant &)> &handler)
{
    if (handler)
        m_onValue.insert(name, handler);
    m_pvs->registerPV(name);
}

/** @brief The last value of `name` as text. */
QString RunWindow::lastText(const QString &name) const
{
    return toStringList(m_last.value(name)).join(", ");
}

/* ---- building ------------------------------------------------------------------ */

/** @brief The title bar: title, connection count and clock. */
QWidget *RunWindow::buildTitleBar()
{
    QWidget *w = new QWidget;
    QHBoxLayout *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    QLabel *title = new QLabel("<b style='font-size:18px'>RunManager</b>"
                               "<span style='color:#9aa8bd'> &nbsp;" + m_cfg.title.toHtmlEscaped() + "</span>");
    m_runId = new QLabel;
    m_runId->setStyleSheet("color:#f6d58a;");
    m_security = new QLabel;
    m_clock = new QLabel;
    m_clock->setStyleSheet("font-family:monospace; color:#c9d1de;");
    h->addWidget(title);
    h->addSpacing(20);
    h->addWidget(m_runId);
    h->addStretch(1);
    h->addWidget(m_security);
    h->addSpacing(16);
    h->addWidget(m_clock);
    QString tls = m_pvs->securityDescription();
    if (tls.startsWith("off"))
        tls.clear();                       // "off (no EPICS_PVA_TLS_KEYCHAIN)": not signed in
    const QString host = QHostInfo::localHostName();
    m_security->setText(tls.isEmpty()
        ? "console " + host + "  <span style='color:#e7b54d'>not signed in: plain pvAccess/CA</span>"
        : "console " + host + "  <span style='color:#52c97a'>" + tls.toHtmlEscaped() + "</span>");
    m_security->setToolTip(tls.isEmpty()
        ? "Commands are sent without a certificate. Set EPICS_PVA_TLS_KEYCHAIN to sign in with x509 over Secure PVA."
        : "Commands are signed with this identity (Secure PVA).");
    return w;
}

/** @brief The operational state strip. */
QWidget *RunWindow::buildOperationalStrip()
{
    QGroupBox *box = new QGroupBox("OPERATIONAL STATE");
    QHBoxLayout *h = new QHBoxLayout(box);
    for (const QString &s : m_cfg.operationalStates) {
        QLabel *chip = new QLabel(s);
        chip->setAlignment(Qt::AlignCenter);
        chip->setMinimumWidth(110);
        chip->setProperty("state", s);
        m_opChips << chip;
        h->addWidget(chip);
    }
    h->addSpacing(12);
    m_opCommands = new QHBoxLayout;
    h->addLayout(m_opCommands);
    m_opMessage = new QLabel;
    m_opMessage->setStyleSheet("color:#9aa8bd;");
    m_opMessage->setWordWrap(true);
    h->addWidget(m_opMessage, 1);
    m_safe = new QPushButton("Go to Safe");
    m_safe->setStyleSheet("QPushButton { background:#4a1a1d; border:1px solid #f0645a; color:#ffd9d6;"
                          " font-weight:600; padding:8px 18px; }");
    m_safe->setToolTip("Sends '" + m_cfg.safeCommand + "' to the operational machine (" + m_cfg.operational +
                       "). An operator convenience, not an emergency stop: those stay hard-wired.");
    m_safe->setEnabled(!m_cfg.operational.isEmpty() && !m_cfg.safeCommand.isEmpty());
    connect(m_safe, &QPushButton::clicked, this, [this]() {
        if (confirm("Go to Safe", "Send '" + m_cfg.safeCommand + "' to the operational machine " +
                                      m_cfg.label(m_cfg.operational) + "?"))
            sendCommand(m_cfg.operational, m_cfg.safeCommand);
    });
    h->addWidget(m_safe);
    if (m_cfg.operational.isEmpty())
        box->setVisible(false);
    return box;
}

/** @brief The run buttons (start, pause, resume, step, abort, break). */
QWidget *RunWindow::buildRunToolbar()
{
    QWidget *w = new QWidget;
    QHBoxLayout *h = new QHBoxLayout(w);
    h->setContentsMargins(0, 0, 0, 0);
    struct B { const char *word; const char *text; const char *tip; bool confirm; };
    const B buttons[] = {
        {"start", "\u25b6  Start", "Start the next run in the queue", false},
        {"pause", "\u275a\u275a  Pause", "Pause after the current action", false},
        {"resume", "\u25b6  Resume", "Go on from where the run paused", false},
        {"step", "\u21e5  Step", "Run one step, then pause", false},
        {"skip", "\u00bb  Skip", "Skip the current step (logged as Skipped)", true},
        {"retry", "\u21bb  Retry", "Run the failed step again", false},
        {"break", "\u25cf  Breakpoint", "Set or clear a breakpoint on the selected step", false},
        {"from", "\u2935  Run from here", "Continue from the selected step", true},
        {"stop", "\u25a0  Stop", "Stop the run (machines stay where they are)", true},
    };
    for (const B &b : buttons) {
        QPushButton *p = new QPushButton(QString::fromUtf8(b.text));
        p->setToolTip(b.tip);
        const QString word = b.word;
        const bool ask = b.confirm;
        connect(p, &QPushButton::clicked, this, [this, word, ask]() { sendRunControl(word, ask); });
        m_ctrl.insert(word, p);
        h->addWidget(p);
    }
    h->addSpacing(16);
    m_runState = new QLabel;
    m_runState->setStyleSheet("font-weight:600;");
    h->addWidget(m_runState);
    m_runMessage = new QLabel;
    m_runMessage->setWordWrap(true);
    h->addWidget(m_runMessage, 1);
    return w;
}

/** @brief The sequence tree of the run. */
QWidget *RunWindow::buildTree()
{
    QGroupBox *box = new QGroupBox("SEQUENCE");
    QVBoxLayout *v = new QVBoxLayout(box);
    m_tree = new QTreeWidget;
    m_tree->setColumnCount(4);
    m_tree->setHeaderLabels(QStringList() << "Step" << "Result" << "Time" << "Message");
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setStretchLastSection(false);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    v->addWidget(m_tree);
    return box;
}

/** @brief The subsystem tiles, one per machine. */
QWidget *RunWindow::buildSubsystems()
{
    QGroupBox *box = new QGroupBox("SUBSYSTEMS");
    QVBoxLayout *outer = new QVBoxLayout(box);
    QScrollArea *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    QWidget *inner = new QWidget;
    QVBoxLayout *v = new QVBoxLayout(inner);
    for (const RunGroup &g : m_cfg.groups) {
        QLabel *name = new QLabel(g.name);
        name->setStyleSheet("color:#9aa8bd; font-weight:600;");
        v->addWidget(name);
        QGridLayout *grid = new QGridLayout;
        grid->setSpacing(4);
        const int columns = 6;
        for (int i = 0; i < g.machines.size(); ++i) {
            const QString m = g.machines.at(i);
            QPushButton *tile = new QPushButton;
            tile->setMinimumSize(96, 44);
            tile->setToolTip(m);
            connect(tile, &QPushButton::clicked, this, [this, m]() { selectMachine(m); });
            Tile t;
            t.button = tile;
            m_tiles.insert(m, t);
            grid->addWidget(tile, i / columns, i % columns);
            refreshTile(m);
        }
        v->addLayout(grid);
    }
    v->addStretch(1);
    scroll->setWidget(inner);
    outer->addWidget(scroll);
    return box;
}

/** @brief The panel of the selected machine: state, message and commands. */
QWidget *RunWindow::buildMachinePanel()
{
    QGroupBox *box = new QGroupBox("MACHINE");
    QVBoxLayout *v = new QVBoxLayout(box);
    QFormLayout *f = new QFormLayout;
    m_mName = new QLabel;
    m_mName->setStyleSheet("font-weight:600; color:#f6d58a;");
    m_mState = new QLabel;
    m_mSince = new QLabel;
    m_mType = new QLabel;
    m_mType->setStyleSheet("color:#9aa8bd;");
    m_mMsg = new QLabel;
    m_mMsg->setWordWrap(true);
    f->addRow("Machine", m_mName);
    f->addRow("State", m_mState);
    f->addRow("Since", m_mSince);
    f->addRow("Type", m_mType);
    f->addRow("Message", m_mMsg);
    v->addLayout(f);

    QHBoxLayout *cmds = new QHBoxLayout;
    cmds->addWidget(new QLabel("Commands now:"));
    m_mCommands = new QHBoxLayout;
    cmds->addLayout(m_mCommands);
    cmds->addStretch(1);
    v->addLayout(cmds);

    QHBoxLayout *line = new QHBoxLayout;
    m_mCommandLine = new QLineEdit;
    m_mCommandLine->setPlaceholderText("any command (the machine refuses one its state does not accept)");
    QPushButton *send = new QPushButton("Send");
    connect(send, &QPushButton::clicked, this, [this]() {
        const QString c = m_mCommandLine->text().trimmed();
        if (!c.isEmpty() && !m_selected.isEmpty())
            sendCommand(m_selected, c);
    });
    connect(m_mCommandLine, &QLineEdit::returnPressed, send, &QPushButton::click);
    m_mEnable = new QCheckBox("Enabled");
    connect(m_mEnable, &QCheckBox::clicked, this, [this](bool on) {
        if (m_selected.isEmpty())
            return;
        if (!on && !confirm("Disable machine", "Disable " + m_cfg.label(m_selected) +
                                                   "? It makes no transitions and refuses commands until enabled."))
        {
            m_mEnable->setChecked(true);
            return;
        }
        m_pvs->writePV(m_selected + "ENABLE", on ? 1.0 : 0.0);
    });
    line->addWidget(m_mCommandLine, 1);
    line->addWidget(send);
    line->addWidget(m_mEnable);
    v->addLayout(line);
    m_mResult = new QLabel;
    m_mResult->setWordWrap(true);
    v->addWidget(m_mResult);
    return box;
}

/** @brief The current step. */
QWidget *RunWindow::buildCurrentStep()
{
    QGroupBox *box = new QGroupBox("CURRENT STEP");
    QFormLayout *f = new QFormLayout(box);
    m_stepPath = new QLabel("-");
    m_stepPath->setStyleSheet("color:#f6d58a; font-weight:600;");
    m_stepGuard = new QLabel("-");
    m_stepGuard->setWordWrap(true);
    m_stepGuard->setStyleSheet("font-family:monospace;");
    f->addRow("Step", m_stepPath);
    f->addRow("Waiting for", m_stepGuard);
    return box;
}

/** @brief The run queue. */
QWidget *RunWindow::buildQueue()
{
    QGroupBox *box = new QGroupBox("RUN QUEUE");
    QVBoxLayout *v = new QVBoxLayout(box);
    m_queue = new QTableWidget(0, 6);
    m_queue->setHorizontalHeaderLabels(QStringList() << "Run" << "Sequence" << "Macros" << "Asked by"
                                                     << "Start" << "State");
    m_queue->horizontalHeader()->setStretchLastSection(true);
    m_queue->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_queue->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_queue->verticalHeader()->setVisible(false);
    m_queue->setMinimumHeight(110);
    v->addWidget(m_queue);
    QHBoxLayout *h = new QHBoxLayout;
    QPushButton *add = new QPushButton("Queue a run...");
    QPushButton *remove = new QPushButton("Remove");
    connect(add, &QPushButton::clicked, this, &RunWindow::queueRun);
    connect(remove, &QPushButton::clicked, this, &RunWindow::removeRun);
    h->addWidget(add);
    h->addWidget(remove);
    h->addStretch(1);
    v->addLayout(h);
    return box;
}

/** @brief The step results. */
QWidget *RunWindow::buildResults()
{
    QGroupBox *box = new QGroupBox("RESULTS");
    QVBoxLayout *v = new QVBoxLayout(box);
    m_counts = new QLabel("-");
    v->addWidget(m_counts);
    m_log = new QListWidget;
    m_log->setMinimumHeight(80);
    m_log->setStyleSheet("font-family:monospace; font-size:12px;");
    v->addWidget(m_log);
    return box;
}

/* ---- machines ------------------------------------------------------------------- */

/** @brief Register the PVs of machine `m`. */
void RunWindow::watchMachine(const QString &m)
{
    watch(m + "STATE", [this, m](const QVariant &) {
        refreshTile(m);
        if (m == m_cfg.operational)
            refreshOperational();
        if (m == m_selected)
            refreshMachinePanel();
    });
    for (const char *s : {"CMDS", "MSG", "SINCE", "TYPE", "ENABLE"})
        watch(m + s, [this, m](const QVariant &) {
            if (m == m_selected)
                refreshMachinePanel();
            if (m == m_cfg.operational)
                refreshOperational();
        });
    watch(m + "CMD", nullptr);
}

/** @brief Select machine `m` for the machine panel. */
void RunWindow::selectMachine(const QString &m)
{
    m_selected = m;
    for (auto it = m_tiles.begin(); it != m_tiles.end(); ++it)
        refreshTile(it.key());
    m_mResult->clear();
    refreshMachinePanel();
}

/** @brief Update the tile of machine `m` (state and colour). */
void RunWindow::refreshTile(const QString &m)
{
    auto it = m_tiles.find(m);
    if (it == m_tiles.end())
        return;
    Tile &t = it.value();
    t.state = lastText(m + "STATE");
    if (!t.button)
        return;                            // the operational machine: shown in the strip
    const bool connected = m_pvs->isConnected(m + "STATE");
    t.button->setText(m_cfg.label(m) + "\n" + (connected ? t.state : QString("not connected")));
    QString style = "QPushButton { " + runlogic::severityStyle(connected ? qMax(0, t.severity) : -1) +
                    " border-radius:6px; padding:4px; }";
    if (m == m_selected)
        style += "QPushButton { border:2px solid #f6d58a; }";
    t.button->setStyleSheet(style);
}

/** @brief Update the machine panel. */
void RunWindow::refreshMachinePanel()
{
    const QString m = m_selected;
    m_mName->setText(m.isEmpty() ? "-" : m_cfg.label(m) + "   (" + m + ")");
    const int sev = m_tiles.contains(m) ? m_tiles.value(m).severity : 0;
    m_mState->setText(lastText(m + "STATE"));
    m_mState->setStyleSheet(runlogic::severityStyle(m_pvs->isConnected(m + "STATE") ? qMax(0, sev) : -1) +
                            " padding:2px 8px; border-radius:4px;");
    m_mSince->setText(lastText(m + "SINCE"));
    m_mType->setText(lastText(m + "TYPE"));
    m_mMsg->setText(lastText(m + "MSG"));

    while (QLayoutItem *item = m_mCommands->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    const QStringList cmds = toStringList(last(m + "CMDS"));
    for (const QString &c : cmds) {
        QPushButton *b = new QPushButton(c);
        b->setStyleSheet("QPushButton { border-color:#e7b54d; color:#f6d58a; }");
        connect(b, &QPushButton::clicked, this, [this, m, c]() { sendCommand(m, c); });
        m_mCommands->addWidget(b);
    }
    if (cmds.isEmpty()) {
        QLabel *none = new QLabel(m_pvs->isConnected(m + "CMDS") ? "none (connecting, disabled, or no commands "
                                                                    "in this state)" : "-");
        none->setStyleSheet("color:#7f8aa3;");
        m_mCommands->addWidget(none);
    }
    /* ENABLE is a bo: it arrives as an enum {index, text}; lastText gives "Enabled"/"Disabled"
       (or the index when the record has no names). */
    const QString en = lastText(m + "ENABLE");
    m_mEnable->setEnabled(m_pvs->isConnected(m + "ENABLE"));
    m_mEnable->setChecked(en.isEmpty() || en == "Enabled" || (en != "Disabled" && en.toDouble() != 0.0));
}

/** @brief Update the operational state strip. */
void RunWindow::refreshOperational()
{
    if (m_cfg.operational.isEmpty())
        return;
    const QString state = lastText(m_cfg.operational + "STATE");
    const int sev = m_tiles.contains(m_cfg.operational) ? m_tiles.value(m_cfg.operational).severity : 0;
    for (QLabel *chip : m_opChips) {
        const bool lit = chip->property("state").toString() == state;
        chip->setStyleSheet(lit ? "background:#e7b54d; color:#1a1205; font-weight:700; border-radius:6px;"
                                  " padding:6px;"
                                : "background:#121a2f; color:#9aa8bd; border:1px solid #3a4866; border-radius:6px;"
                                  " padding:6px;");
    }
    while (QLayoutItem *item = m_opCommands->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    for (const QString &c : toStringList(last(m_cfg.operational + "CMDS"))) {
        if (c == m_cfg.safeCommand)
            continue;                      // the Go to Safe button
        QPushButton *b = new QPushButton(c);
        b->setStyleSheet("QPushButton { border-color:#e7b54d; color:#f6d58a; }");
        const QString command = c;
        connect(b, &QPushButton::clicked, this, [this, command]() {
            if (confirm("Operational state", "Send '" + command + "' to the operational machine " +
                                                 m_cfg.label(m_cfg.operational) + "?"))
                sendCommand(m_cfg.operational, command);
        });
        m_opCommands->addWidget(b);
    }
    QString text = lastText(m_cfg.operational + "MSG");
    if (!m_opChips.isEmpty() && !state.isEmpty() && !m_cfg.operationalStates.contains(state))
        text = state + (text.isEmpty() ? QString() : "  " + text);       // e.g. SAFE or FAULT
    if (!m_pvs->isConnected(m_cfg.operational + "STATE"))
        text = "operational machine " + m_cfg.operational + " not connected";
    m_opMessage->setText(text);
    m_opMessage->setStyleSheet(sev >= 2 ? "color:#ff9b93;" : "color:#9aa8bd;");
}

/* ---- run -------------------------------------------------------------------------- */

/** @brief Enable the run buttons that the run's state allows. */
void RunWindow::refreshRunControls()
{
    const bool service = m_pvs->isConnected(pv("RUN:CTRL"));
    const QStringList allowed = toStringList(last(pv("RUN:CMDS")));
    for (auto it = m_ctrl.begin(); it != m_ctrl.end(); ++it)
        it.value()->setEnabled(service && allowed.contains(it.key()));
    const QString state = lastText(pv("RUN:STATE"));
    if (!service) {
        m_runState->setText("run control not available");
        m_runState->setStyleSheet("color:#7f8aa3;");
        m_runMessage->setText("<span style='color:#7f8aa3'>" + pv("RUN:CTRL") +
                              " not found: start the seqApp with seqRunSetup in its st.cmd "
                              "(paras-sequencer 0.3.0 or later)</span>");
    } else {
        m_runState->setText(state.isEmpty() ? "IDLE" : state);
        const QString s = state.toUpper();
        m_runState->setStyleSheet(s == "RUNNING" ? "color:#52c97a; font-weight:700;"
                                  : s == "PAUSED" ? "color:#f0645a; font-weight:700;"
                                                  : "color:#e7b54d; font-weight:700;");
        /* Always replace: an empty RUN:MSG (IDLE) must clear the "not found" text
           left from before seqApp connected. */
        m_runMessage->setText(lastText(pv("RUN:MSG")).toHtmlEscaped());
    }
    const QString id = lastText(pv("RUN:ID"));
    const QString seq = lastText(pv("RUN:SEQ"));
    m_runId->setText(id.isEmpty() ? QString() : id + "  \u00b7  " + seq);
    m_stepPath->setText(lastText(pv("RUN:STEP")).isEmpty() ? "-" : lastText(pv("RUN:STEP")));
    m_stepGuard->setText(lastText(pv("RUN:GUARD")).isEmpty() ? "-" : lastText(pv("RUN:GUARD")));
    refreshTreeMarks();
}

/**
 * @brief Build the sequence tree again from the run's step list, keeping the
 *        selection.
 */
void RunWindow::rebuildTree()
{
    const QString selected = selectedStepPath();
    m_tree->clear();
    m_treeItems.clear();
    const QList<runlogic::TreeRow> rows = runlogic::treeRows(
        toStringList(last(pv("RUN:TREE:PATH"))), toStringList(last(pv("RUN:TREE:RESULT"))),
        toStringList(last(pv("RUN:TREE:DUR"))), toStringList(last(pv("RUN:TREE:MSG"))));
    if (rows.isEmpty()) {
        /* Nothing queued: say how to fill the tree instead of an empty pane. */
        QTreeWidgetItem *hint = new QTreeWidgetItem(m_tree);
        hint->setText(0, m_pvs->isConnected(pv("RUN:CTRL"))
                             ? "No run queued. Queue a run... (below) shows its steps here; "
                               "set breakpoints, then Start."
                             : "Run control not connected.");
        hint->setForeground(0, QBrush(QColor("#7f8aa3")));
        m_tree->setFirstColumnSpanned(m_tree->indexOfTopLevelItem(hint), QModelIndex(), true);
        return;
    }
    for (const runlogic::TreeRow &r : rows) {
        const QStringList seg = runlogic::pathSegments(r.path);
        QTreeWidgetItem *parent = nullptr;
        QString path;
        for (int i = 0; i < seg.size(); ++i) {
            path += (i ? "/" : "") + seg.at(i);
            QTreeWidgetItem *item = m_treeItems.value(path);
            if (!item) {
                item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_tree);
                item->setText(0, seg.at(i));
                item->setData(0, Qt::UserRole, path);
                item->setExpanded(true);
                m_treeItems.insert(path, item);
            }
            parent = item;
        }
        if (parent) {
            parent->setText(1, runlogic::resultSymbol(r.result) + " " + r.result);
            parent->setText(2, r.duration);
            parent->setText(3, r.message);
            parent->setToolTip(3, r.message);      // the column cuts long messages
            const QString res = r.result.toLower();
            const QColor c = res == "success" ? QColor("#52c97a") : res == "skipped" ? QColor("#9aa8bd")
                           : res == "warning" ? QColor("#e7b54d") : (res == "error" || res == "fatal")
                           ? QColor("#f0645a") : QColor("#c9d1de");
            parent->setForeground(1, QBrush(c));
        }
    }
    if (QTreeWidgetItem *again = m_treeItems.value(selected))
        m_tree->setCurrentItem(again);
    refreshTreeMarks();
}

/** @brief Mark the current step and the breakpoints in the tree. */
void RunWindow::refreshTreeMarks()
{
    const QString current = lastText(pv("RUN:STEP"));
    const QStringList breaks = toStringList(last(pv("RUN:BREAK")));
    const bool paused = lastText(pv("RUN:STATE")).toUpper() == "PAUSED";
    for (auto it = m_treeItems.begin(); it != m_treeItems.end(); ++it) {
        QTreeWidgetItem *item = it.value();
        const QString path = it.key();
        const QStringList seg = runlogic::pathSegments(path);
        const QString name = seg.isEmpty() ? path : seg.last();
        item->setText(0, (breaks.contains(path) ? QString::fromUtf8("\u25cf ") : QString()) + name);
        item->setForeground(0, QBrush(breaks.contains(path) ? QColor("#f0645a") : QColor("#e8ecf3")));
        const bool lit = path == current;
        for (int c = 0; c < 4; ++c)
            item->setBackground(c, lit ? QBrush(paused ? QColor("#3a1a1d") : QColor("#3a2e12")) : QBrush());
        if (lit)
            m_tree->scrollToItem(item);
    }
}

/** @brief Fill the queue table. */
void RunWindow::rebuildQueue()
{
    const QStringList cols[6] = {
        toStringList(last(pv("QUEUE:ID"))),     toStringList(last(pv("QUEUE:SEQ"))),
        toStringList(last(pv("QUEUE:MACROS"))), toStringList(last(pv("QUEUE:WHO"))),
        toStringList(last(pv("QUEUE:START"))),  toStringList(last(pv("QUEUE:STATE")))};
    const int rows = cols[0].size();
    m_queue->setRowCount(rows);
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < 6; ++c)
        {
            QTableWidgetItem *item = new QTableWidgetItem(r < cols[c].size() ? cols[c].at(r).trimmed() : QString());
            item->setToolTip(item->text());
            m_queue->setItem(r, c, item);
        }
    m_queue->resizeColumnsToContents();
}

/** @brief The path of the selected step, or "". */
QString RunWindow::selectedStepPath() const
{
    QTreeWidgetItem *item = m_tree ? m_tree->currentItem() : nullptr;
    return item ? item->data(0, Qt::UserRole).toString() : QString();
}

/* ---- commands ---------------------------------------------------------------------- */

/** @brief Ask a yes/no question (No is the default). */
bool RunWindow::confirm(const QString &title, const QString &text)
{
    return QMessageBox::question(this, title, text, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) ==
           QMessageBox::Yes;
}

/**
 * @brief Write `command` to machine `machine`'s CMD PV and show the outcome.
 */
void RunWindow::sendCommand(const QString &machine, const QString &command)
{
    if (!m_pvs->writePVText(machine + "CMD", command))
        showResult(machine == m_selected ? m_mResult : m_runMessage, false,
                   "cannot send to " + machine + "CMD (not connected)");
    else if (machine == m_selected)
        showResult(m_mResult, true, "sent " + command + " to " + m_cfg.label(machine));
}

/**
 * @brief Send run-control word `word` for the selected step to RUN:CTRL (after
 *        confirmation if `ask`).
 */
void RunWindow::sendRunControl(const QString &word, bool ask)
{
    const QString path = selectedStepPath();
    const bool hasBreak = toStringList(last(pv("RUN:BREAK"))).contains(path);
    const QString ctrl = runlogic::controlWord(word, path, hasBreak);
    if (ctrl.isEmpty()) {
        showResult(m_runMessage, false, "select a step in the sequence first");
        return;
    }
    if (ask && !confirm("Run control", "Send '" + ctrl + "' to the run " + lastText(pv("RUN:ID")) + "?"))
        return;
    if (!m_pvs->writePVText(pv("RUN:CTRL"), ctrl))
        showResult(m_runMessage, false, "cannot send " + ctrl + " (run control not connected)");
}

/** @brief Ask for a sequence and queue a run. */
void RunWindow::queueRun()
{
    QDialog d(this);
    d.setWindowTitle("Queue a run");
    QFormLayout *f = new QFormLayout(&d);
    QComboBox *seq = new QComboBox;
    seq->setEditable(true);
    seq->addItems(m_cfg.sequences);
    QLineEdit *macros = new QLineEdit;
    macros->setPlaceholderText("e.g. RESONATORS=SB M1R1 M1R2");
    f->addRow("Sequence", seq);
    f->addRow("Macros", macros);
    QDialogButtonBox *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    f->addRow(bb);
    if (d.exec() != QDialog::Accepted || seq->currentText().trimmed().isEmpty())
        return;
    const QString request = seq->currentText().trimmed() +
                            (macros->text().trimmed().isEmpty() ? QString() : " " + macros->text().trimmed());
    if (!m_pvs->writePVText(pv("QUEUE:ADD"), request))
        showResult(m_runMessage, false, "cannot queue: " + pv("QUEUE:ADD") + " not connected");
}

/** @brief Remove the selected queued run. */
void RunWindow::removeRun()
{
    const int row = m_queue->currentRow();
    if (row < 0 || !m_queue->item(row, 0))
        return;
    const QString id = m_queue->item(row, 0)->text();
    if (confirm("Remove run", "Remove " + id + " from the queue?") && !m_pvs->writePVText(pv("QUEUE:REMOVE"), id))
        showResult(m_runMessage, false, "cannot remove: " + pv("QUEUE:REMOVE") + " not connected");
}

/** @brief Show `text` in `label` in green (ok) or red. */
void RunWindow::showResult(QLabel *label, bool ok, const QString &text)
{
    label->setText("<span style='color:" + QString(ok ? "#52c97a" : "#ff9b93") + "'>" + text.toHtmlEscaped() +
                   "</span>");
    statusBar()->showMessage(text, 8000);
}

/* ---- PV events ----------------------------------------------------------------------- */

/** @brief A new value: store it and update what shows it. */
void RunWindow::onValue(const QString &name, const QVariant &value)
{
    m_last.insert(name, value);
    auto it = m_onValue.find(name);
    if (it != m_onValue.end() && it.value())
        it.value()(value);
}

/** @brief A machine's STATE alarm: colour its tile. */
void RunWindow::onAlarm(const QString &name, int severity, int, const QString &)
{
    if (!name.endsWith("STATE"))
        return;
    const QString m = name.left(name.size() - 5);
    auto it = m_tiles.find(m);
    if (it != m_tiles.end()) {
        it.value().severity = severity;
        refreshTile(m);
        if (m == m_selected)
            refreshMachinePanel();
    }
    if (m == m_cfg.operational) {
        if (!m_tiles.contains(m)) {
            Tile t;
            t.severity = severity;
            m_tiles.insert(m, t);          // no button: the strip only
        }
        m_tiles[m].severity = severity;
        refreshOperational();
    }
}

/** @brief Count connections and refresh. */
void RunWindow::onConnection(const QString &name, bool connected)
{
    m_connected += connected ? 1 : -1;
    m_statusPvs->setText(QString("PVs connected %1 of %2").arg(qMax(0, m_connected)).arg(m_pvs->registeredPVs().size()));
    if (name.startsWith(pv("RUN:")) || name.startsWith(pv("QUEUE:")))
        refreshRunControls();
    const QString m = name.endsWith("STATE") ? name.left(name.size() - 5) : QString();
    if (!m.isEmpty()) {
        refreshTile(m);
        if (m == m_cfg.operational)
            refreshOperational();
    }
    for (const QString &suffix : {QString("STATE"), QString("CMDS"), QString("ENABLE")})
        if (!m_selected.isEmpty() && name == m_selected + suffix)
            refreshMachinePanel();
}

/** @brief A write finished: report it where the command came from. */
void RunWindow::onWriteCompleted(const QString &name, bool success, const QString &message)
{
    if (name.endsWith("CMD")) {            // a machine's command (run control is RUN:CTRL)
        const QString m = name.left(name.size() - 3);
        if (m == m_selected)
            showResult(m_mResult, success, success ? "accepted" : "refused: " + message);
        else if (!success)
            showResult(m_runMessage, false, m_cfg.label(m) + " refused: " + message);
        return;
    }
    if (!success)
        showResult(m_runMessage, false, name + ": " + message);
}

/** @brief Update the clock. */
void RunWindow::tick()
{
    m_clock->setText(QDateTime::currentDateTime().toString("yyyy-MM-dd  HH:mm:ss"));
}
