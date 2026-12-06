# Home-screen weather

The digital clock has a two-line, manually refreshed weather widget. Tap
anywhere in its 350 × 64 pixel transparent hit area (including the forecast
line or empty space) to request an update. Swipes and long presses do not
start a request. The analog face hides the entire widget. No separate Weather
tool, scheduled refresh, or hourly forecast is installed.

One request obtains current Celsius temperature, relative humidity and
surface pressure plus daily forecasts for today and the next three calendar
days from Open-Meteo. GPS coordinates (rounded to four decimal places) are
sent only for a user-requested update; they are not stored in the cache.
The service requires Internet Access On and WiFi/GPS modes other than Off.
It uses a fresh GPS manager fix or acquires/releases a temporary GPS lease
with a 60-second timeout. The WiFi manager borrows an existing connected
station or makes a bounded connection using its permitted saved credential
(in Vault when configured), releases its own connection after the request,
and respects the global radio mode. It never reads a legacy plaintext
credential once Vault is configured. The Network Activity Log records
the service destination and protocol, not coordinates, credentials or URLs.

The weather service stores its last successful result and timestamp in
internal NVS, supports the previous current-only cache format, and computes
sample age across reboot when UTC is available. A failed request preserves
the cached reading and displays its failure reason. Old or unknown-age
forecasts prompt a refresh instead of presenting a misleading advisory.

The first line displays current temperature, today's forecast low/high,
relative humidity, surface pressure in hPa and today's maximum precipitation
probability (P %), e.g. `22C (L 15/H 27) 55% 1013hPa P 20%`. Unavailable or
stale daily values display dashes rather than invented forecasts.

The second line selects one forecast-derived hint, prioritized roughly as:
storms, freezing rain/snow, strong gusts, freezing temperatures, high heat,
rain, warm/cold trends, or a dry/stable outlook. These are **not official
weather alerts**: the thresholds are simple local heuristics (e.g. gusts ≥60
km/h, low ≤0°C, high ≥35°C, rain probability ≥60% with measurable rain,
and temperature change ≥4°C). Day labels advance with the location's
calendar day, and forecasts are suppressed after 24 hours. The display
retains Celsius; configurable location/units and standalone detailed view
are deferred. The simulator uses explicit simulated data rather than
contacting the weather service.
