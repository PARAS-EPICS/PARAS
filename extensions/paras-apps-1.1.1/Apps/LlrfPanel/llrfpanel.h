// SPDX-License-Identifier: LicenseRef-PARAS
#ifndef LLRFPANEL_H
#define LLRFPANEL_H
/**
 * @file llrfpanel.h
 * @brief LlrfPanel: one LLRF cavity of the tutorial's llrf IOC (records P+R,
 *        e.g. LLRF:CAV1:).
 *
 * Read-backs as ParasPVLabel (value, units, alarm colour), setpoints as
 * ParasPVLineEdit, Run/Stop with writePV, the amplitude waveform in a
 * WaveformView. Every PV goes through one ParasPVManager.
 */
#include <QWidget>

class ParasPVManager;
class QLabel;
class WaveformView;

/** @brief The LLRF panel: setpoints, readbacks and waveforms. */
class LlrfPanel : public QWidget
{
    Q_OBJECT
public:
    LlrfPanel(ParasPVManager *pvs, const QString &prefix, QWidget *parent = nullptr);

private:
    QString pv(const char *name) const { return m_prefix + name; }
    void onValue(const QString &name, const QVariant &value);
    void onWrite(const QString &name, bool ok, const QString &message);

    ParasPVManager *m_pvs;
    QString m_prefix;                   ///< "pva://LLRF:CAV1:"
    WaveformView *m_amp;
    QLabel *m_message;
};
#endif
