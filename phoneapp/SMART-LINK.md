# CALLISTO BLE Smart Link - protocol v1 (Stage 4A-4C)

Android is the first native companion platform. The phone initiates a BLE
connection as central/GATT client; the watch advertises as peripheral/server.
The former Web Bluetooth Threat Radar page is historical and incompatible
with this protocol. Stage 4A-4C adds phone trust and foreground reconnect to the setup/test
checkpoint, not a phone gateway. The future native app must use the protocol below, not the old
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
| b2c576a6-53a9-42e1-8c57-42d3faa7e440 | TX (watch to phone) | Indicate | Echo or independent diagnostic test record |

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
| 4 | 2 | Feature flags: bit 0 SecurePairing, bit 1 GattFallback, bit 2 L2capCoc, bit 3 DuplexRecords |
| 6 | 2 | Maximum logical application frame in bytes (0 until supported) |
| 8 | 2 | CoC PSM (0 until supported) |
| 10 | 2 | Reserved (0) |

Expected byte sequence when the CoC listener and buffers are ready:
`01 00 0C 00 0F 00 00 01 81 00 00 00`. This reports secure pairing, GATT
fallback, CoC and duplex records, a 256-byte logical maximum and LE dynamic PSM 0x0081.
If CoC registration or allocation fails, the GATT-only response is
`01 00 0C 00 0B 00 00 01 00 00 00 00`. No CoC feature is advertised in that case.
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

Legacy GATT-only example (duplex not requested) with a 256-byte client frame limit:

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

Legacy echo example, with CoC supported on both sides but duplex not requested:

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
legacy watch echo returns exactly those seven bytes. Read exactly four header bytes, then
the declared length, even if the socket returns shorter reads. Send at most one
record and wait for its entire echo before the next one. A record may span
several SDUs; do not assume a socket write/read or SDU is a message boundary.
Legacy clients wait for their echo. Duplex clients may send and receive
independently; sequential records may share an SDU, but bytes of distinct
records must never interleave or be replayed.

One native receive credit is replenished only once the incomplete stream chunk
has been copied, or the completed record has been taken by the UI and any
retained SDU tail needs more bytes. It is independent of outgoing TX credits. Native
TX stalls retain the outstanding SDU; resume only on the native unstall event.
No retry of an ambiguous SDU. A five-second progress deadline applies to partial
records and stalled sends. The diagnostics count complete RX records and TX
records submitted to NimBLE (not an application delivery acknowledgment),
credit stalls and denied channel requests. Compare echoes byte-for-byte on
the phone. Service authorization and dispatch remain Stage 4 work.

CoC Android acceptance: confirm rejection before Status confirmation; then
open immediately after Status, verify a 1-byte and a 256-byte split echo,
small reads, repeated records, no additional channel, an unopened socket
falling back to GATT, credit stall/resume, stalled send expiry, socket close,
screen exit, Off, re-pair, and memory/controller release after ten cycles.
This requires a native CoC-capable test client; a GATT-only inspector cannot
test a CoC socket. There is not yet a CALLISTO Android companion app.

## Fallback frames and backpressure (2E)

The GATT fallback uses the default 23-byte ATT MTU: 20 bytes maximum value on both RX
and TX, regardless of whether a larger MTU was negotiated. Each value is a
six-byte header followed by 1–14 payload bytes:

| Offset | Size | Meaning |
|---:|---:|---|
| 0 | 2 | Nonzero logical frame ID, strictly increasing per session |
| 2 | 2 | Byte offset within the frame (starts at 0, multiples of 14) |
| 4 | 2 | Total logical payload length, 1 to negotiated frame limit |
| 6 | 1–14 | Exactly min(14, total - offset) bytes |

Write one fragment at a time with response. No gaps, overlap, changing frame
ID/length, replay, zero-length frames, or interleaving within one direction. The watch reassembles
one incoming frame. In legacy echo mode it echoes the exact bytes and ID on
TX; wait until the complete echo arrives before starting another frame. Each outgoing fragment waits for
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
bond keys and numeric comparison values are never logged. On-demand RX and TX frames and the eight-event PSRAM queue are released
once the host is quiescent. There is no extra worker or retained payload.

## Independent duplex records (3D-3F)

Request bit 3 in Hello to activate the independent send/receive contract.
With both transports, Hello and HelloReply contain flags `0F 00` instead
of `07 00`; with GATT only, use `0B 00` instead of `03 00`. The wire
format, UUIDs, request IDs and version stay unchanged. If bit 3 is absent
from the reply, use the legacy stop-and-wait echo contract.

- In duplex mode, frame IDs are independent in **each direction**. They
  increase strictly from a nonzero value, never wrap; start a fresh session
  before exhausting the ID space. Watch-originated IDs begin at 1.
