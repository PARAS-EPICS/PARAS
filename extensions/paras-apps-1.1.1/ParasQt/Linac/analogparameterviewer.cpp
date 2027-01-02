// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file analogparameterviewer.cpp
 * @brief AnalogParameterViewer implementation: three labels and a painted
 *        frame.
 */
#include "analogparameterviewer.h"
#include<QHBoxLayout>
#include<QVBoxLayout>
#include<QFont>
#include<QPainter>
#include<QPen>
#include <QPaintEvent>
/** @brief A viewer with name, value and unit labels (conversion factor 1). */
AnalogParameterViewer::AnalogParameterViewer(QWidget *parent) : QWidget(parent),convFactor(1.00)
{
parameterLabel=new QLabel(this);
valueLabel=new QLabel(this);
unitLabel=new QLabel(this);

QFont paramFont = QFont("Times",13,QFont::Bold);
parameterLabel->setFont(paramFont);
unitLabel->setFont(paramFont);

QFont valueFont = QFont("Arial",12,QFont::Bold);
valueLabel->setFont(valueFont);

QHBoxLayout *hbox1=new QHBoxLayout;

hbox1->addWidget(parameterLabel);
hbox1->addWidget(valueLabel);
hbox1->addWidget(unitLabel);

//QVBoxLayout *vbox=new QVBoxLayout;

//vbox->addLayout(hbox1);



setLayout(hbox1);

setFixedHeight(50);
}

/** @brief Draw the boundary rectangle. */
void AnalogParameterViewer::paintEvent(QPaintEvent *) //aPaintEvent
{
/// This draws the boundary rectangle



        QPainter painter(this);

        painter.setRenderHint(QPainter::Antialiasing);

        QPen pen=QPen(QString("steelblue"));

        painter.setPen(pen);



        painter.drawRect(0,0,width(),height());
}
