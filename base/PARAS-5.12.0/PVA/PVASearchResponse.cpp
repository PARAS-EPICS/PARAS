// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file PVASearchResponse.cpp
 * @brief Encoding a SEARCH_RESPONSE: our GUID (a server identity), the sequence
 *        id, where to connect (address, port, protocol) and the search ids of
 *        the names we have.
 */
#include "PVASearchResponse.h"
#include "Serialization.h"
#include "PVALog.h"

#include <stdio.h>
#include <string.h>

/**
 * @brief An empty reply with its header set: magic 0xCA, version 2, flags 0xC0
 *        (from a server, big-endian) and command 0x04 SEARCH_RESPONSE.
 */
PVASearchResponse::PVASearchResponse()
{
    clear();

    hdr.magic = 0xCA;
    hdr.version = 2;
    hdr.flags = 0xC0;
    hdr.command = 0x04;
    hdr.payloadSize = 0;
}

/** @brief Empty every field: no GUID, address, port, protocol or ids. */
void PVASearchResponse::clear()
{
    memset(guid, 0, sizeof(guid));
    memset(serverAddress, 0, sizeof(serverAddress));

    searchSequenceID = 0;
    serverPort = 0;

    protocol.clear();

    found = false;

    searchInstanceIDs.clear();
}


/**
 * @brief Decode a SEARCH_RESPONSE: GUID, sequence id, server address and port,
 *        protocol, found flag, and the search ids answered.
 */
bool PVASearchResponse::deserialize(BufferReader& in)
{

	if(!Serialization::read(in,hdr))
	        return false;
	/*
     * GUID
     */
    if(!Serialization::readGUID(in, guid))
        return false;

    /*
     * Search sequence ID
     */
    if(!Serialization::read(in,
                            searchSequenceID))
        return false;


    /*
     * Server address
     */
    if(!Serialization::readBytes(in,
                                 serverAddress,
                                 16))
        return false;


    /*
     * Server TCP port
     */
    if(!Serialization::read(in,
                            serverPort))
        return false;


    /*
     * Protocol
     *
     * Example:
     *     "tcp"
     */
    if(!Serialization::readString(in,
                                  protocol))
        return false;


    /*
     * Found
     *
     * boolean is encoded as one byte.
     */
    uint8_t foundByte;

    if(!Serialization::read(in,
                            foundByte))
        return false;

    if(foundByte != 0 && foundByte != 1)
        return false;

    found = (foundByte != 0);


    /*
     * Number of search instance IDs.
     *
     * IMPORTANT:
     *
     * This is ALWAYS uint16.
     * It is NOT PVA size encoding.
     */
    uint16_t count;

    if(!Serialization::read(in,
                            count))
        return false;



    /*
     * Prevent excessive allocation from malformed UDP packet.
     *
     * A reasonable implementation limit can be imposed here.
     */
    if(count > 65535)
        return false;


    searchInstanceIDs.clear();

    searchInstanceIDs.reserve(count);


    /*
     * Read IDs
     */
    for(uint16_t i = 0; i < count; ++i)
    {
        uint32_t id;

        if(!Serialization::read(in,
                                id))
            return false;

        searchInstanceIDs.push_back(id);
    }


    return in.good();
}

/**
 * @brief Encode a SEARCH_RESPONSE (the payload first, then the header with its
 *        size).
 */
