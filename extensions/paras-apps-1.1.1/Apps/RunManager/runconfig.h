/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef RUNCONFIG_H
#define RUNCONFIG_H

/**
 * @file runconfig.h
 * @brief runmanager.ini: what the console shows (README.md, "Settings").
 *
 *   [RunManager]
 *   title=LINAC
 *   prefix=RM:                    the seqApp's $(SEQ): RUN: and QUEUE: PVs
 *   operational=RM:OP:            status prefix of the operational machine
 *   operationalStates=OFF, STANDBY, RF TURN-ON, RF READY, BEAM READY, BEAM ON
 *   safeCommand=go_safe           Go to Safe: this command to the operational machine
 *   provider=pva                  protocol of the PV names: pva (default) or ca;
 *                                 PARAS_CLIENT_PROVIDER, when set, wins
 *   sequences=linac-startup, linac-turn-on, go-safe      offered when queueing a run
 *
 *   [Subsystems]
 *   groups=RF, Vacuum
 *   RF=RM:CAV:SB:, RM:CAV:M1R1:, RM:CAV:M1R2:
 *   Vacuum=RM:VAC:
 *
 * Every machine is named by its status prefix (seqApp: the machine's
 * "status"); its PVs are \<prefix>STATE, CMD, CMDS, MSG, SINCE, TYPE, ENABLE.
 */

#include <QList>
#include <QString>
#include <QStringList>

/** @brief A group of machines shown together. */
struct RunGroup
{
    QString name;
    QStringList machines;            ///< status prefixes
};

/**
 * @brief The RunManager configuration: title, PV prefix, machines, groups and
 *        operational-state PVs.
 */
struct RunConfig
{
    QString title = "LINAC";
    QString prefix = "RM:";
    QString operational;
    QStringList operationalStates;
    QString safeCommand = "go_safe";
    QString provider = "pva";          // the seqApp is a pvAccess application
    QStringList sequences;
    QList<RunGroup> groups;

    /**
     * @brief Reads `path`; on a problem `error` says what (and the result is
     *        unusable).
     */
    static RunConfig load(const QString &path, QString *error);

    /**
     * @brief "RM:CAV:M1R1:" -> "CAV:M1R1": the prefix without $(SEQ) and the
     *        last ':'.
     */
    QString label(const QString &machine) const;
};

/**
 * @brief A PV value as a list of strings: a QStringList, one QString (a
 *        one-element array arrives as a scalar), a QVariantList, or nothing.
 */
class QVariant;
QStringList toStringList(const QVariant &value);

#endif
