# Hydraulic editing and canonical MODEL transactions

This is the **current implementation**, not a list of older capture stages.
See [autosave and recovery](personal-working-copy-save.md) for transport and
[the remaining roadmap](dvmdb-integration-roadmap.md) for qualification work.
The private History dock supports adjacent DVMDB-verified single-network
Undo/Redo **and direct jumps** to eligible saved actions, archived actions
and Commit checkpoints. MODEL transactions carry reversible before/after
images; DVMDB persists original actions permanently at Commit. Unborn-base action navigation and independent complete branch ancestry
paging are implemented; live cross-process/platform acceptance remains
outstanding. See [History](history-contract.md) and the
[remaining History roadmap](history-roadmap.md).

## Model scope

`NetworkHydraulicDistribution` has 17 top-level typed collections, plus persistent root
metadata (network identity, titles, simulation options and timing,
energy/quality/report settings, MSX configuration and map backdrop). The
single registry `src/projects/hydraulic_draft_entity_registry.h` maps
collection ordinal to MODEL type and DVMDB native record kind:

| Ordinal | Collection | MODEL entity | Kind |
|---:|---|---|---:|
| 0 | `pipe_materials` | `HydraulicPipeMaterial` | 208 |
| 1 | `patterns_time` | `HydraulicPatternTime` | 209 |
| 2 | `curves_tank_volume` | `HydraulicCurveTankVolume` | 210 |
| 3 | `curves_pump_head` | `HydraulicCurvePumpHead` | 211 |
| 4 | `curves_pump_efficiency` | `HydraulicCurvePumpEfficiency` | 212 |
| 5 | `curves_valve_headloss` | `HydraulicCurveValveHeadloss` | 213 |
| 6 | `curves_valve_characteristic` | `HydraulicCurveValveCharacteristic` | 214 |
| 7 | `curves_generic` | `HydraulicCurveGeneric` | 215 |
| 8 | `nodes_reservoirs` | `HydraulicNodeReservoir` | 202 |
| 9 | `nodes_junctions` | `HydraulicNodeJunction` | 201 |
| 10 | `nodes_tanks` | `HydraulicNodeTank` | 203 |
| 11 | `demand_points` | `HydraulicDemandPoint` | 207 |
| 12 | `links_pipes` | `HydraulicLinkPipe` | 204 |
| 13 | `links_pumps` | `HydraulicLinkPump` | 205 |
| 14 | `links_valves` | `HydraulicLinkValve` | 206 |
| 15 | `controls_simple` | `HydraulicControlSimple` | 216 |
| 16 | `controls_rules` | `HydraulicControlRule` | 217 |

Map labels are no longer a hydraulic collection: MODEL A3 replaced
`HydraulicMapLabel` with map annotations (`MapAnnotation`) in a separate
per-network annotation layer. The GUI persists annotations as separate, per-network layer members.
Geodesic annotation placement and rendering projection use the domain-neutral
`MapAnnotationPosition` core, which accepts a list of typed, domain-owned point
targets. `map_annotation_distribution_targets.h` adapts the current hydraulic
network to that interface. The projection core has no hydraulic network
include. Drainage persistence and its network/domain target provider remain
separate work; merely selecting Drainage must never display Distribution
annotations or silently write them into a Distribution layer.

MODEL owns canonical `ModelCodec<T>`, `ModelEditTransaction`, and reversible
entity/root images. The GUI's `HydraulicEditTransactionCapture` watches model
UUIDs around a logical edit and records create/update/delete images; no-op
operations do not produce an edit. The GUI adapter verifies images and
collection membership against the previous staged candidate and emits typed
record changes and membership intents. DVMDB alone materializes native
network manifests and membership chunks; the GUI never authors those bytes.

