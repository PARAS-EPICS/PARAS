// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file SteererWindow.cpp
 * @brief Implementation of SteererWindow.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "SteererWindow.h"
#include "ParasMultiKeyWidget.h"
#include "ParasPVManager.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QShortcut>
#include <QStatusBar>
#include <QStringList>
#include <QVBoxLayout>
#include <QWidget>

/* ---- Settings ------------------------------------------------------------ */

/** @brief Read axis `group` from the settings. */
static void loadAxis(QSettings &s, const QString &group, AxisConfig &a, const QString &pvPrefix,
                     double countsPerAmp)
{
    s.beginGroup(group);
    a.title = s.value("title", a.title).toString();
    a.prefix = s.value("prefix", a.prefix).toString();
    a.pvPrefix = s.value("pvPrefix", pvPrefix).toString();
    a.countsPerAmp = s.value("countsPerAmp", countsPerAmp).toDouble();
    a.minA = s.value("minA", a.minA).toDouble();
    a.maxA = s.value("maxA", a.maxA).toDouble();
    a.confirmJumpA = s.value("confirmJumpA", a.confirmJumpA).toDouble();
    a.onValue = s.value("onValue", a.onValue).toInt();
    a.offValue = s.value("offValue", a.offValue).toInt();
    a.refreshStatus = s.value("refreshStatus", a.refreshStatus).toBool();
    a.statusRefreshPV = s.value("statusRefreshPV", a.statusRefreshPV).toString();
    s.endGroup();
}

/**
 * @brief Load the configuration file `iniPath`.
 *
 * @return the configuration; `error` is set on failure
 */
SteererConfig SteererConfig::load(const QString &iniPath, QString *error)
{
    SteererConfig c;
    c.x.title = "X";
    c.x.prefix = "STEERX";
    c.y.title = "Y";
    c.y.prefix = "STEERY";
    if (iniPath.isEmpty())
        return c;
    if (!QFileInfo(iniPath).isReadable()) {
        if (error) *error = QObject::tr("cannot read %1").arg(iniPath);
        return c;
    }
    QSettings s(iniPath, QSettings::IniFormat);
    s.beginGroup("general");
    const QString pvPrefix = s.value("pvPrefix", QString()).toString();
    const double countsPerAmp = s.value("countsPerAmp", 1.0).toDouble();
    const QStringList steps = s.value("stepsA", QStringList() << "0.01" << "0.1" << "1").toStringList();
    QVector<double> parsed;
    for (const QString &t : steps) {
        bool ok = false;
        const double v = t.trimmed().toDouble(&ok);
        if (ok && v > 0) parsed.append(v);
    }
    if (!parsed.isEmpty()) c.stepsA = parsed;
    c.defaultStep = qBound(0, s.value("defaultStep", c.defaultStep).toInt(), c.stepsA.size() - 1);
    c.coalesceMs = s.value("coalesceMs", c.coalesceMs).toInt();
    c.repeatMs = s.value("repeatMs", c.repeatMs).toInt();
    c.writeTimeoutMs = s.value("writeTimeoutMs", c.writeTimeoutMs).toInt();
    c.armedAtStart = s.value("armedAtStart", c.armedAtStart).toBool();
    s.endGroup();
    loadAxis(s, "x", c.x, pvPrefix, countsPerAmp);
    loadAxis(s, "y", c.y, pvPrefix, countsPerAmp);
    if (c.x.countsPerAmp <= 0 || c.y.countsPerAmp <= 0 || c.x.minA > c.x.maxA || c.y.minA > c.y.maxA) {
        if (error) *error = QObject::tr("invalid countsPerAmp or limits in %1").arg(iniPath);
    }
    return c;
}

/* ---- Window -------------------------------------------------------------- */

