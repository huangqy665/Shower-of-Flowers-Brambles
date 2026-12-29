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
#include <memory>
#include <iostream>
#include <string>

#include "authoring_pipeline.hpp"
#include "authoring_parser.hpp"
#include "native_definition_binding.hpp"
#include "source_identity.hpp"
#include "native_source_layout.hpp"
#include "delimited_source.hpp"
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

bool CheckStaticRelations()
{
    using namespace dillen;
    parser::DiagnosticBag diagnostics;
    const parser::SourceBuffer schemaSource(995, "static/schemas/groups.ddefschema", "groups.ddefschema", R"(
        static_definition_schema = { name = sample.group version = 1 fields = {
            field = { name = key kind = string required = yes }
            field = { name = members kind = list required = yes element = { kind = integer } }
        } }
    )");
    parser::ParserCursor schemaCursor(schemaSource, diagnostics);
    parser::ParseArtifact schemaArtifact;
    if (!authoring::ParseStaticDefinitionSchema(schemaCursor, schemaArtifact)) return false;
    const auto* schema = schemaArtifact.As<authoring::StaticDefinitionSchemaDocument>();
    const parser::SourceBuffer tableSource(996, "relations/definitions/groups.drelationtable", "groups.drelationtable", R"(
        relation_table = {
            relation = sample.member schema_version = 1 name_prefix = sample.membership.
            source_entity_type = sample.group target_entity_type = sample.item
            source_prefix = sample.group. target_prefix = sample.item.
            source_static_type = sample.group source_schema_version = 1 source_static_package = sample.content
            identity_field = key members_field = members source_identity_encoding = escaped
        }
    )");
    parser::ParserCursor tableCursor(tableSource, diagnostics);
    parser::ParseArtifact tableArtifact;
    if (!schema || !authoring::ParseRelationTable(tableCursor, tableArtifact)) return false;
    const auto* table = tableArtifact.As<authoring::RelationTableDocument>();
    if (!table || !table->staticSource) return false;
    using Value = kernel::MechanismValue;
    kernel::StaticDefinition first;
    first.type = schema->value.type;
    first.schemaVersion = 1;
    first.fields = {{"key", Value("first:marked")}, {"members", Value(Value::List{
        Value(std::int64_t{1}), Value(std::int64_t{1}), Value(std::int64_t{2})})}};
    auto second = first;
    second.fields["key"] = Value("second");
    second.fields["members"] = Value(Value::List{Value(std::int64_t{2})});
    auto empty = first;
    empty.fields["key"] = Value("empty");
    empty.fields["members"] = Value(Value::List{});
    std::vector<kernel::RelationDefinition> relations;
    if (!authoring::BindStaticRelationTable(*table->staticSource, {&first, &second, &empty}, schema->value, relations, diagnostics)
        || relations.size() != 3 || diagnostics.HasErrors()) return false;
    if (relations.front().source != kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("sample.group"),
            "sample.group.first:3amarked")) return false;
    const auto target = kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("sample.item"), "sample.item.2");
    if (std::count_if(relations.begin(), relations.end(), [target](const auto& relation) { return relation.target == target; }) != 2)
        return false;
    const auto bad = [&](const std::vector<const kernel::StaticDefinition*>& definitions)
    {
        parser::DiagnosticBag rejected;
        return !authoring::BindStaticRelationTable(*table->staticSource, definitions, schema->value, relations, rejected)
            && relations.empty() && rejected.HasErrors();
    };
    if (!bad({&first, &first})) return false;
    auto merged = *table->staticSource;
    merged.repeatedSources = "merge";
    if (!authoring::BindStaticRelationTable(merged, {&first, &first, &second}, schema->value, relations, diagnostics)
        || relations.size() != 3) return false;
    merged.matchField = "key";
    merged.matchValue = "first:marked";
    if (!authoring::BindStaticRelationTable(merged, {&first, &first, &second}, schema->value, relations, diagnostics)
        || relations.size() != 2) return false;
    first.fields["members"] = Value(Value::List{Value("invalid")});
    if (!bad({&first})) return false;
    first.fields.erase("members");
    return bad({&first});
}

