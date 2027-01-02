// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVASearchRequest.cpp
 * @brief Decoding a SEARCH message: sequence id, flags (unicast or broadcast,
 *        "reply required"), the reply address and port, the protocols the
 *        client accepts ("tcp", "tls"), then the list of (search id, PV name).
 */
#include "PVASearchRequest.h"
#include "Serialization.h"
#include "PVALog.h"

#include <stdio.h>
#include <string.h>

/** @brief An empty SEARCH: header 0xCA version 2, client to server. */
PVASearchRequest::PVASearchRequest()
{
    memset(&hdr, 0, sizeof(hdr));

    hdr.magic = 0xCA;
    hdr.version = 2;

    /*
     * Application message
     * Client -> Server
     * Little endian
     */
    hdr.flags = 0x80;

    hdr.command = 0x03;

    hdr.payloadSize = 0;

    searchSequenceID = 0;

    /*
     * replyRequired = 1
     * sentAsUnicast = 0
     */
    flags = 0x01;

    memset(reserved, 0, sizeof(reserved));

    clearResponseAddress();

    responsePort = 0;
}

/** @brief Add a protocol the client accepts ("tcp", "tls"). */
bool PVASearchRequest::addProtocol(
        const std::string& protocol)
{
    /*
     * Current protocols are normally:
     *
     * tcp
     * tls
     */

    if(protocol.empty())
        return false;

    if(protocol.size() > 500)
        return false;

    protocols.push_back(protocol);

    return true;
}

/**
 * @brief Set the UDP port the server should reply to (sendSearch() gives its
 *        own local port).
 */
void PVASearchRequest::setResponsePort(uint16_t port)
{
    responsePort = port;
    PVA_LOG(LogLevel::DEBUG,"set response port %d\n",responsePort);
}

/** @brief Add a name to look for, with the client's search id for it. */
bool PVASearchRequest::addChannel(
        int32_t searchInstanceID,
        const std::string& channelName)
{
    /*
     * Channel name must not be empty.
     */
    if(channelName.empty())
        return false;

    /*
     * Maximum channel name length = 500.
     */
    if(channelName.size() > 500)
        return false;

    /*
     * Channel count is uint16 on wire.
     */
    if(channels.size() >= 65535)
        return false;

    Channel channel;

    channel.searchInstanceID = searchInstanceID;

    channel.channelName = channelName;

    channels.push_back(channel);

    return true;
}

/**
 * @brief Where the reply goes: an IPv4 address, stored IPv4-mapped (16 bytes).
 */
void PVASearchRequest::setIPv4ResponseAddress(
        const uint8_t addr[4])
{
    memset(responseAddress, 0, 16);

    /*
     * IPv4-mapped IPv6:
     *
     * ::ffff:a.b.c.d
     */

    responseAddress[10] = 0xFF;
    responseAddress[11] = 0xFF;

    responseAddress[12] = addr[0];
    responseAddress[13] = addr[1];
    responseAddress[14] = addr[2];
    responseAddress[15] = addr[3];
}

void PVASearchRequest::clearResponseAddress()
{
    memset(responseAddress, 0, 16);
}

