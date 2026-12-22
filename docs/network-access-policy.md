# Internet Access policy and Network Activity Log

**Tools → WiFi → Internet Access** is independent of the WiFi radio mode,
association, saved credentials and auto-connect. The setting is stored in NVS
(`net_access/internet`) and defaults to **Off**, including upgrades without a
saved preference. Turning it off does not disconnect the station or turn off
WiFi, GPS, Bluetooth, LoRa or NFC.

## Destination policy

With Internet Off, local IPv4 destinations are permitted: RFC 1918 private
ranges, link-local, loopback, broadcast, the currently connected subnet, and
link-local/administratively scoped multicast (for discovery). IPv6 unique-local,
link-local, loopback, link-local multicast and local IPv4-mapped addresses are
permitted; other IPv6 addresses (including global IPv6 prefixes) are restricted.
With Internet On, addressed IP destinations are permitted subject to other
radio, tool, TLS and add-on permissions. Neither setting grants those permissions.

For a configured hostname, restricted-Internet mode uses a local DNS resolver
if available, then checks the address it returned. A public resolver is blocked.
Public hostname lookups through an allowed local resolver may still be forwarded
by that resolver. A local service or proxy can also make its own Internet
requests; this watch policy is not a firewall for the rest of the LAN.

## Enforcement

* Built-in remote requests check the destination before sending, including
  Assist, T-Dongle-C5, NTP, layout downloads, ADS-B, weather, camera probes,
  port scanning, reverse DNS and Panel responses. Public fixed services are
  rejected before connecting. Local numeric addresses work with Internet Off.
  Plain HTTP and RTSP require a local numeric IP (including when Internet is On);
  hostnames are rejected for plaintext application traffic to avoid DNS rebinding.
* SDK HTTPS requests still require their original grants and destination
  authorization; the global policy is an additional check. Package/catalog
  downloads check each permitted HTTPS redirect as well as the original URL.
  SD imports and offline tools do not require Internet access.
* On firmware builds the linker wraps lwIP `ethernet_output`. It independently
  parses the actual IPv4/IPv6 destination in the packet before sending it over
  Ethernet-format WiFi (STA/SoftAP). Thus a new resolution or redirect cannot
  override the packet policy. A public connection already open loses outbound
  IP traffic as soon as the switch is Off; its transport may report an error or
  time out rather than being synchronously closed. Packets already transmitted
  cannot be recalled. IPv4/IPv6 control traffic that is local remains available;
  non-IP link-layer operations (ARP, WiFi management, ESP-NOW) are unaffected.
* This is **outbound IP policy**, not a complete inbound firewall, a packet
  capture system, or a sandbox against arbitrary code that transmits raw WiFi
  frames outside lwIP. Actual hardware egress must be validated on the device.

## TLS verification

Internet HTTP application requests must use HTTPS with certificate-chain,
hostname and validity verification. Weather, layout downloads and SDK HTTPS
use the firmware platform trust bundle and fail closed if it is unavailable.
ADS-B retains its explicit CA certificate from SD. No insecure TLS fallback
is permitted. An accurate watch clock is needed for certificate validity.
Automatic redirects are disabled; the SDK package downloader checks its
explicitly approved HTTPS redirects individually.

Local numeric-IP HTTP/RTSP is still available for LAN integrations such as
Assist, T-Dongle-C5 and camera discovery. Plaintext Internet application
endpoints are blocked even when Internet Access is On. Configure a local
numeric IP rather than a LAN hostname for plaintext integrations. DNS, NTP
and raw network diagnostics are not HTTPS protocols; they remain controlled by
the destination policy rather than certificate verification. This does not
make arbitrary native extensions or raw frames a TLS sandbox.

## Activity log

Open **Tools → WiFi Audit → Network Activity Log**. Each entry records UTC time
(or uptime before a valid clock is available), tool/service, destination host or
IP, protocol, LAN/non-local classification, allowed/blocked decision, and a
repeat count. Managed requests have tool attribution; packet-level events are
labelled `IP stack` because lwIP does not preserve the initiating tool identity.
Allowed means policy admission, not proof of successful delivery. A named
request and its IP packets can both appear. With Internet On unresolved hostnames
are marked non-local/unknown until a packet provides the actual address.

The latest 48 records are retained in a bounded PSRAM ring; repeated identical
events coalesce for ten seconds. Refresh loads the newest page; Prev/Next browse
the ring; Clear empties it. No passwords, request bodies, URL paths, query
strings or packet contents are stored. The log is volatile and resets on reboot.
The policy remains enforced if PSRAM allocation for the history fails. Disabling
the viewer in Tools Manager does not disable policy or logging. The stable tool
reference for layouts/shortcuts is `tool:wifi-audit/network-activity`.

## Validation

The simulator covers the same policy and packet-header decision function, UI
switch/navigation, persistence, classification and metadata ring. It does not
send actual network packets. Validate the ESP32 firmware's linked wrapper on a
physical watch using a local server and a public destination (TCP, UDP/DNS,
IPv6 if available), including switching Off while a connection is active.


## BLE Connectivity Manager (Stage 5A-C)

Internet Access governs both candidate gateways. A trusted phone's BLE link
and successfully reported mobile Internet neither grant network access nor
show a usable Internet relay. The Connectivity Manager selects a permitted
connected station first, or a candidate phone relay if its fresh capabilities
and network report support it; LAN access is not delegated to the phone.
Local phone status metadata uses the authenticated BLE session even with
Internet Off and does not open an IP socket. No application data or URL is
forwarded in this checkpoint.

Future relay requests must check Internet Access at admission and throughout
the request, validate the destination, use watch-owned verified TLS, and
honor existing tool and Vault grants. A trusted phone alone does not replace
the remote destination's verified identity. Existing lwIP egress enforcement
and Wi-Fi clients remain unchanged.
