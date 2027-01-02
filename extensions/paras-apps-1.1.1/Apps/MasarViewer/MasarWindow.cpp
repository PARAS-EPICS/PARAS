// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file MasarWindow.cpp
 * @brief MasarWindow.
 *
 * See MasarWindow.h.
 */
#include "MasarWindow.h"

#include "ParasArchiveClient.h"
#include "ParasBranding.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QBrush>
#include <QColor>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QKeySequence>
#include <QLineEdit>
#include <QMap>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSpinBox>
#include <QSplitter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTextBrowser>
#include <QTextStream>
#include <QThread>
#include <QVBoxLayout>
#include <QVector>

#include <cmath>

namespace {

/** @brief Columns of a snapshot tab. */
enum SnapshotColumn { COL_PV, COL_VALUE, COL_LIVE, COL_DIFF, COL_SEVERITY, COL_STATUS, COL_TIME, COL_NOT_RESTORE,
                      COL_RESULT, COL_COUNT };

const int RowRole = Qt::UserRole + 1;        ///< the archived row (QVariantMap) on the PV item

/** @brief A value as text (arrays as a list). */
QString valueText(const QVariant& v)
{
    if(v.userType() == QMetaType::QVariantList)
    {
        const QVariantList list = v.toList();
        QStringList parts;
        for(int i = 0; i < list.size() && i < 8; ++i)
            parts << list[i].toString();
        return QStringLiteral("[%1 elements] ").arg(list.size()) + parts.join(QStringLiteral(", ")) +
               (list.size() > 8 ? QStringLiteral(", ...") : QString());
    }
    if(v.userType() == QMetaType::QVariantMap)
    {
        const QVariantMap m = v.toMap();
        return m.value(QStringLiteral("choice")).toString() + QStringLiteral(" (") +
               m.value(QStringLiteral("index")).toString() + QStringLiteral(")");
    }
    if(v.userType() == QMetaType::Double)
        return QString::number(v.toDouble(), 'g', 12);
    return v.toString();
}

/**
 * @brief |a - b| (largest element difference for waveforms); NaN when not
 *        numeric.
 */
double difference(const QVariant& a, const QVariant& b)
{
    if(a.userType() == QMetaType::QVariantList && b.userType() == QMetaType::QVariantList)
    {
        const QVariantList x = a.toList(), y = b.toList();
        if(x.size() != y.size())
            return INFINITY;
        double worst = 0;
        for(int i = 0; i < x.size(); ++i)
            worst = std::max(worst, std::fabs(x[i].toDouble() - y[i].toDouble()));
        return worst;
    }
    if(a.userType() == QMetaType::QVariantMap && b.userType() == QMetaType::QVariantMap)
        return a.toMap().value(QStringLiteral("index")).toInt() == b.toMap().value(QStringLiteral("index")).toInt() ? 0 : 1;
    bool okA = false, okB = false;
    const double da = a.toDouble(&okA), db = b.toDouble(&okB);
    if(okA && okB)
        return std::fabs(da - db);
    return a.toString() == b.toString() ? 0 : NAN;
}

/**
 * @brief MASAR PV search: * any, ? one character, [m-n] range, [!set] not in
 *        set.
 */
QRegularExpression masarPattern(const QString& pattern)
{
    QString re;
    for(int i = 0; i < pattern.size(); ++i)
    {
        const QChar c = pattern[i];
        if(c == QLatin1Char('*'))
            re += QStringLiteral(".*");
        else if(c == QLatin1Char('?'))
            re += QLatin1Char('.');
        else if(c == QLatin1Char('['))
        {
            const int end = pattern.indexOf(QLatin1Char(']'), i + 1);
            if(end < 0)
            {
                re += QStringLiteral("\\[");
                continue;
            }
            QString set = pattern.mid(i + 1, end - i - 1);
            if(set.startsWith(QLatin1Char('!')))
                set[0] = QLatin1Char('^');
            re += QLatin1Char('[') + set + QLatin1Char(']');
            i = end;
        }
        else
            re += QRegularExpression::escape(QString(c));
    }
    return QRegularExpression(QRegularExpression::anchoredPattern(re));
}

/** @brief A read-only table with `headers`. */
QTableWidget* makeTable(const QStringList& headers, QWidget* parent)
{
    QTableWidget* t = new QTableWidget(0, headers.size(), parent);
    t->setHorizontalHeaderLabels(headers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSortingEnabled(true);
    t->horizontalHeader()->setStretchLastSection(true);
    t->verticalHeader()->setDefaultSectionSize(22);
    return t;
}

/** @brief A read-only table item. */
QTableWidgetItem* item(const QString& text)
{
    QTableWidgetItem* it = new QTableWidgetItem(text);
    it->setToolTip(text);
    return it;
}

const char* kWelcome =
    "<h3>MASAR on PARAS</h3>"
    "<p>MASAR does MAchine Snapshot, Archiving and Retrieve. This viewer works on the PARAS archive service "
    "(paras-archive-service), whatever database the archive uses.</p>"
    "<p><b>Quick start</b></p><ol>"
    "<li>To restore the machine to a snapshot: select a row in the config table, Select Snapshot(s), double-click a "
    "snapshot, then <i>Restore Machine</i>.</li>"
    "<li>To save a machine snapshot: select a config, then <i>Save Machine Snapshot...</i> and give a concise "
    "description (under 80 characters).</li>"
    "<li>To compare snapshots: Ctrl+click several snapshots, then <i>Compare Snapshots...</i>.</li>"
    "<li>To search PVs in a snapshot: <i>PV Search</i> (Ctrl+F) with * (any), ? (one character), [m-n] (a range) "
    "and [!set] (not in the set), e.g. *BPM:[1-3]*. Searching again refines the result.</li>"
    "<li>To restore part of a snapshot: tick <i>Not Restore</i> for PVs to leave alone, or filter with PV Search: "
    "only the visible, unticked PVs are restored.</li></ol>"
    "<p><b>Tips</b>: hover over a control for help; tables sort by column and copy with Ctrl+C. "
    "Snapshots saved here take the latest archived value of each PV of the config.</p>";

} // namespace

/**
 * @brief The viewer of archive service `service`; it loads the systems and
 *        configurations.
 */
MasarWindow::MasarWindow(const QString& service, double timeoutSeconds, QWidget* parent)
    : QWidget(parent), archive_(new ParasArchiveClient(service, timeoutSeconds, this))
{
    setWindowTitle(QStringLiteral("MASAR Viewer - ") + service);

    // ---- left: configs and snapshots ----
    QWidget* left = new QWidget(this);
    QVBoxLayout* leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    QFormLayout* configForm = new QFormLayout();
    system_ = new QComboBox(left);
    system_->setToolTip(QStringLiteral("Machine / system: Linac, LEHIPA, BPM system, ..."));
    configFilter_ = new QLineEdit(QStringLiteral("*"), left);
    configFilter_->setToolTip(QStringLiteral("Config name pattern: * any, ? one character"));
    configForm->addRow(QStringLiteral("System"), system_);
    configForm->addRow(QStringLiteral("Config Filter"), configFilter_);
    leftLayout->addLayout(configForm);
    QPushButton* selectConfigsButton = new QPushButton(QStringLiteral("Select Config(s)"), left);
    leftLayout->addWidget(selectConfigsButton);
    configs_ = makeTable({QStringLiteral("Name"), QStringLiteral("Description"), QStringLiteral("System"),
                          QStringLiteral("PVs")}, left);
    configs_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    leftLayout->addWidget(configs_, 1);

    QFormLayout* snapForm = new QFormLayout();
    snapshotDesc_ = new QLineEdit(QStringLiteral("*"), left);
    snapshotDesc_->setToolTip(QStringLiteral("Snapshot description pattern"));
    author_ = new QLineEdit(QStringLiteral("*"), left);
    author_->setToolTip(QStringLiteral("Author pattern"));
    snapForm->addRow(QStringLiteral("Snapshot Desc"), snapshotDesc_);
    snapForm->addRow(QStringLiteral("Author"), author_);
    leftLayout->addLayout(snapForm);
    useTimeRange_ = new QCheckBox(QStringLiteral("Use time range:"), left);
    leftLayout->addWidget(useTimeRange_);
    QFormLayout* timeForm = new QFormLayout();
    from_ = new QDateTimeEdit(QDateTime::currentDateTime().addDays(-7), left);
    to_ = new QDateTimeEdit(QDateTime::currentDateTime().addDays(1), left);
    for(QDateTimeEdit* e : {from_, to_})
    {
        e->setDisplayFormat(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        e->setCalendarPopup(true);
        e->setEnabled(false);
    }
    timeForm->addRow(QStringLiteral("From:"), from_);
    timeForm->addRow(QStringLiteral("To:"), to_);
    leftLayout->addLayout(timeForm);
    QPushButton* selectSnapshotsButton = new QPushButton(QStringLiteral("Select Snapshot(s)"), left);
    leftLayout->addWidget(selectSnapshotsButton);
    snapshots_ = makeTable({QStringLiteral("ID"), QStringLiteral("Config"), QStringLiteral("Description"),
                            QStringLiteral("Author"), QStringLiteral("Saved"), QStringLiteral("Values at"),
                            QStringLiteral("PVs")}, left);
    snapshots_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    leftLayout->addWidget(snapshots_, 2);

    // ---- right: snapshot tabs ----
    tabs_ = new QTabWidget(this);
    tabs_->setTabsClosable(true);
    QTextBrowser* welcome = new QTextBrowser(tabs_);
    welcome->setHtml(QString::fromLatin1(kWelcome));
    tabs_->addTab(welcome, QStringLiteral("Welcome to MASAR"));

    QSplitter* split = new QSplitter(Qt::Horizontal, this);
    split->addWidget(left);
    split->addWidget(tabs_);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 3);

    // ---- bottom: actions ----
    snapshotId_ = new QLineEdit(this);
    snapshotId_->setPlaceholderText(QStringLiteral("snapshot id"));
    QPushButton* byId = new QPushButton(QStringLiteral("search a snapshot by its ID"), this);
    QPushButton* restore = new QPushButton(QStringLiteral("Restore Machine"), this);
    restore->setToolTip(QStringLiteral("Write the shown snapshot to the machine (visible PVs without 'Not Restore')"));
    QPushButton* live = new QPushButton(QStringLiteral("Compare Live Machine"), this);
    QPushButton* save = new QPushButton(QStringLiteral("Save Machine Snapshot ..."), this);
    QPushButton* compare = new QPushButton(QStringLiteral("Compare Snapshots..."), this);
    QPushButton* exportFile = new QPushButton(QStringLiteral("Export Snapshot to File ..."), this);
    QPushButton* display = new QPushButton(QStringLiteral("Display Snapshot(s)"), this);
    QPushButton* ramp = new QPushButton(QStringLiteral("Ramping Machine..."), this);
    ramp->setToolTip(QStringLiteral("Go from the live values to the snapshot in steps (numeric scalar PVs)"));
    pvPattern_ = new QLineEdit(this);
    pvPattern_->setPlaceholderText(QStringLiteral("e.g. *BPM:[1-3]*"));
    QPushButton* search = new QPushButton(QStringLiteral("PV Search"), this);
    search->setShortcut(QKeySequence(QStringLiteral("Ctrl+F")));
    status_ = new QLabel(this);

    QHBoxLayout* row1 = new QHBoxLayout();
    row1->addWidget(snapshotId_);
    row1->addWidget(byId);
    row1->addWidget(restore);
    row1->addWidget(live);
    row1->addWidget(save);
    row1->addWidget(compare);
    row1->addWidget(exportFile);
    QHBoxLayout* row2 = new QHBoxLayout();
    row2->addWidget(display);
    row2->addWidget(ramp);
    row2->addWidget(status_, 1);
    row2->addWidget(pvPattern_);
    row2->addWidget(search);
    row2->addWidget(ParasBranding::createBadge(this));      // a QWidget window: the badge is placed here

    QVBoxLayout* top = new QVBoxLayout(this);
    top->addWidget(split, 1);
    top->addLayout(row1);
    top->addLayout(row2);

    connect(selectConfigsButton, &QPushButton::clicked, this, &MasarWindow::selectConfigs);
    connect(configFilter_, &QLineEdit::returnPressed, this, &MasarWindow::selectConfigs);
    connect(system_, &QComboBox::currentTextChanged, this, [this](const QString&) { selectConfigs(); });
    connect(configs_, &QTableWidget::itemSelectionChanged, this, &MasarWindow::selectSnapshots);
    connect(selectSnapshotsButton, &QPushButton::clicked, this, &MasarWindow::selectSnapshots);
    connect(useTimeRange_, &QCheckBox::toggled, from_, &QWidget::setEnabled);
    connect(useTimeRange_, &QCheckBox::toggled, to_, &QWidget::setEnabled);
    connect(snapshots_, &QTableWidget::cellDoubleClicked, this, [this](int, int) { displaySnapshots(); });
    connect(display, &QPushButton::clicked, this, &MasarWindow::displaySnapshots);
    connect(byId, &QPushButton::clicked, this, &MasarWindow::searchById);
    connect(snapshotId_, &QLineEdit::returnPressed, this, &MasarWindow::searchById);
    connect(restore, &QPushButton::clicked, this, &MasarWindow::restoreMachine);
    connect(live, &QPushButton::clicked, this, &MasarWindow::compareLive);
    connect(save, &QPushButton::clicked, this, &MasarWindow::saveSnapshot);
    connect(compare, &QPushButton::clicked, this, &MasarWindow::compareSnapshots);
    connect(exportFile, &QPushButton::clicked, this, &MasarWindow::exportSnapshot);
    connect(ramp, &QPushButton::clicked, this, &MasarWindow::rampMachine);
    connect(search, &QPushButton::clicked, this, &MasarWindow::pvSearch);
    connect(pvPattern_, &QLineEdit::returnPressed, this, &MasarWindow::pvSearch);
    connect(tabs_, &QTabWidget::tabCloseRequested, this, &MasarWindow::closeTab);

    resize(1200, 800);
    loadSystems();
    selectConfigs();
}

// ---- helpers ------------------------------------------------------------------------

/**
 * @brief Show or clear the wait cursor.
 *
 * @return `on`
 */
bool MasarWindow::busy(bool on)
{
    if(on)
        QApplication::setOverrideCursor(Qt::WaitCursor);
    else
        QApplication::restoreOverrideCursor();
    return on;
}

/** @brief Show the last archive error after `what`. */
void MasarWindow::showError(const QString& what)
{
    QMessageBox::warning(this, QStringLiteral("MASAR"), what + QStringLiteral(":\n") + archive_->lastError());
}

/** @brief Load the systems into the filter. */
void MasarWindow::loadSystems()
{
    busy(true);
    const QVariantList configs = archive_->listConfigs();
    busy(false);
    QSet<QString> systems;
    for(const QVariant& c : configs)
        systems.insert(c.toMap().value(QStringLiteral("system")).toString());
    QStringList sorted = systems.values();
    sorted.sort();
    system_->blockSignals(true);
    system_->clear();
    system_->addItem(QStringLiteral("*"));
    for(const QString& s : sorted)
        if(!s.isEmpty())
            system_->addItem(s);
    system_->blockSignals(false);
    if(!archive_->lastError().isEmpty())
        status_->setText(QStringLiteral("archive service: ") + archive_->lastError());
}

/** @brief The names of the selected configurations. */
QStringList MasarWindow::selectedConfigs() const
{
    QStringList out;
    const QList<QTableWidgetItem*> items = configs_->selectedItems();
    for(QTableWidgetItem* it : items)
        if(it->column() == 0)
            out << it->text();
    return out;
}

/** @brief The ids of the selected snapshots. */
QStringList MasarWindow::selectedSnapshotIds() const
{
    QStringList out;
    const QList<QTableWidgetItem*> items = snapshots_->selectedItems();
    for(QTableWidgetItem* it : items)
        if(it->column() == 0)
            out << it->text();
    return out;
}

/** @brief The snapshot table of the current tab, or null. */
QTableWidget* MasarWindow::currentSnapshotTable() const
{
    return qobject_cast<QTableWidget*>(tabs_->currentWidget());
}

// ---- configs and snapshots ------------------------------------------------------------

/** @brief List the configurations of the selected system. */
void MasarWindow::selectConfigs()
{
    busy(true);
    const QVariantList configs = archive_->listConfigs(system_->currentText(), configFilter_->text());
    busy(false);
    configs_->setSortingEnabled(false);
    configs_->setRowCount(0);
    for(const QVariant& v : configs)
    {
        const QVariantMap c = v.toMap();
        const int row = configs_->rowCount();
        configs_->insertRow(row);
        configs_->setItem(row, 0, item(c.value(QStringLiteral("name")).toString()));
        configs_->setItem(row, 1, item(c.value(QStringLiteral("description")).toString()));
        configs_->setItem(row, 2, item(c.value(QStringLiteral("system")).toString()));
        configs_->setItem(row, 3, item(c.value(QStringLiteral("count")).toString()));
    }
    configs_->setSortingEnabled(true);
    configs_->resizeColumnsToContents();
    status_->setText(QStringLiteral("%1 configs").arg(configs.size()));
}

/** @brief List the snapshots of the selected configurations. */
void MasarWindow::selectSnapshots()
{
    QStringList names = selectedConfigs();
    if(names.isEmpty())
        names << QString();                                   // every config
    const QString start = useTimeRange_->isChecked() ? from_->dateTime().toUTC().toString(Qt::ISODate) : QString();
    const QString end = useTimeRange_->isChecked() ? to_->dateTime().toUTC().toString(Qt::ISODate) : QString();
    busy(true);
    QVariantList all;
    for(const QString& name : names)
        all += archive_->listSnapshots(name, snapshotDesc_->text(), author_->text(), start, end);
    busy(false);
    snapshots_->setSortingEnabled(false);
    snapshots_->setRowCount(0);
    for(const QVariant& v : all)
    {
        const QVariantMap s = v.toMap();
        const int row = snapshots_->rowCount();
        snapshots_->insertRow(row);
        snapshots_->setItem(row, 0, item(s.value(QStringLiteral("id")).toString()));
        snapshots_->setItem(row, 1, item(s.value(QStringLiteral("name")).toString()));
        snapshots_->setItem(row, 2, item(s.value(QStringLiteral("comment")).toString()));
        snapshots_->setItem(row, 3, item(s.value(QStringLiteral("author")).toString()));
        snapshots_->setItem(row, 4, item(s.value(QStringLiteral("created")).toString()));
        snapshots_->setItem(row, 5, item(s.value(QStringLiteral("at")).toString()));
        snapshots_->setItem(row, 6, item(s.value(QStringLiteral("count")).toString()));
    }
    snapshots_->setSortingEnabled(true);
    snapshots_->sortItems(4, Qt::DescendingOrder);
    snapshots_->resizeColumnsToContents();
    status_->setText(QStringLiteral("%1 snapshots").arg(all.size()));
}

/** @brief Open snapshot `id` in a tab (or show its tab). */
void MasarWindow::openSnapshot(const QString& id)
{
    for(int i = 0; i < tabs_->count(); ++i)
        if(QTableWidget* t = qobject_cast<QTableWidget*>(tabs_->widget(i)))
            if(t->property("snapshotId").toString() == id)
            {
                tabs_->setCurrentIndex(i);
                return;
            }
    busy(true);
    const QVariantList rows = archive_->retrieveSnapshot(id);
    busy(false);
    if(rows.isEmpty())
    {
        showError(QStringLiteral("Snapshot ") + id);
        return;
    }
    QTableWidget* t = makeTable({QStringLiteral("PV"), QStringLiteral("Saved value"), QStringLiteral("Live value"),
                                 QStringLiteral("Difference"), QStringLiteral("Severity"), QStringLiteral("Status"),
                                 QStringLiteral("Timestamp"), QStringLiteral("Not Restore"),
                                 QStringLiteral("Restore result")}, tabs_);
    t->setProperty("snapshotId", id);
    t->setSortingEnabled(false);
    for(const QVariant& v : rows)
    {
        const QVariantMap r = v.toMap();
        const int row = t->rowCount();
        t->insertRow(row);
        QTableWidgetItem* pv = item(r.value(QStringLiteral("pv")).toString());
        pv->setData(RowRole, r);
        t->setItem(row, COL_PV, pv);
        const bool missing = r.value(QStringLiteral("event")).toString() != QLatin1String("value");
        t->setItem(row, COL_VALUE, item(missing ? QStringLiteral("*** ") + r.value(QStringLiteral("event")).toString()
                                                : valueText(r.value(QStringLiteral("value")))));
        t->setItem(row, COL_LIVE, item(QString()));
        t->setItem(row, COL_DIFF, item(QString()));
        t->setItem(row, COL_SEVERITY, item(r.value(QStringLiteral("severity")).toString()));
        t->setItem(row, COL_STATUS, item(r.value(QStringLiteral("message")).toString()));
        t->setItem(row, COL_TIME, item(r.value(QStringLiteral("time")).toString()));
        QTableWidgetItem* keep = new QTableWidgetItem();
        keep->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled);
        keep->setCheckState(missing ? Qt::Checked : Qt::Unchecked);
        t->setItem(row, COL_NOT_RESTORE, keep);
        t->setItem(row, COL_RESULT, item(QString()));
    }
    t->setSortingEnabled(true);
    t->resizeColumnsToContents();
    tabs_->addTab(t, id);
    tabs_->setCurrentWidget(t);
}

