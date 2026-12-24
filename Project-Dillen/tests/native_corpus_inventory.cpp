#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "file_catalog.hpp"
#include "native_source_layout.hpp"
#include "native_semantic_binding.hpp"

namespace {

using namespace dillen;

struct Occurrence
{
    std::size_t count = 0;
    std::size_t declared = 0;
    std::string example;
};

struct BindingCount
{
    std::size_t documents = 0;
    std::size_t recovered = 0;
    std::size_t interactions = 0;
};

struct FieldBindingCount
{
    std::size_t count = 0;
    std::size_t bound = 0;
};

using InventoryKey = std::tuple<std::string, std::string, std::string>;
using Inventory = std::map<InventoryKey, Occurrence>;

std::string Lower(std::string_view value)
{
    std::string normalized(value);
    std::transform(
        normalized.begin(), normalized.end(), normalized.begin(),
        [](unsigned char character)
        {
            return static_cast<char>(std::tolower(character));
        }
    );
    return normalized;
}

std::string AuditKey(std::string_view value)
{
    if (std::all_of(value.begin(), value.end(), [](unsigned char character) {
        return character >= 32 && character < 127;
    })) return std::string(value);
    constexpr char digits[] = "0123456789abcdef";
    std::string encoded = "hex:";
    for (const unsigned char character : value)
    {
        encoded += digits[character >> 4];
        encoded += digits[character & 15];
    }
    return encoded;
}

bool Declared(
    const parser::NativeSourceDocument& document,
    std::string_view category,
    std::string_view name
)
{
    if (category == "choice_data"
        || category == "choice_data_nested"
        || category == "interaction_data") return false;
    const bool predicate = category == "predicate";
    for (const parser::NativeOperatorDeclaration& declaration
        : document.Operators())
    {
        if (Lower(declaration.name) != Lower(name)) continue;
        if (predicate)
        {
            if (declaration.role == "predicate"
                || declaration.role == "predicate_scope") return true;
        }
        else if (declaration.role == "effect"
            || declaration.role == "effect_scope"
            || declaration.role == "effect_filter")
        {
            return true;
        }
    }
    return false;
}

void Record(
    Inventory& inventory,
    const parser::NativeSourceDocument& document,
    std::string_view category,
    const syntax::Entry& entry,
    std::string_view path
)
{
    if (!entry.key) return;
    const std::string shape = !entry.value ? "missing"
        : entry.value->kind == syntax::NodeKind::Block ? "block" : "scalar";
    Occurrence& occurrence = inventory[{
        std::string(category), Lower(entry.key->text), shape
    }];
    ++occurrence.count;
    occurrence.declared += Declared(
        document, category, entry.key->text
    );
    if (occurrence.example.empty())
    {
        occurrence.example = std::string(path) + ":"
            + std::to_string(entry.key->span.begin.line);
    }
}

void RecordPredicate(
    Inventory& inventory,
    const parser::NativeSourceDocument& document,
    const parser::NativePredicate& predicate,
    std::string_view path
)
{
    if (predicate.kind == parser::NativePredicateKind::Atom
        && predicate.entry)
    {
        Record(inventory, document, "predicate", *predicate.entry, path);
    }
    for (const parser::NativePredicate& child : predicate.children)
    {
        RecordPredicate(inventory, document, child, path);
    }
}

void RecordEffectEntries(
    Inventory& inventory,
    const parser::NativeSourceDocument& document,
    const syntax::Node& block,
    std::string_view category,
    std::string_view path,
    std::size_t depth,
    const std::vector<std::string>* dataFields = nullptr,
    std::vector<std::string>* records = nullptr,
    std::string parent = {},
    std::string_view interaction = {}
)
{
    if (block.kind != syntax::NodeKind::Block || depth > 64) return;
    for (const syntax::Entry& entry : block.entries)
    {
        const bool data = entry.key && dataFields
            && std::any_of(
                dataFields->begin(), dataFields->end(),
                [&entry](const std::string& field)
                {
                    return Lower(field) == Lower(entry.key->text);
                }
            );
        const std::string_view entryCategory = data
            ? "choice_data" : category;
        Record(inventory, document, entryCategory, entry, path);
        if (records && entry.key && entryCategory != "choice_data" && entryCategory != "choice_data_nested")
        {
            std::ostringstream detail;
            detail << "effect_entry\t" << document.bindingName << '\t' << interaction << '\t' << entryCategory << '\t'
                << parent << '\t' << AuditKey(Lower(entry.key->text)) << '\t'
                << (!entry.value ? "missing" : entry.value->kind == syntax::NodeKind::Block ? "block" : "scalar") << '\t'
                << Declared(document, entryCategory, entry.key->text) << '\t' << path << ':' << entry.span.begin.line;
            records->push_back(detail.str());
        }
        if (entry.value && entry.value->kind == syntax::NodeKind::Block)
        {
            const std::string_view nestedCategory = data
                || category == "choice_data_nested"
                ? "choice_data_nested"
                : category == "effect_root" || category == "effect_nested"
                    ? "effect_nested" : "choice_nested";
            RecordEffectEntries(
                inventory, document, *entry.value, nestedCategory,
                path, depth + 1, nullptr, records,
                parent + "/" + (entry.key ? records ? AuditKey(Lower(entry.key->text)) : Lower(entry.key->text) : std::string{}), interaction
            );
        }
    }
}

syntax::Node CloneNode(const syntax::Node& source)
{
    syntax::Node output;
    output.kind = source.kind;
    output.scalar = source.scalar;
    output.span = source.span;
    for (const auto& entry : source.entries)
    {
        syntax::Entry copied;
        copied.key = entry.key;
        copied.relation = entry.relation;
        copied.span = entry.span;
        if (entry.value) copied.value = std::make_unique<syntax::Node>(CloneNode(*entry.value));
        output.entries.push_back(std::move(copied));
    }
    return output;
}

void AuditFieldBinding(
    const parser::NativeSourceDocument& document,
    const parser::NativeInteraction& interaction,
    const parser::NativeInteractionField& field,
    std::string_view path,
    std::map<std::string, FieldBindingCount>& counts,
    std::vector<std::string>& records,
    bool effectBody = false
)
{
    if (!field.entry || field.role == parser::NativeInteractionFieldRole::Data) return;
    const std::string role = effectBody ? "effect_body" : field.role == parser::NativeInteractionFieldRole::Predicate ? "predicate"
        : field.role == parser::NativeInteractionFieldRole::Effect ? "effect" : "choice";
    parser::NativeSourceDocument isolated;
    isolated.structured = true;
    isolated.bindingName = document.bindingName;
    isolated.contentType = document.contentType;
    isolated.SetOperators(document.SharedOperators());
    auto selected = interaction;
    selected.layout.identityNamespace.clear();
    selected.layout.commitPredicateFields.clear();
    selected.layout.unguardedInvocationField.clear();
    selected.fields = {field};
    selected.choices.clear();
    syntax::Entry effectEntry;
    if (effectBody)
    {
        effectEntry.key = field.entry->key;
        effectEntry.relation = field.entry->relation;
        effectEntry.span = field.entry->span;
        if (field.entry->value)
        {
            effectEntry.value = std::make_unique<syntax::Node>(CloneNode(*field.entry->value));
            auto data = interaction.choiceDataFields;
            data.emplace_back(interaction.layout.ChoiceIdentityKey());
            auto& entries = effectEntry.value->entries;
            entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const auto& entry) {
                return entry.key && std::any_of(data.begin(), data.end(), [&](const auto& name) {
                    return interaction.layout.caseInsensitive ? Lower(entry.key->text) == Lower(name) : entry.key->text == name;
                });
            }), entries.end());
        }
        selected.fields = {{parser::NativeInteractionFieldRole::Effect, &effectEntry, std::nullopt}};
    }
    isolated.interactions.push_back(std::move(selected));
    parser::DiagnosticBag diagnostics;
    std::vector<authoring::BoundNativeInteraction> bound;
    const bool accepted = authoring::BindNativeSourceDocument(isolated, bound, diagnostics);
    auto& count = counts[role];
    ++count.count;
    count.bound += accepted;
    std::ostringstream record;
    record << "field_binding\t" << document.bindingName << '\t' << interaction.identity << '\t' << role << '\t'
        << (field.entry->key ? field.entry->key->text : std::string_view{}) << '\t'
        << (accepted ? "bound" : "rejected") << '\t' << path << ':' << field.entry->span.begin.line
        << '\t' << diagnostics.All().size();
    records.push_back(record.str());
    for (const auto& diagnostic : diagnostics.All())
    {
        std::ostringstream detail;
        detail << "binding_diagnostic\t" << document.bindingName << '\t' << interaction.identity << '\t' << role << '\t'
            << diagnostic.code << '\t' << path << ':' << diagnostic.span.begin.line << '\t' << diagnostic.message;
        records.push_back(detail.str());
    }
}

