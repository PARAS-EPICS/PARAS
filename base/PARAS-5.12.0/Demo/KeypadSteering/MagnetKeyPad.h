/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file MagnetKeyPad.h
 * @brief Two-key steering for an X/Y steerer pair, as the old Linux software did:
 *   z = Down X, x = Up X, . = Down Y, / = Up Y   (any two keys together)
 *
 * The held keys become ONE PVA put to a PARAS group PV, e.g.
 *   MAG01:XY  { double x; double y; }   (info(Q:group) on MAG01:X:SetI_con and
 *                                        MAG01:Y:SetI_con, Demo/KeypadSteering)
 * PARAS writes the members in +putorder, so X and Y go to the two supplies
 * back to back from a single client request.
 *
 * Install as an event filter on the main window, so the keys work whatever
 * QE widget has focus, but NOT while the operator is typing in a text field:
 *
 *   auto* pad = new MagnetKeyPad(MagnetKeyPad::Config{}, mainWindow);
 *   mainWindow->installEventFilter(pad);       // keys
 *   statusBar()->addWidget(pad->statusLabel()); // optional readback display
 *
 * Requires: Qt 5.15 / Qt 6 Widgets, PVXS client library.
 */

#pragma once

#include <QObject>
#include <QWidget>
#include <QApplication>
#include <QTimer>
#include <QSet>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QTextEdit>
#include <QPlainTextEdit>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QMutex>
#include <algorithm>
#include <memory>

#include <pvxs/client.h>
#include <pvxs/data.h>

/**
 * @brief Steers a magnet with the keyboard: keys held on the window move the X
 *        and Y setpoints of a PARAS group PV (written together in one put, with
 *        pvxs).
 */
class MagnetKeyPad : public QObject
{
    Q_OBJECT
public:
    struct Config {
        QString pvName = "MAG01:XY";     // PARAS group PV (x, y leaves, +type plain)
        // Key bindings, matching the old Linux software.
        // Swap within a pair if the old software used the opposite direction.
        int keyDownX = Qt::Key_Z;
        int keyUpX   = Qt::Key_X;
        int keyDownY = Qt::Key_Period;
        int keyUpY   = Qt::Key_Slash;
        // SetI_con is in mA (Danfysik DA 0 units).
        double stepX = 100;              // mA per step (0.1 A)
        double stepY = 100;
        double minX = 0, maxX = 100000;  // mA; client-side clamp, keep DRVL/DRVH on the IOC too
        double minY = 0, maxY = 100000;
        int coalesceMs = 40;             // window that merges "simultaneous" presses
        int repeatMs   = 200;            // step rate while keys are held
    };

    /** @brief Keys and timing from `cfg`, filtering the keys of `window`. */
    explicit MagnetKeyPad(const Config& cfg, QWidget* window)
        : QObject(window), cfg_(cfg), window_(window),
          ctxt_(pvxs::client::Context::fromEnv())
    {
        status_ = new QLabel("Waiting for " + cfg_.pvName + " ...", window);

        coalesce_.setSingleShot(true);
        coalesce_.setInterval(cfg_.coalesceMs);
        connect(&coalesce_, &QTimer::timeout, this, &MagnetKeyPad::fireStep);

        repeat_.setInterval(cfg_.repeatMs);
        connect(&repeat_, &QTimer::timeout, this, &MagnetKeyPad::fireStep);

        // Window deactivated (another app, a dialog): drop all held keys,
        // because their release events will never reach us.
        connect(qApp, &QApplication::applicationStateChanged, this,
                [this](Qt::ApplicationState s) { if(s != Qt::ApplicationActive) clearKeys(); });

        monitor_ = ctxt_.monitor(cfg_.pvName.toStdString())
            .maskConnected(true)
            .maskDisconnected(false)
            .event([this](pvxs::client::Subscription& sub) {
                try {
                    while (auto v = sub.pop()) {
                        const double x = v["x"].as<double>();
                        const double y = v["y"].as<double>();
                        {
                            QMutexLocker l(&lock_);
                            curX_ = x; curY_ = y; haveValue_ = true;
                        }
                        QMetaObject::invokeMethod(this, [this, x, y] {
                            status_->setText(QString("X = %1 A   Y = %2 A")
                                .arg(x / 1000.0, 0, 'f', 3).arg(y / 1000.0, 0, 'f', 3));
                        }, Qt::QueuedConnection);
                    }
                } catch (std::exception& e) {
                    const QString msg = QString("%1 disconnected: %2").arg(cfg_.pvName, e.what());
                    { QMutexLocker l(&lock_); haveValue_ = false; }
                    QMetaObject::invokeMethod(this, [this, msg] {
                        status_->setText(msg);
                        clearKeys();
                    }, Qt::QueuedConnection);
                }
            })
            .exec();
    }

