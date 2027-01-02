/* SPDX-License-Identifier: LicenseRef-PARAS */
#pragma once
/**
 * @file AxisPanel.h
 * @brief AxisPanel: one Delta PSC232 steerer supply (test.db records).
 *
 *   SetI_con     setpoint (command and jog base)  PV units, see countsPerAmp
 *   Measure_I    measured current                 A
 *   Measure_V    measured voltage                 V
 *   SetPS_ONOFF  output command  (test.db: 0 = ON, 1 = OFF; RSD 0 enables)
 *   GetPS_ONOFF  output status   (only read at IOC start in test.db: the
 *                panel processes it after each power command, through
 *                GetPS_ONOFF.PROC over CA)
 */
#include <QGroupBox>
#include <QString>
#include <QVariant>

class QLabel;
class QLineEdit;
class QPushButton;
class ParasPVManager;
class ParasPVBinding;

/** @brief One steerer axis: title, PV prefix, scale and power values. */
struct AxisConfig {
    QString title = "X";
    QString prefix = "STEERX";      // record prefix ($(USER) in test.db)
    QString pvPrefix;               ///< optional protocol prefix: "pva://", "ca://"
    /**
     * @brief SetI_con counts per ampere: 1 on PARAS and the soft IOC (value in
     *        A); 6553.6 on an EPICS StreamDevice IOC (ASLO, EGU BIT).
     */
    double countsPerAmp = 1.0;
    double minA = 0.0;
    double maxA = 10.0;
    double confirmJumpA = 1.0;      ///< ask before a typed change larger than this
    int onValue = 0;                ///< SetPS_ONOFF value that switches the output ON
    int offValue = 1;
    bool refreshStatus = true;      ///< process GetPS_ONOFF after a power command
    /**
     * @brief The PV that processes GetPS_ONOFF.
     *
     * Empty: ca://\<prefix>:GetPS_ONOFF.PROC. PARAS serves record field
     * channels (.PROC) over CA only, so this needs a PARAS client built with
     * CA.
     */
    QString statusRefreshPV;

    /** @brief The PV of `record` for this axis. */
    QString pv(const char *record) const { return pvPrefix + prefix + ":" + record; }
};

/**
 * @brief One steerer axis: current setpoint and readback, power on/off and
 *        status.
 */
class AxisPanel : public QGroupBox
{
    Q_OBJECT
public:
    AxisPanel(ParasPVManager *manager, const AxisConfig &config, QWidget *parent = nullptr);

    /** @brief The setpoint PV. */
    QString setpointPV() const { return m_cfg.pv("SetI_con"); }

signals:
    void message(const QString &text, bool error);

private slots:
    void applySetpoint();
    void powerOn();
    void powerOff();

private:
    void sendPower(int value, const QString &what);
    static QString valueText(const QVariant &v, double scale, int precision, bool *ok = nullptr);
    static void showAlarm(QLabel *label, int severity);
    void showConnected(QLabel *label, bool connected);

    ParasPVManager *m_manager;
    AxisConfig m_cfg;

    ParasPVBinding *m_set = nullptr;
    ParasPVBinding *m_measI = nullptr;
    ParasPVBinding *m_measV = nullptr;
    ParasPVBinding *m_power = nullptr;
    ParasPVBinding *m_powerCmd = nullptr;
    ParasPVBinding *m_powerProc = nullptr;

    QLabel *m_setLabel = nullptr;
    QLabel *m_measILabel = nullptr;
    QLabel *m_measVLabel = nullptr;
    QLabel *m_powerLabel = nullptr;
    QLineEdit *m_entry = nullptr;
    QPushButton *m_apply = nullptr;
    QPushButton *m_on = nullptr;
    QPushButton *m_off = nullptr;

    double m_setA = 0.0;
    bool m_haveSet = false;
    bool m_setConnected = false;
};
