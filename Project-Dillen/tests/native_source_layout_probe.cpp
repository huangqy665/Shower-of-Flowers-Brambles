#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "file_catalog.hpp"
#include "native_source_layout.hpp"

namespace {

namespace fs = std::filesystem;
using namespace dillen::parser;

static_assert(std::is_same_v<decltype(std::declval<NativeSourceDocument&>().Operators()),
    const NativeOperatorTable&>);
static_assert(std::is_same_v<NativeOperatorTableRef::element_type, const NativeOperatorTable>);

void PrintDiagnostics(
    const DiagnosticBag& diagnostics,
    const ParseWorkspace& workspace
)
{
    for (const Diagnostic& diagnostic : diagnostics.All())
    {
        std::string path;
        for (const ParsedFile& file : workspace.files)
        {
            if (file.source->Id() == diagnostic.span.begin.source)
            {
                path = file.catalog.virtualPath;
                break;
            }
        }
        std::cerr << FormatDiagnostic(diagnostic, path) << '\n';
    }
}

bool AddGameLayers(FileCatalog& catalog)
{
    const fs::path game = "Dillen-Game";
    return catalog.AddLayer({
        1, "events", game / "events", 0, {}, "events", {}
    }) && catalog.AddLayer({
        2, "decisions", game / "decisions", 0, {}, "decisions", {}
    }) && catalog.AddLayer({
        3, "flags", "Project-Dillen/tests/fixtures/native_flag_interactions", 0, {}, "", {}
    }) && catalog.AddLayer({
        4, "interactions", game / "assembly" / "interactions", 0, {}, "",
        {"event_layouts.dsource", "decision_layouts.dsource"}
    });
}

bool CheckInvalidDatePolicy()
{
    for (const bool report : {false, true})
    {
        TemplateRegistry templates;
        ParserRegistry parsers;
        DiagnosticBag diagnostics;
        NativeSourceBinding binding;
        binding.name = "sample.date_policy";
        binding.pattern = "sample.txt";
        binding.contentType = "sample.history";
        binding.state = NativeStateLayout{};
        binding.state->subjectEntityType = "sample.actor";
        binding.state->baselineThenChronological = true;
        binding.state->identityComponent = "sample.identity";
        binding.state->identityField = "key";
        binding.state->identityPrefixBytes = 6;
        binding.state->reportInvalidDates = report;
        if (!RegisterNativeSourceBindings({binding}, templates, parsers, diagnostics)) return false;
        const auto source = std::make_shared<const SourceBuffer>(903, "sample.txt", "sample.txt",
            "value = 1\n1935.2 = { value = 99 }\n1935.2.1 = { value = 2 }\n1937.1.1 = { value = 3 }");
        ParseArtifact artifact;
        const bool success = parsers.All().front().parseSource(source, diagnostics, artifact);
        if (!report)
        {
            if (success || !diagnostics.HasErrors()) return false;
            continue;
        }
        const auto* parsed = artifact.As<std::shared_ptr<NativeSourceDocument>>();
        if (!success || diagnostics.HasErrors() || !parsed || !(*parsed)->state) return false;
        const auto& timeline = *(*parsed)->state;
        const auto selected = SelectNativeStateEntries(timeline, NativeStateDate{1936, 1, 1});
        if (!selected || selected->undated.size() != 1 || selected->dated.size() != 1
            || selected->dated.front()->entry->value->scalar.text != "2") return false;
        const auto invalid = std::find_if(timeline.entries.begin(), timeline.entries.end(), [](const auto& entry) { return entry.invalidDate; });
        if (invalid == timeline.entries.end() || invalid->entry->span.begin.line != 2
            || invalid->entry->span.begin.source != 903) return false;
    }
    return true;
}

bool CheckDeclaredEncoding()
{
    const auto parse = [](const std::string& bytes, const std::string& encoding,
                          std::shared_ptr<NativeSourceDocument>& document, DiagnosticBag& diagnostics)
    {
        TemplateRegistry templates;
        ParserRegistry parsers;
        NativeSourceBinding binding;
        binding.name = "test.encoded";
        binding.pattern = "sample.txt";
        binding.contentType = "test.encoded.document";
        binding.textEncoding = encoding;
        if (!RegisterNativeSourceBindings({binding}, templates, parsers, diagnostics)) return false;
        templates.Freeze();
        parsers.Freeze();
        const auto match = templates.Match("sample.txt");
        if (!match) return false;
        const auto* descriptor = parsers.Find(match->parser);
        ParseArtifact artifact;
        const auto source = std::make_shared<const SourceBuffer>(902, "sample.txt", "sample.txt", bytes);
        if (!descriptor || !descriptor->parseSource(source, diagnostics, artifact)) return false;
        const auto* parsed = artifact.As<std::shared_ptr<NativeSourceDocument>>();
        if (!parsed) return false;
        document = *parsed;
        return true;
    };
    DiagnosticBag diagnostics;
    std::shared_ptr<NativeSourceDocument> document;
    if (!parse("item = yes\r\n", "UTF-8", document, diagnostics)
        || !document || document->source->Bytes() != "item = yes\r\n") return false;
    DiagnosticBag invalid;
    std::string broken = "item = \"";
    broken.append("\xc0\x80", 2);
    broken += "\"";
    if (parse(broken, "UTF-8", document, invalid) || !invalid.HasErrors()) return false;
#ifdef _WIN32
    std::string original = "item = { label = \"";
    original.append("\x81\x5c", 2);
    original += "\" number = 2 }\rsecond = 3";
    DiagnosticBag encoded;
    if (!parse(original, "GBK", document, encoded) || !document->structured
        || document->source->Bytes() != original) return false;
    const auto& item = document->syntax.root.entries.front();
    const auto& number = item.value->entries.back();
    const auto& second = document->syntax.root.entries.back();
    return number.span.begin.offset == original.find("number")
        && number.span.begin.column == original.find("number") + 1
        && second.span.begin.line == 2 && second.span.begin.column == 1
        && number.span.begin.source == 902;
#else
    return true;
#endif
}

std::size_t CountRole(
    const NativeInteraction& interaction,
    NativeInteractionFieldRole role
)
{
    std::size_t count = 0;
    for (const NativeInteractionField& field : interaction.fields)
    {
        count += field.role == role;
    }
    return count;
}

bool HasPredicateKind(
    const NativePredicate& predicate,
    NativePredicateKind kind
)
{
    if (predicate.kind == kind)
    {
        return true;
    }
    for (const NativePredicate& child : predicate.children)
    {
        if (HasPredicateKind(child, kind))
        {
            return true;
        }
    }
    return false;
}

bool TestPatternAliases()
{
    TemplateRegistry templates;
    ParserRegistry parsers;
    if (!RegisterSourceLayoutFrontend(templates, parsers)) return false;
    const auto* frontend = parsers.Find(kSourceLayoutParser);
    const auto parse = [&](const std::string& aliases, bool expected) {
        const auto source = std::make_shared<const SourceBuffer>(508, "sample/alias.dsource", "sample/alias.dsource",
            "source_layout = { binding = { name = sample.alias pattern = sample.txt "
            "content_type = sample.alias " + aliases + " } }");
        DiagnosticBag diagnostics;
        ParseArtifact artifact;
        const bool success = frontend->parseSource(source, diagnostics, artifact);
        if (success != expected || diagnostics.HasErrors() == expected) return false;
        if (!expected) return !diagnostics.All().empty()
            && diagnostics.All().front().span.begin.source == 508;
        const auto* bindings = artifact.As<std::vector<NativeSourceBinding>>();
        TemplateRegistry registeredTemplates;
        ParserRegistry registeredParsers;
        if (!bindings || bindings->front().patternAliases.size() != 2
            || !RegisterNativeSourceBindings(*bindings, registeredTemplates,
                registeredParsers, diagnostics)) return false;
        const auto root = registeredTemplates.Match("sample.txt");
        const auto mounted = registeredTemplates.Match("events/sample.txt");
        const auto another = registeredTemplates.Match("scripts/sample.txt");
        return root && mounted && another && root->parser == mounted->parser
            && root->parser == another->parser
            && root->fileTemplate != mounted->fileTemplate
            && !registeredTemplates.Match("decisions/sample.txt");
    };
    return frontend
        && parse("pattern_alias = events/sample.txt pattern_alias = scripts/sample.txt", true)
        && parse("pattern_alias = sample.txt", false)
        && parse("pattern_alias = events/sample.txt pattern_alias = EVENTS/sample.txt", false)
        && parse("pattern_alias = \"\"", false)
        && parse("pattern_alias = /sample.txt", false)
        && parse("pattern_alias = ../sample.txt", false)
        && parse("pattern_alias = { sample.txt }", false)
        && parse("pattern_alias != events/sample.txt", false);
}

bool TestIndexedChoices()
{
    TemplateRegistry templates;
    ParserRegistry parsers;
    NativeSourceBinding binding;
    binding.name = "sample.indexed";
    binding.pattern = "sample.txt";
    binding.contentType = "sample.indexed";
    auto& layout = binding.interactions.emplace_back();
    layout.itemPath = {"scene"};
    layout.identityField = "id";
    layout.choiceFields = {"option"};
    layout.choiceIdentityField = "code|$index";
    layout.caseInsensitive = true;
    DiagnosticBag diagnostics;
    if (!RegisterNativeSourceBindings({binding}, templates, parsers, diagnostics)) return false;
    const auto source = std::make_shared<const SourceBuffer>(508, "sample.txt", "sample.txt",
        R"(scene = { id = first option = { CODE = "explicit" } option = { amount = 5 }
            option = { code = "" } option = { code = first code = second } option = { code = { nested = yes } } })");
    ParseArtifact artifact;
    if (!parsers.All().front().parseSource(source, diagnostics, artifact)) return false;
    const auto* document = artifact.As<std::shared_ptr<NativeSourceDocument>>();
    if (!document || !*document || (*document)->interactions.size() != 1) return false;
    const auto& choices = (*document)->interactions.front().choices;
    return choices.size() == 5 && choices[0].identityValid && choices[0].identity == "explicit"
        && choices[0].fields.size() == 1 && choices[0].fields.front().role == NativeInteractionFieldRole::Data
        && choices[1].identityValid && choices[1].identity == "$index:1"
        && !choices[2].identityValid && !choices[3].identityValid && !choices[4].identityValid;
}

