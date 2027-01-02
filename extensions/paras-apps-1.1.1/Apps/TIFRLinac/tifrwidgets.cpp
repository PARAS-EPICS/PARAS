// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file tifrwidgets.cpp
 * @brief Implementation of tifrwidgets.h: the header describes what it shows,
 *        which PVs it uses and how it is configured.
 */
#include "tifrwidgets.h"

#include "ParasAnalogSlider.h"
#include "ParasPVBinding.h"
#include "ParasPVManager.h"

#include <QFont>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QPushButton>
#include <QRadioButton>
#include <QTimer>
#include <QVBoxLayout>
#include <QVariantMap>

#include <cmath>
#include <functional>

namespace {
const QColor kBlueText(0, 0, 204);
const QColor kYellow(255, 255, 51);
const QColor kTeal(16, 120, 128);
const char *kPink = "#ffb6b6";

/**
 * @brief "<->" fine-step button: left button steps down, right button steps up;
 *        holding either repeats (as the RFControl <=> button).
 */
class FineStepButton : public QPushButton
{
public:
    /** @brief A 54 x 24 button; repeats after 400 ms, every 150 ms. */
    explicit FineStepButton(QWidget *parent) : QPushButton(QStringLiteral("<->"), parent)
    {
        setFixedSize(54, 24);
        setFocusPolicy(Qt::NoFocus);
        setToolTip(QObject::tr("Left click: step down    Right click: step up    (hold to repeat)"));
        m_repeat.setInterval(150);
        QObject::connect(&m_repeat, &QTimer::timeout, [this]() { if (onStep) onStep(m_dir); });
        QObject::connect(&m_delay, &QTimer::timeout, [this]() { m_repeat.start(); });
        m_delay.setSingleShot(true);
        m_delay.setInterval(400);
    }
    std::function<void(int)> onStep;
protected:
    /** @brief Step once (left down, right up) and start the repeat delay. */
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() != Qt::LeftButton && e->button() != Qt::RightButton) return;
        m_dir = e->button() == Qt::RightButton ? +1 : -1;
        setDown(true);
        if (onStep) onStep(m_dir);
        m_delay.start();
    }
    /** @brief Stop repeating. */
    void mouseReleaseEvent(QMouseEvent *) override { stop(); }
    /** @brief Stop repeating. */
    void leaveEvent(QEvent *) override { stop(); }
    /** @brief Stop repeating. */
    void hideEvent(QHideEvent *) override { stop(); }
private:
    /** @brief Stop the timers and release the button. */
    void stop() { m_delay.stop(); m_repeat.stop(); setDown(false); }
    QTimer m_delay, m_repeat;
    int m_dir = 0;
};
} // namespace

/* ---- ResonatorButton ----------------------------------------------------- */

/** @brief A resonator button labelled `name`. */
ResonatorButton::ResonatorButton(const QString &name, QWidget *parent) : QAbstractButton(parent)
{
    setText(name);
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setToolTip(tr("Select %1").arg(name));
}

/** @brief Wide enough for the name. */
QSize ResonatorButton::sizeHint() const
{
    QFont f = font();
    f.setBold(true);
    return QSize(qMax(50, QFontMetrics(f).horizontalAdvance(text()) + 16), 28);
}

/** @brief Highlight while the mouse is over it. */
void ResonatorButton::enterEvent(QEvent *) { m_hover = true; update(); }
/** @brief Remove the highlight. */
void ResonatorButton::leaveEvent(QEvent *) { m_hover = false; update(); }

/**
 * @brief Plain text button on the yellow strip.
 *
 * The selected resonator is drawn as a filled blue box with yellow text; hover
 * shows a thin blue outline.
 */
void ResonatorButton::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF box = QRectF(rect()).adjusted(1.5, 2.5, -1.5, -2.5);
    p.fillRect(rect(), kYellow);
    if (isChecked()) {
        p.setPen(Qt::NoPen);
        p.setBrush(kBlueText);
        p.drawRoundedRect(box, 3, 3);
    } else if (m_hover || isDown()) {
        p.setPen(QPen(kBlueText, 1));
        if (isDown())
            p.setBrush(QColor(0xe6, 0xe6, 0x20));
        else
            p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(box, 3, 3);
    }
    QFont f = font();
    f.setBold(true);
    f.setPointSizeF(qMax(8.0, f.pointSizeF()));
    p.setFont(f);
    p.setPen(isChecked() ? kYellow : kBlueText);
    p.drawText(rect(), Qt::AlignCenter, text());
}

/* ---- CavityButton -------------------------------------------------------- */

