# Native source layouts

The [session declaration](../Dillen-Game/assembly/game.dsession) selects sources.
On a cold prepare, the [initialization layer](src/Initialization_Layer/session_builder.cpp)
reads active `*.dsource` files before it builds its
normal file catalog. A layout uses the same structured-text lexer and parser
as authoring documents and GUI documents:

```text
source_layout = {
    binding = {
        name = game.events
        pattern = events/**/*.txt
        content_type = game.event_text
        mode = document
        priority = 0
        interaction = {
            item_path = country_event
            identity = field:id
            case_insensitive = yes
            predicate = trigger
            choice = option
            logical_all = and
            logical_any = or
            logical_not = not
        }
    }
}
```

`name` identifies a binding; `pattern` matches the mounted virtual path;
`content_type` is an authored classification, not an engine opcode. The
optional `priority` participates in the normal file-template precedence.
All three required fields are content data, so no game-specific directory or
script keyword is embedded in the parser or kernel.

Repeated optional `pattern_alias = <relative glob>` entries explicitly select
additional mounted paths for the same binding and parser. They use the same
priority and must be distinct after path normalization, including from `pattern`.
For example, `pattern = Sample.txt` plus `pattern_alias = events/Sample.txt`
supports a package root and an events mount without capturing
`decisions/Sample.txt`. Avoid an unrestricted basename glob for file-specific
semantics. Aliases do not change the interaction namespace or identity.

`operators_from = <binding-name>` explicitly reuses another loaded binding's
operator declarations, including their original Source Map spans. It imports
only operators, not interaction layouts, roles, namespaces or source files.
Collect all active layout bindings before `RegisterNativeSourceBindings`;
missing sources, cycles and duplicate operator names within a role family
(including ASCII case variants) are errors, not overrides. Import dependencies
across packages still require explicit package dependencies. The authoring
pipeline resolves imports again from its final, source-mapped layout artifacts.

An optional `interaction` block declares how authored interaction documents
are indexed. `item_path` follows assignment blocks from the document root;
`*` matches any key at one level. `identity` is either `key` or
`field:<name>`. Repeated `predicate`, `effect`, and `choice` declarations
classify fields without changing their source order, syntax, or spans;
unlisted fields remain data. A binding may declare several interaction paths
(the event source currently declares both country and province events).
Optional `subject_type` declares an Entity Type for the interaction subject;
the binder retains it as a typed Query subject rather than inferring it from
the script filename or a game-specific event keyword.
These are native content declarations, not a compatibility translation.
Optional `logical_all`, `logical_any`, `logical_not`, and `logical_none` name the script's
composable operators. A predicate field is an implicit conjunction; declared
logical blocks become source-linked AND/OR/NOT nodes. Unrecognized clauses
remain atomic syntax for later game-mechanism binding rather than being
guessed or silently evaluated. For a multi-clause block, `logical_not` negates
the conjunction; `logical_none` negates the disjunction (one matching clause
is enough to reject the block). A layout cannot assign the same keyword to both.
`case_insensitive = yes` applies ASCII-insensitive matching to item paths,
field roles, identity-field names, and logical operators without rewriting
the preserved source tokens or interaction identity.
`require_role = yes` omits matched containers with no declared predicate,
effect, or choice field. Combined with `item_path = *`, it can index a
wrapperless authored interaction without treating ordinary containers as
interactions.

`mode = document` requires a complete syntax tree. `mode = tokens` preserves
the common lexer output for documents whose structure is interpreted by a
separate binder. `mode = document_or_tokens` tries the tree first, then keeps
the tokens and emits `native_source.structure_recovered` warnings if the
source has malformed structure. The resulting document records whether a tree
is available and retains the original structural diagnostics. Lexical errors
remain fatal in every mode.

Use `document` for executable event and decision sources. A token fallback
retains evidence for inspection; it does not repair the document. Fix broken
syntax, duplicate numeric event IDs and references in the original inputs.
Layouts do not patch lines, balance braces or derive identities from file order.

Layouts are discovered through the same source-layer overlay and explicit
include rules as other files. With no include filter, discovery reads all
`*.dsource` files; with an explicit filter, callers must include each required
layout themselves. Discovery does not silently add excluded layout files.
The final catalog also includes the selected layout files, so their
content participates in package/source integrity checks. The session retains
both native documents and their Source Map for subsequent semantic binding.

For structurally valid documents, the native source also exposes ordered
interaction records with identity and typed field roles. Every field points
back to its original syntax entry, so duplicate fields and nested content
remain available to later binders. Recovered token-only documents expose no
partial interaction records; their original tokens and diagnostics remain
available. A missing identity emits a warning rather than dropping syntax.

`Dillen-Game/events` and `Dillen-Game/decisions` currently declare native
bindings. Their 169 text files are classified without a HOI3-specific path
switch; nine malformed files require token-level recovery. Interaction
extraction is **not** trigger/effect compilation or runtime registration.
The wrapperless decision in `SF_ITA.txt` is selected by the generic
`require_role` rule; comment-only and empty event files remain valid sources
with no interactions.

## Native static Definitions

`definition` blocks lower native syntax into the same Static Definition drafts,
Schema validation, composition, reference freeze and Runtime Catalog used by
`.dstatic`. They do not instantiate Entities or infer historical availability.

```text
definition = {
    type = sample.person
    schema_version = 1
    item_path = people
    name_prefix = sample.person.
    duplicate_fields = last
    duplicate_definitions = last
    file_order_source = registry.txt
    field = { target = source_id source = key }
}
```

`item_path = "."` selects root entries. Slash-separated container paths accept
`*`; `item_keys` optionally selects comma-separated exact names, and
`item_excluded_keys` excludes exact keys. Identities
use the explicit prefix plus source key and existing canonical-symbol rules.
Different keys sharing a source file remain separate Definitions.
Unmapped Schema fields read same-name members. Explicit field sources are
`key`, `parent_key`, `ordinal` (zero-based selected source order), `value`, or
`field` with `source_field`. `source = constant` requires an explicit scalar
`value` and validates it against the target Schema. `reference_prefix` creates typed static references
which must resolve at freeze. Objects/Lists follow the recursive Static Schema
without source rewriting. Missing optional fields stay absent; defaults and
required checks remain Schema-controlled. Unknown fields, invalid values and
incomplete syntax reject. `excluded_fields` names separately handled members.

An optional field mapping may explicitly use `empty = omit` with `source = field`
or `document_field`. Only an exactly empty scalar is omitted; whitespace,
malformed numbers and empty blocks still undergo normal validation. Required
fields, other policies and `repeat = collect` reject this declaration. With
`duplicate_fields = last`, a final empty scalar removes the earlier value;
with `reject`, duplicates still reject before omission. Undeclared empty-field
handling is unchanged. This preserves blank optional CSV cells without turning
them into a numeric zero or rewriting the source.

A field may declare `repeat = collect` with `source = field`, an explicit
`source_field`, and a List Schema. Each occurrence is read against the List's
element Schema and appended in original order. A single occurrence becomes a
one-element List; an absent optional source stays absent. This field-level
policy overrides `duplicate_fields` only for that field. It preserves repeated
blocks rather than replacing, merging, deduplicating or summing them. Element
types and the completed List are both validated; non-List targets, unknown
repeat policies and non-field sources reject at the declaration.