bool TestInteractionIdentityLayout()
{
    TemplateRegistry templates;
    ParserRegistry parsers;
    if (!RegisterSourceLayoutFrontend(templates, parsers)) return false;
    const auto* frontend = parsers.Find(kSourceLayoutParser);
    const auto parse = [&](const std::string& properties, bool expected) {
        const auto source = std::make_shared<const SourceBuffer>(507, "sample/identity.dsource", "sample/identity.dsource",
            "source_layout = { binding = { name = sample.identity pattern = sample/**/*.txt "
            "content_type = sample.identity interaction = { item_path = scene identity = key "
            "predicate = gate choice = option " + properties + " } } }");
        DiagnosticBag diagnostics;
        ParseArtifact artifact;
        const bool success = frontend->parseSource(source, diagnostics, artifact);
        if (success != expected || diagnostics.HasErrors() == expected) return false;
        if (!expected) return !diagnostics.All().empty()
            && diagnostics.All().front().span.begin.source == 507;
        const auto* layouts = artifact.As<std::vector<NativeSourceBinding>>();
        return layouts && layouts->front().interactions.front().choiceIdentityField == "code"
            && layouts->front().interactions.front().commitPredicateFields == std::vector<std::string>{"gate"};
    };
    return frontend && parse("choice_identity = field:code commit_predicate = gate", true)
        && parse("choice_identity = field:code commit_predicate = gate select_identity = first select_identity = second", true)
        && parse("select_identity = first select_identity = first", false)
        && parse("namespace = sample.test choice_identity = field:code commit_predicate = gate", true)
        && parse("choice_identity = field:code commit_predicate = gate unguarded_invocation_field = direct unguarded_invocation_value = yes", true)
        && parse("commit_predicate = gate unguarded_invocation_field = direct", false)
        && parse("unguarded_invocation_field = direct unguarded_invocation_value = yes", false)
        && parse("commit_predicate = gate unguarded_invocation_field = gate unguarded_invocation_value = yes", false)
        && parse("commit_predicate = gate unguarded_invocation_field = direct unguarded_invocation_field = other unguarded_invocation_value = yes", false)
        && parse("namespace = \"\"", false)
        && parse("namespace = sample::test", false)
        && parse("namespace = first namespace = second", false)
        && parse("choice_identity = field:", false)
        && parse("choice_identity = \"field:|$index\"", false)
        && parse("choice_identity = key", false)
        && parse("choice_identity = field:code choice_identity = field:other", false)
        && parse("commit_predicate = unknown", false)
        && parse("commit_predicate = gate commit_predicate = gate", false);
}

