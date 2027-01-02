/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file digitaloutbutton.h
 * @brief DigitalOutButton: the table's digital output: a radio button for one
 *        binary PV (checked writes 1, unchecked 0), with a dialog to change its
 *        appearance.
 *
 * DISPLAY_TYPE=VIEW disables it.
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef DIGITALOUTBUTTON_H
#define DIGITALOUTBUTTON_H

#include <QWidget>
#include<QRadioButton>
#include<QStringBuilder>
#include<QPalette>
#include<pvmonitor.h>
#include<DigitalOut/doutbuttondialog.h>



/** @brief An on/off output button, normal or reverse. */
class DigitalOutButton : public QWidget
{
    Q_OBJECT
public:

    static const int BUTTON_TYPE_NORMAL=0;
    static const int BUTTON_TYPE_REVERSE=1;


    /** @brief explicit DigitalOutButton( QWidget *parent = 0); */
    explicit DigitalOutButton(QString id, QWidget *parent = 0);
    explicit DigitalOutButton(QString pvname,QString id,QWidget *parent);
    void setId(QString id);

    /** @brief True when checked. */
    bool isChecked() {return rb->isChecked();}
    void setButtonType(int type);
signals:

    void stateChanged(bool);


protected:
    bool eventFilter(QObject *, QEvent *event);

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
    void onRadioButtonClick(bool state);
    void updateText(const QString& data,QString);
    void updateState(const QString&);
    void okAction();
private:

    /// Normal button is the button which has
    /// logical 1 as high state and logical zero as low state.
    /// Reverse button is the button which has logical 0 as high state
    /// and logical 1 as low state.
    /// This matters in GUI as operator would like to see all high state with a
    /// single color.







    void loadSettings();// Private Method

    void setupControl(QString pv);
    void setupGui();
    void readButtonType();

    void updatePalette();

   QString idKey;
   int btnType;


   QPalette *zPalette,*oPalette;
   QString zeroStateColorString,oneStateColorString;

    QString dispType;

   int buttonType;
   QRadioButton *rb;
   QString DEFAULT_STYLE_SHEET,DEFAULT_STYLE_SHEET_REVERSE,ssString;
   QString falseText,trueText,pvName;
   PvMonitor *pvm;




   DoutButtonDialog *dlog;
};

#endif // DIGITALOUTBUTTON_H
