<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# Secure PVA (SPVA) in PARAS

Secure PVA is pvAccess over TLS 1.3, where both sides prove who they are with
X.509 certificates. PARAS follows the *Secure PVAccess (SPVA) Protocol
Specification* (SPVA wire-protocol version 2, PVXS 1.4.1 documentation), so
PVXS SPVA clients, Phoebus and PVACMS-issued certificates work with it.

SPVA is meant for the **PARAS gateway** on Linux: the control room reaches
the machine through the gateway over SPVA, and the embedded IOCs (BZ10V2,
ZCU216, FreeRTOS/Zephyr/RTEMS) stay on plain PVA/CA behind it. The boards can
also serve SPVA themselves (section 2a). Since 5.3.0 the PARAS client speaks
it too (section 2b), so paras-apps (the Qt GUIs), paras-archiver and the client tools reach
SPVA servers directly.

| Phase | Content | State |
|-------|---------|-------|
| 1 | SPVA server: TLS listener, discovery, x509 validation, peer identity | done; tested with PVXS 1.4 + PVACMS |
| 2 | Certificate status monitoring (PVACMS `CERT:STATUS:...` PVs, signed OCSP) | **this version** |
| 3 | Access control on the verified identity (ACF `METHOD`/`AUTHORITY`) | part: 5.12.0 applies the `.acf` with the certificate's CN as the user (docs/ACCESS_SECURITY.md); `METHOD`/`AUTHORITY`/`PROTOCOL` rules next |
| 4 | PARAS gateway: secured aliases over SPVA, upstream PVA/CA to the IOCs | after 3 |
| client | The PARAS client (paras-apps, paras-archiver, the client tools, the gateway's upstream side) speaks SPVA: x509 authentication, server certificate checked, its status watched (section 2b) | **5.3.0** |

## 1. Building

```sh
sudo apt install libssl-dev python3-cryptography      # Debian/Ubuntu
sudo dnf install openssl-devel python39 python39-pip   # CentOS/RHEL 8 (OpenSSL 1.1.1)
python3.9 -m pip install --user cryptography           #   test PKI only

make OS=LINUX PARAS_PROTO_SPVA=y     # or: make menuconfig -> Network protocols
make OS=LINUX PARAS_PROTO_SPVA=y test-spva-config test-spva
make OS=LINUX PARAS_PROTO_SPVA=y test-spva SPVA_PYTHON=python3.9   # CentOS/RHEL 8
```

OpenSSL 1.1.1 or 3.x. The end-to-end test needs Python >= 3.7 and
cryptography >= 3.1 (CentOS 8's own python3 is 3.6, hence `SPVA_PYTHON`).

`PARAS_PROTO_SPVA` (default `n`) needs `PARAS_PROTO_PVA=y` and `OS=LINUX`; it
links `-lssl -lcrypto`. With it off, nothing changes: no SPVA source is
compiled and the PVA server code paths are the ones of 4.17.0. The version
line shows it: `<version> (protocols: PVA SPVA)`.

## 2. Running

TLS is only switched on at run time when a keychain is given. The variables
are the PVXS ones, so one site configuration serves both:

| Variable | Meaning | Default |
|----------|---------|---------|
| `EPICS_PVAS_TLS_KEYCHAIN` | PKCS#12 file: this server's key, certificate and the CA certificates (trust anchors) | unset: TLS off |
| `EPICS_PVAS_TLS_KEYCHAIN_PWD_FILE` | file whose first line is the keychain password | no password |
| `EPICS_PVAS_TLS_PORT` | TLS port (TCP; the UDP search port is also 5076, no clash) | 5076 |
| `EPICS_PVAS_TLS_OPTIONS` | `client_cert=require` / `client_cert=optional`, `no_revocation_check`; separated by spaces (`"client_cert=require no_revocation_check"`; a comma is not a separator and the option is ignored with a warning) | `client_cert=require` |
| `EPICS_PVAS_TLS_STOP_IF_NO_CERT` | `YES`: do not start when TLS is configured but cannot be set up | `NO`: plain PVA only, error logged |
| `EPICS_PVA_ADDR_LIST`, `EPICS_PVA_AUTO_ADDR_LIST` | where the certificate-status monitor searches for PVACMS (the PARAS client's usual settings) | broadcast |
| `PARAS_SPVA_ADMISSION_WAIT_MS` | how long a new TLS client waits for the first status of its certificate | 20000 |

Each `EPICS_PVAS_TLS_*` falls back to `EPICS_PVA_TLS_*`. Plain PVA stays on
its own port (`EPICS_PVA_SERVER_PORT`, 5075) next to TLS.

At start the server logs, at the default level:

```
SPVA: TLS on port 5076 as CN=paras-gw, O=TIFR, OU=CONTROLS (certificate 3fa1c2d0:00000000000000001234), client certificate required
```

and for every TLS client (an audit trail):

```
SPVA: client authenticated: x509 CN=operator1, O=TIFR, OU=LINAC from 10.143.112.40
SPVA: TLS handshake with 10.143.112.77 failed: ... certificate has expired
```

**`client_cert=require` is the PARAS default** (PVXS defaults to optional).
For the gateway every control-room client must have a certificate; set
`optional` only where anonymous TLS clients are wanted.

### Certificates

Any X.509 CA works if the certificates follow the SPVA profile (spec 4.2):
basic constraints, key usage, extended key usage (`serverAuth` for the
server, `clientAuth` for clients; an IOC/gateway certificate has both),
subject and authority key identifiers; RSA >= 2048 bits, ECDSA P-256/P-384 or
Ed25519. The keychain is a PKCS#12 file with the key and its certificate
linked by `localKeyId`, plus the issuing and root CA certificates.

With PVACMS (pvxs-cms):

```sh
authnstd -u server -n paras-gw -o TIFR --ou CONTROLS   # then approve: pvxcert --approve <id>
export EPICS_PVAS_TLS_KEYCHAIN=~/.config/pva/1.4/server.p12
```

PVACMS certificates carry the `SPvaCertStatusURI` extension (the
`CERT:STATUS:<issuer>:<serial>` PV); PARAS watches it (see Certificate status below).
`no_revocation_check` turns the watching off: certificates with a status PV
are then used unwatched, and a revocation in PVACMS does not reach PARAS
before the certificate expires.

### Certificate status (phase 2)

For every certificate with a status PV (its own, each client's) PARAS keeps
a pvAccess monitor on that PV, made with the PARAS client library and shared
by all connections with the same certificate (spec 7.4). PVACMS must be
reachable by search from the PARAS host (`EPICS_PVA_ADDR_LIST`).

Each update is classified:

| Update | Class |
|--------|-------|
| `state` VALID and `ocsp_response` signed by the certificate's issuer (or its OCSP-signing delegate) chaining to the keychain's CA, naming this certificate, status good, current | GOOD |
| `state` REVOKED or EXPIRED, an OCSP "revoked", or the certificate past its notAfter | BAD |
| anything else: PENDING, PENDING_APPROVAL, PENDING_RENEWAL, UNKNOWN, OCSP "unknown", a stale OCSP response | UNKNOWN |
| `state` VALID without a valid signature (other CA, other certificate, none) | UNKNOWN, *not believed*: waited on |

The `state` text arrives over plain PVA, so only a signed OCSP response can
make a certificate GOOD; the issuer part of the PV name is never trusted
(spec 17.5). REVOKED/EXPIRED are acted on unsigned: that can only close a
connection, which anyone on the path could do anyway. A GOOD status lasts
until the OCSP `nextUpdate` (PVACMS: 30 minutes, renewed continuously);
without a fresh update it becomes UNKNOWN (spec 4.7.2).

What the classes do:

| | GOOD | UNKNOWN | BAD |
|-|------|---------|-----|
| **own certificate** | TLS offered: searches answer `tls`, TLS connections accepted | TLS not offered (searches answer `tcp`, TLS connections closed at once); running TLS sessions paused | TLS off and all TLS sessions closed, until a restart with a new certificate |
| **new client** (admission) | admitted | first status not GOOD: dropped (give-up rule, 7.3.1); an unconfirmed VALID is waited on, up to `PARAS_SPVA_ADMISSION_WAIT_MS` | dropped |
| **running client session** | runs | **paused**: socket kept; requests held in order (ECHO still answered), monitor updates held (merged per monitor); resumes when GOOD (at the next message or within 15 s) | closed |

Plain PVA is never affected. Log lines (default level): status changes that
are not GOOD, every give-up and every closed session, with the certificate,
the PV and the reason:

```
SPVA: certificate status CERT:STATUS:6c818e33:04911233445743265375: BAD (REVOKED)
SPVA: closing the session of CN=operator1, O=TIFR from 10.143.112.114: certificate BAD (REVOKED)
SPVA: 10.143.112.114 refused, give-up: its certificate status is not GOOD: CN=operator1 ... UNKNOWN (PENDING_APPROVAL)
```

Choices where the spec leaves room: a paused session holds at most 256
requests / 8 MiB (then it is closed); admission waits 20 s for a first
status (the spec sets no limit); PVACMS's extra state PENDING_RENEWAL (not
in the spec) counts as UNKNOWN.

For a test PKI without PVACMS: `python3 tests/spva/make_test_pki.py <dir>`
(the files are described at the top of the script). For PVXS SPVA clients
add `--single-level`: PVXS only accepts a keychain whose certificate is
signed directly by the root CA (as PVACMS issues them), not through an
intermediate CA. Each client certificate also comes as a ready keychain:

```sh
python3 tests/spva/make_test_pki.py --single-level /tmp/pki
EPICS_PVAS_TLS_KEYCHAIN=/tmp/pki/server.p12 EPICS_PVAS_TLS_KEYCHAIN_PWD_FILE=/tmp/pki/server.pwd \
    ./build/LINUX/PVAServerDemo tests/db/spva_test.db build/LINUX/parasSupport.dbd
EPICS_PVA_TLS_KEYCHAIN=/tmp/pki/client.p12 pvxinfo -v SPVA:AO    # "# TLS x509:..." line
```

## 2a. Boards: Mbed TLS (FreeRTOS ZynqMP, QEMU)

The same server code runs on the boards with **Mbed TLS 3.6** in place of
OpenSSL (`PARAS_TLS_BACKEND=mbedtls`, the default on every RTOS). Same TLS
1.3 profile (suites, groups, client certificate required, clientAuth check),
same log lines and audit trail, same environment variables. Differences:

| | OpenSSL (Linux, gateway) | Mbed TLS (boards; also selectable on Linux) |
|---|---|---|
| identity | PKCS#12 keychain | PEM: a folder with `key.pem`, `cert.pem`, `ca.pem`, or one `.pem` file (key, own certificate, CA certificates) |
| certificate status | watched (PVACMS) | **not checked**; logged once at start and per client at INFO. The gateway in front checks operators' certificates (design doc) |
| entropy | kernel | `paras_spva_entropy()`: Linux kernel; board: `OSAL/FreeRTOS/zynqmp/paras_entropy.c` (`ZYNQMP_ENTROPY`) |
| clock | system | OSAL clock (RTC on ZynqMP); TLS refuses to start with an unset clock (dates cannot be checked) |
| Ed25519 certificates | yes | no (Mbed TLS 3.6): use ECDSA P-256/P-384 or RSA |

Convert a PVACMS keychain: `openssl pkcs12 -in server.p12 -nodes -out server.pem`
(OpenSSL 3: add `-legacy` if it complains). The key must stay unencrypted
for a board image (no password file there).

**Linux test of the board code** (same clients as the OpenSSL test):

```sh
make -C ../paras-thirdparty fetch                                       # Mbed TLS into paras-thirdparty/src
make OS=LINUX PARAS_PROTO_SPVA=y PARAS_TLS_BACKEND=mbedtls test-spva     # build/LINUX_MBEDTLS
```

**QEMU / BZ10V2 image** (identity linked into the image as `/paras/id`):

From the App TOP (configure/CONFIG_SITE: `PARAS_BASE_OPTIONS ?= PARAS_PROTO_SPVA=y`;
the identity in `iocBoot/ioc<ioc>/id/` as `key.pem cert.pem ca.pem`, or `<ioc>_ID=`):

```sh
cd paras-testioc
make OS=FREERTOS BOARD=QEMU                          # platform, base with SPVA, image with /paras/id
make run-qemu OS=FREERTOS BOARD=QEMU IOC=testioc     # EPICS=1 HOST_...=... as for run-qemu.sh
make OS=FREERTOS BOARD=BZ10V2 ZYNQMP_ENTROPY=trng ZYNQMP_TRNG_BASE=0xA0010000   # board BOOT.BIN
```

`iocBoot/ioc<ioc>/env` puts `NAME=VALUE` lines in the image
(`/paras/env`), set before the IOC starts, e.g. `EPICS_PVAS_TLS_PORT=15077`.
(Base's own demos: `ZYNQMP_ROOTFS_ID=<dir>` and `ZYNQMP_ROOTFS_ENV=<file>`.)
Under QEMU the TLS port must be the same number on host and guest (the
search reply names the guest's port): `HOST_SPVA_TCP=15077
GUEST_SPVA_TCP=15077 HOST_PVA_UDP=15076` when PVACMS holds 5075/5076 on the
host.

**Speed on the A53.** Mbed TLS is built with the Arm v8 cryptography
extension (`ZYNQMP_CRYPTO_EXT=y`, default; `n` for plain C). Xilinx WP512
(wolfSSL on FreeRTOS, A53) gives the scale for AES-GCM-256, the cipher of
the TLS records:

| record size | plain C | Arm v8 extension | CSU AES engine |
|---|---|---|---|
| 1 kB | 7.6 MB/s | 298 MB/s enc / 175 dec | 220 / 100 |
| 16 kB | 7.7 MB/s | 319 / 185 | 844 / 373 |

TLS records are at most 16 kB, PVA monitor updates are mostly far smaller,
and the CSU is shared with boot and the PMU firmware (XilSecure, CSU DMA),
so PARAS uses the extension and not the CSU. RSA in the CSU (~7x faster)
would only speed up handshakes, which are rare (long-lived connections):
prefer an ECDSA P-256 key for board certificates anyway.

Handshake failures on a Mbed TLS build: build with `make PARAS_MBEDTLS_DEBUG=y`
(another `BUILD_DIR`) and run with `PARAS_MBEDTLS_DEBUG=2` for Mbed TLS's
own trace on stderr (needs `library/ssl_debug_helpers_generated.c`:
`make -C $PARAS_THIRDPARTY/src/mbedtls/library ssl_debug_helpers_generated.c`).

`ZYNQMP_ENTROPY` chooses where TLS gets random numbers: `jitter-test`
(default on QEMU; CPU timing jitter, **not for a real network**, warns),
`trng` (`ZYNQMP_TRNG_BASE=<AXI address>`, a PL TRNG core), `adc` (RF-ADC
noise, the board provides `paras_adc_noise_word()`), `none` (default on
boards: TLS does not start). The image holds the private key: whoever can
read BOOT.BIN can impersonate the IOC.

**A PL TRNG.** Its register layout is set at build time (defaults in brackets):

| Setting | Meaning |
| --- | --- |
| `ZYNQMP_TRNG_BASE` | AXI address of the core |
| `ZYNQMP_TRNG_DATA` | data register offset [`0x4`] |
| `ZYNQMP_TRNG_READY` | offset whose bit 0 says a new word is ready, or `none` [`0x0`] |
| `ZYNQMP_TRNG_ENABLE` | `<offset>:<value>` written once before the first read, then 1 ms to settle [none] |
| `ZYNQMP_TRNG_GAP_US` | minimum microseconds between two reads, for a core without a ready flag [0] |

A core with its data at +0, an enable bit at +4 and no ready flag (for
example `TRNG_Axi_lite` at 0xA0000000):

```
ZYNQMP_ENTROPY=trng ZYNQMP_TRNG_BASE=0xA0000000 ZYNQMP_TRNG_DATA=0x0 \
ZYNQMP_TRNG_READY=none ZYNQMP_TRNG_ENABLE=0x4:0x1 ZYNQMP_TRNG_GAP_US=10
```

TLS folds 8 raw words into each byte and rejects a source that repeats the
same word 16 times (it then stays off until the IOC restarts).

**Check a source before trusting it**: `entropyShow [words]` on the board's
IOC shell reads raw words through the same code path and prints the fraction
of 1 bits (overall and the worst bit), repeated words, the lag-1 agreement
(the share of bits equal to the previous word's: well above 0.5 means the
core is read faster than it makes new bits, so raise `ZYNQMP_TRNG_GAP_US`),
the byte chi-square and the read rate. Raw ring-oscillator bits are often
biased, which the folding and Mbed TLS's conditioning absorb; repeats or a
high lag-1 are not. For an assessment, collect raw output and run NIST
SP 800-90B on a PC.

**When the source is stuck at start-up** ("entropy source stuck (0x... 16
times in a row): TLS stopped"), TLS stays off until the board restarts, but
the source can still be examined from the IOC shell (TRNG builds):

```
paras> trngReg 0x4                 # read a register of the core (+0x0..+0xFC)
paras> trngReg 0x4 1               # write it, then read it back
paras> trngSample 32 0             # 32 raw words read back to back
paras> trngSample 32 100           # the same, 100 us apart
paras> entropyShow                 # statistics of the raw words
```

`trngSample` prints each word with its time and says how many times the
value changed: no change at all means the core is not running (enable
register, PL clock, bitstream); changes every few reads give the time the
core needs per word, and `ZYNQMP_TRNG_GAP_US` must be set above it.

Check that an image carries its identity (the list must show `paras/id/`):
`tar tvf build/FREERTOS_ZYNQMP_<BOARD>/zynqmp/rootfs.tar | grep paras/id`.
Changing `ZYNQMP_ROOTFS_ID`, `_ENV`, `_DB` or `ZYNQMP_ENTROPY` rebuilds what
depends on it (since 4.21.1; before, delete `zynqmp/rootfs.tar`).

Licences: Mbed TLS is used under Apache-2.0; `zynqmp-bootbin` writes
`notices/` next to `BOOT.BIN` for whoever gets the image, and images with
TLS can need export paperwork (paras-thirdparty's THIRD_PARTY_NOTICES.md,
[THIRD_PARTY.md](THIRD_PARTY.md)). Mbed TLS is in paras-thirdparty
(`MBEDTLS_DIR` defaults to `$PARAS_THIRDPARTY/src/mbedtls`).

## 2b. The PARAS client (5.3.0)

The PARAS client library (`Client/`, so paras-apps, paras-archiver, the
`paras-pv*` tools, paras-sequencer and the gateway's upstream side) speaks
Secure PVA with OpenSSL: Linux builds with `PARAS_PROTO_SPVA=y`. The
settings are the PVXS client ones, so one site configuration serves both:

| Variable | Meaning | Default |
|----------|---------|---------|
| `EPICS_PVA_TLS_KEYCHAIN` | PKCS#12 file: the client's key and certificate and the CA certificates (PVACMS: `~/.config/pva/1.4/client.p12`). CA certificates alone: TLS without a client certificate | unset: plain PVA only |
| `EPICS_PVA_TLS_KEYCHAIN_PWD_FILE` | file whose first line is the keychain password | no password |
| `EPICS_PVA_TLS_OPTIONS` | `no_revocation_check`: use a server certificate naming a status PV without asking it (other PVXS options are ignored) | status checked |
| `PARAS_CLIENT_TLS_ONLY` | `YES`: never fall back to plain pvAccess; searches ask for `tls` only | `NO` |
| `PARAS_SPVA_ADMISSION_WAIT_MS` | how long a new connection waits for the first status of the server's certificate | 20000 |

What the client does:

1. **Search.** With a usable keychain the searches ask for `tls` and `tcp`.
   A server with TLS answers `tls` and its TLS port; others answer `tcp`
   and get a plain connection as before.
2. **Handshake.** TLS 1.3 with the profile of section 3. The server's
   certificate must chain to the keychain's CA certificates, be current and
   carry `serverAuth`; there is no host-name check (SPVA identifies servers
   by certificate; no SNI, spec 3.6). The client presents its own
   certificate when the keychain has one (it must carry `clientAuth`).
3. **Server certificate status** (spec 7.3.1, peer-cert gate). A server
   certificate naming a status PV is used only once PVACMS says GOOD, with
   an OCSP response signed by the issuing CA, as the server checks clients
   (same code, `CertStatusMonitor`; the status PVs are read over plain PVA,
   so PVACMS must be in `EPICS_PVA_ADDR_LIST`). REVOKED or EXPIRED refuse
   it; no believable status within the wait refuses it. A connection whose
   server certificate turns BAD is closed; its channels go back to
   searching. A later UNKNOWN (status service gone) leaves running
   connections up.
4. **Validation.** `x509` when the client presented a certificate and the
   server offers it, otherwise `anonymous`.

Applications see it through `Channel::security()` (TLS or not, method,
server subject, status) and `Context::tlsDescription()`; `paras-pvinfo`
prints it:

```
$ EPICS_PVA_TLS_KEYCHAIN=~/.config/pva/1.4/client.p12 paras-pvinfo BZ10:DMA:TX
BZ10:DMA:TX
    State:            connected (pva)
    Security:         TLS x509, server CN=bz10, O=TIFR, certificate status GOOD
```

A keychain that cannot be used (missing file, wrong password, a
certificate without `clientAuth`) is reported once on stderr and the client
uses plain pvAccess (or nothing, with `PARAS_CLIENT_TLS_ONLY=YES`). A
refused server is reported once per server, with the reason:

```
paras client: Secure PVA handshake with 192.168.1.10:5076 failed: ... server certificate: unable to get local issuer certificate
paras client: Secure PVA to 192.168.1.10:5076 refused: server certificate BAD (REVOKED)
```

Not in this version: the Mbed TLS build is still server only (a board
cannot be an SPVA client; on a board the client stays plain); the client
does not watch its own certificate's status (the server does); "ca"
authentication with a user name is not offered over TLS (x509 or
anonymous).

## 3. What the server does (spec sections)

| Spec | PARAS |
|------|-------|
| 3.1-3.5 TLS 1.3 only; AES-256-GCM, ChaCha20-Poly1305, AES-128-GCM; X25519, P-256, P-384; PSS/ECDSA/Ed25519 | yes (OpenSSL security level 2) |
| 3.6-3.8 no SNI, no session tickets/resumption, no 0-RTT | yes |
| 4.2, 4.6 client chain validated to a trust anchor in the keychain, strict X.509, `clientAuth` required | yes |
| 4.3, 7 status PV watched; 7.3.1 local-cert gate, peer-cert gate, give-up; 7.4 cache; 8.4 classes; 15.2 mid-connection transitions | yes (see Certificate status) |
| 5.1 failed validation ends with a TLS alert | yes |
| 5.2, 6.1 `x509` offered (last: clients take the last method they can use, as PVXS does); auth data empty; `x509` only with a verified certificate | yes |
| 5.3, 11.1 identity: method, account (CN), authority (issuing CA ... root), peer, isTLS | yes (`PVAConnection::peerCredentials()`); account and peer feed access security (docs/ACCESS_SECURITY.md) |
| 12.1-12.3 search: `tls` answered with the TLS port, preferred over `tcp`; UDP and TCP (name server) searches | yes |
| 13 OCSP stapling (optional) | not offered; clients get the status over the status PV |
| 14 keychain rotation | restart the server |
| 12.5 peer status store / search partitioning (client side) | not applicable: PARAS is the server here |
| Beacons announcing `tls` | no: beacons stay `tcp` (they only announce the server) |

## 4. Design

The PVA code does not know about TLS beyond four places: the TLS listener,
the search reply, the connection validation and the peer identity.

```
PVAUDP (PVA/PVAUDP.cpp)
  plain listener 5075 --accept--> worker: PVAConnection(LinuxTcpSocket)
  TLS listener   5076 --accept--> TlsSocket(LinuxTcpSocket) --> worker:
                                    acceptHandshake() -> status admission
                                    -> PVAConnection(TlsSocket) + PeerCredentials
                                       + SessionGate (pause / close)
CertStatusMonitor: CERT:STATUS monitors (PARAS client) -> classify -> gates
```

* `PVA/Spva/TlsSocket` is a `pva::osal::ITcpSocket`. OpenSSL works on two
  memory buffers; the socket moves bytes between them and the wrapped OSAL
  socket. No OpenSSL network I/O, no OS calls: only `send`, `receive`,
  `receiveFor` of the OSAL socket.
* PVAConnection uses a socket from two threads (receive thread, monitor
  sender). Every OpenSSL call runs under one mutex; waiting for network data
  happens outside it, so a waiting receive never holds up a monitor send.
* The receive semantics PVAConnection depends on are kept: `0` = peer closed
  (TLS close_notify or TCP close), `-1` with `errno == EAGAIN` = receive
  timeout (the echo/keep-alive logic).
* Large messages are encrypted and sent in 64 kB pieces.
* The handshake runs on the connection's worker task with a 5 s limit, so a
  client that connects and says nothing cannot hold up `accept()`.
* `PVA/Spva/TlsContext`: keychain loading and the TLS profile, shared by all
  connections. `PVA/Spva/SpvaConfig`: environment (unit tested). `PVA/Spva/
  X509Info`: subject, status PV, certificate ID. `PVA/Spva/PeerCredentials`:
  the authorization inputs (plain header, no OpenSSL).
* OSAL gained one method, `ITcpSocket::peerAddress()` (default: unknown;
  Linux: `getpeername`).
* `PVA/Spva/CertStatus`: OCSP verification (OpenSSL) and the GOOD/UNKNOWN/
  BAD classification (unit tested). `PVA/Spva/CertStatusMonitor`: the status
  PV monitors, shared per certificate, kept a minute after last use, with a
  1 s freshness check. `PVA/Spva/SessionGate`: one session's state, set by
  the monitors' tasks, read by the session (`PVAConnection::setSessionGate`).

## 5. Tests

* `make test-spva-config`: every branch of the environment reading.
* `make test-cert-status`: every branch of the status classification.
* `tests/spva_status_test.py` (part of `make test-spva`, 49 checks):
  `tests/spva/FakePvacms` serves CERT:STATUS PVs with OCSP responses signed
  by the test CA, as PVACMS does; the test drives own and client
  certificates through VALID / PENDING / REVOKED, foreign-signed, mismatched
  and stale OCSP responses, and checks admission, give-up, pause, resume and
  closing over real TLS sessions.
* `make PARAS_TLS_BACKEND=mbedtls test-spva`: the same test (66 checks) against
  the Mbed TLS build, with the keychains converted to PEM (file and folder
  forms); certificates with a status PV are accepted unwatched there.
* `make test-spva-client` (`tests/spva_client_test.py`, 37 checks, run for a
  two-level EC PKI and a single-level RSA PKI; 42 with the Mbed TLS server):
  the PARAS client tools against PVAServerDemo with TLS: x509 get/put/
  monitor, `Channel::security()`, plain fallback, `PARAS_CLIENT_TLS_ONLY`,
  a server certificate from another CA refused, TLS without a client
  certificate (optional / required), unusable keychains, and the server
  certificate's status through FakePvacms (no status in time, GOOD, a VALID
  not signed by our CA, REVOKED, revoked during a monitor,
  `no_revocation_check`). With `build/LINUX_MBEDTLS/PVAServerDemo` built, the
  same client also against the Mbed TLS server the boards run.
* `make test-spva` (`tests/spva_test.py`, 67 checks, run for both CA layouts): builds a two-level test
  PKI, starts PVAServerDemo with TLS, and drives it with Python `ssl` TLS 1.3
  clients speaking pvAccess: discovery, refusals (no certificate, foreign
  CA, expired, wrong or missing extended key usage, unanswered status PV, TLS 1.2, a
  plain client on the TLS port, a silent client), x509/ca/anonymous
  identities, GET/PUT/480 kB arrays/monitors over TLS, keychain errors, and
  plain PVA next to TLS. Needs Python `cryptography`.

Against PVXS (SLAC fork with SPVA):

```sh
export EPICS_PVA_TLS_KEYCHAIN=client.p12
pvxget -d SPVA:AO        # debug log shows the TLS connection and x509
```
