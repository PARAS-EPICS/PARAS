/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ParasArchiveClient.h
 * @brief ParasArchiveClient: the PARAS archive for Qt MASAR / snapshot GUIs (Qt
 *        5.15 and Qt 6, QtCore only).
 *
 * A thin QObject over paras::archiver::ArchiveRpcClient (pvAccess RPC to
 * paras-archive-service) and paras::archiver::restore() (write values back
 * with the PARAS client), so a GUI needs no database driver and works with
 * whichever DBLayer backend the archive uses (PostgreSQL, Redis, MongoDB,
 * files, hybrid HDF5).
 *
 *     ParasArchiveClient archive("PARAS:ARCHIVE");
 *     QVariantMap groups = archive.listGroups();               // {"RFQ": ["RFQ:LLRF:AMP", ...]}
 *     QString id = archive.saveSnapshot("RFQ", QStringList(), QString(), "before tuning");
 *     QVariantList rows = archive.retrieveSnapshot(id);       // one QVariantMap per PV
 *     QVariantList report = archive.restore(rows, true);       // dry run: check
 *     report = archive.restore(rows);                          // write
 *
 * Rows are the service's JSON rows as QVariantMap: pv, time, event, kind
 * ("number" | "string" | "enum" | "none"), array, count, value (double,
 * QVariantList, QString, or {"index", "choice"}), severity, status, message,
 * protocol. Missing PVs (no archived value) come as rows with event "missing".
 *
 * Calls block (up to the timeout); run them off the GUI thread for large
 * snapshots, e.g. with QtConcurrent::run or QThread::create. Errors: the
 * methods return empty results and set lastError() / emit error().
 *
 * qmake: include(\<PARAS>/tools/masar/qt/paras_archive_client.pri)
 * (paras-apps: Apps/MasarViewer/MasarViewer.pro).
 */
#ifndef PARAS_ARCHIVE_CLIENT_QT_H
#define PARAS_ARCHIVE_CLIENT_QT_H

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <memory>

namespace paras { namespace client { class Context; } }
namespace paras { namespace archiver { class ArchiveRpcClient; } }

/** @brief A Qt client of the archive RPC service, for MASAR GUIs. */
class ParasArchiveClient : public QObject
{
    Q_OBJECT
public:
    explicit ParasArchiveClient(const QString& service = QStringLiteral("PARAS:ARCHIVE"), double timeoutSeconds = 10.0,
                                QObject* parent = nullptr);
    ~ParasArchiveClient() override;

    Q_INVOKABLE QStringList listPVs(const QString& pattern = QStringLiteral("*"));
    Q_INVOKABLE QVariantMap listGroups();
    /**
     * @brief MASAR configs: one map per config: name, system, description,
     *        count. system and pattern are globs ("*" or empty: all).
     */
    Q_INVOKABLE QVariantList listConfigs(const QString& system = QString(), const QString& pattern = QString());
    /**
     * @brief start/end/at: ISO 8601, seconds since 1970, "now", "now-10m"
     *        (empty: unbounded / now).
     */
    Q_INVOKABLE QVariantList history(const QString& pv, const QString& start = QString(), const QString& end = QString(),
                                     int limit = 1000, bool valuesOnly = false);
    Q_INVOKABLE QVariantList valuesAt(const QString& group, const QStringList& pvs = QStringList(),
                                      const QString& at = QString());
    Q_INVOKABLE QString saveSnapshot(const QString& group, const QStringList& pvs = QStringList(),
                                     const QString& at = QString(), const QString& comment = QString(),
                                     const QString& author = QString(), const QString& name = QString());
    /**
     * @brief Newest first: id, name, comment, author, created, at, count.
     *        comment and author are globs; start/end (ISO 8601) bound the time
     *        it was saved.
     */
    Q_INVOKABLE QVariantList listSnapshots(const QString& name = QString(), const QString& comment = QString(),
                                           const QString& author = QString(), const QString& start = QString(),
                                           const QString& end = QString());
    Q_INVOKABLE QVariantList retrieveSnapshot(const QString& id);
    /**
     * @brief Write rows (from valuesAt / retrieveSnapshot) back to their PVs.
     *
     * One map per row: pv, outcome ("written" | "checked" | "skipped" |
     * "failed"), message.
     */
    Q_INVOKABLE QVariantList restore(const QVariantList& rows, bool dryRun = false, const QString& protocol = QString());
    /**
     * @brief Live values (Compare Live Machine), one map per PV in order: pv,
     *        connected, value (double, QVariantList, QString or
     *        {"index","choice"}), severity, time.
     *
     * `protocols` per PV ("ca" / "pva"; empty: pva).
     */
    Q_INVOKABLE QVariantList liveValues(const QStringList& pvs, const QStringList& protocols = QStringList());

    /** @brief The error of the last failed call. */
    QString lastError() const { return lastError_; }

signals:
    void error(const QString& message);

private:
    bool call(const QString& function, const QVariantMap& args, QVariantMap& result);
    std::unique_ptr<paras::client::Context> context_;
    std::unique_ptr<paras::archiver::ArchiveRpcClient> rpc_;
    double timeout_;
    QString lastError_;
};

#endif
