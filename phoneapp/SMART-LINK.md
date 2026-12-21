# CALLISTO BLE Smart Link — protocol v1 (Stage 2A-2C)

Android is the first native companion platform. The phone initiates a BLE
connection as central/GATT client; the watch advertises as peripheral/server.
The former Web Bluetooth Threat Radar page is historical and incompatible
with this protocol. Stage 2A-2C is a firmware setup/checkpoint, not a phone
gateway. The future native app must use the protocol below, not the old
Threat Radar UUIDs.

## Advertising and GATT

Advertised service UUID: **b2c576a6-53a9-42e1-8c57-42d3faa7e43c**.
The name CALLISTO is in the scan response; use the service UUID as the scan
filter, not the display name or a persistent BLE address.

| Characteristic UUID | Name | Properties | Stage 2A-2C |
|---|---|---|---|
| b2c576a6-53a9-42e1-8c57-42d3faa7e43d | Capabilities | Read | After secure local approval |
| b2c576a6-53a9-42e1-8c57-42d3faa7e43e | Control | Write with response, Indicate | Reserved |
| b2c576a6-53a9-42e1-8c57-42d3faa7e43f | RX (phone to watch) | Write with response | Reserved |
| b2c576a6-53a9-42e1-8c57-42d3faa7e440 | TX (watch to phone) | Indicate | Reserved |

No application writes or indications are supported at this checkpoint.
Subscribing to an indication CCCD does not confer authorization.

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

Expected Stage 2A-2C byte sequence: `01 00 0C 00 01 00 00 00 00 00 00 00`.
Incompatible major version, malformed length/reserved fields or inconsistent
known feature flags fail closed. Unknown feature bits do not enable anything.
Do not infer transport readiness from characteristic discovery alone.

Reserved Control envelope (2D): 1-byte major, 1-byte opcode, 2-byte nonzero
request ID, 2-byte payload length, payload. All multi-byte fields are LE.
Initial reserved opcodes: 1 Hello, 2 HelloReply, 3 SelectTransport, 4 Status.
Maximum control payload 64 bytes; negotiation and fragmentation are not yet
implemented. Control writes are rejected until 2D.

## Android hardware acceptance procedure

Use a native Android BLE inspection client supporting service discovery and
read operations. App-specific permissions, connection callbacks and CoC
socket behavior will be implemented in the Android companion later.

1. Ensure Bluetooth mode is Auto or ON and no other BLE or Wi-Fi owner is
   active. Open Bluetooth > Pair phone. Keep the local watch dialog visible
   and unlocked; no Panel or remote screen control is allowed during setup.
2. Scan for the service UUID, connect to CALLISTO within 60 seconds.
   Android should ask for pairing. Compare the six-digit number on both
   devices (including leading zeros); confirm only if they match.
3. The watch must report Secure test session ready. Discover the service and
   read Capabilities. Verify the 12-byte record above. Attempt to read before
   local approval and verify rejection; verify no Control or RX write is
   accepted, and no TX/control indication is sent.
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