Structured field mappings may opt into two recursive reading policies:

```text
field = {
    target = rules source = field source_field = rule repeat = collect
    key_case = lower_ascii nested_repeat = collect
}
```

`key_case = lower_ascii` normalizes ASCII uppercase Object member keys only;
the default, also spelled `preserve`, keeps them unchanged. It does not rewrite
String values, source text, the outer `source_field`, identities, or the String
keys stored by `entry_key_field`. Unknown normalized keys still reject against
the Schema. Colliding non-List keys still use the declared `duplicate_fields`
policy; normalization does not implicitly permit duplicates.

`nested_repeat = collect` treats each named assignment to a List-valued member
inside an Object as ONE List element, read against that member's element Schema.
It applies recursively within this field mapping only. Repeated blocks retain
their separate values and per-key source order even under `duplicate_fields =
last`; they are not merged or deduplicated. An explicitly empty block remains
an element, while an absent member uses the normal Schema default/required rule.
Non-List members retain the ordinary Object behavior. Without this opt-in,
List-valued members still require their existing bare-value List syntax.
Both policies reject unknown modes or scalar mapping targets. Required fields,
types, nesting limits and diagnostic source spans continue to be checked.
No logical meaning is attached to member names by this reader.

`document_from = value` follows each selected item's scalar relative path to
another loaded, complete native document in the same Content Package.
Absolute paths, parent traversal and missing documents reject. Identity still
uses the registry key; sharing a referenced document does not merge identities.
Fields may use `source = document_field` with `source_field` to read its root
members. `document_excluded_fields` explicitly names separately handled members;
all other unconsumed referenced members reject at their original source spans.

A List-of-Object field may declare `entry_key_field` and `entry_value_field`
to read a keyed block as ordered records. The key field must be a declared
String field; the value follows its declared Schema. Repeated keys and repeated
List elements remain in source order. This is not an implicit dictionary merge
and cannot be combined with `repeat = collect` on the same field.

Native minister-type declarations use this policy for `decay`: distinct
technology keys and their signed Decimal values remain separate ordered
blocks. Repeated same-key blocks are also preserved as source data; their
eventual gameplay combination is not invented by the static loader.

`duplicate_fields = last` replaces earlier fields in one record.
`duplicate_definitions = last` requires a loaded `file_order_source` document
of named scalar relative paths. Files use their first occurrence there;
shared files load once. Later files replace the whole earlier same-identity
Definition, not merge fields; repeated records in one file use source order.
Equal-priority declarations and absent order sources/files reject. Catalog
scan order is never a policy. Provenance identifies the winning record.

Binding-level `text_encoding = UTF-8` or `GBK` decodes an in-memory syntax
view, keeping raw bytes/fingerprints unchanged. GBK conversion precedes lexing
so a double-byte character ending in `0x5c` cannot become an escape. Tokens,
AST and diagnostics retain original byte offsets, lines and columns, including
CR/CRLF. GBK currently requires Windows; other platforms fail explicitly.

Mount `Dillen-Game/common/static_contracts` as a separate Contract layer.
The Content layer is rooted at `Dillen-Game/common`, without a virtual prefix,
and must restrict its include patterns to:

```text
packages/common_static_content.dpackage
rulesets/common_static.druleset
static_content/**/*.dsource
buildings.txt
ideologies.txt
governments.txt
government_positions.txt
minister_types.txt
countries.txt
countries/*.txt
```

Select `dillen.common.static_root` version 1. Root Rulesets may explicitly
request `required_static_definitions = { all = yes }`; authoring expands it
to concrete identities from locked Packages before final Ruleset registration
and compilation. Unlocked Packages are not selected. Extensions must name
their additions explicitly; existing explicit closures remain unchanged.

Native declarations cover buildings, ideology groups/members, governments,
positions, minister-type parameters, distinct country registrations and ministers in registered shared
country files. Minister order is explicitly `countries.txt`; unregistered
files do not become countries/persons by filename inference. Building source
order is retained as data. Minister dates and trait symbols are not availability,
appointments or applied modifiers. Independent parties, military-person
histories, resources and full history initialization
remain separate work. Added existing-probe cases have not been built or run.
Country profiles now include authored color, graphical culture, major status,
template and unit-name pools through referenced documents. Election metadata is
stored only; it does not implement parties, ideology or election behavior.

## Static-backed Entity tables

An opt-in `.dentitytable` may materialize composed Static Definitions instead
of duplicating them into hand-written Entity rows:

```text
entity_table = {
    entity_type = sample.actor
    name_prefix = sample.actor.
    source_static_type = sample.profile
    source_static_package = sample.profiles
    source_schema_version = 1
    identity_field = code
    component = {
        type = sample.identity
        schema_version = 1
        field = { target = code source_field = code }
        field = { target = colour source_field = color packed_bits = 8 }
    }
}
```

The owning Content Package must explicitly require the source Package (or be
that Package). Materialization follows static composition/reference freeze and
precedes Entity freeze. Identities use the declared String/Integer field, not
source paths or scan indices. Component Schemas validate every output; absent
required values, unknown fields, type mismatches and duplicate identities reject
without partial output. `packed_bits` explicitly packs a List of nonnegative
Integers left-to-right into a signed Integer's 63 non-sign bits, checking each
member's width. `missing = omit` preserves absence and delegates completion to
the existing Component Schema; it does not invent a numeric default.

`field = { target = profile source_definition = yes }` stores a typed Reference
to the exact composed Static Definition that generated the Entity. It is
mutually exclusive with `source_field`, packing and omission, and must match
the target Component's reference kind/type. Shared source files do not merge
distinct Definition identities. Native countries and ministers use this link
to expose their loaded profiles without duplicating mutable copies of static
names, pictures or template pools. The headless inspector follows these direct
references; `show static <definition-id>` prints fields and explicit missing
values from the frozen Catalog.

`match_field`/`match_value` optionally select an exact String class. Native
declarations separate country and rebel identities this way. Blank profiles
for ALG/MAD/MOR/TUN/LBY register identities only; their actual profile metadata
remains to be supplied. REB/FLL/RCM share rebel metadata but remain distinct
identities; FLL/RCM historical mechanisms are explicitly deferred.

Root Rulesets may attach Schema-defaulted Components to an explicitly selected
Entity type and source Package without editing a shared Entity table:

```text
initial_entity_components = {
    attach = {
        source_package = sample.geometry
        entity_type = sample.region
        component = sample.values
        schema_version = 1
    }
}
```

Attachments apply only for the selected Root, after static Entity materialization
and before Entity freeze. They reuse normal Entity/Component validation. Missing
Schemas, duplicate attachments, already attached Components, no matching Entities
or required fields without valid defaults reject assembly. This is authoring
composition, not a runtime component-creation command; other Roots using the
same geometry table do not gain these Components implicitly.

## Native state timelines

A binding may instead declare a `state` block. It names `subject_type`,
`identity_component`, `identity_field`, `date_format = ymd_dots`, and exactly
one source-identity extractor: `identity_prefix_bytes`,
`identity_source_field`, or `identity_filename_token = unsigned_integer`.
These are content declarations: the parser has no
country-history filename or field-name switch. The prefix extractor reads
the original physical filename, not the case-normalized virtual catalog path;
its byte length must be between 1 and 64. The source-field extractor reads
one unique scalar root assignment and rejects missing, empty or duplicate
identities. The filename-token extractor reads leading ASCII digits followed
by whitespace, a hyphen or the end of the filename stem. Extractors resolve
against the declared String or Integer Component identity field in the frozen
catalog. Integer identities are parsed numerically, not used as internal Entity
IDs. `identity_case_insensitive = yes` explicitly enables ASCII case folding for
String identity lookup; it is otherwise case-sensitive.

