/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file digitalout.h
 * @brief DigitalOut: a radio button writing a binary output PV, as a table cell:
 *   ON/OFF          a click writes the other state
 *   press-release   pressing writes the other state, releasing writes the
 *                   state from before the press back (a pulse)
 * Normal or reverse (which value shows as "on") and colours come from
 * Settings.ini / DoutButtonTypes.ini. With DISPLAY_TYPE=VIEW the button is
 * disabled (a monitoring console).
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef DIGITALOUT_H
#define DIGITALOUT_H

#include <QWidget>
#include<QRadioButton>
#include<QStringBuilder>
#include<QPalette>
#include<pvmonitor.h>
#include<ConfigFileProcessing/configfileprocessing.h>
/** @brief An on/off output as a radio button (toggle or press-release). */
class DigitalOut : public QWidget
{
    Q_OBJECT
public:
    explicit DigitalOut(QString id ,QWidget *parent = 0);
    /** @brief True when checked. */
    bool isChecked() {return rb->isChecked();}
signals:
void stateChanged(bool);
public slots:

void setFont(const QFont & f);

/** @brief Set the text of the 1 state. */
void setTrueText(QString  t_str)
    {
        trueText=t_str;
        if(rb->isChecked()) rb->setText(trueText);
    }

/** @brief Set the text of the 0 state. */
void setFalseText(QString  f_str)
    {
        falseText=f_str;
        if(!rb->isChecked()) rb->setText(falseText);

    }

/** @brief Set the style sheet. */
void setStyleSheetString(QString  ss_str)
    {
       ssString=ss_str;
       rb->setStyleSheet(ssString);
    }


void setVariableNameProperty(QString  vnp_str);



void  hideWidget(bool state=false);



/** @brief Click the button. */
void click() {rb->click(); }


/** @brief Set the text colour of the 0 state. */
void setZeroStateTextColor ( const QString & color )
     {
         if(!color.isEmpty())
         {
             zeroStateColorString=color ;
             zPalette->setColor(QPalette::Foreground,QColor(zeroStateColorString));

         }
     }


/** @brief Set the text colour of the 1 state. */
void setOneStateTextColor ( const QString & color )
     {
         if(!color.isEmpty())
         {
             oneStateColorString=color ;
             oPalette->setColor(QPalette::Foreground,QColor(oneStateColorString));
         }
     }


/** @brief Check or uncheck without writing (no readback). */
void setChecked ( bool state )
     {
       /// This method is useful when control pv readback is not available
       /// and readback pv is seperate. Then getting state of the readback pv
       /// using this method , GUI can be synchronized. See example implementation
       /// in /PTC/timingonoffswitch class

    rb->setChecked(state);

    if(state)
        {
           rb->setText(trueText);
        }
        else
        {
            rb->setText(falseText);
        }
     }

private slots:
    void onRadioButtonClick();
    void onRadioButtonPressed();
    void onRadioButtonReleased();
    void updateText(const QString& data,QString);
    void updateState(const QString&);
    void onConnectionChanged(const QString &, bool);
private:

    /// Normal button is the button which has
    /// logical 1 as high state and logical zero as low state.
    /// Reverse button is the button which has logical 0 as high state
    /// and logical 1 as low state.
    /// This matters in GUI as operator would like to see all high state with a
    /// single color.


    static const int BUTTON_TYPE_NORMAL=0;
    static const int BUTTON_TYPE_REVERSE=1;



    static const int FUNCTIONAL_TYPE_ON_OFF=0;
    static const int FUNCTIONAL_TYPE_PRESS_RELEASE=1;








    void loadSettings();// Private Method

    void createPalette();
    void createRadioButton();
    void updatePellete();

    void getButtonDetails(QString pvnm);
    /**
     * @brief Writes that used to go through the hidden QECheckBox (it toggled
     *        the PV's current state).
     *
     * Nothing is written before the PV has a value.
     */
    bool canWrite() const;
    void writeValue(int value);
    int pressValue;   ///< value written on press (press-release buttons)

   QString idKey;
   int btnType;
   int btnFunctionalType;


   QPalette *zPalette,*oPalette;
   QString zeroStateColorString,oneStateColorString;

    QString dispType;

   int buttonType;
   QRadioButton *rb;
   QString DEFAULT_STYLE_SHEET,DEFAULT_STYLE_SHEET_REVERSE,ssString;
   QFont DEFAULT_FONT;
   QString falseText,trueText,pvName;
   PvMonitor *pvm;


//////////////




};

#endif // DIGITALOUT_H
