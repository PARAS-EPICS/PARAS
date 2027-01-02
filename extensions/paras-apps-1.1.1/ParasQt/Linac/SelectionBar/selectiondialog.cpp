// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file selectiondialog.cpp
 * @brief SelectionDialog implementation: the names are laid out in a fixed
 *        number of columns.
 */
#include "selectiondialog.h"
#include<QStringList>
#include<QHBoxLayout>
#include<QDebug>
#include <QTableWidgetItem>
/** @brief An empty dialog. */
SelectionDialog::SelectionDialog(QWidget *parent) :
    QDialog(parent)
{
}
/** @brief A dialog listing `entries`. */
SelectionDialog::SelectionDialog(const QStringList & entries,QWidget *parent) :
    QDialog(parent)
{
    //setDefaultValues();
    fillTable(entries);
}


/** @brief Nothing to set. */
void SelectionDialog::setDefaultValues()
{


}


/** @brief Fill the table with `entries`. */
void SelectionDialog::fillTable(const QStringList & entries)
{

    BLANK_STRING=QString("");
    columns=DEFAULT_COLUMN_NUMBER;
    defaultTextColor=QColor(0,0,255,255);

    row=int((entries.size()/columns))+1;


    table=new QTableWidget(this);

    table->setRowCount(row);
    table->setColumnCount(columns);

    for(int lc=0;lc<row*columns;++lc)
    {
        QTableWidgetItem *item = new  QTableWidgetItem;

        item->setFlags(Qt::NoItemFlags);         /// this will make cell un editable
        item->setTextAlignment(Qt::AlignCenter); /// Making Centre Alignment

        item->setTextColor(defaultTextColor); /// Setting Color
        //item->setToolTip(QString("Ao Index:%1").arg(index));


        lc < entries.size() ? item->setData(Qt::DisplayRole,entries.at(lc))
                            : item->setData(Qt::DisplayRole,BLANK_STRING);



        table->setItem(int (lc/columns),(lc%columns),item);

    }

    connect(table,SIGNAL(cellClicked(int,int)),this,SLOT(onCellClicked(int,int)));

QHBoxLayout *hbox = new QHBoxLayout;
hbox->addWidget(table);
setLayout(hbox);

int offset=5;
this->setFixedWidth(columns*(table->width()+offset));


setWindowTitle(QString("Select a parameter from table"));
}


 /** @brief Report the clicked entry and close. */
 void SelectionDialog::onCellClicked(int r,int c)
 {
    /// This is the slot which captures the signal cellClicked.


     if(table->item(r,c)->text()!=BLANK_STRING)
         {
         /// Checking that a non blank cell is clicked.
         /// because we want signal to emitt only when a non blank cell is clicked.
             emit selectionClicked(table->item(r,c)->text());
         }
     else
        {
         //qDebug()<<"Blank Cell";
        }

     hide();
 }
