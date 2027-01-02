// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasAnalogSlider.cpp
 * @brief ParasAnalogSlider implementation (see the header for the layout and
 *        the write-safety rule).
 */
#include "ParasAnalogSlider.h"
#include "../Core/ParasPVManager.h"

#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPolygon>
#include <QSlider>
#include <QVBoxLayout>

#include <cmath>
#include <QPaintEvent>

/* ---- Axis: ticks, labels and the readback marker -------------------------- */

/** @brief The scale under the slider: major and minor ticks with values. */
class ParasAnalogSliderAxis : public QWidget
{
public:
    /** @brief At least 18 pixels high. */
    explicit ParasAnalogSliderAxis(QWidget *parent) : QWidget(parent)
    {
        setMinimumHeight(18);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }
    double min = 0.0, max = 10.0, major = -1.0, minor = -1.0;
    double readback = 0.0;
    bool showReadback = false;
    int margin = 8;           ///< slider handle half width: keeps ticks under the groove ends

    /** @brief A 1-2-5 major step for `range`. */
    static double niceStep(double range)
    {
        if (!(range > 0)) return 1.0;
        const double raw = range / 5.0;
        const double p = std::pow(10.0, std::floor(std::log10(raw)));
        const double f = raw / p;
        return (f < 1.5 ? 1.0 : f < 3.5 ? 2.0 : f < 7.5 ? 5.0 : 10.0) * p;
    }

protected:
    /** @brief Draw the ticks and labels. */
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const int x0 = margin, x1 = width() - margin;
        const double range = max - min;
        if (!(range > 0) || x1 <= x0) return;
        auto xOf = [&](double v) { return x0 + int((v - min) / range * (x1 - x0) + 0.5); };

        const double maj = major > 0 ? major : niceStep(range);
        const double mnr = minor > 0 ? minor : maj / 5.0;
        p.setPen(palette().color(QPalette::WindowText));
        p.drawLine(x0, 1, x1, 1);

        // Minor ticks (bounded: an interval too small for the range is skipped).
        if (range / mnr <= 500)
            for (double v = std::ceil(min / mnr) * mnr; v <= max + mnr * 1e-6; v += mnr)
                p.drawLine(xOf(v), 1, xOf(v), 4);

        QFont f = font();
        f.setPointSizeF(qMax(6.0, f.pointSizeF() - 2));
        p.setFont(f);
        const QFontMetrics fm(f);
        if (range / maj <= 100)
            for (double v = std::ceil(min / maj) * maj; v <= max + maj * 1e-6; v += maj) {
                const double vv = std::fabs(v) < maj * 1e-9 ? 0.0 : v;
                const int x = xOf(vv);
                p.drawLine(x, 1, x, 7);
                const QString t = QString::number(vv, 'g', 6);
                const int w = fm.horizontalAdvance(t);
                p.drawText(qBound(0, x - w / 2, width() - w), 7 + fm.ascent(), t);
            }

        // Readback marker: a small filled triangle under the axis line.
        if (showReadback && readback >= min && readback <= max) {
            const int x = xOf(readback);
            p.setBrush(QColor(0, 0, 200));
            p.setPen(Qt::NoPen);
            p.drawPolygon(QPolygon() << QPoint(x, 2) << QPoint(x - 4, 9) << QPoint(x + 4, 9));
        }
    }
};

/* ---- Slider -------------------------------------------------------------- */

/** @brief A slider on the shared manager. */
ParasAnalogSlider::ParasAnalogSlider(QWidget *parent)
    : QFrame(parent), m_manager(ParasPVManager::shared())
{
    init();
}

/** @brief A slider on `manager` (the shared one if null). */
ParasAnalogSlider::ParasAnalogSlider(ParasPVManager *manager, QWidget *parent)
    : QFrame(parent), m_manager(manager ? manager : ParasPVManager::shared())
{
    init();
}

