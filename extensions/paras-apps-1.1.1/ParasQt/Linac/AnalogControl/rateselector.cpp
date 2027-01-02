// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file rateselector.cpp
 * @brief RateSelector implementation.
 */
#include "rateselector.h"
#include<QGroupBox>
#include<QDebug>
/** @brief #include\<lookfeelsettings.h> */
RateSelector::RateSelector(QWidget *parent) :
   QWidget(parent)
{

    /*
     * Parent Class is Analog Control Widget.
     *
     */

    font=QFont("Arial",10,QFont::Normal);
    tooltipStringSkeleton=QString("Click to set %1 rate \nfor continous change");
    ssStringSkeleton=QString("::indicator::checked {image: url(:%1);}"
                             "::indicator::unchecked {image: url(:%2);}");

    /// Settting up slow rate button
    slowRateRb=new QRadioButton(QString("S"));

    slowRateRb->setObjectName("slowRateRb");
    slowRateRb->setChecked(true);
    slowRateRb->setToolTip(tooltipStringSkeleton.arg("slow"));
   // slowRateRb->setStyleSheet(
   //         "::indicator::checked {image: url(:/IMAGES/Green.png);}"
   //         "::indicator::unchecked {image: url(:/Gray.png);}"
   //         );
    slowRateRb->setStyleSheet(ssStringSkeleton.arg(QString("/IMAGES/Green.png"))
                                              .arg(QString("/Gray.png"))
                              );

    slowRateRb->setFont(font);

    /// Settting up medium rate button
    mediumRateRb=new QRadioButton("M");
    mediumRateRb->setToolTip(tooltipStringSkeleton.arg("medium"));
    mediumRateRb->setStyleSheet(
            "::indicator::checked {image: url(:/IMAGES/Orange.png);}"
            "::indicator::unchecked {image: url(:/IMAGES/Gray.png);}"
            );

    mediumRateRb->setFont(font);



/// Settting up fast rate button
    fastRateRb=new QRadioButton("F");
    fastRateRb->setToolTip(tooltipStringSkeleton.arg("fast"));
    fastRateRb->setStyleSheet(
            "::indicator::checked {image: url(:/IMAGES/Red.png);}"
            "::indicator::unchecked {image: url(:/IMAGES/Gray.png);}"
            );
    fastRateRb->setFont(font);


setupGui();


connect(slowRateRb,SIGNAL(clicked()),this,SLOT(onClicked()));
connect(mediumRateRb,SIGNAL(clicked()),this,SLOT(onClicked()));
connect(fastRateRb,SIGNAL(clicked()),this,SLOT(onClicked()));

}
/** @brief Frees the buttons. */
RateSelector::~RateSelector(){
    delete  slowRateRb;
    delete  mediumRateRb;
    delete  fastRateRb;
}

/** @brief Signal the chosen rate. */
void RateSelector::onClicked()
{
    /* This is a private slot called when clicked signal from any one of the
     * button is release. To know which button is clicked checked state is
     * checked for that purpose.
     * The button which is clicked determine the parameter of signal  rateChanged(RATE_MEDIUM)
     * Signal rateChanged(int) will be captured by parent gui to determine the required action.
     */


    if(slowRateRb->isChecked())
    {
         emit rateChanged(RATE_SLOW);
         return;
    }
    else if(mediumRateRb->isChecked())
    {
        emit rateChanged(RATE_MEDIUM);
        return;
    }
    else{
         emit rateChanged(RATE_HIGH);
    }
}

/** @brief Enable or disable the selector. */
void RateSelector::setEnabled(bool state)
{
       /* This is a public method used for enabling and disabling the
        * buttons from the parent GUI
        */

           slowRateRb->setEnabled(state);
           mediumRateRb->setEnabled(state);
           fastRateRb->setEnabled(state);
}





/** @brief Build the radio buttons. */
void RateSelector::setupGui()
{
    /// Private method
    /// Called only once from constructor
    ///



    /// Setting up layout.
        QHBoxLayout *rateHBox=new QHBoxLayout;
        rateHBox->addWidget(slowRateRb);
        rateHBox->addWidget(mediumRateRb);
        rateHBox->addWidget(fastRateRb);
        rateHBox->addStretch();
       // int rateBoxHeight =35;
        setLayout(rateHBox);

}








