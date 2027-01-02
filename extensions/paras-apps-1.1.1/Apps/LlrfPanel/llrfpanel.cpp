// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file llrfpanel.cpp
 * @brief Implementation of llrfpanel.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "llrfpanel.h"
#include "waveformview.h"

#include "ParasPVLabel.h"
#include "ParasPVLineEdit.h"
#include "ParasPVManager.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

/** @brief The panel of the LLRF IOC with PV prefix `prefix`. */
LlrfPanel::LlrfPanel(ParasPVManager *pvs, const QString &prefix, QWidget *parent)
    : QWidget(parent), m_pvs(pvs), m_prefix(prefix)
{
    QVBoxLayout *main = new QVBoxLayout(this);

    // Status line and Run/Stop
    QHBoxLayout *top = new QHBoxLayout;
    ParasPVLabel *status = new ParasPVLabel(pvs);
    status->setPVName(pv("STATUS"));
    QPushButton *run = new QPushButton("Run");
    QPushButton *stop = new QPushButton("Stop");
    connect(run, &QPushButton::clicked, this, [this]() { m_pvs->writePV(pv("RUN"), 1); });
    connect(stop, &QPushButton::clicked, this, [this]() { m_pvs->writePV(pv("RUN"), 0); });
    top->addWidget(new QLabel("Status:"));
    top->addWidget(status, 1);
    top->addWidget(run);
    top->addWidget(stop);
    main->addLayout(top);

    // Read-backs (label) and setpoints (line edit), one row each
    QGridLayout *grid = new QGridLayout;
    const char *readbacks[][2] = {{"Amplitude, mean", "AMP_AVG"}, {"Amplitude, rms", "AMP_RMS"},
                                  {"Phase, mean", "PHASE_AVG"},   {"Phase, rms", "PHASE_RMS"},
                                  {"Pulses", "PULSES"},           {"Missed", "MISSED"}};
    int row = 0;
    for (const auto &r : readbacks) {
        ParasPVLabel *l = new ParasPVLabel(pvs);
        l->setPVName(pv(r[1]));
        grid->addWidget(new QLabel(r[0]), row, 0);
        grid->addWidget(l, row++, 1);
    }
    const char *setpoints[][2] = {{"Amplitude setpoint (MV)", "AMP_SP"}, {"Phase setpoint (deg)", "PHASE_SP"}};
    row = 0;
    for (const auto &s : setpoints) {
        ParasPVLineEdit *e = new ParasPVLineEdit(pvs);
        e->setPVName(pv(s[1]));
        grid->addWidget(new QLabel(s[0]), row, 2);
        grid->addWidget(e, row++, 3);
    }
    main->addLayout(grid);

    // The amplitude waveform: an array PV, plotted on every update
    m_amp = new WaveformView("Amplitude, last pulse", "MV");
    pvs->registerPV(pv("AMP"));
    connect(pvs, &ParasPVManager::pvValueChanged, this, &LlrfPanel::onValue);
    main->addWidget(m_amp, 1);

    // A refused write shows the IOC's reason (e.g. "AMP_SP must be 0..10")
    m_message = new QLabel;
    connect(pvs, &ParasPVManager::pvWriteCompleted, this, &LlrfPanel::onWrite);
    main->addWidget(m_message);
}

/** @brief A new value: update its widget or graph. */
void LlrfPanel::onValue(const QString &name, const QVariant &value)
{
    if (name == pv("AMP"))
        m_amp->setData(value.toList());
}

/** @brief Show the IOC's reason for a refused write. */
void LlrfPanel::onWrite(const QString &name, bool ok, const QString &message)
{
    m_message->setText(ok ? QString() : name + ": " + message);
}
