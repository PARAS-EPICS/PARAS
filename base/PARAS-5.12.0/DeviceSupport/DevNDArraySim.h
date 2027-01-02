/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file DevNDArraySim.h
 * @brief "Sim" images for the ndarray record: each processing makes a test
 *        image (a moving pattern) so image clients can be tried without a
 *        camera.
 */
#ifndef PARAS_DEV_NDARRAY_SIM_H
#define PARAS_DEV_NDARRAY_SIM_H

#include "DeviceSupport.h"

/**
 * @brief Simulation device for ndarray records ("Simulation" DTYP): each
 *        processing produces a new frame with a moving diagonal gradient of the
 *        record's FTVL and DIMS, a running uniqueId and the current time.
 *
 * Use it with a periodic SCAN to exercise image clients (pvmonitor, image
 * viewers) without hardware. It also shows how a camera driver publishes
 * frames: fill a buffer, call ntndarray::setFrame().
 */
class DevNDArraySim : public DeviceSupport
{
public:
    long initRecord(PVRecord& record, void* privateData) override;
    long read(PVRecord& record, void* privateData) override;
    long write(PVRecord&, void*) override { return -1; }   // read-only source
    /**
     * @brief Frames carry their acquisition time (timeStamp and dataTimeStamp).
     */
    bool providesTimeStamp() const override { return true; }
    void* createPrivateData(PVRecord& record) override;
    void destroyPrivateData(void* data) override;
};

#endif
