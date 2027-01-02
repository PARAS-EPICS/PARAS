// SPDX-License-Identifier: LicenseRef-PARAS
#ifndef LLRFWINDOW_H
#define LLRFWINDOW_H
/**
 * @file llrfwindow.h
 * @brief LlrfControl main window, laid out like RFControl:
 *
 *   +-------------------------------------+---------------------------+
 *   | table: one row per parameter,       | graphs of the selected    |
 *   | one column per cavity               | cavity: Forward power,    |
 *   | (RFQ | SB | DTL1&2 | DTL3&4)        | Reflected power, Pickup   |
 *   +-------------------------------------+---------------------------+
 *   | Sliders: RFControl's AnalogControlWindows (Assign / Release, slider, |
 *   | rate, precise steps, continuous up/down), one rotator each       |
 *   +------------------------------------------------------------------+
 *
 * The selected cavity is the same in the table and the graphs: click a
 * column header or a cavity button above the graphs. With follow_selection
 * the slider windows take that cavity's rotators; Assign picks any other.
 */
#include "llrfconfig.h"
#include "pvcells.h"

#include <QList>
#include <QMainWindow>
#include <QVector>

#include <memory>
#include <vector>

class ParasPVManager;
class QCheckBox;
class QLabel;
class QPushButton;
class AnalogControlWindow;
class QTableWidget;
class WaveformPlot;

/**
 * @brief The LlrfControl main window: a table of every cavity's PVs, waveform
 *        graphs and slider windows.
 */
class LlrfWindow : public QMainWindow
{
    Q_OBJECT
public:
    LlrfWindow(ParasPVManager *manager, const LlrfConfig &config, QWidget *parent = nullptr);
    void selectCavityByKey(const QString &key);     ///< e.g. "SB" (--cavity)

private:
    QWidget *buildTable();
    QTableWidget *makeTable(const QList<LlrfRow> &rows);
    void buildConfigureMenu();
    QWidget *buildGraphs();
    QWidget *buildSliders();
    QWidget *cellFor(const LlrfRow &row, int cavity);
    QWidget *makeCell(const LlrfRow &row, int cavity);
    QString sliderName(int cavity, int slider) const;
    void selectCavity(int cavity);

    /** @brief A graph and the sink that feeds it. */
    struct PlotBinding {
        WaveformPlot *plot = nullptr;
        QString signal, refSignal;
        QString wavePV, refPV;
        FnSink wave, ref;
        QList<QWidget *> sourceMenus;        ///< one per cavity: what this SRAM channel holds
    };

    ParasPVManager *m_manager;
    LlrfConfig m_config;
    PvHub *m_hub;
    QTableWidget *m_table = nullptr;
    QList<AnalogControlWindow *> m_sliderWindows;
    QStringList m_sliderNames;               ///< "\<cavity> \<slider label>", cavity by cavity
    QList<QPushButton *> m_cavityButtons;
    QCheckBox *m_hold = nullptr;
    QLabel *m_status = nullptr, *m_lastWrite = nullptr;
    std::vector<std::unique_ptr<PlotBinding> > m_plots;
    FnSink m_timeStep;
    QString m_timeStepPV;
    std::vector<std::unique_ptr<FnSink> > m_unitSinks;
    int m_cavity = -1;
};

#endif
