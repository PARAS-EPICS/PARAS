/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVRecord.h
 * @brief PVRecord: one record of the database as device and record support see
 *        it (name, pvAccess value, EPICS fields, INP/OUT).
 */
#ifndef PVRECORD_H_
#define PVRECORD_H_

#include <map>
#include <string>
#include <cstddef>
#include <utility>

#include "TypeDef.h"
#include "NTScalar.h"
#include "PVValue.h"
#include "OSAL/OSALMutex.h"

/**
 * @brief What kind of pvAccess value a record serves: a Normative Type scalar
 *        (NTScalar and the other NT types), a general structure, or an array of
 *        structures.
 */
enum class PVDataType {
    NTScalar,
    Structure,
    StructureArray
};

/**
 * @brief One record of the database, as device and record support see it:
 *   name          the PV name ("LINAC:BPM01")
 *   type, value   the pvAccess structure: its layout (TypeDef) and the
 *                 current values (PVValue), e.g. value, alarm.severity,
 *                 timeStamp.secondsPastEpoch, display.units
 *   fields        the EPICS fields as text (ESLO, HIHI, RVAL ...), read and
 *                 written through RecordFields.h
 *   deviceInput/deviceOutput   the INP/OUT text for the device support
 * The IOC holds the record's lock while it calls device and record support,
 * so code there may read and write all of this freely; code on another task
 * must not touch a record directly (use scanIoRequest, or a driver's
 * parameters, and let the record copy the data when it processes).
 */
struct PVRecord {

    std::string name;
    PVDataType dataType;
    TypeDef type;

    /** @brief Existing NTScalar storage */
    NTScalar scalar;

    /** @brief New generic PV storage */
    PVValue value;

    /** @brief Device-link configuration needed during initialization. */
    std::string deviceInput;
    std::string deviceOutput;

    /**
     * @brief Maximum allowed length for a primary waveform/array value; 0 =
     *        unlimited.
     */
    size_t maxArrayElements;
    /**
     * @brief EPICS fields that are not part of the record's pvData structure,
     *        by name: every field of the database definition as loaded (text),
     *        and fields record support keeps up to date (RVAL, ...).
     *
     * Read and written under the record lock, through RecordFields.h.
     */
    std::map<std::string, std::string> fields;

    /**
     * @brief Asynchronous device support (DeviceSupport.h, kDevicePending), set
     * by the IOC under the record lock for the duration of one processing:
     *   AsyncNone      a put or DOL write: the device must finish its I/O now
     *   AsyncStart     a scan, event, I/O Intr or link: it may start I/O and
     *                  return kDevicePending
     *   AsyncComplete  the processing after the device's completion: it
     *                  returns the result of that I/O
     */
    enum AsyncPhase { AsyncNone, AsyncStart, AsyncComplete };
    AsyncPhase asyncPhase = AsyncNone;

    /**
     * @brief An empty NTScalar record with its own mutex (filled by
     *        PVRecordFactory).
     */
    PVRecord()
        : dataType(PVDataType::NTScalar),
          maxArrayElements(0),
          mutex_(pva::osal::createMutex())
    {
    }

    /** @brief Frees the record's mutex. */
    ~PVRecord()
    {
        delete mutex_;
        mutex_ = 0;
    }

    PVRecord(const PVRecord&) = delete;
    PVRecord& operator=(const PVRecord&) = delete;

    /**
     * @brief Move a record (records are moved into the database, never copied);
     *        the mutex moves with it.
     */
    PVRecord(PVRecord&& other)
        : name(std::move(other.name)),
          dataType(other.dataType),
          type(std::move(other.type)),
          scalar(std::move(other.scalar)),
          value(std::move(other.value)),
          deviceInput(std::move(other.deviceInput)),
          deviceOutput(std::move(other.deviceOutput)),
          maxArrayElements(other.maxArrayElements),
          fields(std::move(other.fields)),
          asyncPhase(other.asyncPhase),
          mutex_(other.mutex_)
    {
        other.mutex_ = 0;
    }

    /**
     * @brief Move-assign a record: its mutex is freed and the other's taken
     *        over.
     */
    PVRecord& operator=(PVRecord&& other)
    {
        if(this != &other)
        {
            delete mutex_;

            name = std::move(other.name);
            dataType = other.dataType;
            type = std::move(other.type);
            scalar = std::move(other.scalar);
            value = std::move(other.value);
            deviceInput = std::move(other.deviceInput);
            deviceOutput = std::move(other.deviceOutput);
            maxArrayElements = other.maxArrayElements;
            fields = std::move(other.fields);
            asyncPhase = other.asyncPhase;
            mutex_ = other.mutex_;

            other.mutex_ = 0;
        }

        return *this;
    }

private:
    friend class PVDatabase;
    mutable pva::osal::IMutex* mutex_;
};

#endif
