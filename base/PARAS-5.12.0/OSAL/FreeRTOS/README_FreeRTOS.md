<p align="center"><img src="../../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# FreeRTOS OSAL

This directory keeps the existing Linux OSAL unchanged and adds a
FreeRTOS+TCP backend.

Common PVA code uses only:

- `ITcpSocket`
- `IUdpSocket`
- `ITask`
- `IMutex`

FreeRTOS-specific types (`Socket_t`, `TaskHandle_t`, `SemaphoreHandle_t`)
are confined to the corresponding `*FreeRTOS.cpp` files.

## FreeRTOS+TCP prerequisites

The simulator/application build must provide the normal FreeRTOS include
paths and link/compile the FreeRTOS kernel and FreeRTOS+TCP sources.

The FreeRTOS PVA objects are selected with:

    -DOSAL_TARGET_OS=OSAL_OS_FREERTOS

or:

    make OS=FREERTOS ...

The common PVA implementation is not duplicated for FreeRTOS.

## Socket model

The existing common interface retains `createTcpSocket(int fd = -1)` for
Linux compatibility. FreeRTOS has no POSIX integer descriptor; the
FreeRTOS implementation ignores this argument and wraps `Socket_t`
internally. Accepted sockets are created by `FreeRTOS_accept()` and
returned as another `ITcpSocket`.

## Tasks

`createTask()` copies the `std::function<void()>` into a FreeRTOS task
context before `xTaskCreate()`. This is important because the PVA server
creates a task and then releases the `ITask` wrapper immediately after
`start()`.

`join()` is intentionally a no-op because the PVA server tasks are
long-lived FreeRTOS tasks.