bool CheckNestedNativeValues()
{
    using namespace dillen;
    using Value = kernel::MechanismValue;
    using Properties = std::map<std::string, std::string>;
    parser::DiagnosticBag diagnostics;
    const parser::SourceBuffer schemaSource(1001, "nested.ddefschema", "nested.ddefschema", R"(
        static_definition_schema = { name = sample.nested version = 1 fields = {
            field = { name = blocks kind = list element = { kind = object fields = {
                field = { name = any kind = list default = { list = {} } element = { kind = object fields = {
                    field = { name = all kind = list default = { list = {} } element = { kind = object fields = {
                        field = { name = label kind = string required = yes }
                        field = { name = value kind = integer default = 0 }
                    } } }
                    field = { name = caption kind = string }
                } } }
                field = { name = enabled kind = boolean default = no }
                field = { name = label kind = string }
            } } }
            field = { name = legacy kind = object fields = {
                field = { name = numbers kind = list element = { kind = integer } }
                field = { name = raw kind = string }
            } }
        } }
    )");
    parser::ParserCursor cursor(schemaSource, diagnostics);
    parser::ParseArtifact artifact;
    if (!authoring::ParseStaticDefinitionSchema(cursor, artifact)) return false;
    const auto* schema = artifact.As<authoring::StaticDefinitionSchemaDocument>();
    kernel::StaticDefinitionSchemaRegistry schemas;
    if (!schema || schemas.Register(schema->value) != kernel::StaticDefinitionSchemaRegisterResult::Added) return false;
    schemas.Freeze();
    const auto bind = [&](const std::string& body, const Properties& options,
        const std::string& duplicatePolicy, const std::string& error,
        std::vector<authoring::BoundNativeDefinition>& bound)
    {
        parser::NativeSourceDocument document;
        document.source = std::make_shared<const parser::SourceBuffer>(1002, "nested.txt", "nested.txt", body);
        auto parsed = syntax::ParseStructuredText(document.source->Bytes(), 1002);
        if (!parsed.Succeeded()) return false;
        document.structured = true;
        document.syntax = std::move(parsed.document);
        parser::NativeDefinitionLayout layout;
        layout.declarationSpan.begin.source = 1002;
        layout.properties = {{"type", "sample.nested"}, {"schema_version", "1"},
            {"item_path", "."}, {"name_prefix", "sample.nested."}, {"duplicate_fields", duplicatePolicy}};
        Properties mapping = {{"target", "blocks"}, {"source", "field"},
            {"source_field", "block"}, {"repeat", "collect"}};
        mapping.insert(options.begin(), options.end());
        layout.fields.push_back(std::move(mapping));
        document.definitionLayouts.push_back(std::move(layout));
        parser::DiagnosticBag result;
        const bool accepted = authoring::BindNativeDefinitions(document, schemas, bound, result);
        if (error.empty()) return accepted && !result.HasErrors() && bound.size() == 1;
        return !accepted && bound.empty()
            && std::any_of(result.All().begin(), result.All().end(), [&](const auto& diagnostic)
            { return diagnostic.code == error && diagnostic.span.begin.source == 1002; });
    };
    const Properties options = {{"key_case", "lower_ascii"}, {"nested_repeat", "collect"}};
    const std::string source = R"(first = {
        block = {
            ANY = { ALL = { label = FIRST value = 1 } ALL = { label = second value = 2 } caption = MiXeD }
            aNy = { ALL = { label = third value = 3 } }
            enabled = yes label = KeepCase
        }
        block = { ANY = {} }
        legacy = { numbers = { 4 5 } raw = KEEP }
    })";
    const Value firstAll(Value::Object{{"label", Value("FIRST")}, {"value", Value(std::int64_t{1})}});
    const Value secondAll(Value::Object{{"label", Value("second")}, {"value", Value(std::int64_t{2})}});
    const Value thirdAll(Value::Object{{"label", Value("third")}, {"value", Value(std::int64_t{3})}});
    const Value firstBlock(Value::Object{
        {"any", Value(Value::List{
            Value(Value::Object{{"all", Value(Value::List{firstAll, secondAll})}, {"caption", Value("MiXeD")}}),
            Value(Value::Object{{"all", Value(Value::List{thirdAll})}})})},
        {"enabled", Value(true)}, {"label", Value("KeepCase")}});
    const Value secondBlock(Value::Object{
        {"any", Value(Value::List{Value(Value::Object{{"all", Value(Value::List{})}})})},
        {"enabled", Value(false)}});
    std::vector<authoring::BoundNativeDefinition> bound;
    for (const std::string policy : {"reject", "first", "last"})
    {
        if (!bind(source, options, policy, {}, bound)
            || bound.front().draft.definition.fields.at("blocks") != Value(Value::List{firstBlock, secondBlock})
            || bound.front().draft.definition.fields.at("legacy") != Value(Value::Object{
                {"numbers", Value(Value::List{Value(std::int64_t{4}), Value(std::int64_t{5})})}, {"raw", Value("KEEP")}}))
            return false;
    }
    if (!bind("first = { block = { label = One LABEL = Two } }", options, "first", {}, bound)
        || std::get<Value::Object>(std::get<Value::List>(bound.front().draft.definition.fields.at("blocks").data).front().data)
            .at("label") != Value("One")) return false;
    if (!bind("first = { block = { label = One LABEL = Two } }", options, "last", {}, bound)
        || std::get<Value::Object>(std::get<Value::List>(bound.front().draft.definition.fields.at("blocks").data).front().data)
            .at("label") != Value("Two")) return false;
    const std::string repeated = "first = { block = { any = { all = { label = x } all = { label = y } } } }";
    return bind(repeated, options, "reject", {}, bound)
        && bind("first = { block = { ANY = {} } }", {{"nested_repeat", "collect"}}, "reject",
            "native_definition.field_unknown", bound)
        && bind(repeated, {{"key_case", "lower_ascii"}}, "reject", "native_definition.value_invalid", bound)
        && bind("first = { block = { label = One LABEL = Two } }", options, "reject",
            "native_definition.value_invalid", bound)
        && bind("first = { block = { ANY = { unknown = yes } } }", options, "last",
            "native_definition.field_unknown", bound)
        && bind("first = { block = { ANY = { ALL = { value = 1 } } } }", options, "reject",
            "native_definition.value_invalid", bound)
        && bind("first = { block = { ANY = { ALL = { label = x value = wrong } } } }", options, "reject",
            "native_definition.value_invalid", bound)
        && bind("first = { block = {} legacy = { NUMBERS = { 1 } } }", options, "reject",
            "native_definition.field_unknown", bound)
        && bind("first = { block = {} }", {{"key_case", "upper"}}, "reject",
            "native_definition.layout_invalid", bound)
        && bind("first = { block = {} }", {{"nested_repeat", "merge"}}, "reject",
            "native_definition.layout_invalid", bound)
        && bind("first = { block = {} } second = { block = { ANY = { unknown = yes } } }", options, "reject",
            "native_definition.field_unknown", bound);
}

