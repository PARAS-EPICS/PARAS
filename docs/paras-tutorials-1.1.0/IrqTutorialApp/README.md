<p align="center"><img src="../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS get-started tutorial: interrupt-driven record

A Linux kernel module raises an interrupt; PARAS reads the value captured in
the interrupt handler and publishes it over PV Access.

| File | Role |
|---|---|
| `kernel/parasirq.c`, `kernel/parasirq.h`, `kernel/Makefile` | Kernel module: `/dev/parasirq`, one sample per interrupt (hrtimer by default, or a real line with `irq=<n>`) |
| `src/DevIrqKernel.h/.cpp` | Device support `"Kernel IRQ"`: reader thread, `poll()`, `scanIoRequest()` |
| `src/IrqInRecordSupport.h/.cpp` | Record type `irqin`: NTScalar plus `irq.count`, `irq.missed`, `irq.rate`; limit and missed-interrupt alarms |
| `src/IrqTutorialModule.cpp` | Support module: adds record type `irqin` and the `"Kernel IRQ"` device support to the IOC (`module.recordType`, `module.deviceSupport`) |
| `src/IrqTutorialMain.cpp`, `src/IrqTutorialSupport.dbd` | The IOC program and its `device()` line |
| `Db/irq_tutorial.db` | One `irqin` record, `SCAN "I/O Intr"` |
| `tools/fake_parasirq.py` | Stand-in for the module (FIFO) when you cannot load modules |

Quick start (from the TOP, `paras-tutorials`):

    make                                            # IOC, library, dbd, db
    make -C IrqTutorialApp/kernel && sudo insmod IrqTutorialApp/kernel/parasirq.ko
    cd iocBoot/iocIrqTutorial && ../../bin/LINUX/IrqTutorial st.cmd
    pvxmonitor TUT:IRQ:VALUE        # from another terminal

Without the kernel module:

    python3 IrqTutorialApp/tools/fake_parasirq.py &
    # st.cmd: dbLoadRecords("$(TOP)/db/irq_tutorial.db", "INP=/tmp/parasirq")

The full walkthrough is in the "PARAS Get Started: Interrupt-Driven Records"
tutorial (`../docs/PARAS Get Started Interrupt-Driven Records.docx`); since PARAS 5.0.0 the tutorial is this App instead of `Demo/IrqTutorial`
in the core, and the `irqin` record type comes from the App's module instead
of `PARAS_RECORD_IRQIN=y`.

Licences: the IOC code is PARAS-licensed; the kernel module in `kernel/` is
GPL-2.0 (required for a Linux module), and `kernel/parasirq.h`, shared with
the IOC, is GPL-2.0 WITH Linux-syscall-note, which allows user programs to
use it. See `../THIRD_PARTY_NOTICES.md`.
