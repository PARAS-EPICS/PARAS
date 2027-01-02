// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file metergauge.cpp
 * @brief Implementation of metergauge.h (see the header).
 */
#include "metergauge.h"
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QBrush>
#include <QFont>
#include <QFontMetrics>
#include <QRectF>
#include <QPointF>
#include <QLineF>
#include <QtMath>
#include <cmath>

namespace {
const QColor kPanel(0xd8, 0xf8, 0xd8);       ///< light green (as on the LEHIPA console)
const QColor kPanelBorder(0x2e, 0x8b, 0x57);  ///< sea green
const QColor kScale(0x30, 0x30, 0x30);
const QColor kNeedle(0x1a, 0x1a, 0xa0);
const QColor kHigh(0xd0, 0x20, 0x20);
}

/** @brief A circular gauge 0..100. */
MeterGauge::MeterGauge(QWidget *parent)
    : QWidget(parent), m_type(Circular), m_low(0), m_high(100), m_major(-1), m_minor(-1),
      m_value(0), m_valid(false), m_hasValue(false), m_logMode(-1)
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

/** @brief Set the type. */
void MeterGauge::setType(Type t) { m_type = t; update(); }

/** @brief Set the range (high must be above low). */
void MeterGauge::setRange(double low, double high)
{
    if (!(high > low)) return;
    m_low = low;
    m_high = high;
    update();
}

void MeterGauge::setMajorInterval(double v) { m_major = v; update(); }
void MeterGauge::setMinorInterval(double v) { m_minor = v; update(); }
/** @brief Set the unit. */
void MeterGauge::setUnit(const QString &u) { m_unit = u; update(); }
void MeterGauge::setLogScale(bool on) { m_logMode = on ? 1 : 0; update(); }

/**
 * @brief True for a logarithmic linear scale: forced, or automatic when the
 *        range covers 3 decades.
 */
bool MeterGauge::isLogScale() const
{
    if (m_type != Linear) return false;
    if (m_logMode >= 0) return m_logMode == 1 && m_low > 0;
    return m_low > 0 && m_high / m_low >= 1000.0;
}

/** @brief Show `v`. */
void MeterGauge::setValue(double v)
{
    m_value = v;
    m_hasValue = true;
    m_valid = true;
    update();
}

void MeterGauge::setValid(bool valid) { m_valid = valid; update(); }
/** @brief Show no value. */
void MeterGauge::clear() { m_hasValue = false; m_valid = false; update(); }

/** @brief 220 x 120. */
QSize MeterGauge::sizeHint() const { return QSize(220, 120); }
/** @brief 100 x 55. */
QSize MeterGauge::minimumSizeHint() const { return QSize(100, 55); }

/** @brief A 1-2-5 step giving about `targetTicks` ticks over `span`. */
double MeterGauge::niceStep(double span, int targetTicks)
{
    if (span <= 0 || targetTicks <= 0) return 1;
    const double raw = span / targetTicks;
    const double mag = std::pow(10.0, std::floor(std::log10(raw)));
    const double n = raw / mag;
    const double nice = n < 1.5 ? 1 : n < 3 ? 2 : n < 7 ? 5 : 10;
    return nice * mag;
}

/** @brief The major tick step. */
double MeterGauge::majorStep() const
{
    const double span = m_high - m_low;
    if (m_major > 0 && span / m_major <= 20) return m_major;
    return niceStep(span, 5);
}

/** @brief The minor tick step. */
double MeterGauge::minorStep() const
{
    const double maj = majorStep();
    if (m_minor > 0 && m_minor < maj && maj / m_minor <= 10) return m_minor;
    return maj / 5.0;
}

double MeterGauge::fraction(double v) const
{
    if (isLogScale()) {
        if (v <= 0) return 0;
        const double f = (std::log10(v) - std::log10(m_low)) / (std::log10(m_high) - std::log10(m_low));
        return qBound(0.0, f, 1.0);
    }
    return qBound(0.0, (v - m_low) / (m_high - m_low), 1.0);
}

/** @brief A tick label (exponent form for very small or large values). */
QString MeterGauge::tickText(double v)
{
    const double a = std::fabs(v);
    if (a != 0 && (a < 1e-2 || a >= 1e5)) return QString::number(v, 'e', 0);
    return QString::number(v, 'g', 4);
}

/** @brief Draw the gauge. */
void MeterGauge::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
    p.setPen(QPen(kPanelBorder, 1.5));
    p.setBrush(isEnabled() ? kPanel : QColor(0xe8, 0xe8, 0xe8));
    p.drawRect(r);
    if (m_type == Circular) paintCircular(p, r.adjusted(4, 4, -4, -4));
    else paintLinear(p, r.adjusted(6, 4, -6, -4));
}