bool TestContextRoleLayout()
{
    TemplateRegistry templates;
    ParserRegistry parsers;
    if (!RegisterSourceLayoutFrontend(templates, parsers)) return false;
    const auto* frontend = parsers.Find(kSourceLayoutParser);
    const std::string validRole =
        "context_role = { name = origin entity_type = sample.actor "
        "cardinality = zero_or_one missing = fault }";
    const auto parse = [&](const std::string& roles, bool expected)
    {
        const auto source = std::make_shared<const SourceBuffer>(506, "sample/roles.dsource", "sample/roles.dsource",
            "source_layout = { binding = { name = sample.roles "
            "pattern = sample/**/*.txt content_type = sample.roles "
            "interaction = { item_path = scene identity = key "
            "subject_type = sample.actor " + roles + " } } }");
        DiagnosticBag diagnostics;
        ParseArtifact artifact;
        const bool success = frontend->parseSource(source, diagnostics, artifact);
        if (success != expected || diagnostics.HasErrors() == expected) return false;
        if (!expected)
            return !diagnostics.All().empty()
                && diagnostics.All().front().span.begin.source == 506;
        const auto* bindings = artifact.As<std::vector<NativeSourceBinding>>();
        return bindings && bindings->size() == 1
            && bindings->front().interactions.front().contextRoles.size() == 1
            && bindings->front().interactions.front().contextRoles.front().name == "origin";
    };
    return frontend && parse(validRole, true)
        && parse(validRole + validRole, false)
        && parse("context_role = scalar", false)
        && parse("context_role = { name = origin entity_type = sample.actor "
            "cardinality = zero_or_one }", false)
        && parse("context_role = { name = origin entity_type = sample.actor "
            "cardinality = first missing = fault }", false)
        && parse("context_role = { name = origin entity_type = sample.actor "
            "cardinality = many missing = guess }", false);
}

bool TestOperatorSources()
{
    NativeSourceBinding origin;
    origin.name = "shared";
    NativeOperatorDeclaration predicate;
    predicate.name = "ready";
    predicate.role = "predicate";
    predicate.declarationSpan.begin.source = 509;
    origin.operators = {predicate};
    NativeSourceBinding consumer;
    consumer.name = "consumer";
    consumer.operatorsFrom = "shared";
    consumer.operatorsFromSpan.begin.source = 510;
    std::vector<NativeSourceBinding> declarations{consumer, origin};
    DiagnosticBag diagnostics;
    if (!ResolveNativeSourceOperators(declarations, diagnostics)
        || declarations.front().operators.size() != 1
        || declarations.front().operators.front().declarationSpan.begin.source != 509
        || declarations.front().name != "consumer") return false;
    auto rejected = [&](std::vector<NativeSourceBinding> input, const std::string& code) {
        DiagnosticBag errors;
        return !ResolveNativeSourceOperators(input, errors) && errors.HasErrors()
            && errors.All().front().code == code;
    };
    if (!rejected({consumer}, "source_layout.operator_source_missing")) return false;
    auto cycle = origin;
    cycle.operatorsFrom = "consumer";
    if (!rejected({consumer, cycle}, "source_layout.operator_source_cycle")) return false;
    consumer.operators = {predicate};
    if (!rejected({consumer, origin}, "source_layout.duplicate_operator")) return false;
    consumer.operators.front().name = "READY";
    return rejected({consumer, origin}, "source_layout.duplicate_operator")
        && rejected({origin, origin}, "source_layout.binding_registration_failed");
}

bool TestOperatorSnapshots()
{
    NativeSourceBinding binding;
    NativeOperatorDeclaration declaration;
    declaration.name = "original";
    declaration.role = "effect";
    binding.operators.push_back(declaration);
    binding.FreezeOperators();
    const auto snapshot = binding.SharedOperators();
    NativeSourceDocument first;
    NativeSourceDocument second;
    if (!first.Operators().empty() || first.SharedOperators()) return false;
    first.SetOperators(snapshot);
    second.SetOperators(binding.SharedOperators());
    if (!snapshot || snapshot.get() == &binding.operators
        || first.operatorTable != snapshot || second.SharedOperators() != snapshot
        || &first.Operators() != snapshot.get() || &second.Operators() != snapshot.get()) return false;
    binding.operators.front().name = "updated";
    if (first.Operators().front().name != "original"
        || binding.SharedOperators() != snapshot) return false;
    binding.FreezeOperators();
    if (binding.SharedOperators() == snapshot || snapshot->front().name != "original") return false;
    first.SetOperators(binding.SharedOperators());
    if (first.Operators().front().name != "updated"
        || second.Operators().front().name != "original") return false;
    auto copied = binding;
    if (copied.SharedOperators() != binding.SharedOperators()) return false;
    copied.operators.clear();
    copied.FreezeOperators();
    second.SetOperators(copied.SharedOperators());
    if (!second.SharedOperators() || !second.Operators().empty()
        || first.Operators().front().name != "updated") return false;
    first.SetOperators({});
    return !first.SharedOperators() && first.Operators().empty();
}

