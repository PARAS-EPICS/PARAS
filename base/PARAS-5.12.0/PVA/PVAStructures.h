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

struct PVAHeader
{
    uint8_t  magic;
    uint8_t  version;
    uint8_t  flags;
    uint8_t  command;
    uint32_t payloadSize;
};

enum class Endian
{
    Big,
    Little
};






struct PVACreateChannel
{
    PVAHeader hdr;
    uint32_t cid;
    uint32_t sid;
    char channelName[64];
};





#endif /* PVASTRUCTURES_H_ */