The source document retains every root entry. For a complete syntax tree,
the timeline indexes ordinary root entries in source order;
`year.month.day = { ... }` blocks contribute their child entries with the
parsed date. Duplicate fields, duplicate dates, nested values and
non-assignment entries are not normalized or silently discarded. A
non-assignment entry emits a warning and retains its source span. Empty dated
blocks remain in the source document, but add no timeline entry. A malformed
numeric dotted date fails extraction; the parser validates positive date
components, not a hardcoded calendar. Token-only recovery retains its layout,
source tokens and structural diagnostics but exposes no partial timeline.
The resulting timeline is **syntax**, not an implicit world initializer.
Applying dated entries requires an explicit date, declared field semantics,
subject resolution against the frozen catalog and deterministic precedence.

`SelectNativeStateEntries(timeline, asOf)` is a non-mutating projection for an
explicitly supplied date: it returns undated entries in source order and
dated entries at or before that date in chronological order, preserving
source order within the same date. It does not collapse duplicate fields or
decide how an assignment changes state. `BindNativeStateSubject` separately
resolves the declared subject type and typed identity Component field against
the frozen Runtime Catalog; zero or multiple matching Entity Definitions,
missing contracts and token-only documents are errors. Neither function is
automatically applied during world construction, and no scenario date is
inferred from a filename.

A `state` layout may declare `precedence = baseline_then_chronological` and
repeated `field = { source = count component = sample.values target = count }`
blocks. `StandaloneSessionConfig::nativeStateDate` opts into strict initial
state binding: undated mapped fields are applied in source order, followed by
mapped dated fields through the selected date in chronological order, with
same-date source order retained. Only declared Component fields are written;
unmapped fields remain syntax, not silently inferred game behavior.
The session resolves every state document against the frozen catalog, rejects
token-only documents and ambiguous/missing subjects, then applies all writes
in one atomic world transaction before constructing the runtime. Invalid
dates, type mismatches and rejected writes fail startup with diagnostics.
Initialization starts from the compiled Entity's initial Component values.
Scalars replace previous values; Objects recursively merge, Lists append in
source order, and nested values of different kinds replace the earlier value.
The accumulated field, not just the incoming fragment, must satisfy its
Schema's size and element-kind constraints. A failed binding returns no writes.
`BindNativeStateDocuments` rejects two documents writing the same subject,
Component and field through the selected date, with locations for both writes.
It does not assign a hidden priority based on catalog scan order.

Scalar source assignments may target explicitly named Object members:

```text
field = {
    source = power component = sample.values target = amounts
    member = power member_kind = decimal
}
```

For ordinary assignments, `member` and `member_kind` must occur together.
Supported kinds are `integer`, `decimal`, `boolean`, `string`, and explicitly
bound `reference`; the destination must be an attached Object
field. Each assignment replaces only that member, retaining sibling members and
Schema defaults. Absent members stay absent, not numeric zero. Distinct members
of one Object share one accumulator. Duplicate destinations and mixing whole-field
and member mappings reject. Cross-document conflicts remain field-granular, even
when two documents would write different members of the same Object.

Scalar source identities may initialize Reference fields or explicitly named
Object members with `member_kind = reference`. Identity resolution is declared,
not guessed from the source key:

```text
field = {
    source = location component = sample.location target = place
    reference_kind = entity reference_type = sample.place
    identity_component = sample.identity identity_field = source_id
}
field = {
    source = selected_profile component = sample.profile target = definition
    reference_kind = static_definition reference_type = sample.profile_definition
    reference_prefix = sample.profile.
}
```

Entity references use the existing typed identity index and optional
`case_insensitive = yes`; static references resolve the declared prefix plus
source identity against the selected Catalog. Target kind/type mismatches,
missing targets and ambiguous identities reject the entire initialization.
They store `MechanismReference`, not raw ID strings. Reference bindings are not
recursive object-literal wrappers and do not themselves create new instances.

Dynamic Object keys use explicit state operations:

```text
field = { source = mark component = sample.flags target = values
    operation = set_member member_kind = boolean member_value = yes }
field = { source = clear component = sample.flags target = values
    operation = erase_member }
```

The historical scalar value supplies the key, preserving case. Set uses the
declared typed scalar constant; erase removes the key, not writes false. Repeated
set/erase is idempotent, and all operations share the same chronological
accumulator. Dynamic operations may share one destination but cannot mix with
whole-field or fixed-member assignments there. Source spans remain in the
initialization provenance; cross-file writes to that field still conflict.
Native country/province flags use this path and an explicitly empty initial
container. It does not define variables, route global flags, or run Event Effects.

Optional `provenance_component` and `provenance_field` name an attached Object
field reserved for initialization provenance. They must be declared together
and cannot overlap another mapping. The ordinary world Component stores the
selected date (`as_of`), virtual source `path`, `source_id`, raw content `digest`
and `fields` keyed by source assignment name. Each field records its final
status, mapped destination and, where present, raw source offset/length,
line/column, date and an ordered `assignments` list of contributing spans.
Relation entries also retain the explicit target `identity`. Statuses distinguish
`applied`, `identity`, `missing`, `unbound`, `unresolved`, `catalog_baseline` and
`empty_baseline`. Missing members are not fabricated; defaulted building levels
are visibly catalog-derived rather than claimed as historical assignments.
The provenance destination obeys the same cross-document single-writer rule;
separate documents cannot silently overwrite one shared provenance Object.

This metadata describes **initialization**, not the provenance of subsequent
gameplay mutations. It uses the existing Object save representation, so loading
a save restores its original initialization date and metadata along with state,
even if the host was initially opened with a different date. Catalog/source-lock
identity checks still apply; this does not permit loading saves against changed
content or introduce a new save format.

Relations use the same startup transaction, with explicitly declared endpoint
identity and direction:

```text
relation_baseline = empty
relation = {
    source = owner
    type = sample.owns
    direction = incoming
    operation = set
    entity_type = sample.actor
    identity_component = sample.identity
    identity_field = code
    case_insensitive = yes
}
```

`incoming` anchors the subject at the target endpoint; `outgoing` anchors it at
the source. `set` replaces the anchored relation scope with one endpoint;
`add`/`remove` operate on an edge set. Repeated additions are idempotent. Missing
identities reject by default. Endpoint type mismatches, invalid assignments and disallowed self
relations reject. Declarations are validated even when no source assignment
exists. Multiple documents claiming the same scope or opposite overlapping
orientations reject rather than depend on scan order.

A relation can explicitly opt into `missing_target = report` (default: `error`)
when provenance is declared. An absent identity in an otherwise registered target
type produces a source warning and persisted `unresolved` record, not a fabricated
Entity or edge. A missing `set` target clears an earlier occupant in that scope;
it never preserves a stale appointment. Missing contracts/types, malformed
identities and ambiguous matches remain fatal. Successful entries still commit
together in the same startup transaction.

