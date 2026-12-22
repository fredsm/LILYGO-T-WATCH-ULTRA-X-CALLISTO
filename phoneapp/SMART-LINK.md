# CALLISTO BLE Smart Link - protocol v1 (Stage 3A-3C)

Android is the first native companion platform. The phone initiates a BLE
connection as central/GATT client; the watch advertises as peripheral/server.
The former Web Bluetooth Threat Radar page is historical and incompatible
with this protocol. Stage 3A-3C is a firmware setup/test checkpoint, not a phone
gateway. The future native app must use the protocol below, not the old
Threat Radar UUIDs.

## Advertising and GATT

Advertised service UUID: **b2c576a6-53a9-42e1-8c57-42d3faa7e43c**.
The name CALLISTO is in the scan response; use the service UUID as the scan
filter, not the display name or a persistent BLE address.

| Characteristic UUID | Name | Properties | Setup/test |
|---|---|---|---|
| b2c576a6-53a9-42e1-8c57-42d3faa7e43d | Capabilities | Read | After secure local approval |
| b2c576a6-53a9-42e1-8c57-42d3faa7e43e | Control | Write with response, Indicate | Hello/selection |
| b2c576a6-53a9-42e1-8c57-42d3faa7e43f | RX (phone to watch) | Write with response | Ordered test frames after selection |
| b2c576a6-53a9-42e1-8c57-42d3faa7e440 | TX (watch to phone) | Indicate | Echo of complete test frame |

All application reads/writes/indications require current locally approved,
encrypted, MITM-authenticated bonding with a 128-bit Secure Connections key.
Subscribing to an indication CCCD does not confer authorization. Both Control
and TX indications must be subscribed before sending Hello. No service
requests or arbitrary watch operations are implemented; bytes are diagnostic
fixtures only. Do not send private application data to the echo test.

## Capabilities record

Exactly 12 bytes; unsigned multi-byte fields are little-endian. No padded
native structures or strings. The base record fits the default ATT MTU.

| Offset | Size | Meaning |
|---:|---:|---|
| 0 | 1 | Major (1) |
| 1 | 1 | Minor (0) |
| 2 | 1 | Record length (12) |
| 3 | 1 | Reserved (0) |
| 4 | 2 | Feature flags: bit 0 SecurePairing, bit 1 GattFallback, bit 2 L2capCoc |
| 6 | 2 | Maximum logical application frame in bytes (0 until supported) |
| 8 | 2 | CoC PSM (0 until supported) |
| 10 | 2 | Reserved (0) |

Expected byte sequence when the CoC listener and buffers are ready:
`01 00 0C 00 07 00 00 01 81 00 00 00`. This reports secure pairing, GATT
fallback, CoC support, a 256-byte logical maximum and LE dynamic PSM 0x0081.
If CoC registration or allocation fails, the original GATT-only response is
`01 00 0C 00 03 00 00 01 00 00 00 00`. No CoC feature is advertised in that case.
Incompatible major version, malformed length/reserved fields or inconsistent
known feature flags fail closed. Unknown feature bits do not enable anything.
Do not infer transport readiness from characteristic discovery alone.

## Negotiation (2D)

Control envelope: 1-byte major, 1-byte opcode, 2-byte nonzero request ID,
2-byte payload length, payload. All multi-byte fields are LE. The envelope
parser reserves up to 64 payload bytes for later protocol revisions; this version
allows at most 20 bytes per characteristic value (14 control payload bytes).
Request IDs must increase strictly within a test session; responses echo the
request ID. No ID reuse or rollover within a session.

| Opcode | Direction | Payload |
|---|---|---|
| 1 Hello | Phone → watch | 12-byte client capabilities record; must support SecurePairing and at least one common transport. For CoC, echo the watch's PSM; it is not a phone-side listener. |
| 2 HelloReply | Watch → phone (indication) | 12-byte common capabilities: version 1.0, intersection of supported features, minimum of advertised frame limits, watch PSM if CoC is common or zero otherwise |
| 3 SelectTransport | Phone → watch | One byte: `01` = GATT, `02` = CoC; only a common transport is valid |
| 4 Status | Watch → phone (indication) | Four bytes: status `00` = accepted, selected transport byte, selected frame limit LE16 |

GATT-only example with a 256-byte client frame limit:

```
Hello:           01 01 01 00 0C 00 01 00 0C 00 03 00 00 01 00 00 00 00
HelloReply:      01 02 01 00 0C 00 01 00 0C 00 03 00 00 01 00 00 00 00
SelectTransport: 01 03 02 00 01 00 01
Status:          01 04 02 00 04 00 00 01 00 01
```

Wait for each indicated reply before the next operation. The server enables
GATT RX or the CoC admission gate (never both) only after the Status indication has been confirmed. Link-level indication
confirmation is handled by the phone BLE stack, not a custom GATT write.

## Native CoC transport (3A-3C)

With CoC supported on both sides:

```
Hello:           01 01 01 00 0C 00 01 00 0C 00 07 00 00 01 81 00 00 00
HelloReply:      01 02 01 00 0C 00 01 00 0C 00 07 00 00 01 81 00 00 00
SelectTransport: 01 03 02 00 01 00 02
Status:          01 04 02 00 04 00 00 02 00 01
```

Keep the approved GATT connection and both indication subscriptions alive. On
Android API 29+, create an authenticated LE CoC socket with
[`BluetoothDevice.createL2capChannel(psm)`](https://developer.android.com/reference/android/bluetooth/BluetoothDevice#createL2capChannel(int)),
then connect on the same peer/ACL. Do not use the insecure socket API.
The watch will reject any earlier, unrelated, unapproved, duplicate or too
small-MTU CoC request. The selected channel must be opened within ten seconds.
If no request was accepted within that window, the watch returns to transport
selection; explicitly select GATT with a new increasing request ID (e.g.
`01 03 03 00 01 00 01`). If any channel was accepted, disconnect, malformed
stream, security failure, lost credit or send failure ends the test instead of
replaying possibly delivered bytes using GATT. Stage 4 will own the longer-term
transport and reconnection policy.

The current watch receive SDU MTU is 240 bytes (one credit with the pinned
248-byte MPS); peer receive MTU must be at least 64 bytes. The logical frame
limit is still up to 256 payload bytes. CoC carries an ordered byte stream:

| Offset | Size | Meaning |
|---:|---:|---|
| 0 | 2 | Nonzero monotonically increasing frame ID LE16 |
| 2 | 2 | Logical payload length LE16, 1 to negotiated maximum |
| 4 | length | Opaque test bytes |

Example: `01 00 03 00 01 02 03` is a three-byte payload with frame ID 1. The
watch returns exactly those seven bytes. Read exactly four header bytes, then
the declared length, even if the socket returns shorter reads. Send at most one
record and wait for its entire echo before the next one. A record may span
several SDUs; do not assume a socket write/read or SDU is a message boundary.
Pipelined/interleaved/replayed records are not supported by this checkpoint.

One native receive credit is replenished only once the incomplete stream chunk
has been consumed, or the completed record's echo has been submitted. Native
TX stalls retain the outstanding SDU; resume only on the native unstall event.
No retry of an ambiguous SDU. A five-second progress deadline applies to partial
records and stalled sends. The diagnostics count complete RX records and TX
records submitted to NimBLE (not an application delivery acknowledgment),
credit stalls and denied channel requests. Compare echoes byte-for-byte on
the phone. Full-duplex/service APIs are deferred to the rest of Stage 3/4.

CoC Android acceptance: confirm rejection before Status confirmation; then
open immediately after Status, verify a 1-byte and a 256-byte split echo,
small reads, repeated records, no additional channel, an unopened socket
falling back to GATT, credit stall/resume, stalled send expiry, socket close,
screen exit, Off, re-pair, and memory/controller release after ten cycles.
This requires a native CoC-capable test client; a GATT-only inspector cannot
test a CoC socket. There is not yet a CALLISTO Android companion app.

## Fallback frames and backpressure (2E)

Stage 2 uses the default 23-byte ATT MTU: 20 bytes maximum value on both RX
and TX, regardless of whether a larger MTU was negotiated. Each value is a
six-byte header followed by 1–14 payload bytes:

| Offset | Size | Meaning |
|---:|---:|---|
| 0 | 2 | Nonzero logical frame ID, strictly increasing per session |
| 2 | 2 | Byte offset within the frame (starts at 0, multiples of 14) |
| 4 | 2 | Total logical payload length, 1 to negotiated frame limit |
| 6 | 1–14 | Exactly min(14, total - offset) bytes |

Write one fragment at a time with response. No gaps, overlap, changing frame
ID/length, replay, zero-length frames, or interleaving. The watch reassembles
one frame, then echoes its exact bytes and ID on TX. Wait until the complete
echo arrives before starting another frame. Each outgoing fragment waits for
its own ATT indication confirmation; there is never more than one Smart Link
indication in flight. An example three-byte RX and identical TX indication:

```
01 00 00 00 03 00 01 02 03
```

The ATT response means the bounded input slot accepted the write, not that
the UI has processed it. A temporary busy response (`0x11`, insufficient
resources) means not accepted; retry that exact fragment only after a short
delay, with a bounded retry count within the five-second step deadline.
Never retry an ambiguously successful write or indication. `0x08` is denied
authorization, `0x06` is wrong phase/missing subscription, `0x0D` is malformed
wire length/fragment. A syntactically valid but incompatible negotiation or
out-of-order accepted fragment closes the test; reopen Pair phone rather than
assuming success. A partial incoming frame is never echoed. Discard any
incomplete returned echo on disconnect rather than treating it as success.

The five-second progress deadline applies to an incomplete incoming frame and
each pending indication. Indication failure, loss of either subscription once
negotiation has begun, disconnect, security change, expiry or cancellation
revokes access and discards pending data. No background reconnect or automatic
retransmission. The whole approved session remains capped at 120 seconds.

## Diagnostics (2F)

The pairing dialog shows negotiation state, complete RX and confirmed TX
frame/byte totals, busy writes, rejected writes and terminal reason. Payloads,
bond keys and numeric comparison values are never logged. A single on-demand
256-byte reassembly/echo buffer and the eight-event PSRAM queue are released
once the host is quiescent. There is no extra worker or retained payload.

## Android hardware acceptance procedure

Use a native Android BLE inspection client supporting characteristic reads,
write-with-response and indications. App-specific permissions, connection callbacks and CoC
socket behavior will be implemented in the Android companion later.

1. Ensure Bluetooth mode is Auto or ON and no other BLE or Wi-Fi owner is
   active. Open Bluetooth > Pair phone. Keep the local watch dialog visible
   and unlocked; no Panel or remote screen control is allowed during setup.
2. Scan for the service UUID, connect to CALLISTO within 60 seconds.
   Android should ask for pairing. Compare the six-digit number on both
   devices (including leading zeros); confirm only if they match.
3. The watch must report Secure test session ready. Discover the service and
   read Capabilities. Verify the 12-byte record above. Attempt to read/write
   before local approval and verify rejection. Enable both Control and TX
   indications; send the example Hello and SelectTransport in order. After
   each reply, verify the matching request ID; the watch must report GATT
   fallback ready. Send the three-byte fixture, then compare a fragmented
   256-byte fixture byte-for-byte against its echo and verify RX/TX counters.
   Repeat with a smaller advertised client frame limit, and verify early RX,
   invalid lengths, duplicate frame IDs, gaps, busy writes and missing
   indications fail as defined. Unsubscribe or disconnect mid-frame and
   verify no partial frame survives. Use a larger negotiated MTU as a separate
   test; the Stage 2 value size must still be bounded to 20 bytes.
4. Stop or disconnect, verify the lease and queue release and Auto returns
   the controller to idle. In ON, the previous manual claim should recover.
   Repeat with a previously authenticated SC bond: the watch must require
   a local test-session approval again even if Android does not show a
   numeric comparison prompt.
5. Repeat with a denied comparison, wrong number, expired discovery,
   expired security window, screen lock/off, screen exit, Off while paired,
   second connection attempt, and reconnect without reopening Pair phone.
   No attempt should silently authorize a phone or disrupt another owner.
6. Test session expires 120 seconds after approval. Pairing accepts only SC
   authenticated 128-bit bonds; Just Works or unsupported pairing fails.
   Bond revocation and recovery from a mismatched/stale OS bond are deferred
   to explicit device management in Stage 4. Do not erase unrelated HID bonds
   or the watch NVS to work around a test failure.
7. Measure host restart time and largest internal heap before, during and
   after at least ten repeated tests; confirm Smart Power does not interrupt
   security negotiation. No measured memory/current benefit is claimed yet.

The eventual native Android app should use GATT for discovery/negotiation
and a secure LE CoC socket for primary transport (Android API 29+).
Persistent reconnect, selected gateway, background operation, network
requests, and phone location are outside this firmware checkpoint.
