// SPDX-License-Identifier: LicenseRef-PARAS
#ifndef TRENDVIEW_H
#define TRENDVIEW_H
/**
 * @file trendview.h
 * @brief The loop's last second: adda:TRACE (1000 PV values, one per cycle,
 *        oldest first) against time, -1000 ms .. 0 ms, with the setpoint as a
 *        dashed line.
 *
 * The vertical range follows the data and the setpoint, with a margin, so a
 * step and its overshoot are always in view.
 */
#include <QVariantList>
#include <QVector>
#include <QWidget>
/** @brief A trend of the loop's process value with its setpoint. */
class TrendView : public QWidget
{
    Q_OBJECT
public:
    explicit TrendView(QWidget *parent = nullptr);
    void setTrace(const QVariantList &values);      ///< from ParasPVManager::pvValueChanged
    void setSetpoint(double sp);
protected:
    void paintEvent(QPaintEvent *event) override;
private:
    QVector<double> m_y;
    double m_sp;
};
#endif
