/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVASearchRequest.h
 * @brief Decoding a SEARCH message: sequence id, flags (unicast or broadcast,
 *        "reply required"), the reply address and port, the protocols the
 *        client accepts ("tcp", "tls"), then the list of (search id, PV name).
 */
#ifndef PVASEARCHREQUEST_H
#define PVASEARCHREQUEST_H

#include <stdint.h>
#include <stddef.h>

#include <string>
#include <vector>

#include "PVAStructures.h"
#include "BufferReader.h"
#include "BufferWriter.h"

/**
 * @brief A SEARCH message: sequence id, flags, where to send the reply, the
 *        protocols the client accepts and the names it looks for.
 *
 * Servers decode it (deserialize()); PVAUDP::sendSearch() also encodes one as a
 * client would.
 */
class PVASearchRequest
{
public:

    /** @brief PVA message header */
    PVAHeader hdr;

    /*
     * Search Request fields
     */

    int32_t searchSequenceID;

    /** @brief bit 0 = replyRequired bit 7 = sentAsUnicast */
    uint8_t flags;

    uint8_t reserved[3];

    /**
     * @brief IPv6 response address.
     *
     * All zero:
     * use address from which request was received.
     */
    uint8_t responseAddress[16];

    uint16_t responsePort;

    /**
     * @brief Protocols supported by client.
     *
     * Example:
     *     "tcp"
     *     "tls"
     */
    std::vector<std::string> protocols;


    /**
     * @brief One name searched for, with the client's id for it (returned in
     *        the reply).
     */
    struct Channel
    {
        int32_t searchInstanceID;
        std::string channelName;
    };


    /**
     * @brief Channel list.
     *
     * Wire count is uint16.
     */
    std::vector<Channel> channels;


public:

    PVASearchRequest();

    /**
     * @brief Serialize complete PVA message:
     *
     * Header + payload
     */
    bool serialize(BufferWriter& out) const;

    /**
     * @brief Deserialize complete PVA message:
     *
     * Header + payload
     */
    bool deserialize(BufferReader& in);

    /** @brief Add protocol. */
    bool addProtocol(const std::string& protocol);

    void setResponsePort(uint16_t port);

    /** @brief Add channel. */
    bool addChannel(int32_t searchInstanceID,
                    const std::string& channelName);

    /** @brief Set IPv4 response address as IPv4-mapped IPv6. */
    void setIPv4ResponseAddress(
        const uint8_t addr[4]);

    /** @brief Clear response address. */
    void clearResponseAddress();

    /** @brief Print contents. */
    void print() const;
};

#endif
