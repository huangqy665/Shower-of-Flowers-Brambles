#include <cstdint>
#include <iostream>
#include <memory>
#include <string>
#include <utility>

#include "static_definition_registry.hpp"

namespace {

using namespace dillen::kernel;

StaticDefinitionFieldSchema ScalarField(
    std::string name,
    MechanismValueKind kind,
    bool required = false
)
{
    StaticDefinitionFieldSchema field;
    field.name = std::move(name);
    field.value.kind = kind;
    field.required = required;
    return field;
}

StaticDefinition MakeDefinition(
    StaticDefinitionTypeId type,
    std::string name
)
{
    StaticDefinition definition;
    definition.type = type;
    definition.canonicalName = std::move(name);
    definition.id = StableStaticDefinitionId(
        type,
        definition.canonicalName
    );
    definition.schemaVersion = 1;
    definition.source.sourceName = "probe";
    definition.source.virtualPath = "tests/static_definition.dstatic";
    return definition;
}

}

int main()
{
    using namespace dillen::kernel;

    const StaticDefinitionTypeId documentType =
        StableStaticDefinitionTypeId("dillen.test.document");
    const StaticDefinitionTypeId bundleType =
        StableStaticDefinitionTypeId("dillen.test.bundle");
    if (documentType == StaticDefinitionTypeId{}
        || documentType.value
            == StableMechanismTypeId("dillen.test.document").value)
    {
        std::cerr << "static Definition identity domain mismatch\n";
        return 1;
    }

    StaticDefinitionSchema documentSchema;
    documentSchema.type = documentType;
    documentSchema.canonicalName = "dillen.test.document";
    documentSchema.version = 1;

    StaticDefinitionFieldSchema label = ScalarField(
        "label",
        MechanismValueKind::String,
        true
    );
    label.value.minimumSize = 1;
    documentSchema.fields.push_back(std::move(label));

    StaticDefinitionFieldSchema enabled = ScalarField(
        "enabled",
        MechanismValueKind::Boolean
    );
    enabled.defaultValue = MechanismValue(true);
    documentSchema.fields.push_back(std::move(enabled));

    StaticDefinitionFieldSchema mode = ScalarField(
        "mode",
        MechanismValueKind::String
    );
    mode.value.allowedValues = {"primary", "secondary"};
    mode.defaultValue = MechanismValue("primary");
    documentSchema.fields.push_back(std::move(mode));

    StaticDefinitionFieldSchema metadata;
    metadata.name = "metadata";
    metadata.value.kind = MechanismValueKind::Object;
    metadata.required = true;
    StaticDefinitionFieldSchema priority = ScalarField(
        "priority",
        MechanismValueKind::Integer
    );
    priority.value.minimumNumber = 0.0;
    priority.value.maximumNumber = 10.0;
    priority.defaultValue = MechanismValue(std::int64_t{1});
    metadata.value.objectFields.push_back(std::move(priority));
    StaticDefinitionFieldSchema aliases;
    aliases.name = "aliases";
    aliases.value.kind = MechanismValueKind::List;
    aliases.value.maximumSize = 3;
    aliases.value.listElement =
        std::make_unique<StaticDefinitionValueSchema>();
    aliases.value.listElement->kind = MechanismValueKind::String;
    metadata.value.objectFields.push_back(std::move(aliases));
    documentSchema.fields.push_back(std::move(metadata));

    StaticDefinitionSchema bundleSchema;
    bundleSchema.type = bundleType;
    bundleSchema.canonicalName = "dillen.test.bundle";
    bundleSchema.version = 1;
    StaticDefinitionFieldSchema primary = ScalarField(
        "primary",
        MechanismValueKind::Reference,
        true
    );
    primary.value.referenceType = documentType;
    bundleSchema.fields.push_back(std::move(primary));
    StaticDefinitionFieldSchema entries;
    entries.name = "entries";
    entries.required = true;
    entries.value.kind = MechanismValueKind::List;
    entries.value.minimumSize = 1;
    entries.value.listElement =
        std::make_unique<StaticDefinitionValueSchema>();
    entries.value.listElement->kind = MechanismValueKind::Reference;
    entries.value.listElement->referenceType = documentType;
    bundleSchema.fields.push_back(std::move(entries));

    StaticDefinitionSchemaRegistry schemas;
    StaticDefinitionSchema invalidSchema = documentSchema;
    invalidSchema.canonicalName = "Dillen.Test.Document";
    if (schemas.Register(std::move(invalidSchema))
            != StaticDefinitionSchemaRegisterResult::InvalidSchema
        || schemas.Register(documentSchema)
            != StaticDefinitionSchemaRegisterResult::Added
        || schemas.Register(documentSchema)
            != StaticDefinitionSchemaRegisterResult::DuplicateVersion
        || schemas.Register(bundleSchema)
            != StaticDefinitionSchemaRegisterResult::Added)
    {
        std::cerr << "static Definition Schema registration mismatch\n";
        return 2;
    }

    StaticDefinitionRegistry definitions;
    StaticDefinition premature = MakeDefinition(
        documentType,
        "dillen.test.first_document"
    );
    if (definitions.Declare(premature, schemas)
        != StaticDefinitionDeclareResult::SchemasNotFrozen)
    {
        std::cerr << "static Definition Schema freeze barrier mismatch\n";
        return 3;
    }

    schemas.Freeze();
    if (schemas.Size() != 2
        || schemas.Latest(documentType) == nullptr
        || schemas.Find("dillen.test.document", 1) == nullptr)
    {
        std::cerr << "frozen static Definition Schema lookup mismatch\n";
        return 4;
    }

    StaticDefinition missingField = MakeDefinition(
        documentType,
        "dillen.test.missing_field"
    );
    missingField.fields["label"] = MechanismValue("missing metadata");
    if (definitions.Declare(std::move(missingField), schemas)
        != StaticDefinitionDeclareResult::RequiredFieldMissing)
    {
        std::cerr << "required static Definition field was accepted\n";
        return 5;
    }

    StaticDefinition unknownField = MakeDefinition(
        documentType,
        "dillen.test.unknown_field"
    );
    unknownField.fields["label"] = MechanismValue("unknown");
    unknownField.fields["metadata"] = MechanismValue(
        MechanismValue::Object{}
    );
    unknownField.fields["undeclared"] = MechanismValue(true);
    if (definitions.Declare(std::move(unknownField), schemas)
        != StaticDefinitionDeclareResult::UnknownField)
    {
        std::cerr << "unknown static Definition field was accepted\n";
        return 6;
    }

    StaticDefinition invalidNested = MakeDefinition(
        documentType,
        "dillen.test.invalid_nested"
    );
    invalidNested.fields["label"] = MechanismValue("invalid nested");
    invalidNested.fields["metadata"] = MechanismValue(
        MechanismValue::Object{{
            "aliases",
            MechanismValue(MechanismValue::List{
                MechanismValue(std::int64_t{7})
            })
        }}
    );
    if (definitions.Declare(std::move(invalidNested), schemas)
        != StaticDefinitionDeclareResult::FieldValueInvalid)
    {
        std::cerr << "typed static Definition collection was not enforced\n";
        return 7;
    }

    StaticDefinition invalidSymbol = MakeDefinition(
        documentType,
        "dillen.test.invalid_symbol"
    );
    invalidSymbol.fields["label"] = MechanismValue("invalid symbol");
    invalidSymbol.fields["mode"] = MechanismValue("undeclared");
    invalidSymbol.fields["metadata"] = MechanismValue(
        MechanismValue::Object{}
    );
    if (definitions.Declare(std::move(invalidSymbol), schemas)
        != StaticDefinitionDeclareResult::FieldValueInvalid)
    {
        std::cerr << "static Definition symbol constraint was not enforced\n";
        return 8;
    }

    const StaticDefinitionId documentId = StableStaticDefinitionId(
        documentType,
        "dillen.test.first_document"
    );
    StaticDefinition bundle = MakeDefinition(
        bundleType,
        "dillen.test.default_bundle"
    );
    const MechanismReference forwardReference =
        MakeStaticDefinitionReference(documentType, documentId);
    bundle.fields["primary"] = MechanismValue(forwardReference);
    bundle.fields["entries"] = MechanismValue(MechanismValue::List{
        MechanismValue(forwardReference)
    });
    if (forwardReference.kind != MechanismReferenceKind::StaticDefinition
        || definitions.Declare(bundle, schemas)
            != StaticDefinitionDeclareResult::Added
        || definitions.Declare(bundle, schemas)
            != StaticDefinitionDeclareResult::DuplicateDefinition)
    {
        std::cerr << "static Definition declaration mismatch\n";
        return 9;
    }

    StaticDefinitionFreezeReport freezeReport;
    if (definitions.Freeze(freezeReport)
        || freezeReport.issues.size() != 2
        || freezeReport.issues.front().code
            != StaticDefinitionFreezeIssueCode::ReferenceMissing)
    {
        std::cerr << "unresolved static Definition reference was accepted\n";
        return 10;
    }

    StaticDefinition document = MakeDefinition(
        documentType,
        "dillen.test.first_document"
    );
    document.fields["label"] = MechanismValue("First document");
    document.fields["metadata"] = MechanismValue(
        MechanismValue::Object{{
            "aliases",
            MechanismValue(MechanismValue::List{
                MechanismValue("first"),
                MechanismValue("primary")
            })
        }}
    );
    if (definitions.Declare(std::move(document), schemas)
            != StaticDefinitionDeclareResult::Added
        || !definitions.Freeze(freezeReport)
        || !definitions.IsFrozen())
    {
        std::cerr << "static Definition forward reference did not resolve\n";
        return 11;
    }

    const StaticDefinition* stored = definitions.Find(
        documentType,
        "dillen.test.first_document"
    );
    if (stored == nullptr
        || stored->fields.at("enabled") != MechanismValue(true))
    {
        std::cerr << "static Definition default was not materialized\n";
        return 12;
    }
    const auto& storedMetadata = std::get<MechanismValue::Object>(
        stored->fields.at("metadata").data
    );
    if (storedMetadata.at("priority")
            != MechanismValue(std::int64_t{1})
        || definitions.Resolve(forwardReference) != stored
        || definitions.Declare(*stored, schemas)
            != StaticDefinitionDeclareResult::Frozen)
    {
        std::cerr << "frozen static Definition lookup mismatch\n";
        return 13;
    }

    std::cout << "static Definition registry probe: passed\n";
    return 0;
}
