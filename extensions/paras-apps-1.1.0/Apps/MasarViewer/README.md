<p align="center"><img src="../../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# MasarViewer (ParasQt, Qt 5.15 / Qt 6)

The MASAR Viewer (machine snapshot, archiving and retrieve) on the PARAS
archive service. Same layout and functions as the EPICS MASAR Viewer; all
calls go to `paras-archive-service` through `ParasArchiveClient`
(`tools/masar/qt` of the paras-archiver project), so the viewer works with any archive backend
(chunks, PostgreSQL, Redis, MongoDB, files) and never opens the database.

```
make -C /path/to/paras-archiver                  # libParasArchiveClient.a
# configure/RELEASE.pri: PARAS_ARCHIVER = /path/to/paras-archiver
# (default: paras-archiver next to PARAS). Without it MasarViewer is left out.
mkdir -p build && cd build                       # in the paras-apps package
qmake ../paras-apps.pro && make -j"$(nproc)"      # PARAS: configure/RELEASE.pri
../bin/MasarViewer --service PARAS:ARCHIVE
```

The service is found with the `EPICS_PVA_*` environment.

| Control | What it does | Service call |
|---|---|---|
| System, Config Filter, Select Config(s) | configs (`masar.groups` with `system`, `description`) | `listGroups system= pattern=` |
| Snapshot Desc, Author, time range, Select Snapshot(s) | snapshots of the selected configs (globs; save time) | `listSnapshots name= comment= author= start= end=` |
| Display Snapshot(s), double-click, search by ID | a tab per snapshot: saved value, alarm, time stamp | `retrieveSnapshot id=` |
| Save Machine Snapshot ... | description under 80 characters; the latest archived value of every PV of the config | `saveSnapshot group= comment=` |
| Restore Machine | writes the visible PVs not ticked *Not Restore*, with put completion; result per PV | (client puts) |
| Compare Live Machine | live value and difference per PV (largest element difference for waveforms) | (client gets) |
| Compare Snapshots... | Ctrl+click two or more snapshots: one column each, largest difference | `retrieveSnapshot` |
| Export Snapshot to File ... | CSV (value as JSON) or JSON | |
| Ramping Machine... | numeric scalars from live to saved in N steps at an interval; the rest at the last step | (client puts) |
| PV Search (Ctrl+F) | `*`, `?`, `[m-n]`, `[!set]`; searching again refines; an empty pattern shows all | |

Notes:
- Calls run in the GUI thread with a wait cursor; snapshots of thousands of
  PVs or long ramps hold the window meanwhile.
- MASAR saved the live machine; PARAS saves the archive's latest values (the
  archiver records every change, so they are the live values unless a PV is
  disconnected, which the snapshot then lists as missing).
- Compiled here only against Qt stand-in headers (`make check-masar-viewer` in paras-archiver/ArchiverApp);
  first build with your Qt may need small fixes.