Mapped relations require `relation_baseline = empty` or `catalog`. `empty`
rebuilds each declared subject scope from empty before applying history;
`catalog` explicitly starts from compiled relation definitions. The binder
emits a deterministic delta against the compiled initial world, with removals
before additions, and returns no commands on binding failure. This is startup
initialization, not a live-world reload API. Unmapped relations remain untouched.

The native country/province layouts declare capital, ownership, control and
core relations using the existing country/map contracts. A host must mount
their history sources, select the necessary entity/relation contracts and
definitions, and supply `nativeStateDate`. The native country layout also writes
the Boolean `government_in_exile` marker. Country histories explicitly initialize
the stockpile members money, energy, metal, rare_materials, crude_oil, fuel,
supplies and manpower. Province histories initialize energy, metal,
rare_materials, crude_oil, manpower and leadership as **province base values**,
not country stockpiles. Absent basic values stay absent. No production,
recruitment, transfer or aggregation formula is implied.

The eleven declared building types have zero Schema defaults. Explicit history
levels replace those defaults unchanged, without construction-cap clipping.
Static minister definitions materialize stable `dillen.person` Entities; ten
declared appointment relations resolve numeric source identities separately
from internal Entity IDs. Missing appointment records use the explicit report
policy; other relation identities remain strict. Parties, ideology behavior and
military-personnel mechanisms remain outside this slice.

Root Rulesets can explicitly declare `initial_world_programs = {
program = { name = sample.init::ready entity_type = sample.actor
instruction_budget = 512 } }`. These selected Context Programs run after dated
state initialization and before the session is published, in declaration order
and stable Entity-ID order. They must have a matching Entity subject, a default
entry without choices or ambient roles, and a positive budget. Missing dates,
invalid declarations or execution failures discard the staged session. The host
does not infer which programs to run from their names or business fields.

The native lifecycle program implements the user-defined startup classification:
at least one owned province **or** an explicit exile marker means active.
Other registered countries keep their identities but remain inactive. Predicate
layouts may declare `subject_guard_component`/`subject_guard_field` to require
a Boolean true before the entire condition tree, including NOT. Predicate
operators can use `guard_component`/`guard_field`; scoped predicates use
`filter_component`/`filter_field` on their reached members. Native Event/Decision
layouts use these generic gates. Explicit effect-only invocation with no Trigger
retains its separately declared exception; it does not silently gain a Trigger.
An empty quantified Scope body means literal true for each member; empty logical
Trigger blocks are still rejected. Future ownership/exile changes must maintain
the lifecycle state through the declared program; automatic maintenance hooks
and a full country-lifecycle mechanism are not implemented here.

The [formal session](../Dillen-Game/assembly/README.md) selects
`dillen.native_world_root` and the `dillen.assembly.commands` extension.
The native history layer explicitly includes layouts for countries, provinces,
units, leaders, wars and diplomacy. Use `--session Dillen-Game/assembly/game.dsession
--date 1936.1.1 --initialize-only` from the repository root with the built
`project-dillen` executable to check preparation without starting play.
The host does not supply game-specific defaults or restore the removed apps layer.

**Historical validation (October 2026).** The following counts and viewer
commands describe that revision, not the current [integration status](../Project-Dillen游戏原生内容接入进度记录表.md).

The unused fixed country snapshot is removed; renderer, geometry and political
Presentation assets are retained. Other historical fields remain ordered source
syntax until their state contracts are declared; this is not full history
execution. A real 1936.1.1 startup reports 34 unresolved appointments referencing
14 missing person identities; the earlier three-identity audit was incomplete.
The native Root explicitly selects the production contracts required by existing
map debug bindings, but no production Spawns: the initialized world contains
zero Mechanism instances. This does not implement production behavior.

On 2026-10-15, Release builds and nine targeted CTests passed, including
`native_world_startup` against the actual native content and byte-identical
save/load/save. The other tests cover the architecture guard, native layouts,
dated timelines, state binding/session, structured components, static definitions
and persistence replay. This is not a full-suite or complete-history acceptance.
The map and headless inspection windows use the same Root and date but run
independent sessions, not a live synchronized world.

The later same-day profile/flag/reference increment was built separately in
`build-world-acceptance` without replacing an already-running inspection app.
Twelve of thirteen concentrated checks passed, including actual startup and
byte-identical save/load/save. The existing `native_semantic_binding_probe`
still fails because its identity-predicate assertion assumes the pre-lifecycle-
guard tree shape. That test and the Event rules were not changed to hide the
failure; the repository is not claimed fully green. The subsequent assembly
increment is described below; it does not establish military simulation rules.

### Selected-file nested assembly

A source binding may declare `assembly` instead of top-level `state`,
`definition` or `interaction`. It reuses the same syntax tree and state field /
relation binder; it is not a second grammar or a game-specific runtime opcode.
See `tests/fixtures/native_assembly/source_layout.dsource` for a complete example.

- `selector_binding` and `selector_field` select a scalar file reference from
  another dated history in the same source layer. Baseline, date and same-date
  ordering choose exactly the last assignment, not a union of files.
- `directory` restricts relative file references to the declared content tree.
  Absolute paths, traversal and ambiguous file identities are rejected.
- Repeated `node` declarations identify recursive child blocks. A synthetic
  root with explicit `root_kind` represents the document, not a combat unit.
  Other fields remain available to the ordinary state binder and provenance.
- `name_prefix` plus an injective encoding of subject identity, canonical file
  identity and child ordinals derives distinct Entity Definition names. Display
  names do not identify instances. Editing/reordering the source is not a promise
  of cross-content-version identity stability.
- `component = { type = ... schema_version = ... }` declares attached Schemas.
  The nested `state` declares the node Entity type, String identity field, value
  and relation bindings, and optional initialization provenance. `kind_field`
  names a separate String field in the identity Component. Neither generated
  identity field may be overwritten by a state field binding.
- `subject_relation` connects the history subject to each selected node;
  `parent_relation` connects a child to its parent. Schemas constrain endpoints.
  No location inheritance, commander inference, or implicit defaults are added.
- All referenced, structurally valid trees are declared before Catalog freeze
  with generic `instantiate_initially = no`. The World builder skips them;
  initialization explicitly creates only the selected tree. The Catalog and
  save identity therefore do not change merely because the startup date changes.
  Normal Entity Definitions retain the default `instantiate_initially = yes`.
- Creation, typed fields, relations and selector provenance commit in the same
  initialization transaction. Failure cannot leave a partly assembled tree.
- `unavailable_source = error` is the default. Explicit `report` requires the
  selector history's provenance Object. A missing or structurally invalid
  selected source then records `status = unresolved`, `assembly_status =
  missing_source/invalid_source` and the canonical file identity, without fake
  nodes. Complete sources record `assembled`, their node count and a typed root
  Reference. This does not relax invalid field types or unresolved strict
  relation targets. Unknown fields remain `unbound`, not successful no-ops.

Native content now declares the ten explicit hierarchy block names and binds
node names, type keys, historical models, reserves, numeric observations and
explicit location/base references. Type keys are retained Strings, not asserted
unit-type Definition references. Unbound root metadata still requires follow-up;
military records and explicit leader references use the record-history increment
below. On 2026-10-15 the user authorized
starting with persisted, explicit gaps for missing/damaged selected OOB files;
the source texts were not repaired or borrowed from the reverse-engineering tree.

