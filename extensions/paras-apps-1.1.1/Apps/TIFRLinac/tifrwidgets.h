/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef TIFRWIDGETS_H
#define TIFRWIDGETS_H
/**
 * @file tifrwidgets.h
 * @brief Widgets of the TIFRLinac screen (look of the LINAC Master Control
 *        Station):
 *
 *   ResonatorButton  yellow selection bar item: name, pointer icon
 *   CavityButton     teal column header: cavity picture, name over it
 *   PvTextCell       table cell for analog readbacks AND digital inputs
 *                    (LOCK, CARD): bold blue text; a DI shows its state text
 *   PvOutputCell     table cell for a digital output: radio button with the
 *                    PV's state text (OFF / CW); a click toggles the PV
 *   AnalogPanel      pink panel: name, value, slider, <-> fine control
 *   PulseTunerPanel  M*R* label, OnTime / OffTime fields with <-> apply
 */
#include <QAbstractButton>
#include <QFrame>
#include <QLabel>
#include <QPixmap>
#include <QString>
#include <QVariant>
#include <QWidget>

#include "tifrconfig.h"

class QLineEdit;
class QPushButton;
class QRadioButton;
class ParasPVBinding;
class ParasAnalogSlider;

class ResonatorButton : public QAbstractButton
{
    Q_OBJECT
public:
    explicit ResonatorButton(const QString &name, QWidget *parent = nullptr);
    QSize sizeHint() const override;
protected:
    void paintEvent(QPaintEvent *) override;
    void enterEvent(QEvent *) override;
    void leaveEvent(QEvent *) override;
private:
    bool m_hover = false;
};

class CavityButton : public QAbstractButton
{
    Q_OBJECT
public:
    explicit CavityButton(const QString &name, QWidget *parent = nullptr);
    QSize sizeHint() const override;
protected:
    void paintEvent(QPaintEvent *) override;
private:
    QPixmap m_cavity;
};

class PvTextCell : public QLabel
{
    Q_OBJECT
public:
    explicit PvTextCell(QWidget *parent = nullptr);
    void setPV(const QString &pv);
private:
    void restyle();
    ParasPVBinding *m_binding;
    QString m_pv;
    bool m_connected = false;
    int m_severity = 0;
};

class PvOutputCell : public QWidget
{
    Q_OBJECT
public:
    explicit PvOutputCell(QWidget *parent = nullptr);
    void setPV(const QString &pv);
signals:
    void message(const QString &text, bool error);
private slots:
    void onClicked();
private:
    void showState();
    QRadioButton *m_button;
    ParasPVBinding *m_binding;
    QString m_pv;
    bool m_connected = false;
    bool m_haveValue = false;
    int m_index = 0;
    QString m_text;
};

class AnalogPanel : public QFrame
{
    Q_OBJECT
public:
    AnalogPanel(const TifrSlider &slider, QWidget *parent = nullptr);
    void setResonator(const QString &res, const TifrConfig &config);
private slots:
    void stepUp();
    void stepDown();
private:
    TifrSlider m_cfg;
    ParasAnalogSlider *m_slider;
};

class PulseTunerPanel : public QWidget
{
    Q_OBJECT
public:
    explicit PulseTunerPanel(QWidget *parent = nullptr);
    void setConfig(const TifrConfig &config);
    void setResonator(const QString &res);
signals:
    void message(const QString &text, bool error);
private:
    struct Field {
        QLineEdit *edit = nullptr;
        QLabel *caption = nullptr;
        QPushButton *apply = nullptr;
        ParasPVBinding *binding = nullptr;
        QString pattern;
    };
    QWidget *makeField(Field &f, const QString &caption, const QString &value);
    void apply(Field &f, const QString &what);
    TifrConfig m_cfg;
    QString m_res;
    QLabel *m_resLabel;
    Field m_on, m_off;
};

#endif // TIFRWIDGETS_H
