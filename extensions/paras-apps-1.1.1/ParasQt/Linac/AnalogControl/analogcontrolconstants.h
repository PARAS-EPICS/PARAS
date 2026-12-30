/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef ANALOGCONTROLCONSTANTS_H
#define ANALOGCONTROLCONSTANTS_H

#include <QWidget>

class AnalogControlConstants : public QWidget
{
    Q_OBJECT
public:
    explicit AnalogControlConstants(QWidget *parent = 0);

    typedef enum  {RATE_SLOW=-1,RATE_MEDIUM,RATE_HIGH} CHANGE_RATE;
    typedef enum {MODE_DOWN=-1,MODE_STOP,MODE_UP} MODE;
    typedef enum {BUTTON_CONT_DOWN=-11,BUTTON_CONT_STOP,BUTTON_CONT_UP} BUTTON_DESCRIPTION;


     static const int SLOW_RATE_TIME_INTERVAL=100;
     static const int MEDIUM_RATE_TIME_INTERVAL=50;
     static const int FAST_RATE_TIME_INTERVAL=25;


     static const int DEFAULT_NUMBER_OF_SLIDERS=6;
     static const int DEFAULT_NUMBER_OF_SLIDER_ROWS=2;



signals:

public slots:
};

#endif // ANALOGCONTROLCONSTANTS_H
