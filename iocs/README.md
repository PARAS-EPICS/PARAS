# iocs/

One TOP per machine area, as EPICS sites keep `iocs/`.

* `paras-testioc-1.1.0`: the board bring-up / test IOC (released package).
* `rfq/`, `llrf/`, `timing/`, `vacuum/`: starter TOPs made by
  `makeApp.py -t ioc` (one IOC with example records). Replace the example
  db and add Apps; they are yours, not packages, and go into your own git.

New one: `python3 ../base/current/tools/makeApp.py -t ioc NAME NAME` (in this
folder). It finds `../RELEASE.site` by itself and writes `NAME/BUILD-COMMANDS.txt`.
