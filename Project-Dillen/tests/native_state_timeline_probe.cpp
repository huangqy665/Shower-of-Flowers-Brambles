#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "file_catalog.hpp"
#include "native_source_layout.hpp"

namespace {

using namespace dillen::parser;

void PrintDiagnostics(const DiagnosticBag& diagnostics)
{
    for (const Diagnostic& diagnostic : diagnostics.All())
    {
        std::cerr << diagnostic.code << ": "
            << diagnostic.message << " at "
            << diagnostic.span.begin.line << '\n';
    }
}

bool ParseLayout(
    std::string text,
    std::vector<NativeSourceBinding>& bindings,
    DiagnosticBag& diagnostics
)
{
    TemplateRegistry templates;
    ParserRegistry parsers;
    if (!RegisterSourceLayoutFrontend(templates, parsers)) return false;
    const ParserDescriptor* descriptor = parsers.Find(kSourceLayoutParser);
    if (!descriptor) return false;
    ParseArtifact artifact;
    const auto source = std::make_shared<const SourceBuffer>(
        811, "sample/source_layout.dsource",
        "sample/source_layout.dsource", std::move(text)
    );
    if (!descriptor->parseSource(source, diagnostics, artifact)) return false;
    const auto* parsed = artifact.As<std::vector<NativeSourceBinding>>();
    if (!parsed) return false;
    bindings = *parsed;
    return true;
}

bool TestRecordTimelines()
{
    const std::string declaration = R"(source_layout = { binding = {
        name = sample.records pattern = sample/*.txt content_type = sample.records
        mode = document_or_tokens unavailable_structure = report
        state = {
            subject_type = sample.person identity_component = sample.identity identity_field = source_id
            item_path = . identity_from_key = yes timeline_field = history date_format = ymd_dots
            precedence = baseline_then_chronological
        }
    } })";
    DiagnosticBag diagnostics;
    std::vector<NativeSourceBinding> bindings;
    TemplateRegistry templates;
    ParserRegistry parsers;
    if (!ParseLayout(declaration, bindings, diagnostics)
        || !RegisterNativeSourceBindings(bindings, templates, parsers, diagnostics)) return false;
    ParseArtifact artifact;
    const auto source = std::make_shared<const SourceBuffer>(815, "sample/unrelated.txt", "sample/unrelated.txt", R"(
        7 = { country = ABC history = { 1936.1.1 = { rank = 1 } 1936.1.1 = { rank = 4 } } }
        8 = { country = XYZ }
        7 = { country = DEF history = { 1937.1.1 = { rank = 0 } } }
    )");
    if (!parsers.All().front().parseSource(source, diagnostics, artifact)) return false;
    const auto* parsed = artifact.As<std::shared_ptr<NativeSourceDocument>>();
    if (!parsed || !*parsed || (*parsed)->state || (*parsed)->stateRecords.size() != 3) return false;
    const auto& records = (*parsed)->stateRecords;
    if (records[0].subjectKey != "7" || records[1].subjectKey != "8" || records[2].subjectKey != "7"
        || records[0].sourceSpan.begin.line != 2 || records[2].sourceSpan.begin.line != 4) return false;
    const auto first = SelectNativeStateEntries(records[0], {1936, 1, 1});
    const auto last = SelectNativeStateEntries(records[2], {1936, 1, 1});
    if (!first || !last || first->undated.size() != 1 || first->dated.size() != 2
        || first->dated[1]->entry->value->scalar.text != "4" || !last->dated.empty()) return false;
    DiagnosticBag damagedDiagnostics;
    ParseArtifact damagedArtifact;
    const auto damaged = std::make_shared<const SourceBuffer>(816, "sample/damaged.txt", "sample/damaged.txt", "7 = { rank = 1 } 8 = {");
    if (!parsers.All().front().parseSource(damaged, damagedDiagnostics, damagedArtifact)) return false;
    const auto* recovered = damagedArtifact.As<std::shared_ptr<NativeSourceDocument>>();
    if (!recovered || !*recovered || (*recovered)->structured || !(*recovered)->stateRecords.empty()
        || !(*recovered)->reportUnavailableStructure || (*recovered)->structuralIssues.empty()) return false;
    for (const auto path : {"/records", "records/", "records//nested"})
    {
        auto invalid = declaration;
        invalid.replace(invalid.find("item_path = ."), std::string("item_path = .").size(), "item_path = " + std::string(path));
        DiagnosticBag rejected;
        std::vector<NativeSourceBinding> output;
        if (ParseLayout(invalid, output, rejected) || !rejected.HasErrors()) return false;
    }
    return !diagnostics.HasErrors();
}

bool TestOrderedTimeline()
{
    DiagnosticBag diagnostics;
    std::vector<NativeSourceBinding> bindings;
    if (!ParseLayout(
            R"(source_layout = {
                binding = {
                    name = sample.history
                    pattern = sample/**/*.txt
                    content_type = sample.history
                    state = {
                        subject_type = sample.actor
                        identity_component = sample.identity
                        identity_field = code
                        identity_prefix_bytes = 3
                        date_format = ymd_dots
                    }
                }
            })",
            bindings, diagnostics)
        || bindings.size() != 1)
    {
        return false;
    }
    TemplateRegistry templates;
    ParserRegistry parsers;
    if (!RegisterNativeSourceBindings(
            bindings, templates, parsers, diagnostics)
        || parsers.All().size() != 1)
    {
        return false;
    }
    const auto source = std::make_shared<const SourceBuffer>(
        812, "sample/abc - actor.txt", "sample/ABC - actor.txt",
        R"(capital = 1
            1936.1.1 = { flag = first loose flag = second }
            settings = { nested = yes }
            1935.12.31 = { flag = earlier })"
    );
    ParseArtifact artifact;
    if (!parsers.All().front().parseSource(
            source, diagnostics, artifact))
    {
        PrintDiagnostics(diagnostics);
        return false;
    }
    const auto* document = artifact.As<
        std::shared_ptr<NativeSourceDocument>>();
    if (!document || !*document || !(*document)->state)
    {
        return false;
    }
    const NativeStateTimeline& state = *(*document)->state;
    if (state.subjectKey != "ABC" || state.entries.size() != 6)
    {
        std::cerr << "Timeline identity=" << state.subjectKey
            << " entries=" << state.entries.size() << '\n';
        return false;
    }
    const std::vector<std::string> fields = {
        "capital", "flag", "", "flag", "settings", "flag"
    };
    for (std::size_t index = 0; index < fields.size(); ++index)
    {
        if (!state.entries[index].entry
            || (fields[index].empty()
                ? state.entries[index].entry->key.has_value()
                : !state.entries[index].entry->key
                    || state.entries[index].entry->key->text
                        != fields[index]))
        {
            return false;
        }
    }
    const bool ordered = !state.entries[0].date
        && state.entries[1].date
        && state.entries[1].date->year == 1936
        && state.entries[2].date
        && state.entries[2].date->day == 1
        && !state.entries[2].entry->relation
        && state.entries[3].date
        && !state.entries[4].date
        && state.entries[5].date
        && state.entries[5].date->year == 1935
        && !diagnostics.HasErrors();
    if (!ordered) return false;
    bool foundUnassigned = false;
    for (const Diagnostic& diagnostic : diagnostics.All())
    {
        foundUnassigned = foundUnassigned
            || diagnostic.code == "native_source.state_unassigned_entry";
    }
    if (!foundUnassigned) return false;
    const auto early = SelectNativeStateEntries(
        state, {1935, 12, 31}
    );
    const auto later = SelectNativeStateEntries(
        state, {1936, 1, 1}
    );
    if (!early || !later
        || early->undated.size() != 2 || early->dated.size() != 1
        || early->dated[0] != &state.entries[5]
        || later->undated.size() != 2 || later->dated.size() != 4
        || later->dated[0] != &state.entries[5]
        || later->dated[1] != &state.entries[1]
        || later->dated[2] != &state.entries[2]
        || later->dated[3] != &state.entries[3]
        || SelectNativeStateEntries(state, {1936, 0, 1}))
    {
        return false;
    }
    DiagnosticBag invalidDiagnostics;
    ParseArtifact invalidArtifact;
    const auto invalid = std::make_shared<const SourceBuffer>(
        813, "sample/abc.txt", "sample/ABC.txt",
        "1936.0.1 = { flag = wrong }"
    );
    if (parsers.All().front().parseSource(
            invalid, invalidDiagnostics, invalidArtifact))
    {
        return false;
    }
    for (const Diagnostic& diagnostic : invalidDiagnostics.All())
    {
        if (diagnostic.code == "native_source.state_date_invalid")
        {
            return true;
        }
    }
    return false;
}

