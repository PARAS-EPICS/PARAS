/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef SETTINGSFILEREADER_H
#define SETTINGSFILEREADER_H

#include <QObject>
#include<QMap>
class SettingsFileReader : public QObject
{
    Q_OBJECT
public:
    explicit SettingsFileReader(const QString & fullFilePath,const QString & sepString,QObject *parent = 0);
    QMap<QString,QString> getKeyValueMap();//// This is public method , via which Key Value map is accessed


signals:

public slots:

private:
static const unsigned short KEY_POSITION=0;
static const unsigned short VALUE_POSITION=1;

void readFile(QString fileName,QString commentString );
QMap<QString,QString> settingsMap;
};

#endif // SETTINGSFILEREADER_H
