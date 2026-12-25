/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef GLOBALCONSTANTS_H
#define GLOBALCONSTANTS_H

#include <QObject>

class GlobalConstants : public QObject
{
    Q_OBJECT
public:
    explicit GlobalConstants(QObject *parent = 0);
    static char * getBlankString(){return "";}
    static char * getSpaceString(){return " ";}
signals:

public slots:

private:

};

#endif // GLOBALCONSTANTS_H
