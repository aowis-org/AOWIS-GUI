# Hydrology connection

In Settings → Hydrology Settings, configure the URL of the independent
AOWIS-SERVER-HYDROLOGY instance. The native GUI defaults to
`http://127.0.0.1:8123`. A reverse-proxy URL may include a path prefix.
An empty URL disables the connection. Select Direct connection or a shared
WireGuard VPN profile, then Save. Check connection tests the saved connection.

The Settings page polls the existing `GET /status` endpoint while visible.
A successful probe requires the Hydrology service identity and status, not
just HTTP 200. It also shows the server's reported terrain cell limit for
information, without imposing any client-side simulation limit. A configured
WireGuard connection uses the shared tunnel pool and never falls back to
direct HTTP. Profile references appear in the WireGuard settings and are
covered by the existing connection deletion guard.

The desktop connection is stored privately in the AOWIS-CONFIG connections
collection under service type `hydrology-server`. There is no API-key or
other authentication configuration in this milestone; authentication and
rights management are deferred to the global AOWIS security architecture.
If the server reports authentication required, the page warns that only
reachability has been verified.

In WASM, set `hydrology_server/base_url` in the deployed
`aowis-server-gui.ini`, preferably using an absolute same-origin reverse
proxy URL (the Hydrology server does not currently implement configurable
CORS). The optional setting does not affect GUI startup when empty.

At this stage the client provides connection and health handling only.
Rainfall selection, simulation submission, result visualization, and embedded
Standalone Hydrology are subsequent patches. The Standalone GUI may use a
remote Hydrology server until the in-process service is integrated.

Regression test: `aowis-hydrology-server-client` (configuration, mock REST
identity, reverse-proxy prefix, live reconnection and no direct fallback).
