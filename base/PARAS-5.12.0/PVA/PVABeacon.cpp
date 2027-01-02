// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVABeacon.cpp
 * @brief True for an all-zero IPv4-mapped address: use the datagram source.
 *
 * Implements PVABeacon.h.
 * @date Aug 7, 2026
 * @author radhika
 */


#include "PVABeacon.h"

#include "Serialization.h"
#include "PVAWire.h"
#include <string>
#include "PVALog.h"

#include <stdio.h>
#include <string.h>

/** @brief An empty beacon: header 0xCA version 2, from server. */
PVABeacon::PVABeacon()
{
    memset(guid,0,sizeof(guid));

    flags = 0;

    beaconSequence = 0;

    changeCount = 0;

    memset(serverAddress,0,sizeof(serverAddress));

    tcpPort = 0;

    protocol[0] = '\0';
}

/**
 * @brief Wire layout (after the 8-byte header):
 *   guid[12] flags(u8) beaconSequence(u8) changeCount(u16)
 *   serverAddress[16] serverPort(u16) protocol(string) [serverStatus]
 *
 * Earlier versions read changeCount/serverPort with BufferReader::get16(),
 * which is always big-endian, so a little-endian beacon (including PARAS's
 * own) decoded port 5075 as 54035. Flags and sequence were also read as one
 * 16-bit "serverStatus". The optional trailing serverStatus field is not
 * decoded.
 */
bool PVABeacon::deserialize(BufferReader& in)
{
    if(!Serialization::read(in,hdr))     /* also sets in.byteOrder() */
        return false;

    const Endian order = in.byteOrder();

    if(!Serialization::readGUID(in,guid))
        return false;

    flags = in.get8();

    beaconSequence = in.get8();

    changeCount = in.get16(order);

    in.getBytes(serverAddress,sizeof(serverAddress));

    tcpPort = in.get16(order);

    std::string proto;

    if(!in.good() || !Serialization::readString(in,proto))
        return false;

    strncpy(protocol,
            proto.c_str(),
            sizeof(protocol)-1);

    protocol[sizeof(protocol)-1]='\0';

    return in.good();
}


/** @brief Little-endian, matching PVAUDP::buildBeacon(). */
bool PVABeacon::serialize(BufferWriter& out) const
{
    PVAHeader header = hdr;
    header.magic = 0xCA;
    header.version = 2;
    header.flags = 0x40;      /* server, application, little-endian */
    header.command = 0x00;

    uint8_t payload[64];
    BufferWriter body(payload, sizeof(payload));

    body.writeBytes(guid, sizeof(guid));
    body.writeU8(flags);
    body.writeU8(beaconSequence);
    pvawire::writeLE16(body, changeCount);
    body.writeBytes(serverAddress, sizeof(serverAddress));
    pvawire::writeLE16(body, tcpPort);
    pvawire::writeString(body, protocol);
    body.writeU8(0xFF);       /* serverStatus: null */

    if(!body.good())
        return false;

    const uint32_t size = static_cast<uint32_t>(body.position());
    const uint8_t fixed[4] = { header.magic, header.version, header.flags, header.command };

    out.writeBytes(fixed, sizeof(fixed));
    for(int i = 0; i < 4; ++i)
        out.writeU8(static_cast<uint8_t>(size >> (8 * i)));
    out.writeBytes(payload, size);

    return out.good();
}

bool PVABeacon::addressIsSender() const
{
    static const uint8_t mappedAny[16] = { 0,0,0,0, 0,0,0,0, 0,0,0xFF,0xFF, 0,0,0,0 };
    return memcmp(serverAddress, mappedAny, sizeof(mappedAny)) == 0;
}

/** @brief Dump the beacon (DEBUG). */
void PVABeacon::print() const
{
    PVA_LOG(LogLevel::INFO,"\n===== PVA Beacon =====\n");

    PVA_LOG(LogLevel::INFO,"Version      : %u\n",hdr.version);

    PVA_LOG(LogLevel::INFO,"Header flags : 0x%02X\n",hdr.flags);

    PVA_LOG(LogLevel::INFO,"Payload Size : %u\n",hdr.payloadSize);

    PVA_LOG(LogLevel::INFO,"GUID         : ");

    for(unsigned i=0;i<12;i++)
        PVA_LOG(LogLevel::INFO,"%02X",guid[i]);

    PVA_LOG(LogLevel::INFO,"\n");

    PVA_LOG(LogLevel::INFO,"Flags        : 0x%02X\n",flags);

    PVA_LOG(LogLevel::INFO,"Sequence     : %u\n",beaconSequence);

    PVA_LOG(LogLevel::INFO,"Change count : %u\n",changeCount);

    PVA_LOG(LogLevel::INFO,"TCP Port     : %u\n",tcpPort);

    PVA_LOG(LogLevel::INFO,"Protocol     : %s\n",protocol);

    PVA_LOG(LogLevel::INFO,"======================\n");
}
