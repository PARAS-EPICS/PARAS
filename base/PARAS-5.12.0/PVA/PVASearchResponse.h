/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PVASEARCHRESPONSE_H
#define PVASEARCHRESPONSE_H

#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

#include "PVAStructures.h"
#include "BufferReader.h"
#include "BufferWriter.h"

class PVASearchResponse
{
public:

    /*
     * PVA message header
     */
    PVAHeader hdr;

    /*
     * Search response payload
     */

    uint8_t guid[12];

    int32_t searchSequenceID;

    /*
     * IPv6 address.
     * IPv4 is represented as IPv4-mapped IPv6.
     */
    uint8_t serverAddress[16];

    uint16_t serverPort;

    std::string protocol;

    /*
     * true  = IDs represent channels that were found
     * false = IDs represent channels that were not found
     */
    bool found;

    /*
     * IMPORTANT:
     * Count on wire is uint16, not PVA size.
     */
    std::vector<int32_t> searchInstanceIDs;


public:

    PVASearchResponse();

    bool deserialize(BufferReader& in);

    bool serialize(BufferWriter& out) const;

    void print() const;

    bool isProtocolSupported(const std::string& supported) const;

    void clear();
};

#endif
