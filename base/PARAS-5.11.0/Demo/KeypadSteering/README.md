# Two-key X/Y steering: Danfysik SYS-9100 pair

Operators steer with two keys held together, as on the old Linux software:
`z` Down X, `x` Up X, `.` Down Y, `/` Up Y. Each step is **one** pvAccess put
of `{x, y}` to the group PV `MAG01:XY`; PARAS writes the X supply, then the Y
supply, from that single request.

```
MagnetKeyPad (Qt)  ──one PVA put {x,y}──>  MAG01:XY (group)
                                            ├─ x  MAG01:X:SetI_con ──DA 0 n──> supply X
                                            └─ y  MAG01:Y:SetI_con ──DA 0 n──> supply Y
```

| File | What it is |
|---|---|
| `SYS9100.proto` | the site protocol file, unchanged |
| `db/sys9100_paras.db` | the site `sys9100.db` adapted to PARAS, plus the group info; its header lists every change and why |
| `make_xy_db.sh` | expands the template twice: X on port `PSX`, Y on `PSY`, group `MAG01:XY` |
| `keypad_steering_test.py` | end-to-end test (`make test-keypad-steering`) |
| `MagnetKeyPad.h` | the Qt widget (PVXS client), set up for this database |

## Run it by hand

```sh
make OS=LINUX PARAS_CONFIG=config/ca_pva.config
./build/LINUX/paras-device-sim --dev sys9100:4011 --dev sys9100:4012     # terminal 1

bash Demo/KeypadSteering/make_xy_db.sh > /tmp/xy.db                         # terminal 2
export STREAM_PROTOCOL_PATH=Demo/KeypadSteering
export PARAS_STREAM_PORT_PSX=127.0.0.1:4011 PARAS_STREAM_PORT_PSY=127.0.0.1:4012
./build/LINUX/CAPVAServerDemo /tmp/xy.db build/LINUX/parasSupport.dbd

./build/LINUX/paras-pvmonitor MAG01:XY                                   # terminal 3
./build/LINUX/paras-keypad-test --step 100 "0:+x 15:+/ 1000:-x 1000:-/" # terminal 4
```

In the simulator terminal: `log on` shows every command, `get` the supplies,
`4011 interlock door on` trips X, `4011 delay 450` makes X's link slow.

For the real supplies, point `PARAS_STREAM_PORT_PSX/PSY` at the terminal
server ports.

## Units and limits

`SetI_con` is in mA (`DA 0` units), so the keypad step and limits are in mA:
the defaults are a 100 mA step and 0 to 100000 mA (100 A, as `I_CSET` DRVH).
The group is on `SetI_con`, not `I_CSET`, because `SetI_con` starts from the
supply's own setpoint (bumpless); `I_CSET` starts at 0, and a keypad
stepping from it would send the magnet to 0.1 A on the first press. Set
DRVL/DRVH on `SetI_con` to the magnet's real range.