bool CheckDelimitedSource()
{
    using namespace dillen;
    std::deque<std::string> storage;
    auto parsed = parser::ParseDelimitedSource("# comment\r\nFrom;To;Kind;Note\r\n1;2;land;\"a;b\"\r\n1;3;sea;\"quote\"\"text\"\r\nEND\r\n", 999, ';', "END", storage);
    if (!parsed.Succeeded() || parsed.document.root.entries.size() != 2) return false;
    auto moved = std::move(storage);
    const auto& first = parsed.document.root.entries.front();
    if (!first.key || first.key->text != "3" || first.span.begin.line != 3 || first.value->entries.size() != 4
        || first.value->entries[0].value->scalar.text != "1"
        || first.value->entries[3].value->scalar.text != "a;b"
        || parsed.document.root.entries[1].value->entries[3].value->scalar.text != "quote\"text") return false;
    for (const std::string& invalid : {"A;A\n1;2", "A;B\n1", "A;B\n1;2;3",
            "A;B\n1;\"open", "A;B\n1;un\"quoted", "A;B\nEND\n1;2", "END"})
    {
        std::deque<std::string> rejectedStorage;
        if (parser::ParseDelimitedSource(invalid, 999, ';', "END", rejectedStorage).Succeeded()) return false;
    }
    return true;
}

