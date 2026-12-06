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
- One TLS connection, bounded requests (8 KiB) and responses (16 KiB); UI-owner
  mailbox serializes management actions instead of invoking LVGL/storage
  managers from the HTTP worker. Free SRAM admission is conservative; if TLS
  cannot fit, Panel refuses to start rather than falling back to plaintext.
- Dashboard, brightness and idle settings, global internet policy, five
  radio policies, tool enablement, task stop, layout/shortcut editing, memory
  counters, diagnostics, network log and Vault state/lock. WiFi Off and
  disabling the transport are deliberately blocked in Panel; use the watch.

## Watch face
The first preview renders the watch's current local clock and battery in HTML.
No framebuffer is allocated for it. A full RGB565 frame at 410 x 502 pixels
is 411,640 bytes (~402 KiB) before compression. A future explicitly requested
snapshot can use PSRAM and tiled or compressed transfers, never an always-on
second framebuffer. Full interactive mirroring is not part of this phase.
Measure actual TLS heap, largest free blocks, stack headroom, UI latency and
display transfer load on real hardware before enabling screen capture.

## Remaining phases
5. Scoped SD browser/file transfers and IDWallet management. Keep protected
   files and sensitive cards inaccessible without explicit policy and physical
   authorization. Avoid generic raw SD writes.
6. API client configuration/endpoints, automation, connection profiles and
   Vault metadata/record management with purpose-specific permission gates.
7. Add-on management, expanded diagnostics and remaining settings.
8. Hardware validation, certificate usability, resource profiling and
   firmware maintenance. Never expose Panel directly to the Internet.
