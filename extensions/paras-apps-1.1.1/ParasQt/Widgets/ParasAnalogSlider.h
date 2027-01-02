/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARASANALOGSLIDER_H
#define PARASANALOGSLIDER_H
/**
 * @file ParasAnalogSlider.h
 * @brief ParasAnalogSlider: analog setpoint slider on the PARAS native client,
 *        a replacement for QEFramework's QEAnalogSlider with the same layout:
 *
 *     left text            centre text (value EGU)            right text
 *     [====================|==============================]   slider
 *     |    '    '    '    |    '    '    '    |    '    ' ^   axis, readback marker
 *     0                  50                  100
 *
 * and the calls RFControl makes on QEAnalogSlider: setVariableNameProperty,
 * setReadbackNameProperty, setAutoScale, setContinuousWrite,
 * setMajorInterval, setMinorInterval, setValue, getValue, writeNow.
 *
 * Safety: setValue() and writeNow() do nothing until the setpoint PV has
 * delivered its value, so a slider that has not yet connected never writes
 * its initial 0 (or 0 + one step) to the device.
 */
#include "../Core/ParasQtGlobal.h"
#include <QFrame>
#include <QString>
#include <QVariant>

class QLabel;
class QSlider;
class ParasPVManager;
class ParasAnalogSliderAxis;

/**
 * @brief A slider that writes a setpoint PV and shows its readback, with a
 *        scale (as RFControl's sliders).
 */
class PARASQT_EXPORT ParasAnalogSlider : public QFrame
{
    Q_OBJECT
public:
    explicit ParasAnalogSlider(QWidget *parent = nullptr);
    ParasAnalogSlider(ParasPVManager *manager, QWidget *parent = nullptr);

    // ---- QEAnalogSlider-compatible API ----
    void setVariableNameProperty(const QString &pvName);    ///< setpoint (written)
    /** @brief The setpoint PV. */
    QString getVariableNameProperty() const { return m_setPV; }
    void setReadbackNameProperty(const QString &pvName);    ///< readback marker
    /** @brief The readback PV. */
    QString getReadbackNameProperty() const { return m_readbackPV; }
    void setAutoScale(bool on);                              ///< range from DRVL/DRVH, else LOPR/HOPR
    /** @brief True when the range follows the PV's limits. */
    bool getAutoScale() const { return m_autoScale; }
    void setContinuousWrite(bool on);                        ///< write while dragging
    /** @brief True when dragging writes continuously. */
    bool getContinuousWrite() const { return m_continuousWrite; }
    void setMajorInterval(double v);                         ///< <= 0: automatic
    void setMinorInterval(double v);
    void setMinimum(double v);
    void setMaximum(double v);
    /** @brief The low end of the range. */
    double getMinimum() const { return m_min; }
    /** @brief The high end of the range. */
    double getMaximum() const { return m_max; }
    void setPrecision(int digits);                           ///< -1: the PV's PREC
    void setLeftText(const QString &t);
    void setAxisVisible(bool visible);                       ///< tick axis under the slider (default shown)
    void setRightText(const QString &t);

    /** @brief The current value. */
    double getValue() const { return m_value; }
    /** @brief True once the setpoint has a value. */
    bool hasValue() const { return m_haveValue; }            // setpoint value received
    /** @brief True while the setpoint PV is connected. */
    bool isConnected() const { return m_connected; }

public slots:
    void setValue(double value);    ///< move the slider (clamped); no write
    void writeNow();                ///< write the slider value to the setpoint PV

signals:
    void valueChanged(double value);          ///< slider value changed (any cause)
    void written(double value);               ///< a write was sent
    void writeFailed(const QString &message);

private slots:
    void onSliderMoved(int position);
    void onSliderReleased();
    void onPVValue(const QString &pv, const QVariant &value);
    void onPVConnection(const QString &pv, bool connected);
    void onPVDisplay(const QString &pv);
    void onPVWriteCompleted(const QString &pv, bool ok, const QString &message);

private:
    void init();
    void applyAutoScale();
    void showValue();
    int toPosition(double v) const;
    double fromPosition(int p) const;
    bool sendWrite();

    ParasPVManager *m_manager = nullptr;
    QString m_setPV, m_readbackPV;
    QLabel *m_left = nullptr;
    QLabel *m_centre = nullptr;
    QLabel *m_right = nullptr;
    QSlider *m_slider = nullptr;
    ParasAnalogSliderAxis *m_axis = nullptr;

    double m_min = 0.0, m_max = 10.0;
    double m_value = 0.0;
    double m_readback = 0.0;
    bool m_haveValue = false;
    bool m_haveReadback = false;
    bool m_connected = false;
    bool m_autoScale = false;
    bool m_continuousWrite = false;
    bool m_userMoving = false;
    int m_precision = -1;
    static const int kSteps = 10000;
};

#endif // PARASANALOGSLIDER_H
