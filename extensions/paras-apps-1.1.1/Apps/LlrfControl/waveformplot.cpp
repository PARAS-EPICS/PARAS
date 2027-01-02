// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file waveformplot.cpp
 * @brief Implementation of waveformplot.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "waveformplot.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>

#include <algorithm>
#include <cmath>

double niceStep(double span, int count)
{
    if (span <= 0 || count <= 0) return 1;
    const double raw = span / count;
    const double mag = std::pow(10.0, std::floor(std::log10(raw)));
    const double f = raw / mag;
    return (f < 1.5 ? 1 : f < 3.5 ? 2 : f < 7.5 ? 5 : 10) * mag;
}

/** @brief A graph titled `t` with the trace colour `trace`. */
WaveformPlot::WaveformPlot(const QString &t, const QColor &trace, QWidget *parent)
    : QWidget(parent), title(t), color(trace)
{
    setMinimumSize(360, 150);
    setMouseTracking(true);
}

void WaveformPlot::setSubtitle(const QString &text) { subtitle = text; update(); }
/** @brief Set the units of the y axis. */
void WaveformPlot::setUnits(const QString &u) { units = u; update(); }
void WaveformPlot::setTimeStep(double us) { dt = us; update(); }
/** @brief Set whether the PV is connected (shown greyed when not). */
void WaveformPlot::setConnected(bool c) { connected = c; update(); }

void WaveformPlot::setReference(double value, bool valid)
{
    ref = value;
    haveRef = valid;
    update();
}

/** @brief Clear the trace. */
void WaveformPlot::clear()
{
    y.clear();
    lo = 0;
    hi = 1;
    shrinkVotes = 0;
    update();
}

/** @brief Show `values` as the trace. */
void WaveformPlot::setData(const QVariantList &values)
{
    y.resize(values.size());
    for (int i = 0; i < values.size(); ++i)
        y[i] = values[i].toDouble();
    rescale();
    update();
}

/** @brief Fit the y range to the data. */
void WaveformPlot::rescale()
{
    if (y.isEmpty()) return;
    double mn = *std::min_element(y.begin(), y.end());
    double mx = *std::max_element(y.begin(), y.end());
    if (haveRef) { mn = std::min(mn, ref); mx = std::max(mx, ref); }
    if (mn < 0 && -mn < 0.03 * mx) mn = 0;           // noise around zero: keep 0 as the floor
    mn = std::min(mn, 0.0);
    if (mx <= mn) mx = mn + 1;
    const double pad = 0.08 * (mx - mn);
    const double step = niceStep(mx - mn + 2 * pad, 5);
    const double newLo = mn < 0 ? std::floor((mn - pad) / step) * step : 0.0;
    const double newHi = std::ceil((mx + pad) / step) * step;
    if (newHi > hi || newLo < lo) {                  // grow at once
        hi = newHi; lo = newLo; shrinkVotes = 0;
    } else if (newHi < 0.6 * hi || newLo > lo * 0.6) {
        if (++shrinkVotes >= 5) { hi = newHi; lo = newLo; shrinkVotes = 0; }
    } else {
        shrinkVotes = 0;
    }
}

/** @brief The area inside the axes. */
QRectF WaveformPlot::plotRect() const
{
    return QRectF(62, 28, width() - 74, height() - 58);
}

