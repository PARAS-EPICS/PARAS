// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file paras_keypad_test.cpp
 * @brief paras-keypad-test: headless test of two-key steering (MagnetKeyPad.h)
 *        against a PARAS IOC.
 *
 * It runs the keypad's logic exactly (held-key set, coalesce window, repeat
 * while held, contradictory pairs cancel, one in-flight put with latest-wins),
 * but the key presses and releases come from a script instead of a Qt window,
 * so the run is repeatable.
 *
 *   paras-keypad-test [--pv MAG01:XY] [--step 100] [--min 0] [--max 100000]
 *                     [--coalesce 40] [--repeat 200] SCRIPT
 *
 * SCRIPT: events "TIME_MS:+KEY" (press) or "TIME_MS:-KEY" (release),
 * separated by spaces; KEY is z (Down X), x (Up X), . (Down Y), / (Up Y).
 *   "0:+x 15:+/ 1000:-x 1010:-/"     UpX + UpY together for 1 s
 *
 * Every put is one PVA request with both leaves (Channel::putFields). The
 * output lists each put (time, x, y, time to completion) and the final
 * group value. Exit status 0 if the IOC accepted every put.
 */
#include "ParasClient.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

using paras::client::Context;
using paras::client::Channel;
using paras::client::Data;
using paras::client::Status;
using paras::client::Value;

namespace {

/** @brief Monotonic milliseconds. */
long long nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

/** @brief A key press or release at time t (ms), from the test script. */
struct Event { long t; bool press; char key; };

/**
 * @brief The test's settings: PV, keys, step, limits and timing (as
 *        MagnetKeyPad).
 */
struct Config
{
    std::string pv = "MAG01:XY";
    char keyDownX = 'z', keyUpX = 'x', keyDownY = '.', keyUpY = '/';
    double step = 100, minV = 0, maxV = 100000;
    long coalesceMs = 40, repeatMs = 200;
};

/** @brief The keypad state machine, as in MagnetKeyPad.h. */
struct KeyPad
{
    Config cfg;
    std::shared_ptr<Channel> ch;
    long long t0 = 0;

    std::set<char> held;
    bool coalesceActive = false, repeatActive = false;
    long long coalesceAt = 0, nextRepeat = 0;

    std::mutex lock;                 ///< monitor / put callbacks run on client tasks
    double curX = 0, curY = 0, pendX = 0, pendY = 0;
    bool haveValue = false, havePending = false, inFlight = false;
    bool completed = false;          ///< a put finished; handled on the main loop (as Qt's queued call)
    std::string putError;
    long long sentAt = 0;
    int puts = 0, failures = 0;

    /** @brief Milliseconds since the test started. */
    long t() const { return static_cast<long>(nowMs() - t0); }

    /** @brief True for one of the four steering keys. */
    bool ours(char k) const { return k == cfg.keyDownX || k == cfg.keyUpX || k == cfg.keyDownY || k == cfg.keyUpY; }

    /**
     * @brief A key went down or up: start stepping (after the coalesce delay)
     *        or stop.
     */
    void key(bool press, char k)
    {
        if(!ours(k)) return;
        if(press)
        {
            held.insert(k);
            if(!coalesceActive && !repeatActive) { coalesceActive = true; coalesceAt = nowMs() + cfg.coalesceMs; }
        }
        else
        {
            held.erase(k);
            if(held.empty()) { repeatActive = false; coalesceActive = false; }
        }
    }

    /** @brief Fire the coalesce and repeat timers that are due. */
    void timers()
    {
        const long long n = nowMs();
        if(coalesceActive && n >= coalesceAt) { coalesceActive = false; fireStep(); }
        if(repeatActive && n >= nextRepeat) { nextRepeat += cfg.repeatMs; fireStep(); }
        bool done = false;
        std::string err;
        {
            std::lock_guard<std::mutex> g(lock);
            if(completed) { completed = false; done = true; err = putError; }
        }
        if(done)
        {
            if(!err.empty())
            {
                std::printf("%6ld  put FAILED: %s -> stop\n", t(), err.c_str());
                ++failures;
                { std::lock_guard<std::mutex> g(lock); inFlight = false; havePending = false; }
                held.clear(); repeatActive = coalesceActive = false;
            }
            else
                sendPending();
        }
    }

    /** @brief One step for the keys held (both axes when both are held). */
    void fireStep()
    {
        if(held.empty()) { repeatActive = false; return; }
        const int dx = (held.count(cfg.keyUpX) ? 1 : 0) - (held.count(cfg.keyDownX) ? 1 : 0);
        const int dy = (held.count(cfg.keyUpY) ? 1 : 0) - (held.count(cfg.keyDownY) ? 1 : 0);
        if(dx != 0 || dy != 0) step(dx, dy);
        else std::printf("%6ld  keys cancel out (dx 0, dy 0): no put\n", t());
        if(!repeatActive) { repeatActive = true; nextRepeat = nowMs() + cfg.repeatMs; }
    }

