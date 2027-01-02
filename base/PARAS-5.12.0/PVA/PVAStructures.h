/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVAStructures.h
 * @brief Small pvAccess wire structures shared by the PVA code: the message
 *        header and the byte-order enum.
 * @date Aug 7, 2026
 * @author radhika
 */

#ifndef PVASTRUCTURES_H_
#define PVASTRUCTURES_H_


#include <stdint.h>

/**
 * @brief The 8-byte header of every pvAccess message: magic 0xCA, protocol
 *        version, flags (bit 7 big-endian, bit 6 from server, bit 0 control
 *        message), command code and payload size in bytes.
 */
struct PVAHeader
{
    uint8_t  magic;
    uint8_t  version;
    uint8_t  flags;
    uint8_t  command;
    uint32_t payloadSize;
};

/** @brief Byte order of a pvAccess message, from bit 7 of the header flags. */
enum class Endian
{
    Big,
    Little
};






/**
 * @brief A CREATE_CHANNEL request as the old PVAParser decoded it (only used by
 *        that unused decoder).
 */
struct PVACreateChannel
{
    PVAHeader hdr;
    uint32_t cid;
    uint32_t sid;
    char channelName[64];
};





#endif /* PVASTRUCTURES_H_ */
