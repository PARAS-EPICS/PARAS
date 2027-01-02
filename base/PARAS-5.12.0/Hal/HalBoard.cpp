// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file HalBoard.cpp
 * @brief PARAS HAL: board files and resource lookup (backend independent).
 */
#include <cerrno>
#include "Hal.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace paras {
namespace hal {

namespace {

/** @brief `s` without leading and trailing blanks. */
std::string trim(const std::string& s)
{
    std::size_t b = 0, e = s.size();
    while(b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while(e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

/**
 * @brief A board-file number (decimal or 0x hex); negative text is refused
 *        (strtoull would read "-1" as 2^64-1) and out is left unchanged on
 *        error.
 */
bool parseNumber(const std::string& text, uint64_t& out)
{
    const std::string t = trim(text);
    if(t.empty())
        return false;
    if(t[0] == '-' || t[0] == '+')
        return false;                     // strtoull would take "-1" as 2^64-1
    char* end = 0;
    errno = 0;
    const unsigned long long v = std::strtoull(t.c_str(), &end, 0);
    if(end == t.c_str() || *end != '\0' || errno == ERANGE)
        return false;                     // `out` is left as it was
    out = v;
    return true;
}

} // namespace

/**
 * @brief The value of `key` in this device's board-file section, or `fallback`.
 */
std::string DeviceDesc::value(const std::string& key, const std::string& fallback) const
{
    std::map<std::string, std::string>::const_iterator it = keys.find(key);
    return it == keys.end() ? fallback : it->second;
}

bool DeviceDesc::number(const std::string& key, uint64_t& out) const
{
    std::map<std::string, std::string>::const_iterator it = keys.find(key);
    return it != keys.end() && parseNumber(it->second, out);
}

bool Board::loadFile(const std::string& path, std::string& error)
{
    std::ifstream in(path.c_str());
    if(!in.is_open())
    {
        error = "cannot open board file " + path;
        return false;
    }
    std::ostringstream text;
    text << in.rdbuf();
    return loadText(text.str(), path, error);
}

/**
 * @brief The board file, line by line: "[name]" starts a device section, "key =
 *        value" adds a key ('#' or ';' starts a comment).
 *
 * A key given twice in a section is an error.
 */
bool Board::loadText(const std::string& text, const std::string& sourceName, std::string& error)
{
    std::map<std::string, DeviceDesc> parsed;
    std::istringstream in(text);
    std::string line, section;
    int lineNo = 0;
    while(std::getline(in, line))
    {
        ++lineNo;
        const std::size_t comment = line.find_first_of("#;");
        if(comment != std::string::npos)
            line.erase(comment);
        line = trim(line);
        if(line.empty())
            continue;
        if(line[0] == '[')
        {
            if(line[line.size() - 1] != ']' || line.size() < 3)
            {
                error = sourceName + ":" + std::to_string(lineNo) + ": bad section '" + line + "'";
                return false;
            }
            section = trim(line.substr(1, line.size() - 2));
            if(parsed.count(section) != 0 || devices_.count(section) != 0)
            {
                error = sourceName + ":" + std::to_string(lineNo) + ": device '" + section + "' defined twice";
                return false;
            }
            parsed[section].name = section;
            continue;
        }
        const std::size_t eq = line.find('=');
        if(eq == std::string::npos || section.empty())
        {
            error = sourceName + ":" + std::to_string(lineNo) + ": expected 'key = value' inside a [device] section";
            return false;
        }
        const std::string key = trim(line.substr(0, eq));
        if(key.empty())
        {
            error = sourceName + ":" + std::to_string(lineNo) + ": empty key";
            return false;
        }
        if(parsed[section].keys.count(key) != 0)
        {
            error = sourceName + ":" + std::to_string(lineNo) + ": key '" + key + "' given twice in [" +
                    section + "]";
            return false;
        }
        parsed[section].keys[key] = trim(line.substr(eq + 1));
    }
    devices_.insert(parsed.begin(), parsed.end());
    return true;
}

/** @brief The device `name` of the board file, or null. */
const DeviceDesc* Board::device(const std::string& name) const
{
    std::map<std::string, DeviceDesc>::const_iterator it = devices_.find(name);
    return it == devices_.end() ? 0 : &it->second;
}

/** @brief The names of every device in the board file. */
std::vector<std::string> Board::devices() const
{
    std::vector<std::string> out;
    for(std::map<std::string, DeviceDesc>::const_iterator it = devices_.begin(); it != devices_.end(); ++it)
        out.push_back(it->first);
    return out;
}

/**
 * @brief The register window of a device: "regs = \<base> \<size>" in its
 *        section, provided by the backend: on a PC the sim backend routes
 *        accesses to the device's model, on the board the ZynqMP backend uses
 *        the physical address directly.
 */
Region* Board::region(const std::string& name, std::string& error, const std::string& key)
{
    const std::string id = name + "/" + key;
    std::map<std::string, Region*>::const_iterator have = regions_.find(id);
    if(have != regions_.end())
        return have->second;
    const DeviceDesc* d = device(name);
    if(d == 0)
    {
        error = "no device '" + name + "' in the board file";
        return 0;
    }
    std::istringstream in(d->value(key));
    std::string baseText, sizeText;
    uint64_t base = 0, size = 0;
    if(!(in >> baseText >> sizeText) || !parseNumber(baseText, base) || !parseNumber(sizeText, size) || size == 0)
    {
        error = name + ": '" + key + " = <base> <size>' missing or not numbers";
        return 0;
    }
    Region* r = backend::createRegion(*d, key, base, size, error);
    if(r != 0)
        regions_[id] = r;
    return r;
}

/** @brief The I2C bus of a device: its "\<key> = \<controller>" entry. */
I2cBus* Board::i2c(const std::string& name, std::string& error, const std::string& key)
{
    const std::string id = name + "/" + key;
    std::map<std::string, I2cBus*>::const_iterator have = i2c_.find(id);
    if(have != i2c_.end())
        return have->second;
    const DeviceDesc* d = device(name);
    if(d == 0)
    {
        error = "no device '" + name + "' in the board file";
        return 0;
    }
    uint64_t controller = 0;
    if(!d->number(key, controller))
    {
        error = name + ": '" + key + " = <controller>' missing or not a number";
        return 0;
    }
    I2cBus* bus = backend::createI2c(*d, key, static_cast<unsigned>(controller), error);
    if(bus != 0)
        i2c_[id] = bus;
    return bus;
}

/**
 * @brief The interrupt of a device: "irq = \<number>", or "irq.\<line>" for one
 *        of several lines.
 */
Interrupt* Board::interrupt(const std::string& name, const std::string& line, std::string& error)
{
    const std::string key = line.empty() ? "irq" : "irq." + line;
    const std::string id = name + "/" + key;
    std::map<std::string, Interrupt*>::const_iterator have = interrupts_.find(id);
    if(have != interrupts_.end())
        return have->second;
    const DeviceDesc* d = device(name);
    if(d == 0)
    {
        error = "no device '" + name + "' in the board file";
        return 0;
    }
    uint64_t number = 0;
    if(!d->number(key, number))
    {
        error = name + ": '" + key + " = <number>' missing";
        return 0;
    }
    Interrupt* i = backend::createInterrupt(*d, line, static_cast<unsigned>(number), error);
    if(i != 0)
        interrupts_[id] = i;
    return i;
}

const char* Board::backend() const
{
    return backend::name();
}

/**
 * @brief The shell's HAL report: the backend, every device with its compatible
 *        string, its register regions (base, size, faults) and interrupts
 *        (count).
 */
std::string Board::report() const
{
    std::ostringstream out;
    out << "HAL backend: " << backend::name() << "\n";
    for(std::map<std::string, DeviceDesc>::const_iterator it = devices_.begin(); it != devices_.end(); ++it)
    {
        out << "[" << it->first << "]";
        const std::string compatible = it->second.value("compatible");
        if(!compatible.empty())
            out << " " << compatible;
        out << "\n";
        for(std::map<std::string, Region*>::const_iterator r = regions_.begin(); r != regions_.end(); ++r)
            if(r->first.compare(0, it->first.size() + 1, it->first + "/") == 0)
            {
                char line[160];
                std::snprintf(line, sizeof(line), "  %-12s 0x%08llx + 0x%llx  faults %lu\n",
                              r->first.substr(it->first.size() + 1).c_str(),
                              (unsigned long long)r->second->base(), (unsigned long long)r->second->size(),
                              r->second->faults());
                out << line;
            }
        for(std::map<std::string, Interrupt*>::const_iterator i = interrupts_.begin(); i != interrupts_.end(); ++i)
            if(i->first.compare(0, it->first.size() + 1, it->first + "/") == 0)
            {
                char line[160];
                std::snprintf(line, sizeof(line), "  %-12s #%u  count %lu\n",
                              i->first.substr(it->first.size() + 1).c_str(), i->second->number(), i->second->count());
                out << line;
            }
        for(std::map<std::string, I2cBus*>::const_iterator b = i2c_.begin(); b != i2c_.end(); ++b)
            if(b->first.compare(0, it->first.size() + 1, it->first + "/") == 0)
                out << "  " << b->first.substr(it->first.size() + 1) << "  " << b->second->name() << "\n";
    }
    return out.str();
}

Board& board()
{
    static Board* b = new Board();   // never destroyed: interrupt handlers may still run at exit
    return *b;
}

DmaBuffer* allocDmaBuffer(std::size_t size) { return backend::allocDmaBuffer(size); }
/**
 * @brief A new Event from the active backend (sim or zynqmp); null if it cannot
 *        be made.
 */
Event* createEvent() { return backend::createEvent(); }
bool inInterrupt() { return backend::inInterrupt(); }

} // namespace hal
} // namespace paras
