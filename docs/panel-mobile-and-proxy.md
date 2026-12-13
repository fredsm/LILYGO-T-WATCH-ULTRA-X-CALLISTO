# Panel on mobile and behind a reverse proxy

Panel is intentionally a private, local management service. The phone may
use the watch's direct AP, or reach the watch through LAN Wi-Fi. A reverse
proxy is optional; it must run on the watch's attached subnet. Restrict access
at the proxy/firewall to trusted LAN or VPN clients. **Do not publish Panel to
the public Internet.** The watch verifies the actual TCP peer, not forwarded
client-address headers, so it cannot enforce the original client's subnet when
a proxy terminates the connection.

## Nginx Proxy Manager

- Start Panel in **LAN** mode on an unlocked watch. Confirm the displayed IP.
- Create a proxy host with the watch's IP as Forward Hostname/IP, scheme
  **https** and forward port **443**. The browser-facing certificate belongs
  to Nginx, not the watch. A reserved DHCP address is recommended.
- Turn off caching and WebSocket support for this host. Panel uses normal
  HTTPS requests, not WebSockets.
- If your proxy retains upstream TLS sessions or HTTP connections, use the
  following effective upstream settings (avoid duplicate directives in the
  generated NPM config). These are for the upstream connection, not the
  browser-facing connection.

```nginx
proxy_http_version 1.1;
proxy_set_header Connection close;
proxy_ssl_session_reuse off;
proxy_connect_timeout 5s;
proxy_send_timeout 30s;
proxy_read_timeout 30s;
proxy_next_upstream off;
```

The watch has one TLS socket to protect internal SRAM. The server now permits
reclaiming an idle socket and respects an explicit Connection: close request.
Do not configure a large upstream keep-alive pool or retry state-changing API
requests automatically.

The watch generates a new self-signed TLS certificate on each Panel start.
A proxy configured to verify the upstream must trust the new certificate and
match the watch IP, verifying its full fingerprint on the watch (tap the short
SHA256 line to expand all 64 hexadecimal characters); a browser-facing
certificate alone does not verify the upstream. An unverified upstream is
vulnerable to interception; use only on a trusted isolated LAN if you accept
that tradeoff. Do not weaken the watch's local-peer, PIN or Vault requirements.

## Troubleshooting repeat connections

1. Check the watch's Panel screen. Is it still running, with the same LAN IP?
   Idle timeout (5 or 15 min) pauses Panel. Resume on the unlocked watch.
   Panel stops on Wi-Fi disconnect/IP change or session expiry (30 or 60 min initially, with explicit 30 min extensions).
   Watch lock allows existing authenticated SD transfers to continue.
2. From the Nginx host, check the direct watch HTTPS URL. The watch's ephemeral
   certificate must be verified before sending credentials. If direct access
   fails, the problem is not just Nginx.
3. Check Nginx error logs: upstream connection refused generally means Panel
   is no longer listening or the IP changed; TLS handshake/certificate
   failures suggest upstream scheme or trust/session reuse; 502/504 can
   indicate an unreachable/busy watch. A 403 can indicate that the actual
   proxy peer is not on the watch subnet.
4. Close unused browser tabs, reload and sign in using the current pairing
   code. No unauthenticated keepalive is sent; expiry is not bypassed.

## Mobile acceptance

Test 320, 360, 390 and 768 CSS pixel widths in portrait, landscape, and a
desktop viewport. Login, open/close the drawer (including Escape/backdrop),
scroll its groups, reach Time Tools, test table filtering, SD operations,
Vault approvals and screen-share gestures. The main page should not require
horizontal scrolling, and sensitive data must still require watch PIN
approval. Use half resolution for normal phone screen sharing; it automatically uses lossless RGB565 packing when this reduces wire bytes. Full resolution is available for fine details. Power and Back sit on the left of the preview, Home below it.

For actual proxy testing, repeat at least 20 connect/load/logout/reload cycles
with Nginx, then alternate direct/browser and proxy access; check the watch
for reset, memory and session-stop reasons. Confirm lock ends screen sharing and
actual expiry terminates service. Do not use a production SD card for destructive tests.
