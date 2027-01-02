// SPDX-License-Identifier: LicenseRef-PARAS
#ifndef PVCELLS_H
#define PVCELLS_H
/**
 * @file pvcells.h
 * @brief Table cells of LlrfControl, each bound to one PV, and PvHub, which
 *        delivers ParasPVManager's signals to the cells of each PV (one
 *        connection for the whole window instead of one per cell).
 *
 *   ValueCell   readback, CSS style (green on black), alarm colours
 *   SetCell     number, written on Enter (Esc: back to the PV's value); with a
 *               readback PV (X_RBV) it shows the readback and writes X
 *   ToggleCell  lamp + state; a click writes the other state (confirm: ask first
 *               for ON); with a readback PV the state shown is the readback's;
 *               labels give the two state texts (the site bo records all say Stop/Run)
 *   LedCell     lamp + state text (green when 1)
 *   MenuCell    choice list from the PV's enum strings
 *   ButtonCell  momentary command: writes 1
 */
#include <functional>

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QWidget>

class ParasPVManager;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

/** @brief Something that shows one PV: PvHub calls these as the PV changes. */
class PvSink
{
public:
    /** @brief Nothing to free. */
    virtual ~PvSink() {}
    /** @brief A new value. */
    virtual void pvValue(const QVariant &value) = 0;
    /** @brief Connected or disconnected. */
    virtual void pvConnection(bool connected) = 0;
    /** @brief A new alarm (severity 0 = none); the default ignores it. */
    virtual void pvAlarm(int severity, const QString &message) { (void)severity; (void)message; }
    /**
     * @brief The PV's display data (DESC, units) arrived; the default ignores
     *        it.
     */
    virtual void pvDisplay() {}
    /** @brief A write finished; the default ignores it. */
    virtual void pvWriteDone(bool ok, const QString &message) { (void)ok; (void)message; }
};

/** @brief A sink made of functions (graphs, the units column). */
class FnSink : public PvSink
{
public:
    std::function<void(const QVariant &)> value;
    std::function<void(bool)> connection;
    std::function<void()> display;
    /** @brief Calls `value`. */
    void pvValue(const QVariant &v) override { if (value) value(v); }
    /** @brief Calls `connection`. */
    void pvConnection(bool c) override { if (connection) connection(c); }
    /** @brief Calls `display`. */
    void pvDisplay() override { if (display) display(); }
};

/**
 * @brief Shares the PVs of many cells: one registration per PV, every sink of
 *        the PV gets its changes.
 */
class PvHub : public QObject
{
    Q_OBJECT
public:
    explicit PvHub(ParasPVManager *manager, QObject *parent = nullptr);
    /** @brief The PV manager. */
    ParasPVManager *manager() const { return m_manager; }
    void add(const QString &pv, PvSink *sink);              ///< registers the PV if new
    void move(PvSink *sink, const QString &from, const QString &to);
    /** @brief The number of PVs. */
    int total() const { return m_known.size(); }
    /** @brief The number connected. */
    int connected() const { return m_connected.size(); }
    /** @brief The alarm severity of `pv`. */
    int severity(const QString &pv) const { return m_severity.value(pv, 0); }
    /**
     * @brief Tooltips and messages name a PV by its description (DESC), or by
     *        the label the window gave it ("SB Setpoint: Amplitude") when it
     *        has none; the PV name only with --show-pv-names.
     */
    void setShowPvNames(bool on) { m_showNames = on; }
    /** @brief The label of `pv` for messages, if it has none yet. */
    void setLabel(const QString &pv, const QString &label) { if (!m_labels.contains(pv)) m_labels.insert(pv, label); }
    /** @brief The label of `pv`. */
    QString label(const QString &pv) const { return m_labels.value(pv); }
    QString describe(const QString &pv) const;     ///< for tooltips
    QString name(const QString &pv) const;         ///< one line, for the status bar
    /** @brief The alarm message of `pv`. */
    QString alarmMessage(const QString &pv) const { return m_alarm.value(pv); }

signals:
    void countsChanged(int connected, int total);
    void writeReport(const QString &pv, bool ok, const QString &message);
    void alarmReport(const QString &pv, int severity, const QString &message);   ///< MAJOR, INVALID

private:
    void deliverCurrent(const QString &pv, PvSink *sink);
    ParasPVManager *m_manager;
    QHash<QString, QList<PvSink *> > m_sinks;
    QSet<QString> m_known, m_connected;
    QHash<QString, int> m_severity;
    QHash<QString, QString> m_alarm;
    QHash<QString, QString> m_labels;
    bool m_showNames = false;
};

