<p align="center"><img src="docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# paras-tutorials: licences

| Part | Licence | Notes |
|---|---|---|
| IOC code (`*App/src`, `*App/Db`, `iocBoot`, `tests`, `tools`) | PARAS licence (`LicenseRef-PARAS`) | |
| Kernel modules `IrqTutorialApp/kernel/parasirq.c`, `DmaTutorialApp/kernel/parasdma.c` and their `Makefile` | GPL-2.0 (`licenses/GPL-2.0.txt`) | A Linux kernel module must be GPL-compatible to use the kernel's interfaces |
| Module headers `parasirq.h`, `parasdma.h` | GPL-2.0 WITH Linux-syscall-note | The syscall note lets user programs (the IOCs) include them without becoming GPL |
| PARAS core (linked statically into the IOCs) | PARAS licence | `make dist` puts the core's notices into `notices/paras/` |

All of this code was written for PARAS (BARC, DAE); the GPL applies to the
kernel modules because of Linux, not because third-party code is included.
When you give someone a kernel module binary (`.ko`), give them its source
(`*App/kernel/`) as well, as the GPL asks.
