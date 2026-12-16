# Projects workspace — current user interface

The **Projects** tab unifies DVMDB databases, project containers, named
branches, committed revision history and working **HEAD** cards. Its inspector
is selected by the object clicked in the navigator or graph. For a practical
workflow see [quickstart](dvmdb-quickstart.md); for graph semantics see
[graph layout](project-graph-layout.md).

## Workspace structure

| Area | Current responsibility |
|---|---|
| Servers (left) | Configured local/remote databases, connection status, per-source visibility, and ♛ personal database designation |
| Projects & Branches (left) | Project and named-branch navigation; selecting a *branch row* opens its branch-management inspector |
| Revisions (left) | Immutable committed revisions; absent for a branch with no commits |
| Graph (center) | Server and project cards, **immutable revision cards** and **writable HEAD cards**; no independent branch cards |
| Inspector (right) | Context-sensitive Overview and management tabs for Database, Project, Branch, HEAD or Revision |
| History dock (main window, left) | Saved/pending actions and first-parent Commit markers; DVMDB-backed Undo/Redo, expandable archived actions (50/page), direct selection of eligible actions and Commit checkpoints |

The personal database has a crown in the navigator and a gold server card in
the graph. A visibility checkbox is a graph/list filter, **not** a
connect/disconnect control. DVMDB connection and repository identity are
configured in the Database Inspector; its health indicator must not confuse a
reachable server with an unreadable project catalogue.

Every project, branch, revision and private draft uses UUIDv7 identity.
Branch names are labels and may change. A revision's SHA-256 is integrity
metadata, never an object ID.

## Deleting HEAD, revisions and branches

The HEAD/Revision **Overview** tab exposes a contextual Delete action. For
an unborn HEAD it deletes the entire unborn branch. For an existing HEAD it
discards the one saved, leased private working copy (and its Undo/Redo event
journal), leaving committed revisions untouched. It fails safely when multiple
copies exist or another editor holds the lease. For an immutable revision the
button truncates the selected branch's first-parent history at that revision,
including later commits. Deleting the root or first local fork commit removes
the entire branch. Its **Branch** tab also exposes **Delete entire branch**;
the branch-management inspector offers the same action.

DVMDB pins destructive operations to the expected branch HEAD and refuses
revision or branch deletion while any working copy for that branch exists.
Shared immutable ancestry and merged revisions remain stored when needed by
surviving branches. All destructive actions require explicit confirmation;
after the response the GUI reloads the authoritative project catalogue.

## Graph cards and click targets

A newly created project automatically has `main` with **no committed
revision**. Its graph starts as `Server → Project → HEAD (Branch: main)`.
Creating another independent unborn branch from the **Project Inspector**
adds another HEAD card directly beneath the project, without creating a
revision. A branch created **from an immutable revision** has a new HEAD
linked to its selected fork revision. There is no separate branch card.

After committing HEAD, an immutable revision card is added. The next writable
HEAD inherits the committed network through that revision. A revision shared
by several branches is one immutable object, not duplicate history.
Revision-to-revision edges encode only true parentage; the HEAD-to-base or
Project-to-unborn-HEAD links are structural, not extra commits.

- Click a **HEAD card** → HEAD/Revision Inspector in HEAD mode.
- Click an **immutable Revision card** → the same Inspector in Revision mode.
- Click a **Branch in the left tree** → Branch Inspector; this is distinct
  from clicking its HEAD card.
- Click a Project or Database card → its respective inspector.

The graph starts top-down; the direction toggle switches to left-to-right
(oldest to newest). Fit is available explicitly. Camera movement,
selection and source filtering never change saved history.

## Inspectors

**Project Inspector:** Overview has editable **Name** (persisted project
rename), Tags/Description display, **Create branch**, **Clone project** and
**Import network** where that project-level action is available. Branches tab lists branches
and offers another **Create branch** button at the bottom. The branch dialog
asks for **name, tags, description**, then creates an independent unborn HEAD.
No source revision selector is needed when invoked from a Project.

**HEAD Inspector:** `Overview | HEAD | Branch`. Overview shows selected
branch, saved network inventory (junctions, pipes, reservoirs, tanks, pumps,
valves), **Open network**, **Import network**, **Export network**. The **HEAD**
tab contains the editable two-line-height commit message, draft-specific
tags and description fields, state, disabled **Create branch** with a
commit-first tooltip, **Commit**, and the **Why commit a revision?** explanation.
The **Branch** tab edits name, tags and description of the owning branch;
branch renaming requires confirmation. There is **no Revisions tab** on HEAD.