/** @brief Draw a 240-degree dial. */
void MeterGauge::paintCircular(QPainter &p, const QRectF &area)
{
    // 240-degree dial, centred, using as much of the panel as fits.
    const double startDeg = 210.0, spanDeg = -240.0;   // Qt angles: 0 = 3 o'clock, CCW positive
    const double radius = qMin(area.width() / 2.0, area.height() / 1.6) - 2;
    if (radius < 10) return;
    const QPointF c(area.center().x(), area.top() + radius + 4);

    QFont f = font();
    f.setPixelSize(qMax(8, int(radius / 5)));
    p.setFont(f);
    const QFontMetrics fm(f);

    // arc
    const QRectF arc(c.x() - radius, c.y() - radius, 2 * radius, 2 * radius);
    p.setPen(QPen(kScale, 1.4));
    p.setBrush(Qt::NoBrush);
    p.drawArc(arc, int(startDeg * 16), int(spanDeg * 16));
    // top 10 % in red
    p.setPen(QPen(kHigh, 3));
    p.drawArc(arc.adjusted(2, 2, -2, -2), int((startDeg + spanDeg * 0.9) * 16), int(spanDeg * 0.1 * 16));

    auto angleAt = [&](double v) { return qDegreesToRadians(startDeg + spanDeg * fraction(v)); };
    auto pointAt = [&](double a, double rr) { return QPointF(c.x() + rr * std::cos(a), c.y() - rr * std::sin(a)); };

    const double maj = majorStep(), mnr = minorStep();
    p.setPen(QPen(kScale, 1));
    const double first = std::ceil(m_low / mnr - 1e-9) * mnr;
    for (double v = first; v <= m_high + mnr * 1e-6; v += mnr) {
        const double a = angleAt(v);
        p.drawLine(pointAt(a, radius), pointAt(a, radius - radius * 0.07));
    }
    const double firstMaj = std::ceil(m_low / maj - 1e-9) * maj;
    for (double v = firstMaj; v <= m_high + maj * 1e-6; v += maj) {
        const double a = angleAt(v);
        p.setPen(QPen(kScale, 1.6));
        p.drawLine(pointAt(a, radius), pointAt(a, radius - radius * 0.15));
        const QString t = tickText(std::fabs(v) < maj * 1e-9 ? 0.0 : v);
        const QPointF tp = pointAt(a, radius - radius * 0.32);
        const QRectF tr(tp.x() - fm.horizontalAdvance(t) / 2.0 - 1, tp.y() - fm.height() / 2.0,
                        fm.horizontalAdvance(t) + 2, fm.height());
        p.drawText(tr, Qt::AlignCenter, t);
    }

    // unit under the hub
    if (!m_unit.isEmpty()) {
        QFont uf = f;
        uf.setBold(true);
        p.setFont(uf);
        p.drawText(QRectF(c.x() - radius, c.y() + radius * 0.12, 2 * radius, fm.height() + 2),
                   Qt::AlignHCenter | Qt::AlignTop, m_unit);
        p.setFont(f);
    }

    // needle
    if (m_hasValue && m_valid) {
        const double a = angleAt(m_value);
        const bool over = m_value > m_high || m_value < m_low;
        p.setPen(QPen(over ? kHigh : kNeedle, 2.2, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(c, pointAt(a, radius * 0.86));
    }
    p.setPen(Qt::NoPen);
    p.setBrush(kScale);
    p.drawEllipse(c, radius * 0.06 + 1, radius * 0.06 + 1);
}

/** @brief Draw a linear scale. */
void MeterGauge::paintLinear(QPainter &p, const QRectF &area)
{
    QFont f = font();
    f.setPixelSize(qBound(8, int(area.height() / 6), 12));
    p.setFont(f);
    const QFontMetrics fm(f);
    const double y = area.top() + area.height() * 0.45;
    const double x0 = area.left() + 4, x1 = area.right() - 4;
    auto xAt = [&](double v) { return x0 + (x1 - x0) * fraction(v); };

    p.setPen(QPen(kScale, 1.4));
    p.drawLine(QPointF(x0, y), QPointF(x1, y));
    p.setPen(QPen(kHigh, 3));
    p.drawLine(QPointF(x0 + (x1 - x0) * 0.9, y - 2), QPointF(x1, y - 2));

    p.setPen(QPen(kScale, 1));
    if (isLogScale()) {
        const int d0 = int(std::floor(std::log10(m_low) + 1e-9));
        const int d1 = int(std::ceil(std::log10(m_high) - 1e-9));
        const int every = qMax(1, (d1 - d0) / 6);
        for (int d = d0; d <= d1; ++d) {
            for (int k = 1; k <= 9; ++k) {
                const double v = k * std::pow(10.0, d);
                if (v < m_low * 0.999 || v > m_high * 1.001) continue;
                const double x = xAt(v);
                const bool major = (k == 1);
                p.drawLine(QPointF(x, y), QPointF(x, y + (major ? 9 : 4)));
                if (major && (d - d0) % every == 0) {
                    const QString t = QString("1e%1").arg(d);
                    p.drawText(QRectF(x - 30, y + 10, 60, fm.height()), Qt::AlignHCenter | Qt::AlignTop, t);
                }
            }
        }
    } else {
        const double maj = majorStep(), mnr = minorStep();
        for (double v = std::ceil(m_low / mnr - 1e-9) * mnr; v <= m_high + mnr * 1e-6; v += mnr) {
            const double x = xAt(v);
            p.drawLine(QPointF(x, y), QPointF(x, y + 4));
        }
        for (double v = std::ceil(m_low / maj - 1e-9) * maj; v <= m_high + maj * 1e-6; v += maj) {
            const double x = xAt(v);
            p.drawLine(QPointF(x, y), QPointF(x, y + 9));
            p.drawText(QRectF(x - 30, y + 10, 60, fm.height()), Qt::AlignHCenter | Qt::AlignTop,
                       tickText(std::fabs(v) < maj * 1e-9 ? 0.0 : v));
        }
    }
    if (!m_unit.isEmpty()) {
        QFont uf = f;
        uf.setBold(true);
        p.setFont(uf);
        p.drawText(QRectF(area.left(), area.bottom() - fm.height() - 1, area.width(), fm.height()),
                   Qt::AlignHCenter, m_unit);
    }
    if (m_hasValue && m_valid) {
        const double x = xAt(m_value);
        const bool over = m_value > m_high || m_value < m_low;
        QPainterPath tri;
        tri.moveTo(x, y - 1);
        tri.lineTo(x - 6, y - 12);
        tri.lineTo(x + 6, y - 12);
        tri.closeSubpath();
        p.setPen(Qt::NoPen);
        p.setBrush(over ? kHigh : kNeedle);
        p.drawPath(tri);
    }
}
