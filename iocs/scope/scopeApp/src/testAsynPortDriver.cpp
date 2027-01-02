/* SPDX-License-Identifier: LicenseRef-asyn (see ../LICENSE.asyn) */
/**
 * @file testAsynPortDriver.cpp
 * @brief Asyn driver that inherits from the asynPortDriver class to demonstrate its use.
 * It simulates a digital scope looking at a 1kHz 1000-point noisy sine wave.  Controls are
 * provided for time/division, volts/division, volt offset, trigger delay, noise
 * amplitude, update time,
 * and run/stop.
 * Readbacks are provides for the waveform data, min, max and mean values.
 *
 * Created Feb. 5, 2009
 *
 * Copyright (c) 2002 University of Chicago, The Regents of the University of
 * California, and Berliner Elektronenspeicherring Gesellschaft fuer
 * Synchrotronstrahlung m.b.H. (BESSY). Copyright (c) 2004 by Danfysik and
 * Cosylab. Distributed under the asynDriver Software License Agreement,
 * ../LICENSE.asyn.
 *
 * MODIFIED for PARAS (2026), from epics-modules/asyn commit 26a1388,
 * testAsynPortDriverApp/src/testAsynPortDriver.cpp. Changed portions:
 *   - base class asynPortDriver -> paras::Driver (parameters, callbacks,
 *     write hooks, the thread and the event: see the table below);
 *   - readFloat64Array removed: arrays are parameters (setFloat64Array) and
 *     DTYP "Driver" waveform records read them;
 *   - readEnum / doCallbacksEnum removed: PARAS has no driver-written menus,
 *     so the VoltsPerDivSelect menu is fixed in the .db (values still in mV);
 *   - the destructor stops the task with a flag instead of a lock;
 *   - asynPrint tracing replaced by the record's WRITE alarm and stdout.
 * The simulation (simTask's loop body) and every parameter name are unchanged.
 *
 *   asyn                                      PARAS
 *   class X : public asynPortDriver           class X : public paras::Driver
 *   createParam(name, asynParamFloat64, &P)   P = addParam(name, Float64, writable)
 *   setDoubleParam / getDoubleParam           setFloat64 / getFloat64
 *   callParamCallbacks()                      publish()
 *   doCallbacksFloat64Array(p, n, P, 0)       setFloat64Array(P, v); publish()
 *   readFloat64Array()                        (not needed: the array is a parameter)
 *   writeInt32(pasynUser, value)              writeInt32(index, value, error)
 *   epicsThreadCreate in the constructor      start(): pva::osal::createTask
 *   epicsEventId / WaitWithTimeout            hal::Event / wait(ms)
 *   lock() / unlock()                         (set/get/publish lock inside)
 *   iocshRegister(testAsynPortDriverConfigure) ioc.addStartupCommand(...)
 *
 * @author Mark Rivers
 */
#include "testAsynPortDriver.h"

#include "Driver.h"
#include "Hal.h"
#include "ParasIoc.h"
#include "OSALAtomic.h"
#include "OSALTask.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

/**
 * @brief The simulated scope: a 1 kHz sine of 1 V amplitude, sampled over 10
 *        divisions.
 *
 * The settings below (time/div, volts/div, offset, trigger delay, noise) behave
 * like the knobs of a real oscilloscope.
 */
#define FREQUENCY 1000       /* Frequency in Hz */
#define AMPLITUDE 1.0        /* Plus and minus peaks of sin wave */
#define NUM_DIVISIONS 10     /* Number of scope divisions in X and Y */
#define MIN_UPDATE_TIME 0.02 /* Minimum update time, to prevent CPU saturation */