**Revision Inspector:** `Overview | Revision | Branch | Ancestry`.
Overview summarizes the pinned immutable network. **Open network** offers
read-only Distribution Monitor or creating a new branch to edit the
selected revision. Revision tab offers an editable **display message**,
metadata fields and **Create branch**; immutable contents and record SHA-256
are never rewritten. Branch tab edits branch metadata. Ancestry displays
actual parent revisions.

**Current metadata limitation:** Tags and Description shown on the
HEAD/Revision details and Branch tabs currently share the branch-metadata
save path. They are **not yet separately persisted per-HEAD/per-revision
annotations**. A distinct revision/HEAD metadata store remains future work.
Do not present the duplicate editors as independent persisted fields.

**Database Inspector:** `Overview | Connection | Projects`; server status and
connection settings belong here. Keep repository UUID identity distinct from
the editable database display name. **Paste clone** sits next to **Create
project** (Overview and Projects tab).

## Cloning a project to another database

**Clone project** (Project Inspector) puts the project on an in-app clipboard
for the session. Selecting another database then enables **Paste clone**; it
is greyed out with a tooltip that says why when nothing is copied, the
database is the project's own, a database is unverified or not connected, or
another clone or write is running. A database that already holds the project
offers **Update clone** instead.

A clone is the *same* project: project, branch and revision UUIDv7s are kept,
and the graph joins the copies with a dashed line. `ProjectCloneTransfer`
verifies both repository identities and MODEL codecs, accepts any known
target role (personal, former personal, shared or unconfigured; clones go
personal → other, other → personal or between any two others), provisions the project
(`clone-target`) and copies the branches in fork order:

- an unborn branch is recreated by UUIDv7 with its description and tags;
- a forked branch is created at its fork revision on the already copied
  origin, then receives only its own history;
- history moves as bundle chunks no larger than the smaller of both
  databases' `transferLimits.maxBundleBytes` (`GET .../bundle?maxBytes=`),
  each imported before the next is requested;
- branch description and tags are copied last.

Every target write is pinned with `X-AOWIS-Expected-Repository-Id`. Every
step is idempotent and import only fast-forwards: after a failure or a
cancel, **Update clone** continues where it stopped; on a finished clone it
brings branches up to date; a branch that changed on both databases is
reported as a warning and left alone. Uncommitted drafts are never copied.
Needs DVMDB with chunked bundle export on both databases.

**Delete project…** (Project inspector) removes a database project
permanently: all branches, revisions and networks, and its saved working
copies (`POST /projects/{id}/delete` with the confirmed `expectedName`,
pinned). The confirmation names the database and the branch count and says
that clones in other databases stay. DVMDB refuses while a working copy of
the project is open for editing (close the editor first) or an operation on
it runs (retry). A preview project is only removed from memory.