/** @brief Encode as a SEARCH payload (PVASearchRequest.h shows the layout). */
bool PVASearchRequest::serialize(
        BufferWriter& out) const
{
    /*
     * Build payload separately so that
     * hdr.payloadSize can be calculated.
     */

    uint8_t payload[65535];

    BufferWriter payloadWriter(
        payload,
        sizeof(payload));


    /*
     * --------------------------------
     * searchSequenceID
     * --------------------------------
     */

    if(!Serialization::write(
            payloadWriter,
            searchSequenceID))
        return false;


    /*
     * --------------------------------
     * Search flags
     * --------------------------------
     */

    if(!Serialization::write(
            payloadWriter,
            flags))
        return false;


    /*
     * --------------------------------
     * Reserved[3]
     * --------------------------------
     */

    if(!Serialization::writeBytes(
            payloadWriter,
            reserved,
            3))
        return false;


    /*
     * --------------------------------
     * responseAddress[16]
     * --------------------------------
     */

    if(!Serialization::writeBytes(
            payloadWriter,
            responseAddress,
            16))
        return false;


    /*
     * --------------------------------
     * responsePort
     * --------------------------------
     */

    if(!Serialization::write(
            payloadWriter,
            responsePort))
        return false;
PVA_LOG(LogLevel::DEBUG,"response port %d",responsePort);

    /*
     * --------------------------------
     * protocols[]
     *
     * IMPORTANT:
     *
     * Protocol count uses normal
     * PVA size encoding.
     * --------------------------------
     */

if(protocols.size() > 255)
    return false;

payloadWriter.put8(
    static_cast<uint8_t>(protocols.size()));

    for(size_t i = 0;
        i < protocols.size();
        ++i)
    {
        if(!Serialization::writeString(
                payloadWriter,
                protocols[i]))
            return false;
    }


    /*
     * --------------------------------
     * channels[] count
     *
     * IMPORTANT:
     *
     * ALWAYS uint16.
     * NOT PVA size.
     * --------------------------------
     */

    if(channels.size() > 65535)
        return false;

    uint16_t channelCount =
        static_cast<uint16_t>(
            channels.size());

    if(!Serialization::write(
            payloadWriter,
            channelCount))
        return false;


    /*
     * --------------------------------
     * channels[]
     * --------------------------------
     */

    for(size_t i = 0;
        i < channels.size();
        ++i)
    {
        if(!Serialization::write(
                payloadWriter,
                channels[i].searchInstanceID))
            return false;

        if(!Serialization::writeString(
                payloadWriter,
                channels[i].channelName))
            return false;
    }


    if(!payloadWriter.good())
        return false;


    /*
     * --------------------------------
     * Payload size
     * --------------------------------
     */

    size_t payloadSize =
        payloadWriter.position();


    /*
     * --------------------------------
     * Header
     * --------------------------------
     */

    PVAHeader header = hdr;

    /*
     * IMPORTANT:
     *
     * payloadSize is the actual,
     * non-aligned payload size.
     */
    header.payloadSize =
        static_cast<uint32_t>(
            payloadSize);

    PVA_LOG(LogLevel::DEBUG,"DEBUG Search Header: "
           "magic=%02X version=%02X flags=%02X command=%02X payload=%u\n",
           header.magic,
           header.version,
           header.flags,
           header.command,
           header.payloadSize);

    /*
     * --------------------------------
     * Write header
     * --------------------------------
     */

    if(!Serialization::write(
            out,
            header))
        return false;






    /*
     * --------------------------------
     * Write payload
     * --------------------------------
     */

    if(!out.writeBytes(
            payload,
            payloadSize))
        return false;


    /*
     * --------------------------------
     * 64-bit alignment
     * --------------------------------
     */

    size_t total =
        8 + payloadSize;

    size_t padding =
        (8 - (total & 7)) & 7;

    if(padding)
    {
        uint8_t zeros[8] = {0};

        if(!out.writeBytes(
                zeros,
                padding))
            return false;
    }


    return out.good();
}

/**
 * @brief Decode a SEARCH payload, checking every count and length against the
 *        bytes received.
 */
