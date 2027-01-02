// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file meterpanel.cpp
 * @brief Implementation of meterpanel.h (see the header).
 */
#include "meterpanel.h"
#include <ConfigFileProcessing/configfileprocessing.h>
#include <linacpaths.h>
#include <QSettings>
#include <QVBoxLayout>
#include <QFileInfo>
#include <QDebug>

/**
 * @brief The channels of CSV file `csvPath`.
 *
 * @return the channels; `error` is set on failure
 */
QList<MeterChannel> MeterPanel::readChannels(const QString &csvPath, QString *error)
{
    QList<MeterChannel> out;
    if (!QFileInfo(csvPath).isReadable()) {
        if (error) *error = QString("cannot read %1").arg(csvPath);
        return out;
    }
    ConfigFileProcessing cfp;
    const QStringList lines = cfp.readFile(csvPath, QString("#"));
    const int count = cfp.getParameterCount(lines, QString("%"));
    const int start = cfp.getStartPositionOfParameters(lines, QString("%"));
    for (int i = start; i >= 0 && i < start + count && i < lines.size(); ++i) {
        const QStringList f = lines.at(i).split(',');
        if (f.size() < 3 || f.at(0).trimmed().isEmpty()) continue;
        MeterChannel c;
        c.name = f.at(0).trimmed();
        c.processPv = f.at(1).trimmed();
        c.signalPv = f.at(2).trimmed();
        if (f.size() > 3) c.meterType = f.at(3).trimmed().toInt();
        if (f.size() > 4) c.major = f.at(4).trimmed().toDouble();
        if (f.size() > 5) c.minor = f.at(5).trimmed().toDouble();
        if (c.major == 0) c.major = -1;
        if (c.minor == 0) c.minor = -1;
        out << c;
    }
    return out;
}

/** @brief Meter panel `panelId`. */
MeterPanel::MeterPanel(int panelId, QWidget *parent) : QWidget(parent), m_panel(panelId)
{
    setObjectName(QString("MeterPanel-%1").arg(panelId));
    const QString dir = getIniFilePath();
    QSettings settings(dir + "/Settings.ini", QSettings::IniFormat);
    const int perPanel = qMax(1, settings.value("METER_WINDOWS_PER_PANEL", 4).toInt());
    const int width = settings.value("METER_PANEL_WIDTH", 240).toInt();
    const int winHeight = settings.value("METER_WINDOW_HEIGHT", 0).toInt();
    const int nameChars = settings.value("METER_SELECTIONBAR_ALLOWED_CHARACTER_FOR_NAME", 8).toInt();

    QString err;
    const QList<MeterChannel> channels = readChannels(dir + "/Ai Channel Settings.csv", &err);
    if (!err.isEmpty()) qWarning() << "MeterPanel:" << err;

    QSettings user("LEHIPA", "LEHIPA_GUI");
    QVBoxLayout *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(4);
    for (int w = 0; w < perPanel; ++w) {
        MeterWindow *mw = new MeterWindow(w, channels, this);
        mw->setAllowedCharactersForName(nameChars);
        (void)winHeight;   // windows share the panel height (scrolls if too small)
        v->addWidget(mw, 1);
        m_windows << mw;
        const QString def = settings.value(QString("METER_PANEL_%1_WINDOW_%2").arg(m_panel).arg(w)).toString().trimmed();
        m_defaults << def;
        const QString key = QString("METER_%1_%2").arg(m_panel).arg(w);
        const QString start = user.contains(key) ? user.value(key).toString() : def;
        if (!start.isEmpty()) mw->select(start);
        connect(mw, &MeterWindow::selectionChanged, this, &MeterPanel::remember);
    }
    // Width is set by the console (splitter), scaled to the screen.
    (void)width;
    setMinimumWidth(130);
}

/** @brief Remember the channel of window `window` in the user settings. */
void MeterPanel::remember(int window, const QString &name)
{
    QSettings user("LEHIPA", "LEHIPA_GUI");
    user.setValue(QString("METER_%1_%2").arg(m_panel).arg(window), name);
}

/** @brief Show the default channels again. */
void MeterPanel::resetToDefaults()
{
    for (int w = 0; w < m_windows.size(); ++w) m_windows.at(w)->select(m_defaults.value(w));
}
