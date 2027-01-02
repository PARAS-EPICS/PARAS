// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file FakePvacms.cpp
 * @brief FakePvacms: a stand-in for PVACMS in the Secure PVA tests.
 *
 * It serves certificate-status PVs (CERT:STATUS:\<issuer>:\<serial>) with the
 * fields PVACMS publishes (SPVA spec 7.2), from the PARAS pvAccess server, and
 * changes them on command, so the status handling of an SPVA server can be
 * driven step by step:
 *
 *   FakePvacms \<udp port> \<tcp port>
 *   stdin:  set \<pv> \<STATE> \<ocsp response as hex, or ->
 *           exit
 *
 * The first `set` of a PV creates it. stdout: "ready", then "ok" per command.
 * The OCSP responses are made (and signed) by tests/spva/make_test_pki.py.
 */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "IOC/IProcessVariable.h"
#include "NTNDArray.h"
#include "OSAL/OSALTime.h"
#include "PVAConnection.h"
#include "PVAUDP.h"
#include "PVDatabase.h"

namespace {

const char* const kStates[] = { "UNKNOWN", "VALID", "PENDING", "PENDING_APPROVAL",
                                 "PENDING_RENEWAL", "EXPIRED", "REVOKED" };

/** @brief The fake PVACMS's IProcessVariable. */
class Service : public IProcessVariable
{
public:
    /** @brief A service on `db`. */
    explicit Service(PVDatabase& db) : db_(db) {}
    bool get(const std::string& name, PVSnapshot& snapshot) override
    {
        return db_.withRecord(name, [&](const PVRecord& r) {
            snapshot.name = r.name;
            snapshot.type = &r.type;
            snapshot.value = r.value;
        });
    }
    bool put(const std::string&, const PVValue&) override { return false; }   // read-only
private:
    PVDatabase& db_;
};

/** @brief Add the timeStamp and alarm structures to a status PV's layout. */
void addTimeAndAlarm(TypeDef& t, TypeDef::Field* root)
{
    TypeDef::Field* alarm = t.addStruct(root, "alarm", "alarm_t");
    t.addField(alarm, Int32, "severity");
    t.addField(alarm, Int32, "status");
    t.addField(alarm, String, "message");
    TypeDef::Field* ts = t.addStruct(root, "timeStamp", "time_t");
    t.addField(ts, Int64, "secondsPastEpoch");
    t.addField(ts, Int32, "nanoseconds");
    t.addField(ts, Int32, "userTag");
}

/** @brief The cert-status structure (spec 7.2, as PVACMS 1.4 publishes it). */
PVRecord makeRecord(const std::string& name)
{
    PVRecord record;
    record.name = name;
    record.dataType = PVDataType::Structure;
    record.maxArrayElements = 0;
    TypeDef t(Struct, "epics:nt/NTEnum:1.0");
    TypeDef::Field* root = t.root();
    TypeDef::Field* value = t.addStruct(root, "value", "enum_t");
    t.addField(value, Int32, "index");
    t.addField(value, StringArray, "choices");
    addTimeAndAlarm(t, root);
    TypeDef::Field* display = t.addStruct(root, "display", "display_t");
    t.addField(display, String, "description");
    t.addField(root, Int64, "serial");
    t.addField(root, String, "state");
    TypeDef::Field* ocsp = t.addStruct(root, "ocsp_status", "epics:nt/NTEnum:1.0");
    TypeDef::Field* ocspValue = t.addStruct(ocsp, "value", "enum_t");
    t.addField(ocspValue, Int32, "index");
    t.addField(ocspValue, StringArray, "choices");
    t.addField(root, String, "ocsp_state");
    t.addField(root, String, "ocsp_status_date");
    t.addField(root, String, "ocsp_certified_until");
    t.addField(root, String, "ocsp_revocation_date");
    t.addField(root, UInt8Array, "ocsp_response");
    t.addField(root, String, "pvacms_node_id");
    t.assignOffsets();
    record.type = std::move(t);
    ntndarray::initValue(record.type, record.value);

    std::vector<std::string> choices(kStates, kStates + sizeof(kStates) / sizeof(kStates[0]));
    record.value.setStringArray("value.choices", choices);
    std::vector<std::string> ocspChoices;
    ocspChoices.push_back("OCSP_CERTSTATUS_GOOD");
    ocspChoices.push_back("OCSP_CERTSTATUS_REVOKED");
    ocspChoices.push_back("OCSP_CERTSTATUS_UNKNOWN");
    record.value.setStringArray("ocsp_status.value.choices", ocspChoices);
    record.value.setString("pvacms_node_id", "fake0000");
    return record;
}

/**
 * @brief Hexadecimal text to bytes.
 *
 * @return false when it is not hex
 */
bool fromHex(const std::string& hex, std::vector<uint8_t>& out)
{
    out.clear();
    if(hex == "-")
        return true;
    if(hex.size() % 2 != 0)
        return false;
    for(std::size_t i = 0; i < hex.size(); i += 2)
        out.push_back(static_cast<uint8_t>(std::strtoul(hex.substr(i, 2).c_str(), nullptr, 16)));
    return true;
}

/** @brief The NTEnum index of a certificate state name. */
int stateIndex(const std::string& state)
{
    for(int i = 0; i < static_cast<int>(sizeof(kStates) / sizeof(kStates[0])); ++i)
        if(state == kStates[i])
            return i;
    return 0;
}

} // namespace

