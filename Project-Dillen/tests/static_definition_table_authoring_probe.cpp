// Composition and the bulk form, end to end from real authoring text.
//
// static_definition_composition_probe pins the merge rule against directly
// constructed drafts. This one proves the rule survives the whole path an
// author actually takes -- `.dstatic` and `.dstatictable` sources, Package
// Ownership, Schema validation, Ruleset selection and the Runtime Compiler's
// reachability closure -- and, above all, that the bulk form did not cost the
// closure its meaning: a table of rows nothing selected must not ship.
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <string>

#include "authoring_pipeline.hpp"
#include "native_definition_binding.hpp"
#include "native_source_layout.hpp"
#include "diagnostic.hpp"
#include "file_catalog.hpp"
#include "parser_registry.hpp"
#include "resolver.hpp"
#include "template_registry.hpp"

namespace {

int failures = 0;

void Check(bool condition, const std::string& message)
{
    if (!condition)
    {
        std::cerr << "static Definition table authoring: " << message << '\n';
        ++failures;
    }
}

bool CheckNativeDefinitions()
{
    using namespace dillen;
    const std::filesystem::path root = "Project-Dillen/tests/fixtures/native_static_definition";
    parser::TemplateRegistry layoutTemplates;
    parser::ParserRegistry layoutParsers;
    parser::DiagnosticBag diagnostics;
    parser::FileCatalog layouts;
    parser::ParseWorkspace declarations;
    if (!parser::RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers)
        || !layouts.AddLayer({1, "native_static", root, 0, {}})) return false;
    layoutTemplates.Freeze();
    layoutParsers.Freeze();
    if (!layouts.Build(layoutTemplates, diagnostics)
        || !layouts.Parse(layoutParsers, declarations, diagnostics)) return false;
    authoring::AuthoringLaunchSelection selection;
    selection.root = {kernel::StableRulesetId("sample.static.root"), "sample.static.root", 1};
    authoring::AuthoringSession session(selection);
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    parser::Resolver resolver;
    if (!session.Register(templates, parsers, resolver)
        || !parser::RegisterSourceLayoutFrontend(templates, parsers)) return false;
    for (const auto& file : declarations.files)
    {
        const auto* bindings = file.result.artifact.As<std::vector<parser::NativeSourceBinding>>();
        if (!bindings || !parser::RegisterNativeSourceBindings(*bindings, templates, parsers, diagnostics)) return false;
    }
    templates.Freeze();
    parsers.Freeze();
    resolver.Freeze();
    parser::FileCatalog files;
    parser::ParseWorkspace workspace;
    if (!files.AddLayer({1, "native_static", root, 0, {}})
        || !files.Build(templates, diagnostics)
        || !files.Parse(parsers, workspace, diagnostics)
        || !resolver.Resolve(workspace, diagnostics))
    {
        for (const auto& diagnostic : diagnostics.All())
            std::cerr << parser::FormatDiagnostic(diagnostic) << '\n';
        return false;
    }
    const auto personType = kernel::StableStaticDefinitionTypeId("sample.static.person");
    const auto* person = session.StaticDefinitions().Find(personType, "sample.person.7");
    if (!person || session.StaticDefinitions().Size() != 5
        || session.RuntimeCatalog().StaticDefinitionCount() != 5
        || person->fields.at("label") != kernel::MechanismValue("final")
        || person->fields.at("number") != kernel::MechanismValue(2.5)
        || person->source.virtualPath != "people/a.txt"
        || person->source.line != 7) return false;
    const auto countryType = kernel::StableStaticDefinitionTypeId("sample.static.country");
    const auto* first = session.StaticDefinitions().Find(countryType, "sample.country.a");
    const auto* shared = session.StaticDefinitions().Find(countryType, "sample.country.shared");
    if (!first || !shared || first->id == shared->id
        || first->fields.at("path") != shared->fields.at("path")
        || first->fields.at("color") != shared->fields.at("color")
        || first->fields.at("names") != shared->fields.at("names")) return false;
    const auto actorType = kernel::StableEntityTypeId("sample.actor");
    const auto* actor = session.RuntimeCatalog().FindEntityDefinition(kernel::StableEntityDefinitionId(actorType, "sample.actor.a"));
    const auto* sharedActor = session.RuntimeCatalog().FindEntityDefinition(kernel::StableEntityDefinitionId(actorType, "sample.actor.shared"));
    const auto colour = session.RuntimeCatalog().ResolveComponentFieldSlot(kernel::StableComponentTypeId("sample.identity"), 1, "colour");
    if (!actor || !sharedActor || actor->id == sharedActor->id || !colour || session.InitialWorldPrograms().size() != 1) return false;
    const auto identity = std::find_if(actor->components.begin(), actor->components.end(), [](const auto& component)
        { return component.type == kernel::StableComponentTypeId("sample.identity"); });
    if (identity == actor->components.end() || identity->initialValues[colour->value] != kernel::MechanismValue(std::int64_t{0x010203})) return false;
    const auto profile = session.RuntimeCatalog().ResolveComponentFieldSlot(kernel::StableComponentTypeId("sample.identity"), 1, "profile");
    if (!profile || identity->initialValues[profile->value] != kernel::MechanismValue(
            kernel::MakeStaticDefinitionReference(first->type, first->id))) return false;
    const auto sharedIdentity = std::find_if(sharedActor->components.begin(), sharedActor->components.end(), [](const auto& component)
        { return component.type == kernel::StableComponentTypeId("sample.identity"); });
    if (sharedIdentity == sharedActor->components.end() || sharedIdentity->initialValues[profile->value] != kernel::MechanismValue(
            kernel::MakeStaticDefinitionReference(shared->type, shared->id))) return false;
    const auto& names = std::get<kernel::MechanismValue::List>(first->fields.at("names").data);
    if (names.size() != 2) return false;
    const auto& pool = std::get<kernel::MechanismValue::Object>(names[0].data);
    const auto& labels = std::get<kernel::MechanismValue::List>(pool.at("labels").data);
    if (pool.at("type") != kernel::MechanismValue("ALPHA") || labels.size() != 2 || labels[0] != labels[1]) return false;
    const auto& settings = std::get<kernel::MechanismValue::Object>(person->fields.at("settings").data);
    if (settings.at("enabled") != kernel::MechanismValue(true)) return false;
    const auto& adjustments = std::get<kernel::MechanismValue::List>(person->fields.at("adjustments").data);
    if (adjustments.size() != 3
        || std::get<kernel::MechanismValue::Object>(adjustments[0].data).at("first") != kernel::MechanismValue(0.5)
        || std::get<kernel::MechanismValue::Object>(adjustments[1].data).at("second") != kernel::MechanismValue(-0.25)
        || std::get<kernel::MechanismValue::Object>(adjustments[2].data).at("first") != kernel::MechanismValue(0.75)) return false;
    const auto* unique = session.StaticDefinitions().Find(personType, "sample.person.8");
    if (!unique || std::get<kernel::MechanismValue::List>(unique->fields.at("adjustments").data).size() != 1)
        return false;
    const auto checkBinding = [&](const std::string& body, const std::string& policy, const std::string& code)
    {
        parser::NativeSourceDocument document;
        document.source = parser::SourceBuffer(991, "invalid.txt", "invalid.txt", body);
        auto parsed = syntax::ParseStructuredText(document.source.Bytes(), 991);
        if (!parsed.Succeeded()) return false;
        document.structured = true;
        document.syntax = std::move(parsed.document);
        parser::NativeDefinitionLayout layout;
        layout.properties = {{"type", "sample.static.person"}, {"schema_version", "1"},
            {"item_path", "."}, {"name_prefix", "sample.person."}, {"duplicate_fields", policy}};
        layout.fields = {
            {{"target", "source_id"}, {"source", "key"}},
            {{"target", "adjustments"}, {"source", "field"}, {"source_field", "adjustment"}, {"repeat", "collect"}}
        };
        document.definitionLayouts.push_back(std::move(layout));
        parser::DiagnosticBag rejected;
        std::vector<authoring::BoundNativeDefinition> bound;
        const bool accepted = authoring::BindNativeDefinitions(document, session.StaticDefinitionSchemas(), bound, rejected);
        if (code.empty())
        {
            if (!accepted || rejected.HasErrors() || bound.size() != 1) return false;
            const auto& collected = std::get<kernel::MechanismValue::List>(bound.front().draft.definition.fields.at("adjustments").data);
            return collected.size() == 2
                && std::get<kernel::MechanismValue::Object>(collected[0].data).at("first") == kernel::MechanismValue(0.5)
                && std::get<kernel::MechanismValue::Object>(collected[1].data).at("second") == kernel::MechanismValue(-0.25);
        }
        if (accepted || !bound.empty()) return false;
        return std::any_of(rejected.All().begin(), rejected.All().end(),
            [&code](const auto& diagnostic) { return diagnostic.code == code && diagnostic.span.begin.source == 991; });
    };
    const std::string repeated = "7 = { label = x adjustment = { first = 0.5 } adjustment = { second = -0.25 } }";
    return checkBinding(repeated, "reject", {})
        && checkBinding(repeated, "last", {})
        && checkBinding("7 = { label = x unexpected = yes }", "last", "native_definition.field_unknown")
        && checkBinding("7 = { label = x label = y }", "reject", "native_definition.field_duplicate")
        && checkBinding("7 = { label = x number = nan }", "last", "native_definition.value_invalid")
        && checkBinding("7 = { label = x values = { wrong } }", "last", "native_definition.value_invalid")
        && checkBinding("7 = { label = x adjustment = { first = nan } }", "reject", "native_definition.value_invalid")
        && checkBinding("7 = { label = x adjustment = { unknown = 1 } }", "reject", "native_definition.field_unknown")
        && checkBinding("7 = { label = x adjustment = 1 }", "reject", "native_definition.value_invalid");
}

}

