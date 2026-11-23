# Native synchronous Effect composition

Status: the 2026-11-21 implementation uses shared typed templates instead of body expansion. Native and Algorithm composition pass the current focused regression batch; full acceptance and remaining world-startup failures are recorded in the root game development overview.

## API

An operator's native Semantic `body.sequence` can contain:

```text
apply_effect = {
    library = game.attributes
    operator = refresh
    target = newborn
    argument = { field = { source = component component = example.state name = revision context = caller } }
    value = "explicit secondary argument"
}
```

`library` is an exact source binding name; `operator` is an exact, unambiguous
`role = effect` declaration with a Semantic `body`. `target` is required:
`current` or a visible named Scope, including an earlier `instantiate_graph`
binding. `argument` is required. `value` is required exactly when the callee
declares `value_type`. The callee's native text `argument_field`/`value_field`
selectors do not change these two API property names.

This is authoring-only composition, not `call_context`, a scheduled invocation,
a new context-program entry, or an extra transaction. It is also available in
a declarative `.dalgorithm` Semantic `sequence` with `read_own_writes = yes`.
Algorithms retain the source syntax until the declaration pass has resolved
the loaded operator libraries, then reuse the same immutable templates. No
global library registry or runtime game-specific dispatch is introduced.
Trigger bodies, flat native operations and unordered `effects` lists do not
accept it. Use `sequence` to state execution order explicitly.

## Capture and execution

1. Resolve the caller's lexical contexts and explicit target.
2. Evaluate argument expressions **once at entry**, after earlier Effects in
   the same transaction. A local parameter array captures the values without
   writing world state or constructing a synthetic Object/List Scope.
3. Check the captured values against the callee's exact scalar argument types.
4. Enter an isolated local frame at the explicit target and execute the shared
   resolved callee body with the same transaction and execution budget.

Each `$argument`/`$value` expression reads the captured value. A callee changing
the field originally read by an argument does not change subsequent parameter
reads. Nested calls capture independently. No implicit Integer/Decimal coercion
is introduced: statically known mismatches are resolution errors; dynamically
read values are checked again at execution and fault on a type mismatch.
Missing arguments are not replaced with zero/empty values. Parameters used as
`call_context` identities must be nonempty compile-time String constants;
only those parameters specialize the resolved template, preserving early
unknown-program rejection. Other argument values do not create body copies.

The call target and each argument require exactly one value. Callee Scope,
Trigger, `require_trigger`, and match-count policies remain intact; a conditional
callee can still intentionally skip its body. Unknown fields, roles, malformed
Triggers and undeclared named targets go through normal strict parsing and
resolution. Runtime failure shares the parent's rollback and execution budget.

## Hygiene and provenance

Each call gets separate local slots for callee Scope names, graph bindings,
instantiated targets and sampled values. Explicitly captured caller contexts
remain available without leaking callee locals into subsequent calls. Parameters
are represented only at expression positions, not in field names, component
names or arbitrary metadata strings. Literal structured constants are not
recursively rewritten.

Context-bearing operands, including `cancel_events.target`, resolve to those local
slots. `call_context.roles` is different: the existing resolver reads its
values as declared source roles, `@subject`, `@subject_if_type_matches`, or
`@target`, not as named Scope bindings. Role keys and values remain unchanged,
even when they spell a local context name or an expression form. An undeclared
source role remains a resolver error; no named-Scope role capability is added.

The call stub retains the call-site span. The nested
callee body and Effects retain their declaration spans; argument expressions
retain their original spans. Nested resolution/execution errors add a call-site note.

## Library lifetime

`NativeOperatorDeclaration::effectLibraries` holds a shared immutable snapshot
of available binding/operator declarations. Snapshot entries do not point back
to the snapshot, avoiding ownership cycles. `operators_from` imports and copied
`document->SharedOperators()` retain this ownership. Re-registering an ad-hoc debug
binding merges the retained library snapshot with the newly supplied bindings.
It does not depend on a discarded global registry or an apps-side special case.

## Deliberate limits

- No overloaded operator selection, flat-operation synthesis, token-pattern
  matching, argument-case conversion, or role-token argument dispatch in this API.
- Recursive call cycles are rejected, including indirect cross-library calls.
- Maximum active template stack: 32 operators; maximum transitive calls: 1024
  per body. Cache hits do not bypass cycle or call-depth checks.
- Syntax traversal depth: 192; template preparation work: 1,048,576 node
  visits/allocations. Source-token collection and syntax cloning remain bounded,
  but callee bodies are no longer cloned at every call. Runtime call frames,
  argument evaluation and body execution consume the caller's existing budget.
- This capability does not complete any military deployment or gameplay rule.

## Parent acceptance

The concentrated run covers the existing targets below; no new probe target was added:

- `native_semantic_binding_probe`: named/new graph targets, isolated local graph
  names across repeated calls, graph-from/neighbor references, preserved role
  mappings, local cancellation targets, non-expression literal preservation, shared-table re-registration,
  absent/ambiguous contracts, typed arguments, optional value and depth rejection.
- `native_event_session_probe`: caller writes before capture; callee mutates the
  argument source then reads the captured value twice; repeated calls; newly
  instantiated target; transaction rollback after a late failure; missing/type
  faults; budget rejection; deterministic save/reload and replay; no scheduled call.

The original authoring-only expansion has been replaced by generic IR template
references and parameter reads. There is no game-specific Kernel dispatch.
Game declarations that call it still require their own gameplay acceptance.
