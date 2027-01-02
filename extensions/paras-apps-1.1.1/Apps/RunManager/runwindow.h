/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef RUNWINDOW_H
#define RUNWINDOW_H

/**
 * @file runwindow.h
 * @brief The RunManager console window (README.md).
 *
 * It only reads and writes PVs of the seqApp (paras-sequencer): no private
 * protocol, so any number of consoles can watch and command the same run.
 *
 *   title bar            machine, console host, how this console is signed
 *                        in (Secure PVA x509 or plain), clock
 *   operational strip    the operational states, the current one lit; its
 *                        commands allowed now (CMDS) as buttons; its
 *                        message; Go to Safe
 *   run toolbar          Start Pause Resume Step Skip Retry Breakpoint
 *                        Run-from-here Stop: RUN:CTRL, enabled from RUN:CMDS
 *   sequence tree        RUN:TREE:* (steps, results, durations, messages),
 *                        RUN:STEP lit, RUN:BREAK marked
 *   subsystems           one tile per machine: STATE with its alarm colour
 *   machine              the selected machine: STATE, SINCE, TYPE, MSG,
 *                        commands allowed now (CMDS) as buttons, a command
 *                        line, ENABLE
 *   current step         RUN:STEP, RUN:GUARD (live values, time held)
 *   run queue            QUEUE:* columns; queue a run (QUEUE:ADD), remove
 *                        one (QUEUE:REMOVE)
 *   results              RUN:COUNTS, RUN:LOG
 */

#include <QHash>
#include <QMainWindow>
#include <QSet>
#include <QStringList>
#include <QVariant>

#include <functional>

#include "runconfig.h"

class ParasPVManager;
class QCheckBox;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTableWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QWidget;

/**
 * @brief The RunManager window: run control, sequence tree, queue, results and
 *        the machine tiles.
 */
class RunWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit RunWindow(const RunConfig &config, QWidget *parent = nullptr);

private slots:
    void onValue(const QString &pv, const QVariant &value);
    void onAlarm(const QString &pv, int severity, int status, const QString &message);
    void onConnection(const QString &pv, bool connected);
    void onWriteCompleted(const QString &pv, bool success, const QString &message);
    void tick();

private:
    /** @brief The widgets of one machine tile. */
    struct Tile
    {
        QPushButton *button = nullptr;    // the tile: label and state, click selects
        QString state;
        int severity = -1;                // -1: not connected
    };

    RunConfig m_cfg;
    ParasPVManager *m_pvs;
    QHash<QString, std::function<void(const QVariant &)> > m_onValue;
    QHash<QString, Tile> m_tiles;         ///< by machine prefix
    QString m_selected;                   ///< selected machine prefix
    QHash<QString, QVariant> m_last;      ///< last value of every PV used
    int m_connected = 0;

    /** @brief title bar */
    QLabel *m_clock;
    QLabel *m_security;
    QLabel *m_runId;
    /** @brief operational strip */
    QList<QLabel *> m_opChips;
    QHBoxLayout *m_opCommands;            ///< the operational machine's commands allowed now
    QLabel *m_opMessage;
    QPushButton *m_safe;
    /** @brief run toolbar */
    QHash<QString, QPushButton *> m_ctrl; ///< control word -> button
    QLabel *m_runState;
    QLabel *m_runMessage;
    /** @brief sequence tree */
    QTreeWidget *m_tree;
    QHash<QString, QTreeWidgetItem *> m_treeItems;   ///< path -> item
    /** @brief machine panel */
    QLabel *m_mName, *m_mState, *m_mSince, *m_mType, *m_mMsg, *m_mResult;
    QHBoxLayout *m_mCommands;
    QLineEdit *m_mCommandLine;
    QCheckBox *m_mEnable;
    /** @brief current step */
    QLabel *m_stepPath, *m_stepGuard;
    /** @brief queue and results */
    QTableWidget *m_queue;
    QLabel *m_counts;
    QListWidget *m_log;
    QLabel *m_statusPvs;

    /** @brief The PV `suffix` with the configured prefix. */
    QString pv(const QString &suffix) const { return m_cfg.prefix + suffix; }
    void watch(const QString &name, const std::function<void(const QVariant &)> &handler);
    /** @brief The last value of `name`. */
    QVariant last(const QString &name) const { return m_last.value(name); }
    QString lastText(const QString &name) const;

    QWidget *buildTitleBar();
    QWidget *buildOperationalStrip();
    QWidget *buildRunToolbar();
    QWidget *buildTree();
    QWidget *buildSubsystems();
    QWidget *buildMachinePanel();
    QWidget *buildCurrentStep();
    QWidget *buildQueue();
    QWidget *buildResults();

    void watchMachine(const QString &machine);
    void selectMachine(const QString &machine);
    void refreshTile(const QString &machine);
    void refreshMachinePanel();
    void refreshOperational();
    void refreshRunControls();
    void rebuildTree();
    void refreshTreeMarks();
    void rebuildQueue();

    void sendCommand(const QString &machine, const QString &command);
    void sendRunControl(const QString &word, bool confirm);
    QString selectedStepPath() const;
    bool confirm(const QString &title, const QString &text);
    void queueRun();
    void removeRun();
    void showResult(QLabel *label, bool ok, const QString &text);
};

/** @brief Display helpers, kept apart from the widgets. */
namespace runlogic {
/**
 * @brief Alarm severity -> tile colours (background, text). -1: not connected.
 */
QString severityStyle(int severity);
/**
 * @brief A step result -> the symbol shown in the tree ("Success" -> check
 *        mark).
 */
QString resultSymbol(const QString &result);
/** @brief Parallel RUN:TREE columns -> rows; short columns padded with "". */
struct TreeRow { QString path, result, duration, message; };
QList<TreeRow> treeRows(const QStringList &paths, const QStringList &results,
                        const QStringList &durations, const QStringList &messages);
/**
 * @brief "Init/Check MPS" -> {"Init", "Check MPS"}; empty segments dropped.
 */
QStringList pathSegments(const QString &path);
/**
 * @brief RUN:CTRL words the toolbar sends for a button and the selected step.
 */
QString controlWord(const QString &button, const QString &stepPath, bool stepHasBreakpoint);
}

#endif