namespace {

const char* driverName = "testAsynPortDriver";

/**
 * @brief The asyn example testAsynPortDriver ported to a paras::Driver: a
 *        simulated scope that computes a noisy sine wave and its statistics.
 */
class testAsynPortDriver : public paras::Driver
{
public:
    /**
     * @brief A driver `portName` with waveforms of `maxPoints` points; starts
     *        the simulation task.
     */
    testAsynPortDriver(const std::string& portName, int maxPoints)
        : paras::Driver(portName), exiting_(false), task_(nullptr), eventId_(nullptr)
    {
        /* Make sure maxPoints is positive */
        if(maxPoints < 1) maxPoints = 100;

        /* Allocate the waveform array and set the time base array */
        pData_.assign(maxPoints, 0.0);
        std::vector<double> timeBase(maxPoints);
        for(int i = 0; i < maxPoints; i++)
            timeBase[i] = maxPoints > 1 ? (double)i / (maxPoints - 1) * NUM_DIVISIONS : 0.0;

        eventId_ = paras::hal::createEvent();
        /* createParam(name, type, &index): true = records may write it. */
        // The parameter names are the asyn "drvInfo" strings of the original, so
        // the .db's links stay the same: INP "@testAPD SCOPE_MEAN_VALUE".
        P_Run               = addParam("SCOPE_RUN",                  Int32,        true);
        P_MaxPoints         = addParam("SCOPE_MAX_POINTS",           Int32);
        P_TimePerDiv        = addParam("SCOPE_TIME_PER_DIV",         Float64,      true);
        P_TimePerDivSelect  = addParam("SCOPE_TIME_PER_DIV_SELECT",  Int32,        true);
        P_VertGain          = addParam("SCOPE_VERT_GAIN",            Float64,      true);
        P_VertGainSelect    = addParam("SCOPE_VERT_GAIN_SELECT",     Int32,        true);
        P_VoltsPerDiv       = addParam("SCOPE_VOLTS_PER_DIV",        Float64,      true);
        P_VoltsPerDivSelect = addParam("SCOPE_VOLTS_PER_DIV_SELECT", Int32,        true);
        P_VoltOffset        = addParam("SCOPE_VOLT_OFFSET",          Float64,      true);
        P_TriggerDelay      = addParam("SCOPE_TRIGGER_DELAY",        Float64,      true);
        P_NoiseAmplitude    = addParam("SCOPE_NOISE_AMPLITUDE",      Float64,      true);
        P_UpdateTime        = addParam("SCOPE_UPDATE_TIME",          Float64,      true);
        P_Waveform          = addParam("SCOPE_WAVEFORM",             Float64Array);
        P_TimeBase          = addParam("SCOPE_TIME_BASE",            Float64Array);
        P_MinValue          = addParam("SCOPE_MIN_VALUE",            Float64);
        P_MaxValue          = addParam("SCOPE_MAX_VALUE",            Float64);
        P_MeanValue         = addParam("SCOPE_MEAN_VALUE",           Float64);

        /* Set the initial values of some parameters */
        setInt32  (P_MaxPoints,         maxPoints);
        setInt32  (P_Run,               0);
        setInt32  (P_VertGainSelect,    10);
        setVertGain();
        setFloat64(P_VoltsPerDiv,       1.0);
        setInt32  (P_VoltsPerDivSelect, 1000);
        setFloat64(P_VoltOffset,        0.0);
        setFloat64(P_TriggerDelay,      0.0);
        setFloat64(P_TimePerDiv,        0.001);
        setInt32  (P_TimePerDivSelect,  1000);
        setFloat64(P_UpdateTime,        0.5);
        setFloat64(P_NoiseAmplitude,    0.1);
        setFloat64(P_MinValue,          0.0);
        setFloat64(P_MaxValue,          0.0);
        setFloat64(P_MeanValue,         0.0);
        setFloat64Array(P_TimeBase,     timeBase);
        setFloat64Array(P_Waveform,     pData_);
    }

    /** @brief Stops the simulation task and waits for it. */
    ~testAsynPortDriver() override
    {
        // Tell the simTask function to finish by setting the exit flag and waking
        // up the thread, then wait for it.
        exiting_.store(true);
        if(eventId_ != nullptr) eventId_->signal();
        if(task_ != nullptr)
        {
            task_->join();
            delete task_;
        }
        delete eventId_;
    }

    const char* typeName() const override { return "testAsynPortDriver"; }

