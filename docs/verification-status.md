# GUI implementation and verification status

**Source basis:** GUI source snapshot of 9 November 2026. Earlier History and
DVMDB rows retain their original dated evidence and limitations. The GUI/Render
localization evidence below records the actual user-reported November 9 build
and test runs. Successful builds are not a blanket release sign-off.

## Implemented in this GUI snapshot

- Projects/Servers inspector, personal working database selection, project,
  branch, HEAD and immutable revision navigation; branch/revision deletion
  paths through HTTP; private autosave and local Commit.
- Canonical hydraulic MODEL transactions for 18 entity collections and
  root metadata, with durable pending Save queue and fenced writer.
- History dock with independent paginated first-parent Commit markers,
  separately paginated archived MODEL actions, Undo/Redo and eligible direct
  jumps, plus verified editing forks from archived positions.
- Routine History navigation applies typed **sparse** before/after changes,
  membership moves and SHA-256 verification without a full-network GET.
- Same-operation-UUID HTTP retries, long-outage reconciliation, hash and
  exact cursor checks, writer-lease renewal, and last-operation sparse replay.
- `PersonalHistoryNavigationIntentStore` persists the navigation's source
  snapshot, journal, IDs and coordinate before POST. On GUI restart the
  session can reconcile that *pending* operation without first hydrating the
  complete network; malformed or conflicting intents fail closed.
- Navigation remains one-unambiguous-network only; DVMDB multi-network
  storage is unaffected. Unprovable unborn membership deletions are refused.

## Evidence and outstanding acceptance

| Evidence | Status | Boundary |
|---|---|---|
| GUI and DVMDB sparse/reconciliation patches | User reported their tests green before the restart-intent patch | Does not verify the newer crash/restart-intent change |
| DVMDB HTTP History deletion endpoints | User reported proceeding without problems after the fix | Not equivalent to an independently recorded full destructive-path test report |
| GUI `testHistoryRestartAfterLostReply` in `personal_working_copy_client_test.cpp` | Test code is present for server-completed, never-published, modified-destination, invalid-intent and mismatched-cursor scenarios | Part of the GUI suite (77/77 reported on 7 November 2026); no run against a real crashed GUI and server is recorded |
| Native C++/Qt build of the current source | User reported a complete build and 77/77 tests on 7 November 2026 | A build on Linux only |
| Real GUI crash + separate DVMDB server, powercut/ENOSPC, Standalone, WASM persistent intent root | Outstanding acceptance | Must be exercised separately before release guarantees |

The restart-safe implementation milestone can be closed at **source-feature
completion**. Operational acceptance still requires real process termination
at the specified boundaries. This must not be confused with a remaining
requirement to redesign Undo/Redo.

## Focused GUI regression commands

Run from a configured `AOWIS-GUI` build tree:

```bash
cmake --build build-linux-tests \
  --target aowis-personal-working-copy-client-tests \
           aowis-history-dock-tests \
           aowis-server-gui -j 8
ctest --test-dir build-linux-tests --output-on-failure \
  -R '^(aowis-personal-working-copy-client|aowis-history-dock)$'
```

For DVMDB's server-side behavior, rebuild and test the actual server binary
before running GUI live integration, because a stale server can lack newly
added HTTP routes:

```bash
cmake --build build-linux-tests \
  --target aowis-server-dvmdb aowis-dvmdb-http-tests -j 8
ctest --test-dir build-linux-tests --output-on-failure \
  -R '^aowis-dvmdb-http-tests$'
```

See the [remaining History acceptance](history-roadmap.md) and
[upcoming GUI–DVMDB capabilities](dvmdb-integration-roadmap.md).

## Localization and RTL verification (9 November 2026)

| Evidence | Reported result | What it does not prove |
| --- | --- | --- |
| AOWIS-GUI-Render `./compile_linux_tests.sh` on the RTL integration | **48/48** tests passed, including `aowis-render-bgfx-hud` | Visual Arabic font fallback and browser GPU interaction |
| AOWIS-GUI `./compile_linux_tests.sh` after integrating the Render gitlink | **79/79** tests passed | All on-screen strings in every possible live state |
| `python3 tools/audit_gui_localization.py --check-all --require-all-contexts` | **1,728** detected keys, **0** missing, **0** unverified ordinary `tr()` contexts, **0** suspicious simple literal setters; **1,942** GUI catalogue entries per language | Strings constructed outside recognized patterns or actual UI retranslation |
| Desktop and WebAssembly builds after integration | User reports both appear to work | Exhaustive RTL visual checks, fonts and small-viewport interactions remain separate |

The integrated Render commit is `a3920cb` and the GUI integration commit is
`4d5091d`, both pushed to their respective `main` branches. GUI pins the
Render submodule revision. The Mobile Qt Quick HUD is independent and was not
part of this integration.

The localization implementation roadmap is complete at the source and build
level. Release qualification should still exercise real Arabic/LTR switches
with a stationary map, open HUD legend, editor drafts, dialogs and Projects
selection on native Linux and WebAssembly. See
[Interface localization](renderer-localization.md) for the runtime contract.

## Renderer implementation and reported verification

See [Rendering architecture](rendering-architecture.md),
[Render integration](render-integration.md) and Render's
`docs/roadmap.md`.

