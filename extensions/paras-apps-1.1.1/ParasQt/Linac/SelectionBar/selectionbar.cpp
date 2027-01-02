// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file selectionbar.cpp
 * @brief SelectionBar: the strip on top of a meter or analog window: A (assign
 *        a parameter from the list), the parameter's name (one or two lines), R
 *        (release it).
 *
 * Implements selectionbar.h.
 */
#include<SelectionBar/selectionbar.h>
#include<QHBoxLayout>
#include<QLabel>
#include<QDebug>
#include<QTableWidget>
#include<QFontMetrics>
#include<QStringBuilder>
#include <QVBoxLayout>
//#include<pvconfigurationreader.h>

/*
 * Selectionbar is the GUI which provides a method to select a parameter
 * to the operator. It is used in Display meter and Analogout Widget.
 *
 */

/** @brief Selection bar `num` choosing among `pvnm`. */
SelectionBar::SelectionBar(int num /* selectionbar self id */,QStringList pvnm,QWidget *parent) :
    QWidget(parent),
    id(num),
    pvNames(pvnm),
    nameLabelFontSize(NAME_LABEL_FONT_SIZE_DEFAULT_VALUE),
    flagDoubleLineDisplay(false)
{

    allowedCharacterCountForName=ALLOWED_CHARACTERS_FOR_NAME;
    newLineStr=QString ("\n");
    colonStr=QString (" : ");
    isReleased=true;
    ssStringRelBtnDefault=QString("::indicator::checked {image: url(:/IMAGES/Brown.png);}"
                             "::indicator::unchecked {image: url(:/IMAGES/Brown.png);}");

    ssStringAsnBtnDefault=QString("::indicator::checked {image: url(:/IMAGES/Blue.png);}"
                                  "::indicator::unchecked {image: url(:/IMAGES/Blue.png);}");



    defaultTextFont=QFont("Arial",10,QFont::Black);


    setupGUI();

    setupSelectionDialog();

    setSizePolicy(QSizePolicy::Minimum,QSizePolicy::Fixed);
}

/** @brief Enable or disable the Assign button. */
void SelectionBar::setAssignButtonEnabled(bool state)
{
    /// This slot must be called from outside object to enable or disable the
    /// assign button
    assignRb->setEnabled(state);
}

/** @brief Set the id. */
void SelectionBar::setId(int num)
{
    /// Public Method
    /// Parent Object can call this method to set the id.
    /// Id must be a positive integer.
    /// If an invalid id is received this method , ignores it.



    if(num>=0)
    {
     id=num;
     setObjectName(QString("SelectionBar %1").arg(id));
    }
}



/**
 * @brief Build the Assign and Release buttons and the name and value labels.
 */
void SelectionBar::setupGUI()
{


    assignRb = new QRadioButton("A",this);

    setButtonStyleSheet(ASSIGN,ssStringAsnBtnDefault);

    setButtonTooltip(ASSIGN,QString("Click to assign from list....."));

    setButtonFont(ASSIGN,defaultTextFont);

    setButtonText(ASSIGN,QString("A"));


    QPalette* paletteAssignRb = new QPalette();


    paletteAssignRb->setColor(QPalette::Foreground,QColor(qRgba(100,100,255,127)));


    assignRb->setPalette(*paletteAssignRb);




    releaseRb = new QRadioButton("R",this);
    ssStringRelBtn=ssStringRelBtnDefault;

    setButtonStyleSheet(RELEASE,ssStringRelBtnDefault);
    setButtonTooltip(RELEASE,QString("Click to Release"));
    setButtonFont(RELEASE,defaultTextFont);




    pvNameLabel=new QLabel(this); /// parameterName is the label which will show the parameter name when a parameter is selected.

    pvNameLabel->setText(QString("          "));
    pvNameLabel->setAlignment(Qt::AlignCenter);

    pvNameLabel->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    pvNameLabel->setFont(QFont("Arial",nameLabelFontSize,QFont::Bold));

    QPalette* paletteReleaseRb = new QPalette();
    releaseRb->setFont(defaultTextFont);
    paletteReleaseRb->setColor(QPalette::Foreground,QColor(qRgba(225,100,100,70)));
    releaseRb->setPalette(*paletteReleaseRb);



    QHBoxLayout *hBox1=new QHBoxLayout;
    hBox1->addWidget(assignRb);
    hBox1->addWidget(pvNameLabel);
    hBox1->addWidget(releaseRb);

    QVBoxLayout *vBox=new QVBoxLayout;
    vBox->addLayout(hBox1);

    setLayout(vBox);


    connect(assignRb,SIGNAL(clicked()),this,SLOT(onAssignBtnClick()));
    connect(releaseRb,SIGNAL(clicked()),this,SLOT(onReleaseBtnClick()));
}



/** @brief Set the style sheet of button `btnnum`. */
void SelectionBar::setButtonStyleSheet(int btnnum,QString ssStr)
{
    if(btnnum==ASSIGN)
    {
        assignRb->setStyleSheet(ssStr);
    }
    else if(btnnum==RELEASE)
    {
        releaseRb->setStyleSheet(ssStr);
    }
}

