# Hydraulic libraries and controls

**Libraries & Controls** is the network-wide workspace for reusable hydraulic
inputs and operating logic. It is also accessible contextually from the
hydraulic asset inspectors (including the inspectors opened from Maps).
Libraries and controls belong to the currently loaded hydraulic distribution
network, not to an application-wide catalogue or a separate database.

## Browse and edit libraries

Open **Libraries & Controls** in the main navigation and choose a collection
in the left sidebar. The entry list remembers the selected entry by UUID when
switching collections. Selecting a curve or time pattern shows its diagram
beside the list, without opening an editor. The panes are resizable. These
previews also work in read-only networks, including immutable revisions.

| Collection | Numerical data |
|---|---|
| Pipe materials | Age in years and optional Hazen–Williams, Darcy–Weisbach and Chezy–Manning roughness |
| Time patterns | Ordered multipliers |
| Tank volume curves | Water level and volume |
| Pump head curves | Flow and head gain |
| Pump efficiency curves | Flow and efficiency |
| Valve headloss curves | Flow and head loss |
| Valve characteristic curves | Position and relative flow |
| Generic curves | X and Y (no hydraulic quantity implied) |

Use **+ Add**, **Edit** or **Delete** in an editable network. IDs are display
names; references use UUIDs. The shared editor offers an editable numerical
table with row insertion and removal, a description/comment, and a live
preview for curves and time patterns. Optional material roughness cells can
be empty. A time pattern is drawn as discrete steps, not as interpolated
values or an assumed hourly schedule. Curve previews connect the entered
points in their stored order; they are not solver-calculated operating curves.

The central preview follows the active unit profile. The modal editor pins
its units and numerical locale at opening, while captions can still switch
language. This prevents a partly entered value from being reinterpreted.
Untouched cells retain their exact canonical values. Input must be finite
and valid; Save applies the draft, Cancel leaves the network unchanged.
The preview uses Qt Widgets/QPainter without a separate plotting dependency.

Editing a shared entry changes it for **all** referencing assets; the dialog
shows the number of referencing records. A referenced library entry cannot
be deleted. An editor opened against a library entry that subsequently
changes or disappears cannot overwrite the newer entry: reopen the editor
against the current network. Read-only networks permit browsing but not
library mutations.

## Work from asset inspectors

The reference fields offer a selector and **Edit**, **+ Add** and
**Libraries** actions. The Libraries action navigates to the matching
collection and, when assigned, the entry itself. Demand category rows use
a compact action menu rather than repeating the three buttons.

| Asset inspector | Contextual references |
|---|---|
| Pipe | Material (including material/age-dependent roughness) |
| Tank | Volume curve in Volume Curve geometry mode; water-quality source pattern |
| Pump | Library head curve, speed pattern, efficiency curve, energy price pattern |
| Valve | GPV headloss curve, PCV characteristic curve |
| Reservoir | Head pattern, water-quality source pattern |
| Junction | Pattern for each demand category, water-quality source pattern |
| Demand point | Pattern for each demand category |

Existing modes (for example constant, global and explicit pattern/curve
inputs) remain distinct. An unresolved reference is not silently treated as
unset. Relevant fields are disabled or hidden when their input mode does not
use them. Water-quality pattern editing requires an active source. Changing
an entry refreshes dependent presentation, including pipe roughness and tank
volume.

Creating a library entry from an inspector also assigns it to that asset in
one logical edit. Demand categories are embedded rows, not independent
UUID-addressed entities; their bindings guard the row generation and pending
creation against changes to the target. An invalid target must not leave an
unassigned library item behind.

## Control management

The sidebar contains **Simple controls** and **Rule controls**. Use these
pages to create, edit, delete and locate the assets referenced by controls.
Controls can be disabled without deleting their definitions.

A simple control performs one action on a link based on a threshold or time
trigger. Threshold triggers use water level for tanks/reservoirs and pressure
head for junctions; time triggers use elapsed simulation time or time of day.
The target and action must be compatible:

| Target | Action |
|---|---|
| Pipe | Open or close |
| Pump | Open, close or speed ratio |
| PRV, PSV, PBV | Open, close or pressure-head setting |
| FCV | Open, close or flow setting |
| TCV | Open, close or loss coefficient |
| PCV | Open, close or position setting |
| GPV | Open or close; numeric setting is not represented by the current model |

Rule controls support premises (IF/AND/OR), THEN actions, ELSE actions,
priority and enabled state. The rule editor exposes its premise/action lists
and the corresponding subdialogs. Unlike the unit-aware simple-control
inputs, the rule subdialogs currently use explicitly labelled canonical
numeric fields. The central rule list provides clause summaries in tooltips.

The **Locate asset** action lists referenced assets for navigation. It is not
a simultaneous map visualization of the whole rule.

### Associated controls in inspectors

Expand **Controls** on the Configuration tab of a pipe, pump, valve, tank,
reservoir or junction inspector. This section is collapsed by default.

- Link inspectors include simple controls targeting the link.
- Node inspectors include threshold controls triggered by that node.
- Both include rules referencing the asset, with its role(s) in premises,
  THEN actions and/or ELSE actions shown in the list.
- The same central editors are used for contextual Add/Edit/Delete. Creating
  a simple control preselects the scoped asset. When adding a premise or
  action to a rule, the relevant reference selector is preselected where
  applicable. The remaining fields still need to be configured by the user.
- **Libraries & Controls** opens the appropriate central page and preserves
  the selected control UUID when one is selected.

Demand points and annotations are not directly referenceable control objects
in the current model. A rule or simple control may reference other assets
than the one whose inspector is open. Editing permissions are the same in
both entry points; viewing a control does not modify the network.

## Persistence and history

`HydraulicData` is the only persistent edit path for these widgets. The
canonical MODEL transactions and private working-copy autosave infrastructure
are shared with the rest of the distribution editor. No extra storage,
independent undo stack or synchronization protocol is involved.

A library create-and-assign emits one transaction containing the new library
entity and the changed asset. Ordinary library CRUD, reference/mode changes,
and control CRUD are logical edits of their own. Cancelling a dialog,
navigating, refreshing a diagram, changing language or changing displayed
units does not create an edit. Saved edits participate in the ordinary
[History](history.md) workflow; Commit remains separate from autosave.

## Implementation and verification

| Source | Responsibility |
|---|---|
| `src/tabs/tab_hydraulic_libraries_controls_widget.*` | Composite workspace navigation |
| `src/tabs/tab_hydraulic_libraries_widget.*` | Collection lists, selection, read-only previews |
| `src/tabs/hydraulic_library_editor.*` | Shared numerical editor, conversions and QPainter preview |
| `src/widgets/hydraulic_library_reference_widget.*` | Contextual UUID selector, editing and assignment |
| `src/tabs/tab_hydraulic_controls_widget.*` | Central and asset-scoped simple/rule control lists and editors |
| `src/network/hydraulic_library_references.h` | Shared reference counting and deletion protection |
| `src/network/hydraulic_data.*` | Model mutations, validation and logical edit capture |

Run the full Linux suite with `./compile_linux_tests.sh`, or use this focused
CTest selection after building the test targets:

```bash
ctest --test-dir build-linux-tests --output-on-failure \
  -R '^(aowis-hydraulic-libraries-widget|aowis-hydraulic-controls-widget|aowis-entity-inspector-live-language|aowis-hydraulic-edit-transaction|aowis-gui-localization-completeness)$'
```

The tests cover collection CRUD, shared editors, selection and read-only
previews, cancellation, unit conversion/precision, live language changes,
contextual assignments and control filtering. Transaction tests exercise
canonical forward/inverse replay of the create-and-assign operations. These
checks do not replace interactive inspection of the diagrams, full live
DVMDB save/reopen and Undo/Redo across Commits, or native Windows and browser
WebAssembly acceptance. See [verification status](verification-status.md)
for the distinction between recorded results and outstanding qualification.
