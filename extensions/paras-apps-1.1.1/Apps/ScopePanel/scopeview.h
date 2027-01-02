// SPDX-License-Identifier: LicenseRef-PARAS
#ifndef SCOPEVIEW_H
#define SCOPEVIEW_H
/**
 * @file scopeview.h
 * @brief An oscilloscope screen: 10 x 10 divisions, one trace in divisions
 *        (0..10), as the scope driver's SCOPE_WAVEFORM gives it.
 *
 * No autoscale: what the driver's volts/div and offset do is what you see.
 */
#include <QVariantList>
#include <QVector>
#include <QWidget>
/** @brief The scope display: graticule and trace. */
class ScopeView : public QWidget
{
    Q_OBJECT
public:
    explicit ScopeView(QWidget *parent = nullptr);
    void setTrace(const QVariantList &divisions);   ///< from ParasPVManager::pvValueChanged
protected:
    void paintEvent(QPaintEvent *event) override;
private:
    QVector<double> m_y;
};
#endif
