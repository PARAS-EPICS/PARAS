// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file doutbuttondialog.cpp
 * @brief DoutButtonDialog (doutbuttondialog.h, form doutbuttondialog.ui).
 */
#include "doutbuttondialog.h"
#include "ui_doutbuttondialog.h"
#include<DigitalOut/digitaloutbutton.h>
#include <QIcon>
/** @brief The dialog. */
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

/** @brief Frees the UI. */
DoutButtonDialog::~DoutButtonDialog()
{
    delete ui;
}

/** @brief The 0-state text colour. */
QString DoutButtonDialog::getLowTextColor()
{
    //return ui->LTColor->text();
    return ui->LTColorCB->itemText(ui->LTColorCB->currentIndex());
}
/** @brief The 1-state text colour. */
QString DoutButtonDialog::getHighTextColor()
{
    return ui->HTColor->text();
}

/** @brief The font size. */
int DoutButtonDialog::getFontSize()
{
    return ui->spinBox->value();
}

/** @brief Select the button type. */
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