The headless `dillen_native_world <Dillen-Game root> <year.month.day>
[commands-file]` entry uses the same native Root without Presentation sources.
It accepts `country <tag>`, `province <id>`, `person <id>` and `commander <id>` to inspect Components
and incoming/outgoing relations. `coverage` summarizes saved initialization
metadata; `coverage missing|unresolved|unbound|no_history|invalid_provenance|all`
lists matching records and source locations. `no_history` means no initialization
document populated the Entity's declared provenance Component, not zero resources.
The existing inspector provides `save <path>` and `load <path>` and generic ID
queries. Coverage reads the current world after loading, not a stale startup
report. Acceptance results are recorded per increment in the engineering debug
memorandum, not inferred from a previously built inspection window.

### Multiple records with individual histories

A native `state` may declare `item_path = .` (root records) or a slash-separated
container path with `*` segments, plus `identity_from_key = yes`. Each named
assigned block becomes a separate timeline whose subject is its key, never the
filename. `timeline_field = history` explicitly flattens that wrapper into the
ordinary baseline/date selection; the word is content-declared, not reserved.
Duplicate dates retain source order. Missing values remain missing, including
records with only future assignments. The same field and relation binder builds
one atomic initialization transaction for all selected records.

When a file also contributes static Definitions with explicit replacement
order, `record_definition_type` and `record_definition_prefix` select the frozen
Definition for each record. Only the record at that Definition's original file,
line and column contributes history. Earlier overwritten records cannot leak
dated state into the winning static profile. The host supplies the same static
registry used for compilation; a missing selected Definition is an error.
Initialization provenance includes `record_identity`, `record_line` and
`record_column`, in addition to the original path/digest and per-field spans.

`mode = document_or_tokens` with explicit `unavailable_structure = report`
permits a malformed source to contribute neither Definitions nor histories.
It is an opt-in whole-file policy: lexical/brace damage and invalid record
containers or entries are reported with source locations; already extracted
records are discarded. It does not ignore unknown static fields, invent missing
targets, or relax type/schema validation. Interactions and assemblies cannot use
this binding policy; assemblies retain their separate selector-gap contract.
Without `report`, malformed state/Definition sources remain strict failures.

Native content uses these declarations for `history/leaders`: explicit
`load_order.txt` controls cross-file precedence, military identities are separate
from minister identities, and `country` comes from the record. Skills, loyalty
and dated ranks are stored as declared; rank zero carries no inferred lifecycle
or appointment eligibility. Repeated traits are retained as static data, not
executed modifiers. OOB `leader` uses a typed Relation; missing identities are
persisted as unresolved source references without synthesizing commanders.

The mapped root block takes its type from the Component Schema. Nested
structures use explicit `object`/`list` wrappers, as in Dillen static values:

```text
subject = ABC
settings = { nested = { object = { enabled = yes } } }
entries = { 1 item = { object = { label = "first" } } "2" }
1936.1.1 = {
    settings = { nested = { object = { level = 2 } } }
    entries = { item = { list = {} } }
}
```

Here `settings` must map to an Object field and `entries` to a List field.
Quoted scalars inside structures remain strings; scalar inference otherwise
uses the shared authoring token classification. List entries retain interleaved
bare-value and `item` assignment order. Empty nested Objects and Lists stay
distinct. Duplicate members within one Object literal, undeclared wrappers,
non-assignment members, excessive nesting and non-finite numbers are rejected.
References require the explicit bindings described above; no identity is inferred
from an arbitrary string or integer. Reference wrappers inside arbitrary nested
Object/List literals remain unsupported. The native country layout declares
selected state fields, not every historical business mechanism.

`Dillen-Game/history/countries/source_layout.dsource` declares the current
country-history binding. All 102 current documents now have complete timelines;
`native_state_timeline_probe --all` lists any future token-only recoveries.

The old compatibility/import code has been removed. The nine structurally
invalid documents remain token-only and are excluded from interaction binding;
their source bytes and diagnostics are retained. Native interaction indexing
does not by itself compile trigger leaves or effects into runtime behavior.
This removal is an architectural cutover, not a claim of gameplay parity.

The generic Semantic Effect Block also accepts `sequence` as an alternative to
the separate `effects` and `blocks` groups. It contains Effect names and nested
`effect_block` entries in source order; mixing `sequence` with either legacy
group is rejected. This matters for native decisions and event choices that
interleave field changes with nested scopes: the ordered form preserves the
order through resolution and runtime transactions. It does not, by itself,
bind native Effect names or targets to Semantic IR.

## Strict native semantic binding

An optional `operator` inside a source `binding` declares a script name and
its generic Semantic IR lowering. No Event/Decision keyword is built into the
kernel. For example:

```text
operator = {
    name = enabled
    role = predicate
    argument_type = boolean
    field_source = component
    component = sample.state
    field = enabled
    compare = source
}
operator = {
    name = visits
    role = effect
    argument_type = integer
    operation = add_mechanism_field
    field = visits
}
```

Scalar arguments are declared as `boolean`, `integer`, `decimal`, or `string`.
`argument_field` opts into a parameter block instead of a scalar. A distinct
`value_field` and its `value_type` declare the second operand. Parameter names
follow the layout's case rule; missing, repeated, bare or undeclared parameters
are errors. Parameter values are not case-folded. `decimal_places` limits the
representable decimal precision without rounding; redundant trailing zeros and
decimal exponents are accepted when they represent a value within that limit.
Leading `+` is accepted for numeric arguments.

`operation = object_member` compares the numeric member named by the String
argument with the declared `value_field`. It lowers to an ordered presence
check followed by a typed `ObjectGet` comparison. A missing key is NoMatch and
is never substituted with zero; absent owner state still propagates Missing.
Alternatively, `member_key` declares a fixed nonempty key and the Integer/Decimal
argument supplies the comparison value. It cannot be combined with `value_field`
and does not add a game-specific lookup operation. This is used by the current
province building-level predicate; a missing building is not a fabricated level.
`set_component_object_member` may take a typed `value_field` instead of fixed
`member_type`/`member_value`. `add_component_object_member` reads that member,
adds the numeric value and writes the new Object through SetComponentField.
An optional, explicitly typed `missing_member_value` supplies a value only for
an absent key. It does not repair a wrong member type, missing owner or missing
Component. Later steps read the staged Object, not the invocation snapshot.

`scope_type` requires the Entity type at the field's evaluation Scope. For
`related_field` this is the reached endpoint, not the starting owner. Scope
operators apply the requirement after their traversal. This lowers to the
shared Scope `required_entity_type` assertion, checked at resolution and at
runtime before filtering; it does not filter a wrong type into an empty result.
Leaf operators may combine it with `scope_role`, but not with a named `target`.
All errors retain the native operation or declaration Source Map.

`role = effect_choice` declares a normalized weighted block. It requires an
explicit `rng_stream` and `weight_type = integer`. Source branch keys are
nonnegative integer weights; duplicate weights retain distinct ordered branches.
Each branch body uses the same strict Effect binder, including nested choices.
No branch with an unknown Effect is accepted, even with zero weight. Empty
lists, all-zero totals, negative/noninteger keys, malformed bodies and unsigned
total overflow are errors. Totals need not equal or be below 100.

