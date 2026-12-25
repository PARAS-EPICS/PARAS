#!../../bin/LINUX/instr
# Start-up of the instr IOC: a magnet supply over StreamDevice, a vacuum PLC over Modbus TCP.
< envPaths

# StreamDevice: where the .proto files are, and the address of port PS1
# (a terminal server's TCP port for a serial device; here the simulator).
epicsEnvSet("STREAM_PROTOCOL_PATH", "$(TOP)/db")
epicsEnvSet("PARAS_STREAM_PORT_PS1", "127.0.0.1:4001")
dbLoadRecords("$(TOP)/db/magnet.db", "P=MAG:Q1:,PORT=PS1")

# Modbus TCP: the PLC's address is in each link (macro PLC).
dbLoadRecords("$(TOP)/db/vacuum.db", "P=VAC:S1:,PLC=127.0.0.1:5020")
iocInit()
