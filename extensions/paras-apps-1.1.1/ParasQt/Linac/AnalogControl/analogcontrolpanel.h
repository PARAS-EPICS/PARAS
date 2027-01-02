/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file analogcontrolpanel.h
 * @brief AnalogControlPanel: the grid of analog control windows ("Sliders"
 *        tab).
 *
 * It reads the channel list from "Ao Channel Settings.csv" in INI_FILE_PATH and
 * gives each window its names, PVs, step sizes and scale intervals.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef ANALOGCONTROLPANEL_H
#define ANALOGCONTROLPANEL_H

#include <QWidget>
#include<AnalogControl/analogcontrolwindow.h>

/*
 * This widget is called from the Mainwindow widget.This widget is the parent
 * class of the Analog out control
 *
 */

/**
 * @brief The panel of analog control windows, from the console configuration.
 */
class AnalogControlPanel : public QWidget
{
    Q_OBJECT
public:
    explicit AnalogControlPanel(QWidget *parent = 0);

signals:
void scanCode(int);
public slots:

private:
void readSettings();
void readDatabase();
void createGUI();
void printLists();

static const int TOTAL_FIELD_COUNT=6;
static const int PARAMETER_NAME_LOCATION=0;
static const int PROCESS_PV_KEY_LOCATION=1;
static const int SIGNAL_PV_KEY_LOCATION=2;
static const int STEP_SIZE_LOCATION=3;
static const int MAJOR_INTERVAL_LOCATION=4;
static const int MINOR_INTERVAL_LOCATION=5;

QString iniFilePath;
int numberOfSliders,numOfSliderRows;
QStringList lineList,aoParameterNameList,aoParameterProcessPvKeyList,aoParameterSignalPvKeyList;
QList<double> stepSizeList,majorIntervalList,minorIntervalList;
int numberOfAnalogOutParameters,positionOfParameterCount;
int numberOfColumns;
QList<AnalogControlWindow *> aoControlwindowList;

QList<int> upKeyScanCodesList;
QList<int> downKeyScanCodesList;


bool eventFilter(QObject *, QEvent *);
};

#endif // ANALOGCONTROLPANEL_H
