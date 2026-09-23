#include <filesystem>
#include <iostream>

#include "authoring_pipeline.hpp"
#include "diagnostic.hpp"
#include "file_catalog.hpp"
#include "parser_registry.hpp"
#include "resolver.hpp"
#include "algorithm_execution_budget.hpp"
#include "query_binding.hpp"
#include "query_evaluator.hpp"
#include "template_registry.hpp"
#include "world_query_snapshot.hpp"

int main()
{
    using namespace dillen;

    const std::string rootName = "dillen.test.static_root";
    authoring::AuthoringLaunchSelection selection;
    selection.root = {
        kernel::StableRulesetId(rootName),
        rootName,
        1
    };
    authoring::AuthoringSession session(std::move(selection));

    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    parser::Resolver resolver;
    if (!session.Register(templates, parsers, resolver))
    {
        std::cerr << "static Definition Authoring registration failed\n";
        return 1;
    }
    templates.Freeze();
    parsers.Freeze();
    resolver.Freeze();

    parser::DiagnosticBag diagnostics;
    parser::FileCatalog files;
    if (!files.AddLayer({
            1,
            "dillen_static_definition_package",
            "Project-Dillen/tests/fixtures/dillen_static_definition",
            0,
            {}})
        || !files.Build(templates, diagnostics)
        || files.ActiveClassifiedFileCount() != 6)
    {
        std::cerr << "static Definition source catalog failed\n";
        return 2;
    }

    parser::ParseWorkspace workspace;
    if (!files.Parse(parsers, workspace, diagnostics)
        || !resolver.Resolve(workspace, diagnostics))
    {
        for (const parser::Diagnostic& diagnostic : diagnostics.All())
        {
            std::cerr << parser::FormatDiagnostic(diagnostic) << '\n';
        }
        std::cerr << "static Definition Authoring pipeline failed\n";
        return 3;
    }

    const kernel::StaticDefinitionTypeId documentType =
        kernel::StableStaticDefinitionTypeId("dillen.test.document");
    const kernel::StaticDefinitionId documentId =
        kernel::StableStaticDefinitionId(
            documentType,
            "dillen.test.first_document"
        );
    const kernel::StaticDefinition* document =
        session.StaticDefinitions().Find(documentId);
    const kernel::StaticDefinition* bundle =
        session.StaticDefinitions().Find(
            kernel::StableStaticDefinitionTypeId("dillen.test.bundle"),
            "dillen.test.default_bundle"
        );
    const kernel::FrozenRuntimeCatalog& catalog = session.RuntimeCatalog();
    const auto labelSlot = catalog.ResolveStaticDefinitionFieldSlot(
        documentId,
        "label"
    );
    if (diagnostics.HasErrors()
        || session.StaticDefinitionSchemas().Size() != 2
        || !session.StaticDefinitionSchemas().IsFrozen()
        || session.StaticDefinitions().Size() != 2
        || !session.StaticDefinitions().IsFrozen()
        || session.LockedPackages().Size() != 1
        || session.LockedSources().Size() != 6
        || !catalog.IsFrozen()
        || catalog.StaticDefinitionLayoutCount() != 2
        || catalog.StaticDefinitionCount() != 2
        || document == nullptr
        || bundle == nullptr
        || document->fields.at("enabled") != kernel::MechanismValue(true)
        || document->fields.at("mode") != kernel::MechanismValue("primary")
        || !labelSlot
        || catalog.FindStaticDefinitionValue(documentId, *labelSlot)
            == nullptr
        || *catalog.FindStaticDefinitionValue(documentId, *labelSlot)
            != kernel::MechanismValue("First document"))
    {
        std::cerr << "frozen static Definition Authoring result mismatch\n";
        return 4;
    }
    const auto& metadata = std::get<kernel::MechanismValue::Object>(
        document->fields.at("metadata").data
    );
    const auto& primary = std::get<kernel::MechanismReference>(
        bundle->fields.at("primary").data
    );
    if (metadata.at("priority")
            != kernel::MechanismValue(std::int64_t{1})
        || session.StaticDefinitions().Resolve(primary) != document)
    {
        std::cerr << "static Definition structured value mismatch\n";
        return 5;
    }

    kernel::QueryBindingDefinition queryDefinition;
    queryDefinition.subject = kernel::QuerySubjectKind::StaticDefinition;
    queryDefinition.staticDefinition = documentId;
    queryDefinition.field = "metadata";
    kernel::CompiledQueryBinding query;
    std::string queryMessage;
    if (!kernel::CompileQueryBinding(
            queryDefinition,
            catalog,
            query,
            queryMessage))
    {
        std::cerr << "static Definition Query compile failed: "
                  << queryMessage << '\n';
        return 6;
    }
    kernel::AlgorithmExecutionPolicy policy;
    runtime::AlgorithmExecutionBudget budget(policy);
    runtime::WorldQuerySnapshot emptyWorld;
    const runtime::QueryEvaluationResult queried =
        runtime::EvaluateQueryBinding(
            query,
            emptyWorld,
            catalog,
            {kernel::QuerySubjectKind::StaticDefinition, documentId.value},
            budget
        );
    if (!queried
        || queried.items.size() != 1
        || queried.valueKind != kernel::MechanismValueKind::Object
        || queried.items.front().value != document->fields.at("metadata"))
    {
        std::cerr << "typed static Definition Query result mismatch\n";
        return 7;
    }

    std::cout << "static Definition Authoring probe: passed\n";
    return 0;
}
