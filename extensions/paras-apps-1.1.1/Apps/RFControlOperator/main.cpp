// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file main.cpp
 * @brief RFControlOperator: a single-file operator console for one LLRF cavity
 *        (prefix LLRF:CAV01:), tabs Overview, RF Control, Analog Control,
 *        Digital Control, Waveforms and Diagnostics.
 *
 * It is built only from ParasQt widgets on one ParasPVManager, so it is also a
 * compact example of a complete panel: setpoints with readbacks (amplitude,
 * phase, detune), RF on/off and loop open/closed toggles, and waveform plots.
 */
#include <QApplication>
#include <QMainWindow>
#include <QWidget>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QCheckBox>
#include <QDoubleValidator>
#include <QIntValidator>
#include <QStyle>
#include <QMessageBox>
#include <QStatusBar>
#include <QTimer>
#include <QDateTime>
#include <QPainter>
#include <QPaintEvent>
#include <QVariantList>
#include <QMap>
#include <QVector>
#include <QFrame>
#include <cmath>
#include "../../ParasQt/Core/ParasPVManager.h"
#include "../../ParasQt/Widgets/ParasAnalogControlWidget.h"
#include "../../ParasQt/Widgets/ParasDigitalControlWidget.h"
#include "../../ParasQt/Widgets/ParasPhaseControlWidget.h"

static const QString P = "LLRF:CAV01:";

/** @brief The PV `suffix` with the prefix. */
static QString pv(const QString &suffix) { return P + suffix; }

/** @brief A waveform drawn as a line. */
class WaveformView : public QWidget {
    Q_OBJECT
public:
    explicit WaveformView(const QString &title, QWidget *parent=0)
        : QWidget(parent), m_title(title) {
        setMinimumHeight(170);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    }
    /** @brief Take the samples of an array value. */
    void setSamples(const QVariant &v) {
        m_samples.clear();
        QVariantList list=v.toList();
        for (int i=0;i<list.size();++i) {
            bool ok=false; double x=list.at(i).toDouble(&ok);
            if (ok && std::isfinite(x)) m_samples.append(x);
        }
        update();
    }
protected:
    /** @brief Draw the grid and the trace. */
    void paintEvent(QPaintEvent *) {
        QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(),QColor("#101820"));
        QRectF area=rect().adjusted(48,30,-12,-24);
        p.setPen(QColor("#40515f"));
        for(int i=0;i<=4;++i) {
            qreal y=area.top()+area.height()*i/4.0;
            p.drawLine(QPointF(area.left(),y),QPointF(area.right(),y));
        }
        for(int i=0;i<=8;++i) {
            qreal x=area.left()+area.width()*i/8.0;
            p.drawLine(QPointF(x,area.top()),QPointF(x,area.bottom()));
        }
        p.setPen(QColor("#e8eef2"));
        p.drawText(QRect(10,5,width()-20,22),Qt::AlignLeft|Qt::AlignVCenter,m_title);
        p.setPen(QColor("#8fa3b3"));
        p.drawText(QRect(4,area.top(),40,18),Qt::AlignRight,"max");
        p.drawText(QRect(4,area.bottom()-18,40,18),Qt::AlignRight,"min");
        if(m_samples.size()<2) {
            p.drawText(area,Qt::AlignCenter,"Waiting for waveform monitor...");
            return;
        }
        double mn=m_samples[0],mx=mn;
        for(int i=1;i<m_samples.size();++i){mn=qMin(mn,m_samples[i]);mx=qMax(mx,m_samples[i]);}
        if(qFuzzyCompare(mn,mx)){mn-=1.0;mx+=1.0;}
        QPolygonF poly; poly.reserve(m_samples.size());
        for(int i=0;i<m_samples.size();++i) {
            qreal x=area.left()+area.width()*i/(m_samples.size()-1.0);
            qreal y=area.bottom()-(m_samples[i]-mn)/(mx-mn)*area.height();
            poly << QPointF(x,y);
        }
        p.setPen(QPen(QColor("#35d0ba"),1.4)); p.drawPolyline(poly);
        p.setPen(QColor("#a9bbc8"));
        p.drawText(QRectF(area.left(),area.bottom()+3,area.width(),18),
                   Qt::AlignLeft,"Samples: "+QString::number(m_samples.size()));
    }
