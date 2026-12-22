# BLE architecture

## Stage 1: single NimBLE host (implementation checkpoint)

The existing `twatch_ultra` environment now pins NimBLE-Arduino 2.5.1.
The rollback reference is `baseline/bluedriod-cutoff`; there is no dual-host
or alternate Bluetooth build environment. `ble_nimble_host.cpp` owns the
ESP32 controller/VHCI and native NimBLE host lifecycle. Startup requires
host synchronization, and shutdown waits for the host stop acknowledgement
and event-loop exit before freeing resources. A timeout retains controller
ownership; it does not force deinitialization. NVS initialization errors
fail closed without erasing settings. The 40 KiB contiguous internal heap
guard, boot-risk breadcrumbs, radio transition lock, and Wi-Fi/BLE exclusion
remain in force.

The Bluetooth manager shares one passive scan among up to four consumers
(50 ms scan interval, 30 ms window, duplicate filtering disabled). Each
legacy HCI advertisement is copied into a 64-report PSRAM queue; the UI
drains up to 16 reports per pass. The neutral record preserves RSSI, event
type, address type, canonical address byte order and up to 31 raw bytes.
Overflow is counted, never blocked. Registration changes invalidate queued
reports; observations older than one second are discarded and counted instead
of being associated with a new location or creating delayed alerts. The last
scanner closes its queue; manual ON and non-scanning
leases do not require a queue. All passive consumers now use the neutral
BleAdvertisement record directly;
the Bluedroid scan adapter and simulator API mocks are removed. Extended
reports and active scanning remain out of scope.

- Bluetooth status reports the actual host, passive scan state, controller
  address and connection count.
- BLE Audit, Analyze, Scanner, Wardriver, signatures/monitor and Drone ID
  share the same bounded passive scanner.
- GATT Explorer promotes its own sole scan lease to an exclusive client
  lease for the selected peripheral, discovers services/characteristics only
  (16 services, 48 result rows, 8-second connect and 20-second overall limit),
  and closes the connection and host before releasing that lease.
- Test Advertisements and RID Spoof use nonconnectable native advertisements
  with a 30-second NimBLE host deadline. Only explicit test transmissions
  are allowed. RID uses a fixed clearly marked test identifier and the
  normal host address, without rotating or impersonating identities.
- Mouse uses the native NimBLE HID service with encrypted input, bonding,
  cached battery level and a non-blocking input-report release. Smart Power
  may slow disconnected advertisements, never an active HID connection.
- Both advertisement tools, GATT Explorer and Mouse have typed exclusive
  owners. An owner cannot interrupt another consumer; incomplete teardown
  retains the lease for retry. Manual ON is restored after a connection
  owner has fully stopped the host.
- The old unauthenticated Phone Link and automatic nearest-tracker ring are
  disabled, not carried onto the new transport. The PM8 interval adapter now
  uses a native connection handle; no production phone session attaches yet.

Next milestones, in order:

1. Verify Stage 1 with both CI workflows, the linked firmware map, and the watch.
2. Stage 2: lightweight GATT discovery, capability negotiation, secure
   connections, fallback transport.
3. Stage 3: L2CAP CoC primary bidirectional, credit-controlled transport.
4. Stage 4: BLE Smart Link Manager, trusted phone sessions and reconnection.
5. Stage 5: Connectivity Manager, with Wi-Fi/BLE gateway selection and
   request management. Smart Power governs connection parameters and energy
   across the layers.

## Stage 2A-2F: Smart Link GATT setup and fallback (Android first)

The phone is the BLE central/client; CALLISTO is the peripheral/server. See
[Smart Link v1 wire contract and Android test procedure](../phoneapp/SMART-LINK.md).
This is a temporary setup/test capability, **not** a trusted phone service or
an Internet gateway. The old Threat Radar Phone Link remains disabled.

- `ble_smart_link_protocol.h` specifies the independent service UUID family,
  a fixed 12-byte capabilities record, control envelope and data fragments.
  Version 1.0 reports SecurePairing + GattFallback, frame limit 256 and
  CoC PSM zero.
- `ble_smart_link_gatt.cpp` registers one service and four characteristics on
  the existing NimBLE host. Control negotiates common capabilities and selects
  GATT; RX and TX implement a diagnostic echo after the selected transport's
  status indication is confirmed. No gateway or other service dispatch.
