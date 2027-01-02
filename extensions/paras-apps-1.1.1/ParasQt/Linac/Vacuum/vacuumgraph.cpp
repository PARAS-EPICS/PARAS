// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file vacuumgraph.cpp
 * @brief Implementation of vacuumgraph.h (see the header).
 */
#include "vacuumgraph.h"
#include "ParasPVManager.h"
#include <QSettings>
#include <QLabel>
#include <QComboBox>
#include <QCheckBox>
#include <QTimer>
#include <QFile>
#include <QDir>
#include <QTextStream>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QFrame>
#include <QPainter>
#include <QPaintEvent>
#include <QPen>
#include <QFont>
#include <QFontMetrics>
#include <QDateTime>
#include <QVariant>
#include <QPolygonF>
#include <cmath>

/* ---- the plot ------------------------------------------------------------ */

/** @brief The pressure plot of every gauge over the time window. */
class VacuumPlot : public QWidget
{
public:
    explicit VacuumPlot(const QVector<VacuumGauge> *g, QWidget *parent = 0)
        : QWidget(parent), gauges(g)
    {
        setMinimumSize(400, 250);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    const QVector<VacuumGauge> *gauges;
    QString title, xTitle, yTitle;
    QColor background = Qt::white, xLabelColor = Qt::blue, yLabelColor = Qt::black;
    QFont xFont, yFont;
    int tickRotation = 20;
    bool xSubGrid = true, ySubGrid = true, log = true;
    double yMin = 1e-7, yMax = 1e-2;
    qint64 windowMs = 10 * 60 * 1000;

protected:
    /** @brief Draw the axes and traces. */
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), background);
        const QFontMetrics fx(xFont), fy(yFont);
        const int left = fy.horizontalAdvance("8.8e-88") + fy.height() + 16;
        const int top = title.isEmpty() ? 10 : fontMetrics().height() + 14;
        const int bottom = fx.height() * 3 + 14;
        const QRect plot(left, top, width() - left - 14, height() - top - bottom);
        if (plot.width() < 50 || plot.height() < 40) return;

        if (!title.isEmpty()) {
            QFont tf = font(); tf.setBold(true);
            p.setFont(tf);
            p.setPen(Qt::black);
            p.drawText(QRect(0, 4, width(), top - 6), Qt::AlignCenter, title);
        }

        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const qint64 t0 = now - windowMs;
        auto xAt = [&](qint64 t) { return plot.left() + double(t - t0) / windowMs * plot.width(); };
        const bool useLog = log && yMin > 0 && yMax > yMin;
        auto yAt = [&](double v) {
            double f;
            if (useLog) f = v > 0 ? (std::log10(v) - std::log10(yMin)) / (std::log10(yMax) - std::log10(yMin)) : -1;
            else f = (v - yMin) / (yMax - yMin);
            return plot.bottom() - f * plot.height();
        };

        // grid + y labels
        p.setFont(yFont);
        const QColor grid(0xd8, 0xd8, 0xd8), sub(0xee, 0xee, 0xee);
        if (useLog) {
            const int d0 = int(std::floor(std::log10(yMin) + 1e-9)), d1 = int(std::ceil(std::log10(yMax) - 1e-9));
            for (int d = d0; d <= d1; ++d) {
                for (int k = 1; k <= 9; ++k) {
                    const double v = k * std::pow(10.0, d);
                    if (v < yMin * 0.999 || v > yMax * 1.001) continue;
                    const double y = yAt(v);
                    if (k == 1) {
                        p.setPen(QPen(grid, 1));
                        p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
                        p.setPen(yLabelColor);
                        p.drawText(QRectF(0, y - fy.height() / 2.0, left - 6, fy.height()),
                                   Qt::AlignRight | Qt::AlignVCenter, QString("1e%1").arg(d));
                    } else if (ySubGrid) {
                        p.setPen(QPen(sub, 1, Qt::DotLine));
                        p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
                    }
                }
            }
        } else {
            for (int i = 0; i <= 5; ++i) {
                const double v = yMin + (yMax - yMin) * i / 5.0;
                const double y = yAt(v);
                p.setPen(QPen(grid, 1));
                p.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
                p.setPen(yLabelColor);
                p.drawText(QRectF(0, y - fy.height() / 2.0, left - 6, fy.height()),
                           Qt::AlignRight | Qt::AlignVCenter, QString::number(v, 'g', 3));
            }
        }

        // x ticks: about 8 labels on round minute boundaries
        const qint64 steps[] = {10000, 30000, 60000, 120000, 300000, 600000, 900000, 1800000, 3600000, 7200000, 10800000};
        qint64 step = steps[0];
        for (qint64 s : steps) { step = s; if (windowMs / s <= 8) break; }
        p.setFont(xFont);
        const QString fmt = step < 60000 ? "hh:mm:ss" : "hh:mm";
        const qint64 offset = QDateTime::currentDateTime().offsetFromUtc() * 1000LL;
        for (qint64 t = ((t0 + offset) / step + 1) * step - offset; t <= now; t += step) {
            const double x = xAt(t);
            p.setPen(QPen(grid, 1));
            p.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
            if (xSubGrid) {
                p.setPen(QPen(sub, 1, Qt::DotLine));
                const double xs = xAt(t + step / 2);
                if (xs < plot.right()) p.drawLine(QPointF(xs, plot.top()), QPointF(xs, plot.bottom()));
            }
            p.save();
            p.translate(x, plot.bottom() + 6);
            p.rotate(tickRotation);
            p.setPen(xLabelColor);
            p.drawText(QPointF(0, fx.ascent()), QDateTime::fromMSecsSinceEpoch(t).toString(fmt));
            p.restore();
        }

        // frame + axis titles
        p.setPen(QPen(Qt::black, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(plot);
        p.setFont(xFont);
        p.setPen(xLabelColor);
        p.drawText(QRect(plot.left(), height() - fx.height() - 4, plot.width(), fx.height()), Qt::AlignCenter, xTitle);
        p.save();
        p.setFont(yFont);
        p.setPen(yLabelColor);
        p.translate(fy.height() / 2.0 + 2, plot.center().y());
        p.rotate(-90);
        p.drawText(QRectF(-plot.height() / 2.0, -fy.height() / 2.0, plot.height(), fy.height()), Qt::AlignCenter, yTitle);
        p.restore();

        // traces
        p.setClipRect(plot.adjusted(1, 1, -1, -1));
        for (const VacuumGauge &g : *gauges) {
            if (g.pv.isEmpty() || g.t.isEmpty()) continue;
            p.setPen(QPen(g.color, g.lineWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            QPolygonF line;
            for (int i = 0; i < g.t.size(); ++i) {
                if (g.t.at(i) < t0 - 60000) continue;
                const double y = yAt(g.v.at(i));
                line << QPointF(xAt(g.t.at(i)), qBound<double>(plot.top() - 5, y, plot.bottom() + 5));
            }
            if (line.size() > 1) p.drawPolyline(line);
        }
    }
};

/* ---- the tab ------------------------------------------------------------- */

/** @brief A colour by name, or `fallback`. */
static QColor colorFrom(const QString &name, const QColor &fallback)
{
    QString n = name.trimmed().toLower();
    if (n == "dogerblue") n = "dodgerblue";          // spelling used in the QE config
    const QColor c(n);
    return c.isValid() ? c : fallback;
}

/** @brief The vacuum graph of the gauges in `settingsFile`. */
VacuumGraph::VacuumGraph(const QString &settingsFile, QWidget *parent)
    : QWidget(parent), m_intervalMs(1000), m_logEnabled(false), m_log(nullptr)
{
    m_plot = new VacuumPlot(&m_gauges, this);
    readSettings(settingsFile);

    // right column: readings
    QFrame *side = new QFrame(this);
    side->setFrameShape(QFrame::StyledPanel);
    QVBoxLayout *sv = new QVBoxLayout(side);
    QLabel *head = new QLabel(tr("<b>Vacuum</b>"), side);
    head->setAlignment(Qt::AlignCenter);
    sv->addWidget(head);
    for (int i = 0; i < m_gauges.size(); ++i) {
        const VacuumGauge &g = m_gauges.at(i);
        QLabel *name = new QLabel(g.location, side);
        name->setStyleSheet(QString("color:%1; font-weight:bold;").arg(g.color.name()));
        QLabel *val = new QLabel(g.pv.isEmpty() ? tr("not configured") : QString("----"), side);
        QFont f = val->font();
        f.setPixelSize(qBound(10, g.textSize, 40));
        f.setBold(true);
        val->setFont(f);
        val->setStyleSheet(QString("color:%1;").arg(g.color.name()));
        val->setToolTip(g.pv.isEmpty() ? QString() : QString("%1\nCorrection factor %2 (%3)")
                        .arg(g.pv).arg(g.factor).arg(g.correction ? tr("enabled") : tr("disabled")));
        sv->addWidget(name);
        sv->addWidget(val);
        m_readings << val;
        if (g.pv.isEmpty()) { name->setEnabled(false); val->setEnabled(false); }
    }
    sv->addStretch(1);

    QHBoxLayout *controls = new QHBoxLayout;
    controls->addWidget(new QLabel(tr("Time span"), this));
    m_window = new QComboBox(this);
    m_window->addItems(QStringList() << tr("10 min") << tr("30 min") << tr("1 hour") << tr("4 hours")
                       << tr("12 hours") << tr("24 hours"));
    controls->addWidget(m_window);
    QCheckBox *logBox = new QCheckBox(tr("Log scale"), this);
    logBox->setChecked(true);
    controls->addWidget(logBox);
    controls->addStretch(1);
    m_status = new QLabel(this);
    controls->addWidget(m_status);

    QVBoxLayout *left = new QVBoxLayout;
    left->addLayout(controls);
    left->addWidget(m_plot, 1);
    QHBoxLayout *h = new QHBoxLayout(this);
    h->addLayout(left, 1);
    h->addWidget(side);
    side->setFixedWidth(230);

    connect(m_window, SIGNAL(currentIndexChanged(int)), this, SLOT(setWindowMinutes(int)));
    connect(logBox, SIGNAL(toggled(bool)), this, SLOT(toggleLogScale(bool)));

    ParasPVManager *m = ParasPVManager::shared();
    connect(m, &ParasPVManager::pvValueChanged, this, &VacuumGraph::onValue);
    connect(m, &ParasPVManager::pvConnectionChanged, this, &VacuumGraph::onConnection);
    for (VacuumGauge &g : m_gauges) {
        if (g.pv.isEmpty()) continue;
        m->registerPV(g.pv);
        g.connected = m->isConnected(g.pv);
        const QVariant last = m->lastValue(g.pv);
        if (last.isValid()) onValue(g.pv, last);
    }

    if (m_logEnabled) openLog();
    m_timer = new QTimer(this);
    connect(m_timer, SIGNAL(timeout()), this, SLOT(sample()));
    m_timer->start(qMax(200, m_intervalMs));
}

/** @brief Closes the log. */
VacuumGraph::~VacuumGraph()
{
    if (m_log) m_log->close();
}

/** @brief Read the gauges and options. */
void VacuumGraph::readSettings(const QString &file)
{
    QSettings s(file, QSettings::IniFormat);
    const int n = qBound(0, s.value("General/Gauge_Count", 0).toInt(), 16);
    const QColor defaults[] = {Qt::blue, Qt::red, Qt::darkGreen, Qt::magenta, Qt::darkCyan, Qt::darkYellow};
    for (int i = 1; i <= n; ++i) {
        s.beginGroup(QString("Gauge_%1_Details").arg(i));
        VacuumGauge g;
        g.location = s.value("Location", QString("Gauge %1").arg(i)).toString();
        g.color = colorFrom(s.value("Legend_Color").toString(), defaults[(i - 1) % 6]);
        g.lineWidth = qBound(1, s.value("Plot_Line_Thickness", 2).toInt(), 8);
        g.textSize = s.value("Text_Size", 16).toInt();
        g.factor = s.value("Correction_Factor", 1).toDouble();
        g.correction = s.value("Correction_Enabled", false).toBool();
        g.pv = s.value("Pv").toString().trimmed();
        g.unit = s.value("UNIT").toString().trimmed();
        s.endGroup();
        m_gauges << g;
    }
    m_logEnabled = s.value("Data_Logging/Enabled", false).toBool();
    m_intervalMs = s.value("Data_Logging/Interval", 1000).toInt();
    m_logPath = s.value("Data_Logging/Path").toString().trimmed();
    if (m_logPath.startsWith("~")) m_logPath.replace(0, 1, QDir::homePath());

    m_plot->title = s.value("Plot_Details/Title").toString();
    m_plot->background = colorFrom(s.value("Plot_Details/Background_Color").toString(), Qt::white);
    m_plot->xTitle = s.value("X_Axis_Details/Title", tr("Time of day")).toString();
    m_plot->xLabelColor = colorFrom(s.value("X_Axis_Details/Label_Color").toString(), Qt::blue);
    m_plot->tickRotation = s.value("X_Axis_Details/Tick_Rotation", 20).toInt();
    m_plot->xFont = QFont(s.value("X_Axis_Details/Font_Family", font().family()).toString(),
                          s.value("X_Axis_Details/Font_Size", 10).toInt());
    m_plot->xSubGrid = s.value("X_Axis_Details/Sub_Grid_Visible", true).toBool();
    m_plot->yTitle = s.value("Y_Axis_Details/Title", tr("Vacuum")).toString();
    m_plot->yLabelColor = colorFrom(s.value("Y_Axis_Details/Label_Color").toString(), Qt::black);
    m_plot->yFont = QFont(s.value("Y_Axis_Details/Font_Family", font().family()).toString(),
                          s.value("Y_Axis_Details/Font_Size", 10).toInt());
    m_plot->ySubGrid = s.value("Y_Axis_Details/Sub_Grid_Visible", true).toBool();
    m_plot->yMin = s.value("Y_Axis_Details/Minimum_Value", 1e-7).toDouble();
    m_plot->yMax = s.value("Y_Axis_Details/Maximum_Value", 1e-2).toDouble();
    if (!(m_plot->yMax > m_plot->yMin)) { m_plot->yMin = 1e-7; m_plot->yMax = 1e-2; }
}

/** @brief A new pressure. */
void VacuumGraph::onValue(const QString &pv, const QVariant &value)
{
    bool ok = false;
    const double raw = value.toDouble(&ok);
    if (!ok) return;
    for (VacuumGauge &g : m_gauges) {
        if (g.pv != pv) continue;
        g.value = g.correction ? raw * g.factor : raw;
        g.hasValue = true;
        g.connected = true;
    }
    refreshReadings();
}

/** @brief Connected or disconnected. */
void VacuumGraph::onConnection(const QString &pv, bool connected)
{
    for (VacuumGauge &g : m_gauges) if (g.pv == pv) g.connected = connected;
    refreshReadings();
}

/** @brief Update the readings. */
void VacuumGraph::refreshReadings()
{
    for (int i = 0; i < m_gauges.size() && i < m_readings.size(); ++i) {
        const VacuumGauge &g = m_gauges.at(i);
        if (g.pv.isEmpty()) continue;
        if (!g.connected || !g.hasValue) { m_readings.at(i)->setText("----"); continue; }
        m_readings.at(i)->setText(QString("%1 %2").arg(QString::number(g.value, 'e', 2), g.unit));
    }
}

/** @brief Add a sample of every gauge (and log it). */
void VacuumGraph::sample()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 keep = 24LL * 3600 * 1000 + 60000;
    QStringList row;
    row << QDateTime::fromMSecsSinceEpoch(now).toString("yyyy-MM-dd hh:mm:ss");
    for (VacuumGauge &g : m_gauges) {
        if (g.pv.isEmpty()) continue;
        if (g.connected && g.hasValue) {
            g.t << now;
            g.v << g.value;
            row << QString::number(g.value, 'e', 3);
        } else {
            row << QString();
        }
        int drop = 0;
        while (drop < g.t.size() && g.t.at(drop) < now - keep) ++drop;
        if (drop > 0) { g.t.remove(0, drop); g.v.remove(0, drop); }
    }
    m_plot->update();

    if (m_logEnabled) {
        if (QDate::currentDate() != m_logDate) openLog();
        if (m_log && m_log->isOpen()) {
            QTextStream(m_log) << row.join(",") << "\n";
            m_log->flush();
        }
    }
}

/** @brief Open the log file. */
void VacuumGraph::openLog()
{
    if (m_log) { m_log->close(); delete m_log; m_log = nullptr; }
    m_logDate = QDate::currentDate();
    if (m_logPath.isEmpty()) return;
    const QString name = QDir(m_logPath).filePath(QString("vacuum_%1.csv").arg(m_logDate.toString("yyyyMMdd")));
    m_log = new QFile(name);
    const bool isNew = !m_log->exists();
    if (!m_log->open(QIODevice::Append | QIODevice::Text)) {
        m_status->setText(tr("Logging off: cannot write %1").arg(name));
        delete m_log;
        m_log = nullptr;
        return;
    }
    if (isNew) {
        QStringList head;
        head << "time";
        for (const VacuumGauge &g : m_gauges) if (!g.pv.isEmpty()) head << QString("%1 (%2)").arg(g.location, g.pv);
        QTextStream(m_log) << head.join(",") << "\n";
    }
    m_status->setText(tr("Logging to %1").arg(name));
}

/** @brief Show the last 10 min .. 24 h. */
void VacuumGraph::setWindowMinutes(int index)
{
    const int minutes[] = {10, 30, 60, 240, 720, 1440};
    m_plot->windowMs = qint64(minutes[qBound(0, index, 5)]) * 60 * 1000;
    m_plot->update();
}

/** @brief Use a logarithmic axis. */
void VacuumGraph::toggleLogScale(bool on)
{
    m_plot->log = on;
    m_plot->update();
}
