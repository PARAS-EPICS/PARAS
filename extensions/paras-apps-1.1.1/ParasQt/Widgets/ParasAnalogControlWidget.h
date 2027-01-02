/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ParasAnalogControlWidget.h
 * @brief ParasAnalogControlWidget: a group box for one analog setpoint: spin
 *        box and slider for the command PV, a readback label, and the
 *        connection state.
 *
 * The range and units are given by the caller.
 */
#ifndef PARASANALOGCONTROLWIDGET_H
#define PARASANALOGCONTROLWIDGET_H
#include "../Core/ParasQtGlobal.h"
#include <QGroupBox>
#include <QString>
#include <QVariant>
class ParasPVManager;
class QDoubleSpinBox;
class QSlider;
class QLabel;
class QPushButton;
class QKeyEvent;

/** @brief A setpoint and readback in a group box. */
class PARASQT_EXPORT ParasAnalogControlWidget : public QGroupBox {
    Q_OBJECT
public:
    ParasAnalogControlWidget(ParasPVManager *manager, const QString &title,
        const QString &commandPV, const QString &readbackPV,
        double minimum, double maximum, const QString &unit,
        int decimals=2, QWidget *parent=0);
private slots:
    void applyValue();
    void updateValue(const QString &pv, const QVariant &value);
    void updateConnection(const QString &pv, bool connected);
private:
    ParasPVManager *m_manager;
    QString m_commandPV, m_readbackPV, m_unit;
    QDoubleSpinBox *m_setpoint;
    QSlider *m_slider;
    QLabel *m_readback, *m_connection;
    double m_minimum, m_maximum;
};
#endif
