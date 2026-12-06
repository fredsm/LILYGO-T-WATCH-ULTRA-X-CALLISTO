# Web Panel: implementation phases
The panel is a local management interface, not an Internet server or a remote
command console. It uses the same firmware managers as the physical UI.

## Phase 1–4: initial implementation
- Open Panel on the unlocked watch, with a configured (non-default) watch PIN.
  Choose **Start direct AP** or **Start LAN**, and re-enter the watch PIN.
- Direct AP creates a private WPA2 WiFi network with a fresh random password.
  It is exclusive with other WiFi jobs; it does not bridge networks. Disconnect
  an existing STA connection first. LAN uses the watch's existing connected
  STA and leaves the connection intact when Panel stops.
- Connect the browser to the displayed HTTPS address. The watch creates a
  fresh self-signed ECDSA certificate each session. Inspect the browser's
  certificate and compare its SHA256 fingerprint to the watch before accepting
  it and entering the displayed random session token. Do not accept an
  unmatched certificate. Some browsers or policies may prohibit self-signed
  certificates; there is no HTTP fallback.
- All management routes require the token, held in browser memory only. Requests
  are restricted to the attached IPv4 subnet. No CORS or arbitrary console
  commands. No remote PIN change, Vault unlock, sensitive record access, raw
  filesystem access, firmware flashing or radio attack execution.
- Session closes on lock, shutdown, WiFi Off, Panel tool disabled, changed
  network address/disconnection, explicit stop, five minutes of authenticated
  inactivity or thirty minutes total. Dashboard polling counts as activity.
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
- Shared folders: `/Panel` for new files and folders, `/Addons` for signed
  .twp package transfers, and read-only `/Layouts`,
  `/Recordings`, `/Wardrive`, `/Pager`, `/PingSweeps`.
- Paged directory listing, download/upload in bounded 3 KiB binary chunks
  (binary download, base64url upload), up to 16 MiB per browser transfer. Uploads stage in
  a hidden temporary file and publish only after the final byte count matches.
  No overwrite; delete only files in writable shared paths, with browser
  confirmation. Interrupted uploads stay hidden and are replaced on the next
  upload. The SD card remains plain storage, not an encrypted Vault.
- Traversal, ambiguous FAT aliases, private system files, the raw Vault and
  IDWallet folders are not shared. Full SD access, USB and format stay local.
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
  matrix, vibration, motion wake, dimming, screenshot gesture and CPU mode)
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
- Remote firmware flashing, factory reset, format, raw secrets, and watch
  emulation remain excluded; do not expose Panel directly to the Internet.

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
  30/60-minute session duration and 5/15-minute idle expiry. The browser shows
  a countdown. View-only permits status, diagnostics, network log and passive
  screen capture, but no navigation or configuration. The home WiFi indicator
  is cyan and marked P during an active Panel session.
- Requests are serialized, with bounded timeouts. Storage jobs return a job ID
  (HTTP 202), polled at `/api/data/result/<id>`; a POST to
  `/api/data/cancel` with that ID cancels pending work. Unclaimed results
  expire after 120 seconds. Cancellation cannot undo a durable operation
  that has already started. File transfer provides progress and cancellation;
  no overwrite or cross-session resume.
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
still require hardware/bench verification. Full configuration restore, SD
overwrite/resume across sessions, API payload previews, remote GPS track
management and a separate browser-native barcode generator are not implemented by this pass.

## Versioned Backup & Restore

The old non-restorable JSON configuration export is replaced by the common
watch/Panel Backup & Restore feature. See [config-backup.md](config-backup.md)
for coverage, strict same-build compatibility, on-watch PIN approval and
recovery semantics.
