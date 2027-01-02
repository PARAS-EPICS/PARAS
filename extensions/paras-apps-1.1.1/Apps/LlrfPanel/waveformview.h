// SPDX-License-Identifier: LicenseRef-PARAS
#ifndef WAVEFORMVIEW_H
#define WAVEFORMVIEW_H
/**
 * @file waveformview.h
 * @brief A minimal waveform plot: one array PV, drawn as a line, autoscaled.
 */
#include <QVariantList>
#include <QVector>
#include <QWidget>

/** @brief A waveform graph. */
class WaveformView : public QWidget
{
    Q_OBJECT
public:
    explicit WaveformView(const QString &title, const QString &units, QWidget *parent = nullptr);
    void setData(const QVariantList &values);      ///< from ParasPVManager::pvValueChanged

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString m_title, m_units;
    QVector<double> m_y;
};
#endif
