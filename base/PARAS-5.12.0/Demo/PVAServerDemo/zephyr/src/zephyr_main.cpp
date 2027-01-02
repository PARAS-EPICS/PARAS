// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file zephyr_main.cpp
 * @brief PARAS PVAServerDemo on Zephyr: entry point, embedded files, console.
 *
 * Zephyr brings up the kernel, the network stack and (with
 * CONFIG_NET_CONFIG_SETTINGS) the static IPv4 address before calling
 * main(void) in its main thread. This file:
 *   - embeds the record database (PARAS_DB) and the DBD generated for the
 *     build's component selection, since the image has no file system;
 *   - provides the IOC shell's character source and sink
 *     (paras_console_read_char / paras_console_write, FreeRTOSConsole.h);
 *   - calls the PARAS entry in Demo/PVAServerDemo/main.cpp.
 */

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/uart.h>

#include <cstdio>

/* ---- Embedded files (generate_inc_file_for_target in CMakeLists.txt) ---- */

static const char g_database[] = {
#include "paras_db.inc"
    0x00
};

static const char g_dbd[] = {
#include "paras_dbd.inc"
    0x00
};

/** @brief The database text built into the Zephyr image. */
extern "C" const char *paras_zephyr_database_text(void)
{
    return g_database;
}

/** @brief The DBD text built into the Zephyr image. */
extern "C" const char *paras_zephyr_dbd_text(void)
{
    return g_dbd;
}

/* ---- IOC shell console: the board's Zephyr console UART ------------------ */

/**
 * @brief Next character, or -1 if none is waiting.
 *
 * Never blocks: RtosConsole sleeps between polls, so other tasks run meanwhile.
 * A board without a console UART gets no input (the IOC still runs).
 */
extern "C" int paras_console_read_char(void)
{
#if DT_HAS_CHOSEN(zephyr_console)
    static const struct device *const console = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
    unsigned char c = 0;
    if(device_is_ready(console) && uart_poll_in(console, &c) == 0)
        return c;
#endif
    return -1;
}

/**
 * @brief Same path as PVA_LOG (stdout), so shell output and log lines keep
 *        their order; FreeRTOSConsole::write holds the log lock around the
 *        call.
 */
extern "C" void paras_console_write(const char *text, unsigned length)
{
    std::fwrite(text, 1, length, stdout);
    std::fflush(stdout);
}

/* ---- PHY address check (Xilinx GEM boards, e.g. bz10v2) -------------------- */

#if DT_HAS_COMPAT_STATUS_OKAY(xlnx_gem_mdio)
#include <zephyr/drivers/mdio.h>

#define PARAS_GEM_NODE DT_COMPAT_GET_ANY_STATUS_OKAY(xlnx_gem)
#define PARAS_MDIO_NODE DT_COMPAT_GET_ANY_STATUS_OKAY(xlnx_gem_mdio)

/**
 * @brief Zephyr's PHY driver uses the address in the devicetree; the FreeRTOS
 *        build detected it.
 *
 * Scan the bus once and say where a PHY answers, so a wrong address is visible
 * on the first boot instead of as a link that never comes up. Read-only.
 */
static void paras_check_phy_address(void)
{
    const struct device *const mdio = DEVICE_DT_GET(PARAS_MDIO_NODE);
#if DT_NODE_HAS_PROP(PARAS_GEM_NODE, phy_handle)
    const int configured = DT_REG_ADDR(DT_PHANDLE(PARAS_GEM_NODE, phy_handle));
#else
    const int configured = -1;
#endif
    if(!device_is_ready(mdio))
    {
        std::printf("PARAS: MDIO: bus not ready, PHY address not checked\n");
        return;
    }
    int found = 0;
    for(uint8_t address = 0; address < 32; ++address)
    {
        uint16_t id1 = 0xFFFF, id2 = 0xFFFF;
        if(mdio_read(mdio, address, 2, &id1) != 0 || mdio_read(mdio, address, 3, &id2) != 0)
            continue;
        if(id1 == 0xFFFF || id1 == 0x0000)
            continue;
        ++found;
        std::printf("PARAS: MDIO: PHY %04x:%04x at address %u (devicetree: %d)%s\n",
                    id1, id2, address, configured,
                    address == configured ? "" : "  <- set BZ10V2_PHY_ADDR, see bz10v2.dts");
    }
    if(found == 0)
        std::printf("PARAS: MDIO: no PHY answered on the bus\n");
}
#endif

/* ---- Entry ------------------------------------------------------------------ */

extern "C" int paras_pvaserver_main(int argc, char **argv);

#ifndef PARAS_ZEPHYR_DB_NAME
#define PARAS_ZEPHYR_DB_NAME "ioc.db"
#endif

/**
 * @brief Zephyr entry: the database and DBD are compiled into the image (no
 *        file system); their names here are only for messages.
 */
int main(void)
{
    static char arg0[] = "PVAServerDemo";
    static char arg1[] = PARAS_ZEPHYR_DB_NAME;          /* names for messages */
    static char arg2[] = "parasSupport.dbd";
    char *argv[] = { arg0, arg1, arg2, nullptr };

#if DT_HAS_COMPAT_STATUS_OKAY(xlnx_gem_mdio)
    paras_check_phy_address();
#endif

    const int rc = paras_pvaserver_main(3, argv);
    std::printf("PARAS: PVAServerDemo returned %d\n", rc);
    return rc;
}
