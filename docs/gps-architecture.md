# GPS and API tools

The GPS radio page and Tools > GPS are the same dashboard. The Tools entry replaces Car and the standalone UDDA tracker. Existing layouts with old tool names simply ignore those names; use GPS and API Tools instead.

## GPS ownership
The main-task GPS manager holds independent leases for Manual, Car Finder, Map, Waypoints, Track Logger, Meshtastic location sharing, and ADS-B. The first lease starts the rail and UART; the last release powers them down. Native consumers use generation-checked snapshots and fresh fixes (under 5 seconds, at least four satellites). GPS OFF (including Quick Controls or Task Manager) stops all leases and revokes mesh position sharing. Screen-off pauses foreground navigation leases until wake and stops track and ADS-B sessions; explicit Manual and opted-in Mesh leases remain active. The add-on SDK continues to read cached samples without acquiring the hardware.

## GPS tools
* Car Finder saves a parking position and displays distance and direction.
* Offline Map uses local SD tiles at /map/z/x/y.png and cached location when no live fix exists.
* Waypoints holds up to 12 named positions in /gps_waypoints.csv; save, select, see distance/bearing, open on map, or delete. Names can contain at most 24 characters, excluding commas and line breaks.
* Track Logger starts only on request. It appends a session marker and a fresh GPS sample every five seconds to /gps_tracks.csv; each row contains session-start uptime, elapsed milliseconds, latitude, longitude. Recording stops on exit, screen off, explicit GPS OFF or SD queue failure. Accepted writes drain through the managed SD queue. Files are local; no networking is performed by these GPS tools.

## Mesh privacy and API tools
Meshtastic Configuration separates identity announcements (default on), device telemetry (default off), and GPS sharing (default off). Old broadcast settings are not migrated to active location sharing. Location sharing acquires GPS only while mesh is active and answers position requests only when opted in with a fresh fix. The Once interval sends a single broadcast and releases its lease; it is not restored at boot.

API Tools groups the existing T-Dongle-C5 LAN client and ADS-B Radar. ADS-B does not start on opening the page: START authorizes the request to opendata.adsb.fi containing the current GPS location. STOP, screen exit, or screen-off stops further polling; an in-flight HTTPS request may finish during cleanup. ADS-B requires a trusted PEM CA certificate (or chain, maximum 4096 bytes) at /adsb_ca.pem on the SD card, a valid clock, and Wi-Fi. The server certificate and hostname must verify; no insecure fallback or redirects. Obtain the appropriate trusted CA from its official source, not from an unverified server response. No certificate is bundled, and live TLS connectivity has not been tested on the watch.