/** @brief Build the widgets and connect the manager. */
void ParasAnalogSlider::init()
{
    m_left = new QLabel(this);
    m_centre = new QLabel(this);
    m_right = new QLabel(this);
    m_centre->setAlignment(Qt::AlignCenter);
    m_right->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_centre->setStyleSheet(QStringLiteral("color: blue;"));
    QHBoxLayout *texts = new QHBoxLayout;
    texts->setContentsMargins(0, 0, 0, 0);
    texts->addWidget(m_left, 1);
    texts->addWidget(m_centre, 1);
    texts->addWidget(m_right, 1);

    m_slider = new QSlider(Qt::Horizontal, this);
    m_slider->setRange(0, kSteps);
    m_slider->setTracking(true);
    m_slider->setEnabled(false);              // until the setpoint value is known

    m_axis = new ParasAnalogSliderAxis(this);

    QVBoxLayout *v = new QVBoxLayout(this);
    v->setContentsMargins(2, 0, 2, 0);
    v->setSpacing(0);
    v->addLayout(texts);
    v->addWidget(m_slider);
    v->addWidget(m_axis);

    connect(m_slider, &QSlider::sliderMoved, this, &ParasAnalogSlider::onSliderMoved);
    connect(m_slider, &QSlider::sliderPressed, this, [this]() { m_userMoving = true; });
    connect(m_slider, &QSlider::sliderReleased, this, &ParasAnalogSlider::onSliderReleased);
    // Keyboard / page clicks on the slider (not drags): actionTriggered then valueChanged.
    connect(m_slider, &QSlider::actionTriggered, this, [this](int action) {
        if (action == QAbstractSlider::SliderMove || action == QAbstractSlider::SliderNoAction) return;
        QMetaObject::invokeMethod(this, [this]() {
            m_value = fromPosition(m_slider->value());
            showValue();
            emit valueChanged(m_value);
            sendWrite();
        }, Qt::QueuedConnection);
    });

    if (m_manager) {
        connect(m_manager, &ParasPVManager::pvValueChanged, this, &ParasAnalogSlider::onPVValue);
        connect(m_manager, &ParasPVManager::pvConnectionChanged, this, &ParasAnalogSlider::onPVConnection);
        connect(m_manager, &ParasPVManager::pvDisplayChanged, this, &ParasAnalogSlider::onPVDisplay);
        connect(m_manager, &ParasPVManager::pvWriteCompleted, this, &ParasAnalogSlider::onPVWriteCompleted);
    }
    showValue();
}

void ParasAnalogSlider::setVariableNameProperty(const QString &pvName)
{
    m_setPV = pvName.trimmed();
    m_haveValue = false;
    m_connected = false;
    m_slider->setEnabled(false);
    setToolTip(m_setPV);
    if (!m_manager || m_setPV.isEmpty()) return;
    m_manager->registerPV(m_setPV);
    // Already registered elsewhere: take the state the manager has.
    m_connected = m_manager->isConnected(m_setPV);
    if (m_manager->hasDisplay(m_setPV)) onPVDisplay(m_setPV);
    const QVariant v = m_manager->lastValue(m_setPV);
    if (v.isValid()) onPVValue(m_setPV, v);
    showValue();
}

void ParasAnalogSlider::setReadbackNameProperty(const QString &pvName)
{
    m_readbackPV = pvName.trimmed();
    m_haveReadback = false;
    m_axis->showReadback = false;
    if (!m_manager || m_readbackPV.isEmpty()) return;
    m_manager->registerPV(m_readbackPV);
    const QVariant v = m_manager->lastValue(m_readbackPV);
    if (v.isValid()) onPVValue(m_readbackPV, v);
}

void ParasAnalogSlider::setAutoScale(bool on)
{
    m_autoScale = on;
    if (on) applyAutoScale();
}

void ParasAnalogSlider::setContinuousWrite(bool on) { m_continuousWrite = on; }

void ParasAnalogSlider::setMajorInterval(double v) { m_axis->major = v; m_axis->update(); }
/** @brief Set the minor tick interval. */
void ParasAnalogSlider::setMinorInterval(double v) { m_axis->minor = v; m_axis->update(); }

/** @brief Set the low end of the range (finite only). */
void ParasAnalogSlider::setMinimum(double v)
{
    if (!std::isfinite(v)) return;
    m_min = v;
    if (m_max <= m_min) m_max = m_min + 1.0;
    m_axis->min = m_min;
    m_axis->max = m_max;
    m_axis->update();
    m_slider->setValue(toPosition(m_value));
}

/** @brief Set the high end of the range (finite only). */
void ParasAnalogSlider::setMaximum(double v)
{
    if (!std::isfinite(v)) return;
    m_max = v;
    if (m_max <= m_min) m_min = m_max - 1.0;
    m_axis->min = m_min;
    m_axis->max = m_max;
    m_axis->update();
    m_slider->setValue(toPosition(m_value));
}

void ParasAnalogSlider::setPrecision(int digits) { m_precision = digits; showValue(); }
/** @brief Set the text at the left. */
void ParasAnalogSlider::setLeftText(const QString &t) { m_left->setText(t); }
void ParasAnalogSlider::setAxisVisible(bool visible) { m_axis->setVisible(visible); }
/** @brief Set the text at the right. */
void ParasAnalogSlider::setRightText(const QString &t) { m_right->setText(t); }