/** @brief Lamp: a round colour (no text). */
class Lamp : public QWidget
{
    Q_OBJECT
public:
    explicit Lamp(QWidget *parent = nullptr);
    void setColor(const QString &color);
private:
    QLabel *m_dot;
};

/** @brief A read-only value, coloured by alarm. */
class ValueCell : public QWidget, public PvSink
{
    Q_OBJECT
public:
    ValueCell(PvHub *hub, const QString &pv, QWidget *parent = nullptr);
    void pvValue(const QVariant &value) override;
    void pvConnection(bool connected) override;
    void pvAlarm(int severity, const QString &message) override;
    void pvDisplay() override { refreshTip(); }
private:
    void restyle();
    void refreshTip();
    QString m_alarm;
    PvHub *m_hub;
    QString m_pv;
    QLabel *m_text;
    bool m_connected = false;
    int m_severity = 0;
};

/** @brief A setpoint entry (Enter writes, Escape cancels). */
class SetCell : public QWidget, public PvSink
{
    Q_OBJECT
public:
    SetCell(PvHub *hub, const QString &pv, const QString &readback = QString(), QWidget *parent = nullptr);
    void pvValue(const QVariant &value) override;
    void pvConnection(bool connected) override;
    void pvWriteDone(bool ok, const QString &message) override;
    void pvAlarm(int severity, const QString &message) override;    ///< of the written record
    void pvDisplay() override { restyle(); }
    bool eventFilter(QObject *watched, QEvent *event) override;
private:
    void commit();
    void showValue();
    void refreshEnabled();
    void restyle();
    int m_severity = 0;
    QString m_alarm;
    PvHub *m_hub;
    QString m_pv, m_shown;          ///< written PV; PV whose value is shown (readback or the same)
    QLineEdit *m_edit;
    FnSink m_rbv;
    bool m_connected = false, m_haveValue = false, m_shownConnected = false;
};

/** @brief An on/off button with a lamp. */
class ToggleCell : public QWidget, public PvSink
{
    Q_OBJECT
public:
    ToggleCell(PvHub *hub, const QString &pv, const QString &label, bool confirmOn,
               const QString &readback = QString(), const QStringList &labels = QStringList(),
               bool lamp = true, QWidget *parent = nullptr);
    void pvValue(const QVariant &value) override;
    void pvConnection(bool connected) override;
    void pvWriteDone(bool ok, const QString &message) override;
    void pvAlarm(int severity, const QString &message) override;    ///< of the written record
    void pvDisplay() override { refresh(); }
private:
    void clicked();
    void refresh();
    int m_severity = 0;
    QString m_alarm;
    void stateFrom(const QVariant &value, const QString &pv);
    PvHub *m_hub;
    QString m_pv, m_label, m_shown;
    QStringList m_labels;
    bool m_confirmOn;
    Lamp *m_lamp;
    QPushButton *m_button;
    FnSink m_rbv;
    bool m_connected = false, m_haveValue = false, m_shownConnected = false;
    int m_state = 0;
    QString m_text;
};

/** @brief A lamp and state text. */
class LedCell : public QWidget, public PvSink
{
    Q_OBJECT
public:
    LedCell(PvHub *hub, const QString &pv, QWidget *parent = nullptr);
    void pvValue(const QVariant &value) override;
    void pvConnection(bool connected) override;
    void pvDisplay() override;
private:
    PvHub *m_hub;
    QString m_pv;
    Lamp *m_lamp;
    QLabel *m_text;
    bool m_connected = false;
};

/** @brief A drop-down of an enum PV. */
class MenuCell : public QWidget, public PvSink
{
    Q_OBJECT
public:
    MenuCell(PvHub *hub, const QString &pv, QWidget *parent = nullptr);
    void pvValue(const QVariant &value) override;
    void pvConnection(bool connected) override;
    void pvDisplay() override;
private:
    PvHub *m_hub;
    QString m_pv;
    QComboBox *m_box;
    int m_index = -1;
    bool m_connected = false;
};

/** @brief A button that writes 1 (a command). */
class ButtonCell : public QWidget, public PvSink
{
    Q_OBJECT
public:
    ButtonCell(PvHub *hub, const QString &pv, const QString &text, QWidget *parent = nullptr);
    /** @brief Values are not shown. */
    void pvValue(const QVariant &value) override { (void)value; }
    void pvConnection(bool connected) override;
    void pvDisplay() override;
    void pvWriteDone(bool ok, const QString &message) override;
private:
    PvHub *m_hub;
    QString m_pv;
    QPushButton *m_button;
};

/** @brief Number of an enum ({index, text}) or numeric value; -1 if none. */
int pvIndex(const QVariant &value);

#endif
