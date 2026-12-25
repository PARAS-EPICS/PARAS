/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef SELECTIONDIALOG_H
#define SELECTIONDIALOG_H

#include <QDialog>
#include<QTableWidget>
//#include<globalenums.h>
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