/** @brief A cavity picture button labelled `name`. */
CavityButton::CavityButton(const QString &name, QWidget *parent)
    : QAbstractButton(parent), m_cavity(QStringLiteral(":/IMAGES/Res.jpg"))
{
    setText(name);
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setToolTip(TifrConfig::isPlaceholder(name) ? QString() : tr("Select %1").arg(name));
}

/** @brief 80 x 54 pixels. */
QSize CavityButton::sizeHint() const { return QSize(80, 54); }

/** @brief Draw the picture, the name and the checked frame. */
void CavityButton::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRect r = rect().adjusted(2, 2, -2, -2);
    const int bw = qMin(r.width(), 52);
    const QRect box(r.center().x() - bw / 2, r.top(), bw, r.height());
    p.fillRect(box, kTeal);
    if (!m_cavity.isNull()) {
        const QPixmap pm = m_cavity.scaledToHeight(box.height() - 6, Qt::SmoothTransformation);
        p.drawPixmap(box.center().x() - pm.width() / 2, box.top() + 3, pm);
    }
    if (isChecked()) {
        p.setPen(QPen(kYellow, 2));
        p.drawRect(box.adjusted(1, 1, -1, -1));
    }
    QFont f = font();
    f.setBold(true);
    p.setFont(f);
    // Name over the picture: dark outline, white text.
    p.setPen(Qt::black);
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy)
            if (dx || dy) p.drawText(box.translated(dx, dy), Qt::AlignCenter, text());
    p.setPen(Qt::white);
    p.drawText(box, Qt::AlignCenter, text());
}

/* ---- PvTextCell (analog readback or digital input) ----------------------- */

/** @brief A centred value label. */
PvTextCell::PvTextCell(QWidget *parent) : QLabel(parent)
{
    setAlignment(Qt::AlignCenter);
    QFont f = font();
    f.setBold(true);
    setFont(f);
    m_binding = new ParasPVBinding(ParasPVManager::shared(), this);
    connect(m_binding, &ParasPVBinding::connectionChanged, this, [this](bool c) {
        m_connected = c;
        if (!c) setText(m_pv.isEmpty() ? QString() : QStringLiteral("----"));
        restyle();
    });
    connect(m_binding, &ParasPVBinding::valueChanged, this, [this](const QVariant &) {
        // A digital input (LOCK, CARD) shows its state text; a number its
        // value with the PV's precision.
        setText(ParasPVManager::shared()->valueText(m_pv, false));
    });
    connect(m_binding, &ParasPVBinding::alarmChanged, this, [this](int s, int, const QString &) {
        m_severity = s;
        restyle();
    });
    restyle();
}

/** @brief Show PV `pv` ("" = an empty cell). */
void PvTextCell::setPV(const QString &pv)
{
    m_pv = pv;
    m_severity = 0;
    setText(QString());
    setToolTip(pv);
    m_binding->setPVName(pv);
    restyle();
}

/** @brief Colour the text by connection and alarm. */
void PvTextCell::restyle()
{
    // Blue text as on the station; alarms colour the cell.
    static const char *bg[] = { "", "background:#ffe680;", "background:#ff8080;", "background:#e0a0ff;" };
    const int s = m_severity < 0 ? 0 : (m_severity > 3 ? 3 : m_severity);
    setStyleSheet(QString("color:%1;%2").arg(m_connected ? "#0000cc" : "#9a9a9a", bg[m_connected ? s : 0]));
}

/* ---- PvOutputCell (digital output) --------------------------------------- */

/** @brief A radio button that toggles an output PV. */
PvOutputCell::PvOutputCell(QWidget *parent) : QWidget(parent)
{
    m_button = new QRadioButton(this);
    m_button->setAutoExclusive(false);
    m_button->setFocusPolicy(Qt::NoFocus);
    QFont f = m_button->font();
    f.setBold(false);
    m_button->setFont(f);
    QHBoxLayout *h = new QHBoxLayout(this);
    h->setContentsMargins(4, 0, 2, 0);
    h->addWidget(m_button);
    h->addStretch(1);
    setStyleSheet(QStringLiteral("background:#f2f2f2;"));

    m_binding = new ParasPVBinding(ParasPVManager::shared(), this);
    connect(m_binding, &ParasPVBinding::connectionChanged, this, [this](bool c) {
        m_connected = c;
        if (!c) m_haveValue = false;
        showState();
    });
    connect(m_binding, &ParasPVBinding::valueChanged, this, [this](const QVariant &v) {
        if (v.type() == QVariant::Map) {
            m_index = v.toMap().value(QStringLiteral("index")).toInt();
            m_text = v.toMap().value(QStringLiteral("text")).toString();
        } else {
            m_index = v.toDouble() != 0.0 ? 1 : 0;
            m_text = m_index ? QStringLiteral("ON") : QStringLiteral("OFF");
        }
        m_haveValue = true;
        showState();
    });
    connect(m_binding, &ParasPVBinding::writeCompleted, this, [this](bool ok, const QString &msg) {
        if (!ok) emit message(tr("%1: write failed: %2").arg(m_pv, msg), true);
    });
    connect(m_button, &QRadioButton::clicked, this, &PvOutputCell::onClicked);
    showState();
}

