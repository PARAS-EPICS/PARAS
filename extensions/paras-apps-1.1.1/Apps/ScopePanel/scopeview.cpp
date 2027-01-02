// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file scopeview.cpp
 * @brief Implementation of scopeview.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "scopeview.h"
#include <QPainter>
#include <QPen>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>

/** @brief At least 560 x 360. */
ScopeView::ScopeView(QWidget *parent) : QWidget(parent)
{
    setMinimumSize(560, 360);
}

void ScopeView::setTrace(const QVariantList &divisions)
{
    m_y.clear();
    m_y.reserve(divisions.size());
    for (const QVariant &v : divisions)
        m_y.append(v.toDouble());
    update();                                        // repaint on the GUI thread
}

/** @brief Draw the grid and the waveform. */
void ScopeView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor("#0c1220"));
    const QRectF screen(12, 12, width() - 24, height() - 24);
    const double dx = screen.width() / 10.0, dy = screen.height() / 10.0;
    p.setPen(QPen(QColor("#24324f"), 1));
    for (int i = 0; i <= 10; ++i) {                  // the 10 x 10 graticule
        p.drawLine(QPointF(screen.left() + i * dx, screen.top()), QPointF(screen.left() + i * dx, screen.bottom()));
        p.drawLine(QPointF(screen.left(), screen.top() + i * dy), QPointF(screen.right(), screen.top() + i * dy));
    }
    if (m_y.size() < 2)
        return;
    QPolygonF trace;
    for (int i = 0; i < m_y.size(); ++i)
        trace << QPointF(screen.left() + screen.width() * i / (m_y.size() - 1),
                         screen.bottom() - dy * m_y[i]);
    p.setPen(QPen(QColor("#7fe9a0"), 1.5));
    p.drawPolyline(trace);
}
