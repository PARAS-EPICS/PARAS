/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PVASEARCHREQUEST_H
#define PVASEARCHREQUEST_H

#include <stdint.h>
#include <stddef.h>

#include <string>
#include <vector>

#include "PVAStructures.h"
#include "BufferReader.h"
#include "BufferWriter.h"

class PVASearchRequest
{
public:

    /*
     * PVA message header
     */
    PVAHeader hdr;

    /*
     * Search Request fields
     */

    int32_t searchSequenceID;

    /*
     * bit 0 = replyRequired
     * bit 7 = sentAsUnicast
     */
    uint8_t flags;

    uint8_t reserved[3];

    /*
     * IPv6 response address.
     *
     * All zero:
     * use address from which request was received.
     */
    uint8_t responseAddress[16];

    uint16_t responsePort;

    /*
     * Protocols supported by client.
     *
     * Example:
     *     "tcp"
     *     "tls"
     */
    std::vector<std::string> protocols;


    struct Channel
    {
        int32_t searchInstanceID;
        std::string channelName;
    };


    /*
     * Channel list.
     *
     * Wire count is uint16.
     */
    std::vector<Channel> channels;


public:

    PVASearchRequest();

    /*
     * Serialize complete PVA message:
     *
     * Header + payload
     */
    bool serialize(BufferWriter& out) const;

    /*
     * Deserialize complete PVA message:
     *
     * Header + payload
     */
    bool deserialize(BufferReader& in);

    /*
     * Add protocol.
     */
    bool addProtocol(const std::string& protocol);

    void setResponsePort(uint16_t port);

    /*
     * Add channel.
     */
    bool addChannel(int32_t searchInstanceID,
                    const std::string& channelName);

    /*
     * Set IPv4 response address as
     * IPv4-mapped IPv6.
     */
    void setIPv4ResponseAddress(
        const uint8_t addr[4]);

    /*
     * Clear response address.
     */
    void clearResponseAddress();

    /*
     * Print contents.
     */
    void print() const;
};

#endif