    /**
     * @brief Move the setpoint by (dx, dy) steps, within the limits, and queue
     *        the write.
     */
    void step(int dx, int dy)
    {
        {
            std::lock_guard<std::mutex> g(lock);
            if(!haveValue) { std::printf("%6ld  no value from %s yet: not moving\n", t(), cfg.pv.c_str()); return; }
            const double bx = havePending ? pendX : curX, by = havePending ? pendY : curY;
            pendX = std::min(std::max(bx + dx * cfg.step, cfg.minV), cfg.maxV);
            pendY = std::min(std::max(by + dy * cfg.step, cfg.minV), cfg.maxV);
            havePending = true;
            if(inFlight) { std::printf("%6ld  put in flight: target now x %.0f y %.0f (latest wins)\n", t(), pendX, pendY); return; }
        }
        sendPending();
    }

    /**
     * @brief Send the queued setpoints, one write at a time (the next waits for
     *        the previous to finish).
     */
    void sendPending()
    {
        double x, y;
        {
            std::lock_guard<std::mutex> g(lock);
            if(!havePending) { inFlight = false; return; }
            x = pendX; y = pendY;
            havePending = false; inFlight = true;
            // The put is what was sent: base the next step on it.
            curX = x; curY = y;
        }
        sentAt = nowMs();
        ++puts;
        std::printf("%6ld  PUT %s {x: %.0f, y: %.0f}\n", t(), cfg.pv.c_str(), x, y);
        const bool ok = ch->putFields({ { "x", Value(x) }, { "y", Value(y) } }, [this](const Status& s) {
            std::lock_guard<std::mutex> g(lock);
            putError = s.ok ? std::string() : s.message;
            std::printf("        ...done in %lld ms%s\n", nowMs() - sentAt, s.ok ? "" : " (error)");
            completed = true;
        });
        if(!ok)
        {
            std::lock_guard<std::mutex> g(lock);
            putError = "not connected";
            completed = true;
        }
    }
};

/**
 * @brief The test script: events "TIME_MS:+KEY" (press) or "TIME_MS:-KEY"
 *        (release), separated by spaces.
 */
bool parseScript(const std::string& text, std::vector<Event>& out)
{
    std::istringstream in(text);
    std::string tok;
    while(in >> tok)
    {
        const std::size_t c = tok.find(':');
        if(c == std::string::npos || tok.size() != c + 3 || (tok[c + 1] != '+' && tok[c + 1] != '-'))
            return false;
        Event e;
        e.t = std::atol(tok.substr(0, c).c_str());
        e.press = tok[c + 1] == '+';
        e.key = tok[c + 2];
        out.push_back(e);
    }
    return !out.empty();
}

} // namespace

int main(int argc, char** argv)
{
    Config cfg;
    std::string script;
    for(int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        auto next = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if(a == "--pv") cfg.pv = next();
        else if(a == "--step") cfg.step = std::atof(next().c_str());
        else if(a == "--min") cfg.minV = std::atof(next().c_str());
        else if(a == "--max") cfg.maxV = std::atof(next().c_str());
        else if(a == "--coalesce") cfg.coalesceMs = std::atol(next().c_str());
        else if(a == "--repeat") cfg.repeatMs = std::atol(next().c_str());
        else script = a;
    }
    std::vector<Event> events;
    if(!parseScript(script, events))
    {
        std::fprintf(stderr, "usage: %s [--pv PV] [--step N] [--min N] [--max N] [--coalesce MS] [--repeat MS] \"0:+x 15:+/ 1000:-x 1010:-/\"\n", argv[0]);
        return 2;
    }

    paras::client::Config cc = paras::client::Config::fromEnvironment();
    Context ctx(cc);
    KeyPad pad;
    pad.cfg = cfg;
    pad.ch = ctx.channel("pva://" + cfg.pv);
    auto sub = pad.ch->monitor(paras::client::kEventValue, [&pad](const Data& d) {
        if(!d.structure.has("x") || !d.structure.has("y")) return;
        std::lock_guard<std::mutex> g(pad.lock);
        if(!pad.inFlight && !pad.havePending)
        {
            pad.curX = d.structure.value("x").toDouble();
            pad.curY = d.structure.value("y").toDouble();
        }
        pad.haveValue = true;
    });
    const long long wait = nowMs() + 5000;
    while(nowMs() < wait)
    {
        { std::lock_guard<std::mutex> g(pad.lock); if(pad.haveValue) break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    {
        std::lock_guard<std::mutex> g(pad.lock);
        if(!pad.haveValue) { std::fprintf(stderr, "no value from %s\n", cfg.pv.c_str()); return 1; }
        std::printf("start   %s {x: %.0f, y: %.0f}\n", cfg.pv.c_str(), pad.curX, pad.curY);
    }

    pad.t0 = nowMs();
    std::size_t next = 0;
    const long end = events.back().t + 1000;
    while(pad.t() < end || pad.inFlight)
    {
        while(next < events.size() && events[next].t <= pad.t())
        {
            const Event& e = events[next++];
            std::printf("%6ld  key %s '%c'\n", pad.t(), e.press ? "down" : "up  ", e.key);
            pad.key(e.press, e.key);
        }
        pad.timers();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if(pad.t() > end + 5000) break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(300));   // let the monitor settle
    double fx = 0, fy = 0;
    pad.ch->get([&](const Status& s, const Data& d) {
        if(s.ok) { fx = d.structure.value("x").toDouble(); fy = d.structure.value("y").toDouble(); }
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    std::printf("end     %s {x: %.0f, y: %.0f}   puts %d  failures %d\n", cfg.pv.c_str(), fx, fy, pad.puts, pad.failures);
    sub->cancel();
    ctx.close();
    return pad.failures ? 1 : 0;
}
