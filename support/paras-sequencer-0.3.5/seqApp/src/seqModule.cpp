// SPDX-License-Identifier: LicenseRef-PARAS
/**
 * @file seqModule.cpp
 * @brief seqModule.cpp: paras-sequencer as a PARAS support module
 *        (ParasModule.h): the "pseq" device support, the start-up command
 *        seqLoad and the shell commands seqShow, seqCmd, seqEnable, seqOverride
 *        and seqLog.
 *
 * An IOC adds it with
 *     PARAS_USE_MODULE(pseq);
 *     ioc.addModule(PARAS_MODULE_REF(pseq));
 * (seqMain.cpp does this for the seqApp program).
 */
#include "DevRun.h"
#include "DevSeq.h"
#include "SeqService.h"
#include "ParasIoc.h"
#include "ParasModule.h"
// The interactive IOC shell (paras>) is a build option; on a board without
// a shell these commands are left out and the rest still works.
#if PARAS_SHELL
#include "Shell/CommandRegistry.h"
#endif

#include <cstdio>
#include <cstdlib>
#include <sstream>

#ifndef APP_VERSION
#define APP_VERSION "0.0.0"
#endif

namespace {

/**
 * @brief One device support object per record type it serves.
 *
 * DevSeq: a machine's status records; DevRun: the run control records.
 */
DevSeq s_stringin(DevSeq::Stringin);
DevSeq s_stringout(DevSeq::Stringout);
DevSeq s_waveform(DevSeq::Waveform);
DevSeq s_bo(DevSeq::Bo);
DevSeq s_longin(DevSeq::Longin);
DevRun r_stringin(DevRun::Stringin);
DevRun r_stringout(DevRun::Stringout);
DevRun r_waveform(DevRun::Waveform);

/**
 * @brief The table of what to register: record type, implementation name,
 *        object.
 *
 * PARAS_MODULE below turns each row into a deviceSupport() call plus a .dbd
 * device() line, so the DTYP names "pseq" and "pseqRun" need no .dbd file.
 */
struct Entry { const char* record; const char* name; DevSeq* impl; };
const Entry kEntries[] = {
    { "stringin",  "devStringinSeq",  &s_stringin },
    { "stringout", "devStringoutSeq", &s_stringout },
    { "waveform",  "devWaveformSeq",  &s_waveform },
    { "bo",        "devBoSeq",        &s_bo },
    { "longin",    "devLonginSeq",    &s_longin },
};
/**
 * @brief One run-control device support: record type, implementation name and
 *        object.
 */
struct RunEntry { const char* record; const char* name; DevRun* impl; };
const RunEntry kRunEntries[] = {
    { "stringin",  "devStringinSeqRun",  &r_stringin },
    { "stringout", "devStringoutSeqRun", &r_stringout },
    { "waveform",  "devWaveformSeqRun",  &r_waveform },
};

/* seqRunSetup PREFIX IDNAME SEQDIR (st.cmd, before iocInit). */
/**
 * @brief A start-up command: st.cmd calls it before iocInit. a[0] is the
 *        command name, a[1].. its arguments, as typed in st.cmd.
 *
 * It sets up the run control and loads its records from text (no .db file
 * needed). Returning non-zero reports a failed st.cmd line.
 */
int seqRunSetup(paras::Ioc& ioc, const std::vector<std::string>& a)
{
    if(a.size() != 4)
    {
        std::fprintf(stderr, "usage: seqRunSetup PREFIX IDNAME SEQDIR   e.g. seqRunSetup(\"RM:\", \"LINAC\", \"$(TOP)/seq\")\n");
        return 1;
    }
    std::string records, error;
    if(!pseq::Service::instance().setupRuns(a[2], a[3], records, error))
    {
        std::fprintf(stderr, "seqRunSetup: %s\n", error.c_str());
        return 1;
    }
    if(!ioc.loadDatabaseText(records, "P=" + a[1], "seqRunSetup"))
    {
        std::fprintf(stderr, "seqRunSetup: the run records did not load\n");
        return 1;
    }
    std::printf("seqRunSetup: run records %sRUN:* and %sQUEUE:*, runs %s-<date>-NN, sequences in %s\n",
                a[1].c_str(), a[1].c_str(), a[2].c_str(), a[3].c_str());
    return 0;
}

/* seqLoad FILE [MACROS] (st.cmd, before iocInit). */
/**
 * @brief seqLoad must run before iocInit because it creates records (the
 *        machine's status records), and records can only be added while the
 *        database is being loaded, as with dbLoadRecords in EPICS.
 */
int seqLoad(paras::Ioc& ioc, const std::vector<std::string>& a)
{
    if(a.size() < 2 || a.size() > 3)
    {
        std::fprintf(stderr, "usage: seqLoad FILE [MACROS]   e.g. seqLoad(\"seq/cav.json\", \"SEQ=RM:,R=M1R1:\")\n");
        return 1;
    }
    std::string records, recordMacros, error;
    if(!pseq::Service::instance().load(a[1], a.size() > 2 ? a[2] : std::string(), records, recordMacros, error))
    {
        std::fprintf(stderr, "seqLoad: %s\n", error.c_str());
        return 1;
    }
    if(!ioc.loadDatabaseText(records, recordMacros, "seqLoad " + a[1]))
    {
        std::fprintf(stderr, "seqLoad: the status records of %s did not load\n", a[1].c_str());
        return 1;
    }
    std::printf("seqLoad: %s: %s\n", a[1].c_str(), recordMacros.c_str());
    return 0;
}

#if PARAS_SHELL
using paras::shell::CommandContext;
using paras::shell::CommandInfo;

/**
 * @brief Registers one shell command: its name, a usage line and a description
 *        (shown by "help"), and the handler, a lambda that gets the words typed
 *        and writes its answer through `out`.
 */
void addCommand(paras::Ioc& ioc, const char* name, const char* usage, const char* description,
                const paras::shell::CommandHandler& handler)
{
    CommandInfo c;
    c.name = name;
    c.usage = usage;
    c.description = description;
    c.handler = handler;
    ioc.shellCommands().add(c);
}

/**
 * @brief The machine named by a shell command's first argument (writes why when
 *        none).
 */
pseq::MachineEntry* machineArg(const std::vector<std::string>& a, const CommandContext& out)
{
    if(a.size() < 2)
    {
        out.write("which machine? (seqShow lists them)\n");
        return 0;
    }
    pseq::MachineEntry* e = pseq::Service::instance().find(a[1]);
    if(e == 0)
        out.write("no machine '" + a[1] + "' (seqShow lists them)\n");
    else if(!e->started)
    {
        out.write(a[1] + " is not running\n");
        return 0;
    }
    return e;
}

/**
 * @brief The sequencer's shell commands: seqShow, seqCmd, seqEnable,
 *        seqOverride, seqLog, seqRunShow, seqRun, seqLoad.
 */
void addShellCommands(paras::Ioc& ioc)
{
    addCommand(ioc, "seqShow", "seqShow [machine]",
               "list the machines, or one machine: state, PVs, guards now, allowed commands, last log lines",
               [](const std::vector<std::string>& a, const CommandContext& out) {
                   if(a.size() < 2)
                   {
                       out.write(pseq::Service::instance().list());
                       return 0;
                   }
                   std::string error;
                   const std::string text = pseq::Service::instance().show(a[1], error);
                   out.write(error.empty() ? text : error + "\n");
                   return error.empty() ? 0 : 1;
               });
    addCommand(ioc, "seqCmd", "seqCmd machine command",
               "send a command (refused if the current state does not accept it)",
               [](const std::vector<std::string>& a, const CommandContext& out) {
                   pseq::MachineEntry* e = machineArg(a, out);
                   if(e == 0)
                       return 1;
                   if(a.size() != 3)
                   {
                       out.write("usage: seqCmd machine command\n");
                       return 1;
                   }
                   std::string error;
                   if(!e->machine->command(a[2], error))
                   {
                       out.write("refused: " + error + "\n");
                       return 1;
                   }
                   return 0;
               });
    addCommand(ioc, "seqEnable", "seqEnable machine 0|1",
               "disable (0: no transitions, commands refused) or enable (1) a machine",
               [](const std::vector<std::string>& a, const CommandContext& out) {
                   pseq::MachineEntry* e = machineArg(a, out);
                   if(e == 0)
                       return 1;
                   if(a.size() != 3 || (a[2] != "0" && a[2] != "1"))
                   {
                       out.write("usage: seqEnable machine 0|1\n");
                       return 1;
                   }
                   e->machine->setEnabled(a[2] == "1");
                   return 0;
               });
    addCommand(ioc, "seqOverride", "seqOverride machine state [who]",
               "force a machine into a state (its entry actions run); logged with who",
               [](const std::vector<std::string>& a, const CommandContext& out) {
                   pseq::MachineEntry* e = machineArg(a, out);
                   if(e == 0)
                       return 1;
                   if(a.size() < 3 || a.size() > 4)
                   {
                       out.write("usage: seqOverride machine state [who]\n");
                       return 1;
                   }
                   std::string error;
                   const char* user = std::getenv("USER");
                   const std::string who = a.size() > 3 ? a[3] : std::string("shell") + (user ? std::string(" (") + user + ")" : "");
                   if(!e->machine->overrideState(a[2], who, error))
                   {
                       out.write(error + "\n");
                       return 1;
                   }
                   return 0;
               });
    addCommand(ioc, "seqLog", "seqLog machine [lines]",
               "the machine's log: transitions with their trigger and values, refusals, faults",
               [](const std::vector<std::string>& a, const CommandContext& out) {
                   pseq::MachineEntry* e = pseq::Service::instance().find(a.size() > 1 ? a[1] : std::string());
                   if(e == 0)
                   {
                       out.write("usage: seqLog machine [lines]   (seqShow lists the machines)\n");
                       return 1;
                   }
                   const int n = a.size() > 2 ? std::atoi(a[2].c_str()) : 20;
                   const std::vector<std::string> lines = e->machine->logTail(n > 0 ? static_cast<std::size_t>(n) : 20);
                   std::ostringstream o;
                   for(std::size_t i = 0; i < lines.size(); ++i)
                       o << lines[i] << "\n";
                   out.write(o.str());
                   return 0;
               });
    addCommand(ioc, "seqRunShow", "seqRunShow", "the run: state, steps with results, breakpoints, the queue",
               [](const std::vector<std::string>&, const CommandContext& out) {
                   out.write(pseq::Service::instance().runner().show());
                   return 0;
               });
    addCommand(ioc, "seqRun", "seqRun start|pause|resume|step|skip|retry|stop | break|clear|from PATH | "
               "add SEQUENCE [MACROS] | remove ID",
               "run control and the run queue (as RUN:CTRL, QUEUE:ADD, QUEUE:REMOVE)",
               [](const std::vector<std::string>& a, const CommandContext& out) {
                   if(a.size() < 2)
                   {
                       out.write("usage: seqRun start|pause|resume|step|skip|retry|stop | break|clear|from PATH | "
                                 "add SEQUENCE [MACROS] | remove ID\n");
                       return 1;
                   }
                   std::string rest;
                   for(std::size_t i = 2; i < a.size(); ++i)
                       rest += (i > 2 ? " " : "") + a[i];
                   const char* user = std::getenv("USER");
                   const std::string who = std::string("shell") + (user ? std::string(" (") + user + ")" : "");
                   pseq::Runner& r = pseq::Service::instance().runner();
                   std::string error;
                   bool ok;
                   if(a[1] == "add")
                       ok = r.add(rest, who, error);
                   else if(a[1] == "remove")
                       ok = r.remove(rest, error);
                   else
                       ok = r.control(a[1] + (rest.empty() ? "" : " " + rest), who, error);
                   if(!ok)
                       out.write("refused: " + error + "\n");
                   return ok ? 0 : 1;
               });
    // At the shell prompt the IOC is already running, so seqLoad can only
    // explain why it cannot work there.
    addCommand(ioc, "seqLoad", "seqLoad FILE [MACROS]", "load a machine (st.cmd, before iocInit only)",
               [](const std::vector<std::string>&, const CommandContext& out) {
                   out.write("seqLoad: machines are loaded in st.cmd before iocInit (their status records must "
                             "exist when the IOC starts)\n");
                   return 1;
               });
}
#endif

} // namespace

