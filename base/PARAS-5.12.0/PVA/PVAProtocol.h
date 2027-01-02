/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVAProtocol.h
 * @brief pvAccess protocol constants: default ports, the header magic and
 *        version, and the message command codes.
 * @date Aug 7, 2026
 * @author radhika
 */

#ifndef PVAPROTOCOL_H_
#define PVAPROTOCOL_H_
#include <stdint.h>


constexpr uint16_t PVA_TCP_PORT = 5075;
constexpr uint16_t PVA_UDP_PORT = 5076;

constexpr uint8_t PVA_MAGIC = 0xCA;
constexpr uint8_t PVA_VERSION = 2;





/** @brief PVA Application Commands */
static constexpr uint8_t CMD_BEACON             = 0x00;
static constexpr uint8_t CMD_CONNECTION_VALIDATION = 0x01;
static constexpr uint8_t CMD_ECHO               = 0x02;
static constexpr uint8_t CMD_SEARCH             = 0x03;
static constexpr uint8_t CMD_SEARCH_RESPONSE    = 0x04;
static constexpr uint8_t CMD_CREATE_CHANNEL     = 0x07;
static constexpr uint8_t CMD_DESTROY_CHANNEL    = 0x08;
static constexpr uint8_t CMD_CONNECTION_VALIDATED = 0x09;
static constexpr uint8_t CMD_GET                = 0x0A;
static constexpr uint8_t CMD_PUT                = 0x0B;
static constexpr uint8_t CMD_PUT_GET            = 0x0C;
static constexpr uint8_t CMD_MONITOR            = 0x0D;
static constexpr uint8_t CMD_ARRAY              = 0x0E;
static constexpr uint8_t CMD_DESTROY_REQUEST    = 0x0F;
/* Largest PVA message PARAS accepts or builds (images, long waveforms). */
#ifndef PVA_MAX_MESSAGE_BYTES
#define PVA_MAX_MESSAGE_BYTES (64u * 1024u * 1024u)
#endif

/** @brief Interval between server beacons. */
static constexpr unsigned int PVA_BEACON_PERIOD_MS = 15000;

static constexpr uint8_t CMD_GET_FIELD          = 0x11;
static constexpr uint8_t CMD_MESSAGE            = 0x12;
static constexpr uint8_t CMD_RPC                = 0x14;
static constexpr uint8_t CMD_CANCEL_REQUEST     = 0x15;



//enum PVACommand
//{
//    CMD_BEACON          = 0,
//    CMD_SEARCH          = 3,
//    CMD_SEARCH_RESPONSE = 4,
//    CMD_CREATE_CHANNEL  = 7,
//    CMD_GET             = 10,
//    CMD_PUT             = 11,
//    CMD_MONITOR         = 13
//};




#endif /* PVAPROTOCOL_H_ */