The lowering is a generic current-Scope Effect Block with one weight per child
and a stable stream ID, not one predicate per possible random number. Runtime
selects exactly one positive-weight branch using bounded rejection sampling,
avoiding modulo bias. Rejected samples count against the execution budget and
consume draws only with a successful transaction. Stream advancement precedes
the chosen branch in the same staged transaction, so nested/next choices use
fresh counters. Missing streams, exhausted counters and failed branches reject
without advancing authoritative RNG or publishing partial Effects. Existing
RNG save state holds the seed/counter; this does not add Event invocation replay.
No stream or seed is created implicitly by the declaration. The native Event
layout names `dillen.events.effects`; scenario initialization must provide it.

`operation = add_component_field` accepts Integer/Decimal arguments and requires
`component` and `field`. It lowers to the existing typed field read, binary Add
and SetComponentField, using the same optional `target` for reading and writing.
It sees staged writes and uses the existing deterministic arithmetic limits;
there is no new Kernel opcode, guessed initial value, or implicit clamp.

Object fields support a predicate `operation = object_contains` with
`argument_type = string` and no `compare`: it tests key presence, not member
truthiness. Component Effects support `set_component_object_member` with an
explicit `member_type` and scalar `member_value`, or
`erase_component_object_member` without those properties. Both require a
String key argument, `component`, and `field`; they lower to generic Object
expressions followed by the existing SetComponentField. Set replaces only the
selected key, erase tolerates an absent key, and both preserve other members.
Empty keys and non-Object fields are rejected. This does not yet provide
arbitrary structured native operator arguments.

A field predicate with `operation = related_field` declares `relation` and an
explicit `direction = outgoing|incoming`. It traverses that Relation from the
current Scope and tests the declared field on each reached Entity against the
scalar argument. It lowers to the existing Exists/Relation/Compare IR, not a
new Kernel operation or a copied ownership/control field. No matching endpoint
is NoMatch; an unavailable subject or endpoint field is not silently false.
For membership by identity, use fixed `compare = eq`; negation belongs around
the whole predicate. With `compare = source`, comparisons remain existential
field tests, so `!=` means a related endpoint with a different field value,
not absence of an endpoint with the specified value. Unrelated scalar
predicates cannot declare `relation` or `direction`.

Field predicates and Effects may declare `scope_role = <context_role name>`
to evaluate or write through an explicitly declared role. This is mutually
exclusive with a named `target`. Predicates use an Exists Role Scope; Effects
use a Role Effect Block. Cardinality, entity type and missing behavior come
from the role contract, not from the script keyword. For singleton shared
state, declare `exactly_one` and `missing = fault` explicitly.

`compare = source` preserves explicit `!=`, `<`, `<=`, `>`, and `>=` operators.
An assignment `=` means equality unless the predicate explicitly declares
`assignment_compare = eq|ne|lt|le|gt|ge`. For example, `compare = source` with
`assignment_compare = ge` makes `amount = 3` a lower-bound test while
`amount < 3` remains a strict upper-bound test. This optional property is valid
only with `compare = source`; it cannot be used on Object membership predicates
or Effects. A fixed `compare = ge` still requires assignment syntax and does
not accept explicit comparison operators.
Scope declarations use `role = predicate_scope` (with `quantifier = exists`,
`all`, or `count` with bounds) or `role = effect_scope`, plus
`root = current|subject|role`, optional
`role_name`, `relation`, and `direction`. An `effect_filter` declaration turns
its block into a Trigger for the enclosing Effect Scope. `choice_data` on an
interaction layout marks non-Effect fields inside choices; no field name is
implicitly ignored. All other declared predicate/effect/choice entries must
bind or report source-linked errors. Effects and nested Scopes retain source
order in `AlgorithmSemanticEffectBlock::sequence`.

`StandaloneSessionConfig::requireNativeSemanticBinding` opts a session into
strict binding. A missing operator, malformed argument, unsupported contract,
or token-only source then fails startup with `NativeSemanticBindFailed`; a
successful session exposes `BoundNativeInteractions()`. This is intentionally
opt-in while the migrated game sources lack most operator declarations and nine
files cannot provide structured interactions. `BindNativeSourceDocument`
produces Semantic IR; `ResolveNativeInteractionPredicates` resolves the declared
Trigger fields against the frozen Catalog and is also run by strict session
startup. Resolved fields expose `resolvedPredicate`; failed rebinding clears
these executable Queries rather than retaining stale results.
`ResolveNativeInteractionEffects` likewise type-resolves body and choice fields
at strict startup, exposing `resolvedEffect`. Unknown targets, fields, types or
unsupported contextual operations fail loading rather than becoming no-ops.

`ResolveQuerySemanticPredicate` and `EvaluateSemanticPredicate` reuse the same
resolver and evaluator as Algorithms. They require an explicit typed subject,
need no synthetic invoking Mechanism, and return Match, NoMatch, Missing, Empty
or Fault without applying Effects. Budget exhaustion remains an explicit Fault,
not ordinary ineligibility; source spans are retained. Implicit Algorithm-event
and RNG predicates are rejected in this read-only Query contract.

An interaction can declare explicit entity roles independently of any invoking
Mechanism. All four role properties below are required:

```text
interaction = {
    item_path = scene
    identity = field:code
    subject_type = sample.actor
    predicate = gate
    commit_predicate = gate
    choice = option
    choice_identity = field:code
    context_role = {
        name = source
        entity_type = sample.actor
        cardinality = zero_or_one
        missing = missing
    }
}
operator = {
    name = FROM role = predicate_scope
    root = role role_name = source quantifier = exists
}
operator = {
    name = FROM role = effect_scope root = role role_name = source
}
```

`cardinality` is `exactly_one`, `zero_or_one` or `many`; `missing` is `missing`,
`empty` or `fault`. These names are declarations, not engine-reserved ROOT/FROM
behavior. Role names resolve to slots at load time. Callers populate
`SemanticQueryContext::roles` in declaration order with typed references.
An omitted slot or dangling identity follows its missing policy; a present
empty vector is distinct and must meet the declared cardinality. Wrong kinds,
types or cardinalities fault. Sets use the shared stable sorting/deduplication.
The native layout currently declares Entity roles; the generic Semantic IR
also supports Relation, Mechanism Instance and Static Definition roles.

The native Event layout declares `FROM` as the `action_source` role and `THIS`
as the `action_recipient` role, not Current or Subject Scope roots. These
country Entity roles are optional singletons with an explicit Missing policy;
entering nested scopes does not recapture either role. The caller supplies them
independently of the Event subject. No `ROOT` operator is declared or required
by the native Event text. The native `controller` predicate Scope traverses the
province's incoming control Relation, not its ownership Relation, using explicit
Exists semantics. The resolver checks the origin endpoint type for a Relation
hop; a known incompatible Scope type is a source-linked compile error rather
than a runtime empty set. Block role bindings do not automatically implement
scalar Reference operands or undeclared business operators.

`choice_identity = field:<name>` explicitly selects a scalar identity field
inside each choice. Binding rejects absent, empty, structured, repeated or
duplicate identities within an interaction. The declared field is metadata,
not an Effect; no display/localization field is implicitly used as identity.
Identity values are compared exactly. Reordering choices does not rename them.

`ResolveNativeInteractionEffectSequence` composes body fields first, followed
by the explicitly selected choice identity, preserving each field's authored
order. There is no positional or first-choice fallback. This is an authoring
assembly helper; registration below freezes the same sequence under typed IDs.

