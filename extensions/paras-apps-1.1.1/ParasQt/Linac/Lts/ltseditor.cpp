// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ltseditor.cpp
 * @brief Implementation of ltseditor.h (see the header).
 */
#include "ltseditor.h"
#include "ParasPVManager.h"
#include "ParasPVLineEdit.h"
#include "ParasPVLabel.h"
#include <QSettings>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QStringList>

/** @brief The editor of the PVs in `settingsFile`. */
LtsEditor::LtsEditor(const QString &settingsFile, QWidget *parent) : QWidget(parent), m_rows(0)
{
    QSettings s(settingsFile, QSettings::IniFormat);
    m_tooltip = s.value("LTS_EDITOR_TOOLTIP").toString();
    QStringList cols;
    const QVariant colv = s.value("LTS_COLUMNS", QString("On time, Delay"));
    for (const QString &c : (colv.type() == QVariant::StringList ? colv.toStringList() : colv.toString().split(',')))
        if (!c.trimmed().isEmpty()) cols << c.trimmed();
    m_rows = qMax(0, s.value("LTS_ROW_COUNT", 0).toInt());

    QGridLayout *g = new QGridLayout;
    g->setHorizontalSpacing(10);
    g->setVerticalSpacing(4);
    for (int c = 0; c < cols.size(); ++c) {
        QLabel *h = new QLabel(QString("<b>%1</b>").arg(cols.at(c)), this);
        h->setAlignment(Qt::AlignCenter);
        g->addWidget(h, 0, 1 + 2 * c, 1, 2);
    }
    ParasPVManager *m = ParasPVManager::shared();
    for (int r = 0; r < m_rows; ++r) {
        QLabel *name = new QLabel(s.value(QString("LTS_ROW_%1_NAME").arg(r)).toString(), this);
        name->setStyleSheet("color:#006400; font-weight:bold;");
        g->addWidget(name, 1 + r, 0);
        for (int c = 0; c < cols.size(); ++c) {
            const QString set = s.value(QString("LTS_ROW_%1_COL_%2_SET").arg(r).arg(c)).toString().trimmed();
            const QString rb = s.value(QString("LTS_ROW_%1_COL_%2_RB").arg(r).arg(c)).toString().trimmed();
            if (set.isEmpty()) continue;
            ParasPVLineEdit *e = new ParasPVLineEdit(m, this);
            e->setPVName(set);
            e->setFixedWidth(110);
            e->setToolTip(tr("%1\nType a value and press Enter").arg(set));
            connect(e, &ParasPVLineEdit::writeCompleted, this, [this, set](bool ok, const QString &msg) {
                emit message(ok ? tr("%1 written").arg(set) : tr("%1: %2").arg(set, msg));
            });
            g->addWidget(e, 1 + r, 1 + 2 * c);
            if (!rb.isEmpty()) {
                ParasPVLabel *l = new ParasPVLabel(m, this);
                l->setPVName(rb);
                l->setMinimumWidth(90);
                l->setStyleSheet("color:blue; font-weight:bold;");
                l->setToolTip(rb);
                g->addWidget(l, 1 + r, 2 + 2 * c);
            }
        }
    }
    QHBoxLayout *h = new QHBoxLayout;
    h->addLayout(g);
    h->addStretch(1);
    QVBoxLayout *v = new QVBoxLayout(this);
    if (m_rows == 0) {
        QLabel *none = new QLabel(tr("LTS: no rows configured (LTS_ROW_COUNT in Settings.ini)"), this);
        none->setStyleSheet("color:grey;");
        v->addWidget(none);
    }
    v->addLayout(h);
    v->addStretch(1);
}