- Bluetooth > **Pair phone** creates the local setup dialog on demand. Only
  one central is allowed. Advertising is limited to 60 seconds at 100-150 ms
  intervals. Connection security/local approval has a separate 30-second
  limit; the approved test session lasts at most 120 seconds.
- Security: LE Secure Connections only, MITM authentication, bonding,
  128-bit keys, watch DisplayYesNo numeric comparison. The user must match
  the digits on both devices. Legacy/unsupported pairing actions fail closed.
  An existing SC-authenticated bond also requires explicit local approval
  of every test session. No bond is silently removed or replaced.
- Capability reads, control/data writes and indications require a live encrypted, authenticated bonded link,
  the current locally approved session and an unexpired deadline. The
  stored SC attribute is verified on approval; the temporary key record
  is wiped, never logged. Do not mistake an encrypted link for application
  trust: Stage 4 must separately authorize service access.
- Eight fixed-size events in an on-demand PSRAM queue cross from host to UI.
  The UI consumes at most eight events per tick; overflow revokes access.
  `ble_smart_link_transport.h` is a UI-owned pure negotiation/framing engine;
  one on-demand 256-byte logical frame buffer doubles as RX reassembly and
  TX echo storage, with fixed 20-byte ATT values and one indication in flight.
  No permanent background task, unbounded buffer or service dispatch.
  Control/RX writes reserve one bounded input slot; busy is reported as an
  unaccepted ATT write, not a successful drop. Strict ordering, nonzero
  increasing IDs and a five-second incomplete-frame/indication deadline
  prevent overlapping frames and ambiguous retries. Both indication CCCDs
  must be enabled; subscription loss during negotiation/transfer ends setup.
  The dialog reports confirmed RX/TX frame and byte totals, busy/rejected
  writes and stop reason; it does not log payloads or secrets.
  UI confirmation includes the current session generation and displayed
  number; stale confirmations are rejected. The pairing dialog is excluded
  from local screenshots and Panel screen capture/control.
- Leaving the screen, lock/screen-off, cancel, Off, shutdown, timeout and
  disconnect stop the test. No reconnect or advertising retry is initiated
  automatically. A failed teardown retains the exclusive lease, with bounded
  retry cadence; no new owner is admitted until host cleanup completes.
  Existing manual ON is restored using the manager's existing policy.
- The temporary SmartLinkSetup exclusive lease prevents disruption of
  Scanner, BLE Audit, GATT Explorer and Mouse. A persistent phone link will
  need a shared connection lease/coexistence design in Stage 4; do not allow
  this temporary exclusive lease to become an always-on phone connection.
  PM8 protects the test session without requesting adaptive intervals.

Stage 3 supplies CoC; Stage 4 supplies trusted device enrollment/revocation, persistent
reconnection and service authorization. The Android native companion app
will use this same wire contract; it is not yet implemented.

## Stage 3A-3C: native LE CoC bring-up

- The existing firmware build enables `CONFIG_BT_NIMBLE_L2CAP_COC_MAX_NUM=1`
  for the pinned NimBLE-Arduino 2.5.1 host. EATT remains disabled. No second
  host, alternate environment, vendor-source patch or permanent task.
- `ble_smart_link_coc.*` registers one listener at LE dynamic PSM 0x0081
  after acquiring the same SmartLinkSetup lease. GATT advertises CoC only
  after listener and memory admission succeed; otherwise the unchanged
  Stage 2 GATT fallback remains available. Hello intersects features and
  selected frame size. A successful CoC Status indication **confirmation**
  on the host task arms the same-handle, authenticated, locally approved
  CoC accept gate. A CCCD alone, PSM knowledge or ATT write response never
  authorizes it. There is one native channel and no automatic reconnect.
- CoC accepts an SDU MTU of 240 bytes, fitting exactly one receive credit
  with the pinned 248-byte MPS; the build statically checks this assumption.
  The peer's SDU MTU must be at least 64, bounding each 260-byte record to at
  most five outbound segments. One 256-byte logical payload plus four-byte
  frame header is reassembled independently of SDU boundaries. Diagnostic
  echo only: no service invocation, packet relay, independent full-duplex
  application streams or new Internet authorization in this checkpoint.