bool PVASearchRequest::deserialize(
        BufferReader& in)
{


    /*
     * Header
     */
    if(!Serialization::read(in, hdr))
        return false;

    PVA_LOG(
        LogLevel::DEBUG,
        "HEADER: magic=0x%02X version=0x%02X flags=0x%02X command=0x%02X payload=%u",
        hdr.magic,
        hdr.version,
        hdr.flags,
        hdr.command,
        hdr.payloadSize);

    /*
     * Validate header
     */
    if(hdr.magic != 0xCA)
        return false;

    if(hdr.command != 0x03)
        return false;

    /*
     * Determine byte order from received header
     */
    Endian endian =
        Serialization::getEndian(hdr.flags);

    PVA_LOG(
        LogLevel::DEBUG,
        "Search endian: %s",
        endian == Endian::Little ? "little" : "big");

    /*
     * Search sequence
     */
    uint32_t sequence = 0;

    if(!Serialization::read(
            in,
            sequence,
            endian))
        return false;

    searchSequenceID =
        static_cast<int32_t>(sequence);

    PVA_LOG(
        LogLevel::DEBUG,
        "Search sequence id : %d",
        searchSequenceID);
    /*
     * Search flags
     */
    if(!Serialization::read(
            in,
            flags))
        return false;
    PVA_LOG(
         LogLevel::DEBUG,
         "flags : %x",
         flags);


    /*
     * Reserved
     */
    if(!Serialization::readBytes(
            in,
            reserved,
            3))
        return false;


    /*
     * Response address
     */
    if(!Serialization::readBytes(
            in,
            responseAddress,
            16))
        return false;
    PVA_LOG(
           LogLevel::DEBUG,
           "read response address");

    /*
     * Response port
     */
    // response port
    if(!Serialization::read(in, responsePort, endian))
        return false;

    PVA_LOG(
             LogLevel::DEBUG,
             "read response port %d",responsePort);
    /*
     * --------------------------------
     * Protocol array
     * --------------------------------
     */

    uint8_t protocolCount;

    if(!in.readU8(protocolCount))
    {  PVA_LOG(
            LogLevel::DEBUG,
            "read protocol count false");

    	return false;
    }

    protocols.clear();

    for(uint32_t i = 0;
        i < protocolCount;
        ++i)
    {
        std::string protocol;

        if(!Serialization::readString(
                in,
                protocol))
        {  PVA_LOG(
                LogLevel::DEBUG,
                "read String returning false");

        	return false;
        }

        protocols.push_back(protocol);
    }


    /*
     * --------------------------------
     * Channel array
     * --------------------------------
     */

    uint16_t channelCount;

    if(!Serialization::read(in, channelCount, endian))
        return false;



    channels.clear();

    channels.reserve(channelCount);

    PVA_LOG(
                    LogLevel::DEBUG,
                    "starting for loop of channelcount %d", channelCount);

    for(uint16_t i = 0;
        i < channelCount;
        ++i)
    {
        Channel channel;

        
        // search instance ID
        uint32_t instanceID = 0;

        if(!Serialization::read(in, instanceID, endian))
            return false;

        channel.searchInstanceID =
            static_cast<int32_t>(instanceID);

        if(!Serialization::readString(
                in,
                channel.channelName))
        {
        	PVA_LOG(
                    LogLevel::ERROR, "read returned false channel.channelName %s\n", channel.channelName.c_str());
        	return false;
        }

        if(channel.channelName.empty())
        { PVA_LOG(
                    LogLevel::ERROR,"read returned false channel.channelName is empty");

        	return false;}

        if(channel.channelName.size() > 500)
            return false;

        channels.push_back(channel);
    }
  print();

    return in.good();
}

/** @brief Dump the request (DEBUG). */
void PVASearchRequest::print() const
{
    PVA_LOG(LogLevel::DEBUG,"\n");
    PVA_LOG(LogLevel::DEBUG,"===== PVA Search Request =====\n");

    PVA_LOG(LogLevel::DEBUG,"Sequence       : %d\n",
           searchSequenceID);

    PVA_LOG(LogLevel::DEBUG,"Flags          : 0x%02X\n",
           flags);

    PVA_LOG(LogLevel::DEBUG,"Reply Required : %s\n",
           (flags & 0x01) ? "yes" : "no");

    PVA_LOG(LogLevel::DEBUG,"Unicast        : %s\n",
           (flags & 0x80) ? "yes" : "no");

    PVA_LOG(LogLevel::DEBUG,"Response Port  : %u\n",
           responsePort);

    PVA_LOG(LogLevel::DEBUG,"Protocols      : %zu\n",
           protocols.size());

    for(size_t i = 0;
        i < protocols.size();
        ++i)
    {
        PVA_LOG(LogLevel::DEBUG,"  [%zu]          : %s\n",
               i,
               protocols[i].c_str());
    }

    PVA_LOG(LogLevel::DEBUG,"Channels       : %zu\n",
           channels.size());

    for(size_t i = 0;
        i < channels.size();
        ++i)
    {
        PVA_LOG(LogLevel::DEBUG,"  [%zu] ID        : %d\n",
               i,
               channels[i].searchInstanceID);

        PVA_LOG(LogLevel::DEBUG,"      Name       : %s\n",
               channels[i].channelName.c_str());
    }

    PVA_LOG(LogLevel::DEBUG,"===============================\n");
}
