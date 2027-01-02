/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PVA_RPC_H
#define PVA_RPC_H

/**
 * @file PVARpc.h
 * @brief RPC services served over PVA (the target of `pvcall`).
 *
 * A service is registered under a channel name. Clients find it with a
 * normal SEARCH, create a channel to it and send RPC requests. `pvcall NAME
 * a=1 b=2` sends an NTURI structure whose `query` holds the arguments as
 * strings; `rpcArgument()` reads an argument from either `query.\<name>` or a
 * top-level `\<name>`.
 *
 * The channel name "server" is reserved for the built-in server-information
 * service used by `pvlist \<server>` (operations "channels" and "info").
 */

#include <string>
#include <vector>

#include "PVValue.h"
#include "TypeDef.h"

/**
 * @brief An RPC service: code that answers pvcall requests on a channel name
 *        (pvAccess RPC, command 0x14).
 *
 * Registered with RpcServiceRegistry::registerService(); the arguments and the
 * result are structures.
 */
class IRpcService
{
public:
    /** @brief Services are deleted by their owner, through this class too. */
    virtual ~IRpcService() {}

    /**
     * @brief Handle one request.
     *
     * On success fill `resultType` (with offsets assigned) and `result` and
     * return true. On failure set `error`, which is returned to the client as
     * an error status, and return false. Called on the client connection's
     * task; must not block for long.
     */
    virtual bool call(const PVValue& arguments,
                      TypeDef& resultType,
                      PVValue& result,
                      std::string& error) = 0;
};

/**
 * @brief The RPC services by channel name, kept in PARASRegistry (table
 *        "rpc-service").
 *
 * The name "server" is reserved for the built-in server channel.
 */
class RpcServiceRegistry
{
public:
    /**
     * @brief Non-owning; the service must outlive the IOC.
     *
     * Returns false for an empty or reserved name, a null service or a
     * duplicate. Startup only.
     */
    static bool registerService(const std::string& channelName, IRpcService* service);
    static bool unregisterService(const std::string& channelName);
    static IRpcService* find(const std::string& channelName);
    static std::vector<std::string> names();
};

/** @brief Reserved channel of the built-in server-information service. */
extern const char* const PVA_SERVER_CHANNEL;

/** @brief Argument `name` as text, from `query.\<name>` or `\<name>`. */
bool rpcArgument(const PVValue& arguments, const std::string& name, std::string& value);

/** @brief Result helpers. */
void rpcResultDouble(double value, TypeDef& type, PVValue& result);        ///< NTScalar double
void rpcResultString(const std::string& value, TypeDef& type, PVValue& result);  ///< NTScalar string
void rpcResultStringArray(const std::vector<std::string>& value, TypeDef& type, PVValue& result);  ///< NTScalarArray string

#endif
