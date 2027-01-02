// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DriverBuiltins.cpp
 * @brief The drivers (and, in sim builds, the device models) built into PARAS,
 *        registered on first use of the driver layer (loadDefaultBoard).
 */
#include "Driver.h"

#include "paras_config.h"

#if PARAS_DRIVER_AXIDMA
#include "AxiDma.h"
#if defined(PARAS_HAL_BACKEND_SIM)
#include "AxiDmaSim.h"
#endif
#endif
#if PARAS_DRIVER_LLRF
#include "LlrfClock.h"
#if defined(PARAS_HAL_BACKEND_SIM)
#include "Clk104Sim.h"
#endif
#endif

namespace paras {

/**
 * @brief Register the driver types compiled into this build (AXI DMA, Clk104
 *        ..., each behind its PARAS_DRIVER_* option); once.
 */
void registerBuiltinDrivers()
{
    static bool done = false;
    if(done)
        return;
    done = true;
#if PARAS_DRIVER_AXIDMA
    registerAxiDmaLoopback();
#if defined(PARAS_HAL_BACKEND_SIM)
    registerAxiDmaSimModel();
#endif
#endif
#if PARAS_DRIVER_LLRF
    registerLlrfClock();
#if defined(PARAS_HAL_BACKEND_SIM)
    registerClk104SimModel();
#endif
#endif
}

} // namespace paras
