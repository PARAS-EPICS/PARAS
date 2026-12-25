/* SPDX-License-Identifier: LicenseRef-PARAS */
/*
 * PVAParser.h
 *
 *  Created on: Aug 7, 2026
 *      Author: radhika
 */

#ifndef PVAPARSER_H_
#define PVAPARSER_H_



#include <stdint.h>
#include <stddef.h>

#include "PVAStructures.h"
#include "PVABeacon.h"
#include "PVASearchRequest.h"
#include "PVASearchResponse.h"
class PVAParser
{
public:

    bool parseHeader(const uint8_t* pkt,
                     size_t len,
                     PVAHeader& hdr);

    bool parseBeacon(const uint8_t* pkt,
                     size_t len,
                     PVABeacon& beacon);

    bool parseSearchRequest(const uint8_t* pkt,
                            size_t len,
                            PVASearchRequest& req);

    bool parseSearchResponse(const uint8_t* pkt,
                             size_t len,
                             PVASearchResponse& resp);

    bool parseCreateChannel(const uint8_t* pkt,
                            size_t len,
                            PVACreateChannel& chan);

    void print(PVABeacon& b) const;

};





#endif /* PVAPARSER_H_ */