bool TestSharedOperatorLifetime()
{
    std::vector<std::shared_ptr<NativeSourceDocument>> documents;
    std::weak_ptr<const NativeOperatorTable> tableLifetime;
    std::weak_ptr<const NativeOperatorLibraries> libraryLifetime;
    std::weak_ptr<const NativeLayoutSyntax> importedSyntaxLifetime;
    std::weak_ptr<const NativeLayoutSyntax> localSyntaxLifetime;
    std::weak_ptr<const NativeStateLayout> stateLayoutLifetime;
    {
        TemplateRegistry layoutTemplates;
        ParserRegistry layoutParsers;
        DiagnosticBag diagnostics;
        if (!RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers)) return false;
        const auto* frontend = layoutParsers.Find(kSourceLayoutParser);
        if (!frontend) return false;
        std::vector<NativeSourceBinding> bindings;
        const auto addLayout = [&](SourceId sourceId, const std::string& bytes)
        {
            const auto source = std::make_shared<const SourceBuffer>(sourceId, "sample/operators.dsource", "sample/operators.dsource", bytes);
            ParseArtifact artifact;
            if (!frontend->parseSource(source, diagnostics, artifact)) return false;
            const auto* parsed = artifact.As<std::vector<NativeSourceBinding>>();
            if (!parsed || parsed->size() != 1) return false;
            bindings.push_back(parsed->front());
            return true;
        };
        if (!addLayout(512, R"(source_layout = { binding = {
                name = sample.shared pattern = library.txt content_type = sample.text
                operator = { name = emit role = effect body = { scope = { root = current } } }
                operator = { name = ready role = predicate predicate_body = { value = yes } }
                operator = { name = within role = effect_scope
                    path = { scope = { root = current } }
                    after_assembly = { scope = { root = current } }
                }
            } })")
            || !addLayout(513, R"(source_layout = { binding = {
                name = sample.consumer pattern = sample.txt content_type = sample.text
                operators_from = sample.shared
                state = { subject_type = sample.actor identity_component = sample.identity
                    identity_field = code identity_prefix_bytes = 3 date_format = ymd_dots
                    precedence = baseline_then_chronological }
                operator = { name = local role = effect body = { scope = { root = current } } }
            } })")) return false;
        if (!ResolveNativeSourceOperators(bindings, diagnostics)) return false;
        const auto frozen = bindings.back().SharedOperators();
        if (!frozen || frozen->size() != 4 || !frozen->front().effectLibraries
            || !frozen->front().syntaxOwner || !frozen->back().syntaxOwner) return false;
        NativeSourceDocument rebound;
        rebound.SetOperators(frozen);
        if (&rebound.Operators() != frozen.get()) return false;
        TemplateRegistry templates;
        ParserRegistry parsers;
        if (!RegisterNativeSourceBindings(bindings, templates, parsers, diagnostics)) return false;
        const auto descriptor = std::find_if(parsers.All().begin(), parsers.All().end(),
            [](const auto& parser) { return parser.name == "sample.consumer"; });
        if (descriptor == parsers.All().end()) return false;
        for (SourceId sourceId : {514, 515})
        {
            const auto source = std::make_shared<const SourceBuffer>(sourceId, "sample.txt", "sample.txt", "sample = retained");
            ParseArtifact artifact;
            if (!descriptor->parseSource(source, diagnostics, artifact)) return false;
            const auto* parsed = artifact.As<std::shared_ptr<NativeSourceDocument>>();
            if (!parsed || !*parsed) return false;
            documents.push_back(*parsed);
        }
        if (diagnostics.HasErrors() || !documents.front()->SharedOperators()
            || documents.front()->SharedOperators() != documents.back()->SharedOperators()
            || &documents.front()->Operators() != &documents.back()->Operators()) return false;
        if (!documents.front()->stateLayout || !documents.front()->state || !documents.back()->state
            || documents.front()->stateLayout != documents.back()->stateLayout
            || documents.front()->state->layout != documents.front()->stateLayout
            || documents.back()->state->layout != documents.back()->stateLayout) return false;
        stateLayoutLifetime = documents.front()->stateLayout;
        tableLifetime = documents.front()->SharedOperators();
        libraryLifetime = documents.front()->Operators().front().effectLibraries;
        importedSyntaxLifetime = documents.front()->Operators().front().syntaxOwner;
        localSyntaxLifetime = documents.front()->Operators().back().syntaxOwner;
    }
    if (stateLayoutLifetime.expired() || tableLifetime.expired() || libraryLifetime.expired()
        || importedSyntaxLifetime.expired() || localSyntaxLifetime.expired()) return false;
    {
        const auto& operators = documents.front()->Operators();
        if (!operators.front().syntaxOwner->document.tokens.empty()
            || !operators.back().syntaxOwner->document.tokens.empty()
            || documents.front()->syntax.tokens.empty()) return false;
        const auto scopeRetained = [](const dillen::syntax::Node* body)
        {
            if (!body || body->entries.size() != 1 || !body->entries.front().value) return false;
            const auto& scope = *body->entries.front().value;
            return scope.entries.size() == 1 && scope.entries.front().value
                && scope.entries.front().value->scalar.text == "current";
        };
        if (operators.size() != 4 || !scopeRetained(operators[0].effectBody)
            || !operators[1].predicateBody || operators[1].predicateBody->entries.size() != 1
            || !operators[1].predicateBody->entries.front().value
            || operators[1].predicateBody->entries.front().value->scalar.text != "yes"
            || operators[2].scopePaths.size() != 1 || operators[2].scopePaths.front().size() != 1
            || !operators[2].scopePaths.front().front()
            || operators[2].scopePaths.front().front()->entries.size() != 1
            || !operators[2].scopePaths.front().front()->entries.front().value
            || operators[2].scopePaths.front().front()->entries.front().value->scalar.text != "current"
            || !scopeRetained(operators[2].afterAssembly) || !scopeRetained(operators[3].effectBody)
            || operators.front().syntaxOwner->source->Id() != 512
            || operators.back().syntaxOwner->source->Id() != 513
            || operators.front().syntaxOwner->source->Bytes().find("name = emit") == std::string_view::npos
            || operators.back().syntaxOwner->source->Bytes().find("name = local") == std::string_view::npos)
            return false;
        const auto library = operators.front().effectLibraries->declarations.find("sample.shared");
        if (library == operators.front().effectLibraries->declarations.end()
            || library->second.size() != 3 || library->second.front().effectLibraries
            || library->second.front().syntaxOwner != operators.front().syntaxOwner
            || library->second.front().effectBody != operators.front().effectBody) return false;
        for (const auto& document : documents)
            if (document->source->Bytes() != "sample = retained" || document->syntax.root.entries.size() != 1
                || !document->syntax.root.entries.front().value
                || document->syntax.root.entries.front().value->scalar.text != "retained") return false;
    }
    documents.front().reset();
    if (tableLifetime.expired() || importedSyntaxLifetime.expired()) return false;
    documents.clear();
    return stateLayoutLifetime.expired() && tableLifetime.expired() && libraryLifetime.expired()
        && importedSyntaxLifetime.expired() && localSyntaxLifetime.expired();
}