bool TestDeclaredIdentityField()
{
    DiagnosticBag diagnostics;
    std::vector<NativeSourceBinding> bindings;
    if (!ParseLayout(
            R"(source_layout = {
                binding = {
                    name = sample.history
                    pattern = sample/**/*.txt
                    content_type = sample.history
                    state = {
                        subject_type = sample.actor
                        identity_component = sample.identity
                        identity_field = code
                        identity_source_field = subject
                        date_format = ymd_dots
                    }
                }
            })",
            bindings, diagnostics)
        || bindings.size() != 1
        || bindings.front().state->identitySourceField != "subject"
        || bindings.front().state->identityPrefixBytes != 0)
    {
        return false;
    }
    TemplateRegistry templates;
    ParserRegistry parsers;
    if (!RegisterNativeSourceBindings(
            bindings, templates, parsers, diagnostics)) return false;
    const auto parse = [&](std::string body, DiagnosticBag& issues,
                           ParseArtifact& artifact)
    {
        const auto source = std::make_shared<const SourceBuffer>(
            814, "sample/arbitrary.txt", "sample/arbitrary.txt",
            std::move(body)
        );
        return parsers.All().front().parseSource(source, issues, artifact);
    };
    ParseArtifact validArtifact;
    if (!parse("subject = \"ABC\"\nneutrality = 90",
            diagnostics, validArtifact)) return false;
    const auto* valid = validArtifact.As<
        std::shared_ptr<NativeSourceDocument>>();
    if (!valid || !*valid || !(*valid)->state
        || (*valid)->state->subjectKey != "ABC"
        || (*valid)->state->entries.size() != 2)
    {
        return false;
    }
    DiagnosticBag duplicateIssues;
    ParseArtifact duplicateArtifact;
    if (parse("subject = ABC\nsubject = DEF",
            duplicateIssues, duplicateArtifact)) return false;
    bool foundDuplicate = false;
    for (const Diagnostic& issue : duplicateIssues.All())
    {
        foundDuplicate = foundDuplicate
            || issue.code == "native_source.state_identity_duplicate";
    }
    DiagnosticBag missingIssues;
    ParseArtifact missingArtifact;
    if (parse("neutrality = 90", missingIssues, missingArtifact))
    {
        return false;
    }
    bool foundMissing = false;
    for (const Diagnostic& issue : missingIssues.All())
    {
        foundMissing = foundMissing
            || issue.code == "native_source.state_identity_missing";
    }
    DiagnosticBag mixedIssues;
    std::vector<NativeSourceBinding> mixed;
    const bool acceptedMixed = ParseLayout(
        R"(source_layout = {
            binding = {
                name = sample.history
                pattern = sample/**/*.txt
                content_type = sample.history
                state = {
                    subject_type = sample.actor
                    identity_component = sample.identity
                    identity_field = code
                    identity_source_field = subject
                    identity_prefix_bytes = 3
                    date_format = ymd_dots
                }
            }
        })",
        mixed, mixedIssues
    );
    return foundDuplicate && foundMissing && !acceptedMixed
        && mixedIssues.HasErrors();
}

