// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file AxisPanel.cpp
 * @brief Implementation of AxisPanel.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "AxisPanel.h"
#include "ParasPVBinding.h"
#include "ParasPVManager.h"

#include <QDoubleValidator>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QVariantMap>

#include <cmath>

namespace {
const char *kValueStyle = "font-size:18px;font-weight:bold;";
}

/** @brief The panel of one axis. */
AxisPanel::AxisPanel(ParasPVManager *manager, const AxisConfig &config, QWidget *parent)
    : QGroupBox(parent), m_manager(manager), m_cfg(config)
{
    setTitle(tr("Steerer %1  (%2)").arg(m_cfg.title, m_cfg.prefix));

    QGridLayout *grid = new QGridLayout(this);
    int row = 0;
    auto addRow = [&](const QString &name, QLabel *&value, const QString &unit) {
        value = new QLabel(QStringLiteral("---"), this);
        value->setStyleSheet(kValueStyle);
        value->setMinimumWidth(110);
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        grid->addWidget(new QLabel(name, this), row, 0);
        grid->addWidget(value, row, 1);
        grid->addWidget(new QLabel(unit, this), row, 2);
        ++row;
    };
    addRow(tr("Setpoint"), m_setLabel, tr("A"));
    addRow(tr("Measured current"), m_measILabel, tr("A"));
    addRow(tr("Measured voltage"), m_measVLabel, tr("V"));
    addRow(tr("Output"), m_powerLabel, QString());

    // Typed setpoint (A). A QLineEdit: the keyboard jog ignores its keys.
    m_entry = new QLineEdit(this);
    m_entry->setPlaceholderText(tr("%1 to %2 A").arg(m_cfg.minA).arg(m_cfg.maxA));
    QDoubleValidator *validator = new QDoubleValidator(m_cfg.minA, m_cfg.maxA, 4, m_entry);
    validator->setNotation(QDoubleValidator::StandardNotation);
    m_entry->setValidator(validator);
    m_apply = new QPushButton(tr("Set"), this);
    grid->addWidget(new QLabel(tr("New setpoint"), this), row, 0);
    grid->addWidget(m_entry, row, 1);
    grid->addWidget(m_apply, row, 2);
    ++row;

    m_on = new QPushButton(tr("Output ON"), this);
    m_off = new QPushButton(tr("Output OFF"), this);
    QHBoxLayout *power = new QHBoxLayout();
    power->addWidget(m_on);
    power->addWidget(m_off);
    grid->addLayout(power, row, 0, 1, 3);

    connect(m_apply, &QPushButton::clicked, this, &AxisPanel::applySetpoint);
    connect(m_entry, &QLineEdit::returnPressed, this, &AxisPanel::applySetpoint);
    connect(m_on, &QPushButton::clicked, this, &AxisPanel::powerOn);
    connect(m_off, &QPushButton::clicked, this, &AxisPanel::powerOff);
    m_apply->setEnabled(false);
    m_on->setEnabled(false);
    m_off->setEnabled(false);

    // Bindings: connect their signals before setPVName(), which may report
    // the current state at once when another widget already uses the PV.
    m_set = new ParasPVBinding(m_manager, this);
    connect(m_set, &ParasPVBinding::valueChanged, this, [this](const QVariant &v) {
        bool ok = false;
        m_setLabel->setText(valueText(v, m_cfg.countsPerAmp, 4, &ok));
        if (ok) {
            m_setA = v.toDouble() / m_cfg.countsPerAmp;
            m_haveSet = true;
        }
    });
    connect(m_set, &ParasPVBinding::connectionChanged, this, [this](bool c) {
        m_setConnected = c;
        if (!c) m_haveSet = false;
        showConnected(m_setLabel, c);
        m_apply->setEnabled(c);
    });
    connect(m_set, &ParasPVBinding::alarmChanged, this,
            [this](int severity, int, const QString &) { showAlarm(m_setLabel, severity); });
    connect(m_set, &ParasPVBinding::writeCompleted, this, [this](bool ok, const QString &msg) {
        if (!ok) emit message(tr("%1: setpoint write failed: %2").arg(m_cfg.title, msg), true);
    });
    m_set->setPVName(m_cfg.pv("SetI_con"));

    m_measI = new ParasPVBinding(m_manager, this);
    connect(m_measI, &ParasPVBinding::valueChanged, this,
            [this](const QVariant &v) { m_measILabel->setText(valueText(v, 1.0, 4)); });
    connect(m_measI, &ParasPVBinding::connectionChanged, this,
            [this](bool c) { showConnected(m_measILabel, c); });
    connect(m_measI, &ParasPVBinding::alarmChanged, this,
            [this](int severity, int, const QString &) { showAlarm(m_measILabel, severity); });
    m_measI->setPVName(m_cfg.pv("Measure_I"));

    m_measV = new ParasPVBinding(m_manager, this);
    connect(m_measV, &ParasPVBinding::valueChanged, this,
            [this](const QVariant &v) { m_measVLabel->setText(valueText(v, 1.0, 2)); });
    connect(m_measV, &ParasPVBinding::connectionChanged, this,
            [this](bool c) { showConnected(m_measVLabel, c); });
    m_measV->setPVName(m_cfg.pv("Measure_V"));

    m_power = new ParasPVBinding(m_manager, this);
    connect(m_power, &ParasPVBinding::valueChanged, this, [this](const QVariant &v) {
        const QString text = v.toMap().value(QStringLiteral("text")).toString();
        m_powerLabel->setText(text.isEmpty() ? v.toString() : text);
        const bool on = v.toMap().value(QStringLiteral("index")).toInt() == m_cfg.onValue;
        m_powerLabel->setStyleSheet(QString(kValueStyle) +
                                    (on ? "color:#1a7f37;" : "color:#555;"));
    });
    connect(m_power, &ParasPVBinding::connectionChanged, this,
            [this](bool c) { showConnected(m_powerLabel, c); });
    m_power->setPVName(m_cfg.pv("GetPS_ONOFF"));

    m_powerCmd = new ParasPVBinding(m_manager, this);
    connect(m_powerCmd, &ParasPVBinding::connectionChanged, this, [this](bool c) {
        m_on->setEnabled(c);
        m_off->setEnabled(c);
    });
    connect(m_powerCmd, &ParasPVBinding::writeCompleted, this, [this](bool ok, const QString &msg) {
        if (!ok) {
            emit message(tr("%1: output command failed: %2").arg(m_cfg.title, msg), true);
            return;
        }
        // test.db never processes GetPS_ONOFF after a command (the second
        // FLNK of SetPS_ONOFF replaces the first): read it now.
        if (m_powerProc && !m_powerProc->writeValue(1))
            emit message(tr("%1: could not refresh the output status").arg(m_cfg.title), true);
    });
    m_powerCmd->setPVName(m_cfg.pv("SetPS_ONOFF"));

    if (m_cfg.refreshStatus) {
        m_powerProc = new ParasPVBinding(m_manager, this);
        m_powerProc->setPVName(m_cfg.statusRefreshPV.isEmpty()
                                   ? QStringLiteral("ca://") + m_cfg.prefix + QStringLiteral(":GetPS_ONOFF.PROC")
                                   : m_cfg.statusRefreshPV);
        connect(m_powerProc, &ParasPVBinding::writeCompleted, this, [this](bool ok, const QString &msg) {
            if (!ok) emit message(tr("%1: output status refresh failed: %2").arg(m_cfg.title, msg), true);
        });
    }
}