- Diagnostic echo continues to return the original payload, but with the
  next watch TX ID rather than the phone RX ID. The watch's **Send test**
  button queues a one-byte `A5` record without any incoming data. It is
  available only during an approved, duplex-selected session and disabled
  while the bounded TX slot is busy. Do not confuse this fixture with a
  service response; no service messages or application request IDs exist yet.
- CoC is a stream: one receive SDU may contain the tail of a record and the
  beginning of another. The firmware holds only one complete RX record plus
  at most one SDU tail; credits stop until RX is consumed. GATT admits only
  one queued write and one RX frame; it reports Busy until the next fragment
  can be accepted. TX progression is independent, including CoC TX stalls.
- The generation-scoped UI adapter copies at most 256 bytes per submitted
  frame; `Accepted` means local queue admission, not remote delivery.
  `WouldBlock` means no slot/data; `NotReady` means the session or duplex
  contract is unavailable. No automatic transport switch after any CoC
  channel is admitted. On a terminated session, discard pending fragments
  and records. A fresh session needs fresh negotiation.
- The independent RX partial and TX progress deadlines are five seconds.
  A complete RX record may remain unread with backpressure until consumed
  or the approved session ends. GATT TX is counted on confirmation; CoC TX
  is counted when all SDUs have been submitted/resumed by NimBLE, not when
  a phone service has accepted the record.

### Native Android probe

The source-only [SmartLinkCocProbe.java](android-test/SmartLinkCocProbe.java)
is a small API 29+ test helper, not an APK or companion app. A native test
Activity must request the appropriate Bluetooth permissions, discover and
pair, subscribe to both GATT indications, negotiate duplex CoC and keep the
GATT connection alive. Immediately after the CoC Status indication, invoke
`SmartLinkCocProbe.run(device, negotiatedPsm, negotiatedLimit, onConnected)`
on a background test thread. Its callback should post a prompt to the
Android UI to tap **Send test** on the watch once.

The probe opens a secure socket, starts a reader independently of its
writer, sends a negotiated-maximum record with phone ID 17, verifies an
echo and independent watch fixture with watch IDs 1 and 2 in either payload
order, then verifies a short echo (phone ID 18, watch ID 3). A 30-second
watchdog closes the socket to release blocked native operations. The caller
owns GATT teardown and must treat any error as a failed session, not replay
ambiguous records. Android SDK compilation and physical execution of this
helper remain to be done.

Additional acceptance: hold outgoing credits while continuing incoming
records, validate backpressure on unread RX, read/write with independently
scheduled threads, split headers, coalesce sequential records, stop during
partial/stalled transfers, reject repeated IDs in either direction, and
repeat the **Send test**/echo sequence with duplex GATT fallback. Measure
actual throughput, latency, heap and current on hardware; CI cannot certify
them.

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


## Trusted phone enrollment and foreground reconnect (4A-4C)

The firmware now has two local actions in Bluetooth. **Pair phone** is the
unchanged Stage 3 diagnostic; it does not persist application trust.
**Smart Link** manages exactly one trusted phone.

1. Open Smart Link > Enroll phone. Connect to the service from the intended
   Android device. For a new bond, complete the matching numeric comparison.
   For an existing authenticated SC bond, verify the device is the phone you
   intend to enroll.
2. After link security, tap **Trust phone** on the watch. Enrollment itself
   never permits data writes, capabilities reads or CoC admission; wait for
   the watch to report Enrollment saved and disconnect. The Android test
   client should treat that disconnect as expected. It must not attempt Hello
   or open CoC during enrollment.
3. Reopen Smart Link > Connect, reconnect using the same bonded Android
   device. The watch checks the stable resolved identity and stored SC key,
   then checks the live encrypted/authenticated connection. The matching
   bond automatically reaches Trusted test session ready, without another
   local numeric comparison. The app must still enable both indication
   subscriptions, read Capabilities, and negotiate **DuplexRecords** and its
   chosen transport on each session. The existing 120-second diagnostic and
   Stage 3 CoC probe apply.
4. Close/stop the session. Reopen Connect and test after a watch reboot and
   phone address rotation. An unrelated phone, changed/missing bond, SC
   downgrade or new pairing attempt must not be able to read Capabilities
   or negotiate a trusted link. The watch should release the test lease
   after an unsuccessful connection. Do not retry an ambiguous record.
5. Smart Link > Forget phone > Forget removes the application trust grant;
   it does **not** delete the OS BLE bond or HID keys. Reconnect is refused
   until explicit enrollment again. If the watch reports Forget failed,
   treat the previous persistent grant as potentially still stored and retry
   the operation. No background reconnect is enabled in this checkpoint.

On-device verification is required for identity resolution with Android
private addresses, restored SC LTK lookup, NVS persistence and failure
recovery. No native companion APK, background service, network gateway,
phone location service or automatic reconnection is enabled yet.