/**
 * @brief The module's registration function, run when the IOC program adds the
 *        module.
 *
 * It registers device supports, gives the IOC the matching .dbd text
 * (module.dbd), and adds the start-up commands st.cmd may use. [&ioc] in the
 * lambdas: they keep a reference to the IOC, which lives as long as the
 * program.
 */
PARAS_MODULE(pseq, APP_VERSION)
{
    std::string dbd;
    for(const Entry& e : kEntries)
    {
        if(!module.deviceSupport(e.name, e.impl))
            return false;
        dbd += std::string("device(") + e.record + ", CONSTANT, " + e.name + ", \"pseq\")\n";
    }
    for(const RunEntry& e : kRunEntries)
    {
        if(!module.deviceSupport(e.name, e.impl))
            return false;
        dbd += std::string("device(") + e.record + ", CONSTANT, " + e.name + ", \"pseqRun\")\n";
    }
    module.dbd(dbd);
    paras::Ioc& ioc = module.ioc();
    if(!ioc.addStartupCommand("seqRunSetup", "seqRunSetup PREFIX IDNAME SEQDIR",
                              [&ioc](const std::vector<std::string>& a) { return seqRunSetup(ioc, a); }))
        return false;
    if(!ioc.addStartupCommand("seqLoad", "seqLoad FILE [MACROS]",
                              [&ioc](const std::vector<std::string>& a) { return seqLoad(ioc, a); }))
        return false;
#if PARAS_SHELL
    addShellCommands(ioc);
#endif
    return true;
}
