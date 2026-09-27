# Native source layouts

The standalone session reads active `*.dsource` files before it builds its
normal file catalog. A layout uses the same structured-text lexer and parser
as authoring documents and GUI documents:

```text
source_layout = {
    binding = {
        name = game.events
        pattern = events/**/*.txt
        content_type = game.event_text
        mode = document_or_tokens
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

An optional `interaction` block declares how authored interaction documents
are indexed. `item_path` follows assignment blocks from the document root;
`*` matches any key at one level. `identity` is either `key` or
`field:<name>`. Repeated `predicate`, `effect`, and `choice` declarations
classify fields without changing their source order, syntax, or spans;
unlisted fields remain data. A binding may declare several interaction paths
(the event source currently declares both country and province events).
These are native content declarations, not a compatibility translation.
Optional `logical_all`, `logical_any`, and `logical_not` name the script's
composable operators. A predicate field is an implicit conjunction; declared
logical blocks become source-linked AND/OR/NOT nodes. Unrecognized clauses
remain atomic syntax for later game-mechanism binding rather than being
guessed or silently evaluated.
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

Layouts are discovered through the same source-layer overlay rules as other
files. Discovery reads only `*.dsource` files, even when a layer's ordinary
include patterns select a narrower payload. The final catalog also includes
the active layout files, so their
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
switch; ten malformed files require token-level recovery. Interaction
extraction is **not** trigger/effect compilation or runtime registration.
The wrapperless decision in `SF_ITA.txt` is selected by the generic
`require_role` rule; comment-only and empty event files remain valid sources
with no interactions.
The old compatibility/import code has been removed. The ten structurally
invalid documents remain token-only and are excluded from interaction binding;
their source bytes and diagnostics are retained. Native interaction indexing
does not yet compile trigger leaves or effects into runtime behavior, so this
removal is an architectural cutover, not a claim of gameplay parity.
