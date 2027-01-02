// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file runconfig.cpp
 * @brief Implementation of runconfig.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "runconfig.h"

#include <QFileInfo>
#include <QSettings>
#include <QVariant>

/**
 * @brief The list setting `key`, trimmed, without empty entries (one entry or
 *        several).
 */
static QStringList listValue(QSettings &s, const QString &key)
{
    // QSettings returns "a, b" as a list; a single entry comes back as a string.
    QStringList out;
    for (const QString &v : s.value(key).toStringList()) {
        const QString t = v.trimmed();
        if (!t.isEmpty())
            out << t;
    }
    return out;
}

RunConfig RunConfig::load(const QString &path, QString *error)
{
    RunConfig c;
    if (!QFileInfo(path).isReadable()) {
        if (error)
            *error = "cannot read " + path;
        return c;
    }
    QSettings s(path, QSettings::IniFormat);
    s.beginGroup("RunManager");
    c.title = s.value("title", c.title).toString();
    c.prefix = s.value("prefix", c.prefix).toString().trimmed();
    c.operational = s.value("operational").toString().trimmed();
    c.operationalStates = listValue(s, "operationalStates");
    c.safeCommand = s.value("safeCommand", c.safeCommand).toString().trimmed();
    c.sequences = listValue(s, "sequences");
    c.provider = s.value("provider", c.provider).toString().trimmed().toLower();
    s.endGroup();

    s.beginGroup("Subsystems");
    for (const QString &g : listValue(s, "groups")) {
        RunGroup group;
        group.name = g;
        group.machines = listValue(s, g);
        if (group.machines.isEmpty()) {
            if (error)
                *error = "[Subsystems] lists group '" + g + "' but has no '" + g + "=' line of machines";
            return c;
        }
        c.groups << group;
    }
    s.endGroup();

    if (c.prefix.isEmpty()) {
        if (error)
            *error = "[RunManager] prefix is empty (the seqApp's $(SEQ), e.g. RM:)";
        return c;
    }
    if (c.provider != "pva" && c.provider != "ca") {
        if (error)
            *error = "[RunManager] provider must be pva or ca, not '" + c.provider + "'";
        return c;
    }
    if (c.groups.isEmpty() && c.operational.isEmpty()) {
        if (error)
            *error = "no machines: set [RunManager] operational and/or [Subsystems] groups";
        return c;
    }
    return c;
}

QString RunConfig::label(const QString &machine) const
{
    QString l = machine;
    if (l.startsWith(prefix))
        l = l.mid(prefix.size());
    if (l.endsWith(':'))
        l.chop(1);
    return l.isEmpty() ? machine : l;
}

/**
 * @brief A PV value as strings: an enum gives its text, an array its elements,
 *        a scalar one entry.
 */
QStringList toStringList(const QVariant &value)
{
    if (!value.isValid())
        return QStringList();
    if (value.userType() == QMetaType::QVariantMap) {    // an enum (bo, mbbo): {index, text}
        const QMap<QString, QVariant> m = value.toMap();
        const QString t = m.value("text").toString();
        return QStringList() << (t.isEmpty() ? m.value("index").toString() : t);
    }
    if (value.userType() == QMetaType::QStringList)
        return value.toStringList();
    if (value.userType() == QMetaType::QVariantList) {
        QStringList out;
        for (const QVariant &v : value.toList())
            out << v.toString();
        return out;
    }
    const QString one = value.toString();
    return one.isEmpty() ? QStringList() : QStringList(one);
}