/**
 * @brief A fake PVACMS: serves certificate status PVs whose states the test
 *        sets.
 */
int main(int argc, char** argv)
{
    if(argc != 3)
    {
        std::fprintf(stderr, "usage: FakePvacms <udp port> <tcp port>\n");
        return 2;
    }
    PVDatabase database;
    Service service(database);
    PVAUDP server(database, service);
    if(!server.open(static_cast<uint16_t>(std::atoi(argv[1]))) ||
       !server.openTCP(static_cast<uint16_t>(std::atoi(argv[2]))))
    {
        std::fprintf(stderr, "FakePvacms: cannot open the ports\n");
        return 1;
    }
    server.run();
    std::printf("ready\n");
    std::fflush(stdout);

    std::string line;
    while(std::getline(std::cin, line))
    {
        std::istringstream words(line);
        std::string command, pv, state, hex;
        words >> command;
        if(command == "exit")
            break;
        if(command != "set" || !(words >> pv >> state >> hex))
        {
            std::printf("error: %s\n", line.c_str());
            std::fflush(stdout);
            continue;
        }
        std::vector<uint8_t> der;
        if(!fromHex(hex, der))
        {
            std::printf("error: bad hex\n");
            std::fflush(stdout);
            continue;
        }
        if(!database.exists(pv))
            database.add(makeRecord(pv));

        PVValue snapshot;
        TypeDef const* type = nullptr;
        uint64_t sequence = 0;
        database.withRecord(pv, [&](PVRecord& r) {
            pva::osal::TimeStamp now;
            pva::osal::getCurrentTime(now);
            r.value.setInt32("value.index", stateIndex(state));
            r.value.setString("state", state);
            r.value.setInt64("timeStamp.secondsPastEpoch", now.secondsPastEpoch);
            r.value.setRawArray("ocsp_response", 0x24, der);
            r.value.setString("ocsp_state", state == "REVOKED" ? "OCSP_CERTSTATUS_REVOKED"
                                          : state == "VALID" ? "OCSP_CERTSTATUS_GOOD"
                                          : "OCSP_CERTSTATUS_UNKNOWN");
            snapshot = r.value;
            type = &r.type;
            sequence = PVDatabase::nextUpdateSequence();
        });
        PVAConnection::publishMonitorUpdate(pv, *type, snapshot, sequence);
        std::printf("ok\n");
        std::fflush(stdout);
    }
    server.close();
    return 0;
}
