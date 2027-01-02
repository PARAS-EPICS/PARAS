/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file doutbuttondialog.h
 * @brief DoutButtonDialog: the dialog for a digital output button's text
 *        colours and font size.
 */
#ifndef DOUTBUTTONDIALOG_H
#define DOUTBUTTONDIALOG_H

#include <QDialog>

namespace Ui {
class DoutButtonDialog;
}

/** @brief A dialog to set a button's colours, font size and type. */
class DoutButtonDialog : public QDialog
{
    Q_OBJECT

public:
    explicit DoutButtonDialog(QWidget *parent = 0);
    ~DoutButtonDialog();

    QString getLowTextColor();
    QString getHighTextColor();
    int getFontSize();
    void setButtonType(int type);

private:
    Ui::DoutButtonDialog *ui;
};

#endif // DOUTBUTTONDIALOG_H