    /** @brief The status line to show in the window. */
    QLabel* statusLabel() const { return status_; }

protected:
    /**
     * @brief Key presses and releases of the window; focus loss releases every
     *        key.
     */
    bool eventFilter(QObject* obj, QEvent* ev) override
    {
        if (ev->type() == QEvent::WindowDeactivate) { clearKeys(); return false; }
        if (ev->type() != QEvent::KeyPress && ev->type() != QEvent::KeyRelease &&
            ev->type() != QEvent::ShortcutOverride)
            return QObject::eventFilter(obj, ev);

        auto* ke = static_cast<QKeyEvent*>(ev);
        if (!isOurKey(ke->key()) || typingInTextField())
            return QObject::eventFilter(obj, ev);

        if (ev->type() == QEvent::ShortcutOverride) { ke->accept(); return true; }
        if (ke->isAutoRepeat()) return true;            // we repeat ourselves

        if (ev->type() == QEvent::KeyPress) {
            held_.insert(ke->key());
            if (!coalesce_.isActive() && !repeat_.isActive())
                coalesce_.start();
        } else {
            held_.remove(ke->key());
            if (held_.isEmpty()) { repeat_.stop(); coalesce_.stop(); }
        }
        return true;                                    // consumed
    }

private slots:
    /** @brief One step for the keys held. */
    void fireStep()
    {
        if (held_.isEmpty()) { repeat_.stop(); return; }

        const int dx = (held_.contains(cfg_.keyUpX)   ? 1 : 0)
                     - (held_.contains(cfg_.keyDownX) ? 1 : 0);
        const int dy = (held_.contains(cfg_.keyUpY)   ? 1 : 0)
                     - (held_.contains(cfg_.keyDownY) ? 1 : 0);

        if (dx != 0 || dy != 0) step(dx, dy);           // UpX+DownX => dx = 0
        if (!repeat_.isActive()) repeat_.start();
    }

private:
    /** @brief True for one of the four steering keys. */
    bool isOurKey(int k) const {
        return k == cfg_.keyUpX || k == cfg_.keyDownX ||
               k == cfg_.keyUpY || k == cfg_.keyDownY;
    }

    /**
     * @brief 'x', 'z', '.', '/' are ordinary characters: never steer while the
     *        operator is typing into a QELineEdit, spin box, etc.
     */
    static bool typingInTextField() {
        QWidget* w = QApplication::focusWidget();
        if (!w) return false;
        if (auto* le = qobject_cast<QLineEdit*>(w)) return !le->isReadOnly();
        if (auto* te = qobject_cast<QTextEdit*>(w)) return !te->isReadOnly();
        if (auto* pe = qobject_cast<QPlainTextEdit*>(w)) return !pe->isReadOnly();
        if (qobject_cast<QAbstractSpinBox*>(w)) return true;
        if (auto* cb = qobject_cast<QComboBox*>(w)) return cb->isEditable();
        return false;
    }

    /** @brief Release every key and stop the timers. */
    void clearKeys() {
        held_.clear();
        repeat_.stop();
        coalesce_.stop();
    }

    /**
     * @brief Compute the new absolute target and send it.
     *
     * If a put is still in flight (the RS-232 adapters are slow), do NOT queue
     * another one: remember the target and send only the latest when the put
     * completes.
     */
    void step(int dx, int dy)
    {
        {
            QMutexLocker l(&lock_);
            if (!haveValue_) return;                    // never move blind
            const double baseX = havePending_ ? pendX_ : curX_;
            const double baseY = havePending_ ? pendY_ : curY_;
            pendX_ = std::clamp(baseX + dx * cfg_.stepX, cfg_.minX, cfg_.maxX);
            pendY_ = std::clamp(baseY + dy * cfg_.stepY, cfg_.minY, cfg_.maxY);
            havePending_ = true;
            if (inFlight_) return;                      // sent when current put ends
        }
        sendPending();
    }

    /** @brief Send the queued setpoints, one put at a time. */
    void sendPending()
    {
        double x, y;
        {
            QMutexLocker l(&lock_);
            if (!havePending_) { inFlight_ = false; return; }
            x = pendX_; y = pendY_;
            havePending_ = false;
            inFlight_ = true;
        }

        // ONE request carrying BOTH leaves of the group PV.
        putOp_ = ctxt_.put(cfg_.pvName.toStdString())
            .set("x", x)
            .set("y", y)
            .result([this](pvxs::client::Result&& r) {
                QString err;
                try { r(); } catch (std::exception& e) { err = e.what(); }
                QMetaObject::invokeMethod(this, [this, err] {
                    if (!err.isEmpty()) {
                        { QMutexLocker l(&lock_); inFlight_ = false; havePending_ = false; }
                        status_->setText("Put failed: " + err);
                        clearKeys();                    // stop stepping on error
                        return;
                    }
                    sendPending();                      // latest target, if any
                }, Qt::QueuedConnection);
            })
            .exec();
    }

    Config cfg_;
    QWidget* window_;
    pvxs::client::Context ctxt_;
    std::shared_ptr<pvxs::client::Subscription> monitor_;
    std::shared_ptr<pvxs::client::Operation> putOp_;

    QSet<int> held_;
    QTimer coalesce_, repeat_;
    QLabel* status_ = nullptr;

    QMutex lock_;
    double curX_ = 0, curY_ = 0;
    double pendX_ = 0, pendY_ = 0;
    bool haveValue_ = false, havePending_ = false, inFlight_ = false;
};
