/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ParasPhaseControlWidget.h
 * @brief ParasPhaseControlWidget: a phase setpoint in degrees (-180 .. 180)
 *        with a slider, jog buttons that repeat while held, and the deviation
 *        between setpoint and readback.
 */
#ifndef PARASPHASECONTROLWIDGET_H
#define PARASPHASECONTROLWIDGET_H
#include "../Core/ParasQtGlobal.h"
#include <QGroupBox>
#include <QString>
#include <QVariant>
class ParasPVManager;
class QSlider; class QLabel; class QDoubleSpinBox; class QTimer; class QComboBox;
/**
 * @brief Phase control: slider, jog and continuous buttons, readback and
 *        deviation.
 */
class PARASQT_EXPORT ParasPhaseControlWidget : public QGroupBox {
    Q_OBJECT
public:
    ParasPhaseControlWidget(ParasPVManager *manager,const QString &commandPV,
        const QString &readbackPV,QWidget *parent=0);
private slots:
    void applySlider(int value);
    void startContinuous(int direction);
    void stopContinuous();
    void repeatJog();
    void onValue(const QString &pv,const QVariant &value);
    void onConnection(const QString &pv,bool connected);
private:
    void sendTarget(double value);
    void jog(int direction);
    void updateDeviation();
    ParasPVManager *m_manager;
    QString m_commandPV,m_readbackPV;
    QSlider *m_slider;
    QLabel *m_command,*m_readback,*m_deviation,*m_connection;
    QDoubleSpinBox *m_step;
    QComboBox *m_rate;
    QTimer *m_timer;
    int m_direction;
    bool m_internal;
    double m_target,m_readbackValue;
    bool m_haveReadback;
};
#endif
