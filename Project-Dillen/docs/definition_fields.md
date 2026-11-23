# Frozen Definition field projection

Implemented and centrally regression-tested, 2026-11-16. The final concentrated run is `build-render/round9-generic-regression-final-3.log`: 84/84 passed. Gameplay/window acceptance is recorded separately in the root game development overview.

```text
definition_fields = {
    target = {
        object_get = {
            object = { field = { source = component component = sample.state name = choices } }
            key = selected
            value_kind = reference
            reference_kind = static_definition
            reference_type = sample.definition
        }
    }
    key = selected_field
    numeric = decimal
}
```

## Contract

- `target` is required: one typed Static Definition reference expression. Named Scope values, typed fields, typed `object_get` and static reference constants use the same path. Untyped references, other reference kinds, unknown target types and collection cardinalities fail resolution.
- `numeric` is optional and defaults to `preserve`; only `preserve` and `decimal` are accepted. The IR expression kind is appended, not inserted among existing kinds.
- Optional `key` is a single String expression, stored in the existing IR `left` child slot. It selects one top-level field using the frozen layout's `fieldSlotsByName` index; no full layout scan or projection of other fields occurs. A present value returns `{ key: projected_value }`; an unassigned optional field or unknown Schema key (including an empty String) returns `{}`. This is not a default value: subsequent `object_get` without a fallback is still Missing. Invalid static key types fail resolution; wrong runtime key types are Fault. A missing key expression value propagates Missing, and dangling/wrong-type targets are not hidden by an unknown key.
- The result is a detached Object of **present frozen values**, keyed by frozen Schema field names. Nested Object/List order and typed references survive; references are not recursively expanded. Schema defaults already materialized by freezing remain visible. Absent fields are omitted, and ordinary `object_get` without an explicitly authored fallback returns Missing. No new zero/default policy is introduced.
- `preserve` copies values without numeric conversion. `decimal` recursively promotes Integer values with `IntegerToInternal` / `InternalToStorage`, checking the Decimal-to-internal round trip for exactness. Existing Decimal values remain unchanged but must be representable within the existing internal fixed-point range and precision (10^4). Boolean, String, Null and Reference are not coerced. No saturation or silent rounding is performed by projection.
- A missing target propagates Missing. Wrong runtime value/reference kind, dangling reference, mismatch between reference type/resolved type/actual Definition type, invalid layout or mode, excessive depth, range or precision failure is Fault. Fault never publishes a partial Object. Effect failure uses the existing transaction rollback path.
- Work is charged for every top-level field slot (including absent fields), every traversed/copied value, and every copied field/key/String byte. Values deeper than 64 edges below the projected root Object are rejected; traversal is depth-bounded and budget-bounded. Allocation grows only after charged work; a large Object, List or String cannot be copied for one instruction. Projection nodes do not use the expression cache to make an additional uncharged deep copy; repeated evaluations pay again. The standalone Query handoff moves the completed value.
- With `key`, the full-slot traversal charge is replaced by one indexed lookup plus the key's byte length and the selected slot/copy costs. A large selected subtree is still fully charged; absent/unknown keys do not traverse unrelated values. Decimal validation/conversion likewise applies only to the selected subtree. Omitting `key` preserves full projection behavior.
- Query expressions, Presentation expression bindings, and Effect operands use the same resolver and evaluator. Projection does not modify the frozen Catalog, world state or Source Map, and introduces no domain identifiers, operator expansion or scheduling behavior.

## Frozen identity

The existing v5 fingerprint is driven by locked source bytes/package digests and Source Map provenance, not a separate serialization of Semantic IR nodes. The `numeric` declaration, target expression and optional key therefore participate through the existing SourceLock contract. The added regression changes only the mode, target, key or key presence with the same source identity and verifies different frozen fingerprints. No global fingerprint version or old-rule identity is changed.

Programmatic C++ IR retains the existing obligation to provide appropriate version/source identity. Editing a hand-built node while deliberately retaining an identical SourceLock is not newly fingerprinted here; this feature does not introduce a second partial IR hashing system.

## Existing regression extended

`tests/semantic_query_scope_probe.cpp` now covers:

- Authoring/default/explicit numeric modes, invalid and duplicate properties, resolution and runtime type checks.
- Frozen Schema defaults, omitted fields, mixed Integer/Decimal nested rows, typed self-reference preservation, dynamic typed target selection and detached copying.
- Missing targets versus missing members, dangling/wrong-kind/wrong-type references, Integer overflow, Decimal range/precision and depth rejection.
- Large Objects, Lists and Strings, repeated budget interruption without partial results, Query/Presentation/Effect parity and late Effect failure discarding preceding writes.
- A Schema padded with 256 absent fields: indexed scalar projection succeeds with budget 64, while unselected large/invalid/deep fields are not traversed. Selecting a large subtree still exceeds a small budget.
- Literal/dynamic/invalid key expressions, missing/unknown/empty key names, key length budgets, duplicate key properties and keyed Query/Effect parity.
- SourceLock fingerprint sensitivity to numeric mode, target and key bytes.

No new probe, test target or fixture package was added. The concentrated regression result is recorded above; actual content and window acceptance, including remaining gameplay gates, is maintained in the root game development overview.
