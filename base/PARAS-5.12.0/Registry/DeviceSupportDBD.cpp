// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DeviceSupportDBD.cpp
 * @brief Reads .dbd text for its device() lines: device(\<record type>, \<link
 *        type>, \<implementation>, "\<DTYP>").
 *
 * Each binds a DTYP name to a device support implementation registered in code,
 * so a .db can say DTYP "BPM Sim" and get DevBpmSim. Only device() lines are
 * accepted; any other .dbd statement (recordtype, menu, ...) is reported as an
 * error, since PARAS record types are defined in code.
 */
#include "DeviceSupportDBD.h"

#include "DeviceImplementationRegistry.h"
#include "DeviceSupportRegistry.h"
#include "DeviceSupport.h"
#include "RecordSupportRegistry.h"

#include <cctype>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include <vector>
#include "../PVA/PVALog.h"

namespace {
/**
 * @brief One device() line: record type, link type, implementation name and
 *        DTYP.
 */
struct Declaration
{
    std::string recordType;
    std::string linkType;
    std::string implementationName;
    std::string dtypName;
};

/**
 * @brief Reads the device() lines of .dbd text (other entries are skipped).
 */
class Parser
{
public:
    /** @brief A parser of `text`. */
    explicit Parser(const std::string& text) : text_(text), pos_(0), line_(1) {}

    /**
     * @brief Read every device() declaration.
     *
     * @return false at the first syntax error (logged with its line)
     */
    bool parse(std::vector<Declaration>& declarations)
    {
        while(true)
        {
            skipSpaceAndComments();
            if(pos_ >= text_.size()) return true;

            std::string keyword;
            if(!identifier(keyword)) return error("expected device declaration");
            if(keyword != "device") return error("unsupported DBD construct '" + keyword + "' (this PARAS increment supports device() declarations only)");
            if(!expect('(')) return false;

            Declaration d;
            if(!identifier(d.recordType) || !expect(',')) return false;
            if(!identifier(d.linkType) || !expect(',')) return false;
            if(!identifier(d.implementationName) || !expect(',')) return false;
            if(!quoted(d.dtypName) || !expect(')')) return false;

            if(d.recordType.empty() || d.linkType.empty() ||
               d.implementationName.empty() || d.dtypName.empty())
                return error("device declaration contains an empty argument");
            declarations.push_back(d);
        }
    }

private:
    const std::string& text_;
    size_t pos_;
    int line_;

    /** @brief Log `message` with the line and return false. */
    bool error(const std::string& message)
    {
        PVA_LOG(LogLevel::ERROR, "DBDParser: line %d: %s", line_, message.c_str());
        return false;
    }

    /** @brief Skip blanks, new lines (counted) and # comments. */
    void skipSpaceAndComments()
    {
        while(pos_ < text_.size())
        {
            const char c = text_[pos_];
            if(std::isspace(static_cast<unsigned char>(c)))
            {
                if(c == '\n') ++line_;
                ++pos_;
                continue;
            }
            if(c == '#')
            {
                while(pos_ < text_.size() && text_[pos_] != '\n') ++pos_;
                continue;
            }
            break;
        }
    }

    /** @brief A name: letters, digits and underscore. */
    bool identifier(std::string& out)
    {
        skipSpaceAndComments();
        out.clear();
        if(pos_ >= text_.size()) return error("unexpected end of file");
        const unsigned char first = static_cast<unsigned char>(text_[pos_]);
        if(!(std::isalpha(first) || text_[pos_] == '_'))
            return error("expected identifier");
        while(pos_ < text_.size())
        {
            const unsigned char c = static_cast<unsigned char>(text_[pos_]);
            if(!(std::isalnum(c) || text_[pos_] == '_')) break;
            out += text_[pos_++];
        }
        return true;
    }

    /** @brief A quoted DTYP name. */
    bool quoted(std::string& out)
    {
        skipSpaceAndComments();
        out.clear();
        if(pos_ >= text_.size() || text_[pos_] != '"')
            return error("expected quoted DTYP name");
        ++pos_;
        while(pos_ < text_.size())
        {
            char c = text_[pos_++];
            if(c == '"') return true;
            if(c == '\\')
            {
                if(pos_ >= text_.size()) return error("unterminated escape sequence");
                c = text_[pos_++];
                if(c == 'n') c = '\n';
                else if(c == 't') c = '\t';
            }
            if(c == '\n') ++line_;
            out += c;
        }
        return error("unterminated quoted DTYP name");
    }