private:
    QString m_title;
    QVector<double> m_samples;
};

/**
 * @brief The RF control operator window: overview, controls, waveforms and
 *        diagnostics of one RF station.
 */
class RFControlWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit RFControlWindow(QWidget *parent=0)
        : QMainWindow(parent), m_manager(this) {
        setWindowTitle("PARAS RFControl — LLRF CAV01");
        resize(1180,820);
        QWidget *central=new QWidget(this);
        QVBoxLayout *outer=new QVBoxLayout(central);
        outer->setContentsMargins(12,12,12,8);
        outer->addWidget(buildHeader());
        QTabWidget *tabs=new QTabWidget(central);
        tabs->addTab(buildOverview(),"Overview");
        tabs->addTab(buildControls(),"RF Control");
        tabs->addTab(buildAnalogControls(),"Analog Control");
        tabs->addTab(buildDigitalControls(),"Digital Control");
        tabs->addTab(buildWaveforms(),"Waveforms");
        tabs->addTab(buildDiagnostics(),"Diagnostics");
        outer->addWidget(tabs,1);
        setCentralWidget(central);
        statusBar()->showMessage("Connecting to PARAS PVA channels...");
        connect(&m_manager,&ParasPVManager::pvConnectionChanged,
                this,&RFControlWindow::onConnection);
        connect(&m_manager,&ParasPVManager::pvValueChanged,
                this,&RFControlWindow::onValue);
        connect(&m_manager,&ParasPVManager::pvAlarmChanged,
                this,&RFControlWindow::onAlarm);
        connect(&m_manager,&ParasPVManager::pvWriteCompleted,
                this,&RFControlWindow::onWrite);
        registerAll();
        applyStyle();
    }

