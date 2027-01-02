/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_DEV_STREAM_H
#define PARAS_DEV_STREAM_H
/**
 * @file DevStream.h
 * @brief "stream" device support: EPICS StreamDevice protocol files (.proto)
 *        for message-based devices (power supplies, gauges, controllers) over
 *        TCP (serial devices through a terminal server).
 *
 * Records: ai, ao, bi, bo, longin, longout, mbbi, mbbo, stringin, stringout.
 * Guide: docs/STREAM.md.
 *
 *   record(ai, "PS1:I") {
 *       field(DTYP, "stream")
 *       field(INP,  "\@danfysik.proto getCurrent PS1")
 *       field(SCAN, "1 second")
 *   }
 *
 * Link: "@\<file> \<protocol>[(arg1,arg2,...)] \<port>"; the file
 * is found as given or in STREAM_PROTOCOL_PATH; the port is a name (defined
 * by PARAS_STREAM_PORT_\<NAME>) or host:port (DeviceSupport/StreamPort.h).
 *
 * A scan (or event, or link) runs the protocol on the port's worker task
 * and the record completes when it is done (asynchronous device support,
 * DeviceSupport.h), so a slow device never holds up the IOC's scan task.
 * A put runs it at once, so the client gets the device's answer. Either
 * way it holds the port for the whole protocol, bounded by its timeouts; a
 * port that is down fails at once (reconnects in the background). Records with
 * SCAN "I/O Intr" and a protocol starting with
 * "in" process for each matching unsolicited message. Outputs run \@init at
 * start, so they start from the device's value.
 *
 * Integer formats on ai/ao/mbbi/mbbo go through RVAL (the record converts:
 * LINR/ESLO/EOFF, state values); double formats set VAL; %{...} sets the
 * state index of bi/bo/mbbi/mbbo; %s the text of stringin/stringout.
 *
 * Alarms: INVALID/COMM (no connection, port busy), INVALID/TIMEOUT (no
 * reply), INVALID/CALC (input does not match the protocol), INVALID/WRITE
 * (write failed), INVALID/UDF (until the first success).
 */
#include "DeviceSupport.h"

#include <string>
#include <vector>

/**
 * @brief Device support "stream": EPICS StreamDevice protocol files for
 *        message-based devices (see the file description).
 */
class DevStream : public DeviceSupport
{
public:
    /** @brief The record type this instance serves. */
    enum Kind { Ai, Ao, Bi, Bo, Longin, Longout, Mbbi, Mbbo, Stringin, Stringout };
    /** @brief Device support for record type `kind`. */
    explicit DevStream(Kind kind) : kind_(kind) {}
    long init(int after) override;
    void* createPrivateData(PVRecord& record) override;
    void destroyPrivateData(void* data) override;
    long initRecord(PVRecord& record, void* privateData) override;
    long getIoIntInfo(int cmd, PVRecord& record, void* privateData,
                      paras::IoScanList*& list) override;
    long read(PVRecord& record, void* privateData) override;
    long write(PVRecord& record, void* privateData) override;
    int deviceAlarm(void* privateData, const char*& status, std::string& message) const override;
    bool asynchronous(void* privateData) const override;
    void setCompletion(void* privateData, const std::function<void()>& done) override;
    bool acceptsInputLink() const override { return !isOutput(); }
    /** @brief Output records take an OUT link. */
    bool acceptsOutputLink() const override { return isOutput(); }
    /**
     * @brief True for the output record types (ao, bo, longout, mbbo,
     *        stringout).
     */
    bool isOutput() const { return kind_ == Ao || kind_ == Bo || kind_ == Longout || kind_ == Mbbo || kind_ == Stringout; }

    /**
     * @brief \@brief Split "\@file protocol(arg1,arg2) PORT" into its parts.
     */
    static bool parseLink(const std::string& link, std::string& file, std::string& protocol,
                          std::vector<std::string>& args, std::string& port, std::string& error);
private:
    bool prepare(void* privateData, std::string& path, std::string& error) const;
    Kind kind_;
};

#endif
