#include <filesystem>
#include <iostream>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "file_catalog.hpp"
#include "native_source_layout.hpp"

namespace {

namespace fs = std::filesystem;
using namespace dillen::parser;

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
            if (file.source.Id() == diagnostic.span.begin.source)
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
    });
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
        SourceBuffer source(902, "sample.txt", "sample.txt", bytes);
        if (!descriptor || !descriptor->parseSource(source, diagnostics, artifact)) return false;
        const auto* parsed = artifact.As<std::shared_ptr<NativeSourceDocument>>();
        if (!parsed) return false;
        document = *parsed;
        return true;
    };
    DiagnosticBag diagnostics;
    std::shared_ptr<NativeSourceDocument> document;
    if (!parse("item = yes\r\n", "UTF-8", document, diagnostics)
        || !document || document->source.Bytes() != "item = yes\r\n") return false;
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
        || document->source.Bytes() != original) return false;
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
        SourceBuffer source(508, "sample/alias.dsource", "sample/alias.dsource",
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

bool TestInteractionIdentityLayout()
{
    TemplateRegistry templates;
    ParserRegistry parsers;
    if (!RegisterSourceLayoutFrontend(templates, parsers)) return false;
    const auto* frontend = parsers.Find(kSourceLayoutParser);
    const auto parse = [&](const std::string& properties, bool expected) {
        SourceBuffer source(507, "sample/identity.dsource", "sample/identity.dsource",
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
        SourceBuffer source(506, "sample/roles.dsource", "sample/roles.dsource",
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

bool TestCommitPredicateSet()
{
    TemplateRegistry templates;
    ParserRegistry parsers;
    if (!RegisterSourceLayoutFrontend(templates, parsers)) return false;
    const auto* frontend = parsers.Find(kSourceLayoutParser);
    const auto parse = [&](const std::string& properties, bool expected) {
        SourceBuffer source(511, "sample/commit.dsource", "sample/commit.dsource",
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
    const SourceBuffer layoutSource(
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
    const SourceBuffer source(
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
    if (!TestOperatorSources()) return 26;
    if (!TestCommitPredicateSet()) return 27;
    if (!CheckDeclaredEncoding())
    {
        std::cerr << "Native declared encoding lost text or original source locations\n";
        return 25;
    }
    if (!TestPatternAliases()) return 23;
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
    if (layoutWorkspace.files.size() != 5)
    {
        std::cerr << "Expected five source layout declarations\n";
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
        if (bindings == nullptr || bindings->size() != 1)
        {
            PrintDiagnostics(diagnostics, layoutWorkspace);
            return 5;
        }
        nativeBindings.insert(nativeBindings.end(), bindings->begin(), bindings->end());
    }
    if (!RegisterNativeSourceBindings(nativeBindings, templates, parsers, diagnostics)) return 5;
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
    bool sawWrapperlessDecision = false;
    bool sawSameNameDecision = false;
    std::size_t interactionCount = 0;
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
            || (*document)->source.Id() != file.source.Id()
            || (*document)->syntax.tokens.front().span.begin.source
                != file.source.Id()
            || (!(*document)->structured
                && (*document)->structuralIssues.empty()))
        {
            std::cerr << "Native source lost its syntax or provenance: "
                << file.catalog.virtualPath << '\n';
            return 8;
        }
        ++nativeCount;
        recoveredCount += !(*document)->structured;
        sawEvent = sawEvent || (*document)->bindingName == "game.events";
        sawDecision = sawDecision
            || (*document)->bindingName == "game.decisions";
        const bool eventBinding = (*document)->bindingName == "game.events"
            || (*document)->bindingName.compare(0, 12, "game.events.") == 0;
        if ((eventBinding && file.catalog.virtualPath.compare(0, 7, "events/") != 0)
            || ((*document)->bindingName == "game.decisions"
                && file.catalog.virtualPath.compare(0, 10, "decisions/") != 0))
        {
            std::cerr << "Native layout captured an unrelated mechanism path\n";
            return 24;
        }
        if (file.catalog.virtualPath == "decisions/newcorenativeeffectprobe.txt")
        {
            sawSameNameDecision = (*document)->bindingName == "game.decisions.global_flags"
                && (*document)->interactions.size() == 3 && !(*document)->operators.empty();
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
            if (!interaction.entry || !interaction.entry->value
                || interaction.entry->span.begin.source != file.source.Id()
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
                sawChoiceData = interaction.choiceDataFields.size() == 2
                    && interaction.choiceDataFields[0] == "name"
                    && interaction.choiceDataFields[1] == "ai_chance";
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
                ) == 1 && CountRole(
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
                sawWrapperlessDecision = CountRole(
                    interaction, NativeInteractionFieldRole::Predicate
                ) == 2 && CountRole(
                    interaction, NativeInteractionFieldRole::Effect
                ) == 1;
            }
        }
    }
    if (nativeCount != 169 || recoveredCount != 9
        || diagnostics.All().size() < recoveredCount
        || !sawEvent || !sawDecision
        || !sawBelgium || !sawChoiceData
        || !sawAnschluss || !sawProvinceEvent
        || !sawNegation || !sawDisjunction
        || !sawUppercaseDisjunction
        || !sawWrapperlessDecision
        || !sawSameNameDecision || interactionCount != 1517)
    {
        std::cerr << "Native source classification incomplete: "
            << nativeCount << " documents, " << recoveredCount
            << " recovered, " << interactionCount
            << " interactions; examples " << sawBelgium << '/'
            << sawAnschluss << '/' << sawProvinceEvent
            << "; logic " << sawNegation << '/' << sawDisjunction
            << '/' << sawUppercaseDisjunction
            << "; wrapperless " << sawWrapperlessDecision
            << '\n';
        return 9;
    }
    std::cout << "Native source layout probe: passed\n";
    return 0;
}
