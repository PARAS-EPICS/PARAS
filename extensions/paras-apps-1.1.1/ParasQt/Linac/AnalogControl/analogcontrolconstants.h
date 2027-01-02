/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file analogcontrolconstants.h
 * @brief AnalogControlConstants: shared enums and values of the analog
 *        controls: continuous-change rates (slow, medium, fast timer periods
 *        100, 50 and 25 ms), the up/stop/down modes, and the default slider
 *        layout.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef ANALOGCONTROLCONSTANTS_H
#define ANALOGCONTROLCONSTANTS_H

#include <QWidget>

/**
 * @brief Constants of the analog control: rates, modes, button ids and timer
 *        intervals.
 */
class AnalogControlConstants : public QWidget
{
    Q_OBJECT
public:
    explicit AnalogControlConstants(QWidget *parent = 0);

    /** @brief Change rate. */
    typedef enum  {RATE_SLOW=-1,RATE_MEDIUM,RATE_HIGH} CHANGE_RATE;
    /** @brief Continuous mode. */
    typedef enum {MODE_DOWN=-1,MODE_STOP,MODE_UP} MODE;
    /** @brief Continuous button ids. */
    typedef enum {BUTTON_CONT_DOWN=-11,BUTTON_CONT_STOP,BUTTON_CONT_UP} BUTTON_DESCRIPTION;


     static const int SLOW_RATE_TIME_INTERVAL=100;
     static const int MEDIUM_RATE_TIME_INTERVAL=50;
     static const int FAST_RATE_TIME_INTERVAL=25;


     static const int DEFAULT_NUMBER_OF_SLIDERS=6;
     static const int DEFAULT_NUMBER_OF_SLIDER_ROWS=2;



signals:

public slots:
};

#endif // ANALOGCONTROLCONSTANTS_H
