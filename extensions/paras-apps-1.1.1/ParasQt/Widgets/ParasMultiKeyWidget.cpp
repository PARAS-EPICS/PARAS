// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasMultiKeyWidget.cpp
 * @brief ParasMultiKeyWidget implementation: keys held on the event target move
 *        the X and Y setpoints by a step (both axes at once if both are held);
 *        a held key repeats every repeatMs, writes are coalesced (coalesceMs),
 *        and a write not confirmed within writeTimeoutMs stops the motion with
 *        an error.
 *
 * The moving axis is clamped to [min, max]; a setpoint already outside that
 * window is never pulled into it: nothing is sent.
 */
#include "ParasMultiKeyWidget.h"
#include "../Core/ParasPVManager.h"

#include <QApplication>
#include <QComboBox>
#include <QEvent>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QAbstractSpinBox>
#include <QVBoxLayout>
#include <QMetaType>
#include <QtGlobal>

#include <cmath>

/** @brief A widget for `config`, taking key events from `eventTarget`. */
ParasMultiKeyWidget::ParasMultiKeyWidget(ParasPVManager *manager,
                                         const Config &config,
                                         QWidget *eventTarget,
                                         QWidget *parent)
    : QWidget(parent),
      m_manager(manager),
      m_cfg(config),
      m_eventTarget(eventTarget)
{
    setObjectName(QStringLiteral("ParasMultiKeyWidget"));

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 2, 4, 2);
    m_status = new QLabel(tr("Connecting multi-key PVs..."), this);
    layout->addWidget(m_status);

    m_coalesce.setSingleShot(true);
    m_coalesce.setInterval(qMax(0, m_cfg.coalesceMs));
    connect(&m_coalesce, &QTimer::timeout,
            this, &ParasMultiKeyWidget::fireStep);

    m_repeat.setSingleShot(false);
    m_repeat.setInterval(qMax(20, m_cfg.repeatMs));
    connect(&m_repeat, &QTimer::timeout,
            this, &ParasMultiKeyWidget::fireStep);

    m_writeTimeout.setSingleShot(true);
    m_writeTimeout.setInterval(qMax(100, m_cfg.writeTimeoutMs));
    connect(&m_writeTimeout, &QTimer::timeout, this, [this]() {
        failAndStop(tr("No write completion within %1 ms: jogging stopped")
                    .arg(m_writeTimeout.interval()));
    });

    if (!m_manager || !m_eventTarget ||
        m_cfg.xCommandPV.isEmpty() || m_cfg.yCommandPV.isEmpty() ||
        m_cfg.xReadbackPV.isEmpty() || m_cfg.yReadbackPV.isEmpty() ||
        m_cfg.xCommandPV == m_cfg.yCommandPV ||
        !std::isfinite(m_cfg.stepX) || !std::isfinite(m_cfg.stepY) ||
        m_cfg.stepX <= 0.0 || m_cfg.stepY <= 0.0 ||
        !std::isfinite(m_cfg.minX) || !std::isfinite(m_cfg.maxX) ||
        !std::isfinite(m_cfg.minY) || !std::isfinite(m_cfg.maxY) ||
        m_cfg.minX > m_cfg.maxX || m_cfg.minY > m_cfg.maxY) {
        failAndStop(tr("Invalid MultiKey configuration or PV manager"));
        return;
    }

    // Connect first, then register so initial monitor/connection events
    // cannot be missed.
    connect(m_manager, SIGNAL(pvValueChanged(QString,QVariant)),
            this, SLOT(onPVValueChanged(QString,QVariant)));
    connect(m_manager, SIGNAL(pvConnectionChanged(QString,bool)),
            this, SLOT(onPVConnectionChanged(QString,bool)));
    connect(m_manager, SIGNAL(pvWriteCompleted(QString,bool,QString)),
            this, SLOT(onPVWriteCompleted(QString,bool,QString)));

    const QStringList pvs = QStringList()
        << m_cfg.xCommandPV << m_cfg.yCommandPV
        << m_cfg.xReadbackPV << m_cfg.yReadbackPV;

    for (const QString &pv : pvs) {
        if (!m_manager->isRegistered(pv) && !m_manager->registerPV(pv)) {
            failAndStop(tr("Could not register PV: %1").arg(pv));
            return;
        }
    }

    // A single application-level filter makes the keys available regardless
    // of which child widget has focus. We restrict handling to this window.
    qApp->installEventFilter(this);

    // PVs another widget registered earlier send no new connection or value
    // signal: start from the manager's current state.
    seedFromManager();

    updateStatus(m_ready ? QString() : tr("Waiting for readbacks"));
}