bool TestVerbatimDocument()
{
    TemplateRegistry templates;
    ParserRegistry parsers;
    if (!RegisterSourceLayoutFrontend(templates, parsers)) return false;
    const auto* frontend = parsers.Find(kSourceLayoutParser);
    if (!frontend) return false;
    for (const std::string option : {
        "mode = document_or_tokens brace_recovery = boundaries",
        "source_repair = { file = sample.txt line = 1 match = x replace = y }"
    })
    {
        const auto source = std::make_shared<const SourceBuffer>(515, "sample.dsource", "sample.dsource",
            "source_layout = { binding = { name = sample.raw pattern = sample.txt content_type = sample.raw "
            "text_encoding = UTF-8 " + option + " } }");
        DiagnosticBag rejected;
        ParseArtifact artifact;
        if (frontend->parseSource(source, rejected, artifact) || !rejected.HasErrors()) return false;
    }
    NativeSourceBinding binding;
    binding.name = "sample.raw";
    binding.pattern = "sample.txt";
    binding.contentType = "sample.raw";
    binding.mode = NativeSourceMode::Document;
    binding.textEncoding = "UTF-8";
    DiagnosticBag diagnostics;
    if (!RegisterNativeSourceBindings({binding}, templates, parsers, diagnostics)) return false;
    templates.Freeze();
    parsers.Freeze();
    const auto match = templates.Match("sample.txt");
    if (!match) return false;
    const auto* native = parsers.Find(match->parser);
    if (!native) return false;
    for (const std::string bytes : {"item = { child = { value = yes }", "item = { value = yes } }"})
    {
        const auto source = std::make_shared<const SourceBuffer>(516, "sample.txt", "sample.txt", bytes);
        DiagnosticBag rejected;
        ParseArtifact artifact;
        if (native->parseSource(source, rejected, artifact) || !rejected.HasErrors()) return false;
        if (rejected.All().front().span.begin.source != source->Id() || source->Bytes() != bytes) return false;
    }
    return true;
}

bool TestHistoryDocuments()
{
    TemplateRegistry templates;
    ParserRegistry parsers;
    DiagnosticBag diagnostics;
    ParseWorkspace workspace;
    FileCatalog catalog;
    NativeSourceBinding history;
    history.name = "check.history";
    history.contentType = history.name;
    history.pattern = "history/**/*.txt";
    history.mode = NativeSourceMode::Document;
    history.textEncoding = "UTF-8_or_GBK";
    NativeSourceBinding western = history;
    western.name = "check.history.western";
    western.pattern = "history/scenarios/fall_blau/*.txt";
    western.textEncoding = "windows-1252";
    western.priority = 1;
    if (!RegisterNativeSourceBindings({history, western}, templates, parsers, diagnostics)
        || !catalog.AddLayer({1, "history", "Dillen-Game/history", 0, {}, "history", {}})) return false;
    templates.Freeze();
    parsers.Freeze();
    if (!catalog.Build(templates, diagnostics) || !catalog.Parse(parsers, workspace, diagnostics))
    {
        PrintDiagnostics(diagnostics, workspace);
        return false;
    }
    std::size_t scenarios = 0, orders = 0;
    for (const auto& file : workspace.files)
    {
        const auto* document = file.result.artifact.As<std::shared_ptr<NativeSourceDocument>>();
        if (!document || !*document || !(*document)->structured || !(*document)->structuralIssues.empty())
        {
            std::cerr << "Incomplete native history document: " << file.catalog.virtualPath << '\n';
            return false;
        }
        if (file.catalog.virtualPath.rfind("history/scenarios/", 0) == 0) ++scenarios;
        if (file.catalog.virtualPath.rfind("history/units/", 0) == 0) ++orders;
    }
    std::cout << "Native history documents=" << workspace.files.size() << " scenarios=" << scenarios
        << " orders=" << orders << '\n';
    return scenarios && orders;
}

bool TestCommitPredicateSet()
{
    TemplateRegistry templates;
    ParserRegistry parsers;
    if (!RegisterSourceLayoutFrontend(templates, parsers)) return false;
    const auto* frontend = parsers.Find(kSourceLayoutParser);
    const auto parse = [&](const std::string& properties, bool expected) {
        const auto source = std::make_shared<const SourceBuffer>(511, "sample/commit.dsource", "sample/commit.dsource",
            "source_layout = { binding = { name = sample.commit pattern = sample.txt content_type = sample.text "
            "operators_from = sample.shared interaction = { item_path = item identity = key case_insensitive = yes "
            "predicate = visible predicate = ready " + properties + " } } }");
        DiagnosticBag diagnostics;
        ParseArtifact artifact;
        const bool success = frontend->parseSource(source, diagnostics, artifact);
        if (success != expected || diagnostics.HasErrors() == expected) return false;
        if (!expected) return true;
        const auto* bindings = artifact.As<std::vector<NativeSourceBinding>>();
        return bindings && bindings->front().operatorsFrom == "sample.shared"
            && bindings->front().operatorsFromSpan.begin.source == 511
            && bindings->front().interactions.front().commitPredicateFields == std::vector<std::string>{"visible", "ready"}
            && bindings->front().interactions.front().emptyPredicateTrueFields == std::vector<std::string>{"ready"};
    };
    return frontend && parse("commit_predicate = visible commit_predicate = ready empty_predicate_true = ready", true)
        && parse("commit_predicate = visible commit_predicate = VISIBLE", false)
        && parse("commit_predicate = unknown", false)
        && parse("empty_predicate_true = unknown", false)
        && parse("empty_predicate_true = ready empty_predicate_true = READY", false)
        && parse("commit_predicate = visible commit_predicate = ready unguarded_invocation_field = direct unguarded_invocation_value = yes", false);
}

