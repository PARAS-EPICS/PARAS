// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasPVManager.cpp
 * @brief ParasPVManager implementation.
 *
 * Client callbacks arrive on the client's own threads; each one is handed to
 * the GUI thread with a queued QMetaObject::invokeMethod, guarded by a
 * QPointer, so signals are always emitted on the GUI thread and never after the
 * manager is destroyed.
 */
#include "ParasPVManager.h"
#include "ParasBranding.h"
#include <QMetaObject>
#include <QPointer>
#include <QCoreApplication>
#include <QVariantMap>
#include <QVariantList>
#include <string>
#include <vector>
using namespace paras::client;
/**
 * @brief A manager with a client context from the environment; it also links
 *        the PARAS branding.
 */
ParasPVManager::ParasPVManager(QObject *parent)
    : QObject(parent), m_context(new Context(Config::fromEnvironment()))
{
    // Keeps the PARAS branding (ParasBranding.cpp) linked into every program
    // that uses the manager; it is applied when the QApplication is created.
    parasqt_branding_anchor();
}
ParasPVManager::~ParasPVManager() {
    for (auto it=m_pvs.begin(); it!=m_pvs.end(); ++it) {
        if (it.value().subscription) it.value().subscription->cancel();
        if (it.value().channel) it.value().channel->close();
    }
    m_pvs.clear();
    if (m_context) m_context->close();
}
bool ParasPVManager::registerPV(const QString &pvName) {
    const QString name=pvName.trimmed();
    if (name.isEmpty()) return false;
    if (m_pvs.contains(name)) return true;
    std::shared_ptr<Channel> channel=m_context->channel(name.toStdString());
    if (!channel) return false;
    PVEntry entry; entry.channel=channel; m_pvs.insert(name,entry);
    QPointer<ParasPVManager> guard(this);
    channel->onConnection([guard,name](bool connected) {
        if (!guard) return;
        QMetaObject::invokeMethod(guard.data(),[guard,name,connected]() {
            if (!guard) return;
            auto it=guard->m_pvs.find(name);
            if (it!=guard->m_pvs.end()) it.value().connected=connected;
            emit guard->pvConnectionChanged(name,connected);
        },Qt::QueuedConnection);
    });
    entry.subscription=channel->monitor(kEventValue|kEventAlarm|kEventProperty,
        [guard,name](const Data &data) {
            if (!guard) return;
            const QVariant value=ParasPVManager::convertValue(data.value);
            const int severity=data.alarm.severity, status=data.alarm.status;
            const QString message=QString::fromStdString(data.alarm.message);
            const paras::client::Display display=data.display;
            QMetaObject::invokeMethod(guard.data(),
                [guard,name,value,severity,status,message,display]() {
                    if (!guard) return;
                    // Display metadata first, so a value handler can use it.
                    auto d=guard->m_pvs.find(name);
                    if (d!=guard->m_pvs.end()) {
                        const paras::client::Display &old=d.value().display;
                        const bool changed=!d.value().haveDisplay ||
                            old.units!=display.units || old.precision!=display.precision ||
                            old.lowDisplay!=display.lowDisplay || old.highDisplay!=display.highDisplay ||
                            old.lowControl!=display.lowControl || old.highControl!=display.highControl ||
                            old.enumStrings!=display.enumStrings || old.description!=display.description;
                        d.value().display=display;
                        d.value().haveDisplay=true;
                        if (changed) emit guard->pvDisplayChanged(name);
                    }
                    if (value.isValid()) {
                        auto it=guard->m_pvs.find(name);
                        if (it!=guard->m_pvs.end()) it.value().value=value;
                        emit guard->pvValueChanged(name,value);
                    }
                    emit guard->pvAlarmChanged(name,severity,status,message);
                },Qt::QueuedConnection);
        });
    m_pvs[name].subscription=entry.subscription;   // keep any state already cached
    emit pvRegistered(name); return true;
}
void ParasPVManager::setWritesEnabled(bool enabled) {
    m_writesEnabled=enabled;
}

bool ParasPVManager::writesEnabled() const {
    return m_writesEnabled;
}

bool ParasPVManager::refuseWrite(const QString &name) {
    if (m_writesEnabled) return false;
    QPointer<ParasPVManager> guard(this);
    QMetaObject::invokeMethod(this,
        [guard,name]() {
            if (guard) emit guard->pvWriteCompleted(name,false,QStringLiteral("writes disabled (monitor mode)"));
        },Qt::QueuedConnection);
    return true;
}

