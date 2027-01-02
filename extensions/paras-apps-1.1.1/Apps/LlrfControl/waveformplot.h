// SPDX-License-Identifier: LicenseRef-PARAS
#ifndef WAVEFORMPLOT_H
#define WAVEFORMPLOT_H
/**
 * @file waveformplot.h
 * @brief One waveform graph: grid, time axis (us, from the time-per-sample PV,
 *        or samples), y autoscaled (grows at once, shrinks only after the trace
 *        has stayed smaller for a few updates), optional dashed reference line,
 *        peak readout, and a cursor readout under the mouse.
 */
#include <QColor>
#include <QString>
#include <QVariantList>
#include <QVector>
#include <QWidget>

/** @brief A simple waveform graph with a cursor readout. */
class WaveformPlot : public QWidget
{
    Q_OBJECT
public:
    WaveformPlot(const QString &title, const QColor &trace, QWidget *parent = nullptr);
    void setSubtitle(const QString &text);          ///< cavity name
    void setUnits(const QString &units);
    void setData(const QVariantList &values);
    void setTimeStep(double us);                    ///< <= 0: x axis in samples
    void setReference(double value, bool valid);    ///< dashed line
    void setConnected(bool connected);
    void clear();

protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QRectF plotRect() const;
    void rescale();
    QString title, subtitle, units;
    QColor color;
    QVector<double> y;
    double dt = 0, ref = 0, lo = 0, hi = 1;
    bool haveRef = false, connected = false;
    int shrinkVotes = 0;
    int cursorX = -1;
};

/**
 * @brief Round numbers for an axis: step for about `count` intervals over span.
 */
double niceStep(double span, int count);

#endif