bool AddGameLayers(parser::FileCatalog& catalog)
{
    const std::filesystem::path game = "Dillen-Game";
    return catalog.AddLayer({
        1, "events", game / "events", 0, {}, "events", {}
    }) && catalog.AddLayer({
        2, "decisions", game / "decisions", 0, {}, "decisions", {}
    });
}

void PrintDiagnostics(
    const parser::DiagnosticBag& diagnostics,
    const parser::ParseWorkspace& workspace
)
{
    for (const parser::Diagnostic& diagnostic : diagnostics.All())
    {
        std::string path;
        for (const parser::ParsedFile& file : workspace.files)
        {
            if (file.source && file.source->Id() == diagnostic.span.begin.source)
            {
                path = file.catalog.virtualPath;
                break;
            }
        }
        std::cerr << parser::FormatDiagnostic(diagnostic, path) << '\n';
    }
}

}

int main(int argc, char** argv)
{
    bool all = false;
    bool hexData = false;
    bool semanticFields = false;
    std::string bindingPrefix;
    bool exactBinding = false;
    std::string dataField;
    std::string choiceDataField;
    for (int index = 1; index < argc; ++index)
    {
        const std::string_view argument(argv[index]);
        if (argument == "--all" && !all) all = true;
        else if (argument == "--semantic-fields" && !semanticFields) semanticFields = true;
        else if (argument == "--hex-data" && !hexData) hexData = true;
        else if (argument == "--data-field" && dataField.empty() && index + 1 < argc)
        {
            dataField = Lower(argv[++index]);
            if (!dataField.empty() && dataField.front() != '-') continue;
            std::cerr << "Data field must be nonempty\n";
            return 1;
        }
        else if ((argument == "--binding-prefix" || argument == "--binding-exact") && bindingPrefix.empty() && index + 1 < argc)
        {
            exactBinding = argument == "--binding-exact";
            bindingPrefix = argv[++index];
            if (!bindingPrefix.empty() && bindingPrefix.front() != '-') continue;
            std::cerr << "Binding prefix must be nonempty\n";
            return 1;
        }
        else if (argument == "--choice-data-field" && choiceDataField.empty() && index + 1 < argc)
        {
            choiceDataField = Lower(argv[++index]);
            if (!choiceDataField.empty() && choiceDataField.front() != '-') continue;
            std::cerr << "Choice data field must be nonempty\n";
            return 1;
        }
        else
        {
            std::cerr << "Usage: native_corpus_inventory [--all] [--semantic-fields] [--hex-data] [--binding-prefix NAME | --binding-exact NAME] [--data-field NAME | --choice-data-field NAME]\n";
            return 1;
        }
    }
    if (!dataField.empty() && !choiceDataField.empty())
    {
        std::cerr << "Select either interaction data or choice data, not both\n";
        return 1;
    }
    parser::TemplateRegistry layoutTemplates;
    parser::ParserRegistry layoutParsers;
    parser::DiagnosticBag diagnostics;
    parser::ParseWorkspace layoutWorkspace;
    parser::FileCatalog layoutCatalog;
    if (!parser::RegisterSourceLayoutFrontend(
            layoutTemplates, layoutParsers)
        || !AddGameLayers(layoutCatalog)) return 2;
    layoutTemplates.Freeze();
    layoutParsers.Freeze();
    if (!layoutCatalog.Build(layoutTemplates, diagnostics)
        || !layoutCatalog.Parse(
            layoutParsers, layoutWorkspace, diagnostics))
    {
        PrintDiagnostics(diagnostics, layoutWorkspace);
        return 3;
    }
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    parser::FileCatalog catalog;
    if (!parser::RegisterSourceLayoutFrontend(templates, parsers)
        || !AddGameLayers(catalog)) return 4;
    std::vector<parser::NativeSourceBinding> nativeBindings;
    for (const parser::ParsedFile& file : layoutWorkspace.files)
    {
        const auto* bindings = file.result.artifact.As<
            std::vector<parser::NativeSourceBinding>>();
        if (!bindings)
        {
            PrintDiagnostics(diagnostics, layoutWorkspace);
            return 5;
        }
        nativeBindings.insert(nativeBindings.end(), bindings->begin(), bindings->end());
    }
    if (!parser::RegisterNativeSourceBindings(nativeBindings, templates, parsers, diagnostics))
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
    parser::ParseWorkspace workspace;
    if (!catalog.Parse(parsers, workspace, diagnostics)
        || diagnostics.HasErrors())
    {
        PrintDiagnostics(diagnostics, workspace);
        return 7;
    }
    Inventory inventory;
    std::map<std::string, Occurrence> dataValues;
    std::map<std::string, BindingCount> bindingCounts;
    std::size_t documents = 0;
    std::size_t interactions = 0;
    std::size_t recoveredFiles = 0;
    std::vector<std::string> recovered;
    std::map<std::string, FieldBindingCount> fieldBindingCounts;
    std::vector<std::string> fieldBindingRecords;
    for (const parser::ParsedFile& file : workspace.files)
    {
        const auto* value = file.result.artifact.As<
            std::shared_ptr<parser::NativeSourceDocument>>();
        if (!value || !*value) continue;
        const parser::NativeSourceDocument& document = **value;
        if (!bindingPrefix.empty() && document.bindingName != bindingPrefix
            && (exactBinding || document.bindingName.rfind(bindingPrefix + ".", 0) != 0)) continue;
        BindingCount& bindingCount = bindingCounts[document.bindingName];
        ++bindingCount.documents;
        ++documents;
        if (!document.structured)
        {
            ++recoveredFiles;
            ++bindingCount.recovered;
            for (const syntax::Diagnostic& issue : document.structuralIssues)
            {
                recovered.push_back(
                    file.catalog.virtualPath + ":"
                    + std::to_string(issue.span.begin.line) + "\t"
                    + issue.code + "\t" + issue.message
                );
            }
            continue;
        }
        for (const parser::NativeInteraction& interaction
            : document.interactions)
        {
            ++bindingCount.interactions;
            ++interactions;
            if (!choiceDataField.empty())
                for (const auto& choice : interaction.choices)
                    for (const auto& field : choice.fields)
                    {
                        if (field.role != parser::NativeInteractionFieldRole::Data || !field.entry) continue;
                        const auto& entry = *field.entry;
                        if (!entry.key || Lower(entry.key->text) != choiceDataField || !entry.relation
                            || *entry.relation != syntax::RelationOperator::Assign || !entry.value
                            || entry.value->kind != syntax::NodeKind::Scalar) continue;
                        const auto& scalar = entry.value->scalar;
                        const auto scalarValue = scalar.kind == syntax::TokenKind::QuotedString
                            ? syntax::DecodeQuotedString(scalar.text) : std::string(scalar.text);
                        auto& occurrence = dataValues[scalarValue];
                        ++occurrence.count;
                        if (occurrence.example.empty()) occurrence.example = file.catalog.virtualPath
                            + ":" + std::to_string(entry.key->span.begin.line);
                    }
            for (const parser::NativeInteractionField& field
                : interaction.fields)
            {
                if (semanticFields)
                {
                    AuditFieldBinding(document, interaction, field, file.catalog.virtualPath,
                        fieldBindingCounts, fieldBindingRecords);
                    if (field.role == parser::NativeInteractionFieldRole::Choice)
                        AuditFieldBinding(document, interaction, field, file.catalog.virtualPath,
                            fieldBindingCounts, fieldBindingRecords, true);
                }
                if (field.role == parser::NativeInteractionFieldRole::Predicate
                    && field.predicate)
                {
                    RecordPredicate(
                        inventory, document, *field.predicate,
                        file.catalog.virtualPath
                    );
                }
                else if (field.entry && field.entry->value
                    && (field.role
                            == parser::NativeInteractionFieldRole::Effect
                        || field.role
                            == parser::NativeInteractionFieldRole::Choice))
                {
                    auto choiceData = interaction.choiceDataFields;
                    if (!interaction.layout.choiceIdentityField.empty())
                        choiceData.emplace_back(interaction.layout.ChoiceIdentityKey());
                    RecordEffectEntries(
                        inventory, document, *field.entry->value,
                        field.role
                            == parser::NativeInteractionFieldRole::Effect
                            ? "effect_root" : "choice_root",
                        file.catalog.virtualPath, 0,
                        field.role
                            == parser::NativeInteractionFieldRole::Choice
                            ? &choiceData : nullptr, semanticFields ? &fieldBindingRecords : nullptr,
                        field.entry->key ? Lower(field.entry->key->text) : std::string{}, interaction.identity
                    );
                }
                else if (field.entry
                    && field.role == parser::NativeInteractionFieldRole::Data)
                {
                    const auto& entry = *field.entry;
                    if (!dataField.empty() && entry.key && Lower(entry.key->text) == dataField
                        && entry.relation && *entry.relation == syntax::RelationOperator::Assign
                        && entry.value && entry.value->kind == syntax::NodeKind::Scalar)
                    {
                        const auto& scalar = entry.value->scalar;
                        const auto scalarValue = scalar.kind == syntax::TokenKind::QuotedString
                            ? syntax::DecodeQuotedString(scalar.text) : std::string(scalar.text);
                        auto& occurrence = dataValues[scalarValue];
                        ++occurrence.count;
                        if (occurrence.example.empty()) occurrence.example = file.catalog.virtualPath
                            + ":" + std::to_string(entry.key->span.begin.line);
                    }
                    Record(
                        inventory, document, "interaction_data",
                        *field.entry, file.catalog.virtualPath
                    );
                }
            }
        }
    }
    if (!bindingPrefix.empty() && documents == 0)
    {
        std::cerr << "No native documents matched binding prefix: " << bindingPrefix << '\n';
        return 8;
    }
    std::cout << "documents\t" << documents << "\ninteractions\t"
              << interactions << "\nrecovered_files\t";
    std::cout << recoveredFiles << "\n";
    for (const auto& binding : bindingCounts)
    {
        std::cout << "binding\t" << binding.first << '\t'
                  << binding.second.documents << '\t'
                  << binding.second.recovered << '\t'
                  << binding.second.interactions << '\n';
    }
    for (const std::string& issue : recovered)
        std::cout << "recovery\t" << issue << '\n';
    if (semanticFields)
    {
        std::cout << "audit_stage\tnative_field_binding_only\tidentity_registration/schema_resolution/world_evaluation_not_checked\n";
        for (const auto& count : fieldBindingCounts)
            std::cout << "field_binding_summary\t" << count.first << '\t' << count.second.count << '\t' << count.second.bound << '\n';
        for (const auto& record : fieldBindingRecords) std::cout << record << '\n';
    }
    for (const auto& value : dataValues)
    {
        std::cout << "data_value\t" << (choiceDataField.empty() ? dataField : "choice." + choiceDataField) << '\t';
        if (hexData)
        {
            constexpr char digits[] = "0123456789abcdef";
            for (const unsigned char byte : value.first) std::cout << digits[byte >> 4] << digits[byte & 15];
        }
        else std::cout << value.first;
        std::cout << '\t' << value.second.count << '\t' << value.second.example << '\n';
    }
    std::map<std::string, std::vector<
        std::pair<InventoryKey, Occurrence>>> groups;
    for (const auto& item : inventory)
    {
        groups[std::get<0>(item.first)].push_back(item);
    }
    for (auto& group : groups)
    {
        std::sort(
            group.second.begin(), group.second.end(),
            [](const auto& left, const auto& right)
            {
                return left.second.count > right.second.count
                    || (left.second.count == right.second.count
                        && left.first < right.first);
            }
        );
        std::cout << "group\t" << group.first << "\t"
                  << group.second.size() << "\n";
        const std::size_t limit = all ? group.second.size()
            : std::min<std::size_t>(30, group.second.size());
        for (std::size_t index = 0; index < limit; ++index)
        {
            const auto& item = group.second[index];
            std::cout << "entry\t" << group.first << '\t'
                      << (semanticFields ? AuditKey(std::get<1>(item.first)) : std::get<1>(item.first)) << '\t'
                      << std::get<2>(item.first) << '\t'
                      << item.second.count << '\t'
                      << item.second.declared << '\t'
                      << item.second.example << '\n';
        }
    }
    return 0;
}
