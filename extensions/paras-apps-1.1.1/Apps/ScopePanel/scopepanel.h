// SPDX-License-Identifier: LicenseRef-PARAS
#ifndef SCOPEPANEL_H
#define SCOPEPANEL_H
/**
 * @file scopepanel.h
 * @brief ScopePanel: the GUI of the scope IOC (asyn's testAsynPortDriver ported
 *        to PARAS, docs/examples/paras-asyn-port-demo).
 *
 * Records P+R, e.g. testAPD:scope1:. Run/Stop, the two mbbo menus as combo
 * boxes filled from the IOC's enum strings, setpoints as ParasPVLineEdit,
 * read-backs as ParasPVLabel, the trace in a ScopeView. One ParasPVManager for
 * all PVs.
 */
#include <QWidget>
class ParasPVManager;
class QComboBox;
class QLabel;
class ScopeView;
/** @brief The scope panel: controls and the waveform of a scope IOC. */
class ScopePanel : public QWidget
{
    Q_OBJECT
public:
    ScopePanel(ParasPVManager *pvs, const QString &prefix, QWidget *parent = nullptr);
    static QStringList pvNames();      ///< every record the panel uses (for tests)
private:
    /** @brief The PV `name` with the prefix. */
    QString pv(const char *name) const { return m_prefix + name; }
    QComboBox *menu(const char *record);
    void onValue(const QString &name, const QVariant &value);
    void onDisplay(const QString &name);
    void onWrite(const QString &name, bool ok, const QString &message);
    ParasPVManager *m_pvs;
    QString m_prefix;                   ///< "pva://testAPD:scope1:"
    ScopeView *m_view;
    QComboBox *m_timePerDiv, *m_voltsPerDiv;
    QLabel *m_message;
};
#endif
