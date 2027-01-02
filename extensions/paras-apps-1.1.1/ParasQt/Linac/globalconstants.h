/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file globalconstants.h
 * @brief GlobalConstants: the blank and space strings the console widgets
 *        share.
 */
#ifndef GLOBALCONSTANTS_H
#define GLOBALCONSTANTS_H

#include <QObject>

/** @brief Shared string constants. */
class GlobalConstants : public QObject
{
    Q_OBJECT
public:
    explicit GlobalConstants(QObject *parent = 0);
    /** @brief "". */
    static char * getBlankString(){return "";}
    /** @brief " ". */
    static char * getSpaceString(){return " ";}
signals:

public slots:

private:

};

#endif // GLOBALCONSTANTS_H
