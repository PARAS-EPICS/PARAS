/* SPDX-License-Identifier: LicenseRef-PARAS */
#pragma once
/**
 * @file SteererWindow.h
 * @brief SteererWindow: two PSC232 steerer supplies (X, Y) and two-key keyboard
 *        steering through ParasMultiKeyWidget.
 *
 * Settings come from an INI file (steerer.ini); see README.md.
 */
#include <QMainWindow>
#include <QString>
#include <QVector>

#include "AxisPanel.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class ParasPVManager;
class ParasMultiKeyWidget;

/** @brief The steerer panel configuration: both axes and the jog steps. */
struct SteererConfig {
    AxisConfig x;
    AxisConfig y;
    QVector<double> stepsA { 0.01, 0.1, 1.0 };   ///< jog step choices
    int defaultStep = 1;                          ///< index into stepsA
    int coalesceMs = 40;
    int repeatMs = 200;
    int writeTimeoutMs = 3000;
    bool armedAtStart = false;

    static SteererConfig load(const QString &iniPath, QString *error);
};

/** @brief The steerer window: X and Y axes and keyboard jogging. */
class SteererWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit SteererWindow(const SteererConfig &config, QWidget *parent = nullptr);

private slots:
    void onArmToggled(bool armed);
    void onStepChanged(int index);
    void stopJog();
    void showMessage(const QString &text, bool error);

private:
    SteererConfig m_cfg;
    ParasPVManager *m_manager = nullptr;
    AxisPanel *m_xPanel = nullptr;
    AxisPanel *m_yPanel = nullptr;
    ParasMultiKeyWidget *m_pad = nullptr;
    QCheckBox *m_arm = nullptr;
    QComboBox *m_step = nullptr;
    QPushButton *m_stop = nullptr;
    QLabel *m_armState = nullptr;
};