bool PVASearchResponse::serialize(BufferWriter& out) const
{
    /*
     * Build payload first.
     */
    uint8_t payload[65535];

    BufferWriter payloadWriter(payload,
                               sizeof(payload));


    /*
     * GUID
     */
    if(!Serialization::writeGUID(payloadWriter,
                                 guid))
        return false;


    /*
     * Search sequence ID
     */
    if(!Serialization::write(payloadWriter,
                             searchSequenceID))
        return false;


    /*
     * Server address
     */
    if(!Serialization::writeBytes(payloadWriter,
                                  serverAddress,
                                  16))
        return false;


    /*
     * Server port
     */
    if(!Serialization::write(payloadWriter,
                             serverPort))
        return false;


    /*
     * Protocol
     */
    if(!Serialization::writeString(payloadWriter,
                                   protocol))
        return false;


    /*
     * Found
     */
    uint8_t foundByte = found ? 1 : 0;

    if(!Serialization::write(payloadWriter,
                             foundByte))
        return false;


    /*
     * Search instance ID count.
     *
     * ALWAYS uint16.
     */
    if(searchInstanceIDs.size() > 65535)
        return false;

    uint16_t count =
        static_cast<uint16_t>(
            searchInstanceIDs.size());

    if(!Serialization::write(payloadWriter,
                             count))
        return false;


    /*
     * IDs
     */
    for(size_t i = 0;
        i < searchInstanceIDs.size();
        ++i)
    {
        if(!Serialization::write(
                payloadWriter,
                searchInstanceIDs[i]))
            return false;
    }


    if(!payloadWriter.good())
        return false;


    /*
     * Payload size is NOT including alignment padding.
     */
    size_t payloadSize =
        payloadWriter.position();


    /*
     * Build PVA header.
     */
    PVAHeader header = hdr;

    header.magic = 0xCA;
    header.version = 2;

    /*
     * Server -> Client
     * Application
     * Little endian
     */
    header.flags = 0xC0;

    header.command = 0x04;

    header.payloadSize =
        static_cast<uint32_t>(payloadSize);


    /*
     * Header
     */
    if(!Serialization::write(out,
                             header))
        return false;


    /*
     * Payload
     */
    if(!out.writeBytes(payload,
                       payloadSize))
        return false;


    /*
     * PVA messages are 64-bit aligned.
     *
     * PayloadSize itself remains the
     * non-aligned payload size.
     */
    size_t total =
        8 + payloadSize;

    size_t padding =
        (8 - (total & 7)) & 7;

    if(padding)
    {
        uint8_t zeros[8] = {0};

        if(!out.writeBytes(zeros,
                           padding))
            return false;
    }


    return out.good();
}

/**
 * @brief True when this reply offers the protocol `supported` ("tcp" or "tls").
 */
bool PVASearchResponse::isProtocolSupported(
        const std::string& supported) const
{
    return protocol == supported;
}

/** @brief Dump the response (DEBUG). */
void PVASearchResponse::print() const
{
    PVA_LOG(LogLevel::DEBUG,"\n");
    PVA_LOG(LogLevel::DEBUG,"===== PVA Search Response =====\n");

    PVA_LOG(LogLevel::DEBUG,"GUID           : ");

    for(size_t i = 0; i < sizeof(guid); ++i)
        PVA_LOG(LogLevel::DEBUG,"%02X", guid[i]);

    PVA_LOG(LogLevel::DEBUG,"\n");

    PVA_LOG(LogLevel::DEBUG,"Sequence       : %d\n",
           searchSequenceID);

    PVA_LOG(LogLevel::DEBUG,"Server Address : ");

    for(size_t i = 0; i < sizeof(serverAddress); ++i)
    {
        PVA_LOG(LogLevel::DEBUG,"%02X", serverAddress[i]);

        if(i != sizeof(serverAddress) - 1)
            PVA_LOG(LogLevel::DEBUG,":");
    }

    PVA_LOG(LogLevel::DEBUG,"\n");

    PVA_LOG(LogLevel::DEBUG,"Server Port    : %u\n",
           serverPort);

    PVA_LOG(LogLevel::DEBUG,"Protocol       : %s\n",
           protocol.c_str());

    PVA_LOG(LogLevel::DEBUG,"Found          : %s\n",
           found ? "true" : "false");

    PVA_LOG(LogLevel::DEBUG,"Instance IDs   : %zu\n",
           searchInstanceIDs.size());

    for(size_t i = 0; i < searchInstanceIDs.size(); ++i)
    {
        PVA_LOG(LogLevel::DEBUG,"  [%zu]          : %d\n",
               i,
               searchInstanceIDs[i]);
    }

    PVA_LOG(LogLevel::DEBUG,"===============================\n");
}