**Push** (HEAD or revision inspector, personal database only) sends committed
history of one branch to another database that has the same project
(`ProjectCloneTransfer::startPush`). Pushing a HEAD sends every commit of its
branch that the target does not have; pushing a revision sends it and every
earlier one, and the target branch then ends at that revision — later
revisions stay only in the personal database. A revision is pushed on each
branch whose first-parent history holds it (one is chosen when there are
several). A project can have several upstreams: the dialog lists every other
database with the project that does not have the revision yet, all ticked, so
one Push goes to all of them, or only to the ticked ones. They are pushed one
after the other; a failure on one does not stop the others, Cancel does, and
one message reports what reached which database. The chunks use `GET .../bundle?maxBytes=&upTo=`
from the target branch's HEAD; a branch the target does not have is created
there with its UUIDv7 (at its fork revision when the target has the origin)
and its metadata. Push only fast-forwards: a target branch that is further or
changed on its own stops the push with "Update the clone first", and nothing
is overwritten. When the personal database tracks the target branch (after
a Fetch or an earlier Push), a target that moved since that observation
stops the push before anything is sent ("Fetch, merge the changes, then push
again"); every bundle names the exact expected target HEAD
(`X-AOWIS-Expected-Branch-Head`, refused with `head_mismatch` when the
target moved meanwhile), and a finished push records the pushed revision as
the new tracking observation in the personal database. Uncommitted working
changes are never pushed. Push is
disabled, with the reason as its tooltip, when there is nothing to push
("Already in …"), no other database has the project, or the target is not
connected.

Branches of any other database have no HEAD and cannot be edited there.
Their Branch inspector says so and offers **Edit in personal database**: it
clones the project into the personal database (or brings the existing
clone up to date, fast-forward only), shows the personal database if it was
hidden, and selects the branch's HEAD there, where Import network, editing
and Commit work; Push brings the commits back. Without a personal database
the inspector says how to mark one.

**Fetch** (HEAD inspector, personal database only) brings the commits of
every other connected database with the same project into the personal
database, one database after the other (`ProjectCloneTransfer::startFetch`).
Nothing local moves: the remote history is stored next to the local
branches and each remote branch HEAD is recorded as a tracking ref. The
result lists every branch per database: up to date, new commits there (your
branch can move forward), commits of yours to push, both have new commits,
only there, or no commits there. For the selected branch, **Merge … from …**
opens a preview of the merge of the fetched HEAD (DVMDB `hydraulic-merges`
with `sourceRevision` and `dryRun`): whether the branch moves forward or gets
one merge revision, every changed entity with the changed fields on each
side, and the conflicts. Conflicting entities are resolved as a whole: keep
my version or take theirs for all of them; conflicts that no version choice
resolves block the merge. **Merge** then publishes it (with the same author
as Commits). A branch with uncommitted working changes is not merged:
commit or discard them first. Field-by-field choices come with the full merge
dialog.

## Open, Save, Commit, Publish

The normal editing entry is **HEAD → Overview → Open network**. A confirmation
explains that the in-memory editor network will be replaced; supported edits
are automatically captured and saved to the private DVMDB draft. The editor
requires a verified personal repository and fenced writer lease. Uncaptured
or inconsistent edits block the session rather than pretending to save.

| Operation | Meaning | Status in current GUI |
|---|---|---|
| Open HEAD | Load saved private working state and open Distribution Editor | Implemented; requires selected usable private draft |
| Open Revision | Read-only Monitor, or create a branch based on that immutable revision for full editing | Implemented entry point; end-to-end platform coverage remains to be verified |
| Save / autosave | Durably record MODEL events in private draft; no immutable revision | Implemented for entity and root metadata events, including mixed transactions; full end-to-end acceptance outstanding |
| Commit | Require a nonblank commit message, commit saved modified draft, advance only personal committed HEAD | Implemented via DVMDB Local Commit API; still requires valid saved draft/lease |
| Publish / Push | Conditionally advance shared history, separately from personal Commit | **Push** of a HEAD or of a revision (up to and including it) to a database with the same project, fast-forward only |
| Fetch/Clone | Transfer a specific remote branch into personal working repository | Branch-level checkout exists; whole-project **Clone project / Paste clone** between any two databases is implemented (fast-forward only); **Fetch** (HEAD inspector) stores the remote history next to the local branches, records tracking refs and compares every branch |
| Merge/reconcile | Resolve divergent committed histories without losing drafts | **Merge** of a fetched HEAD with a preview and whole-entity conflict choices (keep mine / take theirs); refused over uncommitted working changes; field-level choices not yet |

**Commit while the network is open for editing.** The editor's writer
session holds the draft's lease and keeps renewing it, and DVMDB refuses a
second writer ("draft held by another writer session"). Commit therefore asks
the editor to hand the lease over (`DraftLeaseHandover`): edit capture pauses
(status *Committing · Editing paused*), every queued edit is saved, the editor
releases its lease, the Commit takes it, releases it again (also after a
failure) and editing reopens on the same draft without leaving the Projects
page. Nothing is handed over while editing is blocked, closing or still
opening, and a queue that does not drain within 30 s cancels the Commit and
resumes editing.

After Commit the saved draft overlay can be empty, but the network still
exists in its committed **base** revision. The HEAD loader and summary must
read the full saved draft view, not just pending changed records.

## Network actions, restrictions and unresolved work

**HEAD Overview summaries** use `GET /working-copies/{draftId}/networks/summary`
for a selected saved private draft (including its committed base).
**Revision Overview summaries** use the exact committed revision. A zero
network count, a network with zero entities and an unavailable summary are
**different states**; do not silently equate them.

- **Open network:** opens the chosen HEAD/editor or revision viewer/branching
  dialog, never whichever unrelated model is already in memory.
- **Import network:** targeted EPANET `.inp` / `.ejsdb` bulk import currently
  supports an **untouched, empty, unborn private HEAD** only. The server
  rejects overwrite of an already populated draft. A HEAD manually emptied
  later is **not** automatically eligible for this first-import path.
- **Export network:** exports the chosen exact saved HEAD generation or exact
  committed revision, not the currently open editor network. Current flow
  expects exactly one selected network with a verified identity.
- There is **no Delete network button** in the Inspector. If users remove
  all entities they do so in the network editor using its normal selection
  and deletion operations; that does not itself guarantee the network root
  has ceased to exist.

A failing summary or a reported unavailable database is not evidence of data
loss. Check `/health`, `/repository`, `/ready`, `/projects`, the selected
repository UUID, and the saved draft/committed revision separately.

## Opening networks from the main toolbar

The toolbar's project and branch dropdowns are **network selectors**, not
revision previews. The branch dropdown always has a **[none]** placeholder:

- A project with exactly one branch preselects that branch and offers the one
  **Open hydraulic network** confirmation.
- A project with multiple branches selects **[none]**; selecting a real branch
  offers the same confirmation. No separate branch-selection dialog appears.
- **[none]** is a GUI choice, never an unborn DVMDB branch. Choosing it has no
  database side effects. Choosing the already-open branch does not reload it.
- The same confirmation is used by the writable HEAD / Project Inspector.
  For a remote branch it states that checkout into the ♛ personal database
  will happen first. Cancel changes neither the network nor DVMDB.
- After confirmation, checkout, draft discovery, initialization and verified
  load run asynchronously with status shown in the toolbar/footer, not in a
  flashing secondary dialog. A stale modified draft can still require an
  extra explicit safety decision; this is not an ordinary branch prompt.
- When switching away from a private editor, the previous fenced session is
  closed and its locally queued events remain durable. The new network is
  installed only after its own verified session is ready. A failed switch
  must not replace the in-memory model.

**History action (current):** The toolbar's **Open revision history in
Projects** action opens the left **History** dock without leaving the hydraulic
editor. The dock shows the selected branch's first-parent Commit markers,
saved and pending draft MODEL events, and the **authoritative position** from
DVMDB when a private draft is open. Undo and Redo request only the adjacent
coordinates returned by `GET /working-copies/{draft}/history/cursor` and use
fenced `POST /working-copies/{draft}/history/navigate`.

Navigation is disabled while a private Save is pending, the writer is
blocked, the History cursor cannot be verified, the lease requires renewal,
or DVMDB has no eligible action. Successful navigation applies a canonical
**sparse change set**, verifies source/destination SHA-256 and restores edit
capture only after the server cursor is refreshed. It does **not** reload
`NetworkHydraulicDistribution` over HTTP for every Undo/Redo/jump.

If the acknowledgement is lost, the GUI retains the original operation UUID,
source generation and cursor, pauses editing and performs SHA/cursor-based
reconciliation on reconnect. A durable client-side intent supports the same
recovery across GUI restart without first downloading the full network.
A mismatch blocks the editor rather than silently changing databases or
issuing another Undo. Archived actions and eligible Commit checkpoints can
be selected directly; snapshot-only checkpoints and unsaved pending events
are not navigable. Commit ancestry loads separately from the Projects graph.
The current navigation scope is **one unambiguous network**, including
eligible actions on initialized unborn drafts. DVMDB can store more than one
network; this does not expand the current History navigator. See
[History recovery](history-recovery.md) for the exact protocol and limits.

The toolbar status area now indicates **No network**, **Opening…**,
**Saving · N pending**, **Autosaved**, **Read-only**, or **Open failed**.
It is not a manual Save control. The Commit action remains separate
from draft autosave. In the graph, a personal server retains its generic server icon and uses a
gold card with the crown beside its server name.

## Known acceptance gaps

The complete `NetworkHydraulicDistribution` model contains 17 persisted entity
collections. Generic entity capture does not prove that every GUI mutation
path or root setting autosaves. The remaining work includes real end-to-end root-metadata
and full mutation-path acceptance, import into an existing draft, Standalone
and WASM verification, user-friendly recovery for stale/conflicting drafts,
and Fetch/Publish. See [Save/recovery](personal-working-copy-save.md),
[network import](network-open-import-replacement.md), and the
[integration roadmap](dvmdb-integration-roadmap.md).
