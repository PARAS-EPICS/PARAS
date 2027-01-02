/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef LEHIPAWINDOW_H
#define LEHIPAWINDOW_H
/**
 * @file lehipawindow.h
 * @brief LEHIPA Operator Console on ParasQt.
 *
 *  Page: [n]  File  Setting  Help  About  Page  User  Option
 * +-[Table]-[Vacuum Graph]---------------------------------------------+
 * | table page n (Name AO-0 AO-1 AI-0..2 DI-0..2 DO-0..2) | meters  | meters  |
 * |                                                     | panel 0 | panel 1 |
 * | +-[Sliders]-[LTS]-----------------------------------------------+  |
 * | | 6 analog control windows (2 rows of 3)                        |  |
 * +--------------------------------------------------------------------+
 *
 * Title: "\<WINDOW_TITLE>-Control Mode, Instance Number -\<n>". Monitor mode
 * (User menu, or --monitor) makes the whole console read-only.
 */
#include <QMainWindow>
#include <QList>
#include <QRect>

class TableWidget;
class MeterPanel;
class AnalogControlPanel;
class LtsEditor;
class VacuumGraph;
class QSpinBox;
class QLabel;
class QAction;
class QActionGroup;
class QTabWidget;
class QSplitter;
class QRect;

/**
 * @brief The linac operator console window: paged PV table, sliders, vacuum and
 *        other tabs.
 */
class LehipaWindow : public QMainWindow
{
    Q_OBJECT
public:
    LehipaWindow(const QString &configDir, int instance, bool monitorMode, QWidget *parent = 0);

signals:
    void scanCode(int);

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private slots:
    void setPage(int page);
    void setMonitorMode(bool monitor);
    void saveScreenshot();
    void openHelp();
    void showAbout();
    void showContributors();
    void showStatus(const QString &text);
    void onWriteCompleted(const QString &pv, bool ok, const QString &message);
    void fitToScreen();

private:
    void buildMenus();
    QWidget *buildTableTab();
    void updateTitle();
    QRect availableScreen() const;
    QString layoutKey() const;
    void restoreLayout();
    void saveLayout();
    int slidersHeight() const;
    QString setting(const QString &key, const QString &fallback = QString()) const;

    QString m_dir;
    int m_instance;
    bool m_monitor;
    QString m_titleBase;

    TableWidget *m_table;
    QList<MeterPanel *> m_meters;
    QList<QWidget *> m_meterAreas;
    QSplitter *m_topSplit;
    QSplitter *m_mainSplit;
    bool m_layoutDragged = false;
    AnalogControlPanel *m_sliders;
    LtsEditor *m_lts;
    VacuumGraph *m_vacuum;
    QTabWidget *m_tabs;
    QTabWidget *m_bottomTabs;
    QSpinBox *m_pageSpin;
    QLabel *m_pageName;
    QLabel *m_modeLabel;
    QActionGroup *m_pageGroup;
    QList<QAction *> m_pageActions;
    QAction *m_controlAction;
    QAction *m_monitorAction;
    QAction *m_metersAction;
};

#endif // LEHIPAWINDOW_H
