# Synchronous native Effect reuse from Algorithms

## Authoring API

```text
semantic_program = {
    read_own_writes = yes
    tick = {
        effect_block = {
            scope = { root = entity_type type = dillen.country name = country }
            sequence = {
                apply_effect = {
                    library = game.triggered.inputs
                    operator = refresh_triggered_supply
                    target = country
                    argument = yes
                }
            }
        }
    }
}
```

`apply_effect` is accepted only in Semantic `sequence`. `library`, `operator`,
`target`, and `argument` are mandatory; `value` is present exactly when the
callee declares `value_type`. `target = current` selects the caller's current
subject; otherwise it names a lexical context. Arguments are expressions
evaluated once in the caller before switching to the target. Primitive argument
types must match the callee declaration exactly; missing values and runtime
type faults do not become defaults.

The callee must be one unambiguous native `role = effect` with a Semantic body.
Text-token transformations, argument-role dispatch and implicit library lookup
are not supported. No source-language business operation is added to Kernel.

## Binding and execution

- Algorithms without calls retain their immediate parse path. Algorithms with
  calls own a deferred syntax tree, including token text and original spans;
  no caller source-buffer lifetime dependency is retained.
- `AuthoringSession::Declare` resolves all active `.dsource` libraries and
  `operators_from` first, independent of file order. It invokes
  `BindAlgorithmNativeEffects` before registering/freezing Algorithms. The
  resolved library list belongs to that session and is reused for native
  interaction binding, not stored in a global registry.
- The same binder used by native effects compiles each body into a shared typed
  template. Calls retain template references, arguments and target contexts,
  rather than cloning the body. Argument capture, isolated local slots, cycle
  rejection, syntax/depth/call budgets and exact callee checks are shared. Imported body
  spans remain in their declaration files; generated call wrappers retain the
  `.dalgorithm` call spans.
- Synchronous callers must explicitly declare `read_own_writes = yes`.
  Template operations run through Semantic IR in the caller's one transaction
  and instruction budget. They do not dispatch another command, create a
  separate commit, reset the budget, schedule an event, or bypass rollback.
- Missing libraries/operators, invalid contracts, cycles, and stage mismatches
  reject authoring. Invalid target contexts/types are rejected by normal IR
  resolution. There is no fallback to copied or unbound native behavior.

## Regression handoff

Existing `semantic_authoring_probe` now covers Declare-before-freeze binding,
reversed file order, `operators_from`, ownership after releasing caller text,
callee local isolation, source spans, undefined calls, argument/value contracts,
cycles and the explicit read-own-writes requirement.

Existing `native_event_session_probe` runs its same synchronous-effect
transaction/reload checks through an authored Algorithm stage as well as the
native interaction path. This exercises repeated calls, argument capture,
same-transaction newly created targets, rollback after prior writes, shared
budget exhaustion, runtime missing/type failures and saved continuation equality.
It resolves the authored stage block into the existing context transaction;
the real daily Algorithm still needs the parent's integrated catalog/window run.

The 2026-11-21 focused batch passes these checks. The full probe batch is 88/94;
the six outstanding fixture/resource failures and the real startup measurements
are recorded in `round12-13/SHARED_TEMPLATE_PERFORMANCE_20261121.md`. This is not
a claim that all gameplay or full-world startup has passed.