Each `commit_predicate = <field>` names a distinct declared predicate field.
Repeated declarations explicitly conjoin the selected fields; each must occur
exactly once in the source. The combined guard is re-evaluated against the
current authoritative world before applying the body/choice transaction.
All predicate fields remain independently queryable, including selected ones.
Absent fields are rejected unless the single-field invocation-only exception
below applies; the exception cannot bypass part of a multi-field guard.

`empty_predicate_true = <field>` optionally declares that an explicitly present,
empty root block for that predicate lowers to a true Literal. It does not
accept a missing field, scalar, unknown clause or empty nested AND/OR/NOT.
The Literal retains the source block's span and still receives any declared
subject guard. With no such declaration, empty logical blocks remain rejected
by the shared resolver. The native Event layouts do not enable this policy.
Sources without this declaration may still be indexed or queried, but
`ResolveNativeInteractionTransaction` rejects executable transaction assembly.
For explicitly invoked content only, an interaction layout can declare
`unguarded_invocation_field = is_triggered_only` and
`unguarded_invocation_value = yes`, alongside `commit_predicate = trigger` and
`predicate = trigger`. These names are content declarations, not reserved game
keywords. The marker must be a unique assigned scalar Data field with exactly
the declared value. Only then may an absent selected predicate lower to a true
Literal, whose Source Map points to the marker. A present predicate is never
replaced: malformed, empty, unknown or false conditions remain errors/rejections.
Absent/nonmatching markers do not authorize a triggerless interaction. This
does not enable polling or implement Event/Decision/on_action dispatch.
This helper resolves the selected guard and body/choice sequence as a generic
`AlgorithmSemanticContextTransaction` against one Catalog and subject contract.

`ResolveContextSemanticEffects` and `LowerSemanticContextEffects` reuse the
shared resolver/evaluator without inventing a Mechanism instance. The lowering
input is `SemanticEffectContext`: an explicit authority-world view, Catalog,
budget, tick, subject and roles. It rejects a regressing tick. One call owns
an isolated copy-on-write world, not separate field-only caches. Each Effect
uses the existing `WorldTransactionExecutor`; refreshed Queries then see its
field, Entity, Relation, Mechanism, inbox and RNG changes. Later operands,
Scope filters and conditions see the body writes before the selected option.
Scope iteration fixes its candidates on entry; nested/later Scopes query the
updated working world. Separate calls do not share staged state. The source
world remains unchanged, and any failure returns no commands. Explicit Empty
scopes and NoMatch conditions skip their blocks.

Contextual Semantic IR now supports existing field operations, Entity creation
and destruction, Relation addition/removal, Mechanism spawn/lifecycle/destruction,
scheduled event operations, RNG mutations and capability delivery. Legacy
invocation-bound bytecode remains rejected. Existing Algorithm invocations keep
their execution contract. This does **not** expand the native scalar operator
declaration grammar: its structured arguments and non-field operation bindings
still need authoring support.

`KernelRuntime::ApplySemanticTransaction` checks the compiled transaction's
Catalog fingerprint and tick, re-evaluates its guard against current authority,
then stages and commits the complete command sequence without an intervening
client callback. Predicate evaluation and lowering share one budget. It returns
separate predicate/effect/commit outcomes; stale eligibility, Missing, Empty,
Fault and budget exhaustion cannot authorize writes. Independent Queries stay
read-only. The low-level invocation fixture exercises this submission path.

### Registered context programs

Add `namespace = sample.interactions` to an interaction layout to opt into
executable registration. The qualified name is `namespace::identity`, compared
byte-for-byte without case folding; `::` is reserved within namespace, identity
and choice identity components. The identity must occur exactly once. File paths
are provenance, not identity inputs. Duplicate qualified names across active
documents are rejected with both declaration locations; they never overwrite
one another according to scan order. Different namespaces may reuse local names.

Select definitions explicitly in a root or extension Ruleset:

```text
required_context_programs = { sample.interactions::example }
```

Extensions require the existing policy to permit `context_program` additions.
An unselected definition is not callable and contributes no program/entry symbols
to the frozen Catalog. The normal Package/Source Lock still covers loaded
authoritative files: moving a file preserves its program ID, but can change the
content fingerprint and therefore save compatibility.

Authoring lowers each registered interaction to a generic `ContextProgramDefinition`;
the Kernel has no Event/Decision type or special ROOT/FROM vocabulary. Each entry
contains the shared body followed by that choice's Effects. No-choice definitions
have one unnamed entry; named entries require an explicit selection, even when
only one exists. The compile selection reuses Algorithm Semantic dependency closure
for created entities, spawns, capabilities and static-definition scopes. Schema
versions still come from the existing explicit requirements. Selected definitions
are type-resolved before publishing the Catalog. Source layout spans come from
the final authoring workspace, not discovery-pass Source IDs.

`ContextProgramId` uses `context_program.v1:` plus the exact qualified name.
`ContextEntryId` uses `context_entry.v1:` plus the exact entry name followed by the
parent program ID, through the shared hash register. Both domains have frozen
golden records. Selected IDs enter a tagged
`dillen.ruleset.context_program_selection.v1` extension of the existing fingerprint;
an empty selection preserves the previous fingerprint bytes. Definition text and
layout changes remain covered by the existing content locks. No save codec format
or previous identity golden values change.

`KernelRuntime::ApplyContextProgram` accepts typed program/entry IDs and typed
subject/role arguments. It fetches only frozen Catalog definitions, then uses
the same eligibility recheck, staged-world lowering and atomic transaction path.
Unknown programs, absent required entries and entries belonging to another program
are rejected before mutation. The standalone fixture exercises registration even
when the optional broad native semantic audit is disabled.

`ApplySemanticTransaction` remains a low-level compiled-IR API, not an identity-based
submission boundary. Delayed interaction dispatch and choice/context Save/Replay
remain open; existing WorldCommand persistence does not record the semantic choice
that generated the commands. Independent Predicate fields still use the separate
query API and are not implicitly turned into entry guards.

### Frozen condition queries

All present, declared Predicate fields of a registered interaction now freeze
with that program, even if they are not its `commit_predicate`. Each has a
`ContextPredicateId`, derived from the parent program ID and the exact field
name declared by the layout, in the separate `context_predicate.v1:` domain.
The shared hash register and identity golden probe cover this domain. Source
paths and field order are not identities; case-insensitive source matching
still uses the declaration's spelling for identity. Renaming that declaration
changes its query ID. Duplicate fields cannot silently overwrite a query.

Independent predicates participate in semantic dependency closure and strict
type resolution before Catalog publication. An invalid independent condition
fails compilation, including when broad session auditing is disabled. Symbols
and source spans remain available from the frozen Catalog; queries do not need
the parser's source documents or a separately constructed IR tree.

`KernelRuntime::CheckContextProgram(program, arguments, policy)` evaluates only
the frozen submission precondition; it does not choose an entry or dry-run its
Effects. `QueryContextPredicate(program, predicate, arguments, policy)` evaluates
the selected independent condition. Both are read-only and return the shared
Match/NoMatch/Missing/Empty/Fault result with source diagnostics and budget status.
Unknown programs, absent predicates and predicates from another program Fault;
there is no fallback to the first condition. An explicit invocation exception
can supply a submission precondition without inventing an absent `trigger`
query. The query result is not an authorization token: submission still
revalidates current authority and validates its chosen entry and Effect context.