## Persistent Smart Link sessions (4D-4F)

On the watch, enroll the intended Android phone before selecting **Keep
connected**. The watch now advertises independently of the menu, with
bounded retry windows. The Android side must reconnect using the existing
authenticated SC bond (not fresh pairing). No new OS permission or service
grant is implied by this opt-in.

1. Use the same authenticated GATT discovery/indications and Stage 3
   transport selection. In persistent mode the watch advertises feature bit
   4 (0x0010, ServiceSessions) in addition to DuplexRecords. Echo both
   bits in Hello, with a frame limit of at least 4; prefer secure CoC, fall
   back to GATT using the existing selection rules.
2. After selecting the transport, wait for watch record ID 1, payload
   `01 01 01 00` (session version, probe kind, probe ID LE16). Validate it;
   send phone record ID 1, payload `01 02 01 00` (reply kind). The watch
   waits up to 10 seconds for this exact reply. On CoC the entire records
   are `01 00 04 00 01 01 01 00` and `01 00 04 00 01 02 01 00`.
   On GATT use the ordinary complete data fragments, including their six-byte
   headers. The Stage 3 helper now has `persistentReply` and
   `completePersistentHandshake` for already authenticated/negotiated
   sessions; caller owns deadlines, Android permissions and the socket.
3. Only after the reply is validated is the watch's manager session online.
   Subsequent data IDs increase independently from 2 in each direction.
   Do not replay a record or resume a socket across reconnects. A lost
   subscription, closed ACL/CoC, security change or protocol fault revokes
   the generation. Keep both GATT subscriptions and the selected transport
   alive, even while the watch screen is locked or off.
4. Test disconnect, a missing or malformed reply, changed bond, Bluetooth
   Off/Auto, Wi-Fi demand, scanner and exclusive tool use, as well as
   Disable link and Forget. Verify a new generation and a fresh probe on
   each successful reconnect; no data should be echoed in persistent mode.

This is the readiness protocol and firmware service-session boundary, not a
released Android companion or VPN. Stage 5 defines actual gateway/service
requests. The phone app must eventually own robust background reconnection
and OS lifecycle handling; do not treat an authenticated BLE session alone as
proof of mobile Internet availability.


## Gateway service discovery and network status (5A-5C)

Optional GATT Hello feature **GatewayServices** (bit 5, 0x0020) requires
DuplexRecords and ServiceSessions, and a negotiated record payload limit
of at least 12 bytes. The Stage 4 readiness probe is unchanged. The
following records use the existing independently increasing transport record
IDs over either GATT fragments or CoC stream framing. Legacy Stage 4 clients
do not echo bit 5 and receive no new requests.

### Application envelope (version 1)

| Offset | Length | Value |
|---|---:|---|
| 0 | 1 | version 1 |
| 1 | 1 | kind: 0x10 request, 0x11 reply, 0x12 update |
| 2 | 1 | service 1: gateway control |
| 3 | 1 | operation 1: capability/network snapshot |
| 4 | 2 | request ID, LE16; nonzero for request/reply, zero for update |
| 6 | 2 | payload size, LE16 |
| 8 | variable | exact payload, no trailing bytes |

Only the watch initiates requests. The phone returns the same service,
operation and request ID. IDs start at 2 (ID 1 is reserved for the probe)
and never wrap within a BLE generation. An empty status request is:

```
01 10 01 01 02 00 00 00
```

A successful reply/update body is four bytes: result 0, service bitmask
LE16, network flags byte. The service bitmask is bit 0 TCP relay,
bit 1 location, bit 2 computation. Only offer actually implemented and
authorized services; the current fixture offers none. The network flags
are bit 0 default network present, bit 1 Internet-capable, bit 2 validated,
bit 3 cellular, bit 4 Wi-Fi, bit 5 metered. Validated requires Internet and
present; all other flags require present. Unknown bits and malformed
lengths are rejected. An error reply instead contains exactly one result
byte: 1 denied, 2 unavailable, 3 unsupported, 4 error.

Example: the phone has validated metered mobile data but no relay:

```
01 11 01 01 02 00 04 00 00 00 00 2f
```

After a successful correlated reply, the phone may send coalesced
network-change updates with ID zero and the same service mask or a subset.
An update cannot grant a new service; a new explicit query is required.
Example: all network flags cleared after a default-network loss:

```
01 12 01 01 00 00 04 00 00 00 00 00
```

The watch waits at most 10 seconds for a response, ignores late/duplicate
answers, and does not retry the same request after it was queued. A new
generation requires a fresh query. Status expires after 120 seconds; when
needed, the watch can issue another query rather than polling continuously.

