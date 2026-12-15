# Web Panel: implementation phases
The panel is a local management interface, not an Internet server or a remote
command console. It uses the same firmware managers as the physical UI.

## Phase 1–4: initial implementation
- Open Panel on the unlocked watch, with a configured (non-default) watch PIN.
  Choose **Start direct AP** or **Start LAN**, and re-enter the watch PIN.
  If no PIN has been set, Panel shows **Set watch PIN** and returns to Panel
  when Back is pressed after configuring it. The status explains unmet radio
  and connection prerequisites instead of silently ignoring the start tap.
- Direct AP creates a private WPA2 WiFi network at `https://192.168.4.142`
  (gateway `192.168.4.142`, subnet `/24`). Its 10-character alphanumeric
  password is randomly generated once per device and stored in NVS, so phones
  can reconnect using saved WiFi credentials. Erasing NVS resets the password.
  The six-digit pairing code and TLS identity remain fresh per session.
  It is exclusive with other WiFi jobs; it does not bridge networks. Disconnect
  an existing STA connection first. LAN uses the watch's existing connected
  STA and leaves the connection intact when Panel stops.
- **Phone sign-in**. After PIN approval, Panel displays a single-use QR for
  up to 60 seconds. Join the watch WiFi first in direct AP mode. In LAN mode
  use the same local network. Scan to open the active watch IP over HTTPS.
  No hostname or proxy configuration is needed. Keep the QR private. Anyone
  on the local subnet who obtains it can use it until redeemed or revoked.
- The watch creates a fresh self-signed ECDSA certificate each session.
  Before accepting a certificate warning, tap the fingerprint on the watch
  and compare the full SHA256 value with the browser certificate. Stop if
  you cannot verify a match. There is no HTTP fallback.
- The browser clears the QR fragment and exchanges its random ticket via
  POST for the usual session token. Access level, session deadlines and
  protected actions remain unchanged. Lock, display off, leaving setup,
  pause or stop cancels an unused QR. **Show login QR** requires a fresh PIN.
- **Manual login** cancels the QR and shows the six-digit code. Open the
  displayed URL and enter the Panel username, password and code. Both
  options require the existing Vault credential and Panel grant at startup.
- All management routes require the token, held in browser memory only. Requests
  are restricted to the attached IPv4 subnet. No CORS or arbitrary console
  commands. No remote PIN change, Vault unlock, sensitive record access, raw protected
  filesystem access, firmware flashing or radio attack execution.
- The watch starts a 30 or 60 minute session with a separate 5 or 15 minute
  idle limit. Authenticated traffic (including Dashboard polling) and active
  data jobs keep the idle timer refreshed. A paused reservation alone does not.
  Idle pauses management and ends screen sharing. The watch keeps Wi-Fi, TLS,
  the access level and the original deadline. Unlock locally, open Panel and
  tap **Resume Panel**, then **Check connection** in the browser. The passive
  authenticated GET `/api/session/check` never refreshes idle time. Other API
  operations return HTTP 423 while paused. A watch-side extension can add 30
  minutes without resuming. Shutdown, WiFi Off, disabling Panel, IP change,
  disconnect, explicit Stop and session expiry still end it.
- An authenticated client can continue ordinary SD transfers while the watch
  is locked. Lock ends screen sharing and revokes protected approvals. Unlock
  locally for new logins, protected records or other watch controls.
- Both modes offer **Extend +30 min** beside the countdown. Five minutes before
  expiry a dialog offers the same action without pausing transfers. An empty
  authenticated POST to `/api/session/extend` adds 30 minutes to the current
  watch deadline and returns `session_ms`. Dismissing the prompt keeps the
  deadline. Activity alone never extends it or revives an expired session.
- One TLS connection, bounded requests (8 KiB) and responses (16 KiB except the bounded screen snapshot); UI-owner
  mailbox serializes management actions instead of invoking LVGL/storage
  managers from the HTTP worker. Free SRAM admission is conservative; if TLS
  cannot fit, Panel refuses to start rather than falling back to plaintext.
- Dashboard, brightness and idle settings, global internet policy, five
  radio policies, tool enablement, task stop, layout/shortcut editing, memory
  counters, diagnostics, network log and Vault state/lock. WiFi Off and
  disabling the transport are deliberately blocked in Panel; use the watch.

## Watch face (initial design, superseded by Screen Share below)
The first preview renders the watch's current local clock and battery in HTML.
No framebuffer is allocated for it. A full RGB565 frame at 410 x 502 pixels
is 411,640 bytes (~402 KiB) before compression. A future explicitly requested
snapshot can use PSRAM and tiled or compressed transfers, never an always-on
second framebuffer. Full interactive mirroring is not part of this phase.
Measure actual TLS heap, largest free blocks, stack headroom, UI latency and
display transfer load on real hardware before enabling screen capture.

