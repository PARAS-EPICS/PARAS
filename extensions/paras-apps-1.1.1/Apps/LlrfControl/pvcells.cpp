// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file pvcells.cpp
 * @brief Implementation of pvcells.h: the header describes what it shows, which
 *        PVs it uses and how it is configured.
 */
#include "pvcells.h"

#include "ParasPVManager.h"

#include <QComboBox>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QVariantMap>

namespace {

const char *kBox = "background:black; border:1px solid #555; padding:1px 4px; "
                   "font-family:monospace; font-size:13px;";

/**
 * @brief The text colour of a value: grey when disconnected, else the alarm
 *        colour (green, yellow, red, magenta).
 */
QString colorFor(bool connected, int severity)
{
    if (!connected) return "#777777";
    switch (severity) {
    case 1: return "#ffd000";    // MINOR
    case 2: return "#ff3030";    // MAJOR
    case 3: return "#ff60ff";    // INVALID
    default: return "#22e04a";   // CSS green
    }
}

/** @brief A compact horizontal layout on `w`. */
QHBoxLayout *tightRow(QWidget *w)
{
    QHBoxLayout *l = new QHBoxLayout(w);
    l->setContentsMargins(2, 1, 2, 1);
    l->setSpacing(4);
    return l;
}

/** @brief "-0", "-0.000": noise rounded to zero shows without the sign. */
QString noMinusZero(const QString &text)
{
    if (!text.startsWith('-')) return text;
    bool ok = false;
    const double v = text.toDouble(&ok);
    return ok && v == 0.0 ? text.mid(1) : text;
}

} // namespace

int pvIndex(const QVariant &value)
{
    if (value.type() == QVariant::Map)
        return value.toMap().value("index", -1).toInt();
    bool ok = false;
    const double d = value.toDouble(&ok);
    return ok ? static_cast<int>(d) : -1;
}

// ---------------------------------------------------------------- PvHub

/**
 * @brief A hub on `manager`: forwards its value, connection, alarm and write
 *        signals to the sinks of each PV.
 */
PvHub::PvHub(ParasPVManager *manager, QObject *parent) : QObject(parent), m_manager(manager)
{
    connect(manager, &ParasPVManager::pvValueChanged, this, [this](const QString &pv, const QVariant &v) {
        for (PvSink *s : m_sinks.value(pv)) s->pvValue(v);
    });
    connect(manager, &ParasPVManager::pvConnectionChanged, this, [this](const QString &pv, bool c) {
        if (c) m_connected.insert(pv); else m_connected.remove(pv);
        for (PvSink *s : m_sinks.value(pv)) s->pvConnection(c);
        emit countsChanged(m_connected.size(), m_known.size());
    });
    connect(manager, &ParasPVManager::pvAlarmChanged, this,
            [this](const QString &pv, int severity, int, const QString &message) {
        m_severity.insert(pv, severity);
        m_alarm.insert(pv, message);
        for (PvSink *s : m_sinks.value(pv)) s->pvAlarm(severity, message);
        if (severity >= 2) emit alarmReport(pv, severity, message);
    });
    connect(manager, &ParasPVManager::pvDisplayChanged, this, [this](const QString &pv) {
        for (PvSink *s : m_sinks.value(pv)) s->pvDisplay();
    });
    connect(manager, &ParasPVManager::pvWriteCompleted, this,
            [this](const QString &pv, bool ok, const QString &message) {
        for (PvSink *s : m_sinks.value(pv)) s->pvWriteDone(ok, message);
        emit writeReport(pv, ok, message);
    });
}

void PvHub::add(const QString &pv, PvSink *sink)
{
    if (pv.isEmpty()) return;
    m_sinks[pv].append(sink);
    if (!m_known.contains(pv)) {
        m_known.insert(pv);
        m_manager->registerPV(pv);
        emit countsChanged(m_connected.size(), m_known.size());
    }
    deliverCurrent(pv, sink);
}

/**
 * @brief Move `sink` from PV `from` to PV `to` (a cell whose PV changed with
 *        the selected cavity).
 */
void PvHub::move(PvSink *sink, const QString &from, const QString &to)
{
    if (from == to) return;
    if (!from.isEmpty()) m_sinks[from].removeAll(sink);
    add(to, sink);
}

/** @brief Give a new sink of `pv` the PV's current state at once. */
void PvHub::deliverCurrent(const QString &pv, PvSink *sink)
{
    // A PV another cell registered before gives no new signals: start from its state.
    const bool c = m_manager->isConnected(pv);
    if (c) m_connected.insert(pv);
    sink->pvConnection(c);
    if (m_manager->hasDisplay(pv)) sink->pvDisplay();
    const QVariant v = m_manager->lastValue(pv);
    if (v.isValid()) sink->pvValue(v);
}

