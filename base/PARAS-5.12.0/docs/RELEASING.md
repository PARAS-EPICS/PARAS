<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# Versions and releases

## Version numbers

PARAS uses [Semantic Versioning](https://semver.org): **MAJOR.MINOR.PATCH**.

| Part | Increase when | Examples |
| --- | --- | --- |
| MAJOR | existing users must change something: client-visible behaviour changes, a database, start-up script or configuration stops working, a public interface changes | PVA monitors adopting MDEL/ADEL (2.0.0) |
| MINOR | new features that break nothing | a new record type, protocol, shell command, configuration option |
| PATCH | fixes only, no new features | a wrong limit, a crash, a protocol detail |

A MINOR or MAJOR increase resets the parts after it (2.1.3 -> 2.2.0 -> 3.0.0).

## One source of truth

- `VERSION` (top of the tree) holds the number, nothing else.
- The build writes it into `paras_config.h` as `PARAS_VERSION`
  (`"2.0.0"`), `PARAS_VERSION_MAJOR/MINOR/PATCH`, and `PARAS_VERSION_TEXT`
  (`"2.0.0 (protocols: PVA CA)"`), so every IOC knows its version.
- The IOC shell's `version` command prints it; `make version` prints the
  tree's version.

Never write a version number anywhere else by hand.

## Changelog

`CHANGELOG.md` holds every version, newest first, each dated, with
**Added**, **Changed** (including behaviour changes users must know about),
**Fixed**, and where useful **Known limitations**. A change is recorded under
**Unreleased** in the same commit that makes it; a release turns that section
into the new version.

## Making a release

1. Decide the number from the Unreleased notes (any Changed entry that
   breaks users means MAJOR).
2. Update `VERSION`; rename `[Unreleased]` in `CHANGELOG.md` to
   `[x.y.z] - YYYY-MM-DD` and start a new empty `[Unreleased]`.
3. Run the full checks: `make OS=LINUX test` for PVA only, CA only
   (`PARAS_CONFIG=config/ca.config`) and both
   (`PARAS_CONFIG=config/ca_pva.config`), and `make OS=LINUX check-configs` (which also runs `check-osal`: code built
   into an RTOS image may reach the OS only through the OSAL).
4. Licences: `make check-licenses` must pass (it runs as part of
   `check-configs` and `make dist`): every file of this tree is
   `LicenseRef-PARAS`, and nothing here downloads third-party code. New
   source files get their SPDX line with `tools/check_licenses.py --fix`.
   A new or updated dependency goes into paras-thirdparty (its
   `THIRD_PARTY_NOTICES.md` and `licenses/`; `make check` there) with its own
   release. Board releases go out with the `notices/` folder that
   `zynqmp-bootbin` writes; application TOPs with their `make dist` archive.
5. Create the archive: `make dist` writes `PARAS-x.y.z.tar.gz`. An upgrade
   patch is named after both versions: `PARAS-a.b.c-to-x.y.z.patch`.
6. With git: commit, then tag `vx.y.z`.

## Archive names

Release archives and patches carry the version
(`PARAS-2.0.0.tar.gz`, `PARAS-1.0.0-to-2.0.0.patch`). Archives without a
version in their name are development snapshots, not releases.
