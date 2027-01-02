/* SPDX-License-Identifier: LicenseRef-asyn (see ../LICENSE.asyn) */
/**
 * @file testAsynPortDriver.h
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
 * MODIFIED for PARAS (2026): ported from asynPortDriver to paras::Driver.
 * The class now lives in testAsynPortDriver.cpp; this header only declares
 * the registration function. Taken from epics-modules/asyn, commit 26a1388.
 *
 * @author Mark Rivers
 */
#ifndef TEST_ASYN_PORT_DRIVER_H
#define TEST_ASYN_PORT_DRIVER_H

namespace paras { class Ioc; }

namespace scope {
/**
 * @brief Register driver type "testAsynPortDriver" and the st.cmd command
 *        testAsynPortDriverConfigure(portName, maxPoints), as asyn's iocsh
 *        does.
 */
bool registerDriver(paras::Ioc& ioc);
}

#endif
