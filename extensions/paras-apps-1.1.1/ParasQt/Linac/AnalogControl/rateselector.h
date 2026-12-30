/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef RATESELECTOR_H
#define RATESELECTOR_H

#include <QGroupBox>
#include<QRadioButton>
#include<QHBoxLayout>
//#include<globalsettings.h>
class RateSelector : public QWidget
{
    Q_OBJECT
    Q_ENUMS(CHANGE_RATE)
public:

    void setEnabled(bool state);

   public:


    enum CHANGE_RATE {RATE_SLOW=-1,RATE_MEDIUM,RATE_HIGH};

    explicit RateSelector(QWidget *parent = 0);
   ~RateSelector();



signals:
   void rateChanged(int rate);
   void logMessage(const QString&);

public slots:

private slots:
   void onClicked();
private:

   QRadioButton *slowRateRb,*mediumRateRb,*fastRateRb;/// radio buttons for the rate selection.
   QFont font;
   //GlobalSettings *gs;

   void setupGui();


  QString tooltipStringSkeleton,ssStringSkeleton;
};

#endif // RATESELECTOR_H
