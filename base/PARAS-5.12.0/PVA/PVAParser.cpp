// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVAParser.cpp
 * @brief Decoding a pvAccess message header (magic 0xCA, version, flags,
 *        command, payload size) and a beacon, for diagnostics (big-endian
 *        only).
 */
#include "PVAParser.h"
#include "PVALog.h"
#include <string.h>
#include <cstdio>

/** @brief Big-endian 16-bit value at `p`. */
static uint16_t get16(const uint8_t* p)
{
    return (p[0]<<8)|p[1];
}

/** @brief Big-endian 32-bit value at `p`. */
static uint32_t get32(const uint8_t* p)
{
    return (p[0]<<24)|(p[1]<<16)|(p[2]<<8)|p[3];
}

/**
 * @brief Check and decode an 8-byte header: magic 0xCA, version, flags,
 *        command, size.
 */
bool PVAParser::parseHeader(const uint8_t* pkt,
                            size_t len,
                            PVAHeader& h)
{
    if(len<8)
        return false;

    h.magic   = pkt[0];
    h.version = pkt[1];
    h.flags   = pkt[2];
    h.command = pkt[3];

    h.payloadSize = get32(pkt+4);

    return true;
}

/**
 * @brief Decode a beacon, little-endian as PARAS sends them.
 *
 * Not part of the build: PVABeacon::deserialize() is the live decoder.
 */
bool PVAParser::parseBeacon(const uint8_t* pkt,
                            size_t len,
                            PVABeacon& b)
{
    if(!parseHeader(pkt,len,b.hdr))
        return false;

    memcpy(b.guid,pkt+8,12);

    /* Not part of the build; PVABeacon::deserialize() is the live decoder.
     * Fields as PVABeacon, little-endian as PARAS sends them. */
    b.flags = pkt[20];

    b.beaconSequence = pkt[21];

    b.changeCount = static_cast<uint16_t>(pkt[22] | (pkt[23] << 8));

    memcpy(b.serverAddress,pkt+24,16);

    b.tcpPort = static_cast<uint16_t>(pkt[40] | (pkt[41] << 8));

    uint8_t n = pkt[42];

    memcpy(b.protocol,pkt+43,n);

    b.protocol[n]='\0';

    print(b);

    return true;
}

/** @brief Dump a beacon (DEBUG). */
void PVAParser::print(PVABeacon& b) const
{
    PVA_LOG(LogLevel::INFO,"\n===== PVA Beacon =====\n");

    PVA_LOG(LogLevel::INFO,"Version      : %u\n", b.hdr.version);
    PVA_LOG(LogLevel::INFO,"Flags        : 0x%02X\n", b.hdr.flags);
    PVA_LOG(LogLevel::INFO,"Payload Size : %u\n", b.hdr.payloadSize);

    PVA_LOG(LogLevel::INFO,"GUID         : ");

    for(int i=0;i<12;i++)
        PVA_LOG(LogLevel::INFO,"%02X", b.guid[i]);

    PVA_LOG(LogLevel::INFO,"\n");

    PVA_LOG(LogLevel::INFO,"Sequence     : %u\n", b.beaconSequence);

    PVA_LOG(LogLevel::INFO,"TCP Port     : %u\n", b.tcpPort);

    PVA_LOG(LogLevel::INFO,"Protocol     : %s\n", b.protocol);

    PVA_LOG(LogLevel::INFO,"======================\n");
}