/** @brief Start from the values the manager already has. */
void ParasMultiKeyWidget::seedFromManager()
{
    const QStringList pvs = QStringList()
        << m_cfg.xCommandPV << m_cfg.yCommandPV
        << m_cfg.xReadbackPV << m_cfg.yReadbackPV;
    for (const QString &pv : pvs)
        if (m_manager->isConnected(pv))
            m_connectedPVs.insert(pv);
    const QVariant x = m_manager->lastValue(m_cfg.xReadbackPV);
    const QVariant y = m_manager->lastValue(m_cfg.yReadbackPV);
    if (x.isValid()) onPVValueChanged(m_cfg.xReadbackPV, x);
    if (y.isValid()) onPVValueChanged(m_cfg.yReadbackPV, y);
    evaluateReady();
}

/** @brief Ready when both readbacks have values and all PVs are connected. */
void ParasMultiKeyWidget::evaluateReady()
{
    const bool nowReady = m_haveX && m_haveY &&
        m_connectedPVs.contains(m_cfg.xCommandPV) &&
        m_connectedPVs.contains(m_cfg.yCommandPV) &&
        m_connectedPVs.contains(m_cfg.xReadbackPV) &&
        m_connectedPVs.contains(m_cfg.yReadbackPV);
    if (nowReady != m_ready) {
        m_ready = nowReady;
        emit readyChanged(m_ready);
    }
}

/** @brief No key held, nothing pending, no put in flight. */
bool ParasMultiKeyWidget::isIdle() const
{
    return m_heldKeys.isEmpty() && !m_havePending && m_inFlightPVs.isEmpty();
}

/** @brief Stops moving. */
ParasMultiKeyWidget::~ParasMultiKeyWidget()
{
    stop();
    if (qApp)
        qApp->removeEventFilter(this);
}

/** @brief The status label. */
QLabel *ParasMultiKeyWidget::statusLabel() const
{
    return m_status;
}

/** @brief True when moves can be sent. */
bool ParasMultiKeyWidget::isReady() const
{
    return m_ready;
}

/**
 * @brief A value as a finite double.
 *
 * @return false when it is not one
 */
bool ParasMultiKeyWidget::toDouble(const QVariant &value, double *out)
{
    bool ok = false;
    const double v = value.toDouble(&ok);
    if (!ok || !std::isfinite(v))
        return false;
    if (out)
        *out = v;
    return true;
}

/** @brief A new readback value. */
void ParasMultiKeyWidget::onPVValueChanged(const QString &pv,
                                           const QVariant &value)
{
    double v = 0.0;
    if (!toDouble(value, &v))
        return;

    // While idle the readback is the jog base: someone else (a line edit,
    // another panel, the IOC's DRVH clamp) may have changed the setpoint,
    // and the next press must step from that, not from our old target.
    // While a jog is running the accumulator is kept, so a late monitor
    // update cannot pull a held-key jog backwards.
    if (pv == m_cfg.xReadbackPV) {
        m_x = v;
        m_haveX = true;
        if (!m_haveTarget || isIdle()) m_targetX = v;
    } else if (pv == m_cfg.yReadbackPV) {
        m_y = v;
        m_haveY = true;
        if (!m_haveTarget || isIdle()) m_targetY = v;
    } else {
        return;
    }

    evaluateReady();

    if (m_haveX && m_haveY && !m_haveTarget) {
        m_targetX = m_x;
        m_targetY = m_y;
        m_haveTarget = true;
    }
    updateStatus();
    emit positionChanged(m_x, m_y);
}

/** @brief A PV connected or disconnected (disconnecting stops). */
void ParasMultiKeyWidget::onPVConnectionChanged(const QString &pv,
                                                 bool connected)
{
    if (connected)
        m_connectedPVs.insert(pv);
    else
        m_connectedPVs.remove(pv);

    if (!connected) {
        // The readback must come again after a reconnect: the value from
        // before the disconnect may be stale.
        if (pv == m_cfg.xReadbackPV) m_haveX = false;
        if (pv == m_cfg.yReadbackPV) m_haveY = false;
        m_havePending = false;
        m_inFlightPVs.clear();
        m_writeTimeout.stop();
        m_haveTarget = false;
        clearKeys();
    }
    evaluateReady();
    updateStatus(connected ? QString() : tr("Disconnected: %1").arg(pv));
}

