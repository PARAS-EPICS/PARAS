/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVABeacon.h
 * @brief True for an all-zero IPv4-mapped address: use the datagram source.
 * @date Aug 7, 2026
 * @author radhika
 */

#ifndef PVABEACON_H_
#define PVABEACON_H_

#include <stdint.h>

#include "PVAStructures.h"
#include "BufferReader.h"
#include "BufferWriter.h"

class PVABeacon
{
public:

    PVABeacon();

    /* Serialization */

    bool deserialize(BufferReader& in);

    bool serialize(BufferWriter& out) const;

    /* Utility */

    void print() const;

    /**
     * @brief True for an all-zero IPv4-mapped address: use the datagram source.
     */
    bool addressIsSender() const;

    /* Data */

    PVAHeader hdr;

    /**
     * @brief Beacon payload (pvAccess protocol, command 0x00), in wire order.
     *
     * Multi-byte fields use the byte order given by the header flags (PARAS
     * sends little-endian; see PVAUDP::buildBeacon()).
     */
    uint8_t guid[12];

    uint8_t flags;

    uint8_t beaconSequence;    /* increments with every beacon */

    uint16_t changeCount;      /* bumped when the server's channel set changes */

    uint8_t serverAddress[16]; /* IPv6 or IPv4-mapped; ::ffff:0.0.0.0 = sender */

    uint16_t tcpPort;

    char protocol[16];         /* "tcp"; truncated if longer */
};




#endif /* PVABEACON_H_ */
