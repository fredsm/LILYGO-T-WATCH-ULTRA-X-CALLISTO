# SDK HTTPS custom headers and authentication

SDK 1.4 adds optional custom request headers; there is no new watch tool or
persistent connectivity service. Existing SDK request ABI and Lua call forms
remain unchanged. Only SDK-enabled firmware has the add-on request API.

## Signed add-on manifest

A Lua add-on declares its intended network origins in its signed manifest:

```json
{
  "manifest_version": 1,
  "id": "net.example.home",
  "name": "Home API",
  "version": "1.0.0",
  "sdk": {"major": 1, "minor": 4},
  "tools": [{
    "id": "main", "name": "Home API", "runtime": "lua",
    "entry": "main.lua", "ui": "main.json",
    "permissions": ["network.https"],
    "https_origins": ["https://watch.webtoweb.net"]
  }]
}
```

The existing Add-on Manager lists approved origins when enabling/granting
the tool. An exact origin is scheme, lowercase hostname and optional non-443
port, without path, query, wildcard or trailing slash. Up to four per tool.
A new origin on update or rollback revokes network permission and disables
the tool until reapproved. No origin means denied. No arbitrary proxy,
raw socket or automatic redirect is enabled.

## Configuring Vault

Create API Secret records and grant each **SDK HTTPS** in the existing
Vault permissions editor. The record title is the exact header name; username
is the add-on's full package/tool identity (maximum 64 characters); detail is
the exact HTTPS origin (maximum 128 characters); secret is the header value.
Use the following example for Cloudflare Access:

| Field | Client ID record | Client Secret record |
| --- | --- | --- |
| Title | CF-Access-Client-Id | CF-Access-Client-Secret |
| Username | net.example.home/main | net.example.home/main |
| URL / detail | https://watch.webtoweb.net | https://watch.webtoweb.net |
| Reference | api-header-home-clientid | api-header-home-secret |
| Secret | Actual client ID | Actual client secret |
| Grant | SDK HTTPS | SDK HTTPS |

Only the host worker resolves these references, after network policy checks.
Even when Vault is unlocked, the exact package/tool, origin, header and grant
must match. Permitted Lock works with the grant; full Locked mode denies
resolution. Neither credential values nor HTTP headers are added to the
Network Activity Log, and the temporary cleartext buffer is wiped after use.
The HTTP library necessarily holds the header until its client is destroyed.
A server can respond with arbitrary data; never use an endpoint that echoes
secrets. The grant authorizes the signed add-on identity and destination,
not arbitrary third-party endpoints.

## Lua

```lua
local rc, request = watch.https("GET",
    "https://watch.webtoweb.net/api/status",
    nil, false, {
        ["Accept"] = "application/json",
        ["CF-Access-Client-Id"] = {vault = "api-header-home-clientid"},
        ["CF-Access-Client-Secret"] = {vault = "api-header-home-secret"}
    })
```

The optional fifth argument is a header table. Literal values are supported
(e.g. Accept, Content-Type, X-API-Version), as are Vault references. Use Vault
for authentication values, rather than embedding secrets in signed packages.
For Bearer authentication, store the complete `Bearer TOKEN` value in a Vault
record titled `Authorization`. The asynchronous result/event contract is
unchanged. The watch must already be connected to an allowed WiFi network;
the global Internet switch and verified HTTPS remain enforced.

## C/native SDK contract

Check SDK 1.4 and the appended `request_submit_headers` member using
`tw_sdk_check_header` and `TW_SDK_MEMBER_BYTES`. Create a zero-initialized
`tw_http_headers`, populate it via `tw_http_header_add`, and call
`api->request_submit_headers(owner, &spec, &headers, &request)`. The original
`request_submit` remains unchanged. Native package execution is still subject
to the existing native-runtime admission restrictions.

## Bounds and security

Six headers, 1024 total encoded bytes, names up to 63 bytes and values up to
512 bytes. Control characters, case-insensitive duplicate names, invalid
tokens, malformed blocks, and transport/routing headers such as Host,
Content-Length, Transfer-Encoding and Proxy-Authorization are denied.
Custom Content-Type is permitted. Redirects are disabled. TLS certificate and
hostname verification cannot be overridden by headers. Cloudflare headers
authenticate HTTPS applications; they do not provide subnet connectivity.

Built-in fixed-service clients (Assist, ADS-B, T-Dongle-C5, weather and layout)
are not generic API clients and are not reconfigured by this extension.
