// Composition and the bulk form, end to end from real authoring text.
//
// static_definition_composition_probe pins the merge rule against directly
// constructed drafts. This one proves the rule survives the whole path an
// author actually takes -- `.dstatic` and `.dstatictable` sources, Package
// Ownership, Schema validation, Ruleset selection and the Runtime Compiler's
// reachability closure -- and, above all, that the bulk form did not cost the
// closure its meaning: a table of rows nothing selected must not ship.
#include <filesystem>
#include <iostream>
#include <string>

#include "authoring_pipeline.hpp"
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

    if (failures != 0)
    {
        std::cerr << "static Definition table authoring: " << failures
                  << " check(s) failed\n";
        return 4;
    }
    std::cout << "static Definition table authoring: passed\n";
    return 0;
}