    /**
     * @brief Called once every record is initialized: the asyn constructor's
     *        epicsThreadCreate("testAsynPortDriverTask", ...).
     */
    bool start(std::string& error) override
    {
        if(eventId_ == nullptr)
        {
            error = "cannot create the wake-up event";
            return false;
        }
        task_ = pva::osal::createTask([this]() { simTask(); }, "testAsynPortDriverTask", 0,
                                      pva::osal::kPriorityAcquisition);
        if(task_ == nullptr || !task_->start())
        {
            error = "epicsThreadCreate failure";
            return false;
        }
        return true;
    }

    /**
     * @brief Called when a record writes an Int32 parameter
     *        (pasynInt32->write()).
     *
     * Sends a signal to the simTask thread if the value of P_Run has changed.
     */
    bool writeInt32(int function, int32_t value, std::string& error) override
    {
        /* Set the parameter in the parameter library. */
        if(!paras::Driver::writeInt32(function, value, error))
            return false;

        if(function == P_Run) {
            /* If run was set then wake up the simulation task */
            if(value) eventId_->signal();
        }
        else if(function == P_VertGainSelect) {
            setVertGain();
        }
        else if(function == P_VoltsPerDivSelect) {
            setVoltsPerDiv();
        }
        else if(function == P_TimePerDivSelect) {
            setTimePerDiv();
        }
        /* Do callbacks so higher layers see any changes */
        publish();
        return true;
    }

    /**
     * @brief Called when a record writes a Float64 parameter
     *        (pasynFloat64->write()).
     *
     * Sends a signal to the simTask thread if the value of P_UpdateTime has
     * changed.
     */
    bool writeFloat64(int function, double value, std::string& error) override
    {
        if(function == P_UpdateTime && value < MIN_UPDATE_TIME) {
            /* Make sure the update time is valid. If not change it (asyn's warning). */
            std::printf("%s:writeFloat64: warning, update time too small, changed from %f to %f\n",
                        driverName, value, MIN_UPDATE_TIME);
            value = MIN_UPDATE_TIME;
        }
        if(!paras::Driver::writeFloat64(function, value, error))
            return false;
        if(function == P_UpdateTime) {
            /* If the update time has changed and we are running then wake up the simulation task */
            if(getInt32(P_Run)) eventId_->signal();
        }
        publish();
        return true;
    }

private:
    /**
     * @brief The simulation task.
     *
     * The event is the task's "doorbell": a put to RUN or UPDATE_TIME rings it,
     * so a change takes effect at once instead of at the end of the current
     * wait. Each pass reads the settings from the parameters (get*), computes
     * one sweep and its statistics, then sets the results and publishes them in
     * one go.
     */
    void simTask()
    {
        double timePerDiv, voltsPerDiv, voltOffset, triggerDelay, noiseAmplitude;
        double updateTime, minValue, maxValue, meanValue;
        double time, timeStep;
        double noise, yScale;
        int32_t run, i, maxPoints;
        double pi = 4.0 * std::atan(1.0);

        /* Loop until it's time to exit */
        while(1) {
            if(exiting_.load()) break;
            updateTime = getFloat64(P_UpdateTime);
            run = getInt32(P_Run);
            // Wait for a command to start, or wait for updateTime
            if(run) eventId_->wait(static_cast<uint32_t>(updateTime * 1000.0 + 0.5));
            else    eventId_->wait(1000);        // asyn waits forever; we also check exiting_
            if(exiting_.load()) break;
            /* run could have changed while we were waiting */
            run = getInt32(P_Run);
            if(!run) continue;
            maxPoints      = getInt32  (P_MaxPoints);
            timePerDiv     = getFloat64(P_TimePerDiv);
            voltsPerDiv    = getFloat64(P_VoltsPerDiv);
            voltOffset     = getFloat64(P_VoltOffset);
            triggerDelay   = getFloat64(P_TriggerDelay);
            noiseAmplitude = getFloat64(P_NoiseAmplitude);
            time = triggerDelay;
            timeStep = timePerDiv * NUM_DIVISIONS / maxPoints;
            minValue = 1e6;
            maxValue = -1e6;
            meanValue = 0.;

            yScale = 1.0 / voltsPerDiv;
            for(i = 0; i < maxPoints; i++) {
                noise = noiseAmplitude * (std::rand() / (double)RAND_MAX - 0.5);
                pData_[i] = AMPLITUDE * (std::sin(time * FREQUENCY * 2 * pi)) + noise;
                /* Compute statistics before doing the yOffset and yScale */
                if(pData_[i] < minValue) minValue = pData_[i];
                if(pData_[i] > maxValue) maxValue = pData_[i];
                meanValue += pData_[i];
                // Convert volts to screen divisions: centre line at 5, scaled by volts/div.
                pData_[i] = NUM_DIVISIONS / 2 + yScale * (voltOffset + pData_[i]);
                time += timeStep;
            }
            meanValue = meanValue / maxPoints;
            setFloat64(P_MinValue, minValue);
            setFloat64(P_MaxValue, maxValue);
            setFloat64(P_MeanValue, meanValue);
            setFloat64Array(P_Waveform, pData_);    // doCallbacksFloat64Array
            publish();                              // callParamCallbacks
        }
    }

