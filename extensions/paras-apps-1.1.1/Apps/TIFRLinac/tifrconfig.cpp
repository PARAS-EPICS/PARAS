// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file tifrconfig.cpp
 * @brief Implementation of tifrconfig.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "tifrconfig.h"

#include <QFileInfo>
#include <QObject>
#include <QSettings>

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
        if (!t.isEmpty()) out << t;
    }
    return out;
}

/** @brief True for an empty resonator slot or one starting with * (no PVs). */
bool TifrConfig::isPlaceholder(const QString &res)
{
    const QString r = res.trimmed();
    return r.isEmpty() || r.startsWith(QLatin1Char('*'));
}

QString TifrConfig::expand(const QString &pattern, const QString &res, const QString &row) const
{
    if (pattern.trimmed().isEmpty()) return QString();
    if (pattern.contains(QStringLiteral("{res}")) && isPlaceholder(res)) return QString();
    QString pv = pattern.trimmed();
    pv.replace(QStringLiteral("{res}"), res.trimmed());
    pv.replace(QStringLiteral("{row}"), row);
    if (pv.contains(QStringLiteral("://"))) return pv;          // protocol given in the pattern
    return pvPrefix + pv;
}

/**
 * @brief The PV of table row `row` for resonator `res` (the row's pattern, else
 *        the default).
 */
QString TifrConfig::cellPV(const QString &row, const QString &res) const
{
    return expand(rowPatterns.value(row, pvPattern), res, row);
}

/**
 * @brief Load the configuration file `iniPath`.
 *
 * @return the configuration; `error` is set on failure
 */
TifrConfig TifrConfig::load(const QString &iniPath, QString *error)
{
    TifrConfig c;
    c.path = iniPath;
    if (!QFileInfo(iniPath).isReadable()) {
        if (error) *error = QObject::tr("cannot read %1").arg(iniPath);
        return c;
    }
    QSettings s(iniPath, QSettings::IniFormat);

    s.beginGroup("general");
    c.title = s.value("title", c.title).toString();
    c.pvPrefix = s.value("pvPrefix", c.pvPrefix).toString();
    c.pvPattern = s.value("pvPattern", c.pvPattern).toString();
    c.sliderColumns = qMax(1, s.value("sliderColumns", c.sliderColumns).toInt());
    s.endGroup();

    c.resonators = listValue(s, "resonators/names");

    c.pageNames = listValue(s, "pages/names");
    for (const QString &p : c.pageNames)
        c.pages[p] = listValue(s, "pages/" + p);

    c.valueRows = listValue(s, "rows/values");
    c.outputRows = listValue(s, "rows/outputs");
    s.beginGroup("rowLabels");
    for (const QString &k : s.childKeys()) c.rowLabels[k] = s.value(k).toString();
    s.endGroup();
    s.beginGroup("rowPVs");
    for (const QString &k : s.childKeys()) c.rowPatterns[k] = s.value(k).toString();
    s.endGroup();

    const int n = s.value("sliders/count", 0).toInt();
    for (int i = 1; i <= n; ++i) {
        s.beginGroup(QString("slider%1").arg(i));
        TifrSlider sl;
        sl.name = s.value("name", QString("AO%1").arg(i)).toString();
        sl.setPattern = s.value("set").toString();
        sl.readbackPattern = s.value("readback").toString();
        sl.step = s.value("step", sl.step).toDouble();
        sl.autoScale = s.value("autoScale", sl.autoScale).toBool();
        sl.min = s.value("min", sl.min).toDouble();
        sl.max = s.value("max", sl.max).toDouble();
        s.endGroup();
        c.sliders << sl;
    }

    for (const QString &name : listValue(s, "commands/names")) {
        s.beginGroup("command_" + name);
        TifrCommand cmd;
        cmd.name = name;
        cmd.pvPattern = s.value("pv").toString();
        cmd.value = s.value("value", 0.0).toDouble();
        cmd.confirm = s.value("confirm", true).toBool();
        s.endGroup();
        c.commands << cmd;
    }

    s.beginGroup("pulse");
    c.pulseOnPattern = s.value("onTime").toString();
    c.pulseOffPattern = s.value("offTime").toString();
    c.pulseOnDefault = s.value("onDefault", c.pulseOnDefault).toString();
    c.pulseOffDefault = s.value("offDefault", c.pulseOffDefault).toString();
    c.pulseOnLabel = s.value("onLabel", c.pulseOnLabel).toString();
    c.pulseOffLabel = s.value("offLabel", c.pulseOffLabel).toString();
    s.endGroup();

    if (c.pageNames.isEmpty() && error)
        *error = QObject::tr("%1: no pages ([pages] names=...)").arg(iniPath);
    return c;
}