/** @brief Open the selected snapshots. */
void MasarWindow::displaySnapshots()
{
    const QStringList ids = selectedSnapshotIds();
    if(ids.isEmpty())
    {
        QMessageBox::information(this, QStringLiteral("MASAR"), QStringLiteral("Select one or more snapshots first."));
        return;
    }
    for(const QString& id : ids)
        openSnapshot(id);
}

/** @brief Open the snapshot whose id was typed. */
void MasarWindow::searchById()
{
    const QString id = snapshotId_->text().trimmed();
    if(!id.isEmpty())
        openSnapshot(id);
}

/** @brief Close a snapshot tab (not the first). */
void MasarWindow::closeTab(int index)
{
    if(index == 0)
        return;                                                // the welcome tab stays
    QWidget* w = tabs_->widget(index);
    tabs_->removeTab(index);
    w->deleteLater();
}

// ---- saving -----------------------------------------------------------------------------

/** @brief Save a snapshot of the selected configurations. */
void MasarWindow::saveSnapshot()
{
    const QStringList configs = selectedConfigs();
    if(configs.size() != 1)
    {
        QMessageBox::information(this, QStringLiteral("MASAR"), QStringLiteral("Select one config to save a snapshot of."));
        return;
    }
    bool ok = false;
    const QString desc = QInputDialog::getText(this, QStringLiteral("Save Machine Snapshot"),
                                               QStringLiteral("Description for %1 (under 80 characters), e.g. "
                                                              "\"SBM EmitX and Y 69 nm. This is golden\":").arg(configs[0]),
                                               QLineEdit::Normal, QString(), &ok);
    if(!ok)
        return;
    if(desc.trimmed().isEmpty() || desc.size() >= 80)
    {
        QMessageBox::warning(this, QStringLiteral("MASAR"), QStringLiteral("Give a description of 1 to 79 characters."));
        return;
    }
    busy(true);
    const QString id = archive_->saveSnapshot(configs[0], QStringList(), QString(), desc.trimmed());
    busy(false);
    if(id.isEmpty())
    {
        showError(QStringLiteral("Saving the snapshot"));
        return;
    }
    status_->setText(QStringLiteral("saved snapshot ") + id);
    selectSnapshots();
    openSnapshot(id);
}

