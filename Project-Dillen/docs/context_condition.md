# Frozen Context condition expressions

Status (2026-11-18): centralized regression passed 84/84 tests in 26.06 seconds (`Project-Dillen/build-render/round9-final-regression-13.log`), following a successful Release build (`round9-final-build-15.log`). This includes namespace selection, dependency closure, deterministic fingerprints, condition diagnostics, and opt-in empty predicates retaining subject guards and rejecting unknown nonempty conditions. Full native Catalog validation also passed (`round9-final-catalog-27.log`), matching all 112 imported Triggered definitions to frozen programs. The 1933 research window passed; the 1936 full integration run still fails its troop-split instruction budget. These results do not establish completion of round 9.

## Integration handoff

### Explicit namespace freeze (generic regressions passed)

Root rulesets may declare `required_context_namespaces = { dillen.triggered }`.
The generic selector uses exact namespace identity before `::`, never a prefix wildcard or a gameplay list.
It selects every matching program in the frozen ContextProgram registry and applies the ordinary dependency closure and semantic resolver.
Empty/invalid namespace names, repeated namespace declarations, and a namespace with no declared programs are errors.
Explicit program IDs may overlap a namespace selection; the selected set contains each program once. Duplicate program declarations remain registration errors.
The selector is root-only; extensions cannot bypass their existing contract policy through a namespace selector.
The authored selector, resolved program set, and existing SourceLock contribute to the compiled fingerprint. The native world root now explicitly selects `dillen.triggered`; the generic compiler does not know that gameplay namespace.
Implementation is now in the root parser, Ruleset validation/fingerprint, ContextProgramRegistry read-only enumeration, and RuntimeCompiler selection expansion before ordinary dependency closure.
Existing `context_program_probe` covers exact selection, prefix exclusion, explicit-ID overlap, registry-order independence, membership fingerprint changes, missing/invalid/repeated namespaces, unfrozen registries, unresolved selected programs, root composition, and changed SourceLock entries.
Existing `authoring_diagnostic_contract_probe` covers the three new parser codes, empty declarations, reserved separators, root-only rejection on extensions, and retention of a valid parsed selector.
The SourceLock format is unchanged: the pipeline already locks authored source bytes; the new compiler additionally fingerprints the resolved selected IDs. Central acceptance evidence is recorded above; frozen definitions alone do not prove successful runtime evaluation against real-world state.

- Public syntax below is unchanged. `ContextCondition` is appended to the existing expression-kind enum; it is a Boolean expression, not an Effect, scheduled call, or gameplay opcode.
- Frozen programs now retain their complete subject/role signature independently of executable entries. The runtime uses existing stable program/predicate IDs and the same Catalog; there is no runtime parsing or fallback lookup.
- Calls reuse the caller's instruction budget and staged world overlay, with independent Scope frames, no implicit roles, no invocation/RNG inheritance, and a nested-call limit of 32. A named predicate does not silently substitute the composed precondition.
- `SemanticExpressionResult` now exposes `sourceSpan`, matching existing predicate diagnostics. Invalid call contracts report the call expression; failures inside a callee preserve its predicate span and include the canonical program name.
- No save-file format or new IR serializer is introduced: programs are rebuilt from locked source as before. The authoritative SourceMap/SourceLock hashes raw source bytes, including namespace, identity expression, subject, named predicate, roles and missing/empty whitelist declarations. Native layout/operator copy and re-registration retain the new syntax and whitelist by value.
- Existing `native_semantic_binding_probe` source covers strict defaults, explicit empty blocks, existing false predicates, subject guards, malformed/duplicate white lists, cloned operator re-registration, argument capture and role-expression hygiene. Literal role maps in `call_context` remain untouched.
- Existing `semantic_query_scope_probe` source covers dynamic String identity, composed/named conditions, explicit role references/lists, missing values, invalid program/name/type/cardinality/reference, recursion/budget faults, nested same-transaction reads, caller Scope preservation, rollback/no partial Effects, read-only world revision, copied IR and source fingerprints.
- Parent owns centralized compilation, execution and full-world acceptance. No manifest, rule set, app or reverse-engineering file was changed by this task. During parent-run regression triage, the parent additionally authorized correcting 12 existing complex Scope clauses in `units/native/operations.dsource` and `officers.dsource`: `filters` (comparison-only) becomes the already-supported `where` (composable predicate). No condition is removed and no parser restriction is relaxed.

