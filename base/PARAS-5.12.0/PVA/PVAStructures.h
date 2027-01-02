/* SPDX-License-Identifier: LicenseRef-PARAS */
/*
 * PVAStructures.h
 *
 *  Created on: Aug 7, 2026
 *      Author: radhika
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