private:
    /** @brief A monitored value's label and unit. */
    struct Monitor { QLabel *value; QString unit; };
    ParasPVManager m_manager;
    QMap<QString,Monitor> m_monitors;
    QMap<QString,QLabel*> m_status;
    QMap<QString,QCheckBox*> m_toggles;
    QMap<QString,QLineEdit*> m_setpointEditors;
    QMap<QString,WaveformView*> m_waveforms;
    QLabel *m_connection;
    QLabel *m_alarm;
    QLabel *m_lastUpdate;
    QStringList m_allPVs;

    /** @brief The header: title and connection state. */
    QWidget *buildHeader() {
        QWidget *w=new QWidget(this);
        QHBoxLayout *l=new QHBoxLayout(w); l->setContentsMargins(4,2,4,8);
        QLabel *brand=new QLabel("RFControl",w);
        QFont f=brand->font();f.setPointSize(22);f.setBold(true);brand->setFont(f);
        QLabel *sub=new QLabel("PARAS  |  LLRF Cavity Controller  |  CAV01",w);
        sub->setObjectName("subtitle");
        m_connection=new QLabel("PVA: CONNECTING",w);m_connection->setObjectName("connection");
        l->addWidget(brand);l->addSpacing(14);l->addWidget(sub);l->addStretch();
        l->addWidget(m_connection);
        return w;
    }
    /** @brief The overview tab: metric and status cards. */
    QWidget *buildOverview() {
        QWidget *w=new QWidget; QVBoxLayout *v=new QVBoxLayout(w);
        QGridLayout *g=new QGridLayout;
        g->addWidget(metricCard("FIELD AMPLITUDE","RB:AMPL","%"),0,0);
        g->addWidget(metricCard("FIELD PHASE","RB:PHASE","deg"),0,1);
        g->addWidget(metricCard("FORWARD POWER","RB:FWD_PWR","kW"),0,2);
        g->addWidget(metricCard("REFLECTED POWER","RB:REFL_PWR","kW"),0,3);
        g->addWidget(metricCard("PICKUP POWER","RB:PICKUP_PWR","W"),1,0);
        g->addWidget(metricCard("RESIDUAL DETUNING","RB:DETUNE","Hz"),1,1);
        g->addWidget(statusCard("RF FIELD LOCK","STAT:LOCKED"),1,2);
        g->addWidget(statusCard("INTERLOCK","STAT:INTERLOCK"),1,3);
        v->addLayout(g);
        QGroupBox *quick=new QGroupBox("Operator controls");
        QHBoxLayout *h=new QHBoxLayout(quick);
        QCheckBox *rf=new QCheckBox("RF DRIVE"); rf->setObjectName("rfDriveToggle");
        QCheckBox *fb=new QCheckBox("FEEDBACK LOOP"); fb->setObjectName("feedbackToggle");
        m_toggles.insert(pv("CTRL:RF_ON"),rf);
        m_toggles.insert(pv("CTRL:ENABLE"),fb);
        connect(rf,&QCheckBox::toggled,this,[this](bool on){writeBool("CTRL:RF_ON",on);});
        connect(fb,&QCheckBox::toggled,this,[this](bool on){writeBool("CTRL:ENABLE",on);});
        QPushButton *reset=new QPushButton("RESET LATCHED FAULTS");
        connect(reset,&QPushButton::clicked,this,[this](){
            if(QMessageBox::question(this,"Confirm reset",
                "Send reset command to the LLRF simulator/controller?") == QMessageBox::Yes) {
                writeBool("CTRL:RESET",true);
                QTimer::singleShot(250,this,[this](){writeBool("CTRL:RESET",false);});
            }
        });
        h->addWidget(rf);h->addWidget(fb);h->addStretch();h->addWidget(reset);
        v->addWidget(quick);v->addStretch();
        return w;
    }
    /** @brief A card showing PV `suffix` with `unit`. */
    QWidget *metricCard(const QString &title,const QString &suffix,const QString &unit) {
        QGroupBox *box=new QGroupBox(title);
        QVBoxLayout *l=new QVBoxLayout(box);
        QLabel *val=new QLabel("—"); val->setObjectName("metric");
        QLabel *u=new QLabel(unit);u->setObjectName("unit");
        l->addWidget(val);l->addWidget(u);
        Monitor m;m.value=val;m.unit=unit;m_monitors.insert(pv(suffix),m);
        return box;
    }
    /** @brief A card showing the state of PV `suffix`. */
    QWidget *statusCard(const QString &title,const QString &suffix) {
        QGroupBox *box=new QGroupBox(title);QVBoxLayout *l=new QVBoxLayout(box);
        QLabel *val=new QLabel("UNKNOWN");val->setObjectName("statusValue");
        l->addWidget(val);m_status.insert(pv(suffix),val);return box;
    }
    /** @brief The analog setpoints. */
    QWidget *buildAnalogControls() {
        QWidget *w=new QWidget; QVBoxLayout *v=new QVBoxLayout(w);
        v->addWidget(new ParasAnalogControlWidget(&m_manager,"Cavity Field Amplitude",
            pv("SP:AMPL"),pv("RB:AMPL"),0.0,100.0,"%",3,w));
        v->addWidget(new ParasPhaseControlWidget(&m_manager,
            pv("SP:PHASE"),pv("RB:PHASE"),w));
        v->addWidget(new ParasAnalogControlWidget(&m_manager,"Tuner Detuning",
            pv("SP:DETUNE"),pv("RB:DETUNE"),-50000.0,50000.0,"Hz",0,w));
        QLabel *note=new QLabel("Analog controls show commanded setpoints separately from measured cavity readbacks. Measurement phase rotation is command-only in the supplied database and is available on the RF Control page.",w);
        note->setWordWrap(true); note->setObjectName("hint"); v->addWidget(note);
        v->addStretch(); return w;
    }
    /** @brief The digital controls (on/off switches). */
    QWidget *buildDigitalControls() {
        QWidget *w=new QWidget; QVBoxLayout *v=new QVBoxLayout(w);
        v->addWidget(new ParasDigitalControlWidget(&m_manager,"RF Drive Command",
            pv("CTRL:RF_ON"),pv("CTRL:RF_ON"),"RF OFF","RF ON",w));
        v->addWidget(new ParasDigitalControlWidget(&m_manager,"Feedback Loop Command",
            pv("CTRL:ENABLE"),pv("CTRL:ENABLE"),"OPEN LOOP","CLOSED LOOP",w));
        QLabel *note=new QLabel("The supplied Soft IOC database exposes command records but does not define independent RF_ON or feedback-enable readback PVs. These indicators therefore display the command record's IOC value, not an independent hardware confirmation. RF permissive and field lock are shown separately on Overview.",w);
        note->setWordWrap(true); note->setObjectName("hint"); v->addWidget(note);
        v->addStretch(); return w;
    }
    /** @brief The controls tab. */
    QWidget *buildControls() {
        QWidget *w=new QWidget;QVBoxLayout *v=new QVBoxLayout(w);
        QGroupBox *sp=new QGroupBox("Cavity setpoints");QGridLayout *g=new QGridLayout(sp);
        addSetpoint(g,0,"Field amplitude","SP:AMPL","%",0,100,3);
        addSetpoint(g,1,"Field phase","SP:PHASE","deg",-180,180,3);
        addSetpoint(g,2,"Measurement phase rotation","SP:PHASE_ROT","deg",-180,180,3);
        addSetpoint(g,3,"Tuner detuning correction","SP:DETUNE","Hz",-50000,50000,0);
        v->addWidget(sp);
        QGroupBox *diag=new QGroupBox("Waveform diagnostics");QFormLayout *form=new QFormLayout(diag);
        addIntegerSetpoint(form,"Waveform divider","DIAG:WAVE_DIVIDER",1,100);
        v->addWidget(diag);
        QLabel *note=new QLabel("Setpoint writes are sent to the IOC. The simulator applies the resulting cavity response; hardware limits and interlocks remain authoritative.");
        note->setWordWrap(true);note->setObjectName("hint");v->addWidget(note);v->addStretch();
        return w;
    }
    /**
     * @brief A setpoint row: label, spin box (`lo`..`hi`, `precision` decimals)
     *        that writes on change, and unit.
     */
    void addSetpoint(QGridLayout *g,int row,const QString &label,const QString &suffix,
                     const QString &unit,double lo,double hi,int precision) {
        QLabel *name=new QLabel(label);
        QLineEdit *edit=new QLineEdit;edit->setPlaceholderText("Enter value");
        QDoubleValidator *validator=new QDoubleValidator(lo,hi,precision,edit);
        validator->setNotation(QDoubleValidator::StandardNotation);edit->setValidator(validator);
        QLabel *u=new QLabel(unit);QPushButton *put=new QPushButton("Apply");
        const QString namePV=pv(suffix);
        connect(put,&QPushButton::clicked,this,[this,edit,namePV,lo,hi](){
            bool ok=false;double x=edit->text().toDouble(&ok);
            if(!ok || x<lo || x>hi){QMessageBox::warning(this,"Invalid setpoint",
                QString("Enter a value between %1 and %2.").arg(lo).arg(hi));return;}
            if(!m_manager.writePV(namePV,x)) statusBar()->showMessage("Write request rejected: "+namePV,5000);
            else statusBar()->showMessage("Write submitted: "+namePV,3000);
        });
        QLabel *pvname=new QLabel(namePV);pvname->setObjectName("pvname");
        m_setpointEditors.insert(namePV,edit);
        g->addWidget(name,row,0);g->addWidget(edit,row,1);g->addWidget(u,row,2);
        g->addWidget(put,row,3);g->addWidget(pvname,row,4);
    }
    /** @brief An integer setpoint row. */
    void addIntegerSetpoint(QFormLayout *f,const QString &label,const QString &suffix,int lo,int hi) {
        QWidget *row=new QWidget;QHBoxLayout *h=new QHBoxLayout(row);h->setContentsMargins(0,0,0,0);
        QLineEdit *e=new QLineEdit; e->setValidator(new QIntValidator(lo,hi,e));
        QPushButton *b=new QPushButton("Apply");
        connect(b,&QPushButton::clicked,this,[this,e,b,suffix,lo,hi](){
            bool ok=false;int x=e->text().toInt(&ok);
            if(!ok||x<lo||x>hi){statusBar()->showMessage("Invalid waveform divider",4000);return;}
            m_manager.writePV(pv(suffix),x);
        });
        h->addWidget(e);h->addWidget(b);f->addRow(label,row);
    }
    /** @brief The waveforms tab. */
    QWidget *buildWaveforms() {
        QWidget *w=new QWidget;QGridLayout *g=new QGridLayout(w);
        const QStringList suffixes=QStringList()<<"WF:PICKUP"<<"WF:FWD"<<"WF:REFL"<<"WF:REF"<<"LAT:HIST";
        const QStringList titles=QStringList()<<"Cavity pickup"<<"Forward"<<"Reflected"<<"Reference"<<"Latency history (placeholder)";
        for(int i=0;i<suffixes.size();++i) {
            WaveformView *plot=new WaveformView(titles[i]);g->addWidget(plot,i/2,i%2);
            m_waveforms.insert(pv(suffixes[i]),plot);
        }
        return w;
    }
    /** @brief The diagnostics tab. */
    QWidget *buildDiagnostics() {
        QWidget *w=new QWidget;QVBoxLayout *v=new QVBoxLayout(w);
        QGroupBox *box=new QGroupBox("Controller and simulator status");QGridLayout *g=new QGridLayout(box);
        addDiagnostic(g,0,"Heartbeat","STAT:HEARTBEAT");
        addDiagnostic(g,1,"Pulse sequence","STAT:SEQUENCE");
        addDiagnostic(g,2,"IRQ / pulse count","STAT:IRQ_COUNT");
        addDiagnostic(g,3,"Model overruns","STAT:OVERRUNS");
        addDiagnostic(g,4,"FPGA / model version","STAT:FPGA_VERSION");
        addDiagnostic(g,5,"Published waveform frames","DIAG:FRAMES");
        addDiagnostic(g,6,"Active waveform divider","DIAG:WAVE_DIVIDER_RB");
        v->addWidget(box);
        QGroupBox *lat=new QGroupBox("Latency placeholders");QGridLayout *lg=new QGridLayout(lat);
        addDiagnostic(lg,0,"IRQ task","LAT:IRQ_TASK");
        addDiagnostic(lg,1,"IRQ task maximum","LAT:IRQ_TASK_MAX");
        addDiagnostic(lg,2,"Scanner","LAT:SCAN");
        addDiagnostic(lg,3,"Scanner maximum","LAT:SCAN_MAX");
        addDiagnostic(lg,4,"Waveform publish","LAT:WAVE");
        addDiagnostic(lg,5,"Waveform maximum","LAT:WAVE_MAX");
        addDiagnostic(lg,6,"Missed IRQ count","DIAG:MISSED_IRQ");
        v->addWidget(lat);
        QLabel *warning=new QLabel("The supplied Soft IOC defines these LAT:* channels as placeholders with zero values; they are not measured real-time latency. DIAG:MISSED_IRQ is also a static soft placeholder.");
        warning->setWordWrap(true);warning->setObjectName("hint");v->addWidget(warning);
        v->addStretch();return w;
    }
    /** @brief A diagnostic row: label and value of PV `suffix`. */
    void addDiagnostic(QGridLayout *g,int row,const QString &label,const QString &suffix) {
        QLabel *name=new QLabel(label);QLabel *val=new QLabel("—");val->setObjectName("diagValue");
        g->addWidget(name,row,0);g->addWidget(val,row,1);
        Monitor m;m.value=val;m.unit="";m_monitors.insert(pv(suffix),m);
    }
    /** @brief Register every PV used. */
    void registerAll() {
        QStringList names;
        names << "CTRL:ENABLE"<<"CTRL:RF_ON"<<"CTRL:RESET"
              <<"SP:AMPL"<<"SP:PHASE"<<"SP:PHASE_ROT"<<"SP:DETUNE"
              <<"DIAG:WAVE_DIVIDER"
              <<"RB:AMPL"<<"RB:PHASE"<<"RB:FWD_PWR"<<"RB:REFL_PWR"
              <<"RB:PICKUP_PWR"<<"RB:DETUNE"
              <<"STAT:LOCKED"<<"STAT:INTERLOCK"<<"STAT:HEARTBEAT"
              <<"STAT:SEQUENCE"<<"STAT:IRQ_COUNT"<<"STAT:OVERRUNS"
              <<"STAT:FPGA_VERSION"<<"DIAG:FRAMES"<<"DIAG:WAVE_DIVIDER_RB"
              <<"LAT:IRQ_TASK"<<"LAT:IRQ_TASK_MAX"<<"LAT:SCAN"<<"LAT:SCAN_MAX"
              <<"LAT:WAVE"<<"LAT:WAVE_MAX"<<"LAT:HIST"<<"DIAG:MISSED_IRQ"
              <<"WF:PICKUP"<<"WF:FWD"<<"WF:REFL"<<"WF:REF";
        m_allPVs.clear();
        for(int i=0;i<names.size();++i) {
            QString name=pv(names[i]);m_allPVs<<name;
            if(!m_manager.registerPV(name))
                statusBar()->showMessage("Could not register "+name,5000);
        }
    }
    /** @brief Write `on` to PV `suffix`. */
    void writeBool(const QString &suffix,bool on) {
        const QString name=pv(suffix);
        if(!m_manager.writePV(name,on?1.0:0.0))
            statusBar()->showMessage("Write request rejected: "+name,5000);
    }
    /** @brief Count connected PVs and show it. */
    void onConnection(const QString &name,bool connected) {
        int up=0;
        for(int i=0;i<m_allPVs.size();++i) if(m_manager.isConnected(m_allPVs[i])) ++up;
        m_connection->setText(QString("PVA: %1 / %2 CONNECTED").arg(up).arg(m_allPVs.size()));
        m_connection->setProperty("connected",up==m_allPVs.size());
        m_connection->style()->unpolish(m_connection);m_connection->style()->polish(m_connection);
        statusBar()->showMessage((connected?"Connected: ":"Disconnected: ")+name,2500);
    }
    /**
     * @brief A new value: update its label, editor (unless being edited) or
     *        waveform.
     */
    void onValue(const QString &name,const QVariant &value) {
        if(m_setpointEditors.contains(name) && !m_setpointEditors.value(name)->hasFocus()) {
            m_setpointEditors.value(name)->setText(value.toString());
        }
        if(m_monitors.contains(name)) {
            Monitor m=m_monitors.value(name);
            QString s=value.toString();
            bool ok=false;double d=value.toDouble(&ok);
            if(ok && !m.unit.isEmpty()) s=QString::number(d,'f',3)+" "+m.unit;
            m.value->setText(s);
        }
        QVariantMap enumValue=value.toMap();
        const int enumIndex=enumValue.contains("index")
            ? enumValue.value("index").toInt() : value.toInt();
        if(m_toggles.contains(name)) {
            QCheckBox *cb=m_toggles.value(name);
            const bool was=cb->blockSignals(true);
            cb->setChecked(enumIndex!=0);
            cb->blockSignals(was);
        }
        if(m_status.contains(name)) {
            QLabel *l=m_status.value(name);
            QVariantMap en=enumValue;
            int n=enumIndex;
            QString t=en.contains("text")?en.value("text").toString():QString();
            if(t.isEmpty()) {
                if(name.endsWith("STAT:LOCKED")) t=n?"LOCKED":"UNLOCKED";
                else t=n?"TRIPPED":"OK";
            }
            l->setText(t);
            const bool good = name.endsWith("STAT:LOCKED") ? (n!=0) : (n==0);
            l->setProperty("good",good);
            l->setProperty("bad",!good);
            l->style()->unpolish(l);l->style()->polish(l);
        }
        if(m_waveforms.contains(name)) m_waveforms.value(name)->setSamples(value);
    }
    /** @brief Show an alarm in the status bar. */
    void onAlarm(const QString &name,int severity,int,const QString &message) {
        if(severity>0) {
            statusBar()->showMessage(QString("Alarm %1 on %2: %3").arg(severity).arg(name,message),6000);
        }
    }
    /** @brief Show the outcome of a write. */
    void onWrite(const QString &name,bool success,const QString &message) {
        statusBar()->showMessage(success?("Write completed: "+name):
            ("Write failed: "+name+" — "+message),5000);
    }
    /** @brief The dark style sheet. */
    void applyStyle() {
        setStyleSheet(
          "QMainWindow,QWidget { background:#17232e; color:#e8eef2; font-size:10pt; }"
          "QTabWidget::pane { border:1px solid #354654; }"
          "QTabBar::tab { background:#243442; padding:10px 20px; margin-right:2px; }"
          "QTabBar::tab:selected { background:#087f8c; }"
          "QGroupBox { border:1px solid #405462; border-radius:7px; margin-top:12px; padding:12px; font-weight:bold; }"
          "QGroupBox::title { subcontrol-origin:margin; left:12px; padding:0 5px; }"
          "QLabel#metric { color:#36d6c2; font-size:23pt; font-weight:bold; }"
          "QLabel#unit,QLabel#subtitle,QLabel#hint { color:#9db0bd; }"
          "QLabel#pvname { color:#8297a6; font-size:8pt; }"
          "QLabel#statusValue { color:#f0c674; font-size:18pt; font-weight:bold; }"
          "QLabel#diagValue { color:#36d6c2; font-weight:bold; }"
          "QLabel#connection { background:#254b43; padding:7px 12px; border-radius:5px; color:#8ee4b4; font-weight:bold; }"
          "QLabel#connection[connected=\"false\"] { background:#553b2c; color:#ffc078; }"
          "QLabel[good=\"true\"] { color:#72dfa0; }"
          "QLabel[bad=\"true\"] { color:#ff7373; }"
          "QLineEdit { background:#243442; border:1px solid #536b7b; border-radius:4px; padding:7px; color:white; }"
          "QPushButton { background:#087f8c; border:0; border-radius:4px; padding:8px 14px; color:white; font-weight:bold; }"
          "QPushButton:hover { background:#0b9aa7; }"
          "QCheckBox { spacing:8px; padding:8px; }"
          "QStatusBar { background:#101820; color:#a9bbc8; }"
        );
    }
};

/** @brief RFControlOperator: show the window. */
int main(int argc,char **argv) {
    QApplication app(argc,argv);
    QApplication::setApplicationName("RFControl");
    QApplication::setOrganizationName("PARAS");
    RFControlWindow window;
    window.show();
    return app.exec();
}

#include "main.moc"
