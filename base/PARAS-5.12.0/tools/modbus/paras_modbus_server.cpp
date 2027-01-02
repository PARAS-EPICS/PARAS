// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file paras_modbus_server.cpp
 * @brief paras-modbus-server: a Modbus TCP server (device simulator) for
 *        testing PARAS Modbus device support and for bench work without the
 *        real device.
 *
 *   paras-modbus-server [--port N] [--bind ADDR] [--size N] [--unit N]
 *                       [--set TABLE:ADDR=VALUE[:TYPE[:ORDER]]] ...
 *                       [--ramp TABLE:ADDR[:PERIOD_MS]] ... [--quiet]
 *
 *   --port   TCP port (default 5020; 502 needs root or CAP_NET_BIND_SERVICE)
 *   --bind   listen address (default 0.0.0.0)
 *   --size   entries per table (default 10000)
 *   --unit   answer only this unit id (others get exception 11, "gateway
 *            target failed to respond"); default: answer every unit
 *   --set    initial value, e.g. --set HR:100=1234, --set COIL:3=1,
 *            --set IR:0=3.25:FLOAT32:CDAB
 *   --ramp   add 1 to a register (or toggle a bit) every period
 *            (default 1000 ms), e.g. --ramp IR:10:200
 *
 * Commands on standard input (one per line), for scripted tests:
 *   set TABLE ADDR VALUE [TYPE [ORDER]]   get TABLE ADDR [TYPE [ORDER]]
 *   mute on|off   (stop/resume answering: clients see timeouts)
 *   drop          (close every client connection)
 *   stats         quit
 *
 * Function codes 1, 2, 3, 4, 5, 6, 15, 16 (DeviceSupport/ModbusProtocol.cpp).
 */

#include "ModbusProtocol.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using namespace paras::modbus;

namespace {

std::mutex g_lock;                  ///< model, clients, counters
DataModel* g_model = 0;
std::set<int> g_clients;
std::atomic<bool> g_mute(false);
std::atomic<bool> g_stop(false);
int g_unit = -1;
bool g_quiet = false;
unsigned long g_requests = 0, g_exceptions = 0, g_connections = 0;

/**
 * @brief A table name (HR, IR, COIL, DI, as in links).
 *
 * @return false for another name
 */
bool parseTable(const std::string& t, Table& table)
{
    std::string u;
    for(std::size_t i = 0; i < t.size(); ++i)
        u += static_cast<char>(std::toupper(static_cast<unsigned char>(t[i])));
    if(u == "HR") table = HoldingRegisters;
    else if(u == "IR") table = InputRegisters;
    else if(u == "COIL" || u == "CO") table = Coils;
    else if(u == "DI") table = DiscreteInputs;
    else return false;
    return true;
}

/** @brief Reuse the link parser for TYPE and ORDER. */
bool parseTypeOrder(const std::string& type, const std::string& order, DataType& t, WordOrder& o)
{
    Link l;
    std::string error;
    std::string text = "@x table=HR addr=0";
    if(!type.empty()) text += " type=" + type;
    if(!order.empty()) text += " order=" + order;
    if(!parseLink(text, false, l, error))
        return false;
    t = l.type;
    o = l.order;
    return true;
}

/** @brief Caller holds g_lock. */
bool setValue(Table table, unsigned address, double value, DataType type, WordOrder order,
              std::string& error)
{
    DataModel& m = *g_model;
    if(isBitTable(table))
    {
        std::vector<bool>& v = table == Coils ? m.coils : m.discreteInputs;
        if(address >= v.size()) { error = "address out of range"; return false; }
        v[address] = value != 0.0;
        return true;
    }
    std::vector<uint16_t>& v = table == HoldingRegisters ? m.holdingRegisters : m.inputRegisters;
    const int n = registersFor(type);
    if(address + n > v.size()) { error = "address out of range"; return false; }
    uint16_t regs[4];
    if(!encodeNumber(value, type, order, regs)) { error = "value does not fit the type"; return false; }
    for(int i = 0; i < n; ++i)
        v[address + i] = regs[i];
    return true;
}

/** @brief A value of the server's data model, decoded as the given type. */
bool getValue(Table table, unsigned address, DataType type, WordOrder order, double& value)
{
    DataModel& m = *g_model;
    if(isBitTable(table))
    {
        const std::vector<bool>& v = table == Coils ? m.coils : m.discreteInputs;
        if(address >= v.size()) return false;
        value = v[address] ? 1 : 0;
        return true;
    }
    const std::vector<uint16_t>& v = table == HoldingRegisters ? m.holdingRegisters : m.inputRegisters;
    const int n = registersFor(type);
    if(address + n > v.size()) return false;
    value = decodeNumber(&v[address], type, order);
    return true;
}

/**
 * @brief Receive exactly `size` bytes.
 *
 * @return false when the client closed or an error occurred
 */
bool readExactly(int fd, uint8_t* data, std::size_t size)
{
    std::size_t got = 0;
    while(got < size)
    {
        const ssize_t n = ::recv(fd, data + got, size - got, 0);
        if(n <= 0)
            return false;
        got += static_cast<std::size_t>(n);
    }
    return true;
}

/**
 * @brief One client connection: answer each request from the data model.
 *
 * While muted (mute on), requests are swallowed and the client times out.
 */
void serveClient(int fd, std::string peer)
{
    for(;;)
    {
        Frame request(kMbapSize);
        if(!readExactly(fd, request.data(), kMbapSize))
            break;
        Mbap h;
        if(!parseMbap(request.data(), h))
            break;
        request.resize(6u + h.length);
        if(!readExactly(fd, request.data() + kMbapSize, request.size() - kMbapSize))
            break;
        if(g_mute)
            continue;                         // swallow: the client times out
        Frame response;
        {
            std::lock_guard<std::mutex> l(g_lock);
            ++g_requests;
            if(g_unit >= 0 && h.unit != g_unit)
            {
                response = request;
                response.resize(kMbapSize + 2);
                response[4] = 0;
                response[5] = 3;
                response[7] = static_cast<uint8_t>(request[7] | 0x80);
                response[8] = GatewayTargetFailedToRespond;
            }
            else
                response = serve(request, *g_model);
            if(response.size() == kMbapSize + 2 && (response[7] & 0x80))
                ++g_exceptions;
        }
        if(response.empty())
            break;
        if(::send(fd, response.data(), response.size(), MSG_NOSIGNAL) != static_cast<ssize_t>(response.size()))
            break;
    }
    {
        std::lock_guard<std::mutex> l(g_lock);
        g_clients.erase(fd);
    }
    ::close(fd);
    if(!g_quiet)
        std::printf("client %s disconnected\n", peer.c_str()), std::fflush(stdout);
}

/** @brief A --ramp entry: which register (or bit) to change, and how often. */
struct Ramp { Table table; unsigned address; int periodMs; };

/**
 * @brief --ramp: add 1 to a register (or toggle a bit) every period, so inputs
 *        change over time.
 */
void rampLoop(std::vector<Ramp> ramps)
{
    std::vector<std::chrono::steady_clock::time_point> next(ramps.size(), std::chrono::steady_clock::now());
    while(!g_stop)
    {
        const auto now = std::chrono::steady_clock::now();
        for(std::size_t i = 0; i < ramps.size(); ++i)
        {
            if(now < next[i])
                continue;
            next[i] = now + std::chrono::milliseconds(ramps[i].periodMs);
            std::lock_guard<std::mutex> l(g_lock);
            DataModel& m = *g_model;
            const Ramp& r = ramps[i];
            if(r.table == Coils) m.coils[r.address] = !m.coils[r.address];
            else if(r.table == DiscreteInputs) m.discreteInputs[r.address] = !m.discreteInputs[r.address];
            else if(r.table == HoldingRegisters) ++m.holdingRegisters[r.address];
            else ++m.inputRegisters[r.address];
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

/**
 * @brief Commands on standard input, for scripted tests: set, get, mute on|off,
 *        drop (close every client), stats, quit.
 */
void commandLoop()
{
    std::string line;
    while(!g_stop && std::getline(std::cin, line))
    {
        std::istringstream in(line);
        std::string cmd;
        if(!(in >> cmd))
            continue;
        if(cmd == "quit" || cmd == "exit")
        {
            g_stop = true;
            break;
        }
        if(cmd == "mute")
        {
            std::string onOff;
            in >> onOff;
            g_mute = onOff != "off";
            std::printf("mute %s\n", g_mute ? "on" : "off");
        }
        else if(cmd == "drop")
        {
            std::lock_guard<std::mutex> l(g_lock);
            for(std::set<int>::iterator it = g_clients.begin(); it != g_clients.end(); ++it)
                ::shutdown(*it, SHUT_RDWR);
            std::printf("dropped %zu client(s)\n", g_clients.size());
        }
        else if(cmd == "stats")
        {
            std::lock_guard<std::mutex> l(g_lock);
            std::printf("clients %zu connections %lu requests %lu exceptions %lu\n", g_clients.size(),
                        g_connections, g_requests, g_exceptions);
        }
        else if(cmd == "set" || cmd == "get")
        {
            std::string t, type, order;
            unsigned address = 0;
            double value = 0;
            Table table;
            DataType dt = TypeUInt16;
            WordOrder wo = OrderABCD;
            bool ok = static_cast<bool>(in >> t >> address) && parseTable(t, table);
            if(ok && cmd == "set")
                ok = static_cast<bool>(in >> value);
            in >> type >> order;
            if(ok && !isBitTable(table))
                ok = parseTypeOrder(type, order, dt, wo);
            if(!ok)
            {
                std::printf("error: usage: %s TABLE ADDR%s [TYPE [ORDER]]\n", cmd.c_str(),
                            cmd == "set" ? " VALUE" : "");
            }
            else
            {
                std::lock_guard<std::mutex> l(g_lock);
                std::string error;
                if(cmd == "set")
                {
                    if(setValue(table, address, value, dt, wo, error))
                        std::printf("ok\n");
                    else
                        std::printf("error: %s\n", error.c_str());
                }
                else if(getValue(table, address, dt, wo, value))
                    std::printf("%s %u = %.10g\n", t.c_str(), address, value);
                else
                    std::printf("error: address out of range\n");
            }
        }
        else
            std::printf("error: unknown command '%s'\n", cmd.c_str());
        std::fflush(stdout);
    }
}

/** @brief Print the command line. */
void usage()
{
    std::fprintf(stderr,
        "usage: paras-modbus-server [--port N] [--bind ADDR] [--size N] [--unit N]\n"
        "                           [--set TABLE:ADDR=VALUE[:TYPE[:ORDER]]] ... [--ramp TABLE:ADDR[:MS]] ... [--quiet]\n");
}

} // namespace

int main(int argc, char** argv)
{
    int port = 5020;
    std::string bindAddress = "0.0.0.0";
    std::size_t size = 10000;
    std::vector<std::string> sets;
    std::vector<Ramp> ramps;
    for(int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        const bool more = i + 1 < argc;
        if(a == "--port" && more) port = std::atoi(argv[++i]);
        else if(a == "--bind" && more) bindAddress = argv[++i];
        else if(a == "--size" && more) size = static_cast<std::size_t>(std::atol(argv[++i]));
        else if(a == "--unit" && more) g_unit = std::atoi(argv[++i]);
        else if(a == "--set" && more) sets.push_back(argv[++i]);
        else if(a == "--quiet") g_quiet = true;
        else if(a == "--ramp" && more)
        {
            std::string spec = argv[++i];
            std::vector<std::string> parts;
            std::stringstream ss(spec);
            std::string p;
            while(std::getline(ss, p, ':'))
                parts.push_back(p);
            Ramp r;
            if(parts.size() < 2 || !parseTable(parts[0], r.table))
            {
                std::fprintf(stderr, "bad --ramp '%s'\n", spec.c_str());
                return 2;
            }
            r.address = static_cast<unsigned>(std::atoi(parts[1].c_str()));
            r.periodMs = parts.size() > 2 ? std::atoi(parts[2].c_str()) : 1000;
            if(r.address >= size || r.periodMs < 1)
            {
                std::fprintf(stderr, "bad --ramp '%s'\n", spec.c_str());
                return 2;
            }
            ramps.push_back(r);
        }
        else
        {
            usage();
            return a == "--help" || a == "-h" ? 0 : 2;
        }
    }
    if(port <= 0 || port > 65535 || size == 0 || size > 65536)
    {
        usage();
        return 2;
    }
    DataModel model(size);
    g_model = &model;
    for(std::size_t i = 0; i < sets.size(); ++i)
    {
        /* TABLE:ADDR=VALUE[:TYPE[:ORDER]] */
        const std::string& s = sets[i];
        const std::string::size_type colon = s.find(':'), eq = s.find('=');
        Table table;
        if(colon == std::string::npos || eq == std::string::npos || eq < colon ||
           !parseTable(s.substr(0, colon), table))
        {
            std::fprintf(stderr, "bad --set '%s'\n", s.c_str());
            return 2;
        }
        const unsigned address = static_cast<unsigned>(std::atoi(s.substr(colon + 1, eq - colon - 1).c_str()));
        std::vector<std::string> rest;
        std::stringstream ss(s.substr(eq + 1));
        std::string p;
        while(std::getline(ss, p, ':'))
            rest.push_back(p);
        DataType type = TypeUInt16;
        WordOrder order = OrderABCD;
        std::string error;
        if(rest.empty() || (!isBitTable(table) &&
            !parseTypeOrder(rest.size() > 1 ? rest[1] : "", rest.size() > 2 ? rest[2] : "", type, order)) ||
           !setValue(table, address, std::atof(rest[0].c_str()), type, order, error))
        {
            std::fprintf(stderr, "bad --set '%s' %s\n", s.c_str(), error.c_str());
            return 2;
        }
    }

    const int listener = ::socket(AF_INET, SOCK_STREAM, 0);
    int yes = 1;
    ::setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    sockaddr_in addr;
    std::memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if(::inet_pton(AF_INET, bindAddress.c_str(), &addr.sin_addr) != 1 ||
       ::bind(listener, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || ::listen(listener, 16) != 0)
    {
        std::fprintf(stderr, "paras-modbus-server: cannot listen on %s:%d: %s\n", bindAddress.c_str(), port,
                     std::strerror(errno));
        return 1;
    }
    std::signal(SIGPIPE, SIG_IGN);
    std::printf("paras-modbus-server: listening on %s:%d (%zu entries per table%s)\n", bindAddress.c_str(), port,
                size, g_unit >= 0 ? (", unit " + std::to_string(g_unit)).c_str() : ", any unit");
    std::fflush(stdout);
    std::thread(rampLoop, ramps).detach();
    std::thread(commandLoop).detach();
    while(!g_stop)
    {
        fd_set readable;
        FD_ZERO(&readable);
        FD_SET(listener, &readable);
        timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = 200000;
        if(::select(listener + 1, &readable, 0, 0, &tv) != 1)
            continue;
        sockaddr_in peer;
        socklen_t len = sizeof(peer);
        const int fd = ::accept(listener, reinterpret_cast<sockaddr*>(&peer), &len);
        if(fd < 0)
            continue;
        ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
        char text[64];
        ::inet_ntop(AF_INET, &peer.sin_addr, text, sizeof(text));
        const std::string who = std::string(text) + ":" + std::to_string(ntohs(peer.sin_port));
        {
            std::lock_guard<std::mutex> l(g_lock);
            g_clients.insert(fd);
            ++g_connections;
        }
        if(!g_quiet)
            std::printf("client %s connected\n", who.c_str()), std::fflush(stdout);
        std::thread(serveClient, fd, who).detach();
    }
    ::close(listener);
    return 0;
}