/** @brief Show PV `pv` ("" = an empty cell). */
void PvOutputCell::setPV(const QString &pv)
{
    m_pv = pv;
    m_haveValue = false;
    m_button->setToolTip(pv.isEmpty() ? QString() : pv + tr("\nclick: toggle"));
    m_binding->setPVName(pv);
    showState();
}

/** @brief Show the state and enable the button while connected. */
void PvOutputCell::showState()
{
    m_button->setVisible(!m_pv.isEmpty());
    m_button->setEnabled(m_connected && m_haveValue);
    m_button->setChecked(m_haveValue && m_index != 0);       // the PV's state, not the click
    m_button->setText(m_haveValue ? m_text : (m_connected ? QStringLiteral("...") : QStringLiteral("----")));
}

/** @brief Write the opposite state. */
void PvOutputCell::onClicked()
{
    if (!m_connected || !m_haveValue) {
        showState();
        return;
    }
    const int target = m_index == 0 ? 1 : 0;
    if (!m_binding->writeValue(target))
        emit message(tr("%1: write rejected").arg(m_pv), true);
    showState();                                           // follows the PV when it changes
}

/* ---- AnalogPanel ----------------------------------------------------------- */

/** @brief A slider panel for `slider`. */
AnalogPanel::AnalogPanel(const TifrSlider &slider, QWidget *parent)
    : QFrame(parent), m_cfg(slider)
{
    setObjectName(QStringLiteral("AnalogPanel"));
    setStyleSheet(QString("QFrame#AnalogPanel { background:%1; border:1px solid #d08080; }").arg(kPink));

    m_slider = new ParasAnalogSlider(ParasPVManager::shared(), this);
    m_slider->setLeftText(m_cfg.name);
    m_slider->setAxisVisible(false);
    m_slider->setContinuousWrite(false);       // written when released, as QEAnalogSlider in RFControl
    if (!m_cfg.autoScale) {
        m_slider->setMinimum(m_cfg.min);
        m_slider->setMaximum(m_cfg.max);
    }
    m_slider->setAutoScale(m_cfg.autoScale);

    FineStepButton *fine = new FineStepButton(this);
    fine->onStep = [this](int dir) { dir > 0 ? stepUp() : stepDown(); };

    QHBoxLayout *bottom = new QHBoxLayout;
    bottom->addStretch(1);
    bottom->addWidget(fine);
    bottom->addSpacing(40);
    QVBoxLayout *v = new QVBoxLayout(this);
    v->setContentsMargins(6, 4, 6, 6);
    v->addWidget(m_slider);
    v->addLayout(bottom);
    setEnabled(false);
}

/** @brief Point the slider at resonator `res`. */
void AnalogPanel::setResonator(const QString &res, const TifrConfig &config)
{
    const QString set = config.expand(m_cfg.setPattern, res, m_cfg.name);
    m_slider->setVariableNameProperty(set);
    m_slider->setReadbackNameProperty(config.expand(m_cfg.readbackPattern, res, m_cfg.name));
    setToolTip(set.isEmpty() ? tr("Select a resonator") : tr("%1  (%2)").arg(set, res));
    setEnabled(!set.isEmpty());
}

/** @brief One step up. */
void AnalogPanel::stepUp()
{
    // ParasAnalogSlider ignores both calls until the PV has given its value.
    m_slider->setValue(m_slider->getValue() + m_cfg.step);
    m_slider->writeNow();
}

/** @brief One step down. */
void AnalogPanel::stepDown()
{
    m_slider->setValue(m_slider->getValue() - m_cfg.step);
    m_slider->writeNow();
}

/* ---- PulseTunerPanel --------------------------------------------------------- */

