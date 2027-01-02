// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file pulserDriver.cpp
 * @brief pulser: a pulse generator, ported from an EPICS asynPortDriver.
 *
 *   asyn                                   PARAS
 *   class Pulser : asynPortDriver          class Pulser : paras::Driver
 *   createParam(name, asynParamX, &P)      P = addParam(name, X, writable)
 *   setIntegerParam / setDoubleParam       setInt32 / setFloat64 / setString
 *   callParamCallbacks()                   publish()
 *   writeInt32(pasynUser, value)           writeInt32(index, value, error)
 *   return asynError + asynPrint           return false + error (the client sees it)
 *   epicsThreadCreate + lock()/unlock()    pva::osal::createTask; set/get are thread safe
 *   pulserConfigure (iocsh)                pulserConfigure (an st.cmd start-up command)
 *   DTYP asynInt32, \@asyn(PORT,0)COUNT     DTYP Driver, \@PORT COUNT
 */
#include "pulserDriver.h"

#include "Driver.h"
#include "ParasIoc.h"
#include "OSALAtomic.h"
#include "OSALTask.h"
#include "OSALTime.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

/**
 * @brief A driver is a set of named parameters plus the code that keeps them in
 *        step with the device (here, a simulated pulse generator).
 *
 * Records reach the parameters by name: DTYP "Driver", INP "\@PULSER1 COUNT".
 */
class Pulser : public paras::Driver
{
public:
    /**
     * @brief A pulser `port` at frequency `freq` Hz: its parameters (FREQ,
     *        WIDTH, ENABLE, COUNT, STATUS) and its task.
     */
    Pulser(const std::string& port, double freq) : paras::Driver(port), stop_(false), task_(nullptr)
    {
        // addParam(name, type, writable): writable parameters accept record puts
        // (they arrive in writeInt32/writeFloat64 below); the others are read-only
        // results the driver sets.
        P_FREQ   = addParam("FREQ", Float64, true);       // Hz
        P_WIDTH  = addParam("WIDTH", Float64, true);      // us
        P_ENABLE = addParam("ENABLE", Int32, true);
        P_COUNT  = addParam("COUNT", Int32);
        P_STATUS = addParam("STATUS", String);
        setFloat64(P_FREQ, freq);
        setFloat64(P_WIDTH, 10.0);
        setInt32(P_ENABLE, 0);
        setInt32(P_COUNT, 0);
        setString(P_STATUS, "idle");
    }
    /** @brief Stops the task and waits for it. */
    ~Pulser() override
    {
        stop_.store(true);
        if(task_ != nullptr)
        {
            task_->join();
            delete task_;
        }
    }

    const char* typeName() const override { return "pulser"; }

    /**
     * @brief After the records exist: the asyn constructor's epicsThreadCreate.
     */
    bool start(std::string& error) override
    {
        task_ = pva::osal::createTask([this]() { run(); }, "pulser", 0, pva::osal::kPriorityAcquisition);
        if(task_ == nullptr || !task_->start())
        {
            error = "cannot start the pulser task";
            return false;
        }
        return true;
    }

    bool writeInt32(int index, int32_t value, std::string& error) override
    {
        if(index == P_ENABLE)
        {
            setString(P_STATUS, value != 0 ? "running" : "idle");
            publish();
        }
        return paras::Driver::writeInt32(index, value, error);   // keep the value
    }

    /**
     * @brief Validate before accepting: returning false refuses the put, the
     *        record gets a WRITE alarm and the client sees `error`.
     */
    bool writeFloat64(int index, double value, std::string& error) override
    {
        if(index == P_FREQ && !(value > 0 && value <= 1000))
        {
            error = "FREQ must be 0..1000 Hz";                     // the WRITE alarm's message
            return false;
        }
        if(index == P_WIDTH && !(value >= 0.1 && value <= 1e6 / getFloat64(P_FREQ)))
        {
            error = "WIDTH must be 0.1 us .. one period";
            return false;
        }
        return paras::Driver::writeFloat64(index, value, error);
    }

private:
    /* The asyn task loop, without lock()/unlock(): get/set/publish lock inside. */
    /**
     * @brief The pulse task: one tick per period while ENABLE is set.
     *
     * Each set*() is thread-safe on its own; publish() sends the changed
     * parameters to their I/O Intr records in one go.
     */
    void run()
    {
        while(!stop_.load())
        {
            const double freq = getFloat64(P_FREQ);
            pva::osal::sleepMilliseconds(static_cast<uint32_t>(1000.0 / freq));
            if(getInt32(P_ENABLE) != 0)
            {
                setInt32(P_COUNT, getInt32(P_COUNT) + 1);
                publish();                                         // callParamCallbacks()
            }
        }
    }

    int P_FREQ, P_WIDTH, P_ENABLE, P_COUNT, P_STATUS;
    pva::osal::Atomic<bool> stop_;
    pva::osal::ITask* task_;
};

/**
 * @brief The factory Driver::create() calls: the instance name is the asyn port
 *        name.
 */
paras::Driver* makePulser(const std::string& port, const paras::hal::DeviceDesc& device, std::string&)
{
    return new Pulser(port, std::atof(device.value("freq", "10").c_str()));
}

} // namespace

namespace pulser {

/**
 * @brief Registers the driver type and the st.cmd command that creates an
 *        instance, as asyn's iocsh registration does.
 */
bool registerDriver(paras::Ioc& ioc)
{
    if(!paras::Driver::registerType("pulser", &makePulser))
        return false;
    /* pulserConfigure("PULSER1", 10): the same st.cmd line as with asyn. */
    return ioc.addStartupCommand("pulserConfigure", "pulserConfigure PORT [FREQ]",
        [](const std::vector<std::string>& args) {
            if(args.size() < 2)
            {
                std::fprintf(stderr, "usage: pulserConfigure PORT [FREQ]\n");
                return 1;
            }
            paras::hal::DeviceDesc device;
            device.name = args[1];
            device.keys["freq"] = args.size() > 2 ? args[2] : "10";
            std::string error;
            if(paras::Driver::create("pulser", args[1], device, error) == nullptr)
            {
                std::fprintf(stderr, "pulserConfigure: %s\n", error.c_str());
                return 1;
            }
            return 0;
        });
}

} // namespace pulser
