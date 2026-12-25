/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef DIGITALOUT_H
#define DIGITALOUT_H

#include <QWidget>
#include<QRadioButton>
#include<QStringBuilder>
#include<QPalette>
#include<pvmonitor.h>
#include<ConfigFileProcessing/configfileprocessing.h>
class DigitalOut : public QWidget
{
    Q_OBJECT
public:
    explicit DigitalOut(QString id ,QWidget *parent = 0);
    bool isChecked() {return rb->isChecked();}
signals:
void stateChanged(bool);
public slots:

void setFont(const QFont & f);

void setTrueText(QString  t_str)
    {
        trueText=t_str;
        if(rb->isChecked()) rb->setText(trueText);
    }

void setFalseText(QString  f_str)
    {
        falseText=f_str;
        if(!rb->isChecked()) rb->setText(falseText);

    }

void setStyleSheetString(QString  ss_str)
    {
       ssString=ss_str;
       rb->setStyleSheet(ssString);
    }


void setVariableNameProperty(QString  vnp_str);



void  hideWidget(bool state=false);



void click() {rb->click(); }


void setZeroStateTextColor ( const QString & color )
     {
         if(!color.isEmpty())
         {
             zeroStateColorString=color ;
             zPalette->setColor(QPalette::Foreground,QColor(zeroStateColorString));

         }
     }


void setOneStateTextColor ( const QString & color )
     {
         if(!color.isEmpty())
         {
             oneStateColorString=color ;
             oPalette->setColor(QPalette::Foreground,QColor(oneStateColorString));
         }
     }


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
    // Writes that used to go through the hidden QECheckBox (it toggled the
    // PV's current state). Nothing is written before the PV has a value.
    bool canWrite() const;
    void writeValue(int value);
    int pressValue;   // value written on press (press-release buttons)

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