/** @brief A value scaled and formatted; `ok` says whether it was a number. */
QString AxisPanel::valueText(const QVariant &v, double scale, int precision, bool *ok)
{
    bool isNumber = false;
    const double d = v.toDouble(&isNumber);
    if (ok) *ok = isNumber && std::isfinite(d);
    if (!isNumber || !std::isfinite(d))
        return v.toString();
    return QString::number(d / scale, 'f', precision);
}

/** @brief Colour `label` by alarm severity. */
void AxisPanel::showAlarm(QLabel *label, int severity)
{
    // EPICS alarm colours: none, MINOR yellow, MAJOR red, INVALID magenta.
    static const char *colour[] = { "", "background:#ffe680;", "background:#ff8080;",
                                    "background:#e0a0ff;" };
    const int s = severity < 0 ? 0 : (severity > 3 ? 3 : severity);
    label->setStyleSheet(QString(kValueStyle) + colour[s]);
    label->setToolTip(s ? QObject::tr("Alarm severity %1").arg(s) : QString());
}

/** @brief Grey `label` when disconnected. */
void AxisPanel::showConnected(QLabel *label, bool connected)
{
    if (!connected) {
        label->setText(QStringLiteral("---"));
        label->setStyleSheet(QString(kValueStyle) + "color:#999;");
        label->setToolTip(tr("Not connected"));
    } else {
        label->setStyleSheet(kValueStyle);
        label->setToolTip(QString());
    }
}

/** @brief Write the entered current. */
void AxisPanel::applySetpoint()
{
    bool ok = false;
    const double a = QLocale().toDouble(m_entry->text(), &ok);
    const double a2 = ok ? a : m_entry->text().toDouble(&ok);
    if (!ok || !std::isfinite(a2)) {
        emit message(tr("%1: enter a number in A").arg(m_cfg.title), true);
        return;
    }
    if (a2 < m_cfg.minA || a2 > m_cfg.maxA) {
        emit message(tr("%1: %2 A is outside %3 to %4 A")
                     .arg(m_cfg.title).arg(a2).arg(m_cfg.minA).arg(m_cfg.maxA), true);
        return;
    }
    if (!m_setConnected || !m_haveSet) {
        emit message(tr("%1: setpoint not connected").arg(m_cfg.title), true);
        return;
    }
    if (std::fabs(a2 - m_setA) > m_cfg.confirmJumpA) {
        const QMessageBox::StandardButton b = QMessageBox::question(
            this, tr("Confirm setpoint"),
            tr("Change steerer %1 from %2 A to %3 A?")
                .arg(m_cfg.title).arg(m_setA, 0, 'f', 4).arg(a2, 0, 'f', 4),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (b != QMessageBox::Yes)
            return;
    }
    if (!m_set->writeValue(a2 * m_cfg.countsPerAmp))
        emit message(tr("%1: setpoint write rejected").arg(m_cfg.title), true);
    else {
        emit message(tr("%1: setpoint %2 A sent").arg(m_cfg.title).arg(a2, 0, 'f', 4), false);
        m_entry->clear();
    }
}

/** @brief Switch the power supply on. */
void AxisPanel::powerOn()
{
    sendPower(m_cfg.onValue, tr("ON"));
}

/** @brief Ask, then switch the power supply off. */
void AxisPanel::powerOff()
{
    const QMessageBox::StandardButton b = QMessageBox::question(
        this, tr("Confirm output off"),
        tr("Switch steerer %1 output OFF?").arg(m_cfg.title),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (b == QMessageBox::Yes)
        sendPower(m_cfg.offValue, tr("OFF"));
}

/** @brief Write the power command and report it. */
void AxisPanel::sendPower(int value, const QString &what)
{
    if (!m_powerCmd->writeValue(value))
        emit message(tr("%1: output %2 rejected").arg(m_cfg.title, what), true);
    else
        emit message(tr("%1: output %2 sent").arg(m_cfg.title, what), false);
}