bool CheckSelectedItems()
{
    using namespace dillen;
    if (authoring::EncodeSourceIdentity("A_\xc3\xb1", "escaped") != "a_:c3:b1"
        || authoring::EncodeSourceIdentity("A_:c3:b1", "escaped") != "a_:3ac3:3ab1"
        || authoring::ValidSourceIdentityEncoding("unknown")) return false;
    parser::DiagnosticBag diagnostics;
    const parser::SourceBuffer schemaSource(997, "items.ddefschema", "items.ddefschema", R"(
        static_definition_schema = { name = sample.items version = 1 fields = {
            field = { name = key kind = string required = yes }
            field = { name = members kind = list required = yes element = { kind = integer minimum_number = 1 } }
            field = { name = markers kind = list required = yes element = { kind = string } }
        } }
    )");
    parser::ParserCursor cursor(schemaSource, diagnostics);
    parser::ParseArtifact artifact;
    if (!authoring::ParseStaticDefinitionSchema(cursor, artifact)) return false;
    const auto* schema = artifact.As<authoring::StaticDefinitionSchemaDocument>();
    kernel::StaticDefinitionSchemaRegistry schemas;
    if (!schema || schemas.Register(schema->value) != kernel::StaticDefinitionSchemaRegisterResult::Added) return false;
    schemas.Freeze();
    const auto bind = [&](const std::string& body, const std::string& pattern, const std::string& code,
        const std::string& keySource = "key")
    {
        parser::NativeSourceDocument document;
        document.source = std::make_shared<const parser::SourceBuffer>(998, "items.txt", "items.txt", body);
        auto parsed = syntax::ParseStructuredText(document.source->Bytes(), 998);
        if (!parsed.Succeeded()) return false;
        document.structured = true;
        document.syntax = std::move(parsed.document);
        parser::NativeDefinitionLayout layout;
        layout.properties = {{"type", "sample.items"}, {"schema_version", "1"},
            {"item_path", "."}, {"name_prefix", "sample.items."}, {"duplicate_fields", "reject"},
            {"identity_encoding", "escaped"}};
        layout.fields = {
            {{"target", "key"}, {"source", keySource}},
            {{"target", "members"}, {"source", "items"}, {"item_pattern", "[0-9]+"}},
            {{"target", "markers"}, {"source", "items"}, {"item_pattern", pattern}}
        };
        document.definitionLayouts.push_back(std::move(layout));
        parser::DiagnosticBag result;
        std::vector<authoring::BoundNativeDefinition> bound;
        const bool accepted = authoring::BindNativeDefinitions(document, schemas, bound, result);
        if (!code.empty())
            return !accepted && bound.empty() && std::any_of(result.All().begin(), result.All().end(),
                [&](const auto& diagnostic) { return diagnostic.code == code; });
        using Value = kernel::MechanismValue;
        return accepted && !result.HasErrors() && bound.size() == 2
            && bound[0].sourceSpan.begin.source == 998
            && bound[0].draft.definition.canonicalName == "sample.items.first:3amarked"
            && bound[0].draft.definition.fields.at("key") == Value("FIRST:marked")
            && bound[0].draft.definition.fields.at("members") == Value(Value::List{
                Value(std::int64_t{1}), Value(std::int64_t{1}), Value(std::int64_t{2})})
            && bound[0].draft.definition.fields.at("markers") == Value(Value::List{Value("marked"), Value("priority")})
            && bound[1].draft.definition.fields.at("members") == Value(Value::List{})
            && bound[1].draft.definition.fields.at("markers") == Value(Value::List{});
    };
    return bind("FIRST:marked = { 1 marked 1 2 priority } empty = {}", "marked|priority", {})
        && bind("first = {}", "marked|priority", "native_definition.layout_invalid", "series_ordinal")
        && bind("first = { 1 unexpected }", "marked|priority", "native_definition.field_unknown")
        && bind("first = { bad = 1 }", "marked|priority", "native_definition.field_unknown")
        && bind("first = { { 1 } }", "marked|priority", "native_definition.field_unknown")
        && bind("first = { 0 }", "marked|priority", "native_definition.value_invalid")
        && bind("first = { 1 }", ".*", "native_definition.layout_invalid")
        && bind("first = {}", "[", "native_definition.layout_invalid");
}

