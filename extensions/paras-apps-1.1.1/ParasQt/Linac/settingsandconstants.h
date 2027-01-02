/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file settingsandconstants.h
 * @brief SettingsAndConstants: a singleton key=value map of console settings
 *        (BLANK, SPACE ...), read through getSettngsValue().
 *
 * Part of the linac console widgets (ParasQt/Linac), ported from a
 * QEFramework GUI to the PARAS native client. PVs are reached through
 * PvMonitor (pvmonitor.h) and ParasPVManager::shared(); the console
 * configuration comes from Settings.ini and the channel CSV files in
 * INI_FILE_PATH (set by the application's main()).
 */
#ifndef SETTINGSANDCONSTANTS_H
#define SETTINGSANDCONSTANTS_H

#include <QObject>
#include<settingsandconstants.h>
#include<QMap>
/**
 * @brief The console settings (Settings.ini key/values) and screen constants,
 *        shared by the linac widgets.
 */
class SettingsAndConstants : public QObject
{
    Q_OBJECT
public:
    static SettingsAndConstants* getInstance();
    ~SettingsAndConstants();


    /** @brief explicit SettingsAndConstants(QObject *parent = 0); */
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