QString PvHub::describe(const QString &pv) const
{
    QString d = m_manager->description(pv);
    if (d.isEmpty()) d = m_labels.value(pv);
    if (m_showNames) d += (d.isEmpty() ? QString() : QString("\n")) + pv;
    return d;
}

QString PvHub::name(const QString &pv) const
{
    QString n = m_labels.value(pv);
    if (n.isEmpty()) n = m_manager->description(pv);
    if (n.isEmpty() || m_showNames) n += (n.isEmpty() ? QString() : QString(" ")) + pv;
    return n;
}

// ---------------------------------------------------------------- Lamp

/** @brief A round lamp, 16 x 16 pixels. */
Lamp::Lamp(QWidget *parent) : QWidget(parent), m_dot(new QLabel(this))
{
    setFixedSize(16, 16);
    m_dot->setGeometry(1, 1, 14, 14);
    setColor("#777777");
}

/** @brief Paint the lamp in `color`. */
void Lamp::setColor(const QString &color)
{
    m_dot->setStyleSheet(QString("background:qradialgradient(cx:0.35, cy:0.35, radius:0.7, "
                                 "fx:0.35, fy:0.35, stop:0 white, stop:0.45 %1, stop:1 %1); "
                                 "border:1px solid #333; border-radius:7px;").arg(color));
}

// ---------------------------------------------------------------- ValueCell

/** @brief A read-only value of `pv`. */
ValueCell::ValueCell(PvHub *hub, const QString &pv, QWidget *parent)
    : QWidget(parent), m_hub(hub), m_pv(pv), m_text(new QLabel("----", this))
{
    tightRow(this)->addWidget(m_text);
    m_text->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    restyle();
    hub->add(pv, this);
}

void ValueCell::pvValue(const QVariant &)
{
    m_text->setText(noMinusZero(m_hub->manager()->valueText(m_pv, false)));
}

void ValueCell::pvConnection(bool connected)
{
    m_connected = connected;
    refreshTip();
    if (!connected) m_text->setText("----");
    restyle();
}

/** @brief Set the tooltip: the PV description and its alarm. */
void ValueCell::refreshTip()
{
    m_text->setToolTip(m_hub->describe(m_pv) + (m_alarm.isEmpty() ? QString() : "\nalarm: " + m_alarm));
}

void ValueCell::pvAlarm(int severity, const QString &message)
{
    m_alarm = severity ? message : QString();
    refreshTip();
    m_severity = severity;
    restyle();
}

/** @brief Colour the text by connection and alarm. */
void ValueCell::restyle()
{
    m_text->setStyleSheet(QString(kBox) + "color:" + colorFor(m_connected, m_severity) + ";");
}

// ---------------------------------------------------------------- SetCell

/**
 * @brief An entry that writes `pv` on Enter and shows `readback` (or `pv`).
 */
SetCell::SetCell(PvHub *hub, const QString &pv, const QString &readback, QWidget *parent)
    : QWidget(parent), m_hub(hub), m_pv(pv), m_shown(readback.isEmpty() ? pv : readback),
      m_edit(new QLineEdit(this))
{
    tightRow(this)->addWidget(m_edit);
    m_edit->setAlignment(Qt::AlignRight);
    m_edit->setStyleSheet(QString(kBox) + "color:#22e04a;");
    m_edit->setEnabled(false);
    m_edit->installEventFilter(this);
    connect(m_edit, &QLineEdit::returnPressed, this, [this]() { commit(); });
    if (m_shown != m_pv) {
        m_rbv.value = [this](const QVariant &) {
            m_haveValue = true;
            refreshEnabled();
            if (!m_edit->hasFocus() || !m_edit->isModified()) showValue();
        };
        m_rbv.connection = [this](bool c) {
            m_shownConnected = c;
            refreshEnabled();
            if (!c && !m_edit->hasFocus()) m_edit->setText("----");
        };
        hub->add(m_shown, &m_rbv);
    }
    hub->add(pv, this);
}

/**
 * @brief Enable the entry only while the written and the shown PV are
 *        connected.
 */
void SetCell::refreshEnabled()
{
    const bool shownOk = m_shown == m_pv ? m_connected : m_shownConnected;
    m_edit->setEnabled(m_connected && shownOk && m_haveValue);
}

void SetCell::pvValue(const QVariant &)
{
    if (m_shown != m_pv) return;             // the readback drives the display
    m_haveValue = true;
    refreshEnabled();
    if (!m_edit->hasFocus() || !m_edit->isModified()) showValue();
}

void SetCell::pvConnection(bool connected)
{
    m_connected = connected;
    restyle();
    refreshEnabled();
    if (!connected) m_edit->setText("----");
}

/** @brief Show the current value (discarding an edit). */
void SetCell::showValue()
{
    m_edit->setText(noMinusZero(m_hub->manager()->valueText(m_shown, false)));
    m_edit->setModified(false);
}

