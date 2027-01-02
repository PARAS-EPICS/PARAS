// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file DbLink.cpp
 * @brief Parsing a link field's text into a DbLink (DbLink.h): a number
 *        (constant link), "@..." (device-specific text, left to the device
 *        support), or "RECORD[.FIELD] [PP|NPP|CP|CPP|CA] [MS|NMS|MSS|MSI]".
 */
#include "DbLink.h"

#include <cstdlib>
#include <sstream>
#include <vector>

namespace paras {

namespace {

/** @brief `t` without leading and trailing blanks. */
std::string trim(const std::string& t)
{
    const std::string::size_type b = t.find_first_not_of(" \t\r\n");
    if(b == std::string::npos)
        return std::string();
    return t.substr(b, t.find_last_not_of(" \t\r\n") - b + 1);
}

/**
 * @brief A number in `t` (decimal, or hexadecimal with 0x) and nothing else.
 *
 * @return false when `t` is not a number
 */
bool parseNumber(const std::string& t, double& v)
{
    if(t.empty())
        return false;
    char* end = 0;
    if(t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X'))
    {
        v = static_cast<double>(std::strtoull(t.c_str() + 2, &end, 16));
        return end != t.c_str() + 2 && *end == '\0';
    }
    v = std::strtod(t.c_str(), &end);
    return end != t.c_str() && *end == '\0';
}

} // namespace

/**
 * @brief A database link "REC[.FIELD] [PP|NPP|CA|CP|CPP] [MS|NMS|MSS|MSI]"; the
 *        field defaults to VAL.
 *
 * MS, MSS and MSI are kept apart (msMode). JSON links are refused.
 */
bool parseDbLink(const std::string& raw, DbLink& out, std::string& error)
{
    out = DbLink();
    out.text = raw;
    const std::string t = trim(raw);
    if(t.empty())
        return true;
    if(t[0] == '@' || t[0] == '#')
    {
        out.type = DbLink::HARDWARE;
        return true;
    }
    if(t[0] == '"')
    {
        out.type = DbLink::CONSTANT;
        return true;
    }
    if(parseNumber(t, out.number))
    {
        out.type = DbLink::CONSTANT;
        out.isNumber = true;
        return true;
    }
    if(t[0] == '{' || t[0] == '[')
    {
        error = "JSON links are not supported";
        return false;
    }

    std::istringstream in(t);
    std::string name;
    in >> name;
    const std::string::size_type dot = name.find('.');
    out.record = dot == std::string::npos ? name : name.substr(0, dot);
    out.field = dot == std::string::npos ? std::string("VAL") : name.substr(dot + 1);
    if(out.record.empty() || out.field.empty())
    {
        error = "malformed link '" + t + "'";
        return false;
    }
    std::string flag;
    while(in >> flag)
    {
        if(flag == "PP")        out.pp = true;
        else if(flag == "NPP")  out.pp = false;
        else if(flag == "CA")   { }
        else if(flag == "CP")   out.cp = true;
        else if(flag == "CPP")  { out.cp = true; out.cpp = true; }
        else if(flag == "MS")   { out.ms = true; out.msMode = DbLink::MS_MS; }
        else if(flag == "MSS")  { out.ms = true; out.msMode = DbLink::MS_MSS; }
        else if(flag == "MSI")  { out.ms = true; out.msMode = DbLink::MS_MSI; }
        else if(flag == "NMS")  { out.ms = false; out.msMode = DbLink::MS_NONE; }
        else
        {
            error = "unknown link option '" + flag + "' in '" + t + "'";
            return false;
        }
    }
    out.type = DbLink::DATABASE;
    return true;
}

} // namespace paras
