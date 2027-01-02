// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file ArchiveRpcClient.cpp
 * @brief PARAS archive service client.
 *
 * See ArchiveRpcClient.h.
 */
#include "ArchiveRpcClient.h"

#include <chrono>
#include <mutex>
#include <thread>

namespace paras {
namespace archiver {

namespace {

/** @brief Monotonic time in seconds. */
double steadySeconds()
{
    using namespace std::chrono;
    return duration_cast<duration<double> >(steady_clock::now().time_since_epoch()).count();
}

} // namespace

/**
 * @brief A client of RPC service `service` over `context`; each call waits at
 *        most `timeoutSeconds`.
 */
ArchiveRpcClient::ArchiveRpcClient(client::Context& context, const std::string& service, double timeoutSeconds)
    : context_(context), service_(service), timeout_(timeoutSeconds), channel_()
{
}

bool ArchiveRpcClient::callJson(const std::string& function, const QueryArgs& args, std::string& json, std::string& error)
{
    const double deadline = steadySeconds() + timeout_;
    if(!channel_)
        channel_ = context_.channel("pva://" + service_);
    while(!channel_->connected() && steadySeconds() < deadline)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    if(!channel_->connected())
    {
        error = "archive service " + service_ + " not found (is paras-archive-service running? EPICS_PVA_ADDR_LIST?)";
        return false;
    }
    client::Structure request = client::Structure::create("epics:nt/NTURI:1.0");
    request.set("scheme", client::Value("pva")).set("path", client::Value(service_));
    request.set("query.function", client::Value(function));
    request.set("query.format", client::Value("json"));
    for(QueryArgs::const_iterator it = args.begin(); it != args.end(); ++it)
        if(it->first != "function" && it->first != "format")
            request.set("query." + it->first, client::Value(it->second));
    struct Reply { std::mutex m; bool done; client::Status status; client::Structure result; Reply() : done(false) {} };
    std::shared_ptr<Reply> reply = std::make_shared<Reply>();
    channel_->rpc(request, [reply](const client::Status& s, const client::Structure& r) {
        std::lock_guard<std::mutex> l(reply->m);
        reply->status = s;
        reply->result = r;
        reply->done = true;
    });
    while(steadySeconds() < deadline)
    {
        {
            std::lock_guard<std::mutex> l(reply->m);
            if(reply->done)
                break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::lock_guard<std::mutex> l(reply->m);
    if(!reply->done)
    {
        error = "archive service " + service_ + ": no reply within the timeout";
        return false;
    }
    if(!reply->status.ok)
    {
        error = reply->status.message;
        return false;
    }
    if(!reply->result.has("value"))
    {
        error = "archive service " + service_ + ": reply without value";
        return false;
    }
    json = reply->result.value("value").toString();
    return true;
}

bool ArchiveRpcClient::call(const std::string& function, const QueryArgs& args, QueryResult& result, std::string& error)
{
    std::string json;
    return callJson(function, args, json, error) && parseResultJson(json, result, error);
}

} // namespace archiver
} // namespace paras
