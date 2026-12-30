/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef DOUTBUTTONFACTORY_H
#define DOUTBUTTONFACTORY_H

#include <QObject>
#include<QMap>
class DoutButtonFactory : public QObject
{
    Q_OBJECT
public:
    static DoutButtonFactory* getInstance();
    QWidget * getDoutButton(const QString & pvnm);
    ~DoutButtonFactory();
signals:

public slots:


private:

QMap<QString,QWidget *> doutButtonsMap;

void readConfigFile();
bool checkPvName(const QString & nm);
QMap<QString,QStringList> pvPropertiesMap;

/// Singleton Related Declaration

explicit DoutButtonFactory(QObject *parent = 0);

DoutButtonFactory(const DoutButtonFactory&);
DoutButtonFactory & operator=(const DoutButtonFactory&);
static bool instance_exists;
static DoutButtonFactory* _theOnlyInstance;


/// end of Singleton Related Declaration

};

#endif // DOUTBUTTONFACTORY_H