- Two on-demand 320-byte native mbuf blocks plus one bounded PSRAM stream
  buffer preserve a one-SDU credit window and avoid consuming MSYS buffers
  for complete application records. Native packet assembly still uses the
  normal host/controller pools. The pinned host does not clear its stored
  RX pointer when calling DATA_RECEIVED; keep that mbuf channel-owned until
  `recv_ready` installs the replacement, then free the old pointer. On
  teardown the pinned host frees its retained RX/TX slots; release the
  application pool only after cooperative host quiescence. A stalled TX SDU
  is owned by NimBLE until its unstall/error callback; no resend or freeing
  it from UI. CoC pointers, stream processing and nonblocking credit/TX
  operations remain on the host task; only bounded counters cross to UI.
- The test session preserves the Stage 2 120-second local approval, screen
  privacy, cancellation and radio Off behavior. If no CoC request has been
  accepted within ten seconds after Status, close its admission gate and
  return to selection for explicit GATT fallback. Once admitted, ambiguity
  (disconnect/send/protocol failure) ends the session, never silently replays
  bytes. Five-second partial-record and stalled-TX deadlines are enforced.
- Pairing UI shows selected transport and CoC completed RX/submitted TX
  record/byte counters, stalls and denied channel requests. Simulator tests
  cover confirmation ordering, same-handle gate, 1/256-byte split echo,
  credit stall/resume, duplicate and oversized frames, unopened fallback,
  optional setup failure, transfer timeout, socket loss, Off and failed
  host stop. Native credit behavior, pool accounting, Android interoperability
  and memory/current/throughput are hardware validation items, not measured.

## Stage 3D-3F: independent bounded transport and validation checkpoint

- Optional `DuplexRecords` (bit 3) in the existing capabilities record
  enables independent per-direction IDs on either selected transport.
  Legacy peers retain exact echo IDs and payloads. Modern peers negotiate
  the bit explicitly; watch TX IDs start at 1 with no rollover.
- The UI-only `smart_link_send` / `smart_link_receive` interface checks
  the active generation, selected phase, local approval, radio policy,
  secure handle, subscriptions and deadlines. It copies bounded frames;
  it does not dispatch services, wait for the peer or retry a possibly
  delivered record. Default setup remains diagnostic echo; non-echo mode
  requires duplex negotiation and still has the temporary setup lease and
  local approval requirements. Stage 4 will own the persistent lifecycle.
- GATT replaces the aliased echo buffer with two 256-byte RX/TX payload
  slots. Each direction has its own progress state; a pending TX indication
  cannot release the bounded RX write gate. Legacy GATT echo keeps its
  stop-and-wait admission behavior.
- CoC replaces the single echo buffer with separate framed RX and TX slots
  (260 bytes each), a bounded 240-byte SDU tail, and atomic ownership
  handoffs. The native pool increases from two to three 320-byte blocks
  because a stalled TX mbuf can coexist with the old RX mbuf and its
  replacement. Stored buffers remain tagged, on-demand PSRAM; no additional
  permanent thread, growing queue or per-record allocation is introduced.
  One coalesced native work event lets the existing NimBLE task submit UI
  TX and return RX credits; the host owns this event and deinitializes it
  after task exit, before native port teardown or manual ON restoration. No native channel pointer or mbuf crosses to UI.
  Completed-read backpressure is independent of native TX stall/resume;
  partial RX and TX each have a separate progress deadline.
- The same fail-closed fallback policy remains: only an unopened CoC may
  be explicitly reselected to GATT; an admitted CoC failure ends the
  session. A new generation rejects stale send/receive calls. Teardown
  revokes authorization before quiescing the host and scrubs/releases
  both frame slots, tail and native pool afterward.
- The setup UI exposes **Send test** in duplex mode alongside the echo
  counters. It sends one fixed non-sensitive byte without any phone RX, so
  the user can verify independent watch TX over both selected transports.
- Regression coverage includes independent send before RX, RX during
  pending TX/credit stall, coalesced records and split headers, RX
  backpressure, negotiated limits, stale generation, exactly-once
  unstall accounting, and the Stage 1-3C legacy and teardown paths.
  Source-only Android native socket probe and detailed acceptance steps
  are in [Smart Link v1](../phoneapp/SMART-LINK.md). Firmware and simulator
  CI plus Android hardware verification remain validation gates; the
  probe is not a built APK. No throughput/current results are claimed.

