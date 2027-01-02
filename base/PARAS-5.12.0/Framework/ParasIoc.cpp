// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ParasIoc.cpp
 * @brief PARAS-FRAMEWORK: paras::Ioc (see ParasIoc.h).
 */
#include "ParasIoc.h"
#if PARAS_DRIVER
#include "Driver.h"
#endif

#include "PVDatabase.h"
#include "PARASIOC.h"
#include "AccessSecurity.h"
#include "EpicsFieldNames.h"
#include "MonitorFanout.h"   /* needs PARASIOC.h first */
#include "DBParser.h"
#include "DeviceImplementationRegistry.h"
#include "RecordSupportRegistry.h"
#include "PVRecordFactory.h"
#include "DeviceSupportDBD.h"
#include "OSALConfig.h"
#include "OSALTask.h"
#include "PARASRegisterRecordDeviceDriver.h"
#include "PVALog.h"

#if PARAS_PROTO_PVA
#include "PVAServerDemo.h"
#endif
#if PARAS_PROTO_CA
#include "CAShell.h"
#endif
#if PARAS_SHELL
#include "Shell/CommandRegistry.h"
#include "ParasTimeSync.h"
#include "ParasEntropyShow.h"
#include "Shell/IOCCommands.h"
#include "Shell/IOCShell.h"
#if OSAL_TARGET_OS == OSAL_OS_LINUX || OSAL_TARGET_OS == OSAL_OS_RTEMS
#include "Shell/Console/LinuxConsole.h"
#else
#include "Shell/Console/FreeRTOSConsole.h"
#endif
#endif

#include <atomic>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>

#if OSAL_TARGET_OS == OSAL_OS_LINUX
#include <csignal>
#include <thread>
#include <pthread.h>
#endif

/**
 * @brief The framework's own device() mappings (generated from
 *        parasSupport.dbd).
 */
extern const char paras_builtin_dbd_text[];

#ifndef PARAS_PVA_TCP_PORT
#define PARAS_PVA_TCP_PORT 5075
#endif
#ifndef PARAS_PVA_UDP_PORT
#define PARAS_PVA_UDP_PORT 5076
#endif
#ifndef PARAS_CA_SERVER_PORT
#define PARAS_CA_SERVER_PORT 5064
#endif
#ifndef PARAS_CA_BEACON_PORT
#define PARAS_CA_BEACON_PORT 5065
#endif
#ifndef PARAS_CA_BEACON_ADDRESS
#define PARAS_CA_BEACON_ADDRESS "255.255.255.255"
#endif

