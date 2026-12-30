/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef DOUTBUTTONDETAILS_H
#define DOUTBUTTONDETAILS_H

#include <QObject>
#include<QMap>
class DoutButtonDetails : public QObject
{
    Q_OBJECT
public:

     static DoutButtonDetails * getInstance();
    ~DoutButtonDetails();


    static const int TOTAL_FIELD_COUNT=8;



    enum Location{PARAMETER_NAME_LOCATION=0,PV_KEY_LOCATION,BUTTON_TYPE_LOCATION,FUNCTIONAL_TYPE_LOCATION,
          HIGH_TEXT_COLOR_LOCATION,LOW_TEXT_COLOR_LOCATION,HIGH_IMAGE_LOCATION,LOW_IMAGE_LOCATION};


    QString getDoutButtonParameter(const QString & pvnm,int parameter);

signals:

public slots:


private:

QString fileName;
void readConfigFile();
bool checkPvName(const QString & nm);
QMap<QString,QStringList> pvPropertiesMap;

/// Singleton Related Declaration

explicit DoutButtonDetails(QObject *parent = 0);

DoutButtonDetails(const DoutButtonDetails&);
DoutButtonDetails & operator=(const DoutButtonDetails&);
static bool instance_exists;
static DoutButtonDetails* _theOnlyInstance;


/// end of Singleton Related Declaration

};

#endif // DOUTBUTTONDETAILS_H
