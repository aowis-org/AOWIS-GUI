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

The Drainage Editor and Drainage Monitor use this connection for saved storms,
see [Rainfall areas and storms](RAINFALL_AREA_SELECTION.md).

## Standalone

AOWIS-SERVER-Standalone links the Hydrology library into the application and
defines `AOWIS_STANDALONE_HYDROLOGY_ENABLED`. `HydrologyServerClient` then has
the same interface, but its requests are calls of the library on worker threads
(`EmbeddedHydrology`): there is no server, no socket and no connection to
configure. A URL that was stored earlier is kept, but not used. Terrain comes
from the embedded Map library, with the elevation settings of the application.

The storms are in `aowis-standalone-hydrology` below the platform's generic
data location. Only one running application can use this folder at a time.

### Storage places

The Hydrology Settings list this folder and any others that the user adds
(`StoragePlacesWidget`, `StoragePlaces`). New storms are saved in the active one.
Storms are moved one by one or all together; making another place active only
asks whether to. Storms of a drive that is not connected stay in the list as
"Not available", and the Storm Inspector says where each storm is stored. The
widget appears when `/status` has `storage_places`, which a separate server never
has. How places and moves work is described in Hydrology's `STORAGE_PLACES.md`.

Regression test: `aowis-storage-places`.

Regression test: `aowis-hydrology-server-client` (configuration, mock REST
identity, reverse-proxy prefix, live reconnection and no direct fallback).
