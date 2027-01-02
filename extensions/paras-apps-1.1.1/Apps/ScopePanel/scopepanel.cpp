// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file scopepanel.cpp
 * @brief Implementation of scopepanel.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "scopepanel.h"
#include "scopeview.h"
#include "ParasPVLabel.h"
#include "ParasPVLineEdit.h"
#include "ParasPVManager.h"
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

QStringList ScopePanel::pvNames()
{
    return QStringList() << "Run" << "Run_RBV" << "TimePerDivSelect" << "TimePerDiv_RBV"
                         << "VoltsPerDivSelect" << "VoltsPerDiv_RBV" << "VoltOffset" << "TriggerDelay"
                         << "NoiseAmplitude" << "UpdateTime" << "UpdateTime_RBV" << "Waveform_RBV"
                         << "MinValue_RBV" << "MaxValue_RBV" << "MeanValue_RBV";
}

/** @brief The panel of the scope IOC with PV prefix `prefix`. */
ScopePanel::ScopePanel(ParasPVManager *pvs, const QString &prefix, QWidget *parent)
    : QWidget(parent), m_pvs(pvs), m_prefix(prefix)
{
    QHBoxLayout *main = new QHBoxLayout(this);

    // Left: the screen, then the status of the last write
    QVBoxLayout *left = new QVBoxLayout;
    m_view = new ScopeView;
    pvs->registerPV(pv("Waveform_RBV"));             // 1000 points, every UpdateTime
    left->addWidget(m_view, 1);
    m_message = new QLabel;
    left->addWidget(m_message);
    main->addLayout(left, 1);

    // Right: controls and read-backs
    QGridLayout *g = new QGridLayout;
    int row = 0;
    QPushButton *run = new QPushButton("Run");
    QPushButton *stop = new QPushButton("Stop");
    connect(run, &QPushButton::clicked, this, [this]() { m_pvs->writePV(pv("Run"), 1); });
    connect(stop, &QPushButton::clicked, this, [this]() { m_pvs->writePV(pv("Run"), 0); });
    ParasPVLabel *running = new ParasPVLabel(pvs);
    running->setPVName(pv("Run_RBV"));                // "Stop" / "Run" from ZNAM/ONAM
    g->addWidget(run, row, 0); g->addWidget(stop, row, 1); g->addWidget(running, row++, 2);

    m_timePerDiv = menu("TimePerDivSelect");
    m_voltsPerDiv = menu("VoltsPerDivSelect");
    g->addWidget(new QLabel("Time/div"), row, 0);  g->addWidget(m_timePerDiv, row, 1);
    ParasPVLabel *tdiv = new ParasPVLabel(pvs);  tdiv->setPVName(pv("TimePerDiv_RBV"));
    g->addWidget(tdiv, row++, 2);
    g->addWidget(new QLabel("Volts/div"), row, 0); g->addWidget(m_voltsPerDiv, row, 1);
    ParasPVLabel *vdiv = new ParasPVLabel(pvs);  vdiv->setPVName(pv("VoltsPerDiv_RBV"));
    g->addWidget(vdiv, row++, 2);

    const char *setpoints[][2] = {{"Offset (V)", "VoltOffset"}, {"Trigger delay (s)", "TriggerDelay"},
                                  {"Noise (V)", "NoiseAmplitude"}, {"Update time (s)", "UpdateTime"}};
    for (const auto &s : setpoints) {
        ParasPVLineEdit *e = new ParasPVLineEdit(pvs);
        e->setPVName(pv(s[1]));
        g->addWidget(new QLabel(s[0]), row, 0);
        g->addWidget(e, row++, 1);
    }
    const char *readbacks[][2] = {{"Min", "MinValue_RBV"}, {"Max", "MaxValue_RBV"}, {"Mean", "MeanValue_RBV"},
                                  {"Update time", "UpdateTime_RBV"}};
    for (const auto &r : readbacks) {
        ParasPVLabel *l = new ParasPVLabel(pvs);      // value, units, alarm colour
        l->setPVName(pv(r[1]));
        g->addWidget(new QLabel(r[0]), row, 0);
        g->addWidget(l, row++, 1);
    }
    main->addLayout(g);

    connect(pvs, &ParasPVManager::pvValueChanged, this, &ScopePanel::onValue);
    connect(pvs, &ParasPVManager::pvDisplayChanged, this, &ScopePanel::onDisplay);
    connect(pvs, &ParasPVManager::pvWriteCompleted, this, &ScopePanel::onWrite);
}

/**
 * @brief An mbbo as a combo box: its states come from the IOC (ZRST, ONST,
 *        ...).
 */
QComboBox *ScopePanel::menu(const char *record)
{
    QComboBox *box = new QComboBox;
    const QString name = pv(record);
    m_pvs->registerPV(name);
    connect(box, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
            [this, name](int index) { m_pvs->writePV(name, index); });   // the state number
    return box;
}

/** @brief Fill a drop-down with the choices of its enum PV. */
void ScopePanel::onDisplay(const QString &name)
{
    QComboBox *box = name == pv("TimePerDivSelect") ? m_timePerDiv
                   : name == pv("VoltsPerDivSelect") ? m_voltsPerDiv : nullptr;
    if (box == nullptr)
        return;
    box->clear();
    box->addItems(m_pvs->enumStrings(name));
}

/** @brief A new value: waveform to the view, others to their widgets. */
void ScopePanel::onValue(const QString &name, const QVariant &value)
{
    if (name == pv("Waveform_RBV"))
        m_view->setTrace(value.toList());
    else if (name == pv("TimePerDivSelect"))
        m_timePerDiv->setCurrentIndex(value.toInt());
    else if (name == pv("VoltsPerDivSelect"))
        m_voltsPerDiv->setCurrentIndex(value.toInt());
}

/** @brief Show the IOC's reason for a refused write. */
void ScopePanel::onWrite(const QString &name, bool ok, const QString &message)
{
    m_message->setText(ok ? QString() : name + ": " + message);   // the IOC's reason
}
