/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef TIFRWINDOW_H
#define TIFRWINDOW_H
/**
 * @file tifrwindow.h
 * @brief TIFRLinac main window, laid out like the LINAC MASTER CONTROL STATION:
 *
 *   menu, toolbar (open / copy PVs / reload, LIN1 LIN2 pages, commands, McsConfig)
 *   yellow resonator bar (selects the resonator for sliders and pulse tuner)
 *   table:  M R | cavity headers of the page's columns
 *           value rows   (AMPER ... AMFTS analog, LOCK CARD digital inputs): text
 *           output rows  (PHFB AMFB AMPLR LOOP LOOP, grey labels): radio buttons
 *   pink analog panels (sliders), N per row
 *   tabs: PlsTunerPanel, FCBPMSelect
 */
#include <QList>
#include <QMainWindow>
#include <QString>
#include <QStringList>

#include "tifrconfig.h"

class QActionGroup;
class QButtonGroup;
class QGridLayout;
class QHBoxLayout;
class QTableWidget;
class QToolBar;
class QWidget;
class AnalogPanel;
class CavityButton;
class PulseTunerPanel;
class PvOutputCell;
class PvTextCell;
class ResonatorButton;

/**
 * @brief The resonator console window: pages of resonators, a PV table, sliders
 *        and commands.
 */
class TifrWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit TifrWindow(const TifrConfig &config, QWidget *parent = nullptr);

private slots:
    void selectPage(const QString &page);
    void selectResonator(const QString &res);
    void runCommand(int index);
    void openConfiguration();
    void reloadConfiguration();
    void copyPVList();
    void showConfiguration();
    void showMessage(const QString &text, bool error);

private:
    void build();
    void buildToolBar();
    void buildResonatorBar(QWidget *parent, QHBoxLayout *into);
    void buildTable();
    void buildSliders(QWidget *parent, QGridLayout *into);
    QStringList commandPVs(const TifrCommand &cmd) const;
    void registerCommandPVs();
    void applyConfig(const TifrConfig &config);

    TifrConfig m_cfg;
    QString m_page, m_res;

    QToolBar *m_toolBar = nullptr;
    QActionGroup *m_pageGroup = nullptr;
    QButtonGroup *m_resGroup = nullptr;
    QList<ResonatorButton *> m_resButtons;

    QTableWidget *m_table = nullptr;
    int m_maxColumns = 0;
    QList<CavityButton *> m_headers;
    QList<QList<PvTextCell *>> m_valueCells;     ///< [row][column]
    QList<QList<PvOutputCell *>> m_outputCells;  ///< [row][column]

    QList<AnalogPanel *> m_panels;
    PulseTunerPanel *m_pulse = nullptr;
};

#endif // TIFRWINDOW_H