// ---- restore and ramp ---------------------------------------------------------------------

/**
 * @brief The rows of table `t` to restore: shown and not marked "not restore".
 */
QVariantList MasarWindow::rowsToRestore(QTableWidget* t) const
{
    QVariantList rows;
    for(int r = 0; r < t->rowCount(); ++r)
    {
        if(t->isRowHidden(r) || t->item(r, COL_NOT_RESTORE)->checkState() == Qt::Checked)
            continue;
        rows.append(t->item(r, COL_PV)->data(RowRole));
    }
    return rows;
}

/** @brief Write the snapshot's values back (after confirmation). */
void MasarWindow::restoreMachine()
{
    QTableWidget* t = currentSnapshotTable();
    if(t == nullptr)
    {
        QMessageBox::information(this, QStringLiteral("MASAR"), QStringLiteral("Display a snapshot first."));
        return;
    }
    const QVariantList rows = rowsToRestore(t);
    if(rows.isEmpty())
        return;
    if(QMessageBox::question(this, QStringLiteral("Restore Machine"),
                             QStringLiteral("Write %1 PVs of snapshot %2 to the machine?")
                                 .arg(rows.size())
                                 .arg(t->property("snapshotId").toString())) != QMessageBox::Yes)
        return;
    busy(true);
    const QVariantList report = archive_->restore(rows);
    busy(false);
    int written = 0;
    QMap<QString, QVariantMap> byPv;
    for(const QVariant& v : report)
        byPv.insert(v.toMap().value(QStringLiteral("pv")).toString(), v.toMap());
    t->setSortingEnabled(false);
    for(int r = 0; r < t->rowCount(); ++r)
    {
        const QString pv = t->item(r, COL_PV)->text();
        if(!byPv.contains(pv))
            continue;
        const QVariantMap m = byPv.value(pv);
        const QString outcome = m.value(QStringLiteral("outcome")).toString();
        if(outcome == QLatin1String("written"))
            ++written;
        QTableWidgetItem* res = item(outcome + (m.value(QStringLiteral("message")).toString().isEmpty()
                                                    ? QString()
                                                    : QStringLiteral(": ") + m.value(QStringLiteral("message")).toString()));
        res->setForeground(outcome == QLatin1String("written") ? QBrush(Qt::darkGreen) : QBrush(Qt::red));
        t->setItem(r, COL_RESULT, res);
    }
    t->setSortingEnabled(true);
    status_->setText(QStringLiteral("restored %1 of %2 PVs").arg(written).arg(rows.size()));
}