/** @brief Draw axes, trace and the cursor readout. */
void WaveformPlot::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor("#0d1117"));
    const QRectF r = plotRect();
    const QString u = units.isEmpty() ? QString() : " (" + units + ")";
    p.setPen(QColor("#e6edf3"));
    QFont bold = p.font();
    bold.setBold(true);
    p.setFont(bold);
    p.drawText(QPointF(8, 18), title + u + (subtitle.isEmpty() ? QString() : "  -  " + subtitle));
    p.setFont(font());

    const int n = y.size();
    const double xSpan = n > 1 ? (dt > 0 ? dt * (n - 1) : n - 1) : 1;
    // grid and tick labels
    p.setPen(QPen(QColor("#30363d"), 1));
    p.drawRect(r);
    const double ys = niceStep(hi - lo, 5);
    for (double v = std::ceil(lo / ys) * ys; v <= hi + ys * 1e-6; v += ys) {
        const double py = r.bottom() - r.height() * (v - lo) / (hi - lo);
        p.setPen(QPen(QColor("#30363d"), 1));
        p.drawLine(QPointF(r.left(), py), QPointF(r.right(), py));
        p.setPen(QColor("#8b949e"));
        p.drawText(QRectF(0, py - 8, r.left() - 6, 16), Qt::AlignRight | Qt::AlignVCenter,
                   QString::number(v, 'g', 4));
    }
    const double xs = niceStep(xSpan, 8);
    for (double v = 0; v <= xSpan + xs * 1e-6; v += xs) {
        const double px = r.left() + r.width() * v / xSpan;
        p.setPen(QPen(QColor("#30363d"), 1));
        p.drawLine(QPointF(px, r.top()), QPointF(px, r.bottom()));
        p.setPen(QColor("#8b949e"));
        p.drawText(QRectF(px - 40, r.bottom() + 2, 80, 16), Qt::AlignHCenter | Qt::AlignTop,
                   QString::number(v, 'g', 4));
    }
    p.drawText(QRectF(r.right() - 120, r.bottom() + 14, 120, 16), Qt::AlignRight,
               dt > 0 ? QString("time (us)") : QString("sample"));

    if (!connected || n < 2) {
        p.setPen(QColor("#8b949e"));
        p.drawText(r, Qt::AlignCenter, connected ? QString("no data") : QString("not connected"));
        return;
    }

    // trace: min/max per pixel column when there are more samples than pixels
    auto toY = [&](double v) { return r.bottom() - r.height() * (std::max(lo, std::min(hi, v)) - lo) / (hi - lo); };
    QPolygonF line;
    const int cols = std::max(1, static_cast<int>(r.width()));
    if (n > 2 * cols) {
        for (int c = 0; c < cols; ++c) {
            const int a = static_cast<int>(static_cast<long long>(c) * n / cols);
            const int b = std::max(a + 1, static_cast<int>(static_cast<long long>(c + 1) * n / cols));
            double mn = y[a], mx = y[a];
            for (int i = a; i < b && i < n; ++i) { mn = std::min(mn, y[i]); mx = std::max(mx, y[i]); }
            line << QPointF(r.left() + c, toY(mn)) << QPointF(r.left() + c, toY(mx));
        }
    } else {
        for (int i = 0; i < n; ++i)
            line << QPointF(r.left() + r.width() * i / (n - 1), toY(y[i]));
    }
    p.setPen(QPen(color, 1.3));
    p.drawPolyline(line);

    if (haveRef) {
        QPen dash(QColor("#ff6b6b"), 1, Qt::DashLine);
        p.setPen(dash);
        p.drawLine(QPointF(r.left(), toY(ref)), QPointF(r.right(), toY(ref)));
        p.drawText(QPointF(r.right() - 90, toY(ref) - 4), "setpoint " + QString::number(ref, 'g', 4));
    }

    const double peak = *std::max_element(y.begin(), y.end());
    p.setPen(QColor("#e6edf3"));
    p.drawText(QRectF(r.right() - 220, 4, 220, 18), Qt::AlignRight,
               QString("peak %1%2").arg(QString::number(peak, 'g', 4), units.isEmpty() ? QString() : " " + units));

    if (cursorX >= r.left() && cursorX <= r.right()) {
        const int i = std::min(n - 1, std::max(0, static_cast<int>((cursorX - r.left()) / r.width() * (n - 1) + 0.5)));
        p.setPen(QPen(QColor("#c9d1d9"), 1, Qt::DotLine));
        p.drawLine(QPointF(cursorX, r.top()), QPointF(cursorX, r.bottom()));
        const QString t = dt > 0 ? QString("t %1 us").arg(QString::number(i * dt, 'f', 2))
                                 : QString("sample %1").arg(i);
        p.setPen(QColor("#ffd866"));
        p.drawText(QPointF(r.left() + 6, r.top() + 14),
                   t + QString("   %1%2").arg(QString::number(y[i], 'g', 5),
                                              units.isEmpty() ? QString() : " " + units));
    }
}

/** @brief Move the cursor readout. */
void WaveformPlot::mouseMoveEvent(QMouseEvent *event)
{
    cursorX = event->pos().x();
    update();
}

/** @brief Hide the cursor readout. */
void WaveformPlot::leaveEvent(QEvent *)
{
    cursorX = -1;
    update();
}