## Phase 5: SD Card and IDWallet
- SD Card opens the root of the mounted SD card. Ordinary folders and files
  can be browsed, created, edited (small UTF-8 text), renamed, moved, copied,
  uploaded, downloaded and deleted; explicit recursive copy/delete is bounded.
  See the SD management section below for protection and transfer limits.
- List and create/edit/delete non-sensitive IDWallet cards. Mark a card as
  sensitive; subsequent details and mutations require the physical watch PIN.
  Sensitive card titles are redacted. Import a Catima CSV (and its adjacent
  image files) from /Panel, explicitly as non-sensitive. Mark private cards
  sensitive on the watch. The original IDWallet remains the barcode display.
- One generation-bound storage job at a time; asynchronous result polling
  keeps SD/crypto work away from LVGL. Session close cancels queued work and
  hides completed results. An already-started durable transaction may finish.

## Phase 6: Vault, API profiles and automation
- Vault metadata, create and delete records, write-only replacement secrets
  and edit exact tool grants; Vault must already be unlocked on the watch.
  No unlocking, master key changes, export of keys/secrets, or raw ciphertext
  modification in Panel. Vault auto-lock and full lock continue to revoke access.
  Vault operations use a temporary worker; SD generation and Vault session
  epoch are checked before publishing results.
- up to 8 API profiles in internal FFat (not the small NVS partition), with
  URL, method, optional non-secret JSON body, and two custom secret-header
  references, matching Cloudflare Access's client ID and secret header use.
  For each secret, create an API Secret record: Username = header name,
  Detail = exact HTTPS origin, Secret = actual header value; grant API Tools
  for permitted-lock access. API execution checks both the Vault grant and
  origin/header binding; HTTPS verifies certificates and disallows redirects.
  Plain HTTP requires a numeric local-network address and cannot carry
  Vault headers. Do not place secrets in URLs or bodies.
- Manual runs from Panel or API Tools > API Profiles; optional interval
  automation (5–1440 minutes), one worker, no catch-up bursts. Schedules only
  run when awake/unlocked, WiFi is allowed and the radio job is available;
  no wake alarms or cron/workflow engine. The WiFi temporary lease uses
  authorized saved credentials when needed. AP mode can configure endpoints
  but cannot itself initiate outbound requests. HTTP status and byte count
  only, no response payload retention.
- Existing WiFi auto-connect and date/time source, timezone, NTP, manual time
  and interval settings can be managed in both modes. WiFi credentials are provisioned
  through Vault using the existing WiFi record format.

## Phase 7: SDK add-ons and diagnostics
- SDK firmware: installed and catalog lists, refresh, HTTPS source and direct
  signed package installation, SD package installation, update, remove,
  rollback, selected tool enable/disable, auto-start and stop. Existing grants
  may be retained but not expanded remotely; publisher trust remains physical.
  Non-SDK firmware reports that the Add-on SDK is not included.
- Full ordinary Settings preferences (face type, hours, date/seconds/day,
  vibration, Motion Screen On, dimming, screenshot gesture and CPU mode)
  use the watch’s existing widget handlers and persistence.
- Diagnostics now also show storage queue/latency, radio job/failure and power
  lifecycle data and API client worker memory.

## Phase 8: validation and deliberate boundaries
- Simulator exercises the management dispatcher, actual PIN prompt, AP/LAN
  lifecycle, SD traversal and chunk offsets, sensitive cards, Vault metadata
  and lock, profile validation and transactional config persistence.
- The ESP32 build validates the production TLS and API client code; actual
  hardware heap, TLS handshakes, storage throughput, power, and UI responsiveness
  need bench testing before enabling additional heavyweight functionality.
- Remote firmware flashing, factory reset, raw secrets, and continuous watch
  emulation remain excluded. SD format requires physical approval; do not expose Panel directly to the Internet.

## On-demand screen sharing

Open **Screen Share** in the existing authenticated AP or LAN Panel, then
choose Start sharing. Manual refresh is the default; optional automatic refresh
every 1, 2 or 5 seconds runs only while that tab is visible. Back, short Power
and Home use ordinary watch navigation; touch and straight swipes go through
the same LVGL pointer and edge-gesture handler as physical contacts. After an
input the browser requests a fresh frame. A stale frame or concurrent physical
input is rejected. The Leave Panel setup button returns to the home screen
without exposing the setup token or AP password.

