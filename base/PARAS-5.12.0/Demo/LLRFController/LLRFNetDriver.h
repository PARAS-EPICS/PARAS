/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_LLRF_NET_DRIVER_H
#define PARAS_LLRF_NET_DRIVER_H
/**
 * @file LLRFNetDriver.h
 * @brief LLRF driver for an external controller model reached over TCP
 *        (tools/llrf_cavity_sim.py --serve, or any program speaking the
 *        protocol below).
 *
 * It plays the same role as LLRFSimulator: DevLLRF and the database are
 * unchanged, only the link's device name differs:
 *
 *     field(INP, "\@net reg=AMPL_RB group=acq")
 *     field(INP, "\@net:\<IPv4 address>:\<port> reg=AMPL_RB group=acq")
 *
 * "net" alone takes the address from the environment variable PARAS_LLRF_NET
 * ("\<IPv4 address>:\<port>"), else 127.0.0.1:29900. Typical values:
 *     Linux IOC, model on the same host       (unset)
 *     FreeRTOS POSIX simulator with libslirp  PARAS_LLRF_NET=172.19.192.1:29900
 *                                             (the slirp gateway is the host)
 *
 * The IOC is the TCP client; the model is the server. A task connects (and
 * reconnects every second while the model is not there), receives frames,
 * and for every frame:
 *   - stores the samples and the read-only registers,
 *   - raises the frame interrupt (the handler DevLLRF installed), exactly as
 *     LLRFSimulator does from its task.
 * Setpoint writes (CTRL_ENABLE, RF_ON, FAULT_RESET, AMPL_SP, PHASE_SP,
 * PHASE_ROTATION, DETUNE_SP) are kept in a local register cache and sent to
 * the model after the next frame. On every (re)connect all setpoints are
 * sent, so the IOC's values win and a restarted model picks them up.
 * Register reads always come from the cache, so output records start
 * bumpless even before the model is connected.
 *
 * Wire protocol (little-endian, as x86 and the Zynq ARM cores are):
 *   header   char magic[4] = "LLRF", uint16 type, uint16 0, uint32 length
 *   type 1   FRAME   model -> IOC   uint64 sequence,
 *                                   int32  registers[REG_COUNT]   (index 0 unused),
 *                                   int16  samples[CH_COUNT][kSamples]
 *   type 2   WRITE   IOC -> model   uint32 register, int32 value
 * `length` is the payload length after the header.
 */
#include "LLRFDriver.h"
#include "OSALAtomic.h"
#include "OSALMutex.h"
#include "OSALSocket.h"
#include "OSALTask.h"

namespace llrf {

/**
 * @brief An LLRF controller reached over TCP (frames and registers from a
 *        remote simulator).
 */
class NetDriver : public Driver
{
public:
    /** @brief `device` is "net" or "net:\<IPv4 address>:\<port>". */
    explicit NetDriver(const std::string& device);
    ~NetDriver();

    /**
     * @brief False (with a reason) if `device` is not a valid net device name.
     */
    static bool parseDevice(const std::string& device, std::string& host,
                            uint16_t& port, std::string& error);

    /** @brief "net ..." with the address. */
    const char* description() const { return description_.c_str(); }
    void setInterruptHandler(InterruptHandler handler, void* arg);
    bool start(std::string& error);
    bool readRegister(Register reg, int32_t& value);
    bool writeRegister(Register reg, int32_t value);
    bool latestFrame(Frame& frame);

private:
    NetDriver(const NetDriver&);
    NetDriver& operator=(const NetDriver&);

    void run();                                   ///< connect, receive, reconnect
    bool session(pva::osal::ITcpSocket& socket);  ///< one connection; false when it ends
    bool readExact(pva::osal::ITcpSocket& socket, uint8_t* data, std::size_t size);
    bool sendPendingWrites(pva::osal::ITcpSocket& socket, bool all);

    std::string description_;
    std::string host_;
    uint16_t port_;
    InterruptHandler handler_;
    void* handlerArg_;
    pva::osal::IMutex* mutex_;          ///< registers, pending writes, frames
    pva::osal::ITask* task_;
    pva::osal::Atomic<bool> running_;
    int32_t regs_[REG_COUNT];           ///< register cache
    bool pending_[REG_COUNT];           ///< writes not yet sent to the model
    int32_t pendingValue_[REG_COUNT];
    Frame* newest_;
    Frame* work_;
    bool taken_;
    int16_t* rxSamples_;                ///< receive buffer for one frame's samples
};

} // namespace llrf

#endif
