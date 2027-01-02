/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVASearchResponse.h
 * @brief Encoding a SEARCH_RESPONSE: our GUID (a server identity), the sequence
 *        id, where to connect (address, port, protocol) and the search ids of
 *        the names we have.
 */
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

    /** @brief PVA message header */
    PVAHeader hdr;

    /*
     * Search response payload
     */

    uint8_t guid[12];

    int32_t searchSequenceID;

    /**
     * @brief IPv6 address.
     *
     * IPv4 is represented as IPv4-mapped IPv6.
     */
    uint8_t serverAddress[16];

    uint16_t serverPort;

    std::string protocol;

    /**
     * @brief true  = IDs represent channels that were found
     * false = IDs represent channels that were not found
     */
    bool found;

    /** @brief IMPORTANT: Count on wire is uint16, not PVA size. */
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
