// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file trendview.cpp
 * @brief Implementation of trendview.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "trendview.h"
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>

/** @brief An empty trend. */
TrendView::TrendView(QWidget *parent) : QWidget(parent), m_sp(0.0)
{
    setMinimumSize(600, 360);
}

void TrendView::setTrace(const QVariantList &values)
{
    m_y.clear();
    m_y.reserve(values.size());
    for (const QVariant &v : values)
        m_y.append(v.toDouble());
    update();                                        // repaint on the GUI thread
}

/** @brief Set the setpoint line. */
void TrendView::setSetpoint(double sp)
{
    m_sp = sp;
    update();
}

/** @brief Draw the trace and the setpoint line. */
void TrendView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor("#0c1220"));
    const QRectF plot(64, 12, width() - 76, height() - 40);

    // Vertical range: the data and the setpoint, plus 10 %
    double lo = m_sp, hi = m_sp;
    for (double y : m_y) { if (y < lo) lo = y; if (y > hi) hi = y; }
    if (lo > 0) lo = 0;
    const double span = hi - lo < 100 ? 100 : hi - lo;
    lo -= 0.1 * span; hi += 0.1 * span;
    auto Y = [&](double y) { return plot.bottom() - (y - lo) / (hi - lo) * plot.height(); };

    p.setPen(QPen(QColor("#24324f"), 1));
    for (int i = 0; i <= 10; ++i) {                  // 100 ms per division
        const double x = plot.left() + plot.width() * i / 10.0;
        p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
    }
    p.setPen(QColor("#8a9bbb"));
    for (int i = 0; i <= 4; ++i) {                   // five value labels
        const double v = lo + (hi - lo) * i / 4.0;
        p.drawText(QPointF(4, Y(v) + 4), QString::number(v, 'f', 0));
    }
    p.drawText(QPointF(plot.left(), height() - 6), "-1000 ms");
    p.drawText(QPointF(plot.right() - 40, height() - 6), "now");

    p.setPen(QPen(QColor("#9fb0c8"), 1.5, Qt::DashLine));       // the setpoint
    p.drawLine(QPointF(plot.left(), Y(m_sp)), QPointF(plot.right(), Y(m_sp)));

    if (m_y.size() < 2)
        return;
    QPolygonF trace;
    for (int i = 0; i < m_y.size(); ++i)
        trace << QPointF(plot.left() + plot.width() * i / (m_y.size() - 1), Y(m_y[i]));
    p.setPen(QPen(QColor("#7fe9a0"), 1.5));
    p.drawPolyline(trace);
}
