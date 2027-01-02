/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file selectiondialog.h
 * @brief SelectionDialog: the grid of parameter names the operator picks from
 *        when pressing A on a selection bar.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef SELECTIONDIALOG_H
#define SELECTIONDIALOG_H

#include <QDialog>
#include<QTableWidget>
/** @brief #include\<globalenums.h> */
class SelectionDialog : public QDialog
{
    Q_OBJECT
public:
    explicit SelectionDialog(QWidget *parent = 0);
    explicit SelectionDialog(const QStringList & ,QWidget *parent = 0);
signals:
    void selectionClicked(QString);
public slots:
    
    void fillTable(const QStringList &);

private slots:
    void onCellClicked(int,int);
private:
    static const int DEFAULT_COLUMN_NUMBER=5;
    int columns,row;
    QTableWidget *table;
    QString BLANK_STRING;
    QColor defaultTextColor;

    void setDefaultValues();

};

#endif // SELECTIONDIALOG_H
