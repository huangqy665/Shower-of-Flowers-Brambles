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
    if (layoutWorkspace.files.size() != 2)
    {
        std::cerr << "Expected two source layout declarations\n";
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
    for (const ParsedFile& file : layoutWorkspace.files)
    {
        const auto* bindings = file.result.artifact.As<
            std::vector<NativeSourceBinding>>();
        if (bindings == nullptr || bindings->size() != 1
            || !RegisterNativeSourceBindings(
                *bindings, templates, parsers, diagnostics))
        {
            PrintDiagnostics(diagnostics, layoutWorkspace);
            return 5;
        }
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
    bool sawAnschluss = false;
    bool sawProvinceEvent = false;
    bool sawNegation = false;
    bool sawDisjunction = false;
    bool sawUppercaseDisjunction = false;
    bool sawWrapperlessDecision = false;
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
                ) == 2;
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
                ) == 1;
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
                ) == 2;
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
    if (nativeCount != 169 || recoveredCount != 10
        || diagnostics.All().size() < recoveredCount
        || !sawEvent || !sawDecision
        || !sawBelgium || !sawAnschluss || !sawProvinceEvent
        || !sawNegation || !sawDisjunction
        || !sawUppercaseDisjunction
        || !sawWrapperlessDecision
        || interactionCount == 0)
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
