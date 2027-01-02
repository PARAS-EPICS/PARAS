// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file Driver.cpp
 * @brief PARAS driver support: parameters, publishing and the driver registry.
 */
#include "Driver.h"

#include "IoScan.h"
#include "OSALMutex.h"
#include "OSALTask.h"
#include "OSALTime.h"
#include "../PVA/PVALog.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <sstream>

using pva::osal::LockGuard;

namespace paras {

/**
 * @brief One parameter: name, type, value, alarm, time, and whether it changed
 *        since the last publish().
 */
struct Driver::Param
{
    std::string name;
    Type type;
    bool writable;
    int32_t i = 0;
    double d = 0.0;
    std::string s;
    std::vector<double> array;
    int severity = 0;
    const char* status = 0;
    std::string message;
    pva::osal::TimeStamp time;
    bool defined = false;
    bool changed = false;
    IoScanList* list = 0;       ///< created on first use
};

namespace {

/**
 * @brief The driver types (factories) and instances, and which are started.
 */
struct Registry
{
    pva::osal::IMutex* mutex = pva::osal::createMutex();
    std::map<std::string, Driver::Factory> factories;
    std::map<std::string, Driver*> drivers;
    std::map<Driver*, bool> started;
};

/** @brief The registry (never destroyed: driver tasks may run at exit). */
Registry& registry()
{
    static Registry* r = new Registry();     // never destroyed: driver tasks may run at exit
    return *r;
}

/** @brief "int32", "float64", "string", ... for reports. */
const char* typeText(Driver::Type t)
{
    switch(t)
    {
    case Driver::Int32: return "int32";
    case Driver::Float64: return "float64";
    case Driver::String: return "string";
    case Driver::Int32Array: return "int32[]";
    case Driver::Float64Array: return "float64[]";
    }
    return "?";
}

} // namespace

Driver::Driver(const std::string& name)
    : name_(name), mutex_(pva::osal::createMutex()), started_(false)
{
}

Driver::~Driver()
{
    for(std::size_t k = 0; k < params_.size(); ++k)
    {
        delete params_[k]->list;
        delete params_[k];
    }
    delete mutex_;
}

/**
 * @brief Parameters: each is a slot with a name, a type, a value, an alarm and
 *        a time stamp.
 *
 * The driver's own tasks call set*() and publish(); the device support reads
 * them through snapshot(). All access is under the driver's mutex, so a record
 * never sees half of an update.
 */
Driver::Param* Driver::param(int index) const
{
    return index >= 0 && static_cast<std::size_t>(index) < params_.size() ? params_[static_cast<std::size_t>(index)] : 0;
}

int Driver::addParam(const std::string& name, Type type, bool writable)
{
    LockGuard g(*mutex_);
    for(std::size_t k = 0; k < params_.size(); ++k)
        if(params_[k]->name == name)
            return -1;
    Param* p = new Param();
    p->name = name;
    p->type = type;
    p->writable = writable;
    params_.push_back(p);
    return static_cast<int>(params_.size() - 1);
}

int Driver::findParam(const std::string& name) const
{
    LockGuard g(*mutex_);
    for(std::size_t k = 0; k < params_.size(); ++k)
        if(params_[k]->name == name)
            return static_cast<int>(k);
    return -1;
}

std::size_t Driver::paramCount() const
{
    LockGuard g(*mutex_);
    return params_.size();
}

std::string Driver::paramName(int index) const
{
    LockGuard g(*mutex_);
    Param* p = param(index);
    return p != 0 ? p->name : std::string();
}

Driver::Type Driver::paramType(int index) const
{
    LockGuard g(*mutex_);
    Param* p = param(index);
    return p != 0 ? p->type : Int32;
}

bool Driver::paramWritable(int index) const
{
    LockGuard g(*mutex_);
    Param* p = param(index);
    return p != 0 && p->writable;
}

namespace {
/** @brief Set `t` to the current time, if the clock is set. */
void stamp(pva::osal::TimeStamp& t)
{
    pva::osal::TimeStamp now;
    if(pva::osal::getCurrentTime(now))
        t = now;
}
} // namespace

/**
 * @brief set*(): store a new value, time-stamp it and mark it changed.
 *
 * Nothing is sent to records until publish().
 */
void Driver::setInt32(int index, int32_t value)
{
    LockGuard g(*mutex_);
    Param* p = param(index);
    if(p == 0)
        return;
    if(p->type == Float64)
        p->d = value;
    else
        p->i = value;
    p->defined = p->changed = true;
    stamp(p->time);
}

void Driver::setFloat64(int index, double value)
{
    LockGuard g(*mutex_);
    Param* p = param(index);
    if(p == 0)
        return;
    if(p->type == Int32)
        p->i = static_cast<int32_t>(value);
    else
        p->d = value;
    p->defined = p->changed = true;
    stamp(p->time);
}

void Driver::setString(int index, const std::string& value)
{
    LockGuard g(*mutex_);
    Param* p = param(index);
    if(p == 0)
        return;
    p->s = value;
    p->defined = p->changed = true;
    stamp(p->time);
}

void Driver::setInt32Array(int index, const std::vector<int32_t>& value)
{
    LockGuard g(*mutex_);
    Param* p = param(index);
    if(p == 0)
        return;
    p->array.assign(value.begin(), value.end());
    p->defined = p->changed = true;
    stamp(p->time);
}

void Driver::setFloat64Array(int index, const std::vector<double>& value)
{
    LockGuard g(*mutex_);
    Param* p = param(index);
    if(p == 0)
        return;
    p->array = value;
    p->defined = p->changed = true;
    stamp(p->time);
}

void Driver::setAlarm(int index, int severity, const char* status, const std::string& message)
{
    LockGuard g(*mutex_);
    Param* p = param(index);
    if(p == 0)
        return;
    const int sev = severity < 0 ? 0 : severity > 3 ? 3 : severity;
    if(sev != p->severity || (sev != 0 && (status != p->status || message != p->message)))
        p->changed = true;
    p->severity = sev;
    p->status = sev == 0 ? 0 : status;
    p->message = sev == 0 ? std::string() : message;
}

int32_t Driver::getInt32(int index) const
{
    LockGuard g(*mutex_);
    Param* p = param(index);
    return p == 0 ? 0 : p->type == Float64 ? static_cast<int32_t>(p->d) : p->i;
}

double Driver::getFloat64(int index) const
{
    LockGuard g(*mutex_);
    Param* p = param(index);
    return p == 0 ? 0.0 : p->type == Float64 ? p->d : p->i;
}

std::string Driver::getString(int index) const
{
    LockGuard g(*mutex_);
    Param* p = param(index);
    return p == 0 ? std::string() : p->s;
}

/**
 * @brief For every parameter changed since the last publish: scanIoRequest()
 *        its scan list, so its I/O Intr records process and read it.
 *
 * Call it once after a group of set*() calls, so records see them together.
 */
void Driver::publish()
{
    std::vector<IoScanList*> lists;
    {
        LockGuard g(*mutex_);
        for(std::size_t k = 0; k < params_.size(); ++k)
            if(params_[k]->changed)
            {
                params_[k]->changed = false;
                if(params_[k]->list != 0)
                    lists.push_back(params_[k]->list);
            }
    }
    for(std::size_t k = 0; k < lists.size(); ++k)
        scanIoRequest(lists[k]);
}

/**
 * @brief Default write*() for a writable parameter: store the value.
 *
 * A driver overrides them to send the value to the hardware first (and may
 * refuse it by returning false with a reason).
 */
bool Driver::writeInt32(int index, int32_t value, std::string& error)
{
    (void)error;
    setInt32(index, value);
    return true;
}

bool Driver::writeFloat64(int index, double value, std::string& error)
{
    (void)error;
    setFloat64(index, value);
    return true;
}

bool Driver::writeString(int index, const std::string& value, std::string& error)
{
    (void)error;
    setString(index, value);
    return true;
}

bool Driver::writeInt32Array(int index, const std::vector<int32_t>& value, std::string& error)
{
    (void)error;
    setInt32Array(index, value);
    return true;
}

bool Driver::writeFloat64Array(int index, const std::vector<double>& value, std::string& error)
{
    (void)error;
    setFloat64Array(index, value);
    return true;
}

/**
 * @brief A copy of one parameter (value, alarm, time) under the driver's lock.
 */
bool Driver::snapshot(int index, Snapshot& out) const
{
    LockGuard g(*mutex_);
    Param* p = param(index);
    if(p == 0)
        return false;
    out.type = p->type;
    out.i = p->i;
    out.d = p->d;
    out.s = p->s;
    out.array = p->array;
    out.severity = p->severity;
    out.status = p->status;
    out.message = p->message;
    out.seconds = p->time.secondsPastEpoch;
    out.nanoseconds = p->time.nanoseconds;
    out.defined = p->defined;
    return true;
}

IoScanList* Driver::scanList(int index)
{
    LockGuard g(*mutex_);
    Param* p = param(index);
    if(p == 0)
        return 0;
    if(p->list == 0)
        p->list = new IoScanList(name_ + " " + p->name);
    return p->list;
}

/**
 * @brief Every parameter of this instance, with value and alarm, for the
 *        shell's driver report.
 */
std::string Driver::report() const
{
    std::ostringstream o;
    LockGuard g(*mutex_);
    for(std::size_t k = 0; k < params_.size(); ++k)
    {
        const Param& p = *params_[k];
        char line[200];
        std::string value;
        if(!p.defined)
            value = "(undefined)";
        else if(p.type == Int32)
            value = std::to_string(p.i);
        else if(p.type == Float64)
        {
            char b[40];
            std::snprintf(b, sizeof b, "%g", p.d);
            value = b;
        }
        else if(p.type == String)
            value = "\"" + p.s + "\"";
        else
            value = "[" + std::to_string(p.array.size()) + " elements]";
        std::snprintf(line, sizeof line, "    %-20s %-9s %s %s%s%s\n", p.name.c_str(), typeText(p.type),
                      p.writable ? "rw" : "ro", value.c_str(), p.severity != 0 ? "  alarm " : "",
                      p.severity != 0 && p.status != 0 ? p.status : "");
        o << line;
    }
    return o.str();
}

/* ---- registry ----------------------------------------------------------- */
bool Driver::registerType(const std::string& type, Factory factory)
{
    Registry& r = registry();
    LockGuard g(*r.mutex);
    return r.factories.insert(std::make_pair(type, factory)).second;
}

std::vector<std::string> Driver::types()
{
    Registry& r = registry();
    LockGuard g(*r.mutex);
    std::vector<std::string> out;
    for(std::map<std::string, Factory>::iterator it = r.factories.begin(); it != r.factories.end(); ++it)
        out.push_back(it->first);
    return out;
}

Driver* Driver::find(const std::string& name)
{
    Registry& r = registry();
    LockGuard g(*r.mutex);
    std::map<std::string, Driver*>::iterator it = r.drivers.find(name);
    return it == r.drivers.end() ? 0 : it->second;
}

std::vector<Driver*> Driver::all()
{
    Registry& r = registry();
    LockGuard g(*r.mutex);
    std::vector<Driver*> out;
    for(std::map<std::string, Driver*>::iterator it = r.drivers.begin(); it != r.drivers.end(); ++it)
        out.push_back(it->second);
    return out;
}

void Driver::add(Driver* driver)
{
    Registry& r = registry();
    LockGuard g(*r.mutex);
    r.drivers[driver->name()] = driver;
}

/**
 * @brief Create a driver instance from a registered type (a board file's
 *        "driver =" entry).
 *
 * An instance name can be used once.
 */
Driver* Driver::create(const std::string& type, const std::string& instance, const hal::DeviceDesc& device,
                       std::string& error)
{
    Factory factory = 0;
    {
        Registry& r = registry();
        LockGuard g(*r.mutex);
        if(r.drivers.count(instance) != 0)
        {
            error = "driver '" + instance + "' exists already";
            return 0;
        }
        std::map<std::string, Factory>::iterator f = r.factories.find(type);
        if(f != r.factories.end())
            factory = f->second;
    }
    if(factory == 0)
    {
        std::string known;
        const std::vector<std::string> t = types();
        for(std::size_t k = 0; k < t.size(); ++k)
            known += (k ? ", " : "") + t[k];
        error = "no driver type '" + type + "' (known: " + (known.empty() ? "none" : known) + ")";
        return 0;
    }
    Driver* d = factory(instance, device, error);
    if(d == 0)
    {
        if(error.empty())
            error = "driver '" + instance + "' (" + type + ") could not be created";
        return 0;
    }
    add(d);
    return d;
}

/**
 * @brief Every "driver = \<type> \<instance>" line of the loaded board file
 *        creates an instance through its type's factory.
 */
bool Driver::createFromBoard(std::string& error)
{
    hal::Board& board = hal::board();
    const std::vector<std::string> devices = board.devices();
    bool ok = true;
    for(std::size_t k = 0; k < devices.size(); ++k)
    {
        const hal::DeviceDesc* d = board.device(devices[k]);
        const std::string spec = d->value("driver");
        if(spec.empty())
            continue;
        std::istringstream in(spec);
        std::string type, instance;
        in >> type >> instance;
        if(instance.empty())
            instance = d->name;
        if(find(instance) != 0)
            continue;
        std::string e;
        if(create(type, instance, *d, e) == 0)
        {
            error += (error.empty() ? "" : "; ") + d->name + ": " + e;
            ok = false;
        }
    }
    return ok;
}

/**
 * @brief Called once the records are initialised (iocInit): start() each
 *        driver, so none can publish before its records exist.
 */
bool Driver::startAll(std::string& error)
{
    const std::vector<Driver*> drivers = all();
    bool ok = true;
    for(std::size_t k = 0; k < drivers.size(); ++k)
    {
        Driver* d = drivers[k];
        {
            LockGuard g(*d->mutex_);
            if(d->started_)
                continue;
            d->started_ = true;
        }
        std::string e;
        if(!d->start(e))
        {
            error += (error.empty() ? "" : "; ") + d->name() + ": " + (e.empty() ? "start failed" : e);
            ok = false;
        }
    }
    return ok;
}

bool Driver::startAllDeferred()
{
    if(all().empty())
        return true;
    pva::osal::ITask* task = pva::osal::createTask(
        []()
        {
            std::string error;
            if(!Driver::startAll(error))
                PVA_LOG(LogLevel::ERROR, "Driver: %s", error.c_str());
        },
        "DrvStart", 0, pva::osal::kPriorityAcquisition);
    return task != 0 && task->startDetached();
}

std::string Driver::reportAll()
{
    std::ostringstream o;
    const std::vector<Driver*> drivers = all();
    if(drivers.empty())
        o << "  no drivers\n";
    for(std::size_t k = 0; k < drivers.size(); ++k)
        o << "  " << drivers[k]->name() << " (" << drivers[k]->typeName() << ")\n" << drivers[k]->report();
    return o.str();
}

/* ---- board ----------------------------------------------------------------- */
void registerBuiltinDrivers();     ///< DriverBuiltins.cpp

/**
 * @brief The board file when the startup script loads none: PARAS_BOARD, else
 *        /paras/board.hal if it exists.
 */
bool loadDefaultBoard(std::string& error)
{
    registerBuiltinDrivers();
    hal::Board& board = hal::board();
    if(board.devices().empty())
    {
        const char* env = std::getenv("PARAS_BOARD");
        std::string path = env != 0 ? env : "";
#if !defined(PARAS_OS_LINUX) && !defined(__linux__)
        if(path.empty())
        {
            FILE* f = std::fopen("/paras/board.hal", "r");
            if(f != 0)
            {
                std::fclose(f);
                path = "/paras/board.hal";
            }
        }
#endif
        if(!path.empty() && !board.loadFile(path, error))
            return false;
    }
    return Driver::createFromBoard(error);
}

} // namespace paras
