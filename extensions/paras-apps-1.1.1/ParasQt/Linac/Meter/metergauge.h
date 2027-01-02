/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef METERGAUGE_H
#define METERGAUGE_H
/**
 * @file metergauge.h
 * @brief MeterGauge: the meter drawn under a meter window's selection bar (it
 * replaces QE's ECircularGauge / ELinearGauge). A light-green panel holding
 *   Circular  a 240-degree dial with major/minor ticks and a needle, or
 *   Linear    a horizontal scale with a pointer (logarithmic when the range
 *             spans three decades or more, as for vacuum gauges).
 * The range is set by the owner (from the PV's display limits, or grown
 * automatically to fit the value).
 */
#include <QWidget>
#include <QString>

/** @brief A meter: circular dial or linear (optionally logarithmic) scale. */
class MeterGauge : public QWidget
{
    Q_OBJECT
public:
    enum Type { Circular = 0, Linear = 1 };
    explicit MeterGauge(QWidget *parent = 0);

    void setType(Type t);
    /** @brief The type. */
    Type type() const { return m_type; }
    void setRange(double low, double high);
    /** @brief The low end. */
    double low() const { return m_low; }
    /** @brief The high end. */
    double high() const { return m_high; }
    void setMajorInterval(double v);   ///< <= 0: chosen from the range
    void setMinorInterval(double v);   ///< <= 0: chosen from the range
    void setUnit(const QString &u);
    void setLogScale(bool on);         ///< Linear only; automatic otherwise
    bool isLogScale() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

public slots:
    void setValue(double v);
    void setValid(bool valid);         ///< false: needle hidden, panel greyed
    void clear();

protected:
    void paintEvent(QPaintEvent *) override;

private:
    double fraction(double v) const;   ///< 0..1 along the scale
    double majorStep() const;
    double minorStep() const;
    static double niceStep(double span, int targetTicks);
    static QString tickText(double v);
    void paintCircular(class QPainter &p, const QRectF &r);
    void paintLinear(class QPainter &p, const QRectF &r);

    Type m_type;
    double m_low, m_high, m_major, m_minor, m_value;
    bool m_valid, m_hasValue;
    int m_logMode;                     ///< -1 auto, 0 off, 1 on
    QString m_unit;
};

#endif // METERGAUGE_H
