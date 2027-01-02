/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file rateselector.h
 * @brief RateSelector: S / M / F radio buttons choosing the continuous-change
 *        rate; emits rateChanged().
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef RATESELECTOR_H
#define RATESELECTOR_H

#include <QGroupBox>
#include<QRadioButton>
#include<QHBoxLayout>
/** @brief #include\<globalsettings.h> */
class RateSelector : public QWidget
{
    Q_OBJECT
    Q_ENUMS(CHANGE_RATE)
public:

    void setEnabled(bool state);

   public:


    /** @brief Change rate. */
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