/** @brief Ramp to the snapshot's values in a number of steps. */
void MasarWindow::rampMachine()
{
    QTableWidget* t = currentSnapshotTable();
    if(t == nullptr)
    {
        QMessageBox::information(this, QStringLiteral("MASAR"), QStringLiteral("Display a snapshot first."));
        return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Ramping Machine"));
    QFormLayout* form = new QFormLayout(&dialog);
    QSpinBox* steps = new QSpinBox(&dialog);
    steps->setRange(1, 1000);
    steps->setValue(10);
    QSpinBox* interval = new QSpinBox(&dialog);
    interval->setRange(10, 60000);
    interval->setValue(500);
    interval->setSuffix(QStringLiteral(" ms"));
    form->addRow(QStringLiteral("Steps"), steps);
    form->addRow(QStringLiteral("Interval"), interval);
    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if(dialog.exec() != QDialog::Accepted)
        return;

    const QVariantList target = rowsToRestore(t);
    QStringList pvs, protocols;
    for(const QVariant& v : target)
    {
        pvs << v.toMap().value(QStringLiteral("pv")).toString();
        protocols << v.toMap().value(QStringLiteral("protocol")).toString();
    }
    busy(true);
    const QVariantList live = archive_->liveValues(pvs, protocols);
    /* Numeric scalars move linearly from live to saved; everything else is
     * written with the last step. */
    for(int step = 1; step <= steps->value(); ++step)
    {
        const double f = static_cast<double>(step) / steps->value();
        QVariantList rows;
        for(int i = 0; i < target.size(); ++i)
        {
            QVariantMap row = target[i].toMap();
            const QVariant saved = row.value(QStringLiteral("value"));
            const QVariantMap now = live.value(i).toMap();
            const bool scalar = row.value(QStringLiteral("kind")).toString() == QLatin1String("number") &&
                                !row.value(QStringLiteral("array")).toBool();
            if(scalar && now.value(QStringLiteral("connected")).toBool())
                row.insert(QStringLiteral("value"),
                           now.value(QStringLiteral("value")).toDouble() +
                               f * (saved.toDouble() - now.value(QStringLiteral("value")).toDouble()));
            else if(step != steps->value())
                continue;
            rows.append(row);
        }
        archive_->restore(rows);
        status_->setText(QStringLiteral("ramping: step %1 of %2").arg(step).arg(steps->value()));
        QApplication::processEvents();
        if(step != steps->value())
            QThread::msleep(static_cast<unsigned long>(interval->value()));
    }
    busy(false);
    status_->setText(QStringLiteral("ramped %1 PVs in %2 steps").arg(target.size()).arg(steps->value()));
}

// ---- comparing -----------------------------------------------------------------------------

/** @brief Compare the snapshot with the live values. */
void MasarWindow::compareLive()
{
    QTableWidget* t = currentSnapshotTable();
    if(t == nullptr)
    {
        QMessageBox::information(this, QStringLiteral("MASAR"), QStringLiteral("Display a snapshot first."));
        return;
    }
    QStringList pvs, protocols;
    for(int r = 0; r < t->rowCount(); ++r)
    {
        const QVariantMap row = t->item(r, COL_PV)->data(RowRole).toMap();
        pvs << row.value(QStringLiteral("pv")).toString();
        protocols << row.value(QStringLiteral("protocol")).toString();
    }
    busy(true);
    const QVariantList live = archive_->liveValues(pvs, protocols);
    busy(false);
    t->setSortingEnabled(false);
    int differ = 0;
    for(int r = 0; r < t->rowCount() && r < live.size(); ++r)
    {
        const QVariantMap now = live[r].toMap();
        const QVariantMap saved = t->item(r, COL_PV)->data(RowRole).toMap();
        if(!now.value(QStringLiteral("connected")).toBool())
        {
            t->setItem(r, COL_LIVE, item(QStringLiteral("*** not connected")));
            t->setItem(r, COL_DIFF, item(QString()));
            continue;
        }
        t->setItem(r, COL_LIVE, item(valueText(now.value(QStringLiteral("value")))));
        const double d = difference(saved.value(QStringLiteral("value")), now.value(QStringLiteral("value")));
        QTableWidgetItem* diff = item(std::isnan(d) ? QStringLiteral("differs") : QString::number(d, 'g', 6));
        if(!(d == 0))
        {
            diff->setBackground(QBrush(QColor(255, 220, 200)));
            ++differ;
        }
        t->setItem(r, COL_DIFF, diff);
    }
    t->setSortingEnabled(true);
    t->resizeColumnsToContents();
    status_->setText(QStringLiteral("%1 of %2 PVs differ from the live machine").arg(differ).arg(t->rowCount()));
}

/** @brief Compare two snapshots. */
void MasarWindow::compareSnapshots()
{
    const QStringList ids = selectedSnapshotIds();
    if(ids.size() < 2)
    {
        QMessageBox::information(this, QStringLiteral("MASAR"), QStringLiteral("Ctrl+click two or more snapshots."));
        return;
    }
    busy(true);
    QMap<QString, QVector<QVariant> > values;           // pv -> value per snapshot
    for(int s = 0; s < ids.size(); ++s)
    {
        const QVariantList rows = archive_->retrieveSnapshot(ids[s]);
        for(const QVariant& v : rows)
        {
            const QVariantMap r = v.toMap();
            QVector<QVariant>& list = values[r.value(QStringLiteral("pv")).toString()];
            list.resize(ids.size());
            list[s] = r.value(QStringLiteral("value"));
        }
    }
    busy(false);
    QStringList headers{QStringLiteral("PV")};
    headers += ids;
    headers << QStringLiteral("Max difference");
    QTableWidget* t = makeTable(headers, tabs_);
    t->setSortingEnabled(false);
    for(auto it = values.constBegin(); it != values.constEnd(); ++it)
    {
        const int row = t->rowCount();
        t->insertRow(row);
        t->setItem(row, 0, item(it.key()));
        double worst = 0;
        for(int s = 0; s < ids.size(); ++s)
        {
            const QVariant v = s < it.value().size() ? it.value()[s] : QVariant();
            t->setItem(row, 1 + s, item(v.isValid() ? valueText(v) : QStringLiteral("***")));
            if(s > 0)
            {
                const double d = difference(it.value()[0], v);
                worst = std::isnan(d) ? INFINITY : std::max(worst, d);
            }
        }
        QTableWidgetItem* diff = item(std::isinf(worst) ? QStringLiteral("differs") : QString::number(worst, 'g', 6));
        if(worst != 0)
            diff->setBackground(QBrush(QColor(255, 220, 200)));
        t->setItem(row, 1 + ids.size(), diff);
    }
    t->setSortingEnabled(true);
    t->resizeColumnsToContents();
    tabs_->addTab(t, QStringLiteral("compare ") + ids.join(QStringLiteral(" / ")));
    tabs_->setCurrentWidget(t);
}

// ---- export and search -------------------------------------------------------------------------

/** @brief Export the snapshot to a file. */
void MasarWindow::exportSnapshot()
{
    QTableWidget* t = currentSnapshotTable();
    if(t == nullptr || t->property("snapshotId").toString().isEmpty())
    {
        QMessageBox::information(this, QStringLiteral("MASAR"), QStringLiteral("Display a snapshot first."));
        return;
    }
    const QString id = t->property("snapshotId").toString();
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Export Snapshot to File"),
                                                      id + QStringLiteral(".csv"),
                                                      QStringLiteral("CSV (*.csv);;JSON (*.json)"));
    if(path.isEmpty())
        return;
    QFile f(path);
    if(!f.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        QMessageBox::warning(this, QStringLiteral("MASAR"), QStringLiteral("Cannot write ") + path);
        return;
    }
    QTextStream out(&f);
    if(path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive))
    {
        QJsonArray rows;
        for(int r = 0; r < t->rowCount(); ++r)
            rows.append(QJsonObject::fromVariantMap(t->item(r, COL_PV)->data(RowRole).toMap()));
        QJsonObject doc{{QStringLiteral("snapshot"), id}, {QStringLiteral("values"), rows}};
        out << QJsonDocument(doc).toJson(QJsonDocument::Indented);
    }
    else
    {
        out << "pv,time,severity,status,value\n";
        for(int r = 0; r < t->rowCount(); ++r)
        {
            const QVariantMap row = t->item(r, COL_PV)->data(RowRole).toMap();
            QString value = QString::fromUtf8(QJsonDocument(QJsonArray{QJsonValue::fromVariant(row.value(QStringLiteral("value")))})
                                                  .toJson(QJsonDocument::Compact));
            value = value.mid(1, value.size() - 2);                       // the value alone, as JSON
            value.replace(QLatin1Char('"'), QStringLiteral("\"\""));
            out << row.value(QStringLiteral("pv")).toString() << ',' << row.value(QStringLiteral("time")).toString() << ','
                << row.value(QStringLiteral("severity")).toString() << ','
                << row.value(QStringLiteral("message")).toString() << ",\"" << value << "\"\n";
        }
    }
    status_->setText(QStringLiteral("exported ") + path);
}

/** @brief Show only the rows whose PV matches the pattern. */
void MasarWindow::pvSearch()
{
    QTableWidget* t = currentSnapshotTable();
    if(t == nullptr)
        return;
    const QString pattern = pvPattern_->text().trimmed();
    if(pattern.isEmpty() || pattern == QLatin1String("*"))
    {
        for(int r = 0; r < t->rowCount(); ++r)
            t->setRowHidden(r, false);
        status_->setText(QStringLiteral("showing all %1 PVs").arg(t->rowCount()));
        return;
    }
    /* Nested: search only what the last search left visible. */
    const QRegularExpression re = masarPattern(pattern);
    int shown = 0;
    for(int r = 0; r < t->rowCount(); ++r)
    {
        if(t->isRowHidden(r))
            continue;
        const bool match = re.match(t->item(r, 0)->text()).hasMatch();
        t->setRowHidden(r, !match);
        shown += match ? 1 : 0;
    }
    status_->setText(QStringLiteral("%1 PVs match %2 (clear the pattern to show all)").arg(shown).arg(pattern));
}
