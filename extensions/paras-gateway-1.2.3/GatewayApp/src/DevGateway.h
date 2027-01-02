/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_DEV_GATEWAY_H
#define PARAS_DEV_GATEWAY_H

/**
 * @file DevGateway.h
 * @brief "Gateway" device support: a record that mirrors one PV of another IOC
 *        through the PARAS client (Client/ParasClient.h).
 *
 * The PARAS gateway is a paras-ioc whose database holds one such record per
 * alias: clients see the alias (served over PVA, SPVA and CA like any record),
 * the board PV behind it is reached only by the gateway. Guide:
 * docs/GATEWAY.md.
 *
 *   record(ai, "M1R1:LLRF:AMPER") {
 *       field(DTYP, "Gateway")
 *       field(INP,  "\@pva://BZ10-01:CAV1:AMPER")
 *       field(SCAN, "I/O Intr")
 *   }
 *   record(ao, "M1R1:LLRF:LPHS_SET") {
 *       field(DTYP, "Gateway")
 *       field(OUT,  "\@pva://BZ10-01:CAV1:LPHS_SET timeout=5")
 *       field(SCAN, "I/O Intr")
 *   }
 *
 * Link: the upstream name ("pva://NAME", "ca://NAME", or a bare name for
 * the client's default protocol), then options: timeout=SECONDS (puts,
 * default 5).
 *
 * Every record keeps one monitor on its upstream PV, shared by all the
 * gateway's clients (fan-out): each update processes the record (SCAN
 * "I/O Intr"), copying value, alarm and time stamp. Units, precision,
 * display and drive limits and enum state strings are taken from the
 * upstream PV, so the database need not repeat them.
 *
 * Outputs (ao, bo, longout, mbbo) follow the upstream value the same way,
 * so a change made on the board (a loop switched off by an interlock) shows
 * at once. A put to the record is written upstream and completes only when
 * the board has processed it; when the board is unreachable or refuses, the
 * put fails and the record keeps its value.
 *
 * Alarms (deviceAlarm()): the upstream alarm passes through; INVALID/COMM
 * while the upstream PV is disconnected; INVALID/UDF until the first update.
 *
 * Records: ai, ao, bi, bo, longin, longout, mbbi, mbbo, waveform (FTVL
 * DOUBLE). Linux (the PARAS client is a host component).
 */

#include "DeviceSupport.h"

/**
 * @brief Why a gateway: clients (GUIs, archiver) connect to the alias records
 *        on the gateway host instead of to the boards.
 *
 * A board then serves one connection per PV, however many clients watch it, and
 * the PV names clients use stay the same when a board is replaced or renamed.
 */
class DevGateway : public DeviceSupport
{
public:
    /** @brief The record type this instance serves. */
    enum Kind { Ai, Ao, Bi, Bo, Longin, Longout, Mbbi, Mbbo, Waveform };
    /** @brief Device support for record type `kind`. */
    explicit DevGateway(Kind kind) : kind_(kind) {}

    long init(int after) override;
    void* createPrivateData(PVRecord& record) override;
    void destroyPrivateData(void* data) override;
    long initRecord(PVRecord& record, void* privateData) override;
    long getIoIntInfo(int cmd, PVRecord& record, void* privateData,
                      paras::IoScanList*& list) override;
    long read(PVRecord& record, void* privateData) override;
    long write(PVRecord& record, void* privateData) override;
    int deviceAlarm(void* privateData, const char*& status, std::string& message) const override;
    bool acceptsInputLink() const override { return !isOutput(); }
    bool acceptsOutputLink() const override { return isOutput(); }
    bool providesTimeStamp() const override { return true; }
    /**
     * @brief Asynchronous only so that an output record can tell a put (written
     *        upstream) from an I/O Intr processing (an upstream update to
     *        copy): the IOC marks the latter AsyncStart.
     *
     * Nothing is ever deferred.
     */
    bool asynchronous(void* privateData) const override;
    void setCompletion(void* privateData, const std::function<void()>& done) override;

    /** @brief True for ao, bo, longout and mbbo. */
    bool isOutput() const { return kind_ == Ao || kind_ == Bo || kind_ == Longout || kind_ == Mbbo; }

private:
    Kind kind_;
};

/**
 * @brief For tests and the shell: "pva://NAME timeout=5" -> name and timeout.
 */
bool parseGatewayLink(const std::string& text, std::string& name, double& timeoutSeconds,
                      std::string& error);

#endif
