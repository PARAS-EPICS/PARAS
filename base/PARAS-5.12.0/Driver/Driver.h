/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_DRIVER_H
#define PARAS_DRIVER_H
/**
 * @file Driver.h
 * @brief PARAS driver support (docs/HAL.md): the layer between hardware drivers
 *        and records, in the spirit of EPICS asynPortDriver.
 *
 * A driver owns its hardware (through the HAL) and publishes named
 * parameters. Records reach them with the generic device support
 * DTYP "Driver" and the link "@\<driver> \<PARAM>", so a new driver needs no
 * device support of its own:
 *
 *   record(longin, "DMA:TRANSFERS") {
 *       field(DTYP, "Driver")
 *       field(INP,  "\@dma0 TRANSFERS")
 *       field(SCAN, "I/O Intr")
 *   }
 *
 * Writing a driver:
 *   1. derive from paras::Driver, add parameters in the constructor
 *      (addParam), do the work in start() (tasks, interrupts);
 *   2. update parameters with set*() and call publish(): records on
 *      SCAN "I/O Intr" of every changed parameter process once;
 *   3. override writeInt32/writeFloat64/writeString for parameters
 *      records write (return false and an error to reject the write);
 *   4. register the type: PARAS_DRIVER_TYPE(myDriver, "my-type") and create
 *      instances from the board file ("driver = my-type dev0") or in code.
 *
 * Threading: the set, get and publish calls are task context and thread safe;
 * never call
 * them from an interrupt handler (signal a hal::Event and do it in a task).
 * write*() run in the task processing the record, with the record locked
 * and the driver unlocked.
 */
#include "Hal.h"

#include <stdint.h>
#include <string>
#include <vector>

namespace pva { namespace osal { class IMutex; } }

namespace paras {

class IoScanList;

/**
 * @brief A driver: the code that owns one device and publishes its data as
 *        named parameters (the PARAS counterpart of an asynPortDriver).
 *
 * Records reach the parameters through DTYP "Driver" (DevDriver): inputs read
 * them, outputs write them through the write*() functions. A driver type
 * registers a factory; st.cmd or the board description creates instances.
 */
class Driver
{
public:
    /** @brief The type of a parameter. */
    enum Type { Int32, Float64, String, Int32Array, Float64Array };

    /**
     * @brief A driver instance named `name` (the name records use in their
     *        INP/OUT).
     */
    explicit Driver(const std::string& name);
    /** @brief Frees the parameters and their scan lists. */
    virtual ~Driver();

    /** @brief The instance name. */
    const std::string& name() const { return name_; }
    /**
     * @brief The driver type ("axidma-loopback", "llrf-clock" ...), for
     *        reports.
     */
    virtual const char* typeName() const = 0;

    /**
     * @brief Called once, after every record is initialized (DTYP "Driver"
     *        init, or Driver::startAll()).
     *
     * Start tasks, attach interrupts.
     */
    virtual bool start(std::string& error)
    {
        (void)error;
        return true;
    }
    /** @brief Text for dbior / the shell; the default lists the parameters. */
    virtual std::string report() const;

    /* ---- parameters ---------------------------------------------------- */
    /** @brief Returns the index (>= 0), or -1 if the name is taken. */
    int addParam(const std::string& name, Type type, bool writable = false);
    /** @brief The index of parameter `name`, or -1. */
    int findParam(const std::string& name) const;
    /** @brief Number of parameters. */
    std::size_t paramCount() const;
    /** @brief The name of parameter `index` ("" if none). */
    std::string paramName(int index) const;
    /** @brief The type of parameter `index`. */
    Type paramType(int index) const;
    /** @brief True when records may write parameter `index`. */
    bool paramWritable(int index) const;

    /** @brief Store a value; it is posted at the next publish(). */
    void setInt32(int index, int32_t value);
    /** @brief Set a Float64 parameter (time-stamped now). */
    void setFloat64(int index, double value);
    /** @brief Set a String parameter (time-stamped now). */
    void setString(int index, const std::string& value);
    /** @brief Set an Int32Array parameter (time-stamped now). */
    void setInt32Array(int index, const std::vector<int32_t>& value);
    /** @brief Set a Float64Array parameter (time-stamped now). */
    void setFloat64Array(int index, const std::vector<double>& value);
    /** @brief Alarm on a parameter (severity 0 clears it): records show it. */
    void setAlarm(int index, int severity, const char* status, const std::string& message = std::string());

    /** @brief The value of a parameter as an integer (0 if none). */
    int32_t getInt32(int index) const;
    /** @brief The value of a parameter as a double (0 if none). */
    double getFloat64(int index) const;
    /** @brief The value of a String parameter ("" if none). */
    std::string getString(int index) const;