int main()
{
    using namespace dillen;

    const std::string rootName = "dillen.test.composition_root";
    authoring::AuthoringLaunchSelection selection;
    selection.root = {kernel::StableRulesetId(rootName), rootName, 1};
    authoring::AuthoringSession session(std::move(selection));

    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    parser::Resolver resolver;
    if (!session.Register(templates, parsers, resolver))
    {
        std::cerr << "registration failed\n";
        return 1;
    }
    templates.Freeze();
    parsers.Freeze();
    resolver.Freeze();

    parser::DiagnosticBag diagnostics;
    parser::FileCatalog files;
    if (!files.AddLayer({
            1,
            "dillen_static_composition_package",
            "Project-Dillen/tests/fixtures/dillen_static_composition",
            0,
            {}})
        || !files.Build(templates, diagnostics))
    {
        std::cerr << "source catalog failed\n";
        return 2;
    }
    // Both new source kinds have to be classified, or the rest of this probe
    // would be asserting over an empty world.
    Check(
        files.ActiveClassifiedFileCount() == 8,
        "expected 8 classified files, got "
            + std::to_string(files.ActiveClassifiedFileCount())
    );

    parser::ParseWorkspace workspace;
    if (!files.Parse(parsers, workspace, diagnostics)
        || !resolver.Resolve(workspace, diagnostics))
    {
        for (const parser::Diagnostic& diagnostic : diagnostics.All())
        {
            std::cerr << parser::FormatDiagnostic(diagnostic) << '\n';
        }
        std::cerr << "authoring pipeline failed\n";
        return 3;
    }

    const kernel::StaticDefinitionTypeId regionType =
        kernel::StableStaticDefinitionTypeId("dillen.test.region");
    const kernel::StaticDefinitionTypeId terrainType =
        kernel::StableStaticDefinitionTypeId("dillen.test.terrain");
    const kernel::StaticDefinitionRegistry& registry =
        session.StaticDefinitions();

    // --- the bulk form produced independent Definitions --------------------
    for (const std::string& name : {
             std::string("dillen.test.region_alpha"),
             std::string("dillen.test.region_beta"),
             std::string("dillen.test.region_gamma")})
    {
        Check(
            registry.Find(regionType, name) != nullptr,
            "table row did not become a Definition: " + name
        );
    }
    for (const std::string& name : {
             std::string("dillen.test.terrain_plains"),
             std::string("dillen.test.terrain_hills"),
             std::string("dillen.test.terrain_marsh")})
    {
        Check(
            registry.Find(terrainType, name) != nullptr,
            "terrain row did not become a Definition: " + name
        );
    }

    // --- the abstract template is not a Definition -------------------------
    Check(
        registry.Find(regionType, "dillen.test.region_base") == nullptr,
        "the abstract template reached the Registry"
    );

    // --- composition applied to a table row --------------------------------
    const kernel::StaticDefinition* alpha = registry.Find(
        regionType,
        "dillen.test.region_alpha"
    );
    if (alpha != nullptr)
    {
        const auto field = [alpha](const std::string& name)
            -> const kernel::MechanismValue*
        {
            const auto iterator = alpha->fields.find(name);
            return iterator == alpha->fields.end() ? nullptr
                                                   : &iterator->second;
        };
        const kernel::MechanismValue* tier = field("tier");
        Check(
            tier != nullptr
                && std::get_if<std::string>(&tier->data) != nullptr
                && *std::get_if<std::string>(&tier->data) == "rim",
            "a row did not inherit the base's tier"
        );
        const kernel::MechanismValue* label = field("label");
        Check(
            label != nullptr
                && std::get_if<std::string>(&label->data) != nullptr
                && *std::get_if<std::string>(&label->data) == "Alpha region",
            "a row's own column did not land"
        );
        const kernel::MechanismValue* weight = field("weight");
        Check(
            weight != nullptr
                && std::get_if<std::int64_t>(&weight->data) != nullptr
                && *std::get_if<std::int64_t>(&weight->data) == 3,
            "a row's integer column did not land as an integer"
        );
        // The reference column resolved to a real Definition of the declared
        // type, rather than being left as a string that happens to look like
        // a name.
        const kernel::MechanismValue* terrain = field("terrain");
        const auto* reference = terrain == nullptr
            ? nullptr
            : std::get_if<kernel::MechanismReference>(&terrain->data);
        Check(
            reference != nullptr
                && registry.Resolve(*reference) != nullptr
                && registry.Resolve(*reference)->canonicalName
                    == "dillen.test.terrain_plains",
            "a reference column did not resolve to its Definition"
        );
        const kernel::MechanismValue* metadata = field("metadata");
        const auto* metadataObject = metadata == nullptr
            ? nullptr
            : std::get_if<kernel::MechanismValue::Object>(&metadata->data);
        Check(
            metadataObject != nullptr
                && metadataObject->find("aliases") != metadataObject->end(),
            "a row did not inherit the base's object field"
        );
        // The fixed-arity list column: three row items became one list of
        // three, in the order written. Without this the batch form could not
        // carry a structured value at all, and homogeneous data with one
        // would be stuck at one file per entry.
        const kernel::MechanismValue* tint = field("tint");
        const auto* tintList = tint == nullptr
            ? nullptr
            : std::get_if<kernel::MechanismValue::List>(&tint->data);
        Check(
            tintList != nullptr && tintList->size() == 3u,
            "a list_size column did not assemble three items into a list"
        );
        if (tintList != nullptr && tintList->size() == 3u)
        {
            const auto component = [&](std::size_t at)
            {
                const auto* whole =
                    std::get_if<std::int64_t>(&(*tintList)[at].data);
                return whole == nullptr ? -1 : static_cast<int>(*whole);
            };
            Check(
                component(0) == 62
                    && component(1) == 122
                    && component(2) == 189,
                "a list_size column did not preserve its items in order"
            );
        }
    }
    else
    {
        Check(false, "the alpha row is missing");
    }

    // --- whole-field replacement, through real authoring text --------------
    const kernel::StaticDefinition* special = registry.Find(
        regionType,
        "dillen.test.region_special"
    );
    if (special != nullptr)
    {
        const auto metadata = special->fields.find("metadata");
        const auto* object = metadata == special->fields.end()
            ? nullptr
            : std::get_if<kernel::MechanismValue::Object>(
                &metadata->second.data);
        Check(
            object != nullptr
                && object->find("aliases") == object->end(),
            "redeclaring an object field kept a key from the base, so the "
            "merge is no longer whole-field replacement"
        );
        const auto priority = object == nullptr
            ? nullptr
            : &object->find("priority")->second;
        Check(
            object != nullptr
                && object->find("priority") != object->end()
                && std::get_if<std::int64_t>(&priority->data) != nullptr
                && *std::get_if<std::int64_t>(&priority->data) == 9,
            "the replacing object did not keep its own value"
        );
    }
    else
    {
        Check(false, "the extends-form Definition is missing");
    }

    // --- the closure still prunes -----------------------------------------
    //
    // This is the whole reason the bulk form is a file-format compaction and
    // not a grouping: the Ruleset asked for alpha and special. beta and gamma
    // came from the same table and must not be in the build; plains is
    // reachable through alpha's reference and must be.
    const kernel::FrozenRuntimeCatalog& catalog = session.RuntimeCatalog();
    const auto inCatalog = [&catalog](
        kernel::StaticDefinitionTypeId type,
        const std::string& name)
    {
        return catalog.FindStaticDefinition(
            kernel::StableStaticDefinitionId(type, name)) != nullptr;
    };
    Check(
        inCatalog(regionType, "dillen.test.region_alpha"),
        "a selected row is missing from the Frozen Runtime Catalog"
    );
    Check(
        inCatalog(regionType, "dillen.test.region_special"),
        "a selected Definition is missing from the Frozen Runtime Catalog"
    );
    Check(
        inCatalog(terrainType, "dillen.test.terrain_plains"),
        "a Definition reached through a reference column was pruned"
    );
    Check(
        !inCatalog(regionType, "dillen.test.region_beta")
            && !inCatalog(regionType, "dillen.test.region_gamma"),
        "an unselected table row entered the build, so the bulk form broke "
        "closure pruning"
    );
    Check(
        !inCatalog(terrainType, "dillen.test.terrain_marsh"),
        "an unreferenced terrain row entered the build"
    );
    Check(
        !inCatalog(regionType, "dillen.test.region_base"),
        "the abstract template entered the build"
    );

    Check(CheckNativeDefinitions(), "native static binding or explicit override order failed");
    if (failures != 0)
    {
        std::cerr << "static Definition table authoring: " << failures
                  << " check(s) failed\n";
        return 4;
    }
    std::cout << "static Definition table authoring: passed\n";
    return 0;
}
