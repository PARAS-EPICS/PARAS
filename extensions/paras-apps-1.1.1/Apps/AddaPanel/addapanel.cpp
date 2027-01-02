// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file addapanel.cpp
 * @brief Implementation of addapanel.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "addapanel.h"
#include "trendview.h"
#include "ParasPVLabel.h"
#include "ParasPVLineEdit.h"
#include "ParasPVManager.h"
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

QStringList AddaPanel::pvNames()
{
    return QStringList() << "LOOP" << "SP" << "KP" << "KI" << "PV" << "OUT" << "ERR"
                         << "PERIOD" << "JITTER" << "CYCLES" << "OVERRUNS" << "STATS_RESET"
                         << "TRACE" << "DAC_RBV";
}

/** @brief The panel of the ADDA PID loop IOC with PV prefix `prefix`. */
AddaPanel::AddaPanel(ParasPVManager *pvs, const QString &prefix, QWidget *parent)
    : QWidget(parent), m_pvs(pvs), m_prefix(prefix)
{
    QHBoxLayout *main = new QHBoxLayout(this);

    // Left: the last second of the loop, then the IOC's reason for a refusal
    QVBoxLayout *left = new QVBoxLayout;
    m_trend = new TrendView;
    pvs->registerPV(pv("TRACE"));                    // 1000 points, 10 times a second
    pvs->registerPV(pv("SP"));                       // the dashed line
    left->addWidget(m_trend, 1);
    m_message = new QLabel;
    m_message->setWordWrap(true);
    left->addWidget(m_message);
    main->addLayout(left, 1);

    // Right: the loop's controls, then what it reports
    QGridLayout *g = new QGridLayout;
    int row = 0;
    QPushButton *on = new QPushButton("Loop On");
    QPushButton *off = new QPushButton("Loop Off");
    connect(on, &QPushButton::clicked, this, [this]() { m_pvs->writePV(pv("LOOP"), 1); });
    connect(off, &QPushButton::clicked, this, [this]() { m_pvs->writePV(pv("LOOP"), 0); });
    ParasPVLabel *state = new ParasPVLabel(pvs);
    state->setPVName(pv("LOOP"));                     // "Off" / "On" from ZNAM/ONAM
    g->addWidget(on, row, 0); g->addWidget(off, row, 1); g->addWidget(state, row++, 2);

    const char *settings[][2] = {{"Setpoint", "SP"}, {"KP", "KP"}, {"KI (1/s)", "KI"}};
    for (const auto &s : settings) {
        ParasPVLineEdit *e = new ParasPVLineEdit(pvs);   // Enter writes, the record clamps
        e->setPVName(pv(s[1]));
        g->addWidget(new QLabel(s[0]), row, 0);
        g->addWidget(e, row++, 1);
    }

    const char *reports[][2] = {{"PV", "PV"}, {"OUT", "OUT"}, {"Error", "ERR"}, {"DAC now", "DAC_RBV"},
                                {"Period", "PERIOD"}, {"Jitter", "JITTER"}, {"Cycles", "CYCLES"},
                                {"Overruns", "OVERRUNS"}};
    for (const auto &r : reports) {
        ParasPVLabel *l = new ParasPVLabel(pvs);      // value, units, alarm colour
        l->setPVName(pv(r[1]));
        g->addWidget(new QLabel(r[0]), row, 0);
        g->addWidget(l, row++, 1);
    }
    QPushButton *reset = new QPushButton("Reset timing");
    connect(reset, &QPushButton::clicked, this, [this]() { m_pvs->writePV(pv("STATS_RESET"), 1); });
    g->addWidget(reset, row++, 1);
    main->addLayout(g);

    connect(pvs, &ParasPVManager::pvValueChanged, this, &AddaPanel::onValue);
    connect(pvs, &ParasPVManager::pvAlarmChanged, this, &AddaPanel::onAlarm);
    connect(pvs, &ParasPVManager::pvWriteCompleted, this, &AddaPanel::onWrite);
}

/** @brief A new value: update its widget or the trend. */
void AddaPanel::onValue(const QString &name, const QVariant &value)
{
    if (name == pv("TRACE"))
        m_trend->setTrace(value.toList());
    else if (name == pv("SP"))
        m_trend->setSetpoint(value.toDouble());
}

/**
 * @brief A driver refusal is a WRITE alarm on the output record, with the
 *        reason as its message ("KP must be 0..1000", "DAC is driven by the
 *        loop").
 */
void AddaPanel::onAlarm(const QString &name, int severity, int status, const QString &message)
{
    if (severity > 0 && message.startsWith("WRITE"))
        m_message->setText(name + ": " + message);
    else if (severity == 0 && m_message->text().startsWith(name))
        m_message->setText(QString());
}

/** @brief Show the IOC's reason for a refused write. */
void AddaPanel::onWrite(const QString &name, bool ok, const QString &message)
{
    if (!ok)
        m_message->setText(name + ": " + message);    // not delivered at all
}
