/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ParasMultiKeyWidget.h
 * @brief ParasMultiKeyWidget implementation: keys held on the event target move
 *        the X and Y setpoints by a step (both axes at once if both are held);
 *        a held key repeats every repeatMs, writes are coalesced (coalesceMs),
 *        and a write not confirmed within writeTimeoutMs stops the motion with
 *        an error.
 */
#pragma once

#include <QWidget>
#include <QSet>
#include <QTimer>
#include <QLabel>
#include <QString>
#include <QVariant>
#include <QPointer>
#include "../Core/ParasQtGlobal.h"

class ParasPVManager;

/**
 * @brief Protocol-independent two-axis multi-key widget.
 *
 * The widget uses the existing ParasPVManager API:
 *   registerPV(), writePV()
 *   pvValueChanged(), pvConnectionChanged(), pvWriteCompleted()
 *
 * It does NOT create a PVXS or CA context itself. Protocol/provider selection
 * remains the responsibility of the native PARAS client configuration.
 *
 * Each axis has a scalar command PV and a scalar readback PV. The two writes
 * are issued as two native PARAS client puts; they are not an atomic group put.
 */
class PARASQT_EXPORT ParasMultiKeyWidget : public QWidget
{
    Q_OBJECT
public:
    struct Config {
        QString xCommandPV;
        QString yCommandPV;
        QString xReadbackPV;
        QString yReadbackPV;

        int keyDownX = Qt::Key_Z;
        int keyUpX   = Qt::Key_X;
        int keyDownY = Qt::Key_Period;
        int keyUpY   = Qt::Key_Slash;

        double stepX = 0.1;
        double stepY = 0.1;
        double minX = 0.0;
        double maxX = 10.0;
        double minY = 0.0;
        double maxY = 10.0;

        int coalesceMs = 40;
        int repeatMs = 200;
        // A put that has not completed after this long stops jogging
        // (an IOC or link that hangs without disconnecting).
        int writeTimeoutMs = 3000;

        QString xUnit = "A";
        QString yUnit = "A";
        int displayPrecision = 3;
    };

    explicit ParasMultiKeyWidget(ParasPVManager *manager,
                                 const Config &config,
                                 QWidget *eventTarget,
                                 QWidget *parent = nullptr);
    ~ParasMultiKeyWidget() override;

    QLabel *statusLabel() const;
    bool isReady() const;

    void stop();

    /**
     * @brief Change the jog step at run time (PV units).
     *
     * A jog in progress continues with the new step from its next repeat.
     */
    void setSteps(double stepX, double stepY);

    // A disabled widget (QWidget::setEnabled(false)) ignores the keys and
    // ends any jog: use it as an "arm steering" switch.

signals:
    void positionChanged(double x, double y);
    void commandError(const QString &message);
    void readyChanged(bool ready);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
    void fireStep();
    void onPVValueChanged(const QString &pv, const QVariant &value);
    void onPVConnectionChanged(const QString &pv, bool connected);
    void onPVWriteCompleted(const QString &pv, bool success,
                            const QString &message);

private:
    bool isOurKey(int key) const;
    bool typingInTextField() const;
    void clearKeys();
    void updateStatus(const QString &prefix = QString());
    void sendPending();
    void failAndStop(const QString &message);
    void evaluateReady();
    void seedFromManager();
    bool isIdle() const;
    static bool toDouble(const QVariant &value, double *out);

    ParasPVManager *m_manager = nullptr;
    Config m_cfg;
    QPointer<QWidget> m_eventTarget;
    QLabel *m_status = nullptr;

    QTimer m_coalesce;
    QTimer m_repeat;
    QTimer m_writeTimeout;
    QSet<int> m_heldKeys;
    QSet<QString> m_inFlightPVs;
    QSet<QString> m_connectedPVs;

    double m_x = 0.0;
    double m_y = 0.0;
    double m_pendingX = 0.0;
    double m_pendingY = 0.0;
    double m_targetX = 0.0;
    double m_targetY = 0.0;

    bool m_haveTarget = false;
    bool m_haveX = false;
    bool m_haveY = false;
    bool m_havePending = false;
    bool m_ready = false;
};