Each frame is one native 410 × 502 RGB565 snapshot (about 402 KiB plus stride
alignment), allocated only from PSRAM and released when the HTTPS reply is
finished or fails. No permanent framebuffer, image encoder, SD writes or
streaming task is added. The browser performs color conversion. Capture is
rate-limited and there is only one request at a time. Sharing expires after
90 seconds without a screen operation; Stop sharing, switching Panel tabs,
hiding the browser page, stopping Panel or locking the watch ends sharing.
Auto-refresh does not extend the watch's screen-off or auto-lock timers.
The virtual Power button can explicitly wake a dark but unlocked display; it
cannot unlock the watch or trigger a shutdown hold.

PIN screens, Vault, sensitive IDWallet cards and editors, Panel setup, SD/encryption, NFC data, mesh
channel keys, WiFi credential screens, active keyboards or overlays, and
radio attack / HID control screens are
not mirrored or remotely operated. Navigate away locally (except the
explicit Leave Panel setup action). Session authentication, HTTPS, local
subnet restrictions and existing session expiry still apply.

## Panel improvements

- The physical authorization screen selects management or view-only access,
  30/60-minute session duration and 5/15-minute idle pause. The browser shows
  a countdown. View-only permits status, diagnostics, network log and passive
  screen capture, but no navigation or configuration. The home WiFi indicator
  is cyan and marked P during an active Panel session.
- Requests are serialized, with bounded timeouts. Storage jobs return a job ID
  (HTTP 202), polled at `/api/data/result/<id>`; a POST to
  `/api/data/cancel` with that ID cancels pending work. Unclaimed results
  expire after 120 seconds. Cancellation cannot undo a durable operation
  that has already started. File transfer provides progress and cancellation;
  explicit overwrite and verified binary upload recovery are supported.
- Screen Share offers native, half and quarter resolution with capture and
  transfer measurements. Reduced modes transmit approximately 402, 100.5
  and 25.3 KiB respectively; all still require the transient native capture
  buffer. Physical screenshots use the same privacy policy as remote snapshots;
  legacy Screenshots are no longer a shared SD folder. Add-on screens are
  excluded from capture by default.
- Responsive sidebar groups, tool search, visual layout order/visibility,
  favorites, quick controls and home gestures; save via the existing validated
  layout parser. The raw layout editor and layout download remain available.
- WiFi shows LAN details and scan results and can provision Vault credentials
  or migrate legacy credentials with confirmation; changing auto-connect
  preserves the current link. Network switching remains physical. Mesh
  identity, telemetry and position status are independent; Panel may revoke
  sharing but cannot remotely opt in.
- API history keeps eight recent run metadata entries in RAM (HTTP status,
  byte count, duration); no response bodies or secret headers. Vault grant
  editing uses exact tool references. IDWallet non-sensitive cards have a
  color preview; the actual watch barcode display is available via Screen Share. Sensitive card detail, image and barcode pages, and lists containing sensitive card titles, remain private. Full resolution is recommended for scanning.
- Diagnostics include a 16-entry session action log (route, uptime and
  accepted/queued HTTP status, no request bodies), memory/heap details,
  filtered network activity and JSON export. Nonsecret configuration export
  includes preferences, layout, tools, radio policies and time configuration;
  it is not a full restore image. The session log clears when Panel stops.

Real-device performance, TLS interoperability, and browser touch operation
still require hardware/bench verification. API payload previews, remote GPS track
management and a separate browser-native barcode generator remain excluded.

## Versioned Backup & Restore

The old non-restorable JSON configuration export is replaced by the common
watch/Panel Backup & Restore feature. See [config-backup.md](config-backup.md)
for coverage, strict same-build compatibility, on-watch PIN approval and
recovery semantics.


## Expanded SD card management

Panel > SD Card supports the mounted card root, paged listings and search on
the displayed page, empty-file and folder creation, multi-file upload, binary
download, a 32 KiB UTF-8 text editor, explicit overwrite, cut/move, copy/paste
and file/empty-folder or explicitly confirmed recursive deletion. The watch
starts binary uploads at 64 KiB per request. When PSRAM permits, the browser
tries 128 KiB after four successful frames. A recovery check, full queue or
frame taking over two seconds limits the rest of that file to 64 KiB.
The browser paces requests to target at most 150 KiB/s of sustained payload.
Protected transfers continue to use 4.5 KiB encoded
chunks for the protected path and 8 KiB downloads. FAT32 files can be up to
4 GiB minus one byte, subject to session duration and actual throughput.
Downloads above 64 MiB need browser streaming file-save support; use USB
for very large transfers. Copy operations on the watch are limited to 16 MiB
total, 2048 entries and eight levels per job. Recursive delete has the same
entry/depth bounds and may be partially complete if interrupted. A browser cannot revive an expired session. After a fresh login a valid
checkpoint can still be recovered for an ordinary binary upload.

