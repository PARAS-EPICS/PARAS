<p align="center"><img src="docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# paras-apps 1.1.0 — PARAS Qt applications

The operator applications of PARAS and the ParasQt libraries they share, in
one package that is released on its own. A change to an application is a new
paras-apps version and never a new PARAS version. PARAS (from 5.7.0) no longer
contains them.

paras-apps is built **on** PARAS, the way an EPICS extension is built on EPICS
base: `configure/RELEASE.pri` names the PARAS to use, and every program links
that PARAS's client library (PVA, Secure PVA and CA, as PARAS was built).

```
paras-apps/
  configure/      RELEASE.pri (PARAS = ...), CONFIG.pri, LIB.pri, APP.pri
  ParasQt/        Core, Widgets, Linac: library sources
  Apps/           LlrfControl  LlrfPanel  RFControl  RFControlOperator  RunManager
                  SteererPanel  TIFRLinac  MasarViewer  LEHIPA (see below)
  Examples/       PVBindingDemo  MultiKeyDemo
  sims/           simulators: one PARAS TOP, one IOC per GUI (llrfsim, simioc)
  Tests/          stub checks, PV checks, the LlrfControl GUI test
  tools/deploy.sh bundle programs + Qt for machines without Qt
  lib/            built: libParasQtCore.a, libParasQtLinac.a
  bin/            built: one program per application
  docs/           ParasQt.md (library guide), images
```

## Needs

* PARAS 5.6.4 or later, built for Linux (its `lib/LINUX/libparas-client.a`,
  `libparas-core.a` and `include/`), as a source tree or an install.
* OpenSSL (libssl, libcrypto) when PARAS was built with Secure PVA: linked from
  `cfg/LINUX.mk` of PARAS, and taken from the target machine when deployed.
* Qt 5 with qmake (Core, Gui, Widgets; tested with 5.15), on the build machine only.
* For MasarViewer: paras-archiver built (`lib/LINUX/libParasArchiveClient.a`).

## Build

```bash
cd extensions/paras-apps-1.1.1          # in a PARAS site (setup.sh wrote configure/RELEASE.local.pri)
# elsewhere: tar xzf paras-apps-1.1.1.tar.gz && cd paras-apps-1.1.1
#           vi configure/RELEASE.pri    # PARAS = /path/to/base/current
mkdir -p build && cd build
qmake ../paras-apps.pro && make -j"$(nproc)"      # CentOS: qmake-qt5
ls ../lib ../bin
```

`PARAS` can also be given without editing the file: `qmake PARAS=/path ...`,
the environment variable `PARAS`, or a `configure/RELEASE.local.pri` (not in
the release, for your site). The build folder can be anywhere; `lib/` and
`bin/` are always those of the package.

qmake leaves MasarViewer out, with a message, when paras-archiver is not
built. LEHIPA is kept but not built: it needs `TableWidget::pageCount()` and
`pageChanged()`, which ParasQt/Linac does not have yet.

Build one application (and the libraries it needs) only:
`make sub-Apps-LlrfControl-LlrfControl-pro`.

## Run on the build machine

```bash
export EPICS_PVA_ADDR_LIST=<IOC addresses> EPICS_PVA_AUTO_ADDR_LIST=NO
bin/LlrfControl                         # config: Apps/LlrfControl/config
bin/RFControl Apps/RFControl/config
bin/RunManager --config Apps/RunManager/runmanager.ini
```

Each application's README (`Apps/<App>/README.md`) has its options and
configuration. To try a GUI without hardware, start its simulator from
`sims/` (one PARAS TOP; PARAS from the same `configure/RELEASE.pri`):

```bash
make -C sims
cd sims/iocBoot/iocllrfsim && ../../bin/LINUX/llrfsim st.cmd      # LlrfControl
#  ioctifrlinac, ioclehipa, iocrfcontrol, iocsteerer, iocsys9100, iocrunmanager: ../../bin/LINUX/simioc st.cmd
```

`sims/README.md` lists which IOC belongs to which GUI.

## Deploy to machines without Qt

```bash
tools/deploy.sh -o /opt/paras-apps                # every program in bin/
tools/deploy.sh -o /opt/llrf LlrfControl RunManager   # only some
tools/deploy.sh --tar -o paras-apps-deploy        # and a .tar.gz to copy
```

The result runs on a Linux machine with no Qt installed:

```
/opt/paras-apps/
  LlrfControl/   LlrfControl  config/  qt.conf      (one folder per program)
  RFControl/     RFControl    config/  qt.conf
  ...
  lib/           Qt libraries and what they need (ICU, xcb-*, harfbuzz, ...)
  plugins/       platforms/ (xcb), xcbglintegrations/, imageformats/, ...
  notices/       licence texts of everything bundled; shown by the PARAS badge
  README.txt     what the target needs, e.g. glibc 2.28 or later
```

Each program finds `lib/` through its run path (`$ORIGIN/../lib`, set when
it is linked) and `plugins/` through the `qt.conf` beside it. The machine
still needs what every Linux desktop has: glibc, X11 (libX11, libxcb),
fontconfig and fonts, and OpenGL (Mesa or the vendor driver).

**Deploy on the oldest Linux the programs must run on** (e.g. build and
deploy on CentOS 8 for CentOS 8 and newer): the bundled libraries need that
machine's glibc or newer. `README.txt` states the glibc version needed.

Without `-q`, deploy.sh uses the Qt of `qmake-qt5` or `qmake` on the PATH; give
`-q /path/to/qmake` if the programs were built with another Qt. `--no-qt`
copies only the programs and their configuration, for machines with Qt 5.

### LlrfControl for operators

The operators get the program and the packed configuration only:

```bash
bin/LlrfControl --pack Apps/LlrfControl/config     # engineer, after testing
mkdir -p build-operator && cd build-operator
qmake CONFIG+=llrf_binary_only ../paras-apps.pro && make -j"$(nproc)" && cd ..
tools/deploy.sh --operator -o /opt/llrf LlrfControl
```

`--operator` refuses the engineers' build of LlrfControl, ships
`config/llrfcontrol.bin` without the text files, and leaves out the README.

## Tests

See `Tests/README.md`: compile checks against a Qt stand-in (no Qt needed),
the PV checks of LlrfControl and RunManager against their soft IOCs, and the
LlrfControl GUI test (`qmake ../paras-apps.pro CONFIG+=tests`).

## Other packages that use paras-apps

paras-gateway (1.2.2 or later) generates its TIFR gateway db from
`Apps/TIFRLinac/tifrlinac.ini`, and paras-archiver (1.2.2 or later)
compile-checks `Apps/MasarViewer`. Both find this package through
`PARAS_APPS` in their `configure/CONFIG_SITE` (default `../paras-apps`, else
the newest `../paras-apps-<version>`). paras-apps finds paras-archiver the same
way (`PARAS_ARCHIVER` in `configure/RELEASE.pri`, default next to PARAS).

## Licence

PARAS licence (`LICENSE`, `COPYRIGHT`). Qt is used under the GNU LGPL
version 3, linked dynamically; a deployed folder carries the licence texts of
everything it bundles in `notices/`.