bool CheckCompositeDates()
{
    using namespace dillen;
    parser::DiagnosticBag diagnostics;
    const parser::SourceBuffer schemaSource(991, "interval.ddefschema", "interval.ddefschema", R"(
        static_definition_schema = { name = sample.interval version = 1 fields = {
            field = { name = first kind = string required = yes }
            field = { name = second kind = string required = yes }
            field = { name = start kind = list required = yes element = { kind = integer minimum_number = 1 } }
            field = { name = optional_number kind = integer }
        } }
    )");
    parser::ParserCursor cursor(schemaSource, diagnostics);
    parser::ParseArtifact artifact;
    if (!authoring::ParseStaticDefinitionSchema(cursor, artifact)) return false;
    const auto* schema = artifact.As<authoring::StaticDefinitionSchemaDocument>();
    kernel::StaticDefinitionSchemaRegistry schemas;
    if (!schema || schemas.Register(schema->value) != kernel::StaticDefinitionSchemaRegisterResult::Added) return false;
    schemas.Freeze();
    const auto bind = [&](const std::string& body, const std::string& identities,
                          std::vector<authoring::BoundNativeDefinition>& bound)
    {
        parser::NativeSourceDocument document;
        document.source = std::make_shared<const parser::SourceBuffer>(992, "interval.txt", "interval.txt", body);
        auto parsed = syntax::ParseStructuredText(document.source->Bytes(), 992);
        if (!parsed.Succeeded()) return false;
        document.structured = true;
        document.syntax = std::move(parsed.document);
        parser::NativeDefinitionLayout layout;
        layout.properties = {{"type", "sample.interval"}, {"schema_version", "1"}, {"item_path", "."},
            {"name_prefix", "sample.interval."}, {"duplicate_fields", "reject"}, {"identity_encoding", "escaped"},
            {"identity_fields", identities}};
        layout.fields = {
            {{"target", "start"}, {"source", "field"}, {"source_field", "start_date"}, {"format", "ymd_dots"}},
            {{"target", "optional_number"}, {"source", "field"}, {"source_field", "optional_number"}, {"empty", "omit"}}
        };
        document.definitionLayouts.push_back(std::move(layout));
        parser::DiagnosticBag result;
        return authoring::BindNativeDefinitions(document, schemas, bound, result) && !result.HasErrors();
    };
    const std::string first = "record = { first = A.B second = C start_date = 1936.1.1 }";
    const std::string second = "record = { first = A second = B.C start_date = 1936.1.1 }";
    std::vector<authoring::BoundNativeDefinition> forward;
    std::vector<authoring::BoundNativeDefinition> reverse;
    if (!bind(first + second, "first,second,start_date", forward)
        || !bind(second + first, "first,second,start_date", reverse)
        || forward.size() != 2 || reverse.size() != 2
        || forward[0].draft.definition.id == forward[1].draft.definition.id
        || forward[0].draft.definition.id != reverse[1].draft.definition.id
        || forward[1].draft.definition.id != reverse[0].draft.definition.id
        || forward[0].sourceSpan.begin.source != 992) return false;
    using Value = kernel::MechanismValue;
    if (forward[0].draft.definition.fields.at("start") != Value(Value::List{
            Value(std::int64_t{1936}), Value(std::int64_t{1}), Value(std::int64_t{1})})) return false;
    for (const auto& bad : {
            "record = { first = A second = C start_date = 1936.1 }",
            "record = { first = A second = C start_date = 1936.0.1 }",
            "record = { first = A second = C start_date = 1936.1.1.1 }",
            "record = { first = A second = C start_date = 4294967296.1.1 }",
            "record = { first = A first = B second = C start_date = 1936.1.1 }",
            "record = { first = A second = {} start_date = 1936.1.1 }",
            "record = { first = A start_date = 1936.1.1 }"})
        if (bind(bad, "first,second,start_date", forward) || !forward.empty()) return false;
    for (const auto& identities : {"", "first,first", "first,", "first,,second"})
        if (bind(first, identities, forward)) return false;
    if (!bind("record = { first = A second = C start_date = 1936.1.1 optional_number = \"\" }",
            "first,second,start_date", forward) || forward[0].draft.definition.fields.count("optional_number")) return false;
    if (!bind("record = { first = A second = C start_date = 1936.1.1 optional_number = 7 }",
            "first,second,start_date", forward)
        || forward[0].draft.definition.fields.at("optional_number") != Value(std::int64_t{7})) return false;
    for (const auto& token : {"bad", "{}", "\" \"", "1 optional_number = \"\""})
        if (bind("record = { first = A second = C start_date = 1936.1.1 optional_number = "
                + std::string(token) + " }", "first,second,start_date", forward)) return false;
    parser::NativeStateDate untouched{1, 2, 3};
    return !parser::ParseNativeStateDate("1936.1", untouched)
        && untouched.year == 1 && untouched.month == 2 && untouched.day == 3;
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
        document.source = std::make_shared<const parser::SourceBuffer>(991, "invalid.txt", "invalid.txt", body);
        auto parsed = syntax::ParseStructuredText(document.source->Bytes(), 991);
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
                && bound.front().draft.definition.fields.at("label") == kernel::MechanismValue(policy == "last" ? "y" : "x")
                && std::get<kernel::MechanismValue::Object>(collected[0].data).at("first") == kernel::MechanismValue(0.5)
                && std::get<kernel::MechanismValue::Object>(collected[1].data).at("second") == kernel::MechanismValue(-0.25);
        }
        if (accepted || !bound.empty()) return false;
        return std::any_of(rejected.All().begin(), rejected.All().end(),
            [&code](const auto& diagnostic) { return diagnostic.code == code && diagnostic.span.begin.source == 991; });
    };
    const std::string repeated = "7 = { label = x adjustment = { first = 0.5 } adjustment = { second = -0.25 } }";
    const std::string repeatedLabel = "7 = { label = x label = y adjustment = { first = 0.5 } adjustment = { second = -0.25 } }";
    return checkBinding(repeated, "reject", {})
        && checkBinding(repeatedLabel, "first", {})
        && checkBinding(repeatedLabel, "last", {})
        && checkBinding("7 = { label = x number = 1 number = nan }", "first", "native_definition.value_invalid")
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
    Check(CheckNestedNativeValues(), "nested static collection, normalization, defaults or strict rejection failed");
    Check(CheckStaticRelations(), "static member relation assembly, deduplication or rejection failed");
    Check(CheckDelimitedSource(), "delimited source quoting, locations or strict rejection failed");
    Check(CheckSelectedItems(), "selected bare items lost data, types or strict unmapped-item rejection");
    Check(CheckCompositeDates(), "composite source identities, date tuples or strict rejection failed");
    if (failures != 0)
    {
        std::cerr << "static Definition table authoring: " << failures
                  << " check(s) failed\n";
        return 4;
    }
    std::cout << "static Definition table authoring: passed\n";
    return 0;
}
