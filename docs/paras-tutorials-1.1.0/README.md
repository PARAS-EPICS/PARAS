<p align="center"><img src="docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# paras-tutorials

The PARAS tutorials that come with a Linux kernel module, as Apps of their
own TOP (like paras-gateway and paras-archiver), built against the PARAS core
named in `configure/RELEASE` (or `configure/RELEASE.local`).

| App | Tutorial | Kernel module |
|---|---|---|
| `IrqTutorialApp` | Interrupt-driven record: the record type `irqin` (added by the App's support module) and DTYP `"Kernel IRQ"` | `kernel/parasirq.ko` (`/dev/parasirq`) |
| `DmaTutorialApp` | DMA frames with an interrupt into an `ndarray` (CAM) record, DTYP `"Kernel DMA"` | `kernel/parasdma.ko` (`/dev/parasdma`) |

## Build and run

    make                         # bin/LINUX/IrqTutorial, bin/LINUX/DmaTutorial, dbd/, db/
    make -C IrqTutorialApp/kernel && sudo insmod IrqTutorialApp/kernel/parasirq.ko
    cd iocBoot/iocIrqTutorial && ../../bin/LINUX/IrqTutorial st.cmd

Each App's README has the full steps. Without kernel modules: the IRQ
tutorial has a FIFO stand-in (`IrqTutorialApp/tools/fake_parasirq.py`), the
DMA tutorial an in-process simulation of the ring (`INP=sim`).

`make test` runs both tutorials end to end without kernel modules
(`tests/tutorials_test.py`). `make dist` makes a deployable archive.

## Requirements

PARAS core 5.0.0 or later (record types from support modules,
`ModuleRegistrar::recordType`), built for Linux with PVA.

## License

The IOC code is under the PARAS Software License Agreement
([LICENSE](LICENSE), holders in [COPYRIGHT](COPYRIGHT); SPDX
`LicenseRef-PARAS`). The kernel modules in `*App/kernel/` are GPL-2.0, as
Linux requires; their headers, which the IOCs include, are GPL-2.0 WITH
Linux-syscall-note. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
`make check-licenses` checks the licence line of every file.