bool ParasPVManager::writePV(const QString &pvName,double value) {
    const QString name=pvName.trimmed();
    if (refuseWrite(name)) return false;
    if (!m_pvs.contains(name)) return false;
    std::shared_ptr<Channel> channel=m_pvs.value(name).channel;
    if (!channel) return false;
    QPointer<ParasPVManager> guard(this);
    const bool accepted=channel->put(Value(value),[guard,name](const Status &status) {
        if (!guard) return;
        const bool success=status.ok;
        const QString message=QString::fromStdString(status.message);
        QMetaObject::invokeMethod(guard.data(),
            [guard,name,success,message]() {
                if (guard) emit guard->pvWriteCompleted(name,success,message);
            },Qt::QueuedConnection);
    });
    if (!accepted)
        emit pvWriteCompleted(name,false,"PARAS client rejected the put request");
    return accepted;
}
bool ParasPVManager::writePVText(const QString &pvName,const QString &value) {
    const QString name=pvName.trimmed();
    if (refuseWrite(name)) return false;
    if (!m_pvs.contains(name)) return false;
    std::shared_ptr<Channel> channel=m_pvs.value(name).channel;
    if (!channel) return false;
    QPointer<ParasPVManager> guard(this);
    const bool accepted=channel->put(Value(value.toStdString()),[guard,name](const Status &status) {
        if (!guard) return;
        const bool success=status.ok;
        const QString message=QString::fromStdString(status.message);
        QMetaObject::invokeMethod(guard.data(),
            [guard,name,success,message]() {
                if (guard) emit guard->pvWriteCompleted(name,success,message);
            },Qt::QueuedConnection);
    });
    if (!accepted)
        emit pvWriteCompleted(name,false,"PARAS client rejected the put request");
    return accepted;
}
QString ParasPVManager::securityDescription() const {
    return m_context ? QString::fromStdString(m_context->tlsDescription()) : QString();
}
QVariant ParasPVManager::convertValue(const Value &value) {
    switch(value.kind()) {
    case Value::NUMBER: {
        const std::vector<double> &v=value.numbers();
        if (v.empty()) return QVariantList();          // an empty array
        if (v.size()==1) return QVariant(v[0]);
        QVariantList out; for (std::size_t i=0;i<v.size();++i) out.append(v[i]);
        return out;
    }
    case Value::STRING: {
        const std::vector<std::string> &v=value.strings();
        if (v.empty()) return QStringList();           // an empty array (a string scalar has one)
        if (v.size()==1) return QString::fromStdString(v[0]);
        QStringList out; for (std::size_t i=0;i<v.size();++i)
            out.append(QString::fromStdString(v[i]));
        return out;
    }
    case Value::ENUM: {
        QVariantMap out; out.insert("index",value.index());
        out.insert("text",QString::fromStdString(value.toString())); return out;
    }
    case Value::EMPTY: default: return QVariant();
    }
}
bool ParasPVManager::isConnected(const QString &name) const {
    auto it=m_pvs.constFind(name.trimmed());
    return it!=m_pvs.constEnd() && it.value().connected;
}
QVariant ParasPVManager::lastValue(const QString &name) const {
    auto it=m_pvs.constFind(name.trimmed());
    return it!=m_pvs.constEnd() ? it.value().value : QVariant();
}
bool ParasPVManager::hasDisplay(const QString &name) const {
    auto it=m_pvs.constFind(name.trimmed());
    return it!=m_pvs.constEnd() && it.value().haveDisplay;
}
QString ParasPVManager::description(const QString &name) const {
    auto it=m_pvs.constFind(name);
    return it!=m_pvs.constEnd() ? QString::fromStdString(it.value().display.description) : QString();
}
QString ParasPVManager::units(const QString &name) const {
    auto it=m_pvs.constFind(name.trimmed());
    return it!=m_pvs.constEnd() ? QString::fromStdString(it.value().display.units) : QString();
}
int ParasPVManager::precision(const QString &name) const {
    auto it=m_pvs.constFind(name.trimmed());
    return it!=m_pvs.constEnd() && it.value().haveDisplay ? it.value().display.precision : -1;
}
double ParasPVManager::displayLow(const QString &name) const {
    auto it=m_pvs.constFind(name.trimmed());
    return it!=m_pvs.constEnd() ? it.value().display.lowDisplay : 0.0;
}
double ParasPVManager::displayHigh(const QString &name) const {
    auto it=m_pvs.constFind(name.trimmed());
    return it!=m_pvs.constEnd() ? it.value().display.highDisplay : 0.0;
}
double ParasPVManager::controlLow(const QString &name) const {
    auto it=m_pvs.constFind(name.trimmed());
    return it!=m_pvs.constEnd() ? it.value().display.lowControl : 0.0;
}
double ParasPVManager::controlHigh(const QString &name) const {
    auto it=m_pvs.constFind(name.trimmed());
    return it!=m_pvs.constEnd() ? it.value().display.highControl : 0.0;
}
QStringList ParasPVManager::enumStrings(const QString &name) const {
    QStringList out;
    auto it=m_pvs.constFind(name.trimmed());
    if (it!=m_pvs.constEnd())
        for (const std::string &e : it.value().display.enumStrings) out<<QString::fromStdString(e);
    return out;
}
QString ParasPVManager::valueText(const QString &name, bool withUnits, int defaultPrecision) const {
    auto it=m_pvs.constFind(name.trimmed());
    if (it==m_pvs.constEnd() || !it.value().value.isValid()) return QString();
    const QVariant &v=it.value().value;
    if (v.type()==QVariant::Map) {                       // enum: {index, text}
        const QVariantMap m=v.toMap();
        const QString t=m.value(QStringLiteral("text")).toString();
        return t.isEmpty() ? m.value(QStringLiteral("index")).toString() : t;
    }
    if (v.type()==QVariant::String) return v.toString();
    if (v.type()==QVariant::List) {
        QStringList parts; for (const QVariant &e : v.toList()) parts<<e.toString();
        return parts.join(QStringLiteral(" "));
    }
    bool ok=false; const double d=v.toDouble(&ok);
    if (!ok) return v.toString();
    const int prec=it.value().display.precision>=0 ? it.value().display.precision : defaultPrecision;
    QString text=QString::number(d,'f',qBound(0,prec,17));
    const QString egu=QString::fromStdString(it.value().display.units);
    if (withUnits && !egu.isEmpty()) text+=QStringLiteral(" ")+egu;
    return text;
}
ParasPVManager *ParasPVManager::shared() {
    static QPointer<ParasPVManager> instance;
    if (!instance) instance=new ParasPVManager(QCoreApplication::instance());
    return instance.data();
}
QStringList ParasPVManager::registeredPVs() const { return m_pvs.keys(); }
bool ParasPVManager::isRegistered(const QString &name) const {
    return m_pvs.contains(name);
}