## Stage 4A-4C: BLE Smart Link Manager trust and foreground reconnect

One Android phone can be enrolled at a time. The existing **Pair phone**
button remains a temporary diagnostic (never enrolls or replaces trust).
**Smart Link** opens a separate locally protected manager dialog.

- **4A – Trust record:** the manager stores a single versioned 34-byte
  NVS record in `smart-link/trust-v1` (version, present flag, SHA-256
  fingerprint). The fingerprint binds the resolved peer identity type and
  bytes to the stored authenticated Secure Connections 128-bit peripheral
  LTK, with a versioned domain separator. No raw LTK, name, MAC address
  or application payload is persisted by the manager. This is a local
  trust decision, separate from the native OS bond and Internet/service
  authorization. The existing NimBLE key store remains responsible for
  link security. A missing, malformed or unavailable record does not
  authorize a peer. There is no implicit replacement.
- **4B – Enrollment and revocation:** Enroll phone opens a bounded
  discovery/security session, with the same numeric comparison requirement
  for new bonds (an existing authenticated SC bond can also be explicitly
  enrolled). A separate **Trust phone** confirmation after successful
  security is required for persistent trust. Approve only when the intended
  phone is connected; no remote action can grant trust. Enrollment
  disconnects after committing trust and does not admit GATT data or
  allocate RX/TX or CoC buffers. Cancel, timeout, context loss, stale
  confirmation and write failure cannot authorize application data.
  **Forget phone** has an explicit confirmation; revoke application
  access before committing a durable empty record. Do not delete unrelated
  HID/OS bonds. If flash fails, report failure and refuse new trusted
  sessions in this boot until Forget succeeds; after reboot persistent
  storage may still contain the old trust if the write did not commit.
- **4C – Trusted foreground reconnect:** Connect advertises for at most
  60 seconds. Match the existing enrolled SC bond before initiating link
  security, and verify it again against the live encrypted authenticated
  128-bit bonded handle before admitting GATT/CoC. A changed identity,
  changed LTK, absent bond, fresh pairing or weaker encryption is rejected.
  The new session generation requires fresh duplex negotiation, supports
  the Stage 3 echo/Send test diagnostics, and has the same 120-second local
  session deadline. No local confirmation is needed for the matching
  enrolled bond, but the test must be started on the unlocked, visible
  watch. Exiting the protected dialog, locking, screen-off, Off, or
  disconnect releases the temporary setup lease. Existing scanners,
  exclusive tools, Wi-Fi exclusion and SRAM admission rules are unchanged.

The foreground checkpoint does not automatically enroll or connect.
Stage 4D-F below builds on the same trusted-bond lifecycle. Stage 5 remains
responsible for Connectivity Manager gateway selection and Internet requests.

Regression: fresh and existing-bond enrollment, second local confirmation,
no diagnostic enrollment, missing/changed/replaced bond rejection,
authenticated reconnect on a new handle, both transports, revocation
during failed teardown, storage failure/corruption, retention of the single
trust record across sessions and Off/scan admission. Simulator/UI checks
cannot prove the Android identity resolution and real NVS bond behavior;
test on physical hardware before enabling background connections.

### Checkpoint validation

Run the existing firmware and simulator CI builds. The new
`ble_nimble_host_manager` test exercises the actual shared lease/queue
manager against a simulated host, including startup/scan/stop failures,
allocation failure, bounded dispatch, queue overflow, membership changes,
Wi-Fi admission, typed exclusive leases, scan promotion, bounded advertisements,
stop retry, authenticated-handle interval negotiation, HID state transitions,
and independent owner release. It also covers local approval before any
application write, subscription admission, capability negotiation and lower
frame limit, 1/37/256-byte echo, confirmed indications, input backpressure,
replay/gap/length rejection, partial transfer deadlines, indication failure,
subscription loss, disconnect, Off and payload/lease cleanup. The simulator
screen regression exercises negotiation and echo counters in the local UI.
The tests cannot validate
actual VHCI, HCI timing, pairing interoperability or controller RAM consumption.