Android helper `android-test/SmartLinkGatewayStatus.java` reads Android's
default network capability metadata using `ACCESS_NETWORK_STATE`. It
does not read SSID, addresses or location, open sockets, fetch URLs, create
a VPN or start a background service. Its output is an application payload,
not a GATT or CoC transport record. The caller must own the secure session,
record IDs, subscriptions and coalesced Android NetworkCallback lifecycle.
Validated network status is Android's last connectivity assessment, not
proof of reachability to a particular destination.

For hardware testing, echo the optional feature only with a client that
will answer the status query. Try phone cellular/Wi-Fi/offline transitions,
permission denial, old/duplicate/malformed responses, reconnect and stale
status. The watch should show the correct phone state and never indicate
a usable phone relay until the actual transport is implemented.


## TCP byte relay and verified HTTPS (5D-5F)

GatewayServices remains optional. The Android companion offers TCP relay
(bit 0) only after the user explicitly starts its gateway foreground service.
For relay use the negotiated application frame must be at least 64 bytes.
Service 2 uses the same application envelope and independent request IDs
starting at 2, increasing without reuse within a generation. Control service
1 retains its existing independent ID sequence. One socket and one outstanding
relay request are permitted. All reply bodies start with a result byte.

| Operation | Request body | Successful reply body |
|---|---|---|
| 1 Open | lowercase public DNS hostname, 1�95 ASCII bytes, no terminator | 0 |
| 2 Write | 1 to frame-limit minus 8 opaque TCP bytes | 0 (all accepted) |
| 3 Read | maximum bytes LE16, 1 to frame-limit minus 9 | 0 followed by 0 to requested bytes |
| 4 Close | empty | 0 |

Result 1�4 are existing errors (one byte only). For Read only, result 5
(one byte) means TCP EOF; result 0 with no bytes means no data before the
phone's bounded read timeout. A TCP EOF is not a TLS close_notify.
The phone resolves on its validated default network and connects only to
an admitted, already resolved public IPv4 address on port 443. Initially
VPN, private/link-local/reserved addresses, IPv6-only destinations, IP
literals and non-public DNS suffixes are rejected. It never follows URLs,
redirects or phone LAN requests. TLS records are opaque to the phone;
only the watch verifies certificates and decrypts responses.

The watch exclusively dispatches service 1 and 2 after the authenticated
Stage 4 probe. No inbound watch commands, socket listeners or arbitrary
service grants exist. Every request has a 10-second reply deadline; a
successful close keeps Smart Link online. On uncertain socket state,
policy revocation, session loss or timeout, revoke the application session
and close phone socket. Never reconnect/replay an ambiguous socket or
transfer. A default-network loss closes the Android socket even while the
BLE link may remain. Network status reflects validated Internet, not the
reachability of an individual host.

### Android companion

Open `phoneapp/android` in Android Studio with Android API 35 / JDK 17,
or use Gradle 8.9: `gradle -p phoneapp/android testDebugUnitTest assembleDebug`.
The dedicated GitHub workflow builds the debug APK for download; it is not a
signed release. Android minimum API 29. No Google Play services dependency.
The app requires Bluetooth scan/connect permissions (location permission
only for scanning on Android 10/11), network state and Internet, and a
connected-device foreground service notification.

1. On the watch, Bluetooth > Smart Link > Enroll phone. In the Android app
   Find watch, select CALLISTO, then Enroll selected watch. Confirm matching
   numeric comparison and Trust phone on watch. Enrollment connection stops
   on disconnect or after 60 seconds; no gateway is activated by enrollment.
2. Enable Keep connected on the watch. On Android select the enrolled
   watch from Show bonded devices (verify device identity). Start HTTPS
   gateway explicitly. The app never initiates fresh pairing in gateway mode.
   Expect CoC by default; on failure a fresh retry attempts GATT, then retries
   CoC if GATT fails. Stop from the app or notification. Explicitly restart
   after process death/reboot.
3. With Wi-Fi on the watch disconnected and Bluetooth allowed, verify
   the watch reports Phone/mobile data or Phone/Wi-Fi as Internet gateway.
   Refresh Weather from an existing/fresh watch GPS fix. Verify TLS validation
   and normal forecast cache; no watch Wi-Fi lease should open.
4. Test Wi-Fi already associated (Wi-Fi remains preferred), Wi-Fi OFF,
   no phone Internet, stale status, Bluetooth OFF, Internet OFF during
   every operation, loss of bond, watch power-save/suspend, screen locked,
   app stop and phone Wi-Fi/cellular switching. Test CoC and GATT,
   certificate/hostname failure, stalled/truncated HTTP and reconnect
   without socket replay. Observe internal heap and battery on actual
   devices. Neither simulator nor Android compile can certify radio behavior.

This is the first application relay, not IP-level BLE tethering. Location
and compute services remain unimplemented and require explicit separate
permission/grants. Other watch network tools are not migrated yet.
