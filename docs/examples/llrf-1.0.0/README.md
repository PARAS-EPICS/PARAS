# llrf 1.0.0: example LLRF acquisition IOC for PARAS 5

The code of the "PARAS app development tutorial: llrfApp".

Pulse acquisition: FPGA interrupt -> registers -> AXI DMA (S2MM) -> amplitude
and phase -> records. Runs on the PC against simulated hardware (HAL sim
backend) and on the BZ10V2 (FreeRTOS, ZynqMP).

The FPGA core (llrfApp/src/LlrfRegs.h) is an example: replace its register
map, and the addresses in iocBoot/iocllrf/llrf.hal, with your design's.

    # next to PARAS-5.0.4 and paras-thirdparty-1.0.2
    make && make test
    cd iocBoot/iocllrf && ../../bin/LINUX/llrf st.cmd

    make TARGET=FREERTOS_ZYNQMP_BZ10V2     # board image + BOOT.BIN
