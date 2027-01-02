// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file waveformview.cpp
 * @brief Implementation of waveformview.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "waveformview.h"

#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QPolygonF>

#include <algorithm>

/** @brief A graph titled `title` with y units `units`. */
WaveformView::WaveformView(const QString &title, const QString &units, QWidget *parent)
    : QWidget(parent), m_title(title), m_units(units)
{
    setMinimumSize(520, 220);
}

void WaveformView::setData(const QVariantList &values)
{
    m_y.clear();
    m_y.reserve(values.size());
    for (const QVariant &v : values)
        m_y.append(v.toDouble());
    update();                                        // repaint on the GUI thread
}

void WaveformView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor("#0c1220"));
    const QRectF plot(48, 24, width() - 60, height() - 48);
    p.setPen(QPen(QColor("#2c3854"), 1));
    p.drawRect(plot);
    p.setPen(QColor("#c9d1de"));
    p.drawText(QPointF(8, 16), m_title + (m_units.isEmpty() ? QString() : " (" + m_units + ")"));
    if (m_y.size() < 2)
        return;
    const double lo = *std::min_element(m_y.begin(), m_y.end());
    double hi = *std::max_element(m_y.begin(), m_y.end());
    if (hi <= lo)
        hi = lo + 1;
    QPolygonF line;
    for (int i = 0; i < m_y.size(); ++i)
        line << QPointF(plot.left() + plot.width() * i / (m_y.size() - 1),
                        plot.bottom() - plot.height() * (m_y[i] - lo) / (hi - lo));
    p.setPen(QPen(QColor("#e7b54d"), 1.5));
    p.drawPolyline(line);
    p.setPen(QColor("#8a95ab"));
    p.drawText(QPointF(4, plot.top() + 10), QString::number(hi, 'g', 3));
    p.drawText(QPointF(4, plot.bottom()), QString::number(lo, 'g', 3));
}