| Area | Current source state | Evidence reported | Acceptance still required |
| --- | --- | --- | --- |
| Render library | Complete map engine: 2D and globe drawing, imagery and terrain streaming, terrain pipeline, HUD, labels, picking, REST client (`AOWIS::RenderMapRest`), host-context mode for Qt Quick | **48/48** Render tests passed with RTL HUD integration (9 November 2026) | Native/browser visual font and interaction qualification |
| GUI integration | `MapBgfxSurface` hosts `MapBgfxMapView`; GUI keeps transports, settings, network snapshot and symbology, editor overlay | **79/79** GUI tests passed after the RTL Render gitlink update (9 November 2026) | Re-run after each future Render gitlink update |
| Globe and terrain | Quadtree, DEM meshes, sparse updates, sky, heatmap, network on the globe, all in Render | Recording-bgfx mock tests and boundary checks; earlier native smoke checks | OpenGL/Vulkan terrain LOD and skirts, partial DEM updates, wireframe, caps, sky and heatmap |
| Device and native windows | One device, client retirement, swapchain registry, Qt native-surface adapter in Render | Focused lifecycle tests; three-map and Projects handoff observed natively on Vulkan and OpenGL 4.3 | X11/Wayland resize and reparent, shutdown and recreation, WebAssembly (Windows reported working, 14 November 2026) |
| AOWIS-GUI-Mobile | Same engine in Qt Quick's EGL context (`HostContext`) | User reported Mobile working (14 November 2026) | None open |
| Globe camera and input (13 November 2026) | Crosshair-terrain orbit pivot, Alt free look (straight down to up), Orbit/FreeLook camera modes with terrain following in both, configurable hold keys, HUD controls card and gesture hint, MSAA setting via `SwapChain::flags`, Windows drag fix for the click's focus routing | User reported the camera behaviour working on Linux ("so far, so good", 13 November 2026) and Windows working (14 November 2026); new Render tests (`render_view_test`, `render_globe_terrain_test`, `bgfx_hud_test` additions) not yet reported as run | MSAA levels on every backend; free-look panning over real DEM relief |

### Focused renderer regression

For complete acceptance use `./compile_linux_tests.sh`, which builds the
whole GUI and every test before CTest. The following is a focused subset; its
build and CTest commands are chained with `&&` so old test binaries never run
after a failed build.

```bash
cmake --build build-linux-tests --target \
  aowis-render-core-link-tests \
  aowis-server-gui \
  aowis-bgfx-device-manager-tests \
  aowis-bgfx-frame-coordinator-tests \
  aowis-bgfx-native-target-registry-tests \
  aowis-bgfx-three-view-camera-tests \
  aowis-project-graph-render-policy-tests \
  aowis-project-graph-bgfx-scene-tests \
  aowis-project-revision-graph-tests -j 8 && \
ctest --test-dir build-linux-tests --output-on-failure \
  -R '^(aowis-render-core-link|aowis-bgfx-device-manager|aowis-bgfx-frame-coordinator|aowis-bgfx-native-target-registry|aowis-bgfx-three-view-camera|aowis-project-graph-render-policy|aowis-project-graph-bgfx-scene|aowis-project-revision-graph)$'
```

### Native GPU acceptance

On Linux, use the same geographical location and tile cache for the two
backends. Disable Projects bgfx for the forced backend runs, because the
**first bgfx owner determines the actual renderer**:

```bash
AOWIS_PROJECTS_BGFX_GRAPH=0 AOWIS_BGFX_RENDERER=vulkan \
  AOWIS_BGFX_THREE_VIEW_PROBE=1 ./build-linux-tests/aowis-server-gui
AOWIS_PROJECTS_BGFX_GRAPH=0 AOWIS_BGFX_RENDERER=opengl \
  AOWIS_BGFX_THREE_VIEW_PROBE=1 ./build-linux-tests/aowis-server-gui
```

In each run, verify the backend in `Map Monitor renderer`, three-map
independent navigation/resize/close, the 3D globe's depth-tested tile skirts,
Map ↔ Projects handoff, and normal application shutdown. Without diagnostic
windows, also check key/button focus loss during map or editor interaction.
The optional three-map windows are **2D only**: test 3D terrain in the main map,
not in those two windows.

A real GPU screenshot/interactive check is required for terrain depth; the
headless mocks verify descriptor configuration, not actual z-buffer contents.
These are **Linux GPU** commands; Windows and Mobile were reported working
by the user separately (14 November 2026). Desktop and WebAssembly builds have been reported working, but
additional Arabic text/layout visual qualification is documented separately.

## Hydraulic libraries and controls (1 December 2026)

The shared **Libraries & Controls** workspace, contextual reference editors,
associated control sections and graphical curve/pattern previews are present
in the December 1 GUI snapshot. See the [product guide](libraries-and-controls.md)
for the current functionality and focused test command.

| Evidence | Status and scope |
|---|---|
| Linux GUI suite, earlier inspector integration snapshot | User reported **93/93** passing; does not establish acceptance of later curve editor changes |
| Linux GUI suite, engineering-table snapshot (log `20261201-032105`) | GUI and tests built, **92/93** passed; `aowis-hydraulic-libraries-widget` failed its engineering-table check. The subsequent preview/test initialization fix is present in the newer snapshot; a new passing result was not supplied. |
| Latest source review and localization audit (December 1) | 2,142 detected explicit keys; zero missing in German, French, Spanish or Arabic; zero unmapped ordinary `tr()` calls or suspicious literal captions detected |
| Stale library draft, control deselection and additional pump/valve transaction replay checks | Regression code present; execution not yet verified on the reviewed snapshot |

Qualification still requires a clean full Linux test run, visual checks of
curves and inspector controls, actual working-copy save/reopen and history
navigation across Commit boundaries, and Windows/WebAssembly runtime checks.
These are acceptance gates, not missing features of the core workspace.