On the baseline branch and again on this checkpoint, record firmware image
size, free and largest **internal** heap before BLE, with manual ON but no
scan, with one scanner, and after the final release. The new host logs
`[BLE NimBLE]` before start, host ready, failed startup and stopped snapshots.
Record stop-to-idle time and repeat at least ten power cycles, also test
manual ON + shared scan, switching to Auto, Off during a scan, with a Wi-Fi
connection owned, and after background Smart Power entry. Allow the FreeRTOS
idle task to reclaim the exited host stack before measuring final heap.
Check the UI stays responsive, no owner or controller remains stuck, and
known advertisement data appears unchanged. Verify the linked firmware map
contains no live Bluedroid host entry points before declaring removal final.
No on-device memory numbers are claimed until measured.

## Tool design

The following sections describe the individual tool contracts.

The core **Bluetooth** tool opens the existing radio-status screen (also used
by the Power/swipe navigation). It is a protected system control, separate from
BLE Audit, BLE Spoof and Mouse. Quick Controls and the screen share the manual
power claim in `bluetooth_manager.h/.cpp` (renamed from the BLE Scan Manager).
Manual ON initializes the controller/host without registering a scanner.
Manual OFF releases that claim; a running tool may keep Bluetooth active,
and the screen reports that status. The last owner releases the controller.
Exclusive HID/advertiser admission continues to reject other active owners.
Task Manager can stop the manual claim as well as the individual tools.

Bluetooth Manager owns the shared hardware lease and typed exclusive owners. The future phone GATT service and transport will use the same manager, not a second stack.

BLE Audit uses the shared passive scanner and its existing privacy/pairing heuristics. Nearby advertisements enter a bounded queue and the signature engine evaluates raw advertising fields on the UI task before the discovery table can discard hits.

## Power policy and future mobile data

