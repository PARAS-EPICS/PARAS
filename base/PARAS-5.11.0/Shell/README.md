<p align="center"><img src="../docs/images/paras-logo.png" alt="PARAS" width="120"></p>

# PARAS IOC Shell — foundation (V15.1)

This first increment supplies an OS-independent shell core. It deliberately does
not own a UART, terminal, PVA connection, or IOC instance.

## Components

- `IConsole`: platform boundary for line input and output.
- `CommandParser`: whitespace tokenization, single/double quotes, and backslash escapes.
- `CommandRegistry`: command registration and case-insensitive lookup.
- `IOCShell`: prompt/dispatch loop and built-in `help`, `version`, and `exit` commands.

A platform front end implements `IConsole`, registers application commands, then
calls `IOCShell::run()` in a dedicated task/thread if its input can block. The
`exit` command exits the shell only; it does not stop the IOC or PVA server.

## Example

```cpp
paras::shell::CommandRegistry commands;
MyConsole console; // implements paras::shell::IConsole
paras::shell::IOCShell shell(console, commands);
shell.registerBuiltins("15.0");
// Register application-specific commands here.
shell.run();
```

## Current scope / next increment

This foundation is compiled into the application targets and tested with a fake
console. It is not yet connected to `PARASIOC`, and does not yet provide
`pvlist`, `pvinfo`, or a real Linux/FreeRTOS console backend. Those should be
added as separate follow-up steps; remote command handlers will remain in
`PVAConnection` as planned.

## V15.2 local Linux console and IOC commands

The Linux server application now starts the portable shell on a dedicated
`std::thread`, so blocking stdin does not block PVA network processing. The
Linux console backend uses stdin/stdout. The FreeRTOS console backend is a
separate follow-up and is not included in this increment.

Commands added by `registerIOCCommands()`:

- `pvlist`: list registered PV names and print a total.
- `pvinfo <pv-name>`: print the PV representation and field schema available
  from the current record model. NTScalar records show the standard value,
  alarm, timestamp, display, control, and value-alarm metadata groups.

The command handlers use `PARASIOC` APIs and are deliberately separate from
PVAConnection; remote command dispatch remains a future increment.

## Database inspection commands (V15.3/V15.4)

`registerIOCCommands()` also registers `dbl`, `dbpr [pv]`, `dbgf <pv.field>`, and `dbgrep <substring>`. These commands use `PARASIOC` snapshots and the PARAS record-name registry. `dbgrep` is a case-sensitive substring search. `dbpr` prints flattened field/value pairs and currently does not emulate all EPICS Base formatting options.

On Linux, `exit` requests application-level IOC shutdown. The main thread stops the scanner and PVA listener before process termination. The FreeRTOS UART frontend is not implemented yet.

## FreeRTOS console

`make OS=FREERTOS` (FreeRTOS POSIX port) and Vitis builds start the IOC shell
in its own task (`IOCShell`, `Demo/PVAServerDemo/main.cpp`) once the PVA
server is up; the `paras>` prompt then appears on the console.

`Shell/Console/FreeRTOSConsole.cpp` never blocks inside the OS: it polls for
a character and yields with `vTaskDelay()` (20 ms) when none is waiting. A
blocking read (`std::getline`, UART busy-wait) would stall the scheduler or
starve the PVA tasks. Characters are assembled into lines by
`ConsoleLineEditor.h` (CR/LF/CR LF, backspace/DEL, 256-character limit,
optional echo).

Character I/O goes through two C hooks:

    int  paras_console_read_char(void);  /* 0..255, -1 none yet, -2 end of input */
    void paras_console_write(const char* text, unsigned length);

Defaults (weak, so an application definition replaces them):
- FreeRTOS POSIX simulator: non-blocking stdin (poll), stdout; no local echo.
- Xilinx standalone BSP with a PS UART (`XPAR_XUARTPS_NUM_INSTANCES` and
  `STDIN_BASEADDRESS` in xparameters.h): polls the STDIN UART receive FIFO,
  writes with `outbyte()`, echoes typed characters, sends CR LF.
- Other targets (AXI UART Lite, 16550, USB CDC): define both hooks in the
  application. Without them the link fails with an undefined reference to
  `paras_console_read_char`, rather than running without a prompt.

Options (compile definitions): `PARAS_CONSOLE_ECHO` (0/1),
`PARAS_SHELL_TASK_STACK` (default `configMINIMAL_STACK_SIZE * 8`),
`PARAS_SHELL_TASK_PRIORITY` (default `tskIDLE_PRIORITY + 1`).
`exit` ends only the shell task; the IOC keeps running.

Vitis: add `Shell/Console/FreeRTOSConsole.cpp` to the project (the header
`ConsoleLineEditor.h` sits next to it), with `PARAS_SHELL` enabled. In the
BSP, stdin/stdout must point at the console UART.