A new AOWIS logical object has UUIDv7; valid imported MODEL entity IDs can
have other UUID versions, such as deterministic EPANET-import UUIDv5.
Network collections are sets: MODEL encodes them in canonical UUID order, so
the editor's in-memory order never reaches DVMDB or a digest. The same event
can contain network-root metadata and typed entity/membership changes;
this **mixed-event** path exists in source and must be qualified with real
HTTP/Standalone acceptance tests before it is considered finished. A node
removal with anchored map annotations creates ONE mixed event containing the
hydraulic deletion and each annotation's detached, last-resolved position;
local staging validates the combined network/layer candidate before writing
the durable queue. A save uses `annotationLayerId` and the hydraulic membership
intents in the same fenced `/save-events` request. A failed edit cannot be
silently split into separate hydraulic and annotation transactions.

## Current editor mutation paths

`HydraulicData` owns changes to the in-memory network. Node/pipe placement,
movement, split/rejoin and dependency cascades, simple/rule controls and
eight library collections have logical capture paths. The composite
**Libraries & Controls** workspace and the contextual asset
inspectors use the same editors and guarded UUID references. Creating and
assigning a library item from an inspector stages the new entry and its asset
reference together, validates the candidate network and emits one reversible
MODEL transaction (two entity changes and one library membership insertion).
Pattern mode and UUID changes are captured together. Library deletion is
blocked while a reference exists. See [Libraries & Controls](libraries-and-controls.md).
Root settings use `setNetworkRootMetadata()` and emit a root
MODEL event; mixed root/entity events are accepted by the current adapter.

The 2D map and 3D terrain editor share the same hydraulic model and editing
state. An invalid or unavailable terrain sample blocks edits that require
terrain height; solver infeasibility, no supply source or disconnected
hydraulics are not automatically Save/Commit errors. Current MODEL/native
reference rules still reject absent/wrong-type model UUID references and
invalid canonical values; permitting dangling references is **not** an
agreed integration requirement.

## Session and transport

1. Load a selected saved personal draft pinned to repository/branch,
   generation and base; reconcile any pending local queue entries.
2. Acquire a fenced writer lease and install the canonical model into the
   editor, then enable logical edit capture. Loading itself is not an edit.
3. Append the canonical event to `PersonalEditQueue` **before** an HTTP Save.
4. `HydraulicDraftEventAdapter` creates hydraulic changes and membership
   intents. For mixed events, the local stage also replays each annotation
   before/after image against the same previous candidate. DVMDB materializes
   annotation records itself and validates the combined candidate atomically
   under the same generation, session and fencing token.
5. Acknowledge only the event verified as persisted. For a lost response,
   inspect authoritative candidate/journal before removing the queue entry.
6. If in-memory and staged canonical networks diverge, block the session
   rather than display a false Autosaved state.

One Save is bounded (currently up to 128 changed entities, with finite
payload/journal limits). Bulk edits exceeding the limit fail; batching one
user operation while preserving atomicity remains planned. Full persistence acceptance also requires real GUI/DVMDB process restarts,
not merely stub queue tests. Pending History navigation now has its own
checksummed restart intent, documented separately in
[History recovery](history-recovery.md).

## What the current tests actually establish

`aowis-hydraulic-edit-transaction` tests canonical capture/replay for the
17 collections, root metadata, durable local queue operations and mixed
transaction staging. The real QWidget inspector acceptance test also checks
flushing a pending annotation edit before selection changes, writer revocation
and network replacement. Related widget tests cover libraries and controls.
DVMDB native and HTTP tests exercise server-owned manifests, leases,
generations, commit/reopen and mixed root/member events. The newest changes
in the reviewed source are **not asserted to pass** unless their test
execution has been reported. For the missing end-to-end tests, including operational Undo/Redo
acceptance, see the two roadmaps linked above.

For the Distribution annotation workflow and an explicit real-DVMDB acceptance
checklist, see [Map annotations](map-annotations.md). Drainage annotations
remain deferred until the Drainage network and persistence lifecycle exist.