Smart Power Save observes scanner count, shared stack holds and exclusive
ownership. Mouse owns its GAP callback. It publishes completion events for
the UI to process and keeps pairing and connected reports at full priority.
See [PM8 behavior and hardware checks](power-save.md#pm8-bluetooth-power-saving).

The legacy Phone Link remains disabled. A BLE connection alone does not
authorize Internet access. The PM8A/B adapter in ble_link_power.h is for a
future authenticated data peripheral. It does not pair, authenticate, acquire
a radio, send payloads or expose a new service.

1. On the UI task, after authentication with a live connection and one
   shared stack lease, call ble_link_attach(handle). Keep the returned nonzero
   session token. Other GATT users remain protected by default.
2. Use ble_link_activity(token, traffic) for Routine, Transfer or Idle.
   Report Transfer before a burst, retain it through backpressure and report
   Idle only when queues drain. Saving requires five idle seconds and an
   eligible Smart Power decision. The transport must tolerate the old timing
   while negotiation is pending or refused.
3. Detach with ble_link_detach(token) on disconnect or authorization loss,
   before releasing the lease. A new token rejects stale activity and detach
   calls. Final stack release invalidates the lease generation.
4. The shared GAP callback publishes a single matching connection-handle completion.
   UI code checks the actual interval and latency. Only one request can be
   outstanding. Wait up to eight seconds, then retry after five and thirty
   seconds, at most three attempts per target. A changed target resets the
   retry budget. No rejection triggers controller teardown. The connection handle is session-local and excluded from diagnostics.


## Stage 4D-4F: persistent BLE Smart Link Manager

- **4D - Background ownership:** Smart Link > Keep connected is an explicit,
  durable opt-in (default off even for existing enrollments). Version 1 of the
  34-byte trust record now accepts flag 0 (empty), 1 (trusted only), or 3
  (trusted and enabled); the prior format is compatible. Disable link revokes
  the live session before writing the setting; Forget removes both flags and
  trust. A failed write is fail-closed for this boot and the user must retry
  Forget; the previous record may survive reboot. The authenticated app
  session is independent of the pairing dialog, watch screen and PIN lock.
  A separate foreground Connect test remains available and bounded.
- **4E - Reconnect and session:** advertise for 15 seconds, allow 30 seconds
  for security and 30 seconds for transport negotiation. Unsuccessful
  attempts back off 2/5/15/30/60 seconds (capped). A successful application
  probe resets the failure ladder. No new pairing, trust replacement, or
  automatic foreground diagnostic is allowed. Each reconnect gets a new
  generation and must negotiate DuplexRecords and ServiceSessions, elect
  CoC or GATT fallback, then respond to the watch's initial probe within
  10 seconds. No application traffic is exposed through the manager until
  the probe reply; no diagnostic echo runs in persistent mode. Generation-
  checked bounded send/receive support later request/service dispatch.
  The probe confirms application readiness, not Internet reachability.
  A negotiated healthy session is not subject to the old 120-second
  foreground test deadline. There is no periodic ping or new background task.
- **4F - Arbitration and power:** the dedicated shared lease permits passive
  scanner subscriptions while the link is active. Initial/reconnect GATT
  registration briefly pauses an existing passive scan, retaining its claims
  and restarting after registration. Unclassified non-scan holds still defer
  a new link until released.
  Disconnect or yield cooperatively recycles the native host, keeps other
  claims and restores scanning/manual power after adapter buffers are freed.
  This causes a short scan gap; failed cleanup retains ownership and retries.
  Exclusive tools may reclaim a sole link (or promote the sole scanner)
  without revoking trust. A yielded link waits 20 seconds before retrying.
  Wi-Fi On, powered Wi-Fi, jobs/sessions, Bluetooth Off, suspended admission,
  and boot recovery suppress background starts. A UI Wi-Fi request can yield
  the sole background link, while workers signal the UI and must retry normal
  admission; existing explicit manual or scanner claims are never evicted.
  The existing radio mutual exclusion and internal-heap guard still apply.
  Task Manager Stop disables the durable opt-in; Bluetooth Off only pauses it.
  Smart Power attaches the PM8 interval policy to a negotiated, probe-verified
  link; transfer and competing scans request Performance, idle Normal or
  Saving after the existing cooldown if eligible. The controller stays on
  during a live session; SDK controller sleep limits still apply.

The **BLE Smart Link Manager** menu and Task Manager expose the persistent link
state separately from one-shot pairing; the radio power diagnostics identify
it as a distinct consumer. No phone-side background Android app, network
gateway, location service, or remote service execution is shipped in Stage 4.
The Android protocol helper is source only. Native simultaneous scan/link,
host recycling, actual connection interval, latency and current require
hardware validation.



## Stage 5A-5C: Connectivity Manager and phone service discovery

The root `connectivity_manager` is above `wifi_manager` and
`ble_smart_link_manager`. It owns gateway selection and generation-bound
phone status requests, not radio startup, credentials, TLS or display
lifecycle. No new environment or worker is introduced.

- **5A - Gateway selection:** pure, request-scope-specific policy. Internet
  Access remains authoritative and independent of Wi-Fi/Bluetooth modes.
  Prefer an already connected, permitted Wi-Fi station. With no station,
  consider an authenticated, enabled Smart Link and a fresh phone status.
  LAN-only tools stay on the watch's local Wi-Fi subnet even when Internet
  Access is off. Suspension, exclusive sessions, jobs and switching block
  new admission. Choosing a route does not start a radio, evict an owner,
  connect to a saved network or grant a destination. Existing Wi-Fi callers
  retain their temporary lease and certificate/destination checks.
- **5B - Capability negotiation:** optional additive `GatewayServices` bit
  5, requiring DuplexRecords and ServiceSessions and a frame limit of at
  least 12. Older Stage 4 phones remain linked without receiving Stage 5
  records. CoC and GATT share the exact same application envelope. The
  phone reports coarse default-network presence, validated Internet,
  Wi-Fi/cellular and metered status, and a separate service capability
  mask. TCP relay, location and computation offerings are distinct;
  capability advertisement is not a user permission or service grant.
- **5C - Request lifecycle:** one bounded status exchange, starting with ID
  2 after the Stage 4 probe. Generation changes invalidate all prior
  capabilities, status and correlation IDs. Deadline 10 seconds including
  waiting for local enqueue; no ambiguous retransmission or automatic
  polling. An explicit refresh may start a later request. After a valid
  reply the phone may publish coalesced updates (no unsolicited service
  invocation or capability broadening). A status older than 120 seconds is
  unknown, not evidence of a gateway. No network packet, credential,
  request URL or user location is exchanged by this batch.

At the 5A-5C checkpoint a phone offer was only a candidate; 5D-5F
now make it usable when the negotiated frame limit is at least 64 bytes.
A Wi-Fi route still indicates an associated station, not verified Internet
reachability. The Smart Link menu and Wi-Fi Network Diagnostics share route
selection. Opening Smart Link requests a stale snapshot if possible.

## Stage 5D-5F: HTTPS relay, Android companion, first client

- **5D - Bounded relay:** one generation-bound stream at a time; a single
  fixed-size mailbox and stop-and-wait Open/Write/Read/Close operations.
  Service 2 uses its own strictly increasing request IDs. A worker may
  submit and await a result but never touches BLE drivers. The UI tick
  alone dispatches control/relay frames. A successful Close releases the
  reservation without disconnecting Smart Link. Lost generations, radio
  policy, Internet OFF, lost phone service/network, malformed replies or
  ambiguous timeouts invalidate the stream; uncertain sockets are cleaned
  up by tearing down the application link, not replaying an operation.
- **5E - Android source:** native API 29+ companion under
  `phoneapp/android` with explicit enrollment and foreground gateway start/
  stop, existing OS bond + watch trust, secure CoC preference and GATT fallback
  on a fresh session, bounded reconnect backoff, notification, network-change
  callback, and one network-bound TCP socket. No background auto-start after
  process death/reboot. The initial destination policy allows public DNS
  hostnames to port 443, public IPv4 only, on validated non-VPN default
  networks. No local subnet, IP literal, proxy listener, private resolved
  addresses, inbound service execution, location or compute grant.
- **5F - Weather:** first client using the root selector. Reuse associated
  Wi-Fi, otherwise prefer a ready phone; explicitly refresh stale phone
  status with a bounded wait, then preserve the old temporary Wi-Fi path
  if permitted. No Wi-Fi retry after an attempted relay operation. The watch
  applies Internet Access destination admission and owns the mbedTLS
  handshake, trust bundle, required certificate/hostname verification, TLS
  encryption and bounded HTTP/1.x parsing. Weather alone is migrated;
  other HTTPS tools retain current behavior. No Vault bypass, plaintext
  request forwarding, location-service sharing or remote computation.
  An 8 KiB PSRAM response and 90-second overall BLE deadline bound the
  first request. No new persistent firmware worker or separate firmware
  environment is introduced.

The native companion has a separate Android CI compile/test and debug APK
artifact. Native compilation, physical pairing, actual CoC/GATT behavior,
Android lock/background lifecycle, radio transitions, TLS time/heap and
energy measurement remain acceptance requirements. See
[Smart Link protocol](../phoneapp/SMART-LINK.md).

## BLE Audit: signatures and monitoring

* Open Signatures / Monitor, add rules, select individual rules or ALL/NONE, and tap MONITOR. A named discovery can prefill a rule using Save as signature.
* Rules combine a name match (exact/prefix/contains), optional AD-field prefix with hex bytes and whole-byte wildcards (??), and minimum RSSI. Fields are ANDed. Manufacturer/service IDs are represented by the leading bytes of their AD data in on-air byte order. A signature match is not a device identity or proof of a security issue.
* Up to 16 rules persist locally in NVS. Alerts use a 30-second per-rule cooldown and a 20-entry bounded history. Monitoring is opt-in and remains active until stopped, disabled in Tools Manager or killed in Task Manager. No GPS, device addresses, or cloud logging in the history.
* Settings includes a vibration toggle (on by default) and Keep last 20 alerts (off by default). When enabled, history is saved to NVS no more often than every 30 seconds during monitoring, and flushed when explicitly stopped. A sudden loss of power can lose the most recent unsaved matches. The history screen shows UTC when the watch clock is valid, otherwise uptime and whether the record came from a previous session. Turning off retention deletes the saved snapshot; CLEAR HISTORY also clears the in-memory list after confirmation.
* Signatures > Settings > IMPORT/EXPORT operates on `/BLE/signatures.json` on SD. Export writes a temporary file before replacing the previous file; import validates the entire file before replacing NVS rules. Both actions require a second tap; import requires monitoring stopped. If SD is unavailable or owned by USB, the action is rejected. An interrupted export may leave `signatures.bak` or `signatures.tmp` for manual recovery. Export a copy before importing to preserve existing rules.

### Built-in signature library

Signatures / Monitor > BUILT-IN exposes five opt-in groups, stored separately from up to 16 custom signatures. ALL/NONE affect the displayed library (built-in or custom). Selection persists after reboot; monitoring itself does not auto-start.

* Apple Find My: existing Apple manufacturer, subtype and record-length check.
* Meta devices: the six original identifiers and five exclusion identifiers.
* BLE serial modules: all 33 original name prefixes and both serial service UUIDs. A match does **not** establish that the device is a skimmer.
* Drone Remote ID: existing BLE service-data recognition (legacy BLE only), with the Basic ID decoder retained under BLE Audit > Drone ID.
* HID devices: existing HID service/solicitation identification.

Direct, fixed classifiers preserve original detection logic. No general OR/NOT expression language or changes to the custom signature schema are introduced. Scanner/Wardriver reuse the same pure Find My/serial classifiers; their explicit scan logging and Wardriver-only moving analysis remain separate from opt-in BLE Audit alert history. Group alerts use the same 30-second group cooldown.

The live scan labels matched groups, and Inspect advert shows a snapshot of the last raw advertisement. An explicit Save raw snapshot queues a local SD append to `/BLE/advertisements.txt`; nothing is saved automatically by this inspector. The snapshot can contain identifiers encoded by the broadcasting device. GATT Explorer is nested under BLE Audit; stop signature monitoring before opening it. Only connect to devices you own or are authorized to test. The old standalone Meta/Skimmers screens and Phantom advertiser are removed, as are the separate AirTag, Drone ID and GATT top-level tiles. No layout-name compatibility aliases are added.

### Portable signature schema (version 1)

```json
{
  "version": 1,
  "signatures": [
    {
      "label": "Lab beacon",
      "name": "TW-TEST",
      "name_match": "prefix",
      "min_rssi": -90,
      "ad_type": 0,
      "pattern": "",
      "enabled": 1
    }
  ]
}
```

Files are limited to 8192 bytes and 16 records. All fields are required; unknown or duplicate fields, invalid/truncated JSON, and invalid rules are rejected. `enabled` is 0 or 1, `name_match` is exact/prefix/contains, minimum RSSI is -120..0, and label/name are up to 24 printable ASCII characters (no pipe character). `ad_type` is decimal: 0 (no AD constraint), 255 (manufacturer), 22/33/32 (service data 16/128/32), 2/3/6/7 (UUID lists). Patterns are up to 16 bytes, space-separated hex or whole-byte wildcards. A constrained AD field requires at least one fixed byte. Empty rule lists are allowed and replace all existing rules.

## BLE Spoof: controlled lab tests

BLE Spoof replaces the standalone RID Spoof tile. The RID screen is nested and uses a fixed synthetic test fixture with a 30-second limit; use it only for isolated authorized receiver tests.

The lab beacon is non-connectable, with exclusive advertising ownership so it cannot take over phone-link or active scanners. TEST PROFILES provides four independently saved local slots. Each has an optional 12-character alphanumeric/underscore/hyphen suffix (the advertised name always starts with TW-TEST), a 5/10/30-second limit, and a 500/1000/2000 ms interval. Save & Select makes the chosen slot active for this session. Transmission requires an explicit START TEST and stops on timeout, screen exit, tool disable, task-manager stop or shutdown. No custom MAC, arbitrary raw payload, manufacturer impersonation or flood mode is added.

Optional audio notifications remain a follow-up; they must coexist with the alarm/timer speaker owner without interrupting it.

## Hardware validation

Verify passive matches on known test advertisements, rule selections after reboot, cooldown, import/export with USB ownership, opt-in history restoration/clear, and exclusive test beacon start/stop with a second receiver. Verify read-only GATT discovery, cancellation during connection and enumeration, refusal/timeout with a sleeping peripheral, both finite advertisement tests and automatic release, HID pairing/reconnection/reports and wake from slow advertising, and radio Off while each exclusive owner is active. Verify that manual ON survives owner release and no other scanner is interrupted. Confirm behavior on the physical watch before relying on alerts.