    /**
     * @brief Process the I/O Intr records of every parameter changed since the
     *        last publish().
     */
    void publish();

    // ---- writes from records (override to act on them) ----
    /**
     * @brief A record wrote an Int32 parameter.
     *
     * The default stores it; override to act on the device.
     *
     * @return false with `error` to refuse the write (the record gets a WRITE alarm)
     */
    virtual bool writeInt32(int index, int32_t value, std::string& error);
    /** @brief A record wrote a Float64 parameter (see writeInt32()). */
    virtual bool writeFloat64(int index, double value, std::string& error);
    /** @brief A record wrote a String parameter (see writeInt32()). */
    virtual bool writeString(int index, const std::string& value, std::string& error);
    /**
     * @brief From an aao record (DTYP "Driver"); the default keeps the array.
     */
    virtual bool writeInt32Array(int index, const std::vector<int32_t>& value, std::string& error);
    /**
     * @brief A record (aao) wrote a Float64Array parameter; the default keeps
     *        the array.
     */
    virtual bool writeFloat64Array(int index, const std::vector<double>& value, std::string& error);

    /* ---- for the device support ----------------------------------------- */
    /**
     * @brief A consistent copy of one parameter (value, alarm, time), taken
     *        under the driver's lock: what the DTYP "Driver" device support
     *        copies into the record when the record processes.
     */
    struct Snapshot
    {
        Type type;
        int32_t i;
        double d;
        std::string s;
        std::vector<double> array;      ///< Int32Array and Float64Array
        int severity;
        const char* status;
        std::string message;
        int64_t seconds;                ///< time of the last set*
        int32_t nanoseconds;
        bool defined;                   ///< set at least once
    };
    bool snapshot(int index, Snapshot& out) const;
    /**
     * @brief The I/O Intr scan list of parameter `index`, made on first use;
     *        publish() requests it when the parameter changed.
     */
    IoScanList* scanList(int index);

    /* ---- registry ------------------------------------------------------- */
    /**
     * @brief Driver types and instances: a type ("adc") is registered once with
     *        a factory function; each board-file line "driver = adc adc0" makes
     *        an instance named adc0 by calling that factory with the device's
     *        section of the board file.
     *
     * Records name the instance: INP "\@adc0 VALUE".
     */
    typedef Driver* (*Factory)(const std::string& instance, const hal::DeviceDesc& device, std::string& error);
    /**
     * @brief Register driver type `type`, made by `factory`.
     *
     * @return false when the name is taken
     */
    static bool registerType(const std::string& type, Factory factory);
    /** @brief The registered driver types. */
    static std::vector<std::string> types();
    /** @brief A driver by instance name, or nullptr. */
    static Driver* find(const std::string& name);
    /** @brief Every driver instance. */
    static std::vector<Driver*> all();
    /** @brief Create one driver (device may be a placeholder with no keys). */
    static Driver* create(const std::string& type, const std::string& instance, const hal::DeviceDesc& device,
                          std::string& error);
    /**
     * @brief Create the drivers named by the board's "driver = \<type>
     *        \<instance>" keys that do not exist yet.
     */
    static bool createFromBoard(std::string& error);
    /** @brief start() every driver not started yet. */
    static bool startAll(std::string& error);
    /**
     * @brief The same from a short-lived task, so start() runs only once tasks
     *        can run.
     *
     * Record initialization (DTYP "Driver" init) uses this: on an RTOS the
     * database is loaded before the scheduler starts, where a driver's start()
     * must not sleep, wait or take a lock.
     */
    static bool startAllDeferred();
    /** @brief All drivers' reports. */
    static std::string reportAll();

protected:
    /** @brief Add a driver created in code (Driver::create adds its own). */
    static void add(Driver* driver);

private:
    struct Param;
    Driver(const Driver&);
    Driver& operator=(const Driver&);
    Param* param(int index) const;

    std::string name_;
    pva::osal::IMutex* mutex_;
    std::vector<Param*> params_;
    bool started_;
};

/**
 * @brief Board-file setup in one call: load the board file (when no device is
 *        known yet: $PARAS_BOARD, else /paras/board.hal on an RTOS image) and
 *        create its drivers.
 *
 * Safe to call more than once.
 */
bool loadDefaultBoard(std::string& error);

} // namespace paras

/**
 * @brief Register a driver type at static initialization:
 *   static paras::Driver* makeMine(const std::string& n, const paras::hal::DeviceDesc& d, std::string& e);
 *   PARAS_DRIVER_TYPE(makeMine, "my-type")
 * (In a static library, reference the object from the application, or call
 * paras::Driver::registerType() from code instead.)
 */
#define PARAS_DRIVER_TYPE(factory, type) \
    static const bool paras_driver_type_##factory = ::paras::Driver::registerType(type, &factory);

#endif // PARAS_DRIVER_H
