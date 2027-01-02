/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_FRAMEWORK_MODULE_H
#define PARAS_FRAMEWORK_MODULE_H
/**
 * @file ParasModule.h
 * @brief PARAS-FRAMEWORK support modules.
 *
 * A support module is a library built OUTSIDE the PARAS tree (its own
 * repository) that adds device support to an IOC, like an EPICS support
 * module. It is linked into the application and added with one call:
 *
 *     // mydevice.cpp, in the module
 *     #include \<paras/ParasModule.h>
 *     class DevMyAi : public DeviceSupport { ... };
 *     static DevMyAi s_myAi;
 *
 *     PARAS_MODULE(mydevice, "1.0.0")
 *     {
 *         module.deviceSupport("devMyAi", &s_myAi);
 *         module.dbd("device(ai, CONSTANT, devMyAi, \"My Device\")");
 *         return true;
 *     }
 *
 *     // the IOC application
 *     PARAS_USE_MODULE(mydevice);
 *     ...
 *     ioc.addModule(PARAS_MODULE_REF(mydevice));
 *
 * deviceSupport() publishes an implementation under a name (as the built-in
 * devAiSoft is); dbd() maps (record type, DTYP) to it, exactly as a line of
 * a .dbd file. A module may instead ship a .dbd file that the application
 * loads with Ioc::loadDbd(). Implementations must live as long as the IOC
 * (static objects): the registries keep plain pointers.
 *
 * The registration is an explicit call, not a static constructor, so it works
 * with static libraries (no --whole-archive) and on every RTOS port.
 *
 * Record types: a module adds device support for the record types PARAS
 * already has (ai, ao, bi, bo, longin, longout, mbbi, mbbo, ...,
 * waveform, ndarray), and may add record types of its own with
 * recordType(): the function that builds the record's PV structure (as
 * PVRecordFactory::registerRecordType) and its record support (as the
 * built-in AiRecordSupport). Register the record type before the device
 * support for it; records of the type can then be loaded from .db files.
 *     static MyRecordSupport s_myRec;
 *     module.recordType("myrec", &MyRecordSupport::createRecord, &s_myRec);
 *     module.deviceSupport("devMyRec", &s_myDev);
 *     module.dbd("device(myrec, CONSTANT, devMyRec, \"My Device\")");
 */
#include <string>
#include <vector>

class DeviceSupport;
class RecordSupport;
struct PVRecord;
struct DBRecordDef;

namespace paras {

class Ioc;

/* What a module's registration function gets. */
/**
 * @brief What a module's registration function receives as `module`: the calls
 *        that add things to the IOC (recordType, deviceSupport, dbd, and ioc()
 *        for start-up commands).
 *
 * Every call returns false on a problem (a duplicate name, say) so the
 * registration can stop at once.
 */
class ModuleRegistrar
{
public:
    /**
     * @brief Publish device-support implementation `name` (the third field of a
     *        DBD device() line).
     *
     * False if the name is taken.
     */
    bool deviceSupport(const std::string& name, DeviceSupport* implementation);
    /**
     * @brief Add record type `name`: `create` builds the PV structure of a
     *        record of this type, `support` processes it.
     *
     * False if the type exists.
     */
    typedef bool (*RecordCreateFunction)(const DBRecordDef& def, PVRecord& record);
    bool recordType(const std::string& name, RecordCreateFunction create, RecordSupport* support);
    /**
     * @brief Same, with the type's own field names, space-separated ("KX KY
     *        XOFF").
     *
     * The common fields (DESC, SCAN, DTYP, INP, ... and the ai-style display
     * and limit fields when the type uses createAnalogScalar) must be listed
     * too if the type has them; dbCommon is added. A .db that sets a field not
     * in the list then fails to load, as in EPICS. Without a list the type's
     * fields are not checked.
     */
    bool recordType(const std::string& name, RecordCreateFunction create, RecordSupport* support,
                    const char* fields);
    /**
     * @brief DBD text with device() lines; loaded after the registration
     *        function returns true.
     *
     * May be called several times.
     */
    void dbd(const std::string& text);
    /**
     * @brief The IOC the module is added to (configuration, shell commands,
     *        ...).
     */
    Ioc& ioc() { return ioc_; }

    /** @brief Used by the framework. */
    ModuleRegistrar(Ioc& ioc, const std::string& moduleName);
    /** @brief The DBD texts the module added. */
    const std::vector<std::string>& dbdTexts() const { return dbd_; }
    /** @brief False when the module failed to register something. */
    bool ok() const { return ok_; }

private:
    Ioc& ioc_;
    std::string module_;
    std::vector<std::string> dbd_;
    bool ok_;
};

/** @brief Description of a module (returned by PARAS_MODULE_REF(name)). */
struct Module
{
    const char* name;
    const char* version;
    /** @brief Framework version the module was built against ("4.8.0"). */
    const char* frameworkVersion;
    bool (*registerFunction)(ModuleRegistrar& module);
};

} // namespace paras

#define PARAS_MODULE_STR_(x) #x
#define PARAS_MODULE_STR(x) PARAS_MODULE_STR_(x)

/**
 * @brief Define module NAME (a C identifier).
 *
 * The block that follows is the registration function; it has a
 * `paras::ModuleRegistrar& module` parameter and returns true on success.
 */
#define PARAS_MODULE(NAME, VERSION)                                                     \
    static bool paras_module_register_##NAME(::paras::ModuleRegistrar& module);          \
    extern "C" const ::paras::Module* paras_module_##NAME()                             \
    {                                                                                   \
        static const ::paras::Module m = { #NAME, VERSION, PARAS_FRAMEWORK_BUILT_WITH,  \
                                           &paras_module_register_##NAME };             \
        return &m;                                                                      \
    }                                                                                   \
    static bool paras_module_register_##NAME(::paras::ModuleRegistrar& module)

/** @brief In the application: declare a module defined in a linked library. */
#define PARAS_USE_MODULE(NAME) extern "C" const ::paras::Module* paras_module_##NAME()

/** @brief The module's description, for Ioc::addModule(). */
#define PARAS_MODULE_REF(NAME) (*paras_module_##NAME())

#ifndef PARAS_FRAMEWORK_BUILT_WITH
#include "paras_config.h"
#define PARAS_FRAMEWORK_BUILT_WITH PARAS_VERSION
#endif

#endif // PARAS_FRAMEWORK_MODULE_H
