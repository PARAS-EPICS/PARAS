// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file doutbuttondialog.cpp
 * @brief DoutButtonDialog (doutbuttondialog.h, form doutbuttondialog.ui).
 */
#include "doutbuttondialog.h"
#include "ui_doutbuttondialog.h"
#include<DigitalOut/digitaloutbutton.h>
#include <QIcon>
DoutButtonDialog::DoutButtonDialog(QWidget *parent) :
    QDialog(parent),
    ui(new Ui::DoutButtonDialog)
{
    ui->setupUi(this);
    QStringList lst;
    lst<<"grey"<<"black"<<"red"<<"blue";
    ui->LTColorCB->addItems(lst);
    QIcon icon =QIcon(":/IMAGES/Gray.png");
    ui->LTColorCB->setItemIcon(0,icon);
}

DoutButtonDialog::~DoutButtonDialog()
{
    delete ui;
}

QString DoutButtonDialog::getLowTextColor()
{
    //return ui->LTColor->text();
    return ui->LTColorCB->itemText(ui->LTColorCB->currentIndex());
}
QString DoutButtonDialog::getHighTextColor()
{
    return ui->HTColor->text();
}

int DoutButtonDialog::getFontSize()
{
    return ui->spinBox->value();
}

void DoutButtonDialog::setButtonType(int type)
{
    if(type==DigitalOutButton::BUTTON_TYPE_NORMAL)
    {
        ui->normalBtn->setChecked(true);
    }
    else
    {
       ui->normalBtn->setChecked(false);
    }
}