bool TestCustomInteractionLayout()
{
    const auto layoutSource = std::make_shared<const SourceBuffer>(
        501,
        "sample/source_layout.dsource",
        "sample/source_layout.dsource",
        R"(source_layout = {
            binding = {
                name = sample.story
                pattern = sample/**/*.txt
                content_type = sample.interaction
                interaction = {
                    item_path = story/*
                    identity = field:code
                    case_insensitive = yes
                    predicate = gate
                    effect = action
                    logical_any = either
                }
            }
        })"
    );
    TemplateRegistry layoutTemplates;
    ParserRegistry layoutParsers;
    if (!RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers))
    {
        return false;
    }
    const ParserDescriptor* layoutParser = layoutParsers.Find(
        kSourceLayoutParser
    );
    DiagnosticBag diagnostics;
    ParseArtifact layoutArtifact;
    if (!layoutParser || !layoutParser->parseSource(
        layoutSource, diagnostics, layoutArtifact))
    {
        return false;
    }
    const auto* bindings = layoutArtifact.As<
        std::vector<NativeSourceBinding>>();
    TemplateRegistry templates;
    ParserRegistry parsers;
    if (!bindings || bindings->size() != 1
        || !RegisterNativeSourceBindings(
            *bindings, templates, parsers, diagnostics)
        || parsers.All().size() != 1)
    {
        return false;
    }
    const auto source = std::make_shared<const SourceBuffer>(
        502,
        "sample/story.txt",
        "sample/story.txt",
        R"(story = {
            scene = {
                code = alpha
                gate = { EITHER = { x = 1 y = 2 } }
                action = { emit = hello }
            }
        })"
    );
    ParseArtifact artifact;
    if (!parsers.All().front().parseSource(
        source, diagnostics, artifact))
    {
        return false;
    }
    const auto* document = artifact.As<
        std::shared_ptr<NativeSourceDocument>>();
    if (!document || !*document
        || (*document)->interactions.size() != 1)
    {
        return false;
    }
    const NativeInteraction& interaction = (*document)->interactions.front();
    return interaction.identity == "alpha"
        && CountRole(
            interaction, NativeInteractionFieldRole::Predicate
        ) == 1
        && CountRole(
            interaction, NativeInteractionFieldRole::Effect
        ) == 1
        && interaction.fields[1].predicate
        && HasPredicateKind(
            *interaction.fields[1].predicate,
            NativePredicateKind::Any
        )
        && !diagnostics.HasErrors();
}

}

int main()
{
    if (!CheckInvalidDatePolicy()) { std::cerr << "Invalid date rejection/report policy failed\n"; return 28; }
    if (!TestOperatorSnapshots()) { std::cerr << "Native operator snapshot isolation failed\n"; return 29; }
    if (!TestSharedOperatorLifetime()) { std::cerr << "Shared operator table or source lifetime failed\n"; return 30; }
    if (!TestOperatorSources()) return 26;
    if (!TestCommitPredicateSet()) return 27;
    if (!TestVerbatimDocument()) { std::cerr << "Native source must be parsed verbatim\n"; return 33; }
#ifdef _WIN32
    if (!TestHistoryDocuments()) return 34;
#endif
    if (!CheckDeclaredEncoding())
    {
        std::cerr << "Native declared encoding lost text or original source locations\n";
        return 25;
    }
    if (!TestPatternAliases()) return 23;
    if (!TestIndexedChoices()) { std::cerr << "Native indexed choice identity mismatch\n"; return 31; }
    if (!TestInteractionIdentityLayout()) return 22;
    if (!TestContextRoleLayout())
    {
        std::cerr << "Explicit context role declaration contract failed\n";
        return 10;
    }
    if (!TestCustomInteractionLayout())
    {
        std::cerr << "Custom interaction layout failed\n";
        return 16;
    }
    TemplateRegistry layoutTemplates;
    ParserRegistry layoutParsers;
    DiagnosticBag diagnostics;
    ParseWorkspace layoutWorkspace;
    FileCatalog layoutCatalog;
    if (!RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers)
        || !AddGameLayers(layoutCatalog))
    {
        return 1;
    }
    layoutTemplates.Freeze();
    layoutParsers.Freeze();
    if (!layoutCatalog.Build(layoutTemplates, diagnostics)
        || !layoutCatalog.Parse(
            layoutParsers, layoutWorkspace, diagnostics))
    {
        PrintDiagnostics(diagnostics, layoutWorkspace);
        return 2;
    }
    if (layoutWorkspace.files.size() != 10)
    {
        std::cerr << "Expected ten source layouts including the production interaction bindings\n";
        return 3;
    }

    TemplateRegistry templates;
    ParserRegistry parsers;
    FileCatalog catalog;
    if (!RegisterSourceLayoutFrontend(templates, parsers)
        || !AddGameLayers(catalog))
    {
        return 4;
    }
    std::vector<NativeSourceBinding> nativeBindings;
    for (const ParsedFile& file : layoutWorkspace.files)
    {
        const auto* bindings = file.result.artifact.As<
            std::vector<NativeSourceBinding>>();
        if (bindings == nullptr || bindings->empty())
        {
            PrintDiagnostics(diagnostics, layoutWorkspace);
            return 5;
        }
        nativeBindings.insert(nativeBindings.end(), bindings->begin(), bindings->end());
    }
    SourceId librarySource = 950;
    for (const auto& path : {"Dillen-Game/units/native/officers.dsource", "Dillen-Game/units/native/operations.dsource",
        "Dillen-Game/diplomacy/native/offer_commands.dsource",
        "Dillen-Game/diplomacy/native/pact_commands.dsource",
        "Dillen-Game/diplomacy/native/treaty_actions.dsource"})
    {
        std::ifstream input(path, std::ios::binary);
        if (!input)
        {
            std::cerr << "Missing native operator dependency: " << path << '\n';
            return 5;
        }
        const auto source = std::make_shared<const SourceBuffer>(librarySource++, path, path,
            std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()));
        ParseArtifact artifact;
        if (!layoutParsers.Find(kSourceLayoutParser)->parseSource(source, diagnostics, artifact))
        {
            PrintDiagnostics(diagnostics, layoutWorkspace);
            return 5;
        }
        const auto* bindings = artifact.As<std::vector<NativeSourceBinding>>();
        if (!bindings) return 5;
        nativeBindings.insert(nativeBindings.end(), bindings->begin(), bindings->end());
    }
    if (!RegisterNativeSourceBindings(nativeBindings, templates, parsers, diagnostics))
    {
        PrintDiagnostics(diagnostics, layoutWorkspace);
        return 5;
    }
    templates.Freeze();
    parsers.Freeze();
    if (!catalog.Build(templates, diagnostics))
    {
        PrintDiagnostics(diagnostics, layoutWorkspace);
        return 6;
    }
    ParseWorkspace workspace;
    if (!catalog.Parse(parsers, workspace, diagnostics))
    {
        PrintDiagnostics(diagnostics, workspace);
        return 7;
    }

    std::size_t nativeCount = 0;
    std::size_t recoveredCount = 0;
    bool sawEvent = false;
    bool sawDecision = false;
    bool sawBelgium = false;
    bool sawChoiceData = false;
    bool sawAnschluss = false;
    bool sawProvinceEvent = false;
    bool sawNegation = false;
    bool sawDisjunction = false;
    bool sawUppercaseDisjunction = false;
    bool sawAfricaFirstDecision = false;
    bool sawSameNameDecision = false;
    bool sawFormalDecision = false;
    bool sawSelectedProvince = false;
    std::size_t interactionCount = 0;
    std::size_t decisionFiles = 0;
    std::size_t decisionCount = 0;
    std::size_t implicitAllowCount = 0;
    std::size_t exileCommands = 0;
    std::size_t flagFixtures = 0;
    std::set<std::string> interactionIds;
    for (const ParsedFile& file : workspace.files)
    {
        if (file.result.artifact.type == kSourceLayoutDocumentType)
        {
            continue;
        }
        const auto* document = file.result.artifact.As<
            std::shared_ptr<NativeSourceDocument>>();
        if (document == nullptr || !*document
            || (*document)->syntax.tokens.empty()
            || (*document)->source->Id() != file.source->Id()
            || (*document)->syntax.tokens.front().span.begin.source
                != file.source->Id()
            || (!(*document)->structured
                && (*document)->structuralIssues.empty()))
        {
            std::cerr << "Native source lost its syntax or provenance: "
                << file.catalog.virtualPath << '\n';
            return 8;
        }
        ++nativeCount;
        recoveredCount += !(*document)->structured;
        const bool decisionBinding = (*document)->bindingName == "game.assembly.decisions";
        decisionFiles += decisionBinding;
        if ((*document)->bindingName == "game.events.exile") exileCommands += (*document)->interactions.size();
        if (file.catalog.virtualPath == "events/newcorenativeeffectprobe.txt"
            || file.catalog.virtualPath == "decisions/newcorenativeeffectprobe.txt")
            flagFixtures += (*document)->interactions.size();
        sawEvent = sawEvent || (*document)->bindingName == "game.assembly.events";
        sawDecision = sawDecision || decisionBinding;
        const bool eventBinding = (*document)->bindingName == "game.assembly.events"
            || (*document)->bindingName.compare(0, 12, "game.events.") == 0;
        if ((eventBinding && file.catalog.virtualPath.compare(0, 7, "events/") != 0)
            || (decisionBinding && file.catalog.virtualPath.compare(0, 10, "decisions/") != 0))
        {
            std::cerr << "Native layout captured an unrelated mechanism path\n";
            return 24;
        }
        if (file.catalog.virtualPath == "decisions/newcorenativeeffectprobe.txt")
        {
            sawSameNameDecision = (*document)->bindingName == "game.decisions.global_flags"
                && (*document)->interactions.size() == 3 && !(*document)->Operators().empty();
        }
        if (file.catalog.virtualPath == "decisions/usa.txt")
        {
            sawFormalDecision = decisionBinding
                && std::any_of((*document)->interactions.begin(), (*document)->interactions.end(),
                    [](const auto& interaction) { return interaction.identity == "new_deal"
                        && interaction.layout.commitPredicateFields.size() == 2; })
                && std::any_of((*document)->syntax.tokens.begin(), (*document)->syntax.tokens.end(),
                    [](const auto& token) { return token.text == "gear_up_for_war"; });
        }
        if (file.catalog.virtualPath == "events/nuke_events.txt")
        {
            sawSelectedProvince = (*document)->bindingName == "game.events.province_notification"
                && (*document)->interactions.size() == 6 && (*document)->interactions.front().identity == "18050"
                && (*document)->interactions.front().choices.front().identity == "acknowledge"
                && std::any_of((*document)->syntax.tokens.begin(), (*document)->syntax.tokens.end(),
                    [](const auto& token) { return token.text == "18055"; });
        }
        if (!(*document)->structured && !(*document)->interactions.empty())
        {
            std::cerr << "Recovered source exposes partial interactions\n";
            return 10;
        }
        std::size_t lastOffset = 0;
        std::set<const dillen::syntax::Entry*> seenEntries;
        for (const NativeInteraction& interaction : (*document)->interactions)
        {
            ++interactionCount;
            const auto qualified = interaction.layout.identityNamespace + "::" + interaction.identity;
            if ((decisionBinding || eventBinding) && !interactionIds.emplace(qualified).second)
            {
                std::cerr << "Duplicate native interaction identity: " << qualified << '\n';
                return 34;
            }
            if (decisionBinding)
            {
                ++decisionCount;
                const auto& layout = interaction.layout;
                std::size_t potentialCount = 0;
                std::size_t allowCount = 0;
                for (const auto& field : interaction.fields)
                {
                    if (field.role != NativeInteractionFieldRole::Predicate || !field.entry || !field.entry->key) continue;
                    potentialCount += field.entry->key->text == "potential";
                    allowCount += field.entry->key->text == "allow";
                }
                if (layout.identityNamespace != "dillen.decisions"
                    || layout.commitPredicateFields != std::vector<std::string>{"potential", "allow"}
                    || layout.missingPredicateTrueFields != std::vector<std::string>{"allow"}
                    || potentialCount != 1 || allowCount > 1
                    || CountRole(interaction, NativeInteractionFieldRole::Predicate) != potentialCount + allowCount
                    || CountRole(interaction, NativeInteractionFieldRole::Effect) != 1)
                {
                    std::cerr << "Incomplete production decision: " << interaction.identity << '\n';
                    return 32;
                }
                implicitAllowCount += allowCount == 0;
            }
            if (file.catalog.virtualPath == "events/reoccupationoftherhineland.txt"
                && (interaction.layout.identityNamespace != "dillen.events" || interaction.choices.size() != 1
                    || interaction.choices.front().identity != "acknowledge" || (*document)->Operators().empty()))
            {
                std::cerr << "Rhineland Event lost executable identity or shared operators\n";
                return 25;
            }
            if (!interaction.entry || !interaction.entry->value
                || interaction.entry->span.begin.source != file.source->Id()
                || interaction.fields.size()
                    != interaction.entry->value->entries.size())
            {
                std::cerr << "Interaction lost source order or provenance\n";
                return 11;
            }
            if (interaction.entry->span.begin.offset < lastOffset)
            {
                std::cerr << "Interactions changed source order\n";
                return 13;
            }
            if (!seenEntries.emplace(interaction.entry).second)
            {
                std::cerr << "Interaction indexed twice\n";
                return 15;
            }
            lastOffset = interaction.entry->span.begin.offset;
            if (interaction.choices.size() != CountRole(interaction, NativeInteractionFieldRole::Choice))
            {
                std::cerr << "Choice projection lost a source block\n";
                return 16;
            }
            std::size_t choiceIndex = 0;
            for (std::size_t index = 0; index < interaction.fields.size();
                ++index)
            {
                if (interaction.fields[index].entry
                    != &interaction.entry->value->entries[index])
                {
                    std::cerr << "Interaction fields changed source order\n";
                    return 12;
                }
                const NativeInteractionField& field =
                    interaction.fields[index];
                if (field.role == NativeInteractionFieldRole::Choice)
                {
                    const auto& choice = interaction.choices[choiceIndex++];
                    const std::size_t size = field.entry->value
                        && field.entry->value->kind == dillen::syntax::NodeKind::Block
                        ? field.entry->value->entries.size() : 0;
                    if (choice.entry != field.entry || choice.fields.size() != size) return 17;
                    for (std::size_t child = 0; child < size; ++child)
                        if (choice.fields[child].entry != &field.entry->value->entries[child]) return 18;
                }
                if (field.predicate.has_value()
                    != (field.role == NativeInteractionFieldRole::Predicate)
                    || (field.predicate
                        && field.predicate->entry != field.entry))
                {
                    std::cerr << "Predicate role lost its syntax entry\n";
                    return 14;
                }
            }
            if (file.catalog.virtualPath == "events/belgium.txt"
                && interaction.identity == "3001")
            {
                sawBelgium = CountRole(
                    interaction, NativeInteractionFieldRole::Predicate
                ) == 1 && CountRole(
                    interaction, NativeInteractionFieldRole::Choice
                ) == 2 && interaction.layout.subjectEntityType
                    == "dillen.country";
                sawChoiceData = interaction.choiceDataFields
                    == std::vector<std::string>{"option_id", "name", "ai_chance"};
                for (const NativeInteractionField& field :
                    interaction.fields)
                {
                    if (field.predicate)
                    {
                        sawNegation = HasPredicateKind(
                            *field.predicate, NativePredicateKind::Not
                        );
                    }
                }
            }
            if (file.catalog.virtualPath
                    == "decisions/anschlussofaustria.txt"
                && interaction.identity == "anschluss_of_austria")
            {
                sawAnschluss = CountRole(
                    interaction, NativeInteractionFieldRole::Predicate
                ) == 2 && CountRole(
                    interaction, NativeInteractionFieldRole::Effect
                ) == 1 && interaction.layout.subjectEntityType
                    == "dillen.country";
                for (const NativeInteractionField& field :
                    interaction.fields)
                {
                    if (field.predicate)
                    {
                        sawDisjunction = sawDisjunction
                            || HasPredicateKind(
                                *field.predicate,
                                NativePredicateKind::Any
                            );
                    }
                }
            }
            if (file.catalog.virtualPath == "events/airbattlelost.txt"
                && interaction.identity == "900")
            {
                sawProvinceEvent = CountRole(
                    interaction, NativeInteractionFieldRole::Predicate
                ) == 2 && CountRole(
                    interaction, NativeInteractionFieldRole::Choice
                ) == 2 && interaction.layout.subjectEntityType
                    == "dillen.map.region";
            }
            if (file.catalog.virtualPath == "events/airbattlelost.txt"
                && interaction.identity == "922")
            {
                for (const NativeInteractionField& field :
                    interaction.fields)
                {
                    if (field.predicate)
                    {
                        sawUppercaseDisjunction = HasPredicateKind(
                            *field.predicate, NativePredicateKind::Any
                        );
                    }
                }
            }
            if (file.catalog.virtualPath == "decisions/sf_ita.txt"
                && interaction.identity == "Africa_first")
            {
                sawAfricaFirstDecision = CountRole(
                    interaction, NativeInteractionFieldRole::Predicate
                ) == 2 && CountRole(
                    interaction, NativeInteractionFieldRole::Effect
                ) == 1;
            }
        }
    }
    if (nativeCount != 170 || recoveredCount != 0 || diagnostics.HasErrors()
        || decisionFiles != 62 || decisionCount != 284 || implicitAllowCount != 36
        || exileCommands != 3 || flagFixtures != 4
        || interactionCount != 1321 + decisionCount + exileCommands + flagFixtures
        || !sawEvent || !sawDecision
        || !sawBelgium || !sawChoiceData
        || !sawAnschluss || !sawProvinceEvent
        || !sawNegation || !sawDisjunction
        || !sawUppercaseDisjunction
        || !sawAfricaFirstDecision
        || !sawSameNameDecision || !sawFormalDecision || !sawSelectedProvince)
    {
        std::cerr << "Native source classification incomplete: "
            << nativeCount << " documents, " << recoveredCount
            << " recovered, " << interactionCount
            << " interactions; decisions " << decisionCount << '/' << implicitAllowCount
            << " in " << decisionFiles << " files; exile/fixtures " << exileCommands << '/' << flagFixtures
            << "; bindings " << sawSameNameDecision << '/' << sawFormalDecision << '/' << sawSelectedProvince
            << "; choice " << sawChoiceData
            << "; examples " << sawBelgium << '/'
            << sawAnschluss << '/' << sawProvinceEvent
            << "; logic " << sawNegation << '/' << sawDisjunction
            << '/' << sawUppercaseDisjunction
            << "; Africa first " << sawAfricaFirstDecision
            << '\n';
        return 9;
    }
    std::cout << "Native source layout probe: passed; decisions=" << decisionCount << " files=" << decisionFiles
              << " allow=" << decisionCount - implicitAllowCount << " implicit_allow=" << implicitAllowCount
              << " recovered=" << recoveredCount << '\n';
    return 0;
}
