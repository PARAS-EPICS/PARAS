/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef MAINWINDOW_H
#define MAINWINDOW_H
#include<Table/tableinterface.h>
#include<Table/tablewidget.h>
#include <QMainWindow>

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private:
    Ui::MainWindow *ui;

    void gatherScreenInfo();
    int screenWidthInPixels,screenHeightInPixels;
    TableWidget *table;
   // QENTTable *table;

};
#endif // MAINWINDOW_H
