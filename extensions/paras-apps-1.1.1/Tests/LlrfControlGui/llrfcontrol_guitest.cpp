// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file llrfcontrol_guitest.cpp
 * @brief GUI test of LlrfControl (site PV names, RFControl sliders) against the llrfsim
 * soft IOC (sims/iocBoot/iocllrfsim). Build: qmake ../paras-apps.pro
 * CONFIG+=tests
 * Run:   bin/llrfcontrol_guitest [config folder] [screenshot folder]
 */
#include "llrfconfig.h"
#include "llrfwindow.h"
#include "ParasAnalogSlider.h"
#include "ParasPVManager.h"
#include "AnalogControl/analogcontrolwidget.h"
#include "AnalogControl/analogcontrolwindow.h"
#include "SelectionBar/selectionbar.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QEventLoop>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QMenuBar>
#include <QMenu>
#include <QAction>
#include <QDialog>

#include <cmath>
#include <cstdio>
#include <string>

static int fails = 0;
static QString shotDir;
/** @brief Process events for `ms` milliseconds. */
static void wait(int ms) { QEventLoop l; QTimer::singleShot(ms, &l, &QEventLoop::quit); l.exec(); }
/** @brief The value of `pv` as pvget prints it. */
static std::string pvget(const std::string &pv)
{
    std::string cmd = std::string(PARAS_PVGET) + " " + pv + " 2>&1";
    FILE *f = popen(cmd.c_str(), "r");
    char buf[4096]; std::string out;
    while (fgets(buf, sizeof buf, f)) out += buf;
    pclose(f);
    size_t p = out.find(' ');
    p = out.find_first_not_of(' ', p);
    if (out.compare(p, 11, "<undefined>") == 0) p = out.find_first_not_of(' ', p + 11);
    else for (int i = 0; i < 2; ++i) p = out.find_first_not_of(' ', out.find(' ', p));
    std::string v = out.substr(p);
    while (!v.empty() && (v.back() == '\n' || v.back() == ' ')) v.pop_back();
    const size_t alarm = v.find(" STATE ");
    return alarm == std::string::npos ? v : v.substr(0, alarm);
}
/** @brief The value of `pv` as a number. */
static double num(const std::string &pv) { return std::atof(pvget(pv).c_str()); }
/** @brief Print PASS or FAIL for check `name`. */
static void check(const char *name, bool ok, const QString &detail)
{
    std::printf("%s %s: %s\n", ok ? "PASS" : "FAIL", name, qPrintable(detail));
    if (!ok) ++fails;
}
/** @brief `s` as a QString. */
static QString S(const std::string &s) { return QString::fromStdString(s); }
/** @brief The widget of type T in the cell of `pv`, or null. */
template<class T> static T *in(QWidget *w, const QString &pv)
{
    QWidget *cell = w->findChild<QWidget *>(pv);
    return cell ? (qobject_cast<T *>(cell) ? qobject_cast<T *>(cell) : cell->findChild<T *>()) : nullptr;
}
/** @brief Click button `b` of the next message box (after 400 ms). */
static void answer(QMessageBox::StandardButton b)
{
    QTimer::singleShot(400, [b]() {
        QMessageBox *m = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
        if (m) m->button(b)->click();
    });
}
/** @brief Type `text` into `e` and press Enter. */
static void type(QLineEdit *e, const QString &text)
{
    e->setFocus(); e->setText(text); e->setModified(true); QMetaObject::invokeMethod(e, "returnPressed");
}
/** @brief The state text next to the lamp of `pv`. */
static QString lampText(QWidget *w, const QString &pv)
{
    for (QLabel *l : w->findChild<QWidget *>(pv)->findChildren<QLabel *>()) if (!l->text().isEmpty()) return l->text();
    return QString();
}
/** @brief The longest label of the window's selection bar (name and value). */
static QString barText(AnalogControlWindow *w)
{
    QString best;
    for (QLabel *l : w->findChild<SelectionBar *>()->findChildren<QLabel *>())
        if (l->text().size() > best.size()) best = l->text();
    return best;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    LlrfConfig config;
    QString error;
    const QString cfg = (argc > 1 && argv[1][0]) ? QString(argv[1]) : QString(LLRFCONTROL_CONFIG_DIR);
    shotDir = argc > 2 ? argv[2] : ".";
    if (!config.load(cfg, &error)) {
        std::printf("config: %s\n", qPrintable(error));
        return 1;
    }
    LlrfWindow w(ParasPVManager::shared(), config);
    w.resize(1900, 1040);
    w.show();
    const QString P = "pva://2:BUNCHER:";
    QLabel *status = nullptr;
    for (QLabel *l : w.findChildren<QLabel *>()) if (l->text().startsWith("PVs connected")) status = l;
    for (int i = 0; i < 60; ++i) {
        const QStringList p = status->text().mid(14).split('/');
        if (p.size() == 2 && p[0] == p[1] && p[0].toInt() > 400) break;
        wait(200);
    }
    wait(1500);
    check("PVs connected", status->text() == "PVs connected 503/503", status->text());

    // tooltips: descriptions (DESC), never PV names
    wait(500);
    QLineEdit *spTip = in<QLineEdit>(&w, P + "SP_AMP");
    check("setpoint tooltip is DESC", spTip->toolTip().startsWith("Setpoint amplitude\n"), spTip->toolTip());
    check("lamp tooltip is DESC", in<QLabel>(&w, P + "AMP_LOCK") && w.findChild<QWidget *>(P + "AMP_LOCK")->findChildren<QLabel *>().last()->toolTip() == "Amplitude lock status",
          w.findChild<QWidget *>(P + "AMP_LOCK")->findChildren<QLabel *>().last()->toolTip());
    int withName = 0, tips = 0; QString example;
    for (QWidget *x : w.findChildren<QWidget *>()) {
        const QString t = x->toolTip();
        if (t.isEmpty()) continue;
        ++tips;
        if (t.contains("pva://") || t.contains(":BUNCHER:") || t.contains(":RFQ:") || t.contains("_RBV")) { ++withName; example = t; }
    }
    check("no PV names in any tooltip", withName == 0 && tips > 300, QString("%1 tooltips, %2 with a PV name %3").arg(tips).arg(withName).arg(example));

    QPushButton *rfq = in<QPushButton>(&w, "pva://1:RFQ:RF_ON");
    QPushButton *rf = in<QPushButton>(&w, P + "RF_ON");
    check("RF starts OFF (RF_ON_RBV Done)", rf->text() == "OFF" && rfq->text() == "OFF", rf->text());
    answer(QMessageBox::No); rfq->click(); wait(900);
    check("RF ON answered No stays off", pvget("1:RFQ:RF_ON") == "Stop", S(pvget("1:RFQ:RF_ON")));
    answer(QMessageBox::Yes); rf->click(); wait(2600);
    check("RF ON answered Yes", pvget("2:BUNCHER:RF_ON") == "Run" && pvget("2:BUNCHER:RF_ON_RBV") == "Running", S(pvget("2:BUNCHER:RF_ON_RBV")));
    check("button follows the readback", rf->text() == "ON", rf->text());
    check("lamps: loop closed, locked", lampText(&w, P + "LOOP_RBV") == "LOOP CLOSED"
          && lampText(&w, P + "AMP_LOCK") == "AMP LOCKED" && lampText(&w, P + "PHASE_LOCK") == "PHASE LOCKED",
          lampText(&w, P + "AMP_LOCK"));

    QLineEdit *sp = in<QLineEdit>(&w, P + "SP_AMP");
    type(sp, "0.2"); wait(2300);
    check("SP_AMP written", std::fabs(num("2:BUNCHER:SP_AMP") - 0.2) < 1e-9, S(pvget("2:BUNCHER:SP_AMP")));
    check("cell shows SP_AMP_RBV", sp->text().trimmed() == "0.200", sp->text());
    check("pickup follows (Q ~ 0.2*8192)", std::fabs(num("2:BUNCHER:PH_ROT_IP_Q_RBV") - 1638) < 30, S(pvget("2:BUNCHER:PH_ROT_IP_Q_RBV")));
    type(sp, "0.18"); wait(1200);
    { QString st; for (QLabel *l : w.findChildren<QLabel *>()) if (l->text().startsWith("wrote")) st = l->text();
      check("status bar names the row, not the PV", st == "wrote SB Setpoint: Amplitude", st); }

    QLineEdit *on = in<QLineEdit>(&w, P + "PL_ON");
    type(on, "0"); wait(1500);
    QString last; for (QLabel *l : w.findChildren<QLabel *>()) if (l->text().startsWith("ALARM")) last = l->text();
    check("device refusal in the status bar", last == "ALARM SB Status: On time: WRITE: pulse time must be >= 1 us", last);
    check("cell: red border, message in tooltip", on->styleSheet().contains("ff3030") && on->toolTip().contains(">= 1 us"), on->toolTip());
    check("board keeps 300 (readback)", pvget("2:BUNCHER:PL_ON_RBV") == "300", S(pvget("2:BUNCHER:PL_ON_RBV")));
    wait(1200);
    on->setFocus(); on->setText("777"); on->setModified(true);
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier); QApplication::sendEvent(on, &esc); wait(600);
    check("Esc cancels", pvget("2:BUNCHER:PL_ON").find("777") == std::string::npos && on->text().trimmed() == "300.000", on->text());
    type(on, "300"); wait(1500);
    check("good write clears the alarm", !on->styleSheet().contains("ff3030") && pvget("2:BUNCHER:PL_ON") == "300", S(pvget("2:BUNCHER:PL_ON")));

    QPushButton *mode = in<QPushButton>(&w, P + "PL_CW");
    mode->click(); wait(2300);
    check("Mode CW", pvget("2:BUNCHER:PL_MODE_RBV") == "CONTINOUS" && mode->text() == "CW", mode->text());
    mode->click(); wait(2300);
    check("Mode PULSE", pvget("2:BUNCHER:PL_MODE_RBV") == "PULSED" && mode->text() == "PULSE", mode->text());

    for (QPushButton *b : w.findChildren<QPushButton *>()) if (b->text() == "SB") b->click();
    wait(500);
    auto pick = [&](const QString &pv, const QString &text) {
        QComboBox *m = in<QComboBox>(&w, pv);
        QMetaObject::invokeMethod(m, "activated", Q_ARG(int, m->findText(text)));
    };
    pick(P + "SRAM_3", "FP1 AMP"); pick(P + "SRAM_5", "RP1 AMP"); pick(P + "SRAM_1", "CORDIC PICKUP AMP");
    wait(1500);
    check("SRAM channel menus", pvget("2:BUNCHER:SRAM_3") == "FP1 AMP" && pvget("2:BUNCHER:SRAM_1") == "CORDIC PICKUP AMP",
          S(pvget("2:BUNCHER:SRAM_3")));
    w.grab().save(shotDir + "/gui_sb_locked.png");

    QList<AnalogControlWindow *> wins = w.findChildren<AnalogControlWindow *>();
    check("4 RFControl slider windows", wins.size() == 4, QString::number(wins.size()));
    check("window 1 follows SB", barText(wins[0]).startsWith("SB PKUP ROT"), barText(wins[0]));
    AnalogControlWidget *pk = w.findChild<AnalogControlWidget *>(P + "PH_ROT_IP");
    ParasAnalogSlider *sl = pk->findChild<ParasAnalogSlider *>();
    check("slider range -180..180", sl->getMinimum() == -180 && sl->getMaximum() == 180,
          QString("%1..%2").arg(sl->getMinimum()).arg(sl->getMaximum()));
    QMetaObject::invokeMethod(pk, "incrementSliderValue", Q_ARG(int, 1)); wait(1500);
    check("precise step +0.1 deg", std::fabs(num("2:BUNCHER:PH_ROT_IP") - 0.1) < 1e-6, S(pvget("2:BUNCHER:PH_ROT_IP")));
    sl->setValue(100); sl->writeNow(); wait(2600);
    check("pickup rotator 100 deg by slider", std::fabs(num("2:BUNCHER:PH_ROT_IP") - 100) < 1e-6, S(pvget("2:BUNCHER:PH_ROT_IP")));
    check("loop unlocked", lampText(&w, P + "AMP_LOCK") == "AMP NOT LOCKED", lampText(&w, P + "AMP_LOCK"));
    check("bar shows the readback", barText(wins[0]).contains("100"), barText(wins[0]));
    w.grab().save(shotDir + "/gui_sb_unlocked.png");
    sl->setValue(0); sl->writeNow(); wait(2600);
    check("relocked", lampText(&w, P + "AMP_LOCK") == "AMP LOCKED", lampText(&w, P + "AMP_LOCK"));

    for (QPushButton *b : w.findChildren<QPushButton *>()) if (b->text().startsWith("DTL1&&2")) b->click();
    wait(600);
    check("windows follow DTL1&2", barText(wins[0]).startsWith("DTL12 PKUP ROT") && barText(wins[2]).startsWith("DTL12 REFL ROT"), barText(wins[0]));
    wins[3]->findChild<SelectionBar *>()->receivePvSelection("RFQ FWD ROT"); wait(400);
    AnalogControlWidget *rq = w.findChild<AnalogControlWidget *>("pva://1:RFQ:FP_PH_ROT");
    QMetaObject::invokeMethod(rq, "incrementSliderValue", Q_ARG(int, 1)); wait(1500);
    check("assigned window drives RFQ FP_PH_ROT", std::fabs(num("1:RFQ:FP_PH_ROT") - 0.1) < 1e-6, S(pvget("1:RFQ:FP_PH_ROT")));
    for (QPushButton *b : w.findChildren<QPushButton *>()) if (b->text() == "SB") b->click();
    wait(400);

    // Configure > Acquisition channels: the six SRAM selections
    QAction *acq = nullptr;
    for (QAction *m : w.menuBar()->actions())
        if (m->text() == "&Configure") for (QAction *a : m->menu()->actions()) if (a->text().startsWith("Acquisition channels")) acq = a;
    check("Configure menu has Acquisition channels", acq != nullptr, acq ? acq->text() : QString("missing"));
    acq->trigger(); wait(500);
    QDialog *dlg = w.findChild<QDialog *>("configure:Acquisition channels");
    check("window opens", dlg && dlg->isVisible(), dlg ? dlg->windowTitle() : QString("missing"));
    QComboBox *s2 = in<QComboBox>(dlg, P + "SRAM_2");
    check("SRAM 2 menu shows the IOC's choice", s2 && s2->currentText() == "ADC2 DATA", s2 ? s2->currentText() : QString("missing"));
    QMetaObject::invokeMethod(s2, "activated", Q_ARG(int, s2->findText("SRAM ADDR"))); wait(1500);
    std::string ramp = pvget("2:BUNCHER:SRAM_2_WAV");
    double e100 = 0; { size_t p = 0; for (int i = 0; i < 101 + 1; ++i) p = ramp.find(' ', p + 1); e100 = std::atof(ramp.c_str() + p + 1); }
    check("SRAM 2 = SRAM ADDR: waveform is the ramp", pvget("2:BUNCHER:SRAM_2") == "SRAM ADDR" && std::fabs(e100 - 101) < 60,
          QString("element ~101: %1").arg(e100));
    dlg->grab().save(shotDir + "/gui_configure.png");
    dlg->hide();

    QPushButton *fb = in<QPushButton>(&w, P + "FB");
    fb->click(); wait(2300);
    check("FB OFF -> loop open", pvget("2:BUNCHER:LOOP_RBV") == "LOOP OPEN" && fb->text() == "OFF", fb->text());
    fb->click(); wait(2300);
    check("FB ON -> loop closed", pvget("2:BUNCHER:LOOP_RBV") == "LOOP CLOSED", fb->text());
    in<QPushButton>(&w, P + "LD_SP")->click(); wait(900);
    check("Load setpoint table", pvget("2:BUNCHER:LD_SP") == "Run", S(pvget("2:BUNCHER:LD_SP")));

    QCheckBox *hold = w.findChild<QCheckBox *>();
    hold->setChecked(true); wait(300);
    QImage a = w.grab().toImage(); wait(1200); QImage b = w.grab().toImage();
    hold->setChecked(false);
    check("Hold keeps the graphs still", a.copy(1150, 120, 650, 560) == b.copy(1150, 120, 650, 560), "compared two grabs");

    std::printf(fails ? "SOME FAIL (%d)\n" : "ALL PASS\n", fails);
    return fails ? 1 : 0;
}
