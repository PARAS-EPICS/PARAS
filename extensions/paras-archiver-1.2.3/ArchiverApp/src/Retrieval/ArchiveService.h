/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ArchiveService.h
 * @brief PARAS archive service: the retrieval API (ArchiveQuery.h) as a
 *        pvAccess RPC service, for the Python and Qt MASAR snapshot tools and
 *        `pvcall`.
 *
 * One channel (masar.service in the configuration, default PARAS:ARCHIVE),
 * the function chosen by the argument `function`, as MASAR's masarService:
 *
 *   pvcall PARAS:ARCHIVE function=listGroups
 *   pvcall PARAS:ARCHIVE function=valuesAt group=RFQ at=2026-12-06T08:00:00Z
 *   pvcall PARAS:ARCHIVE function=saveSnapshot group=RFQ comment="before tuning" author=op
 *   pvcall PARAS:ARCHIVE function=listSnapshots
 *   pvcall PARAS:ARCHIVE function=retrieveSnapshot id=20261206T081530Z-3fa9c2
 *   pvcall PARAS:ARCHIVE function=history pv=LLRF:CAV1:FPWR start=now-1h
 *
 * Results are normative types:
 *   samples    NTTable  pv, time, secondsPastEpoch (long), nanoseconds (int),
 *                       event, kind, count (int), number (double: scalar value,
 *                       NaN otherwise), value (string: the value as JSON, so
 *                       waveforms, strings and enums travel too), severity,
 *                       status (int), message, protocol. A PV with no archived
 *                       value is a row with event "missing".
 *   snapshots  NTTable  id, name, comment, author, created, at, count
 *   names      NTTable  pv          groups  NTTable  group, count, pvs
 *   id, text   NTScalar string
 * With format=json every result is instead an NTScalar string holding
 * resultJson() (ArchiveQuery.h): the simplest form for Python and Qt.
 *
 * Calls run one at a time on the store (a mutex), in the PVA connection
 * task; long history queries are bounded by `limit` (default 1000).
 */
#ifndef PARAS_ARCHIVE_SERVICE_H
#define PARAS_ARCHIVE_SERVICE_H

#include "ArchiveQuery.h"
#include "PVARpc.h"

#include <memory>

namespace pva { namespace osal { class IMutex; } }

namespace paras {
namespace archiver {

/**
 * @brief The archive RPC service: answers history, valuesAt and snapshot calls
 *        from a store as NTTables.
 */
class ArchiveService : public IRpcService
{
public:
    ArchiveService(const Config& config, std::unique_ptr<db::IArchiveStore> store);
    ~ArchiveService();

    bool call(const PVValue& arguments, TypeDef& resultType, PVValue& result, std::string& error) override;

    /** @brief Build the pvAccess result of a query (exposed for tests). */
    static void toPV(const QueryResult& r, TypeDef& type, PVValue& value);

private:
    Config config_;
    std::unique_ptr<db::IArchiveStore> store_;
    pva::osal::IMutex* mutex_;
};

/** @brief The argument names the service reads from an NTURI query. */
const std::vector<std::string>& serviceArgumentNames();

} // namespace archiver
} // namespace paras

#endif