/** @brief A write finished: send the next pending move, or stop on failure. */
void ParasMultiKeyWidget::onPVWriteCompleted(const QString &pv,
                                              bool success,
                                              const QString &message)
{
    if (!m_inFlightPVs.contains(pv))
        return;

    m_inFlightPVs.remove(pv);
    if (!success) {
        failAndStop(tr("Write failed for %1: %2").arg(pv, message));
        return;
    }

    if (m_inFlightPVs.isEmpty()) {
        m_writeTimeout.stop();
        sendPending();
    }
}

/**
 * @brief Track the held keys (not while typing in a text field); losing focus
 *        releases them.
 */
bool ParasMultiKeyWidget::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::ApplicationDeactivate ||
        (event->type() == QEvent::WindowDeactivate &&
         (!m_eventTarget || watched == m_eventTarget.data()))) {
        clearKeys();
        return false;
    }

    QWidget *watchedWidget = qobject_cast<QWidget *>(watched);
    if (m_eventTarget && watchedWidget &&
        watchedWidget != m_eventTarget.data() &&
        !m_eventTarget->isAncestorOf(watchedWidget))
        return QWidget::eventFilter(watched, event);

    if (event->type() != QEvent::KeyPress &&
        event->type() != QEvent::KeyRelease &&
        event->type() != QEvent::ShortcutOverride)
        return QWidget::eventFilter(watched, event);

    QKeyEvent *keyEvent = static_cast<QKeyEvent *>(event);
    if (!isOurKey(keyEvent->key()))
        return QWidget::eventFilter(watched, event);

    // Not armed: the keys are ordinary keys, and a jog stops.
    if (!isEnabled()) {
        if (!m_heldKeys.isEmpty())
            clearKeys();
        return QWidget::eventFilter(watched, event);
    }

    const bool typing = typingInTextField();

    // A release always ends that key, even if focus moved into a text field
    // while it was held; otherwise the jog would run on with no key down.
    // The text field still gets its release.
    if (event->type() == QEvent::KeyRelease) {
        if (!keyEvent->isAutoRepeat()) {
            m_heldKeys.remove(keyEvent->key());
            if (m_heldKeys.isEmpty()) {
                m_repeat.stop();
                m_coalesce.stop();
            }
        }
        return !typing;
    }

    // Typing a z, x, '.' or '/' into a field never steers, and stops a jog.
    if (typing) {
        if (!m_heldKeys.isEmpty())
            clearKeys();
        return QWidget::eventFilter(watched, event);
    }

    if (event->type() == QEvent::ShortcutOverride) {
        keyEvent->accept();
        return true;
    }

    if (keyEvent->isAutoRepeat())
        return true;

    m_heldKeys.insert(keyEvent->key());       // KeyPress
    if (!m_coalesce.isActive() && !m_repeat.isActive())
        m_coalesce.start();
    return true;
}

/** @brief True for one of the configured keys. */
bool ParasMultiKeyWidget::isOurKey(int key) const
{
    return key == m_cfg.keyUpX || key == m_cfg.keyDownX ||
           key == m_cfg.keyUpY || key == m_cfg.keyDownY;
}

/** @brief True while an editable text field has the focus. */
bool ParasMultiKeyWidget::typingInTextField() const
{
    QWidget *w = QApplication::focusWidget();
    if (!w)
        return false;

    if (QLineEdit *edit = qobject_cast<QLineEdit *>(w))
        return !edit->isReadOnly();
    if (QTextEdit *edit = qobject_cast<QTextEdit *>(w))
        return !edit->isReadOnly();
    if (QPlainTextEdit *edit = qobject_cast<QPlainTextEdit *>(w))
        return !edit->isReadOnly();
    if (qobject_cast<QAbstractSpinBox *>(w))
        return true;
    if (QComboBox *combo = qobject_cast<QComboBox *>(w))
        return combo->isEditable();

    return false;
}