namespace paras {

/* ---- configuration --------------------------------------------------------- */

IocConfig::IocConfig()
    : pvaTcpPort(PARAS_PVA_TCP_PORT), pvaUdpPort(PARAS_PVA_UDP_PORT), shell(PARAS_SHELL != 0),
      versionText(PARAS_VERSION_TEXT)
{
#if PARAS_PROTO_CA
    ca.serverPort = PARAS_CA_SERVER_PORT;
    ca.beaconPort = PARAS_CA_BEACON_PORT;
    ca.beaconAddresses.assign(1, PARAS_CA_BEACON_ADDRESS);
#endif
}

namespace {

/**
 * @brief The environment variable `name` as a number, or `fallback` when unset
 *        or not a number.
 */
unsigned envNumber(const char* name, unsigned fallback)
{
    const char* v = std::getenv(name);
    if(v == 0 || *v == '\0')
        return fallback;
    char* end = 0;
    const unsigned long n = std::strtoul(v, &end, 10);
    return (end != v && *end == '\0' && n > 0) ? static_cast<unsigned>(n) : fallback;
}

} // namespace

/**
 * @brief IOC settings from the environment (ports, priorities, limits), each
 *        with a default, so an IOC runs without any configuration.
 */
IocConfig IocConfig::fromEnvironment()
{
    IocConfig c;
    c.pvaTcpPort = static_cast<uint16_t>(envNumber("EPICS_PVA_SERVER_PORT", c.pvaTcpPort));
    c.pvaUdpPort = static_cast<uint16_t>(envNumber("EPICS_PVA_BROADCAST_PORT", c.pvaUdpPort));
#if PARAS_PROTO_CA
    c.ca.serverPort = static_cast<uint16_t>(envNumber("EPICS_CA_SERVER_PORT", c.ca.serverPort));
    c.ca.beaconPort = static_cast<uint16_t>(envNumber("EPICS_CA_REPEATER_PORT", c.ca.beaconPort));
    c.ca.maxArrayBytes = envNumber("EPICS_CA_MAX_ARRAY_BYTES", c.ca.maxArrayBytes);
    if(const char* list = std::getenv("EPICS_CAS_BEACON_ADDR_LIST"))
    {
        c.ca.beaconAddresses.clear();
        std::istringstream in(list);
        std::string address;
        while(in >> address)
            c.ca.beaconAddresses.push_back(address);
    }
#endif
    return c;
}

/* ---- module registrar -------------------------------------------------------- */

ModuleRegistrar::ModuleRegistrar(Ioc& ioc, const std::string& moduleName)
    : ioc_(ioc), module_(moduleName), ok_(true)
{
}

bool ModuleRegistrar::deviceSupport(const std::string& name, DeviceSupport* implementation)
{
    if(implementation == 0 || !DeviceImplementationRegistry::registerImplementation(name, implementation))
    {
        PVA_LOG(LogLevel::ERROR, "module %s: cannot register device support '%s' (null or name taken)",
                module_.c_str(), name.c_str());
        ok_ = false;
        return false;
    }
    return true;
}

/**
 * @brief A module registers a record type of its own: the name used in .db
 *        files, how its records are created, and its record support.
 */
bool ModuleRegistrar::recordType(const std::string& name, RecordCreateFunction create, RecordSupport* support)
{
    if(name.empty() || create == 0 || support == 0)
    {
        PVA_LOG(LogLevel::ERROR, "module %s: record type '%s': name, create function and record support are needed",
                module_.c_str(), name.c_str());
        ok_ = false;
        return false;
    }
    if(!PVRecordFactory::registerRecordType(name, create) ||
       !RecordSupportRegistry::registerSupport(name, support))
    {
        PVA_LOG(LogLevel::ERROR, "module %s: cannot add record type '%s' (name taken)",
                module_.c_str(), name.c_str());
        ok_ = false;
        return false;
    }
    PVA_LOG(LogLevel::INFO, "module %s: record type %s", module_.c_str(), name.c_str());
    return true;
}

/**
 * @brief The four-argument form also registers the type's field names, so a .db
 *        setting an unknown field of this type is refused
 *        (EpicsFieldNames.cpp).
 */
bool ModuleRegistrar::recordType(const std::string& name, RecordCreateFunction create, RecordSupport* support,
                                 const char* fields)
{
    if(!recordType(name, create, support))
        return false;
    if(fields != 0 && !declareRecordFields(name, fields))
    {
        PVA_LOG(LogLevel::ERROR, "module %s: record type '%s': fields declared twice", module_.c_str(), name.c_str());
        ok_ = false;
        return false;
    }
    return true;
}

void ModuleRegistrar::dbd(const std::string& text)
{
    dbd_.push_back(text);
}

/* ---- the IOC ---------------------------------------------------------------------- */

/**
 * @brief An IOC's parts: the configuration, the database, the IOC core and
 *        monitor fan-out (inside the PVA server when PVA is built), the CA
 *        server, the start-up commands and the state.
 */
struct Ioc::Impl
{
    IocConfig config;
#if PARAS_PROTO_PVA
    PVAServerDemo pva;                 ///< database, IOC core, monitor fan-out, PVA server
    /** @brief The record database. */
    PVDatabase& db() { return pva.getDatabase(); }
    /** @brief The IOC core (records, scanning, links). */
    PARASIOC& core() { return pva.getPARASIOC(); }
    /** @brief The monitor fan-out (posts to every protocol). */
    MonitorFanout& fanout() { return pva.getMonitorFanout(); }
#else
    PVDatabase database;
    PARASIOC ioc;
    MonitorFanout monitorFanout;
    /** @brief The record database. */
    PVDatabase& db() { return database; }
    /** @brief The IOC core (records, scanning, links). */
    PARASIOC& core() { return ioc; }
    /** @brief The monitor fan-out (posts to every protocol). */
    MonitorFanout& fanout() { return monitorFanout; }
#endif
#if PARAS_PROTO_CA
    ca::CAServer ca;
#endif
    /**
     * @brief Shared with the shell task, which may outlive this object (it can
     *        sit in a blocking console read until the process exits): the
     *        shutdown flag and the command table stay valid as long as either
     *        side holds them.
     */
    struct Shared
    {
        std::atomic<bool> shutdown;
#if PARAS_SHELL
        shell::CommandRegistry commands;
#endif
        /** @brief Not shutting down. */
        Shared() : shutdown(false) {}
    };
    std::shared_ptr<Shared> shared;
    std::vector<DBRecordDef> records;
    std::vector<std::string> modules;
    /**
     * @brief A start-up command registered with addStartupCommand(): its usage
     *        text and handler.
     */
    struct StartupEntry { std::string usage; Ioc::StartupCommand handler; };
    std::map<std::string, StartupEntry> startupCommands;
    std::string acfText;          ///< setAccessSecurityText()
    bool started;
    bool stopped;

