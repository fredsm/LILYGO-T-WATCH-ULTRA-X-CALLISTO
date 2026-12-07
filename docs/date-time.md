# Date & Time

Open **Tools > Date & Time** or **Settings > Date & Time > Open**. It is a
system configuration tool (always enabled, like Time); layout profiles can
hide its Tools tile. The physical Back button returns to the launching
screen. The old Manual Time switch and rollers are no longer in Settings.

The RTC and system clock store UTC. Local display, calendar, alarms and mesh
message timestamps use the selected timezone. No IP geolocation service is
used. Settings are stored as a single validated NVS record, independent of SD.

## Time source and schedule

* **RTC only**: preserve the battery-backed clock, without a time request.
* **Manual**: enter the local date and time and press Set local time. Dates
  are validated. A nonexistent daylight-saving hour is rejected; the
  repeated fall-back hour is interpreted as standard time.
* **GPS (offline)** (default): use a fresh quality GPS fix if GPS is already
  powered for another purpose. Sync Now obtains a separate GPS lease, for
  at most five minutes, and releases only that lease after success/timeout.
  Automatic GPS sync never turns on GPS.
* **NTP (Wi-Fi)**: explicitly choose this source to allow UDP time requests.
  The primary and optional secondary host accept a DNS name or IPv4 address
  (UDP 123). The default primary is a public server, not contacted unless NTP is selected. The secondary is empty by default.
  For local-only time sync set the primary to your LAN NTP server and clear
  the secondary. The watch does not enable Wi-Fi or connect to a network on
  behalf of this tool. NTP is not an authenticated time protocol.

Choose **Manual only**, **On connection / GPS fix**, **Hourly**, or **Daily**.
Periodic sync is opportunistic while the selected radio is available, not an
RTC wake alarm. Sync Now overrides the interval. NTP uses a bounded worker,
checks the response against the requested server and request nonce, and tries
the secondary only if the primary fails. Changing the selected source,
interval or servers invalidates old results. Status and the last sync
timestamp/source and age are displayed for this boot. The RTC is not changed
on a failed sync. Repeated Sync Now requests do not extend the GPS deadline.
The GPS receiver is not restarted when another consumer has a lease.
No HTTP request is made by the watch to synchronize time.

The Panel Date & Time form mirrors the watch: NTP hosts appear only with
NTP, interval and Sync Now with GPS/NTP, local time entry with Manual, fixed
offset only with Fixed UTC offset, and DST only for supported regions. The
Panel displays the watch's local time and UTC offset (not browser timezone),
and updates GPS progress with bounded status polling only during active sync.
Manual time entry applies the form's selected timezone and time together.

## Timezone

Choose a supported North American, UK/European, Indian or Japanese region,
a fixed offset in 15-minute increments from UTC-12 to UTC+14, or a GPS
longitude estimate. Regional daylight-saving rules are applied dynamically
at the transition times when enabled (US post-2007 and current UK/EU rules).
The fixed and GPS modes do not guess DST or political boundaries. Choose
a fixed offset or regional zone if GPS longitude does not match local time;
US zones that do not observe DST can turn the regional switch off.

An existing saved SD offset is imported once as a fixed UTC offset, preserving
the display until you choose a region. An existing manual local-wall-clock
RTC is imported as a fixed UTC+0 manual clock to avoid a sudden time jump;
select the actual timezone and re-enter local time to convert it to UTC.
Settings are saved in internal NVS, not the legacy settings.txt.
