# CALLISTO remote Maps providers (PROV-A through D)

Three independent provider decisions, not a global online/offline switch:

| Provider | Configuration | Default |
|---|---|---|
| Map | Existing HTTPS XYZ PNG/MVT template or remote PMTiles, Offline/Auto/Online, optional cache | Offline |
| Search | CALLISTO Search JSON endpoint, Offline/Auto/Online | Offline |
| Routing | Existing Native/Auto/Delegated route engine, remote CALLISTO JSON or Valhalla protocol | Native/local Auto; remote disabled |

Map Manager > Providers groups Map Provider, Search Provider and Routing Provider. Each
has its own endpoint and Vault reference; routing and search have their own
timeouts and optional unauthenticated private HTTP. Map Provider uses its
existing verified HTTPS policy; no external default endpoint is installed.
A map tile URL is not a search or route endpoint. Valhalla is a route engine,
not a PMTiles server or a general address geocoder. Deploy/search-proxy these
services independently.

## PROV-B: Remote search

In Map Manager > Providers > Search Provider, configure a full endpoint URL, for example
https://search.example.net/api/search, and select a mode.

* Offline: no remote search, including if Online only is selected.
* Auto: explicitly submitted All sources or Map data queries query local
  sources first. If no local result is found, use the configured provider.
  Personal, Imported and coordinate-only searches never initiate networking.
* Online: explicitly submitted All sources and Map data searches combine
  local and remote results; Online only queries just the remote provider.
  Local SD errors do not prevent remote lookup while media generation and
  Vault session remain current. Local results survive remote failure.
* Online only may explicitly bypass Auto's local lookup; it cannot bypass
  Offline mode, radio Off, Internet policy, authentication or cancellation.

POST application/json, no query string:

```json
{"version":1,"query":"125 Main Street Mooresville","limit":32}
```

The endpoint returns HTTP 200 with a JSON response such as:

```json
{
  "version": 1,
  "results": [
    {
      "name": "Example Office",
      "lat": 35.5,
      "lon": -80.8,
      "address": "125 Main Street",
      "category": "office",
      "kind": "poi"
    }
  ]
}
```

Coordinates are WGS84 decimal numbers. Name, lat and lon are required;
address, category and kind are optional. Supported kinds: place, street,
address, poi, trail. Empty results is a valid success. Server relevance order
is retained when merging, with personal results ranked above ordinary hits.
Names/addresses/categories use the watch's display field budgets (63,127,31
UTF-8 bytes, safely truncated). Malformed or oversized responses are rejected
as a whole. Limit 32 results and 32 KiB response. An adapter (e.g. in Conflux)
can convert another geocoder's JSON into this contract; direct
Nominatim/Pelias/Photon adapters are not implemented. No GPS position,
personal records, Vault records, saved route, or search history is sent;
only the text explicitly entered by the user. An Online query can itself be
sensitive. No online search result cache is created.

## PROV-C: Valhalla routing

Existing CALLISTO JSON endpoint remains the default for Delegated routing.
Set Map Manager > Providers > Routing Provider > Protocol to Valhalla, enable the
provider and enter its full /route endpoint. Example for a LAN-only local
server: http://192.168.1.10:8002/route, with Allow private HTTP explicitly
enabled and no Vault authentication. Alternatively use the verified HTTPS
reverse-proxy endpoint. Select Delegated in Maps calculated-route settings,
or explicitly allow remote fallback in Auto. Native RG2 is unaffected.

Requests use POST JSON containing only origin, ordered via points (breaks),
destination, costing and options. Driving maps to auto, cycling to bicycle,
walking/hiking to pedestrian. Avoid highways is an auto costing preference;
prefer trails uses pedestrian use_tracks or bicycle use_roads. These are
preferences, not guarantees of access or safety. Hiking keeps the server's
default hiking difficulty. The route response is native Valhalla JSON:
trip status, units, summary, and legs. The watch decodes each precision-six
encoded shape, joins shared endpoints, maps maneuver indices and types,
and converts the result to native CalculatedRoute (Delegated). No server-side
conversion is required. Multi-leg geometry and via/endpoints are validated;
intermediate arrivals do not end guidance. Route length/time use SI units.
Limit 256 KiB response, 4096 points, 256 maneuvers and 8 vias; larger routes
are rejected rather than silently dropping geometry. Typical error codes
442/443 are treated as no route. Unknown maneuver types remain Continue;
instructions are safely truncated at a UTF-8 boundary.

Valhalla API contract reference:
https://valhalla.github.io/valhalla/api/route/api-reference/

## Transport and ownership

Search and route open temporary Maps Wi-Fi leases only when requested.
They use independent, bounded background jobs; SD search is completed and
its lease released before remote search starts. No LVGL access in workers.
The existing Wi-Fi mode, radio admission, Smart Power/shutdown checks,
internal heap reserve, network destination policy and verified TLS apply.
Redirects and compressed response bodies are rejected; bounded fixed-length
and chunked responses are accepted when complete. Plain HTTP is restricted
to explicitly enabled RFC1918 numeric IPv4 endpoints without credentials.
URLs cannot contain credentials, fragments or query parameters. Authentication
is through the existing exact-origin Maps Vault reference and ACL; never
persist raw authorization headers. Cancellation/lock, media or Vault session
change, timeout, denial, incomplete or invalid responses cannot publish partial
remote results. Task Manager continues to show the root Maps tool, not a
worker-specific tool. No radio/Smart Power policy changes.

## PROV-D: Profile persistence and migration

Full profile records advance from MAP2 to MAP3. MAP2 profiles and active
settings retain their collection, map settings, primary map provider,
routing endpoint, download and route preferences. Their routing protocol
defaults to CALLISTO; search defaults Offline. MAP1 collection-only profiles
remain readable and apply against current provider settings. New profiles
persist the primary Map Provider, Search Provider, route protocol and
endpoint, selected route engine/fallback, auth reference, timeouts, and
existing Maps fields atomically with the collection/rules. Legacy secondary
online tile provider remains managed as before (not edited by the compact
primary Map Provider menu); no migration removes it. Raw credentials are
never put into a profile. No feature is enabled just by upgrading.

## Validation

map_remote_provider_contract covers Valhalla request/shape decoding,
multi-leg maneuver rebasing, point limit, malformed shape/index and no-route,
search encoding and response validation, local fallback, radio Off, simulator
cancel/completion, private HTTP policies, and MAP2 to MAP3 profile migration.
map_routing_contract and map_offline_search_index protect the existing
CALLISTO JSON routing and GSI2 paths. Real device validation still required:
with Wi-Fi Off, Internet Off and Vault locked, test local and external
endpoints, failure/cancel and profile switching; test SD absent, AP/LAN,
verified TLS, Valhalla via points, route recalculation, and no location
leakage into diagnostics. Check heap/stack headroom on hardware, not only CI.
