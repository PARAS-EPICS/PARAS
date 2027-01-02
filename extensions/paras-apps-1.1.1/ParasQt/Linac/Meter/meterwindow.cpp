// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file meterwindow.cpp
 * @brief Implementation of meterwindow.h (see the header).
 */
#include "meterwindow.h"
#include "metergauge.h"
#include <SelectionBar/selectionbar.h>
#include <pvmonitor.h>
#include <pvmonitorfactory.h>
#include "ParasPVManager.h"
#include <QVBoxLayout>
#include <QPainter>
#include <QPaintEvent>
#include <QPen>
#include <QMetaObject>
#include <cmath>

/** @brief Meter window `id` choosing from `channels`. */
MeterWindow::MeterWindow(int id, const QList<MeterChannel> &channels, QWidget *parent)
    : QWidget(parent), m_id(id), m_channels(channels), m_current(-1), m_pvm(nullptr), m_rangeFromPv(false)
{
    setObjectName(QString("MeterWindow-%1").arg(id));
    QStringList names;
    for (const MeterChannel &c : m_channels) names << c.name;

    m_bar = new SelectionBar(id, names, this);
    m_bar->setDoubleLineDisplay(true);
    m_bar->setNameLabelFontSize(10);
    m_gauge = new MeterGauge(this);

    QVBoxLayout *v = new QVBoxLayout(this);
    v->setContentsMargins(4, 2, 4, 6);
    v->setSpacing(0);
    v->addWidget(m_bar);
    v->addWidget(m_gauge, 1);

    connect(m_bar, SIGNAL(pvChosen(int,QString)), this, SLOT(onChosen(int,QString)));
    connect(m_bar, SIGNAL(releaseClicked()), this, SLOT(onRelease()));
    connect(ParasPVManager::shared(), &ParasPVManager::pvDisplayChanged, this, &MeterWindow::onDisplayChanged);
    m_gauge->setEnabled(false);
}

/** @brief The characters of the name shown. */
void MeterWindow::setAllowedCharactersForName(int n) { m_bar->setAllowedCharactersForName(n); }

void MeterWindow::select(const QString &name)
{
    if (name.isEmpty()) { release(); return; }
    for (const MeterChannel &c : m_channels)
        if (c.name == name) { m_bar->receivePvSelection(name); return; }   // emits pvChosen -> onChosen
}

/** @brief Release the channel (as the R button). */
void MeterWindow::release()
{
    // Same as clicking R: the bar clears its label and emits releaseClicked().
    QMetaObject::invokeMethod(m_bar, "onReleaseBtnClick");
}

/** @brief Show the chosen channel. */
void MeterWindow::onChosen(int, const QString &name)
{
    for (int i = 0; i < m_channels.size(); ++i) {
        if (m_channels.at(i).name == name) {
            bind(i);
            emit selectionChanged(m_id, name);
            return;
        }
    }
}

/** @brief Show no channel. */
void MeterWindow::onRelease()
{
    unbind();
    emit selectionChanged(m_id, QString());
}

/** @brief Stop following the current PV. */
void MeterWindow::unbind()
{
    if (m_pvm) disconnect(m_pvm, nullptr, this, nullptr);
    m_pvm = nullptr;
    m_current = -1;
    m_gauge->clear();
    m_gauge->setUnit(QString());
    m_gauge->setEnabled(false);
    setToolTip(QString());
}

/** @brief Follow channel `index`. */
void MeterWindow::bind(int index)
{
    unbind();
    m_current = index;
    const MeterChannel &c = m_channels.at(index);
    m_gauge->setType(c.meterType == 1 ? MeterGauge::Linear : MeterGauge::Circular);
    m_gauge->setMajorInterval(c.major);
    m_gauge->setMinorInterval(c.minor);
    m_gauge->setRange(0, c.major > 0 ? c.major * 4 : 100);
    m_gauge->setEnabled(true);
    m_rangeFromPv = false;
    setToolTip(QString("%1\nProcess PV: %2\nSignal PV: %3").arg(c.name, c.processPv, c.signalPv));

    m_pvm = PvMonitorFactory::getInstance()->getPvMonitor(c.processPv);
    connect(m_pvm, SIGNAL(dataAvailable(QString,QString)), this, SLOT(onData(QString,QString)));
    connect(m_pvm, SIGNAL(connectionChanged(QString,bool)), this, SLOT(onConnection(QString,bool)));
    applyRange();
    if (m_pvm->isConnected()) onData(m_pvm->getCurrentState(), c.processPv);
    else m_bar->setProcessValue(QString("----"));
}

/** @brief Take the range from the PV's display limits, if it has them. */
void MeterWindow::applyRange()
{
    if (!m_pvm || m_current < 0) return;
    ParasPVManager *m = ParasPVManager::shared();
    const QString pv = m_channels.at(m_current).processPv;
    if (m->hasDisplay(pv)) {
        const double lo = m->displayLow(pv), hi = m->displayHigh(pv);
        if (hi > lo) {
            m_gauge->setRange(lo, hi);
            m_rangeFromPv = true;
        }
        if (!m->units(pv).isEmpty()) m_gauge->setUnit(m->units(pv));
    }
}

/** @brief Widen the range to include `v` (decades for a log scale). */
void MeterWindow::autoRange(double v)
{
    if (m_rangeFromPv) return;
    if (m_gauge->type() == MeterGauge::Linear && v > 0) {
        // vacuum-style: decades around the value
        const double lo = std::pow(10.0, std::floor(std::log10(v)) - 3);
        const double hi = std::pow(10.0, std::ceil(std::log10(v)) + 1);
        if (v < m_gauge->low() || v > m_gauge->high() || m_gauge->low() <= 0) m_gauge->setRange(lo, hi);
        return;
    }
    if (v >= m_gauge->low() && v <= m_gauge->high()) return;
    // grow to a round number above |v| (keeps 0 at the left for positive values)
    const double a = std::fabs(v) * 1.25;
    const double mag = std::pow(10.0, std::floor(std::log10(a > 0 ? a : 1)));
    const double n = a / mag;
    const double top = (n <= 1 ? 1 : n <= 2 ? 2 : n <= 5 ? 5 : 10) * mag;
    if (v >= 0) m_gauge->setRange(qMin(0.0, m_gauge->low()), top);
    else m_gauge->setRange(-top, qMax(0.0, m_gauge->high()));
}

/** @brief A new value. */
void MeterWindow::onData(const QString &text, const QString &)
{
    if (!m_pvm) return;
    const double v = m_pvm->getFloatingValue();
    m_bar->setProcessValue(text.isEmpty() ? QString::number(v) : text);
    if (m_gauge->isEnabled()) {
        if (!m_pvm->getUnit().isEmpty()) m_gauge->setUnit(m_pvm->getUnit());
        autoRange(v);
        m_gauge->setValue(v);
    }
}

/** @brief Connected or disconnected. */
void MeterWindow::onConnection(const QString &, bool connected)
{
    m_gauge->setValid(connected && m_pvm && m_pvm->isConnected());
    if (!connected) m_bar->setProcessValue(QString("----"));
}

/** @brief The PV's limits arrived. */
void MeterWindow::onDisplayChanged(const QString &pv)
{
    if (m_current >= 0 && pv == m_channels.at(m_current).processPv) applyRange();
}

/** @brief Draw the frame. */
void MeterWindow::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setPen(QPen(QColor(0xb0, 0xb0, 0xb0)));
    p.setBrush(QColor(0xf4, 0xf4, 0xf4));
    p.drawRect(rect().adjusted(0, 0, -1, -1));
}
