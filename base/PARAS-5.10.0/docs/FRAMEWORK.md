<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS-FRAMEWORK

PARAS-FRAMEWORK is PARAS packaged as a framework. You install it once, then
build IOC applications and device-support modules **in your own repositories**,
without editing or rebuilding the PARAS tree. This is how EPICS base works with
IOC applications and support modules.

| | |
|---|---|
| Library | `libparas-framework.a`: IOC core, record and device support, the selected protocol servers (pvAccess and/or Channel Access), OSAL, `paras::Ioc` |
| Headers | `<prefix>/include/paras/` (`#include <paras/ParasFramework.h>`) |
| pkg-config | `paras-framework` (`--cflags`, `--libs`, `--modversion`, variables `protocols`, `os`, `dbddir`) |
| Programs | `paras-ioc` (the standard IOC, like `softIoc`) and the `paras-*` client tools |
| Also installed | `libParasClient.a` (client library), `share/paras/dbd/parasSupport.dbd`, `share/paras/examples/` |

## 1. Build and install

```sh
make OS=LINUX PARAS_CONFIG=config/ca_pva.config install PREFIX=/opt/paras-framework
export PKG_CONFIG_PATH=/opt/paras-framework/lib/pkgconfig
export PATH=/opt/paras-framework/bin:$PATH
pkg-config --modversion paras-framework          # 4.9.0
```

* `PREFIX` defaults to `/usr/local`. `DESTDIR` is supported for packaging.
* The installed framework has the protocols, records and device supports of
  the configuration it was built with (`pkg-config --variable=protocols
  paras-framework`, and `paras_config.h`).
* `make framework` builds the library and `paras-ioc` without installing.
  `make test-framework` installs into a scratch prefix, builds the examples
  outside the tree and checks them over PVA and CA. It is also part of
  `make test` on Linux for builds with both protocols.

## 2. The standard IOC: `paras-ioc`

```sh
paras-ioc -m "P=LINAC:CAV1:" cavity.db -m "P=LINAC:CAV2:" cavity.db
paras-ioc --no-shell -d mymodule.dbd site.db            # daemon (stop with SIGTERM)
```

* `-m` sets the macros for the database files that follow it.
* In a database, `$(P)` and `${P}` are substituted; `$(P=default)` supplies a
  default value.
* An undefined macro with no default is an error, so the file and line are reported.
* Ports come from the EPICS environment variables (`EPICS_PVA_SERVER_PORT`,
  `EPICS_CA_SERVER_PORT`, ...).

## 3. Your own IOC application: `paras::Ioc`

```cpp
#include <paras/ParasFramework.h>
PARAS_USE_MODULE(sinegen);                         // a support module (section 4)

int main()
{
    paras::Ioc ioc;                                // ports from EPICS_* environment
    ioc.addModule(PARAS_MODULE_REF(sinegen));      // device support from the module
    ioc.loadDatabase("linac.db", "P=LINAC:CAV1:,G=G1");
    ioc.loadDatabase("linac.db", "P=LINAC:CAV2:,G=G2");
    if(!ioc.start()) return 1;                     // = EPICS iocInit
    return ioc.run();                              // IOC shell; returns on exit / Ctrl+C
}
```

```sh
g++ -o linac-ioc main.cpp libsinegen.a $(pkg-config --cflags --libs paras-framework)
```

Calls are made in the EPICS order:

1. **Device support:** `addModule()`, `loadDbd()`. The framework's own
   mappings ("Soft Channel", "Raw Soft Channel", "stream", "Modbus TCP", ...)
   are loaded automatically.
2. **Databases:** `loadDatabase()`, `loadDatabaseText()`. These accumulate.
3. **Start:** `start()` initializes every record once and opens the servers.
   `run()` serves the shell until shutdown. `stop()` stops the IOC.

Also available:

* `ioc.shellCommands().add(...)` adds your own shell commands (example in
  `examples/framework/linac-ioc`).
* `ioc.core()`, `ioc.database()` and `ioc.monitors()` give access to the IOC
  core, the record database and the monitor fan-out.
* `paras::iocMain(argc, argv, setup)` gives a full `paras-ioc` command line
  in your own program. `setup(Ioc&)` runs before the databases are loaded,
  so you can add modules there.
* On FreeRTOS and uC/OS-III, start the scheduler as in
  `Demo/CAPVAServerDemo`, then call `start()` and `run()` from a task once
  the network is up.

## 4. Support modules (device support out of the tree)

A module is a static library that implements `DeviceSupport` (the EPICS DSET
equivalent, see `DeviceSupport.h`) and registers itself in one place:

```cpp
#include <paras/ParasFramework.h>
class DevSineAi : public DeviceSupport { /* initRecord, read, ... */ };
static DevSineAi s_sineAi;                        // static lifetime

PARAS_MODULE(sinegen, "1.0.0")
{
    module.deviceSupport("devSineGenAi", &s_sineAi);
    module.dbd("device(ai, CONSTANT, devSineGenAi, \"Sine Generator\")");
    return true;
}
```

Records then use it with `field(DTYP, "Sine Generator")`.

* The registration is an explicit call (`ioc.addModule(PARAS_MODULE_REF(name))`),
  not a static constructor. It therefore works with static libraries (no
  `--whole-archive`) and on every RTOS port.
* A module records the framework version it was built with. `addModule()`
  refuses a module built for a different MAJOR version.
* Instead of `module.dbd(...)`, a module can ship a `.dbd` file that the
  application loads with `loadDbd()` or `paras-ioc -d`.
* Modules add device support for the record types PARAS has. New record
  types in a module are not supported yet.

`share/paras/examples/` contains:

* `sinegen-module` and `linac-ioc`: the smallest module and an application
  that uses it.
* `psu-support-app`: a complete external project laid out like an EPICS
  application, for a TCP power supply. It has a support module with an OSAL
  driver, `SCAN "I/O Intr"`, device alarms and a module shell command; an
  IOC with its own command-line option; a start script, a simulator and an
  end-to-end test (`make test`). Copy it as the template for a new device.

All of them build with a Makefile that uses only `pkg-config`.

## 5. API stability

| Headers | Promise |
|---|---|
| `ParasFramework.h`, `ParasIoc.h`, `ParasModule.h`, `DeviceSupport.h`, `RecordSupport.h` | Public API. Incompatible changes only in a new MAJOR version, with deprecation in the MINOR versions before. |
| Other installed headers (`PVRecord.h`, `PVValue.h`, ...) | Needed to implement device support. They may change in a MINOR version; such changes are listed in `CHANGELOG.md`. |
| Version checks | `PARAS_VERSION`, `PARAS_VERSION_MAJOR/MINOR/PATCH`, `PARAS_FRAMEWORK_VERSION_AT_LEAST(4, 8, 0)` |

A module or application must be rebuilt after a framework upgrade, because
the libraries are static.

## 6. Status

* **Tested on Linux:** CA+PVA, PVA-only and CA-only builds;
  `make test-framework` builds the module and application out of the tree
  and checks them over both protocols.
* **RTOS:** `make OS=<RTOS> framework-lib` builds the library for an RTOS
  target together with that target's kernel/BSP objects. The `paras::Ioc`
  code compiles for every OSAL target, but it has not yet been run on an
  RTOS.
* **Not yet:** shared libraries, record types in modules, and module
  dependencies (one module using another).