/** @brief One step from the held keys (repeats while held). */
void ParasMultiKeyWidget::fireStep()
{
    if (m_heldKeys.isEmpty()) {
        m_repeat.stop();
        return;
    }

    if (!m_ready) {
        updateStatus(tr("Not ready — no movement sent"));
        clearKeys();
        return;
    }

    const int dx = (m_heldKeys.contains(m_cfg.keyUpX) ? 1 : 0) -
                   (m_heldKeys.contains(m_cfg.keyDownX) ? 1 : 0);
    const int dy = (m_heldKeys.contains(m_cfg.keyUpY) ? 1 : 0) -
                   (m_heldKeys.contains(m_cfg.keyDownY) ? 1 : 0);

    if (dx || dy) {
        const double baseX = m_havePending ? m_pendingX : m_targetX;
        const double baseY = m_havePending ? m_pendingY : m_targetY;

        // Never pull a magnet into the window: a supply already outside
        // [min, max] (limits set lower than its running current, or a
        // readback that started at the wrong value) would jump to the
        // limit on the first press.
        if ((dx && (baseX < m_cfg.minX || baseX > m_cfg.maxX)) ||
            (dy && (baseY < m_cfg.minY || baseY > m_cfg.maxY))) {
            failAndStop(tr("Setpoint outside the jog limits (X %1, Y %2): "
                           "no movement sent")
                        .arg(baseX).arg(baseY));
            return;
        }

        // Only the moving axis is limited; the other keeps its value.
        m_pendingX = dx ? qBound(m_cfg.minX, baseX + dx * m_cfg.stepX, m_cfg.maxX)
                        : baseX;
        m_pendingY = dy ? qBound(m_cfg.minY, baseY + dy * m_cfg.stepY, m_cfg.maxY)
                        : baseY;
        m_havePending = true;
        sendPending();
    }

    if (!m_repeat.isActive())
        m_repeat.start();
}

/** @brief Write the pending X and Y targets (one move at a time). */
void ParasMultiKeyWidget::sendPending()
{
    if (!m_havePending || !m_inFlightPVs.isEmpty() || !m_manager)
        return;

    const double x = m_pendingX;
    const double y = m_pendingY;
    m_havePending = false;

    // These are two scalar PV puts using the same native PARAS client
    // context. They are coordinated by the widget but are NOT atomic.
    const QString xPV = m_cfg.xCommandPV;
    const QString yPV = m_cfg.yCommandPV;

    m_inFlightPVs.insert(xPV);
    m_inFlightPVs.insert(yPV);

    const bool xAccepted = m_manager->writePV(xPV, x);
    const bool yAccepted = m_manager->writePV(yPV, y);

    if (!xAccepted || !yAccepted) {
        if (!xAccepted)
            m_inFlightPVs.remove(xPV);
        if (!yAccepted)
            m_inFlightPVs.remove(yPV);

        failAndStop(tr("PARAS client rejected %1%2 command")
                    .arg(!xAccepted ? xPV : QString())
                    .arg(!yAccepted ? (xAccepted ? yPV : QString()) : QString()));
        return;
    }

    m_writeTimeout.start();

    // Optimistic target for subsequent repeat calculations. Monitor values
    // remain authoritative and will update the display when IOC monitors arrive.
    m_targetX = x;
    m_targetY = y;
    m_haveTarget = true;
    updateStatus(tr("Command sent"));
    emit positionChanged(m_x, m_y);
}

void ParasMultiKeyWidget::setSteps(double stepX, double stepY)
{
    if (!std::isfinite(stepX) || !std::isfinite(stepY) ||
        stepX <= 0.0 || stepY <= 0.0)
        return;
    m_cfg.stepX = stepX;
    m_cfg.stepY = stepY;
}

/** @brief Release all keys. */
void ParasMultiKeyWidget::clearKeys()
{
    m_heldKeys.clear();
    m_coalesce.stop();
    m_repeat.stop();
}

/** @brief Stop moving. */
void ParasMultiKeyWidget::stop()
{
    clearKeys();
    m_havePending = false;
}

/** @brief Stop and show `message`. */
void ParasMultiKeyWidget::failAndStop(const QString &message)
{
    clearKeys();
    m_havePending = false;
    m_inFlightPVs.clear();      // a late completion is then ignored
    m_writeTimeout.stop();
    m_ready = false;
    m_status->setText(message);
    emit readyChanged(false);
    emit commandError(message);
}

/** @brief Show the readbacks after `prefix`. */
void ParasMultiKeyWidget::updateStatus(const QString &prefix)
{
    if (!m_status)
        return;

    QString state = prefix;
    if (state.isEmpty())
        state = m_ready ? tr("READY") : tr("WAITING");

    const QString pos = QStringLiteral("X %1 %2   Y %3 %4")
        .arg(m_haveX ? QString::number(m_x, 'f', m_cfg.displayPrecision)
                     : QStringLiteral("--"))
        .arg(m_cfg.xUnit)
        .arg(m_haveY ? QString::number(m_y, 'f', m_cfg.displayPrecision)
                     : QStringLiteral("--"))
        .arg(m_cfg.yUnit);

    m_status->setText(state + QStringLiteral("  |  ") + pos);
}
