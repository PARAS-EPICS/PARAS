<p align="center"><img src="../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS tutorial part 2: DMA frames with an interrupt, into a CAM record

A kernel module fills a ring of frame buffers by "DMA" and raises a
completion interrupt per frame; PARAS maps the ring and publishes each frame
as an NTNDArray (CAM) record.

| File | Role |
|---|---|
| `kernel/parasdma.c`, `kernel/parasdma.h`, `kernel/Makefile` | Kernel module `/dev/parasdma`: ring of `nslots` 16-bit images, DMA engine (timer + work item), completion handler, `mmap`/`read`/`poll`/`ioctl` |
| `src/DmaSource.h/.cpp` | Ring access: `/dev/parasdma`, or `@sim` (same rules, in-process) |
| `src/DevDmaKernel.h/.cpp` | Device support `"Kernel DMA"` for `ndarray` records |
| `src/DmaTutorialModule.cpp`, `src/DmaTutorialMain.cpp`, `src/DmaTutorialSupport.dbd` | Support module (`"Kernel DMA"`), the IOC program and its `device()` line |
| `Db/dma_tutorial.db` | `TUT:DMA:IMAGE`, 640x480 USHORT (16-bit), `SCAN "I/O Intr"` |
| `Db/dma_tutorial_8bit.db` | the same record with UCHAR (8-bit) pixels, for 8-bit viewers such as QEFramework 3.7.x |

Quick start (from the TOP, `paras-tutorials`):

    make
    make -C DmaTutorialApp/kernel && sudo insmod DmaTutorialApp/kernel/parasdma.ko
    cd iocBoot/iocDmaTutorial && ../../bin/LINUX/DmaTutorial st.cmd
    pvxmonitor -r 'field(uniqueId,timeStamp,attribute)' TUT:DMA:IMAGE

Module options: `width`, `height` (default 640x480), `nslots` (8),
`period_ms` (100), `bpp` (2 = 16-bit, 1 = 8-bit). Without the module, load
the database with `INP=sim`, `INP=sim:<ms>` or `INP=sim:<ms>:8` in st.cmd.

For QEFramework 3.7.x, which displays only 8-bit images:

    sudo insmod DmaTutorialApp/kernel/parasdma.ko bpp=1
    # st.cmd: dbLoadRecords("$(TOP)/db/dma_tutorial_8bit.db", "INP=/dev/parasdma")

Frame accounting: every missing `uniqueId` is counted either as `Overruns`
(lost in the kernel because the ring was full) or `Skipped` (superseded in
PARAS before the record processed). `IntegrityErrors` counts images that do
not match their descriptor.

Licences: the IOC code is PARAS-licensed; the kernel module in `kernel/` is
GPL-2.0, and `kernel/parasdma.h` (shared with the IOC) is GPL-2.0 WITH
Linux-syscall-note. See `../THIRD_PARTY_NOTICES.md`.