/** @brief The window for `config`. */
SteererWindow::SteererWindow(const SteererConfig &config, QWidget *parent)
    : QMainWindow(parent), m_cfg(config)
{
    setWindowTitle(tr("Steerer %1 / %2").arg(m_cfg.x.prefix, m_cfg.y.prefix));
    m_manager = new ParasPVManager(this);

    QWidget *central = new QWidget(this);
    central->setFocusPolicy(Qt::ClickFocus);   // clicking the background takes focus off a field
    QVBoxLayout *main = new QVBoxLayout(central);

    QHBoxLayout *axes = new QHBoxLayout();
    m_xPanel = new AxisPanel(m_manager, m_cfg.x, central);
    m_yPanel = new AxisPanel(m_manager, m_cfg.y, central);
    axes->addWidget(m_xPanel);
    axes->addWidget(m_yPanel);
    main->addLayout(axes);
    connect(m_xPanel, &AxisPanel::message, this, &SteererWindow::showMessage);
    connect(m_yPanel, &AxisPanel::message, this, &SteererWindow::showMessage);

    // ---- keyboard steering ----
    QGroupBox *jog = new QGroupBox(tr("Keyboard steering"), central);
    QVBoxLayout *jogLayout = new QVBoxLayout(jog);
    QHBoxLayout *jogRow = new QHBoxLayout();
    m_arm = new QCheckBox(tr("Armed"), jog);
    m_arm->setToolTip(tr("Z / X: X down / up    . / /: Y down / up    "
                         "Hold two keys to move both. Esc: stop and disarm."));
    m_arm->setFocusPolicy(Qt::NoFocus);       // never steal the keys
    m_armState = new QLabel(jog);
    m_step = new QComboBox(jog);
    m_step->setFocusPolicy(Qt::NoFocus);
    for (double a : m_cfg.stepsA)
        m_step->addItem(a < 1.0 ? tr("%1 mA").arg(a * 1000.0) : tr("%1 A").arg(a));
    m_stop = new QPushButton(tr("STOP (Esc)"), jog);
    m_stop->setFocusPolicy(Qt::NoFocus);
    m_stop->setStyleSheet("font-weight:bold;");
    jogRow->addWidget(m_arm);
    jogRow->addWidget(m_armState);
    jogRow->addStretch(1);
    jogRow->addWidget(new QLabel(tr("Step"), jog));
    jogRow->addWidget(m_step);
    jogRow->addWidget(m_stop);
    jogLayout->addLayout(jogRow);
    jogLayout->addWidget(new QLabel(
        tr("Z / X: X down / up     . / /: Y down / up     hold two keys to move both"), jog));

    // The keypad works in PV units (SetI_con): steps and limits are
    // converted from A with each axis' countsPerAmp.
    ParasMultiKeyWidget::Config pc;
    pc.xCommandPV = m_xPanel->setpointPV();
    pc.yCommandPV = m_yPanel->setpointPV();
    pc.xReadbackPV = pc.xCommandPV;            // SetI_con: the jog base (loaded from the supply at IOC start)
    pc.yReadbackPV = pc.yCommandPV;
    const double stepA = m_cfg.stepsA.value(m_cfg.defaultStep, 0.1);
    pc.stepX = stepA * m_cfg.x.countsPerAmp;
    pc.stepY = stepA * m_cfg.y.countsPerAmp;
    pc.minX = m_cfg.x.minA * m_cfg.x.countsPerAmp;
    pc.maxX = m_cfg.x.maxA * m_cfg.x.countsPerAmp;
    pc.minY = m_cfg.y.minA * m_cfg.y.countsPerAmp;
    pc.maxY = m_cfg.y.maxA * m_cfg.y.countsPerAmp;
    pc.coalesceMs = m_cfg.coalesceMs;
    pc.repeatMs = m_cfg.repeatMs;
    pc.writeTimeoutMs = m_cfg.writeTimeoutMs;
    const bool amps = m_cfg.x.countsPerAmp == 1.0 && m_cfg.y.countsPerAmp == 1.0;
    pc.xUnit = amps ? "A" : "counts";
    pc.yUnit = pc.xUnit;
    pc.displayPrecision = amps ? 4 : 0;
    m_pad = new ParasMultiKeyWidget(m_manager, pc, this, jog);
    jogLayout->addWidget(m_pad);
    main->addWidget(jog);

    setCentralWidget(central);

    connect(m_arm, &QCheckBox::toggled, this, &SteererWindow::onArmToggled);
    connect(m_step, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
            this, &SteererWindow::onStepChanged);
    connect(m_stop, &QPushButton::clicked, this, &SteererWindow::stopJog);
    QShortcut *esc = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    esc->setContext(Qt::ApplicationShortcut);
    connect(esc, &QShortcut::activated, this, &SteererWindow::stopJog);
    connect(m_pad, &ParasMultiKeyWidget::commandError, this,
            [this](const QString &m) { showMessage(m, true); });

    m_step->setCurrentIndex(m_cfg.defaultStep);
    m_arm->setChecked(m_cfg.armedAtStart);
    onArmToggled(m_cfg.armedAtStart);
    showMessage(tr("Connecting to %1 and %2 ...").arg(m_cfg.x.prefix, m_cfg.y.prefix), false);
}

/** @brief Arm or disarm keyboard steering. */
void SteererWindow::onArmToggled(bool armed)
{
    if (!armed)
        m_pad->stop();
    m_pad->setEnabled(armed);
    m_armState->setText(armed ? tr("keys move the magnets") : tr("keys do nothing"));
    m_armState->setStyleSheet(armed ? "color:#b00020;font-weight:bold;" : "color:#555;");
}

/** @brief Use jog step `index`. */
void SteererWindow::onStepChanged(int index)
{
    const double a = m_cfg.stepsA.value(index, 0.1);
    m_pad->setSteps(a * m_cfg.x.countsPerAmp, a * m_cfg.y.countsPerAmp);
    showMessage(tr("Jog step %1").arg(m_step->itemText(index)), false);
}

/** @brief Stop jogging and disarm. */
void SteererWindow::stopJog()
{
    m_pad->stop();
    m_arm->setChecked(false);                  // calls onArmToggled(false)
    showMessage(tr("Keyboard steering stopped and disarmed"), false);
}

/** @brief Show `text` in the status bar (red if `error`). */
void SteererWindow::showMessage(const QString &text, bool error)
{
    statusBar()->setStyleSheet(error ? "color:#b00020;" : QString());
    statusBar()->showMessage(text, error ? 0 : 5000);
}
