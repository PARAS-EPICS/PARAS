<p align="center"><img src="base/current/docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS site

Every PARAS package, arranged as an EPICS site is (base, extensions,
support modules, IOCs), with one file, `RELEASE.site`, that tells every
package where the others are. `VERSIONS.txt` lists what is in it.

```
paras/
├── setup.sh, RELEASE.site       run setup.sh once: writes RELEASE.site (absolute paths)
├── BUILD-COMMANDS.txt           the order to build everything in
├── base/                        PARAS core            (≈ EPICS base); base/current -> the version in use
├── thirdparty/                  paras-thirdparty      (board platforms, Mbed TLS, vendor boot files)
├── extensions/                  paras-apps (GUIs + sims), paras-gateway, paras-archiver (paras-sim: kept out of git)
├── support/                     paras-sequencer; your driver / record-support TOPs
├── iocs/                        paras-testioc; rfq, llrf, timing, vacuum (starter TOPs)
└── docs/                        tutorials, examples and the PARAS guides (.docx)
```

Every package folder has a `BUILD-COMMANDS.txt` with its own build, run and
test commands, written for this layout.

## Guides

| Document (Word) | For |
|---|---|
| `docs/PARAS_Philosophy_and_Architecture.docx` | everyone, no programming: why PARAS is built this way, how it fits together, where it stands |
| `docs/PARAS_Application_Developer_Guide.docx` | IOC developers: databases, records, device support, drivers, record types, boards, GUIs, archiver, sequencer |
| `docs/PARAS_5_tutorial_from_scratch_to_a_secure_BZ10V2_IOC.docx` | step by step: from an empty folder to a Secure PVA IOC on the BZ10V2 |
| `docs/paras-tutorials-1.1.0/docs/PARAS Get Started Interrupt-Driven Records.docx` | an interrupt-driven record: Linux kernel module, device support, record type |

## Start

```bash
git clone https://github.com/PARAS-EPICS/PARAS.git paras   # or: tar xzf paras-site-<version>.tar.gz
cd paras
./setup.sh
cat BUILD-COMMANDS.txt
```

## API documentation (Doxygen)

Every file, class and function of the site is commented in Doxygen style
(rules: `base/current/docs/COMMENTING.md`). With doxygen installed
(`sudo apt install doxygen graphviz`):

```bash
tools/api-docs.sh                  # every package: build/api-docs/index.html
make -C base/current docs-api      # PARAS base only: build/docs/api/html
make -C support/bpm docs-api       # any TOP
```

CI builds the same pages on every push (artifact `paras-api-docs`).

## CI/CD

Every push and pull request runs `.github/workflows/ci.yml` on Linux:
`tools/ci.sh build` (setup.sh, every package built as its BUILD-COMMANDS.txt
says, with its tests), `tools/ci.sh core-tests` (PARAS base test suite) and
the API documentation with the commenting rules (`tools/api-docs.sh`).
A tag `v<version>` also makes `paras-site-<version>.tar.gz` and
`paras-api-docs-<version>.tar.gz` and a GitHub release with them. The same checks by hand: `tools/ci.sh build`.

## Rules of the site

* **One RELEASE.site.** PARAS, paras-thirdparty and the packages are named
  only there. Change a version: unpack it beside the old one (or move
  `base/current`), run `./setup.sh`, rebuild.
* **New IOC or support TOP:** `python3 base/current/tools/makeApp.py -t ioc NAME iocs/NAME`
  (`-t app`, `-t driver` for support in `support/`). It finds `RELEASE.site` by
  itself and writes the TOP's `BUILD-COMMANDS.txt`.
* **Support modules** of a TOP are what its own `configure/RELEASE` names
  (`SEQ = $(PSEQ)`, `LLRF = /paras/support/llrfSupport`), never the whole site.
* **Build order** after a PARAS change: base (done by the TOPs themselves),
  support, iocs, extensions (paras-apps links the PARAS client statically).
* **Board keys** stay out of the site and out of git: `iocBoot/<ioc>/id/` (ignored
  by every TOP's `.gitignore`) or only on the SD card.
* **Site overrides** that are not in a package: `configure/RELEASE.local` of a
  TOP. setup.sh writes it for TOPs made before PARAS 5.9.0 and never
  overwrites one it did not write.
