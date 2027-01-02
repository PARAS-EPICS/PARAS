/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ParasPVManager.h
 * @brief ParasPVManager: the one connection point between a Qt GUI and the
 *        IOCs.
 *
 * A panel creates one manager, registers the PVs it shows, and connects to its
 * signals (pvValueChanged, pvConnectionChanged, pvAlarmChanged,
 * pvDisplayChanged, pvWriteCompleted), each carrying the PV name. Every ParasQt
 * widget reads and writes through a manager, so one PV used by several widgets
 * has one channel and one monitor.
 *
 * It uses the PARAS native client (ParasClient.h: pvAccess or Channel
 * Access, set by the EPICS_CA_* / EPICS_PVA_* environment and
 * PARAS_CLIENT_PROVIDER, Secure PVA when configured);
 * it is not an EPICS client library binding. Typical use:
 *
 *   ParasPVManager pvs;
 *   pvs.registerPV("LINAC:MAG1:I");
 *   connect(&pvs, &ParasPVManager::pvValueChanged, this,
 *           [](const QString& pv, const QVariant& v) { ... });
 *   pvs.writePV("LINAC:MAG1:ISET", 12.5);
 */
#ifndef PARASPVMANAGER_H
#define PARASPVMANAGER_H
#include "ParasQtGlobal.h"
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QMap>
#include <memory>
#include "ParasClient.h"
class PARASQT_EXPORT ParasPVManager : public QObject {
    Q_OBJECT
public:
    explicit ParasPVManager(QObject *parent = 0);
    ~ParasPVManager();
    bool registerPV(const QString &pvName);
    QStringList registeredPVs() const;
    bool isRegistered(const QString &pvName) const;
    bool writePV(const QString &pvName, double value);
    /**
     * @brief A string put (a stringout, a command PV such as a sequencer's
     *        CMD). pvWriteCompleted() reports the server's answer, e.g. a
     *        refusal's reason ("lock not allowed in OFF").
     */
    bool writePVText(const QString &pvName, const QString &value);
    /**
     * @brief Read-only mode for the whole manager (an operator console's
     *        Monitor mode): while disabled, writePV() and writePVText() send
     *        nothing, return false and report pvWriteCompleted(name, false,
     *        "writes disabled (monitor mode)").
     *
     * Every ParasQt widget writes through its manager, so this covers them all.
     * Enabled by default.
     */
    void setWritesEnabled(bool enabled);
    bool writesEnabled() const;
    /**
     * @brief How this client talks to servers: "TLS 1.3, x509 CN=operator1 ..."
     *        with Secure PVA configured, else empty
     *        (Context::tlsDescription()).
     */
    QString securityDescription() const;
    /**
     * @brief Last state seen for a registered PV (GUI thread).
     *
     * A widget that registers a PV another widget already uses gets no new
     * connection or value signal, so it reads these to start from the current
     * state.
     */
    bool isConnected(const QString &pvName) const;
    QVariant lastValue(const QString &pvName) const;

    /**
     * @brief Display metadata of a registered PV, as the IOC reports it (EGU,
     *        PREC, HOPR/LOPR, DRVH/DRVL, enum strings).
     *
     * Valid once hasDisplay() is true; pvDisplayChanged() tells when it arrives
     * or changes.
     */
    bool hasDisplay(const QString &pvName) const;
    QString units(const QString &pvName) const;
    /**
     * @brief The record's DESC (pvAccess display.description); empty over
     *        Channel Access or when the record has none.
     *
     * Valid once hasDisplay() is true.
     */
    QString description(const QString &pvName) const;
    int precision(const QString &pvName) const;          ///< -1: not reported
    double displayLow(const QString &pvName) const;
    double displayHigh(const QString &pvName) const;
    double controlLow(const QString &pvName) const;
    double controlHigh(const QString &pvName) const;
    QStringList enumStrings(const QString &pvName) const;
    /* Values: a number or string scalar is a double / QString; an array is a
     * QVariantList / QStringList, an empty array an empty list (a
     * one-element array arrives as a scalar). */
    /**
     * @brief The last value as text, the way QEString shows it by default: enum
     *        state text, or the number with the PV's precision (fallback
     *        `defaultPrecision`) and, if `withUnits`, " \<EGU>".
     */
    QString valueText(const QString &pvName, bool withUnits = true, int defaultPrecision = 3) const;

    /**
     * @brief One manager for a whole application, for code that looks PVs up
     *        from anywhere (as QE's factories did).
     *
     * Created on first use, owned by qApp. Widgets given their own manager keep
     * using that one.
     */
    static ParasPVManager *shared();
signals:
    void pvRegistered(const QString &pvName);
    void pvConnectionChanged(const QString &pvName, bool connected);
    void pvValueChanged(const QString &pvName, const QVariant &value);
    void pvAlarmChanged(const QString &pvName, int severity, int status,
                        const QString &message);
    void pvWriteCompleted(const QString &pvName, bool success,
                          const QString &message);
    void pvDisplayChanged(const QString &pvName);
private:
    struct PVEntry {
        std::shared_ptr<paras::client::Channel> channel;
        std::shared_ptr<paras::client::Subscription> subscription;
        bool connected = false;
        QVariant value;
        bool haveDisplay = false;
        paras::client::Display display;
    };
    static QVariant convertValue(const paras::client::Value &value);
    std::unique_ptr<paras::client::Context> m_context;
    QMap<QString, PVEntry> m_pvs;
    bool refuseWrite(const QString &name);   ///< true (and reported) when writes are disabled
    bool m_writesEnabled = true;
};
#endif