/** @brief The pulse tuner fields. */
PulseTunerPanel::PulseTunerPanel(QWidget *parent) : QWidget(parent)
{
    m_resLabel = new QLabel(QStringLiteral("M*R*"), this);
    QFont f = m_resLabel->font();
    f.setBold(true);
    f.setPointSizeF(f.pointSizeF() + 4);
    m_resLabel->setFont(f);
    m_resLabel->setAlignment(Qt::AlignCenter);

    QFrame *pane1 = new QFrame(this);
    pane1->setFrameShape(QFrame::StyledPanel);
    QGridLayout *g = new QGridLayout(pane1);
    g->addWidget(m_resLabel, 0, 0, 1, 2);
    g->addWidget(makeField(m_on, QStringLiteral("OnTime"), QStringLiteral("100")), 1, 0);
    g->addWidget(makeField(m_off, QStringLiteral("OffTime"), QStringLiteral("2000")), 1, 1);
    g->setRowStretch(2, 1);

    // Two more panes as on the station (left empty: their use is not known).
    QFrame *pane2 = new QFrame(this);
    pane2->setFrameShape(QFrame::StyledPanel);
    QFrame *pane3 = new QFrame(this);
    pane3->setFrameShape(QFrame::StyledPanel);

    QHBoxLayout *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->addWidget(pane1, 1);
    h->addWidget(pane2, 1);
    h->addWidget(pane3, 1);

    connect(m_on.apply, &QPushButton::clicked, this, [this]() { apply(m_on, m_cfg.pulseOnLabel); });
    connect(m_off.apply, &QPushButton::clicked, this, [this]() { apply(m_off, m_cfg.pulseOffLabel); });
    setResonator(QString());
}

/** @brief A field: caption, entry and Set button. */
QWidget *PulseTunerPanel::makeField(Field &f, const QString &caption, const QString &value)
{
    QWidget *w = new QWidget(this);
    f.edit = new QLineEdit(value, w);
    f.edit->setFixedWidth(62);
    f.caption = new QLabel(caption, w);
    QFont bold = f.caption->font();
    bold.setBold(true);
    f.caption->setFont(bold);
    f.apply = new QPushButton(QStringLiteral("<->"), w);
    f.apply->setFixedSize(62, 32);
    f.apply->setFocusPolicy(Qt::NoFocus);
    f.binding = new ParasPVBinding(ParasPVManager::shared(), this);
    QLineEdit *edit = f.edit;
    connect(f.binding, &ParasPVBinding::valueChanged, this, [edit](const QVariant &v) {
        if (!edit->hasFocus()) edit->setText(v.toString());   // not while the operator types
    });

    QGridLayout *g = new QGridLayout(w);
    g->setContentsMargins(0, 0, 0, 0);
    g->addWidget(f.edit, 0, 0);
    g->addWidget(new QLabel(QStringLiteral("..."), w), 0, 1);
    g->addWidget(f.caption, 1, 0, 1, 2);
    g->addWidget(f.apply, 2, 0);
    return w;
}

/** @brief Use `config`. */
void PulseTunerPanel::setConfig(const TifrConfig &config)
{
    m_cfg = config;
    m_on.pattern = config.pulseOnPattern;
    m_off.pattern = config.pulseOffPattern;
    m_on.caption->setText(config.pulseOnLabel);
    m_off.caption->setText(config.pulseOffLabel);
    m_on.edit->setText(config.pulseOnDefault);
    m_off.edit->setText(config.pulseOffDefault);
    setResonator(m_res);
}

/** @brief Point the fields at resonator `res`. */
void PulseTunerPanel::setResonator(const QString &res)
{
    m_res = res;
    m_resLabel->setText(res.isEmpty() ? QStringLiteral("M*R*") : res);
    for (Field *f : { &m_on, &m_off }) {
        const QString pv = m_cfg.expand(f->pattern, res);
        f->binding->setPVName(pv);
        f->apply->setEnabled(!pv.isEmpty());
        f->apply->setToolTip(pv.isEmpty() ? tr("Select a resonator") : tr("Write to %1").arg(pv));
    }
}

/** @brief Write the number in field `f`; report the outcome. */
void PulseTunerPanel::apply(Field &f, const QString &what)
{
    bool ok = false;
    const double v = f.edit->text().trimmed().toDouble(&ok);
    if (!ok || !std::isfinite(v)) {
        emit message(tr("%1: enter a number").arg(what), true);
        return;
    }
    if (!f.binding->isConnected() || !f.binding->writeValue(v))
        emit message(tr("%1 %2: not connected").arg(m_res, what), true);
    else
        emit message(tr("%1 %2 = %3 sent").arg(m_res, what, f.edit->text().trimmed()), false);
}