/** @brief Write the entered number; a bad number shows the value again. */
void SetCell::commit()
{
    bool ok = false;
    const double v = m_edit->text().trimmed().toDouble(&ok);
    if (!ok) {
        m_edit->setToolTip(m_hub->describe(m_pv) + "\nnot a number: " + m_edit->text());
        showValue();
        return;
    }
    m_hub->manager()->writePV(m_pv, v);
    m_edit->setModified(false);
    m_edit->clearFocus();
}

void SetCell::pvWriteDone(bool ok, const QString &message)
{
    if (!ok) { m_severity = 2; m_alarm = "write refused: " + message; }
    restyle();
    showValue();                             // the IOC's value, not the typed text
}

void SetCell::pvAlarm(int severity, const QString &message)
{
    // A write the IOC took but the device refused leaves the setpoint record in
    // WRITE alarm (as in EPICS) while the readback keeps the old value: show it.
    m_severity = severity;
    m_alarm = severity ? message : QString();
    restyle();
}

/** @brief Border colour by the written record's alarm. */
void SetCell::restyle()
{
    const char *border = m_severity >= 2 ? "border:2px solid #ff3030;" : m_severity == 1 ? "border:2px solid #ffd000;" : "";
    m_edit->setStyleSheet(QString(kBox) + "color:#22e04a;" + border);
    m_edit->setToolTip(m_hub->describe(m_pv)
                       + (m_alarm.isEmpty() ? QString("\nType a value and press Enter to write it; Esc cancels.")
                                            : "\n" + m_alarm));
}

/**
 * @brief Escape restores the value; leaving the entry without Enter writes
 *        nothing.
 */
bool SetCell::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_edit && event->type() == QEvent::KeyPress
            && static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
        showValue();
        m_edit->clearFocus();
        return true;
    }
    if (watched == m_edit && event->type() == QEvent::FocusOut && m_edit->isModified())
        showValue();     // left without Enter: nothing is written
    return QWidget::eventFilter(watched, event);
}

// ---------------------------------------------------------------- ToggleCell

/**
 * @brief A button that toggles `pv` between 0 and 1, showing `readback` (or
 *        `pv`); `confirmOn` asks before switching on.
 */
ToggleCell::ToggleCell(PvHub *hub, const QString &pv, const QString &label, bool confirmOn,
                       const QString &readback, const QStringList &labels, bool lamp, QWidget *parent)
    : QWidget(parent), m_hub(hub), m_pv(pv), m_label(label), m_shown(readback.isEmpty() ? pv : readback),
      m_labels(labels), m_confirmOn(confirmOn), m_lamp(new Lamp(this)), m_button(new QPushButton("----", this))
{
    QHBoxLayout *l = tightRow(this);
    l->addWidget(m_lamp);
    l->addWidget(m_button, 1);
    m_lamp->setVisible(lamp);
    m_button->setEnabled(false);
    connect(m_button, &QPushButton::clicked, this, [this]() { clicked(); });
    if (m_shown != m_pv) {
        m_rbv.value = [this](const QVariant &v) { stateFrom(v, m_shown); };
        m_rbv.connection = [this](bool c) { m_shownConnected = c; refresh(); };
        hub->add(m_shown, &m_rbv);
    }
    hub->add(pv, this);
}

/** @brief Take the on/off state from `value` of `pv`. */
void ToggleCell::stateFrom(const QVariant &value, const QString &pv)
{
    m_haveValue = true;
    m_state = pvIndex(value) != 0;
    m_text = m_labels.size() == 2 ? m_labels[m_state] : m_hub->manager()->valueText(pv, false);
    refresh();
}

void ToggleCell::pvValue(const QVariant &value)
{
    if (m_shown == m_pv) stateFrom(value, m_pv);
}

void ToggleCell::pvConnection(bool connected)
{
    m_connected = connected;
    refresh();
}

/** @brief Update the lamp, text and enabled state. */
void ToggleCell::refresh()
{
    const bool live = m_connected && m_haveValue && (m_shown == m_pv || m_shownConnected);
    m_button->setEnabled(live);
    m_button->setText(live ? m_text : QString("----"));
    m_lamp->setColor(!live ? "#777777" : m_state ? "#20d040" : "#e02020");
    const QString on = m_labels.size() == 2 ? m_labels[1] : QString("ON");
    const QString off = m_labels.size() == 2 ? m_labels[0] : QString("OFF");
    m_button->setToolTip(m_hub->describe(m_pv)
                         + (live ? QString("\nclick to switch to %1").arg(m_state ? off : on)
                                 : QString("\nnot connected"))
                         + (m_severity >= 2 ? "\nalarm: " + m_alarm : QString()));
}