/** @brief Take the range from the PV's control (or display) limits. */
void ParasAnalogSlider::applyAutoScale()
{
    if (!m_manager || m_setPV.isEmpty() || !m_manager->hasDisplay(m_setPV)) return;
    double lo = m_manager->controlLow(m_setPV), hi = m_manager->controlHigh(m_setPV);
    if (!(hi > lo)) {
        lo = m_manager->displayLow(m_setPV);
        hi = m_manager->displayHigh(m_setPV);
    }
    if (hi > lo && std::isfinite(lo) && std::isfinite(hi)) {
        m_min = lo;
        m_max = hi;
        m_axis->min = lo;
        m_axis->max = hi;
        m_axis->update();
        m_slider->setValue(toPosition(m_value));
    }
}

/** @brief The slider position of value `v`. */
int ParasAnalogSlider::toPosition(double v) const
{
    const double f = (v - m_min) / (m_max - m_min);
    return int(qBound(0.0, f, 1.0) * kSteps + 0.5);
}

/** @brief The value of slider position `p`. */
double ParasAnalogSlider::fromPosition(int p) const
{
    return m_min + (m_max - m_min) * double(p) / kSteps;
}

/** @brief Show the value and position. */
void ParasAnalogSlider::showValue()
{
    if (!m_haveValue) {
        m_centre->setText(m_connected ? QStringLiteral("...") : QStringLiteral("----"));
        m_centre->setStyleSheet(QStringLiteral("color: gray;"));
        return;
    }
    int prec = m_precision;
    if (prec < 0 && m_manager) prec = m_manager->precision(m_setPV);
    if (prec < 0) prec = 3;
    QString text = QString::number(m_value, 'f', qBound(0, prec, 17));
    const QString egu = m_manager ? m_manager->units(m_setPV) : QString();
    if (!egu.isEmpty()) text += QStringLiteral(" ") + egu;
    m_centre->setText(text);
    m_centre->setStyleSheet(QStringLiteral("color: blue;"));
}

void ParasAnalogSlider::setValue(double value)
{
    if (!m_haveValue || !std::isfinite(value)) return;   // never move from an unknown value
    m_value = qBound(m_min, value, m_max);
    if (!m_userMoving) m_slider->setValue(toPosition(m_value));
    showValue();
    emit valueChanged(m_value);
}

/**
 * @brief Write the value.
 *
 * @return false when it cannot be sent
 */
bool ParasAnalogSlider::sendWrite()
{
    if (!m_manager || m_setPV.isEmpty() || !m_haveValue || !m_connected) return false;
    if (!m_manager->writePV(m_setPV, m_value)) {
        emit writeFailed(tr("%1: write rejected").arg(m_setPV));
        return false;
    }
    emit written(m_value);
    return true;
}

void ParasAnalogSlider::writeNow() { sendWrite(); }

/** @brief The operator drags: show the value, write it if continuous. */
void ParasAnalogSlider::onSliderMoved(int position)
{
    m_userMoving = true;
    m_value = fromPosition(position);
    showValue();
    emit valueChanged(m_value);
    if (m_continuousWrite) sendWrite();
}

/** @brief The operator released: write the value. */
void ParasAnalogSlider::onSliderReleased()
{
    m_userMoving = false;
    m_value = fromPosition(m_slider->value());
    showValue();
    sendWrite();      // the final position is always written
}

/** @brief A new value of the set or readback PV. */
void ParasAnalogSlider::onPVValue(const QString &pv, const QVariant &value)
{
    bool ok = false;
    const double d = value.toDouble(&ok);
    if (!ok || !std::isfinite(d)) return;
    if (pv == m_readbackPV) {
        m_readback = d;
        m_haveReadback = true;
        m_axis->readback = d;
        m_axis->showReadback = true;
        m_axis->update();
    }
    if (pv == m_setPV) {
        if (m_userMoving) return;                         // the operator is dragging
        m_value = d;
        m_haveValue = true;
        m_slider->setEnabled(isEnabled());
        m_slider->setValue(toPosition(m_value));
        showValue();
    }
}

/** @brief The set PV connected or disconnected. */
void ParasAnalogSlider::onPVConnection(const QString &pv, bool connected)
{
    if (pv != m_setPV) return;
    m_connected = connected;
    if (!connected) {
        m_haveValue = false;                              // a fresh value is needed after reconnect
        m_userMoving = false;
        m_slider->setEnabled(false);
    }
    showValue();
}

/** @brief The set PV's limits arrived (auto scale). */
void ParasAnalogSlider::onPVDisplay(const QString &pv)
{
    if (pv != m_setPV) return;
    if (m_autoScale) applyAutoScale();
    showValue();
}

/** @brief Report a refused write. */
void ParasAnalogSlider::onPVWriteCompleted(const QString &pv, bool ok, const QString &message)
{
    if (pv == m_setPV && !ok) emit writeFailed(tr("%1: %2").arg(pv, message));
}