### Centralized regression follow-up

Historical progression: the first parent integration selection was 77/84, the second 80/84, and the third 84/84 (25.65 seconds). The third result supersedes the earlier regression counts for that selected suite only. Source fixes supplied without locally rerunning tests:

- The dynamic-identity test now uses existing `object_get.value_kind`, not the nonexistent `kind` property.
- The three new authoring diagnostic codes are registered in the frozen diagnostic contract and each has a malformed-source behavior case.
- The native source-layout regression loads the actual `officers.dsource` and `operations.dsource` dependencies instead of discarding `game.events` imports, and prints registration failures rather than returning silently.
- The operations/officers Scope syntax correction and the former guard-only empty block now pass the selected centralized regressions. The officer requirement increment and source record append are inside the mandatory nonnegative-officers guard; no empty/no-op Effect or weakened check was introduced.

Actual-world gate remains separate: the parent reports `round9-final-catalog-7.log` first stops at the unclosed GBK `common/triggered_modifiers.txt`, awaiting the user's saved content correction. The remaining new declarations still require complete native loading/type resolution and actual-world execution; a clean selected regression suite is not evidence those paths passed. Do not bypass this source failure or introduce actor/gameplay branches in Kernel to manufacture a green world run.

## Content interface

```text
context_condition = {
    namespace = dillen.triggered
    identity = { field = { source = static_definition name = source_key context = modifier } }
    subject = { scope_value = country }
    predicate = trigger
    roles = {
        world = { scope_value = world }
    }
}
```

This is a Boolean Semantic IR expression shared by Algorithm, Effect and Query.
`namespace` is a fixed explicit namespace. `identity` is one String expression;
the lookup key is `namespace::identity`. `subject` is one typed Entity reference.
Omit `predicate` to evaluate the program's composed commit precondition; provide
a fixed nonempty predicate name to evaluate that independently named condition.
No event Effect, selection, scheduling or command is executed by this expression.

`roles` is optional. Each explicitly named role evaluates to a typed Entity
reference or a List of typed Entity references. Roles, invocation state and named
Scopes are never implicitly inherited. A role's declared type/cardinality and
missing policy remain authoritative. Unknown role names, wrong references,
absent programs, subject mismatches and absent condition names produce Fault,
not false. An actual false condition produces false; the callee's Missing/Empty
outcome is preserved rather than becoming a successful condition.

Evaluation shares the caller's remaining instruction budget and current staged
transaction view. Caller Scope frames are isolated from callee frames. Nested
condition calls have a bounded depth of 32; cycles fail through that same bound.
Failures participate in the existing transaction rollback. No fresh world,
budget, RNG stream or parser is created for a condition call.

## Missing native fields

```text
interaction = {
    predicate = potential
    predicate = trigger
    commit_predicate = potential
    commit_predicate = trigger
    missing_predicate_true = potential
    missing_predicate_true = trigger
    empty_predicate_true = potential
    empty_predicate_true = trigger
}
```

`missing_predicate_true` is an explicit, duplicate-free whitelist of declared
predicate fields. It synthesizes true only when that entire field is absent.
Existing blocks, operators and values still undergo normal strict parsing and
binding. `empty_predicate_true` remains a separate policy for a present empty
block; neither declaration implies the other. Synthesized predicates preserve
the interaction's subject guard and declaration/interaction source attribution.
There is no global potential/trigger special case.

The native Triggered Modifier layout explicitly opts into both policies. Its
present empty potential/trigger blocks add no restriction, but still retain
the active-subject guard. Other layouts do not inherit this opt-in, and an
unknown operator in a nonempty block remains an error.

The authoring sources and these declarations remain covered by the existing
SourceLock/package fingerprint contract. No runtime expression is added to save
files; frozen programs are rebuilt from matching locked content on reload.