**Upload recovery** lets you select the original file for a staged transfer.
The watch verifies the destination, size, source fingerprint and prefix CRC
before continuing. Only a verified complete file is published. Settings and
backup transfers use their existing restricted path.

Binary uploads use two bounded queue slots and return queue status with each
POST. The browser drains a full queue before sending more data and also
drains before pause or publication. Verification of a recovered prefix or complete file
refreshes the two-minute job timeout only when verified bytes increase.
The Panel session deadline still applies. On a transport failure the browser waits for the queue to drain and
checks the transfer ID and received and verified offsets. It skips a committed
frame and retries a missing frame up to three times with backoff. Changed
identity, uncertain offsets or storage failure stop the transfer. Never replay
a publish or overwrite operation automatically at the proxy.

**SD Manager → Transfer diagnostics** reports cumulative receive, queue, write,
sync, checkpoint and final checksum times and sampled internal SRAM. Receive
time starts after request headers arrive. It excludes proxy and handshake
delays. Queue, receive and storage phases can overlap. Enable Panel Debug in
Diagnostics for individual timings. No payload or filename is journaled.

Overwrite is explicit. New bytes are staged and size-checked; the original is
renamed to .panelbak before publishing the replacement. If publishing fails
the original is restored, or the backup remains for recovery. Existing
versioned .twb backups are not overwritten. Copy stages a .panelcopy tree,
then publishes on success. Cancellation attempts to remove upload staging;
an interrupted copy can leave a visible staging tree. File mutations that
could conflict with active users use the exclusive storage worker. The browser
cannot access the card while USB owns it.

The SD status dashboard shows capacity, usage, worker counts, failures and
latency. Initialize watch folders and read/write health check reuse native
SD Manager maintenance; FAT32 format needs the typed ERASE SD CARD confirmation
and physical watch PIN. USB mount also requires physical PIN; unmount requires
safe ejection from the host. Approval expires after 60 seconds. Formatting
erases **all** card contents, including protected Vault data and backups, and
recreates the standard folder structure; backup off-card first.

Private paths (Vault/VaultBackups, IDWallet, Settings, AddonData, legacy
credentials, mesh channel keys, NFC captures, old Screenshots and sensitive
audit captures) are not exposed through ordinary browser filesystem operations.
FAT short aliases, traversal, hidden/ambiguous names and non-ASCII names are
also refused. These protections apply to source and destination of every
operation, not just the displayed list. Complete raw block access remains
available using the explicitly authorized, exclusive USB storage handover.
This is intentionally separate from Vault, IDWallet and SDK permission APIs.

## Maps API (9G)
Manage-mode authenticated HTTPS only, existing local-peer/session checks. POST text bodies: /api/maps/open (empty), /show (lat,lon degrees), /navigate (lat,lon newline profile,offline; profile 0 hiking/1 walking/2 cycling/3 driving; offline 0/1). These launch the watch Maps screen. /search and /personal-search (query), /place (positive ID), /sources (empty), /coverage (lat,lon newline zoom) return HTTP 202 with ticket. POST /result or /cancel with decimal ticket; 202 while working, 200 JSON when consumed, 404 for stale ticket. GET /status reports busy and approval. POST /authorize empty requests physical PIN; one personal query per approval, expires within 120 seconds. Session close, lock, storage/Vault change cancel pending queries. No current GPS coordinates endpoint, delegated routing, or direct tile download; coverage is approximate. Routes remain watch-owned. Results bounded to ~4 KiB with partial flag. All paths under /api/maps/. CI pending.

### GPS location sharing

In a management session, open GPS and select **Share location once**.
The browser needs a secure context and location permission. Keep the watch awake
and unlocked with GPS allowed. Sharing sends one reading to the watch. A hotspot
alone supplies no location. The browser can also clear the hint. Online tile
providers can see tile requests for the displayed area.

The authenticated POST to /api/gps/hint takes four newline-separated unsigned
integers (latitude plus 90 and longitude plus 180 in microdegrees, accuracy in
metres from 1 to 100, and age in milliseconds from 0 to 10000) or the word
clear. No coordinates are echoed. The in-memory hint expires at 60 seconds
including reported age, on a live Maps fix, on session end, or when the watch
locks or blanks. Clearing the hint does not erase manually selected map views
or cached tiles.
