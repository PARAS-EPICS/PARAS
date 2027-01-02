/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file digitalouttest.h
 * @brief DigitalOutTest: a manual test window with one DigitalOut.
 */
#ifndef DIGITALOUTTEST_H
#define DIGITALOUTTEST_H

#include <QWidget>
#include <DigitalOut/digitalout.h>
/** @brief A test window for DigitalOut. */
class DigitalOutTest : public QWidget
{
    Q_OBJECT
public:
    explicit DigitalOutTest(QWidget *parent = 0);

    void setPv(QString);


    void setNormal();


    void setReverse();


signals:

public slots:
    void onStateChange(bool);
   private:
    DigitalOut *dout;

};

#endif // DIGITALOUTTEST_H
