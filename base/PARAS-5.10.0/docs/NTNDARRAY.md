<p align="center"><img src="images/paras-logo.png" alt="PARAS" width="120"></p>

# NTNDArray support

PARAS serves N-dimensional detector data, such as camera images and beam
profiles, as the EPICS normative type `epics:nt/NTNDArray:1.0`. Any PVA
client that understands NTNDArray can read, monitor and write these records:
areaDetector-style image viewers, `pvget`/`pvmonitor`, and Python (p4p, pvapy).

## The `ndarray` record

```
record(ndarray, "CAM1:IMAGE") {
    field(DTYP, "Simulation")       # or "Soft Channel", or your camera driver
    field(FTVL, "USHORT")           # element type
    field(DIMS, "640 480")          # dimension sizes, fastest first (width, height)
    field(NELM, "307200")           # optional: max elements per frame (default: product of DIMS)
    field(SCAN, ".1 second")        # or "I/O Intr" for a frame-ready interrupt
    field(DESC, "Beam profile")
}
```

| Field | Meaning |
|---|---|
| `FTVL` | `UCHAR` (default), `CHAR`, `SHORT`, `USHORT`, `LONG`, `ULONG`, `INT64`, `UINT64`, `FLOAT`, `DOUBLE`. This selects the value union member (`ubyteValue`, `ushortValue`, ...). |
| `DIMS` | Dimension sizes, fastest first. The record starts with a zero frame of that shape. |
| `NELM` | Largest frame accepted, in elements. Default: the product of `DIMS`; `0` means no limit. |
| `DESC`, `EGU` | Become `descriptor` and `display.units`. |

## Device support

| DTYP | Implementation | Behaviour |
|---|---|---|
| `Soft Channel` | `devNDArraySoft` | Frames are written by clients (PVA PUT). An uncompressed frame is accepted only if its element count equals the product of its dimension sizes; `uncompressedSize` and `compressedSize` are updated. |
| `Simulation` | `devNDArraySim` | Every processing produces a moving diagonal gradient of the record's type and shape, with a running `uniqueId`, the current time and an attribute `SimFrame`. Use it to try image clients without hardware. |

Build options: `PARAS_RECORD_NDARRAY`, `PARAS_DEVICE_NDARRAY_SOFT`,
`PARAS_DEVICE_NDARRAY_SIM` (all on by default).

## Writing a camera driver

A camera's device support fills a buffer and calls `ntndarray::setFrame()`
from `read()`. With `SCAN "I/O Intr"`, the frame-ready interrupt calls
`paras::scanIoRequestFromIsr()`:

```cpp
#include "NTNDArray.h"

long DevMyCamera::read(PVRecord& record, void* priv)
{
    Camera* cam = static_cast<Camera*>(priv);
    ntndarray::Frame f;
    f.elementCode = 0x25;                       // ushort
    f.data = cam->frameBuffer();                // little-endian pixels
    f.bytes = cam->frameBytes();
    f.dims = { cam->width(), cam->height() };
    f.uniqueId = cam->frameNumber();
    f.secondsPastEpoch = cam->timestampSeconds();
    f.nanoseconds = cam->timestampNanoseconds();
    return ntndarray::setFrame(record.value, f) ? 0 : -1;
}
```

`setFrame()` fills the value union, codec, sizes, dimensions, uniqueId,
dataTimeStamp, timeStamp and attributes. Pixels are stored and sent as
little-endian bytes with no per-pixel conversion.

## Protocol support added for NTNDArray

- **Type system.** Unions, variants (`any`), and arrays of every pvData
  element type (`byte` to `ulong`, `float`, `double`, `boolean`) are supported
  in GET, PUT, PUT_GET, MONITOR and GET_FIELD, in both byte orders.
- **Change-set numbering.** This now follows pvData: a union, a variant or a
  structure array is one field. Previously, the members of structure arrays
  were numbered too, which shifted the bit of every later field.
- **Message size.** Messages are no longer limited to 4 KB. The receive
  buffer and reply buffers grow to the message, up to
  `PVA_MAX_MESSAGE_BYTES` (default 64 MB, set with `-D`).
- **Rejected PUT replies.** These now carry a well-formed pvData status
  (type, message, call tree). Before, the status was a bare type byte, which
  put the client's stream out of step.

## Verification

- **`tests/NTNDArrayTest.cpp`** covers:
  - the type layout and numbering against the standard;
  - the `ndarray` record;
  - a 2 MB GET;
  - client writes (accepted, mismatched dimensions, NELM overflow);
  - the simulation device.
- **`tools/pva_ntndarray_client.py`** is an independent Python decoder. It
  runs against a running IOC and checks:
  - monitoring of the simulated camera;
  - a 640×480 ushort PUT (614 KB);
  - a GET back that is identical pixel for pixel;
  - rejection of a malformed frame;
  - all of the above in both byte orders.

## Limits

- **Segmentation.** Large messages are sent as one segment. EPICS 7 clients
  accept this. The 64 MB limit can be changed at build time.
- **Compression.** Compressed frames (`codec.name` set) are stored and served
  as given. PARAS does not compress or decompress.
- **Variant values from clients.** A client may encode a variant's type with
  the type cache. A cache reference within the same message is resolved; one
  that points to an earlier message is not.
