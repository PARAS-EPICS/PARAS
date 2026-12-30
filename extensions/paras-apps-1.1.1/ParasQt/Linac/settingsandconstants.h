/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef SETTINGSANDCONSTANTS_H
#define SETTINGSANDCONSTANTS_H

#include <QObject>
#include<settingsandconstants.h>
#include<QMap>
class SettingsAndConstants : public QObject
{
    Q_OBJECT
public:
    static SettingsAndConstants* getInstance();
    ~SettingsAndConstants();


    //explicit SettingsAndConstants(QObject *parent = 0);
    const QMap<QString,QString> & getSettingsMap();
    QString getSettngsValue(const QString &);

    void setEnvironmentVariable(const char * key,const char * val);
    void setKeyValueMap(QMap<QString,QString> map);

signals:

public slots:

private:
   QMap<QString,QString> settingsKeyValueMap;


   /// Singleton Related Declaration

   explicit SettingsAndConstants(QObject *parent = 0);
   SettingsAndConstants(const SettingsAndConstants&);
   SettingsAndConstants & operator=(const SettingsAndConstants&);
   static bool instance_exists;
   static SettingsAndConstants* _theOnlyInstance;

   bool isMapSet;


   /// end of Singleton Related Declaration
};

#endif // SETTINGSANDCONSTANTS
