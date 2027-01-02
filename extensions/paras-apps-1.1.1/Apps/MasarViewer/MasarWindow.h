/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file MasarWindow.h
 * @brief MasarWindow: the MASAR Viewer (machine snapshot, archiving and
 *        retrieve) on the PARAS archive service, in ParasQt (Qt 5.15 / Qt 6,
 *        C++).
 *
 * Same layout and functions as the EPICS MASAR Viewer:
 *   left    System, Config Filter, Select Config(s), the config table;
 *           Snapshot Desc, Author, time range, Select Snapshot(s), the snapshot table
 *   right   one tab per displayed snapshot (and the welcome text)
 *   bottom  search a snapshot by its ID, Restore Machine, Compare Live Machine,
 *           Save Machine Snapshot..., Compare Snapshots..., Export Snapshot to File...,
 *           Display Snapshot(s), Ramping Machine..., PV Search
 *
 * Everything goes through ParasArchiveClient (tools/masar/qt): the RPC calls
 * to paras-archive-service, restore with completion, live values. The viewer
 * never opens the database, whatever DBLayer backend the archive uses.
 */
#ifndef PARAS_MASAR_WINDOW_H
#define PARAS_MASAR_WINDOW_H

#include <QString>
#include <QVariantList>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDateTimeEdit;
class QLabel;
class QLineEdit;
class QTabWidget;
class QTableWidget;
class ParasArchiveClient;

/**
 * @brief The MASAR viewer: browse configurations and snapshots, save, compare,
 *        restore and ramp.
 */
class MasarWindow : public QWidget
{
    Q_OBJECT
public:
    explicit MasarWindow(const QString& service, double timeoutSeconds, QWidget* parent = nullptr);

private slots:
    void selectConfigs();
    void selectSnapshots();
    void displaySnapshots();
    void searchById();
    void restoreMachine();
    void compareLive();
    void saveSnapshot();
    void compareSnapshots();
    void exportSnapshot();
    void rampMachine();
    void pvSearch();
    void closeTab(int index);

private:
    void loadSystems();
    void openSnapshot(const QString& id);
    QTableWidget* currentSnapshotTable() const;
    QStringList selectedConfigs() const;
    QStringList selectedSnapshotIds() const;
    QVariantList rowsToRestore(QTableWidget* table) const;
    bool busy(bool on);
    void showError(const QString& what);

    ParasArchiveClient* archive_;
    QComboBox* system_;
    QLineEdit* configFilter_;
    QTableWidget* configs_;
    QLineEdit* snapshotDesc_;
    QLineEdit* author_;
    QCheckBox* useTimeRange_;
    QDateTimeEdit* from_;
    QDateTimeEdit* to_;
    QTableWidget* snapshots_;
    QTabWidget* tabs_;
    QLineEdit* snapshotId_;
    QLineEdit* pvPattern_;
    QLabel* status_;
};

#endif