/** @brief Set the tooltip of button `btnnum`. */
void SelectionBar::setButtonTooltip(int btnnum,QString ttStr)
{
    if(btnnum==ASSIGN)
    {
        assignRb->setToolTip(ttStr);
    }
    else if(btnnum==RELEASE)
    {
        releaseRb->setToolTip(ttStr);
    }
}

/** @brief Set the font of button `btnnum`. */
void SelectionBar::setButtonFont(int btnnum,QFont fnt)
{
    if(btnnum==ASSIGN)
    {
        assignRb->setFont(fnt);
    }
    else if(btnnum==RELEASE)
    {
        releaseRb->setFont(fnt);
    }
}


/** @brief Set the text of button `btnnum`. */
void SelectionBar::setButtonText(int btnnum,QString txt)
{
    if(btnnum==ASSIGN)
    {
        assignRb->setText(txt);
    }
    else if(btnnum==RELEASE)
    {
        releaseRb->setText(txt);
    }
}



/** @brief Create the selection dialog. */
void SelectionBar::setupSelectionDialog()
{
    selectDialog=new SelectionDialog(this);

    selectDialog->fillTable(pvNames);/// Passing QStringList to dialog to populate table
    selectDialog->setModal(true);

    /// setting up connection to receive the chosen pv name.
    connect(selectDialog,SIGNAL(selectionClicked(QString)),this,SLOT(receivePvSelection(QString)));

}

/** @brief Open the selection dialog at the cursor. */
void SelectionBar::onAssignBtnClick()
{
    QPoint p = QCursor::pos(); /// Determining the position of the cursor
    selectDialog->move(QPoint(p.x(),p.y()-Y_OFFSET)); /// Moving dialog Slightly up (p.y()-30) of this point
    selectDialog->show(); /// Showing the dialog
}


/** @brief Release the assigned PV. */
void SelectionBar::onReleaseBtnClick()
{
    /// This is a private slot. It is connected with the signal  clicked() of releaseRb
    /// This method executes required functionalities upon release of a parameter

    selectDialog->hide();// Hiding Dialog box
    pvNameLabel->setText(QString(""));// Clearing name label
    emit releaseClicked(); // Emitting the signal
    isReleased=true; // Setting the flag.
}


/** @brief Assign PV `pvname`. */
void SelectionBar::receivePvSelection(QString pvname){

    selectedPvName=pvname;
    if(pvname.size()<allowedCharacterCountForName)//ALLOWED_CHARACTERS_FOR_NAME=5
    {
        //selectedPvName=pvname;
        pvNameLabel->setText(selectedPvName);
    }
    else
    {
        pvNameLabel->setToolTip(selectedPvName);
        pvNameLabel->setText(selectedPvName.left(allowedCharacterCountForName));

    }
    emit pvChosen(id,selectedPvName);
    isReleased=false;
}



/** @brief Show the name and value on one or two lines. */
void SelectionBar::setDoubleLineDisplay(bool status)
{
   /// This is a public method.Parent object can use this public method to set or unset the
   /// double line display.
   /// This method is used to set the double line display.
   /// In double line display Name is displayed on top line and value
   /// is displayed in bottom line.

    flagDoubleLineDisplay=status;

}

/** @brief Show process value `val`. */
void SelectionBar::setProcessValue(const QString & val)
{
    //qDebug()<<"SelectionBar::setProcessValue"<<val;

    /// This is a overloaded method. This method actually does the work of diaplaying values
    /// in the pvNameLabel

    if(flagDoubleLineDisplay)
    {
        /// Double line display is ON , hence a string is contructed to
        /// Name is he top line and value in the bottom line.newLineStr is
        /// providing the newline character.

        pvNameLabel->setText(selectedPvName % newLineStr %  val);
        //pvNameLabel->setToolTip(selectedPvName % QString(" : ") % val);
    }
    else
    {
        pvNameLabel->setText(selectedPvName % colonStr % val);
       // pvNameLabel->setToolTip(selectedPvName % QString(" : ") % val);
    }


}



/** @brief Show `val` if `nm` is the assigned PV. */
void SelectionBar::setProcessValue(const QString & val,const QString & nm)
{
    /// This method checks that a Pv is already assigned.
    /// Then it calls to display the value

    if(nm==selectedPvName && !isReleased)/// Value will be displayed if it is not released.If released it is ignored.
    {

          setProcessValue(val);

    }


}




/** @brief Set how many characters of the name are shown (positive only). */
void SelectionBar::setAllowedCharactersForName(int num)
{
    if(num>0)
    {
      allowedCharacterCountForName=num;
    }
    else
    {
        /// Received negative or zero , setting default value for
        /// allowedCharacterCountForName
        allowedCharacterCountForName=ALLOWED_CHARACTERS_FOR_NAME;
    }


}
