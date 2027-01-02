// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file AccessSecurity.h
 * @brief EPICS access security (asLib), the core of it: an access security
 *        configuration file (.acf) decides who may read and write which
 *        records, for Channel Access and pvAccess clients alike.
 *
 *   UAG(ops)     { alice, bob }                  user access groups
 *   HAG(console) { opi1, opi2 }                  host access groups
 *   ASG(DEFAULT) { RULE(1, READ) }               every record's group unless
 *   ASG(MAGNETS) {                               its ASG field names another
 *       RULE(0, WRITE) { UAG(ops) HAG(console) }
 *       RULE(1, READ)
 *   }
 *
 * A record belongs to the group named by its ASG field ("DEFAULT" when
 * empty, or when no such group is defined, as in EPICS). A client's access
 * to a field is the highest access of the group's rules that apply:
 *   - the rule's level is at least the field's level: VAL is level 0, every
 *     other field level 1 (EPICS sets a level per field in its .dbd; VAL and
 *     a few operating fields are ASL0 there);
 *   - the client's user is in one of the rule's UAGs (or the rule has none);
 *   - the client's host is in one of the rule's HAGs (or the rule has none).
 * NONE < READ < WRITE < RPC. No rule applies: no access.
 *
 * Without an .acf (asSetFilename not called) access security is off and
 * every client may read and write, as an EPICS IOC without access security.
 * A file that does not parse stops iocInit, as in EPICS. If the file has no
 * ASG(DEFAULT), one with no rules is added: records in it are not
 * accessible.
 *
 * Not implemented yet (accepted, with a warning when the file is loaded):
 * INPA..INPL and CALC (a rule with CALC never applies, as in EPICS when its
 * inputs are not connected), TRAPWRITE (no put logging), and the
 * Secure PVA rule conditions METHOD, AUTHORITY and PROTOCOL (a rule using
 * them never applies).
 */
#ifndef PARAS_ACCESS_SECURITY_H_
#define PARAS_ACCESS_SECURITY_H_

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace paras {
namespace as {

/**
 * @brief The access a client gets: none, read, write (read and write) or RPC
 *        (everything).
 */
enum Access { ACCESS_NONE = 0, ACCESS_READ = 1, ACCESS_WRITE = 2, ACCESS_RPC = 3 };

const char* accessName(Access access);

/**
 * @brief The level of a record field for access security: 0 for VAL, 1
 *        otherwise.
 */
int fieldLevel(const std::string& field);

/**
 * @brief One parsed configuration.
 *
 * Immutable once parsed, so checks need no lock.
 */
class Config
{
public:
    /**
     * @brief Parse .acf text (macros already expanded).
     *
     * False with `error` ("line 4: UAG(ops) is not defined") on a syntax or
     * reference error; `warnings` lists what is accepted but not implemented.
     */
    bool parse(const std::string& text, std::string& error, std::vector<std::string>* warnings = 0);

    /**
     * @brief The access of a client (user, host) to a field of the given level
     *        in the access security group `asg` (empty or unknown: DEFAULT).
     */
    Access access(const std::string& asg, int level, const std::string& user, const std::string& host) const;

    /** @brief Text for the shell (asprules): the groups and their rules. */
    std::string report() const;

    /**
     * @brief One RULE of an ASG: its level, the access it grants, and the UAGs
     *        and HAGs it is limited to (empty: everybody).
     */
    struct Rule
    {
        int level;
        Access access;
        bool neverApplies;                  ///< CALC, METHOD, ... (not implemented)
        std::vector<std::string> uags;
        std::vector<std::string> hags;
        /** @brief Level 0, no access. */
        Rule() : level(0), access(ACCESS_NONE), neverApplies(false) {}
    };

private:
    std::map<std::string, std::vector<std::string> > uags_;   ///< name -> users
    std::map<std::string, std::vector<std::string> > hags_;   ///< name -> hosts (lower case)
    std::map<std::string, std::vector<Rule> > asgs_;          ///< name -> rules
    bool inUag(const std::string& uag, const std::string& user) const;
    bool inHag(const std::string& hag, const std::string& host) const;
};

/**
 * @brief The IOC's access security (one per process, as EPICS asLib).
 *   asSetFilename("x.acf")          before iocInit
 *   asSetSubstitutions("P=LINAC:")  macros for the file
 * iocInit then loads it (load()); without a file it stays off.
 */
class AccessSecurity
{
public:
    static AccessSecurity& instance();

    /** @brief The .acf file iocInit loads (asSetFilename). */
    void setFilename(const std::string& path) { filename_ = path; }
    /**
     * @brief Macros applied to the file before parsing (asSetSubstitutions,
     *        "A=B,C=D").
     */
    void setSubstitutions(const std::string& macros) { substitutions_ = macros; }
    /** @brief The .acf file set, or empty. */
    const std::string& filename() const { return filename_; }
    /** @brief The macros set, or empty. */
    const std::string& substitutions() const { return substitutions_; }

    /**
     * @brief Install a parsed configuration (load() does this for the file); a
     *        null one switches access security off.
     */
    void install(std::shared_ptr<const Config> config);
    bool active() const;
    std::shared_ptr<const Config> config() const;

    /**
     * @brief Access of a client to a field of a record in group `asg`.
     *
     * WRITE...RPC for every client when access security is off.
     */
    Access access(const std::string& asg, int level, const std::string& user, const std::string& host) const;

private:
    /** @brief Only instance() makes one. */
    AccessSecurity() {}
    std::string filename_;
    std::string substitutions_;
};

} // namespace as
} // namespace paras

#endif