bool TestCorpus(bool listRecovered)
{
    const std::filesystem::path root = "Dillen-Game/history/countries";
    TemplateRegistry layoutTemplates;
    ParserRegistry layoutParsers;
    FileCatalog layoutCatalog;
    DiagnosticBag diagnostics;
    if (!RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers)
        || !layoutCatalog.AddLayer({
            1, "history", root, 0, {}, "history/countries", {}
        }))
    {
        return false;
    }
    layoutTemplates.Freeze();
    layoutParsers.Freeze();
    ParseWorkspace layoutWorkspace;
    if (!layoutCatalog.Build(layoutTemplates, diagnostics)
        || !layoutCatalog.Parse(
            layoutParsers, layoutWorkspace, diagnostics)
        || layoutWorkspace.files.size() != 1)
    {
        PrintDiagnostics(diagnostics);
        return false;
    }
    const auto* bindings = layoutWorkspace.files.front().result.artifact.As<
        std::vector<NativeSourceBinding>>();
    TemplateRegistry templates;
    ParserRegistry parsers;
    FileCatalog catalog;
    if (!bindings || bindings->size() != 2
        || !RegisterSourceLayoutFrontend(templates, parsers)
        || !RegisterNativeSourceBindings(
            *bindings, templates, parsers, diagnostics)
        || !catalog.AddLayer({
            1, "history", root, 0, {}, "history/countries", {}
        }))
    {
        return false;
    }
    templates.Freeze();
    parsers.Freeze();
    ParseWorkspace workspace;
    if (!catalog.Build(templates, diagnostics)
        || !catalog.Parse(parsers, workspace, diagnostics))
    {
        PrintDiagnostics(diagnostics);
        return false;
    }
    std::size_t total = 0;
    std::size_t structured = 0;
    std::size_t recovered = 0;
    std::size_t deferred = 0;
    std::size_t stateEntries = 0;
    bool foundChn = false;
    for (const ParsedFile& file : workspace.files)
    {
        const auto* document = file.result.artifact.As<
            std::shared_ptr<NativeSourceDocument>>();
        if (!document || !*document) continue;
        foundChn = foundChn || file.catalog.virtualPath
            == "history/countries/chn-hejian.txt";
        ++total;
        if ((*document)->structured)
        {
            if ((*document)->bindingName == "game.rebel_history")
            {
                if ((*document)->state || (*document)->stateLayout) return false;
                ++deferred;
                continue;
            }
            if (!(*document)->state) return false;
            ++structured;
            stateEntries += (*document)->state->entries.size();
        }
        else
        {
            if ((*document)->state
                || !(*document)->stateLayout
                || (*document)->structuralIssues.empty()) return false;
            ++recovered;
            if (listRecovered)
            {
                std::cout << file.catalog.virtualPath << ':'
                    << (*document)->structuralIssues.front()
                        .span.begin.line << '\t'
                    << (*document)->structuralIssues.front()
                        .message << '\n';
            }
        }
    }
    std::cout << "Country history: " << total << " documents, "
        << structured << " timelines, " << recovered
        << " token-only recoveries, " << stateEntries
        << " indexed entries\n";
    return total == 102 && structured == 100 && deferred == 2 && recovered == 0
        && foundChn && !diagnostics.HasErrors();
}

}

int main(int argc, char** argv)
{
    if (argc > 2 || (argc == 2
        && std::string_view(argv[1]) != "--all"))
    {
        std::cerr << "usage: native_state_timeline_probe [--all]\n";
        return 3;
    }
    if (!TestRecordTimelines())
    {
        std::cerr << "Record native state timelines failed\n";
        return 5;
    }
    if (!TestOrderedTimeline())
    {
        std::cerr << "Ordered native state timeline failed\n";
        return 1;
    }
    if (!TestDeclaredIdentityField())
    {
        std::cerr << "Declared native state identity failed\n";
        return 4;
    }
    if (!TestCorpus(argc == 2))
    {
        std::cerr << "Country history timeline corpus failed\n";
        return 2;
    }
    std::cout << "Native state timeline probe: passed\n";
    return 0;
}
