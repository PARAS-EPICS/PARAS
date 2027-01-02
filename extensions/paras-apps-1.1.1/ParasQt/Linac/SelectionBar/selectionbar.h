/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file selectionbar.h
 * @brief SelectionBar: the strip on top of a meter or analog window: A (assign
 *        a parameter from the list), the parameter's name (one or two lines), R
 *        (release it).
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef SELECTIONBAR_H
#define SELECTIONBAR_H

#include <QWidget>
#include<QRadioButton>
#include<QLabel>
#include<QTableWidget>
#include<QDialog>
#include<QStringList>
#include<SelectionBar/selectiondialog.h>
/** @brief #include\<pvconfigurationreader.h> */
class SelectionBar : public QWidget
{
    Q_OBJECT
    Q_ENUMS(BTN_NAME)
public:
    explicit SelectionBar(int /* id*/ ,QStringList/* list of pvnames */,QWidget *parent = 0);
    /** @brief Set the font size of the name (positive only). */
    void setNameLabelFontSize(int sz)
    {
        if(sz>0)
        {
        nameLabelFontSize=sz;
        pvNameLabel->setFont(QFont("Arial",nameLabelFontSize,QFont::Bold));
        }

    }

    void setId(int num);// Public Method
    void setAllowedCharactersForName(int);
    void setDoubleLineDisplay(bool status);// Public Method

    void setButtonStyleSheet(int btnnum,QString ssStr);
    void setButtonTooltip(int btnnum,QString ttStr);
    void setButtonFont(int btnnum,QFont fnt);
    void setButtonText(int btnnum,QString txt);
    /** @brief The buttons. */
    enum BTN_NAME {ASSIGN=0,RELEASE};

signals:
    void pvChosen(int ,QString );/// Parameters self id , pvName
    void releaseClicked();
public slots:

    void setAssignButtonEnabled(bool);
    void setProcessValue(const QString & val) ;
    void setProcessValue(const QString & val, const QString &nm) ;

    void receivePvSelection(QString);
private slots:
    void onAssignBtnClick();
    void onReleaseBtnClick();// Private Slot 2

private:

    static const int ALLOWED_CHARACTERS_FOR_NAME=5;
    static const int NAME_LABEL_FONT_SIZE_DEFAULT_VALUE=12;
    static const int Y_OFFSET=30;

    int id;
    int allowedCharacterCountForName;
    QStringList pvNames;
    QString selectedPvName;
    QRadioButton *assignRb,*releaseRb;
    QLabel *pvNameLabel;
    int nameLabelFontSize;

    bool flagDoubleLineDisplay;
    bool isReleased;
    QString newLineStr,colonStr;

    SelectionDialog *selectDialog;

    void setupGUI();// Private Method
    void setupSelectionDialog();// Private Method

    QString ssStringAsnBtn,ssStringAsnBtnDefault,ssStringRelBtn,ssStringRelBtnDefault;

    QFont defaultTextFont;

};

#endif // SELECTIONBAR_H