    /** @brief The vertical gain from its menu selection. */
    void setVertGain()
    {
        /* asyn also rebuilt the VoltsPerDivSelect menu here (readEnum); in
         * PARAS the menu is fixed in the .db. */
        setFloat64(P_VertGain, static_cast<double>(getInt32(P_VertGainSelect)));
    }

    /** @brief Volts per division from its menu selection (mV). */
    void setVoltsPerDiv()
    {
        // Integer volts are in mV
        setFloat64(P_VoltsPerDiv, getInt32(P_VoltsPerDivSelect) / 1000.);
    }

    /** @brief Time per division from its menu selection (microseconds). */
    void setTimePerDiv()
    {
        // Integer times are in microseconds
        setFloat64(P_TimePerDiv, getInt32(P_TimePerDivSelect) / 1000000.);
    }

    /**
     * @brief Values used for pasynUser->reason, and indexes into the parameter
     *        library.
     */
    int P_Run, P_MaxPoints, P_TimePerDiv, P_TimePerDivSelect, P_VertGain, P_VertGainSelect;
    int P_VoltsPerDiv, P_VoltsPerDivSelect, P_VoltOffset, P_TriggerDelay, P_NoiseAmplitude;
    int P_UpdateTime, P_Waveform, P_TimeBase, P_MinValue, P_MaxValue, P_MeanValue;

    pva::osal::Atomic<bool> exiting_;
    pva::osal::ITask* task_;
    paras::hal::Event* eventId_;
    std::vector<double> pData_;
};

/**
 * @brief The factory Driver::create() calls: the instance name is the asyn port
 *        name.
 */
paras::Driver* makeDriver(const std::string& portName, const paras::hal::DeviceDesc& device, std::string&)
{
    return new testAsynPortDriver(portName, std::atoi(device.value("maxpoints", "1000").c_str()));
}

} // namespace

namespace scope {

/**
 * @brief Two ways to create the driver: a board file line "driver =
 *        testAsynPortDriver testAPD", or, as in the asyn original, the st.cmd
 *        command testAsynPortDriverConfigure, registered here as a start-up
 *        command.
 */
bool registerDriver(paras::Ioc& ioc)
{
    if(!paras::Driver::registerType("testAsynPortDriver", &makeDriver))
        return false;
    /* testAsynPortDriverConfigure("testAPD", 1000): the same st.cmd line as with asyn. */
    return ioc.addStartupCommand("testAsynPortDriverConfigure", "testAsynPortDriverConfigure portName maxPoints",
        [](const std::vector<std::string>& args) {
            if(args.size() < 2)
            {
                std::fprintf(stderr, "usage: testAsynPortDriverConfigure portName maxPoints\n");
                return 1;
            }
            paras::hal::DeviceDesc device;
            device.name = args[1];
            device.keys["maxpoints"] = args.size() > 2 ? args[2] : "1000";
            std::string error;
            if(paras::Driver::create("testAsynPortDriver", args[1], device, error) == nullptr)
            {
                std::fprintf(stderr, "testAsynPortDriverConfigure: %s\n", error.c_str());
                return 1;
            }
            return 0;
        });
}

} // namespace scope