/** @brief Write the opposite state (after confirmation if asked). */
void ToggleCell::clicked()
{
    if (!m_connected || !m_haveValue) return;
    const int target = m_state ? 0 : 1;
    const QString on = m_labels.size() == 2 ? m_labels[1] : QString("ON");
    if (target == 1 && m_confirmOn
            && QMessageBox::question(this, "Confirm", QString("Switch %1 %2?").arg(m_label, on),
                                     QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
        return;
    m_hub->manager()->writePV(m_pv, target);
}

void ToggleCell::pvWriteDone(bool ok, const QString &message)
{
    if (!ok) m_button->setToolTip(m_hub->describe(m_pv) + "\nwrite refused: " + message);
}

void ToggleCell::pvAlarm(int severity, const QString &message)
{
    m_severity = severity;
    m_alarm = message;
    m_button->setStyleSheet(severity >= 2 ? "border:2px solid #ff3030;" : QString());
    refresh();
}

// ---------------------------------------------------------------- LedCell

/** @brief A lamp and the state text of `pv`. */
LedCell::LedCell(PvHub *hub, const QString &pv, QWidget *parent)
    : QWidget(parent), m_hub(hub), m_pv(pv), m_lamp(new Lamp(this)), m_text(new QLabel("----", this))
{
    m_text->setStyleSheet("font-size:11px;");
    QHBoxLayout *l = tightRow(this);
    l->addWidget(m_lamp);
    l->addWidget(m_text, 1);
    hub->add(pv, this);
}

void LedCell::pvValue(const QVariant &value)
{
    const int on = pvIndex(value) != 0;
    m_lamp->setColor(on ? "#20d040" : "#e02020");
    m_text->setText(m_hub->manager()->valueText(m_pv, false));
    m_text->setToolTip(m_hub->describe(m_pv));
}

void LedCell::pvDisplay()
{
    m_text->setToolTip(m_hub->describe(m_pv));
}

void LedCell::pvConnection(bool connected)
{
    m_connected = connected;
    m_text->setToolTip(m_hub->describe(m_pv));
    if (!connected) {
        m_lamp->setColor("#777777");
        m_text->setText("----");
    }
}

// ---------------------------------------------------------------- MenuCell

/** @brief A drop-down that writes the chosen state of enum `pv`. */
MenuCell::MenuCell(PvHub *hub, const QString &pv, QWidget *parent)
    : QWidget(parent), m_hub(hub), m_pv(pv), m_box(new QComboBox(this))
{
    tightRow(this)->addWidget(m_box);
    m_box->setEnabled(false);
    connect(m_box, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this, [this](int i) {
        if (i != m_index) m_hub->manager()->writePV(m_pv, i);
    });
    hub->add(pv, this);
}

void MenuCell::pvDisplay()
{
    m_box->setToolTip(m_hub->describe(m_pv));
    const QStringList choices = m_hub->manager()->enumStrings(m_pv);
    if (choices.isEmpty()) return;
    m_box->blockSignals(true);
    m_box->clear();
    m_box->addItems(choices);
    m_box->setCurrentIndex(m_index);
    m_box->blockSignals(false);
}

void MenuCell::pvValue(const QVariant &value)
{
    m_index = pvIndex(value);
    if (m_box->count() == 0 && value.type() == QVariant::Map) pvDisplay();
    m_box->blockSignals(true);
    m_box->setCurrentIndex(m_index);
    m_box->blockSignals(false);
    m_box->setEnabled(m_connected && m_box->count() > 0);
}

void MenuCell::pvConnection(bool connected)
{
    m_connected = connected;
    m_box->setToolTip(m_hub->describe(m_pv));
    m_box->setEnabled(connected && m_box->count() > 0 && m_index >= 0);
}

// ---------------------------------------------------------------- ButtonCell

/** @brief A button that writes 1 to `pv`. */
ButtonCell::ButtonCell(PvHub *hub, const QString &pv, const QString &text, QWidget *parent)
    : QWidget(parent), m_hub(hub), m_pv(pv), m_button(new QPushButton(text, this))
{
    tightRow(this)->addWidget(m_button);
    m_button->setEnabled(false);
    connect(m_button, &QPushButton::clicked, this, [this]() { m_hub->manager()->writePV(m_pv, 1); });
    hub->add(pv, this);
}

void ButtonCell::pvDisplay()
{
    m_button->setToolTip(m_hub->describe(m_pv) + "\nclick to send");
}

void ButtonCell::pvConnection(bool connected)
{
    m_button->setEnabled(connected);
    m_button->setToolTip(m_hub->describe(m_pv) + "\nclick to send");
}

void ButtonCell::pvWriteDone(bool ok, const QString &message)
{
    m_button->setToolTip(m_hub->describe(m_pv) + (ok ? QString("\nclick to send") : "\nwrite refused: " + message));
}