    /** @brief The next character must be `expected`. */
    bool expect(char expected)
    {
        skipSpaceAndComments();
        if(pos_ >= text_.size() || text_[pos_] != expected)
        {
            std::ostringstream msg;
            msg << "expected '" << expected << "'";
            return error(msg.str());
        }
        ++pos_;
        return true;
    }
};
}

bool PARAS_loadDeviceSupportDBD(const std::string& filename)
{
    std::ifstream file(filename.c_str());
    if(!file.is_open())
    {
        PVA_LOG(LogLevel::ERROR, "DBDParser: cannot open '%s'", filename.c_str());
        return false;
    }
    std::ostringstream contents;
    contents << file.rdbuf();
    return PARAS_loadDeviceSupportDBDText(contents.str(), filename);
}

/**
 * @brief Load device() declarations: pass 1 validates every one (record support
 *        exists, no duplicate mapping) without touching the live registry, pass
 *        2 applies them.
 *
 * An empty DBD is valid (a build with no device supports).
 */
bool PARAS_loadDeviceSupportDBDText(const std::string& text, const std::string& sourceName)
{
    const std::string& filename = sourceName;
    /* Parser keeps a reference to the text, so it must outlive parse(). */
    const std::string source = text;
    std::vector<Declaration> declarations;
    Parser parser(source);
    if(!parser.parse(declarations)) return false;
    /* An empty DBD is valid: it is what a build with no device-support
     * components generates. Records that need device support then fail
     * individually with a message naming the missing component. */
    if(declarations.empty())
        PVA_LOG(LogLevel::WARN, "DBDParser: warning: '%s' contains no device() declarations",
                     filename.c_str());

    /* Pass 1: validate every declaration without touching the live
     * registry, so a bad file never leaves a partial set of mappings. */
    std::set<std::string> seen;
    for(std::vector<Declaration>::const_iterator it = declarations.begin();
        it != declarations.end(); ++it)
    {
        const Declaration& d = *it;
        const std::string key = d.recordType + "\x1f" + d.dtypName;
        if(!seen.insert(key).second)
        {
            PVA_LOG(LogLevel::ERROR, "DBDParser: duplicate device mapping (%s, %s)",
                         d.recordType.c_str(), d.dtypName.c_str());
            return false;
        }
        if(RecordSupportRegistry::find(d.recordType) == 0)
        {
            PVA_LOG(LogLevel::ERROR, "DBDParser: no record support for type '%s'", d.recordType.c_str());
            return false;
        }
        if(d.linkType != "CONSTANT")
        {
            PVA_LOG(LogLevel::ERROR, "DBDParser: unsupported link type '%s' for device '%s' (V17 supports CONSTANT)",
                         d.linkType.c_str(), d.implementationName.c_str());
            return false;
        }
        if(DeviceImplementationRegistry::find(d.implementationName) == 0)
        {
            PVA_LOG(LogLevel::ERROR, "DBDParser: unknown device implementation '%s'",
                         d.implementationName.c_str());
            return false;
        }
        if(DeviceSupportRegistry::find(d.recordType, d.dtypName) != 0)
        {
            PVA_LOG(LogLevel::ERROR, "DBDParser: device mapping (%s, %s) already registered",
                         d.recordType.c_str(), d.dtypName.c_str());
            return false;
        }
    }

    /* Pass 2: apply. Registration should not fail after validation, but if
     * it does, remove what this call added so the load stays all-or-nothing. */
    std::vector<Declaration>::const_iterator it = declarations.begin();
    for(; it != declarations.end(); ++it)
    {
        const Declaration& d = *it;
        DeviceSupport* implementation = DeviceImplementationRegistry::find(d.implementationName);
        if(!DeviceSupportRegistry::registerSupport(d.recordType, d.dtypName, implementation))
        {
            PVA_LOG(LogLevel::ERROR, "DBDParser: failed to register device mapping (%s, %s); "
                         "rolling back this DBD",
                         d.recordType.c_str(), d.dtypName.c_str());
            while(it != declarations.begin())
            {
                --it;
                DeviceSupportRegistry::unregisterSupport(it->recordType, it->dtypName);
            }
            return false;
        }
    }

    for(it = declarations.begin(); it != declarations.end(); ++it)
        PVA_LOG(LogLevel::DEBUG,"DBD device: record=%s link=%s DTYP='%s' implementation=%s",
                    it->recordType.c_str(), it->linkType.c_str(), it->dtypName.c_str(),
                    it->implementationName.c_str());
    return true;
}