    /** @brief The parts for configuration `c` (servers not started). */
    explicit Impl(const IocConfig& c)
        : config(c),
#if !PARAS_PROTO_PVA
          database(), ioc(database), monitorFanout(),
#endif
#if PARAS_PROTO_CA
          ca(db(), core(), c.ca),
#endif
          shared(std::make_shared<Shared>()), started(false), stopped(false)
    {
    }
};

namespace {

/**
 * @brief Built-in record/device support and the framework's DBD mappings:
 *        process wide (the registries are global), done once.
 */
bool ensureBuiltins()
{
    static int state = 0;   // 0 not yet, 1 ok, -1 failed
    if(state == 0)
    {
        state = -1;
        if(!PARAS_registerRecordDeviceDriver())
            PVA_LOG(LogLevel::ERROR, "PARAS: built-in record/device support registration failed");
        else if(!PARAS_loadDeviceSupportDBDText(paras_builtin_dbd_text, "<built-in parasSupport.dbd>"))
            PVA_LOG(LogLevel::ERROR, "PARAS: built-in device mappings failed to load");
        else
            state = 1;
    }
    return state == 1;
}

/**
 * @brief "A=1,B=x y" -> map.
 *
 * Values may be quoted with "..." or '...'.
 */
bool parseMacroList(const std::string& list, std::map<std::string, std::string>& out, std::string* error)
{
    std::size_t i = 0;
    const std::size_t n = list.size();
    while(i < n)
    {
        while(i < n && (list[i] == ',' || list[i] == ' ' || list[i] == '\t'))
            ++i;
        if(i >= n)
            break;
        std::size_t eq = list.find('=', i);
        if(eq == std::string::npos)
        {
            if(error) *error = "macro without '=': " + list.substr(i);
            return false;
        }
        std::string name = list.substr(i, eq - i);
        while(!name.empty() && (name[name.size() - 1] == ' ' || name[name.size() - 1] == '\t'))
            name.erase(name.size() - 1);
        if(name.empty())
        {
            if(error) *error = "empty macro name in '" + list + "'";
            return false;
        }
        i = eq + 1;
        std::string value;
        if(i < n && (list[i] == '"' || list[i] == '\''))
        {
            const char q = list[i++];
            const std::size_t end = list.find(q, i);
            if(end == std::string::npos)
            {
                if(error) *error = "unterminated quote in macro " + name;
                return false;
            }
            value = list.substr(i, end - i);
            i = end + 1;
        }
        else
        {
            const std::size_t end = list.find(',', i);
            value = list.substr(i, end == std::string::npos ? std::string::npos : end - i);
            i = (end == std::string::npos) ? n : end;
        }
        out[name] = value;
    }
    return true;
}

} // namespace

/**
 * @brief $(NAME) and ${NAME} in a .db are replaced from the macro list
 *        ("P=LINAC:,N=1"); $(NAME=default) gives a default, as in EPICS.
 */
bool Ioc::expandMacros(const std::string& text, const std::string& macros, std::string& out, std::string* error)
{
    std::map<std::string, std::string> values;
    if(!parseMacroList(macros, values, error))
        return false;
    out.clear();
    out.reserve(text.size());
    int line = 1;
    for(std::size_t i = 0; i < text.size(); ++i)
    {
        const char c = text[i];
        if(c == '\n')
            ++line;
        if(c != '$' || i + 1 >= text.size() || (text[i + 1] != '(' && text[i + 1] != '{'))
        {
            out += c;
            continue;
        }
        const char close = text[i + 1] == '(' ? ')' : '}';
        const std::size_t end = text.find(close, i + 2);
        if(end == std::string::npos || text.find('\n', i) < end)
        {
            if(error) *error = "line " + std::to_string(line) + ": unterminated macro reference";
            return false;
        }
        std::string name = text.substr(i + 2, end - i - 2);
        std::string fallback;
        bool hasDefault = false;
        const std::size_t eq = name.find('=');
        if(eq != std::string::npos)
        {
            fallback = name.substr(eq + 1);
            name = name.substr(0, eq);
            hasDefault = true;
        }
        std::map<std::string, std::string>::const_iterator it = values.find(name);
        if(it != values.end())
            out += it->second;
        else if(hasDefault)
            out += fallback;
        else
        {
            if(error) *error = "line " + std::to_string(line) + ": macro $(" + name + ") is not defined";
            return false;
        }
        i = end;
    }
    return true;
}

/**
 * @brief The IOC and its servers as configured.
 *
 * With CA built in, CA monitors get the same IOC events as PVA.
 */
Ioc::Ioc(const IocConfig& config) : impl_(new Impl(config))
{
#if PARAS_PROTO_CA
    /* CA monitors get the same IOC events as PVA (added before the scanner). */
    Impl* self = impl_.get();
    impl_->fanout().addListener(
        [self](const std::string& name, const TypeDef&, const PVValue&, uint64_t, uint16_t eventMask)
        { self->ca.onRecordUpdate(name, eventMask); });
#endif
#if !PARAS_PROTO_PVA
    impl_->fanout().attach(impl_->core());
#endif
    ensureBuiltins();
#if PARAS_SHELL
    shell::registerIOCCommands(impl_->shared->commands, impl_->core());
    timesync::registerCommands(impl_->shared->commands);
    entropy::registerCommands(impl_->shared->commands);
#if PARAS_PROTO_CA
    ca::registerCACommands(impl_->shared->commands, impl_->ca);
#endif
#endif
}

/** @brief Stops the IOC if it runs. */
Ioc::~Ioc()
{
    stop();
}

/**
 * @brief Add a module (record types, device and driver support, shell
 *        commands); only before start().
 */
bool Ioc::addModule(const Module& module)
{
    if(impl_->started)
    {
        PVA_LOG(LogLevel::ERROR, "module %s: add modules before start()", module.name);
        return false;
    }
    if(!ensureBuiltins())
        return false;
    for(const std::string& m : impl_->modules)
        if(m == module.name)
            return true;   // already added
    if(module.frameworkVersion != 0 &&
       std::string(module.frameworkVersion).substr(0, std::string(module.frameworkVersion).find('.')) !=
       std::to_string(PARAS_VERSION_MAJOR))
    {
        PVA_LOG(LogLevel::ERROR, "module %s %s was built for PARAS-FRAMEWORK %s, this IOC is %s: rebuild the module",
                module.name, module.version, module.frameworkVersion, PARAS_VERSION);
        return false;
    }
    ModuleRegistrar registrar(*this, module.name);
    if(module.registerFunction == 0 || !module.registerFunction(registrar) || !registrar.ok())
    {
        PVA_LOG(LogLevel::ERROR, "module %s: registration failed", module.name);
        return false;
    }
    for(std::size_t i = 0; i < registrar.dbdTexts().size(); ++i)
    {
        if(!PARAS_loadDeviceSupportDBDText(registrar.dbdTexts()[i], std::string("<module ") + module.name + ">"))
        {
            PVA_LOG(LogLevel::ERROR, "module %s: its DBD did not load", module.name);
            return false;
        }
    }
    impl_->modules.push_back(module.name);
    PVA_LOG(LogLevel::INFO, "module %s %s added", module.name, module.version);
    return true;
}

bool Ioc::loadDbd(const std::string& path)
{
    if(impl_->started)
    {
        PVA_LOG(LogLevel::ERROR, "%s: load DBD files before start()", path.c_str());
        return false;
    }
    return ensureBuiltins() && PARAS_loadDeviceSupportDBD(path);
}

/**
 * @brief Load the board file (halLoadBoard): the devices the HAL and drivers
 *        use; only before start().
 */
bool Ioc::loadBoard(const std::string& path)
{
    if(impl_->started)
    {
        PVA_LOG(LogLevel::ERROR, "%s: load the board file before start()", path.c_str());
        return false;
    }
#if PARAS_DRIVER
    std::string error;
    if(!hal::board().loadFile(path, error) || !paras::loadDefaultBoard(error))
    {
        PVA_LOG(LogLevel::ERROR, "board %s: %s", path.c_str(), error.c_str());
        return false;
    }
    PVA_LOG(LogLevel::INFO, "board %s: %u devices, HAL backend %s", path.c_str(),
            (unsigned)hal::board().devices().size(), hal::board().backend());
    return true;
#else
    PVA_LOG(LogLevel::ERROR, "board %s: this PARAS is built without PARAS_DRIVER (no HAL backend for this target)",
            path.c_str());
    return false;
#endif
}

/**
 * @brief Read the .db file `path`, expand `macros` ("P=X,R=Y") and add its
 *        records.
 *
 * @return false when the file cannot be read or parsed
 */
bool Ioc::loadDatabase(const std::string& path, const std::string& macros)
{
    std::ifstream file(path.c_str());
    if(!file.is_open())
    {
        PVA_LOG(LogLevel::ERROR, "cannot open database '%s'", path.c_str());
        return false;
    }
    std::ostringstream text;
    text << file.rdbuf();
    return loadDatabaseText(text.str(), macros, path);
}

/** @brief asSetFilename: remember the .acf; start() loads it. */
bool Ioc::setAccessSecurityFile(const std::string& path, const std::string& macros)
{
    if(impl_->started)
    {
        PVA_LOG(LogLevel::ERROR, "asSetFilename %s: before iocInit", path.c_str());
        return false;
    }
    paras::as::AccessSecurity& as = paras::as::AccessSecurity::instance();
    as.setFilename(path);
    if(!macros.empty())
        as.setSubstitutions(macros);
    impl_->acfText.clear();
    return true;
}

bool Ioc::setAccessSecurityText(const std::string& text, const std::string& macros)
{
    if(impl_->started)
        return false;
    paras::as::AccessSecurity& as = paras::as::AccessSecurity::instance();
    as.setFilename("<text>");
    as.setSubstitutions(macros);
    impl_->acfText = text;
    return true;
}

/**
 * @brief asInit at iocInit: read the .acf, expand its macros, parse, install.
 *
 * No file set: access security stays off. Errors stop iocInit, as in EPICS.
 */
static bool loadAccessSecurity(const std::string& inlineText)
{
    paras::as::AccessSecurity& as = paras::as::AccessSecurity::instance();
    const std::string path = as.filename();
    if(path.empty())
    {
        as.install(std::shared_ptr<const paras::as::Config>());
        return true;
    }
    std::string text = inlineText;
    if(path != "<text>")
    {
        std::ifstream file(path.c_str());
        if(!file.is_open())
        {
            PVA_LOG(LogLevel::ERROR, "asInit: cannot open access security file '%s'", path.c_str());
            return false;
        }
        std::ostringstream content;
        content << file.rdbuf();
        text = content.str();
    }
    std::string expanded, error;
    if(!Ioc::expandMacros(text, as.substitutions(), expanded, &error))
    {
        PVA_LOG(LogLevel::ERROR, "asInit: %s: %s", path.c_str(), error.c_str());
        return false;
    }
    std::shared_ptr<paras::as::Config> config(new paras::as::Config());
    std::vector<std::string> warnings;
    if(!config->parse(expanded, error, &warnings))
    {
        PVA_LOG(LogLevel::ERROR, "asInit: %s: %s", path.c_str(), error.c_str());
        return false;
    }
    for(std::size_t i = 0; i < warnings.size(); ++i)
        PVA_LOG(LogLevel::WARN, "asInit: %s: %s", path.c_str(), warnings[i].c_str());
    as.install(config);
    PVA_LOG(LogLevel::INFO, "access security: %s", path.c_str());
    return true;
}

/**
 * @brief dbLoadRecords from text: expand the macros ("P=LLRF:,R=CAV1:"), parse,
 *        and keep the records for start(); only before start().
 */
bool Ioc::loadDatabaseText(const std::string& text, const std::string& macros, const std::string& sourceName)
{
    if(impl_->started)
    {
        PVA_LOG(LogLevel::ERROR, "%s: load databases before start()", sourceName.c_str());
        return false;
    }
    std::string expanded, error;
    if(!expandMacros(text, macros, expanded, &error))
    {
        PVA_LOG(LogLevel::ERROR, "%s: %s", sourceName.c_str(), error.c_str());
        return false;
    }
    DBParser parser;
    std::vector<DBRecordDef> defs;
    if(!parser.parseText(expanded, defs))
    {
        PVA_LOG(LogLevel::ERROR, "failed to parse database %s", sourceName.c_str());
        return false;
    }
    /* A field the record type does not have is an error, as in EPICS
     * dbLoadRecords (a misspelt field would otherwise be ignored silently). */
    for(std::size_t i = 0; i < defs.size(); ++i)
    {
        std::vector<std::string> names;
        for(std::map<std::string, std::string>::const_iterator f = defs[i].fields.begin();
            f != defs[i].fields.end(); ++f)
            names.push_back(f->first);
        const std::string type = defs[i].type == "*" ? std::string() : defs[i].type;
        std::string typeOf = type;
        if(type.empty())
            for(std::size_t k = 0; k < impl_->records.size(); ++k)
                if(impl_->records[k].name == defs[i].name)
                    typeOf = impl_->records[k].type;
        const std::vector<std::string> bad = unknownRecordFields(typeOf, names);
        if(!bad.empty())
        {
            std::string list;
            for(std::size_t k = 0; k < bad.size(); ++k)
                list += (k ? ", " : "") + bad[k];
            PVA_LOG(LogLevel::ERROR, "%s: record %s: %s has no field %s", sourceName.c_str(),
                    defs[i].name.c_str(), typeOf.c_str(), list.c_str());
            return false;
        }
    }

    /* A record defined again (here or in an earlier file) is merged, as
     * EPICS does: its fields are added to the first definition. */
    std::map<std::string, std::size_t> index;
    std::vector<DBRecordDef> merged = impl_->records;
    for(std::size_t i = 0; i < defs.size(); ++i)
    {
        std::string mergeError;
        if(!DBParser::addOrMerge(merged, index, defs[i], mergeError))
        {
            PVA_LOG(LogLevel::ERROR, "%s: %s", sourceName.c_str(), mergeError.c_str());
            return false;
        }
    }
    impl_->records.swap(merged);
    PVA_LOG(LogLevel::INFO, "%s: %u record(s)%s%s", sourceName.c_str(), (unsigned)defs.size(),
            macros.empty() ? "" : " with ", macros.c_str());
    return true;
}

/**
 * @brief iocInit, in order: the built-in supports, the clock (before the
 *        servers: TLS checks certificate dates when it starts;
 *        EPICS_TS_NTP_INET), create and initialize the records, the CA and PVA
 *        servers, the scanner, and last the drivers that no record started.
 */
bool Ioc::start()
{
    Impl& d = *impl_;
    if(d.started)
        return true;
    if(!ensureBuiltins())
        return false;
    /* The clock before the servers: TLS checks certificate dates once, when
     * it starts (EPICS_TS_NTP_INET; does nothing when unset). */
    timesync::startFromEnvironment();
    if(!d.core().loadRecords(d.records))
    {
        PVA_LOG(LogLevel::ERROR, "IOC initialization failed (%u records)", (unsigned)d.records.size());
        return false;
    }
    /* Access security before the servers take clients (asInit). */
    if(!loadAccessSecurity(d.acfText))
        return false;
#if PARAS_PROTO_CA
    if(!d.ca.start())
    {
        PVA_LOG(LogLevel::ERROR, "failed to start the Channel Access server");
        return false;
    }
#endif
#if PARAS_PROTO_PVA
    if(!d.pva.start(d.config.pvaTcpPort, d.config.pvaUdpPort))
    {
        PVA_LOG(LogLevel::ERROR, "failed to start the pvAccess server");
#if PARAS_PROTO_CA
        d.ca.stop();
#endif
        return false;
    }
    d.pva.run();
#else
    if(!d.core().startScanner())
    {
        PVA_LOG(LogLevel::ERROR, "failed to start the PARAS scanner");
#if PARAS_PROTO_CA
        d.ca.stop();
#endif
        return false;
    }
#endif
#if PARAS_DRIVER
    /* Drivers no record uses (DTYP "Driver" init starts the others). */
    std::string driverError;
    if(!paras::Driver::startAll(driverError))
        PVA_LOG(LogLevel::ERROR, "drivers: %s", driverError.c_str());
#endif
    d.started = true;
    d.stopped = false;
    PVA_LOG(LogLevel::INFO, "PARAS-FRAMEWORK %s IOC running: %u records, PVA TCP %u, CA TCP %u",
            PARAS_VERSION, (unsigned)d.records.size(), (unsigned)pvaTcpPort(), (unsigned)caTcpPort());
    return true;
}

void Ioc::requestShutdown()
{
    impl_->shared->shutdown.store(true);
}

/**
 * @brief Stop the scanner first (no more monitor events), then the servers.
 */
void Ioc::stop()
{
    Impl& d = *impl_;
    if(!d.started || d.stopped)
        return;
    d.stopped = true;
    /* Scanner first (no more monitor events), then the transports. */
#if PARAS_PROTO_PVA
    d.pva.stop();
#else
    d.core().stopScanner();
#endif
#if PARAS_PROTO_CA
    d.ca.stop();
#endif
}

#if OSAL_TARGET_OS == OSAL_OS_LINUX
namespace {
std::atomic<Ioc*> g_signalIoc(nullptr);
/** @brief SIGINT/SIGTERM handler: ask the running IOC to shut down. */
extern "C" void parasIocSignal(int)
{
    if(Ioc* ioc = g_signalIoc.load())
        ioc->requestShutdown();
}
} // namespace
#endif

/**
 * @brief Start if not started, run the shell (on its own task where the console
 *        blocks), and return when the IOC is asked to stop.
 */
int Ioc::run()
{
    Impl& d = *impl_;
    if(!d.started && !start())
        return EXIT_FAILURE;

#if OSAL_TARGET_OS == OSAL_OS_LINUX
    g_signalIoc.store(this);
    std::signal(SIGINT, &parasIocSignal);
    std::signal(SIGTERM, &parasIocSignal);
#endif

#if PARAS_SHELL
    if(d.config.shell)
    {
        std::shared_ptr<Impl::Shared> shared = d.shared;
        const std::string versionText = d.config.versionText;
        pva::osal::ITask* task = pva::osal::createTask(
            [shared, versionText]()
            {
#if OSAL_TARGET_OS == OSAL_OS_LINUX
                ::pthread_setname_np(::pthread_self(), "PARASShell");
#endif
#if OSAL_TARGET_OS == OSAL_OS_LINUX || OSAL_TARGET_OS == OSAL_OS_RTEMS
                static shell::LinuxConsole console;
#else
                static shell::FreeRTOSConsole console;
#endif
                shell::IOCShell iocShell(console, shared->commands);
                iocShell.registerBuiltins(versionText);
                iocShell.setShutdownHandler([shared]() { shared->shutdown.store(true); });
                iocShell.run();
            },
            "IOCShell", 64u * 1024u);
        if(task == nullptr || !task->startDetached())
            PVA_LOG(LogLevel::ERROR, "failed to start the IOC shell");
        delete task;
    }
#endif

    while(!d.shared->shutdown.load())
        pva::osal::sleepMilliseconds(100);

    PVA_LOG(LogLevel::INFO, "IOC shutdown requested");
    stop();
#if OSAL_TARGET_OS == OSAL_OS_LINUX
    g_signalIoc.store(nullptr);
#endif
    return EXIT_SUCCESS;
}

/** @brief True after start() succeeded. */
bool Ioc::started() const { return impl_->started; }
/** @brief Number of records loaded. */
std::size_t Ioc::recordCount() const { return impl_->records.size(); }
/** @brief The configuration. */
const IocConfig& Ioc::config() const { return impl_->config; }

uint16_t Ioc::pvaTcpPort() const
{
#if PARAS_PROTO_PVA
    return impl_->started ? impl_->pva.tcpPort() : impl_->config.pvaTcpPort;
#else
    return 0;
#endif
}

uint16_t Ioc::caTcpPort() const
{
#if PARAS_PROTO_CA
    return impl_->started ? impl_->ca.tcpPort() : impl_->config.ca.serverPort;
#else
    return 0;
#endif
}

/** @brief The IOC core. */
PARASIOC& Ioc::core() { return impl_->core(); }
/** @brief The record database. */
PVDatabase& Ioc::database() { return impl_->db(); }
/** @brief The monitor fan-out. */
MonitorFanout& Ioc::monitors() { return impl_->fanout(); }
#if PARAS_SHELL
shell::CommandRegistry& Ioc::shellCommands() { return impl_->shared->commands; }
#endif

/**
 * @brief A command for startup scripts (st.cmd).
 *
 * The built-in names (<, epicsEnvSet, cd, dbLoadDatabase, dbLoadRecords,
 * halLoadBoard, iocInit ...) cannot be taken.
 */
bool Ioc::addStartupCommand(const std::string& name, const std::string& usage, const StartupCommand& handler)
{
    static const char* const reserved[] = { "<", "epicsEnvSet", "epicsEnvShow", "cd", "dbLoadDatabase",
                                            "halLoadBoard", "dbLoadRecords", "iocInit",
                                            "asSetFilename", "asSetSubstitutions" };
    for(std::size_t i = 0; i < sizeof reserved / sizeof reserved[0]; ++i)
        if(name == reserved[i])
            return false;
    if(name.empty() || !handler || impl_->startupCommands.count(name) != 0)
        return false;
    Impl::StartupEntry e;
    e.usage = usage;
    e.handler = handler;
    impl_->startupCommands[name] = e;
    return true;
}

bool Ioc::runStartupCommand(const std::vector<std::string>& args, int& result)
{
    if(args.empty())
        return false;
    std::map<std::string, Impl::StartupEntry>::const_iterator it = impl_->startupCommands.find(args[0]);
    if(it == impl_->startupCommands.end())
        return false;
    result = it->second.handler(args);
    return true;
}

std::vector<std::pair<std::string, std::string> > Ioc::startupCommands() const
{
    std::vector<std::pair<std::string, std::string> > out;
    for(std::map<std::string, Impl::StartupEntry>::const_iterator it = impl_->startupCommands.begin();
        it != impl_->startupCommands.end(); ++it)
        out.push_back(std::make_pair(it->first, it->second.usage));
    return out;
}

} // namespace paras
