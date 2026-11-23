# World storage memory measurement

## Integration

`src/world/world_memory.hpp` exports:

```cpp
const auto report = dillen::world::MeasureWorldMemory(world);
const auto componentBytes = report.components.EstimatedBytes();
const auto storageBytes = report.EstimatedStorageBytes();
const auto totalBytes = report.TotalEstimatedBytes();
```

Sections are `entities`, `components`, `relations`, `mechanisms`, `algorithmEvents`,
and `rngStreams`. Each reports primary `records`, secondary `indexRecords`, recursive
`valueCount`, `listElements`, `objectMembers`, and `textCharacters`.

Every byte category has `exclusive`, `shared`, and `Total()`:

- `structureBytes`: store Data, persistent AVL nodes and entries, component value-vector
  headers, pending-event vector capacity and RNG map entry payloads.
- `indexCapacityBytes`: capacities of secondary-index ID vectors.
- `valueCapacityBytes`: component/mechanism value vectors, recursive List capacities,
  mechanism role vectors, and continuation vectors.
- `objectEntryBytes`: populated Object key/value pair sizes; nested dynamic storage
  is accounted for recursively, without counting inline values a second time.
- `stringCapacityBytes`: external string capacities including their terminator;
  detected inline string storage is already included in its owning object.

`EstimatedStorageBytes()` sums the six sections. `TotalEstimatedBytes()` additionally
includes `sizeof(AuthoritativeWorld)`, reported separately as `worldObjectBytes`.

`MeasureWorldComponentMemory(world.Components())` returns sorted `types` rows and
an `unattributed` section containing the store header and cross-type owner index.
Their estimated bytes sum to `report.components`; the breakdown must not be added
again to the world total. `valueKinds` follows the MechanismValueKind enum order;
empty containers, nested depth, inline/heap strings, vector allocations and standard
map counts report the reachable storage shapes.

After shared initial values are enabled, each component value-vector allocation is
visited once per report using `StorageIdentity()`. `valueStorageReferences` counts
non-null array references, `uniqueValueStorages` counts distinct arrays, and
`repeatedValueStorageReferences` counts deduplicated references. `logicalValueSlots`
counts root field slots across all records even when their storage is shared.
Payload/node/container counts and byte estimates count each distinct array once.
No byte category is removed: the deduplication prevents aliases from being treated
as separate allocations. For snapshots without aliases, the earlier byte accounting
is unchanged.

`standardMapOverheadEstimateBytes` is separate and is deliberately excluded from
`EstimatedBytes()` and `TotalEstimatedBytes()` to preserve the baseline categories.
`HasStandardMapOverheadEstimate()` identifies the supported MSVC 143 Release case.
Its mirrored tree-node layout includes three pointers, two flags and the key/value
pair, including alignment; each map has one full-size sentinel plus node metadata
for populated entries. This is an implementation estimate, not an allocator census.
It is based on the installed MSVC 14.44.35207 `xtree` node and `_Buyheadnode` layout.

## Interpretation and exclusions

These numbers are **reachable capacity/payload estimates**, not an allocator census
and not Windows Private Bytes. Collect actual process Private Bytes separately at
each phase. Do not subtract this report from Private Bytes and label the remainder
as a leak.

The report excludes allocator rounding/metadata/fragmentation/retained pages,
shared_ptr control blocks, standard-library map implementation node links/sentinels,
thread stacks, Catalog data, parser/host temporary data, runtime fact history, command
queues outside AuthoritativeWorld, and old values reachable only through other
snapshots. An empty standard-library map may still allocate implementation storage
not included here.

`shared` means reachable allocations may also be retained through another owner.
Sharing propagates from store Data through shared ancestor AVL nodes to entries and
their payloads; it is not inferred solely from leaf-entry reference counts. Component
value-vector sharing is also checked separately. `exclusive` is exclusive to the
measured graph under this ownership test; it does not assert that process Private
Bytes will fall by this amount when released.

Each report describes one world. Shared estimates from Catalog and world, or multiple worlds/snapshots,
must not be added as if they were distinct allocations. The routine does not create
a process-wide allocation identity set or retain diagnostic caches.

Measurement is a const traversal. It never calls `All()`, converts shared maps to
standard maps, clones records, increments ownership counts by copying shared_ptrs,
or calls a mutable store method. AVL traversal uses recursion over the existing
balanced tree; payload traversal uses the existing List/Object structures. Pointer
deduplication uses a temporary identity set proportional to distinct value arrays;
the type breakdown additionally allocates one row per component type. Both are
diagnostic data, not retained world/cache allocations. Call it on the single commit thread or while
the world is otherwise immutable; it is not synchronization for concurrent writes.

## Source audit and bounded sharing update

- The production `StandaloneSession::Start` path contains one
  `InitialWorldBuilder::Build` call. The builder makes local stores and moves them
  into the destination only after construction succeeds. There is no second build
  loop inside `InitialWorldBuilder`; multiple application-level Start calls must be
  measured separately by the Host rather than inferred from this source audit.
- Before the optimization, `ComponentStore::Attach` copied each compiled initial
  vector, recursively copying Object/List payloads. It now shares an owning
  `SharedMechanismValues` handle through the read-only `ComponentValues` facade.
  Validated writes call the shared wrapper's `Set`, which detaches before mutation;
  rejected/no-op component writes still return before reaching `Set`.
- Mechanism definition/spawn initial values, roles, and script initial state are
  copied into instances. Persistent map sharing protects unchanged snapshots;
  mutated mechanism entries still copy their owned payload.
- Catalog component initial vectors and world components now share owning handles,
  not borrowed Catalog pointers. World storage remains valid after Catalog destruction.
  Compiler-side default sharing is scoped to component/schema; this world change
  adds neither arbitrary-value interning nor a new MechanismValue payload representation.
- Schema defaults are filled in the entity-definition registry before runtime
  compilation, then compiled into per-definition initial values. Large default
  Object/List values can therefore exist at several layers; empty defaults are not
  evidence of a large nested payload. The Host and Catalog measurements determine
  how much survives release.

## Regression coverage

`entity_world_slice_probe.cpp` checks zero-copy map inspection, shared-ancestor
classification, payload/capacity counts, repeat-measurement pointer stability,
whole-world snapshots, copy-on-write separation, and failed-transaction/build
atomicity. Shared-default checks cover world survival after its owning Catalog is
destroyed, pointer deduplication/breakdown sums, first-write isolation and rejected
transaction rollback. `persistence_replay_probe.cpp` checks that repeated measurement
preserves serialized bytes, SHA-256 and fact sequence, and that shared initial values
preserve independent instances/snapshots plus save/reload byte/checksum consistency.

Centralized integration passed the 14 focused probes. The 94-probe batch passed
88, with the same six pre-existing fixture/content failures. Eight real-country
queries and save/reload matched the earlier successful save byte-for-byte.
Baseline, final measurements, accounting boundaries and log paths are recorded in
`RETAINED_STARTUP_MEMORY_20261121.md`; these figures are not a whole-project green result.