Snapshot-based callers, including Presentation, may use
`EvaluateContextProgramPrecondition` and `EvaluateContextProgramPredicate` with
the same `SemanticQueryContext` and shared budget. Retained snapshots remain
readable after the world changes. This supplies a frozen runtime query boundary,
not an Event panel, new GUI binding syntax, or semantic invocation replay.
These APIs do not invent absent country, war, army, economy, and scheduling state. Those game
mechanisms and complete operator declarations must exist before the original
corpus can be strictly bound and executed.

The corpus-wide inventory, malformed-source list and ordered closure gates
are in `NATIVE_EVENT_DECISION_AUDIT.md`. Run `native_corpus_inventory --all`
to inspect every observed key/shape pair without assigning speculative
semantics to nested blocks.

### Structured preview and GUI submission

`NativeInteraction::choices` projects each declared choice in source order.
Every choice retains its original Entry and ordered fields, including unknown
Effect blocks. Declared choice data and the explicit identity field are Data;
other choice entries remain Effect syntax, not silently accepted operators.
`identityValid` requires exactly one nonempty scalar identity assignment.
Missing identities do not prevent preview, but cannot authorize execution.
Root `immediate` and `effect` roles are declared in the Event layouts, not
recognized by a game-specific parser switch.

With Presentation enabled, `dillen::interaction_adapter` supplies
`NativeInteractionPanel`. `Open` owns the shared source document and captures
explicit typed subject/role arguments. The caller supplies GUI window, data
prefix, choice list/data source and action names. Root scalar Data appears at
`<prefix>.fields.<key>`; option scalar Data appears at `item.fields.<key>`.
Blocks, duplicates, predicates and unknown effects remain inspectable through
`Interaction()` and their source spans. The GUI registry is a display projection,
not a lossless replacement for that ordered syntax.

The Presentation Package `Dillen-Game/presentation/events` supplies an authored
Event window with localized title/description/option text and a dynamically
bound picture. Images require explicit sprite resource declarations; the
resource set explicitly declares 247 referenced, uniquely matched existing
pictures and a missing-picture placeholder. The 124 remaining referenced keys
have no exact unique match in the artwork directory and are not guessed.
Unknown nonempty picture keys
report unresolved textures rather than falling back to an invented asset.
Localization remains an existing caller-supplied resolver, not a new parser.

`Refresh` permits submission only when the frozen program has the same stable
document identity/digest and interaction span, all choices have unique explicit
registered entry identities, and the frozen eligibility query matches. An
unbound structurally valid Event still displays all of its metadata and choices.
`ResolveWidgets` instantiates ordered list rows, preserves enabled state and
item identity, clips them to the list viewport, and removes the uninstantiated
template from rendering/hit testing. Use `panel.BuildTextCommands(window,
context, listState)` alongside these widgets, with the same list state. It
removes the template text, scrolls option labels with their clickable rows,
preserves row identities, and supplies the viewport clip to glyph rendering.
`BuildGuiTextQuads` supports word wrapping, glyph-boundary splitting of long
words, UTF-8, CRLF/blank lines, line spacing and intersected text-box/ancestor
clips. Single-line captions retain their previous centred baseline.

Mount `Dillen-Game/presentation/fonts` explicitly alongside the Event GUI
Package to provide its declared `Arial14chi` face, and supply the existing
font/localization callbacks. Presentation Packages do not declare dependencies
into the authoritative package graph. Missing fonts are reported, not silently
replaced by an arbitrary system face.

The existing EventRouter and GuiLuaActionBridge carry the clicked row identity
to `Submit`. The adapter rejects wrong actions, non-click phases, foreign
windows/lists, stale rows and changed source; it calls only the frozen
`ApplyContextProgram` boundary, never compiles GUI-supplied effects. Actual
submission rechecks current authority and remains atomic. Success closes this
panel invocation; old/repeated clicks cannot submit it again. View-local row
tokens are unique across panel instances; they are not authoritative content IDs
and cannot be reused to submit another displayed Event. Transaction failures
remain visible in the diagnostic text box without committing partial state.
Refresh is not an
authorization token or a preview of successful Effect execution.

The adapter and GUI Package are optional, outside `dillen::standalone` and all
authoritative module dependencies. This closes the basic Event display/choice
path without adding flag/variable subsystems, speculative state Schemas,
dispatch scheduling, or semantic invocation Save/Replay. The accepted completion
boundary is the generic Event path; undefined gameplay contracts still fail
strict semantic binding with Source Map diagnostics.

## Explicit role arguments and runtime assemblies

Operators may declare `argument_roles = { TOKEN = role_name }` together with
`argument_component` and `argument_identity_field`. Only bare tokens select a
role; quoted tokens remain literal strings. Matching follows the interaction's
case rule. The role identity is read through a typed Field expression while the
original current Scope is preserved. Missing roles retain their declared query
policy and cannot turn an Effect into a successful empty operation.

`argument_field` and `value_field` may use dotted paths such as
`settings.value`. Source text still contains nested blocks; a literal dotted
source key, repeated group, unknown parameter, or absent required leaf is an
error. This does not infer meaning from any parameter's name.

An Effect can instantiate a declared native assembly transactionally:

```text
operator = {
    name = import_tree role = effect argument_type = string
    operation = instantiate_assembly
    assembly_binding = sample.assembly.trees
    prototype = sample.assembly.prototype
    counter_role = allocator
    counter_component = sample.assembly.data
    counter_field = counter
}
```

The literal argument names a file inside the assembly layout's `directory`.
The binding environment must supply the loaded source catalog and Schemas.
Nodes use the selected deferred prototype, declared parent/subject relations,
typed member fields and identity-based reference relations. All nodes are
created before initialization. The explicitly supplied counter is incremented
in the same transaction; it is ordinary persisted state, not a hidden ID source.
Any failure rolls back the entire parent transaction, including allocation.
External identities are resolved once per distinct typed identity before this
graph's allocations, against the current transaction state (including earlier
Effects). Repeated references share the same lexical binding; no extra world
index or cache is maintained. The normal Scope depth and execution budgets apply.

This lowering currently accepts assigned scalar members, static-definition
references and case-exact `set` reference relations. Unknown fields and other
layout operations reject the source; initialization's `missing_target = report`
does not silently permit incomplete runtime graphs. Sources must be complete,
unique and bounded to 4096 nodes / 128 levels. Per-node provenance retains the
source path, digest, record line and field locations. It does not interpret an
unrecognized document as an empty assembly.

### Province-targeted construction content (round eight)

The native content operator `queue_building_at = { province = <source_id>
building = <definition key> }` reuses the existing ordered production List.
Each admitted item stores a typed province Reference and one stable project ID;
the province building Object remains the only authoritative level store.
Admission checks the declared supported building set, ownership, control, land
status and existing plus pending levels against the static maximum. No building
or country branch is added to the Kernel.

The daily content program rechecks the target before spending IC. Loss of
ownership/control or exhausted capacity retains the item and its progress as
`blocked`; restored eligibility resumes investment. Completion increments the
same province field and appends an `installed` ledger entry atomically. Historical
levels above the maximum are not clipped. Unbound legacy queue entries remain
unplaced completion records. Practical discounts, completion experience and
special-building/deployment rules are not claimed by this initial bridge.
