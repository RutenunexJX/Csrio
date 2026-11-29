# Architecture baseline

## User-visible contract

Workbench and `regmapc` edit the same schema-v2 YAML project. Both use the core XLSX exporter.
A workbook is a read-only view of the saved register model.

## Components and ownership

- `regmap_core` owns the only domain model, schema-version-2 serialization, validation,
  stable-ID diff, three-way recovery of drafts, default-project construction and XLSX export.
  It is independent of Qt Widgets and application state.
- `Csrio` owns editing, source navigation, live diagnostics, synchronization status,
  conflict resolution, and generated-output presentation.
- `regmapc` owns the API-versioned command envelope, stable-ID queries and project comparison,
  validation/generation entry points, revision guards, dry runs, and atomic model-patch
  workflow. It delegates model behavior and persistence to `regmap_core`.

There is no spreadsheet import path, second register model, or additional code-generation family
in this product boundary.

## Persistence and identity

The user-facing hierarchy is `Workspace -> Page -> Register Block -> Register -> Field -> Enum
Value`. The core retains the `AddressSpace` type as the serialized representation of a Page; it is
not exposed as a separate navigation level. A compound field may recursively own
member fields. Every object has a stable ID that survives renames, reordering, and round trips.
Display names and row positions never identify objects.

Workbench presents one Workspace-wide address map with one lane per Page and Register Block as
the smallest visual unit. Register and Field geometry remains in the tables and bit-field view.

Register base addressing remains normalized as `page base + block base + register offset`.
Register type, numeric range, initial/reset values, tags, and the reserved-slot flag are
properties of the single model used by YAML persistence, diff, validation and workbook generation.
Every Register occupies one fixed four-byte
address slot and starts on a four-byte boundary. Legacy array count/stride properties are accepted
only while loading older projects, normalized to a scalar Register, and omitted from newly saved
projects and generated views.

Workbench edits are transactions over a working copy. Each accepted transaction is validated
and enters the undo history. A successful atomic YAML save marks the working copy clean.
The workbook has its own generation result and can be retried independently.

CLI model patches use stable IDs and an expected project-file revision. The complete candidate
is validated and its derivative outputs are generated in memory before the project is atomically
replaced. A stale revision or a rejected operation leaves the project unchanged.
Structural move operations preserve the moved object and descendant stable IDs;
deep-copy operations deterministically replace every copied stable ID and clear old source
locations. Parent compatibility and the complete resulting address/bit layout are validated
before saving. A project that parses but has existing model validation errors remains available
to `apply`: one guarded patch may remove those diagnostics, but it must leave an error-free
candidate and cannot replace an old Problem with a different one. Failed or partial repairs write
neither the model nor generated outputs.

Workbench keeps a content digest for the manifest revision it loaded and watches both the file and
its parent directory so atomic replacements are detected. A valid external change is reloaded
automatically only while the Workbench model is clean. If local edits exist, or if the manifest
changes during Save, persistence stops before replacement and the two versions remain
separate. Reloading or overwriting then requires an explicit user choice; the overwrite path
rechecks the current disk digest before saving. A focused model editor counts as local input even
before its value reaches the WorkspaceStore. External reload is deferred without forcing focus,
validation, or cancellation, so partially typed and currently invalid text is not discarded by a
background CLI save.

Crash recovery stores three project-local files as one verified set: the editable draft, the
saved Workspace state on which that draft was based, and metadata containing both content
digests. Metadata is written last, so an interrupted autosave cannot pair a new draft with an old
base. On restart, Workbench performs a three-way merge between the recorded base, the draft, and
the current project. Independent changes survive from both sides. Property conflicts remain an
explicit user choice, with current disk values as the default; restoring still changes only the
in-memory Workbench model until Save. Legacy drafts without a verified base remain
available but are labeled as whole-model recovery when the project may have changed.

## Generated views

XLSX generation is deterministic for a normalized model. The workbook is written by atomic
replacement and then marked read-only. Workbook edits are
never merged. XLSX opens on a flat Overview worksheet with one row per Block and contains one
additional worksheet per Page, with Page metadata at the top and Block
metadata in section bands. Register groups alternate background colors; only structure registers
contain a generated static bitfield diagram and field tree. Diagram and field rows are initially
collapsed and can be expanded with Excel outline controls. Header rows are frozen. AutoFilter is
limited to the flat Overview sheet; mixed Page detail layouts are not filterable. A later
successful save or explicit generation
replaces any externally modified copy. A byte-identical output with intact read-only permission
is not replaced, so its timestamp and an existing read handle remain undisturbed. The CLI
`status` command exposes the same content-and-permission check without writing.

## Failure semantics

- Schema and model errors block persistence and output generation.
- A failed atomic project save retains the previous revision.
- An XLSX write failure after model persistence can be recovered with a revision-guarded generation.


## External disk decisions

Disk/CLI manifest changes are compared as stable, dependency-aware items. Selected or all changes can be
accepted or rejected after validation. Accept applies one undoable WorkspaceStore transaction; reject keeps
the Workbench value and records the decision against the observed disk digest. New disk revisions invalidate
old decisions. Parent/child changes cannot leave dangling objects. Neither decision silently overwrites disk.

## Workbench presentation

The shell separates project navigation, register tables, field details and diagnostics.
Selection is linked by stable identity. Text-backed status communicates dirty/sync/conflict and diagnostics;
color alone is insufficient. Technical addresses and values use aligned monospace presentation.
Bit spans are proportional, with a legend when labels do not fit. Keyboard and pointer selection use the same
model state. Bounded splitter persistence and light/dark semantic colors retain useful content at compact sizes.
UI refresh and asynchronous completion preserve the last valid model and reject stale results.

### DeskGrid nodes on Windows

DeskGrid starts one `Csrio.exe` per node with the argument array
`--deskgrid-session <endpoint> <project-file>` and an optional `--deskgrid-locator <JSON>`.
The executable advertises `deskgrid.csrio/v1` in both its Windows `DeskGridSession` version
resource and its local-socket `hello`. An omitted locator or `{}` opens the project.
An exact locator accepts one URI, for example
`{"uri":"regmap://register/reg-status?file=D%3A%2Fmaps%2Fdemo.yaml&field=field-ready"}`.
The project URI form `regmap://project?file=…&object=…` also accepts an object stable ID.
The file must identify the target project. A register-qualified field must belong to that
register. A missing object or a mismatched file produces an error before the node becomes ready.

The guest verifies the parent HWND against the local pipe server PID and returns its own
native child HWND in `ready`. Layout uses the parent client area. Suspend and activate retain
the editor instance, selection, scroll positions and undo history. Close uses the Workbench
save prompt. Release detaches before acknowledging the host, so a canceled close can continue
in an independent window. A lost connection leaves pending work available in the Workbench.
In builds with SuiteApp support, the node keeps its existing per-process GUI session, so
`regmapc gui <project-file> --session <pid>` can inspect its active editor and unsaved state.
