#include "gui_query_publisher.hpp"

#include <set>
#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <iterator>
#include <type_traits>
#include <unordered_map>
#include <limits>

#include "algorithm_execution_budget.hpp"
#include "gui_binding_value.hpp"
#include "gui_declarative_data.hpp"
#include "hash_primitive.hpp"

namespace dillen::adapter {
namespace {

struct QueryAllowance
{
    runtime::AlgorithmExecutionBudget& batch;
    std::optional<runtime::AlgorithmExecutionBudget> local;
    ~QueryAllowance() { if (local) batch.Consume(static_cast<std::uint32_t>(local->Report().instructionsConsumed)); }
    runtime::AlgorithmExecutionBudget& Budget() { return local ? *local : batch; }
};

std::uint64_t ElapsedMicroseconds(std::chrono::steady_clock::time_point started)
{
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - started).count());
}

bool SameSnapshotStorage(const runtime::WorldQuerySnapshot& first, const runtime::WorldQuerySnapshot& second)
{
    return first.SameLineage(second)
        && &first.Entities().All() == &second.Entities().All()
        && &first.Components().All() == &second.Components().All()
        && &first.Relations().All() == &second.Relations().All()
        && &first.Mechanisms().All() == &second.Mechanisms().All()
        && &first.ScheduledEvents().Pending() == &second.ScheduledEvents().Pending();
}

bool SameTypedInputs(const kernel::MechanismValue::Object& first, const kernel::MechanismValue::Object& second)
{
    using Value = kernel::MechanismValue;
    std::vector<std::pair<const Value*, const Value*>> pending;
    const auto append = [&](const Value::Object& left, const Value::Object& right) {
        if (left.StorageIdentity() == right.StorageIdentity()) return true;
        if (left.size() != right.size()) return false;
        auto other = right.begin();
        for (const auto& member : left)
        {
            if (member.first != other->first) return false;
            pending.emplace_back(&member.second, &other->second);
            ++other;
        }
        return true;
    };
    if (!append(first, second)) return false;
    while (!pending.empty())
    {
        const auto [left, right] = pending.back();
        pending.pop_back();
        if (left->Kind() != right->Kind()) return false;
        if (const auto* decimal = std::get_if<double>(&left->data))
        {
            if (std::memcmp(decimal, &std::get<double>(right->data), sizeof(double)) != 0) return false;
        }
        else if (const auto* list = std::get_if<Value::List>(&left->data))
        {
            const auto& other = std::get<Value::List>(right->data);
            if (list->StorageIdentity() == other.StorageIdentity()) continue;
            if (list->size() != other.size()) return false;
            for (std::size_t index = 0; index < list->size(); ++index)
                pending.emplace_back(&(*list)[index], &other[index]);
        }
        else if (const auto* object = std::get_if<Value::Object>(&left->data))
        {
            if (!append(*object, std::get<Value::Object>(right->data))) return false;
        }
        else if (left->data != right->data) return false;
    }
    return true;
}

std::string DataKey(std::string value)
{
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    value = value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
    return value;
}

presentation::gui::GuiDataValue Scalar(const kernel::MechanismValue& value)
{
    return std::visit([](const auto& item) -> presentation::gui::GuiDataValue {
        using Type = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<Type, bool> || std::is_same_v<Type, std::int64_t>
            || std::is_same_v<Type, double> || std::is_same_v<Type, std::string>) return item;
        else if constexpr (std::is_same_v<Type, kernel::MechanismReference>) return std::to_string(item.value);
        else return std::monostate{};
    }, value.data);
}

std::vector<std::string> FieldPath(std::string_view path)
{
    std::vector<std::string> segments;
    if (path.empty()) return segments;
    for (;;)
    {
        const auto separator = path.find('/');
        segments.emplace_back(path.substr(0, separator));
        if (separator == std::string_view::npos) return segments;
        path.remove_prefix(separator + 1);
    }
}

const kernel::MechanismValue* Member(const kernel::MechanismValue& value, const std::string& key)
{
    const auto* object = std::get_if<kernel::MechanismValue::Object>(&value.data);
    if (!object || key.empty()) return nullptr;
    const auto found = object->find(key);
    return found == object->end() ? nullptr : &found->second;
}

const kernel::MechanismValue* ProjectPath(const kernel::MechanismValue& value, const std::vector<std::string>& path)
{
    const auto* current = &value;
    for (const auto& segment : path)
    {
        current = Member(*current, segment);
        if (!current) break;
    }
    return current;
}

const kernel::MechanismValue* Member(const kernel::MechanismValue& value, std::string_view path)
{
    const auto* current = &value;
    while (!path.empty())
    {
        const auto separator = path.find('/');
        const auto key = path.substr(0, separator);
        current = Member(*current, std::string(key));
        if (!current) return nullptr;
        if (separator == std::string_view::npos) break;
        path.remove_prefix(separator + 1);
        if (path.empty()) return nullptr;
    }
    return current;
}

std::string Property(const presentation_contract::PresentationAssetNode& node, const std::string& key)
{
    const auto found = std::find_if(node.children.begin(), node.children.end(),
        [&](const auto& child) { return child.key == key; });
    return found == node.children.end() ? std::string{} : found->value;
}

bool Properties(const presentation_contract::PresentationAssetNode& node,
    std::initializer_list<std::string_view> allowed, std::string& message)
{
    if (!node.block) { message = "Query binding must be a block"; return false; }
    std::set<std::string> seen;
    for (const auto& child : node.children)
        if (child.block || child.value.empty() || !seen.insert(child.key).second
            || std::find(allowed.begin(), allowed.end(), child.key) == allowed.end())
        { message = "invalid Query binding property: " + child.key; return false; }
    return true;
}

std::uint64_t Identity(const kernel::MechanismValue* value, std::string_view query)
{
    if (!value) return 0;
    if (const auto* integer = std::get_if<std::int64_t>(&value->data))
        return *integer > 0 ? static_cast<std::uint64_t>(*integer) : 0;
    if (const auto* reference = std::get_if<kernel::MechanismReference>(&value->data)) return reference->value;
    if (const auto* key = std::get_if<std::string>(&value->data))
    {
        auto hash = hash_register::HashSymbol("gui_query_row.v1:", "");
        hash = hash_register::MixBytes(hash_register::MixUnsigned(hash, query.size()), query);
        return hash_register::Finish(hash_register::MixBytes(hash_register::MixUnsigned(hash, key->size()), *key));
    }
    return 0;
}

std::string Status(runtime::QueryEvaluationStatus status)
{
    switch (status)
    {
    case runtime::QueryEvaluationStatus::Ok: return "ok";
    case runtime::QueryEvaluationStatus::Missing: return "missing";
    case runtime::QueryEvaluationStatus::Empty: return "empty";
    case runtime::QueryEvaluationStatus::BudgetExceeded: return "budget_exceeded";
    default: return "fault";
    }
}

bool Absent(runtime::QueryEvaluationStatus status)
{
    return status == runtime::QueryEvaluationStatus::Missing || status == runtime::QueryEvaluationStatus::Empty;
}

runtime::QueryEvaluationStatus MissingPolicy(kernel::QueryMissingPolicy policy, runtime::QueryEvaluationStatus status)
{
    if (!Absent(status)) return status;
    if (policy == kernel::QueryMissingPolicy::Fault) return runtime::QueryEvaluationStatus::Fault;
    return policy == kernel::QueryMissingPolicy::Empty ? runtime::QueryEvaluationStatus::Empty : status;
}

runtime::QueryEvaluationStatus ResolveReference(const kernel::MechanismReference& reference,
    const runtime::WorldQuerySnapshot& world, const kernel::FrozenRuntimeCatalog& catalog,
    runtime::SemanticScopeSubject& output, std::string& message)
{
    if (!reference.type || !reference.value)
    { message = "subject requires a nonzero typed Reference"; return runtime::QueryEvaluationStatus::Fault; }
    std::optional<std::uint64_t> actualType;
    switch (reference.kind)
    {
    case kernel::MechanismReferenceKind::Entity:
        output.kind = kernel::AlgorithmSemanticScopeSubjectKind::Entity;
        if (const auto* entity = world.Entities().Find(kernel::EntityId{reference.value})) actualType = entity->type.value;
        break;
    case kernel::MechanismReferenceKind::MechanismInstance:
        output.kind = kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance;
        if (const auto* instance = world.Mechanisms().Find(kernel::MechanismInstanceId{reference.value})) actualType = instance->type.value;
        break;
    case kernel::MechanismReferenceKind::StaticDefinition:
        output.kind = kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition;
        if (const auto* definition = catalog.FindStaticDefinition(kernel::StaticDefinitionId{reference.value})) actualType = definition->type.value;
        break;
    case kernel::MechanismReferenceKind::Relation:
        output.kind = kernel::AlgorithmSemanticScopeSubjectKind::Relation;
        if (const auto* relation = world.Relations().Find(kernel::RelationId{reference.value})) actualType = relation->type.value;
        break;
    default:
        message = "Reference kind cannot be used as a Query subject";
        return runtime::QueryEvaluationStatus::Fault;
    }
    if (!actualType) { message = "subject Reference target is absent"; return runtime::QueryEvaluationStatus::Missing; }
    if (*actualType != reference.type)
    { message = "subject Reference type differs from its actual target"; return runtime::QueryEvaluationStatus::Fault; }
    output.type = reference.type;
    output.id = reference.value;
    return runtime::QueryEvaluationStatus::Ok;
}

runtime::QuerySubject QuerySubject(const runtime::SemanticScopeSubject& subject)
{
    switch (subject.kind)
    {
    case kernel::AlgorithmSemanticScopeSubjectKind::Entity: return {kernel::QuerySubjectKind::Entity, subject.id};
    case kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance: return {kernel::QuerySubjectKind::MechanismInstance, subject.id};
    case kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition: return {kernel::QuerySubjectKind::StaticDefinition, subject.id};
    case kernel::AlgorithmSemanticScopeSubjectKind::Relation: return {kernel::QuerySubjectKind::Relation, subject.id};
    default: return {kernel::QuerySubjectKind::World, 0};
    }
}

runtime::QueryEvaluationStatus RowIdentity(const presentation::gui::GuiDataValue* value, std::uint64_t& identity)
{
    if (!value || std::holds_alternative<std::monostate>(*value)) return runtime::QueryEvaluationStatus::Missing;
    if (const auto* integer = std::get_if<std::int64_t>(value))
    {
        if (*integer < 0) return runtime::QueryEvaluationStatus::Fault;
        identity = static_cast<std::uint64_t>(*integer);
    }
    else if (const auto* text = std::get_if<std::string>(value))
    {
        if (text->empty()) return runtime::QueryEvaluationStatus::Missing;
        const auto parsed = std::from_chars(text->data(), text->data() + text->size(), identity);
        if (parsed.ec != std::errc{} || parsed.ptr != text->data() + text->size()) return runtime::QueryEvaluationStatus::Fault;
    }
    else return runtime::QueryEvaluationStatus::Fault;
    return identity ? runtime::QueryEvaluationStatus::Ok : runtime::QueryEvaluationStatus::Missing;
}

}

bool GuiQueryPublisher::Bind(const std::vector<presentation_contract::PresentationAsset>& assets,
    const kernel::FrozenRuntimeCatalog& catalog, std::string& message)
{
    if (temporaryPublication_)
    { message = "Cannot rebind during temporary GUI Query publication"; return false; }
    ClearEvaluations();
    std::vector<Binding> candidate;
    std::vector<SubjectBinding> subjectBindings;
    std::map<std::string, std::size_t> subjectNames;
    std::vector<std::size_t> queryOrder, subjectOrder;
    std::size_t declarationOrder = 0;
    std::map<std::string, std::size_t> names;
    Invalidations invalidations;
    std::map<std::string, Invalidations> contextInvalidations;
    std::set<std::string> invalidationTargets;
    for (const auto& asset : assets)
    {
        if (asset.kind == "gui_subject_binding")
        {
            for (const auto& node : asset.content)
            {
                SubjectBinding subject;
                subject.name = Property(node, "name");
                if (node.key != "subject" || !node.block || subject.name.empty() || subject.name != DataKey(subject.name)
                    || !subjectNames.emplace(subject.name, subjectBindings.size()).second)
                { message = "invalid or duplicate GUI subject alias: " + subject.name; return false; }
                std::set<std::string> properties;
                bool alternatives = false;
                const auto readCandidate = [&](const presentation_contract::PresentationAssetNode& source, bool shorthand) {
                    SubjectCandidate value{Property(source, "query"), Property(source, "field"),
                        DataKey(Property(source, "row_source")), Property(source, "source")};
                    if (!Properties(source, shorthand ? std::initializer_list<std::string_view>{"name", "query", "field", "row_source", "source"}
                            : std::initializer_list<std::string_view>{"query", "field", "row_source", "source"}, message)) return false;
                    if (value.query.empty() == value.source.empty()
                        || (!value.source.empty() && (!value.field.empty() || !value.rowSource.empty()))
                        || (!Property(source, "row_source").empty() && value.rowSource.empty()))
                    { message = "subject candidate requires one query or declared alias source"; return false; }
                    if (value.field == ".") value.field.clear();
                    subject.candidates.push_back(std::move(value));
                    return true;
                };
                for (const auto& child : node.children)
                {
                    if (child.key == "candidate")
                    {
                        alternatives = true;
                        if (!readCandidate(child, false)) return false;
                    }
                    else if (child.block || !properties.insert(child.key).second
                        || (child.key != "name" && child.key != "query" && child.key != "field" && child.key != "row_source" && child.key != "source"))
                    { message = "unknown or duplicate subject binding property: " + child.key; return false; }
                }
                if (alternatives && properties.size() != 1)
                { message = "subject shorthand and candidates are mutually exclusive"; return false; }
                if (!alternatives && !readCandidate(node, true)) return false;
                subjectOrder.push_back(declarationOrder++);
                subjectBindings.push_back(std::move(subject));
            }
            continue;
        }
        if (asset.kind == "gui_invalidation_binding")
        {
            const auto event = asset.properties.find("event");
            const auto subject = asset.properties.find("subject");
            const bool contextual = event != asset.properties.end() && event->second == "context_changed";
            if (event == asset.properties.end() || (!contextual && event->second != "world_changed")
                || asset.properties.size() != (contextual ? 2u : 1u)
                || (contextual && (subject == asset.properties.end() || subject->second.empty()
                    || subject->second != DataKey(subject->second))))
            { message = "Invalidation requires event=world_changed or event=context_changed with a subject alias"; return false; }
            auto& resets = contextual ? contextInvalidations[subject->second] : invalidations;
            presentation::gui::GuiDeclarativeDataStore values;
            for (const auto& rule : asset.content)
            {
                if (!rule.block || (rule.key != "erase" && rule.key != "reset"))
                { message = "Invalidation must declare reset or erase"; return false; }
                std::set<std::string> properties;
                for (const auto& property : rule.children)
                    if (property.block || !properties.insert(property.key).second
                        || (property.key != "target" && (rule.key != "reset"
                            || (property.key != "type" && property.key != "value"))))
                    { message = "Invalid invalidation property"; return false; }
                const auto target = Property(rule, "target");
                Invalidation reset;
                if (rule.key == "reset")
                {
                    if (Property(rule, "type") == "list")
                    {
                        if (!Property(rule, "value").empty())
                        { message = "List invalidation reset requires an empty value"; return false; }
                        reset.list = true;
                    }
                    else
                    {
                        if (!properties.count("type") || !properties.count("value")
                            || Property(rule, "type").empty()
                            || !values.SetFromText(target, Property(rule, "value"), Property(rule, "type")))
                        { message = "Invalid typed reset value"; return false; }
                        reset.value = *values.Registry()->Find(target);
                    }
                }
                if (target.empty() || target != DataKey(target) || invalidationTargets.size() == 4096
                    || !invalidationTargets.insert(target).second)
                { message = "Duplicate, invalid or excessive invalidation target"; return false; }
                resets.emplace(target, std::move(reset));
            }
            continue;
        }
        if (asset.kind != "gui_query_binding") continue;
        using Node = presentation_contract::PresentationAssetNode;
        using Selector = std::pair<std::string, std::string>;
        std::map<std::string, std::vector<const Node*>> projections, parameters;
        std::map<Selector, std::vector<std::string>> inputs, roles;
        for (const auto& declared : asset.queries)
        {
            projections.try_emplace(declared.name);
            const auto registerField = [&](auto& fields, const std::string& name) {
                for (const auto& selector : {std::string{}, declared.name})
                {
                    auto& matches = fields[{selector, name}];
                    if (matches.empty() || matches.back() != declared.name) matches.push_back(declared.name);
                }
            };
            for (const auto& field : declared.binding.inputs) registerField(inputs, field.name);
            for (const auto& role : declared.binding.roles) registerField(roles, role.schema.name);
        }
        for (const auto& projection : asset.content)
        {
            if (projection.key == "input" || projection.key == "role")
            {
                const bool input = projection.key == "input";
                if (!Properties(projection, input ? std::initializer_list<std::string_view>{"query", "name", "data", "list", "projected_list", "selected_by"}
                    : std::initializer_list<std::string_view>{"query", "name", "source"}, message)) return false;
                const auto query = Property(projection, "query"), name = Property(projection, "name");
                const auto& fields = input ? inputs : roles;
                const auto matches = fields.find({query, name});
                if (name.empty() || matches == fields.end())
                { message = "Query input/role binding has no matching declaration: " + name; return false; }
                for (const auto& target : matches->second) parameters[target].push_back(&projection);
                continue;
            }
            if (projection.key != "projection") continue;
            const auto name = Property(projection, "query");
            const auto target = projections.find(name);
            if (target == projections.end())
            { message = "projection names an undeclared Query: " + name; return false; }
            target->second.push_back(&projection);
            std::set<std::string> properties;
            for (const auto& property : projection.children)
                if (property.key != "field" && ((property.key != "query" && property.key != "rows" && property.key != "row_key")
                    || !property.children.empty() || !properties.insert(property.key).second))
                { message = "invalid Query projection property: " + property.key; return false; }
        }
        const auto subject = asset.properties.find("subject_role");
        if ((subject == asset.properties.end() || subject->second.empty())
            && std::any_of(asset.queries.begin(), asset.queries.end(),
                [](const auto& query) { return query.binding.subject != kernel::QuerySubjectKind::World; }))
        {
            message = asset.canonicalName + ": missing subject_role";
            return false;
        }
        for (const auto& declared : asset.queries)
        {
            Binding binding{declared.name, subject == asset.properties.end() ? std::string{} : subject->second, {}};
            binding.asset = asset.canonicalName;
            bool projected = false;
            for (const auto* selected : projections.at(declared.name))
            {
                const auto& projection = *selected;
                if (projected) { message = "duplicate query projection: " + declared.name; return false; }
                projected = true;
                const auto mode = Property(projection, "rows");
                if (!mode.empty() && mode != "results" && mode != "list")
                { message = "invalid query projection rows: " + declared.name; return false; }
                binding.listValue = mode == "list";
                binding.rowKey = Property(projection, "row_key");
                binding.rowPath = FieldPath(binding.rowKey);
                if (binding.listValue && binding.rowKey.empty())
                { message = "value list requires explicit row_key: " + declared.name; return false; }
                for (const auto& field : projection.children)
                    if (field.key == "field")
                    {
                        if (!Properties(field, {"name", "path", "definition_source"}, message)) return false;
                        const auto name = Property(field, "name"), path = Property(field, "path");
                        const auto source = Property(field, "definition_source");
                        if (!source.empty() && source != "virtual_path" && source != "source_name" && source != "line" && source != "column")
                        { message = "unknown Definition source projection: " + source; return false; }
                        if (name.empty() || name != DataKey(name) || path.empty()
                            || !binding.fields.emplace(name, Binding::Field{path, source, FieldPath(path)}).second)
                        { message = "invalid or duplicate query projection field: " + declared.name; return false; }
                    }
            }
            std::set<std::string> inputNames;
            std::map<std::string, std::string> aliases;
            for (const auto* selected : parameters[declared.name])
            {
                const auto& node = *selected;
                const auto name = Property(node, "name");
                if (node.key == "input")
                {
                    Binding::Input input{name, Property(node, "data"), Property(node, "list")};
                    input.selectedBy = DataKey(Property(node, "selected_by"));
                    if (!input.selectedBy.empty() && (input.list.empty() || input.selectedBy == DataKey(input.list)))
                    { message = "selected_by requires a distinct typed list: " + name; return false; }
                    const auto projection = Property(node, "projected_list");
                    if (!projection.empty())
                    {
                        if (!input.list.empty()) { message = "conflicting Query list sources: " + name; return false; }
                        input.list = projection;
                        input.projected = true;
                    }
                    if (input.data.empty() == input.list.empty() || !inputNames.insert(name).second)
                    { message = "invalid or duplicate Query input source: " + name; return false; }
                    input.key = DataKey(input.data.empty() ? input.list : input.data);
                    binding.inputs.push_back(std::move(input));
                }
                else if (node.key == "role")
                {
                    const auto source = Property(node, "source");
                    if (source.empty() || !aliases.emplace(name, source).second)
                    { message = "invalid or duplicate Query role source: " + name; return false; }
                }
            }
            const auto name = DataKey(binding.name);
            bool unique = !name.empty() && name == binding.name;
            for (const auto& key : {name, name + ".status", name + ".message", name + ".available"})
                unique = names.emplace(key, candidate.size()).second && unique;
            if (!unique)
            {
                message = "duplicate GUI query: " + binding.name;
                return false;
            }
            if (!binding.listValue && declared.binding.cardinality != kernel::QueryCardinality::Many)
                for (const auto& field : binding.fields)
                    if (!names.emplace(name + "." + field.first, candidate.size()).second)
                    { message = "query projection key collision: " + name + "." + field.first; return false; }
            if (!kernel::CompileQueryBinding(declared.binding, catalog, binding.query, message))
            {
                message = asset.canonicalName + "/" + binding.name + ": " + message;
                return false;
            }
            for (const auto& role : binding.query.roles)
            {
                const auto alias = aliases.find(role.schema.name);
                binding.roles.push_back({alias == aliases.end() ? role.schema.name : alias->second, false});
            }
            queryOrder.push_back(declarationOrder++);
            candidate.push_back(std::move(binding));
        }
    }
    std::map<std::string, std::size_t> queryNames;
    for (std::size_t index = 0; index < candidate.size(); ++index) queryNames.emplace(candidate[index].name, index);
    for (std::size_t index = 0; index < subjectBindings.size(); ++index)
        for (const auto& key : {subjectBindings[index].name, subjectBindings[index].name + ".status",
            subjectBindings[index].name + ".message", subjectBindings[index].name + ".available"})
            if (!names.emplace(key, candidate.size() + index).second)
            { message = "subject alias collides with a published Query key: " + key; return false; }
    std::map<std::string, std::size_t> contextDependencies;
    for (const auto& context : contextInvalidations)
    {
        const auto subject = subjectNames.find(context.first);
        if (subject == subjectNames.end())
        { message = "Context invalidation requires a declared subject alias: " + context.first; return false; }
        for (const auto& reset : context.second)
        {
            if (names.count(reset.first))
            { message = "Context invalidation cannot reset a Query or subject output: " + reset.first; return false; }
            contextDependencies.emplace(reset.first, candidate.size() + subject->second);
        }
    }
    const auto count = candidate.size() + subjectBindings.size();
    std::vector<std::vector<std::size_t>> consumers(count);
    std::vector<std::vector<std::size_t>> subjectDependencies(count);
    std::vector<std::size_t> remaining(count), positions = queryOrder;
    positions.insert(positions.end(), subjectOrder.begin(), subjectOrder.end());
    std::set<std::pair<std::size_t, std::size_t>> ready;
    for (std::size_t index = 0; index < count; ++index)
    {
        std::set<std::size_t> dependencies;
        const auto dataDependency = [&](const std::string& key) {
            const auto normalized = DataKey(key);
            const auto producer = names.find(normalized);
            if (producer != names.end()) dependencies.insert(producer->second);
            for (const auto& source : {normalized, normalized + ".available", normalized + ".status"})
            {
                const auto context = contextDependencies.find(source);
                if (context != contextDependencies.end()) dependencies.insert(context->second);
            }
        };
        const auto subjectDependency = [&](const std::string& name) {
            const auto found = subjectNames.find(name);
            if (found != subjectNames.end())
            {
                dependencies.insert(candidate.size() + found->second);
                subjectDependencies[index].push_back(found->second);
            }
            return found != subjectNames.end();
        };
        if (index < candidate.size())
        {
            auto& binding = candidate[index];
            for (const auto& input : binding.inputs)
            {
                if (input.projected || !input.selectedBy.empty())
                {
                    const auto owner = names.find(input.key);
                    if (owner == names.end() || owner->second >= candidate.size()
                        || candidate[owner->second].name != input.key
                        || (!candidate[owner->second].listValue
                            && candidate[owner->second].query.cardinality != kernel::QueryCardinality::Many))
                    { message = (input.projected ? "projected_list" : std::string("selected_by")) + " requires a collection Query: " + input.list; return false; }
                }
                if (!input.selectedBy.empty()) dataDependency(input.selectedBy);
                dataDependency(input.data.empty() ? input.list : input.data);
            }
            binding.declaredSubject = binding.query.subject != kernel::QuerySubjectKind::World && subjectDependency(binding.subject);
            for (auto& role : binding.roles) role.declared = subjectDependency(role.name);
        }
        else for (auto& source : subjectBindings[index - candidate.size()].candidates)
        {
            if (!source.source.empty())
            {
                if (!subjectDependency(source.source))
                { message = "subject fallback source is not a declared alias: " + source.source; return false; }
                source.queryIndex = subjectNames.at(source.source);
            }
            else
            {
                const auto producer = queryNames.find(source.query);
                if (producer == queryNames.end()) { message = "subject names an undeclared Query: " + source.query; return false; }
                source.queryIndex = producer->second;
                source.fieldPath = FieldPath(source.field);
                if (!source.rowSource.empty() && !candidate[producer->second].listValue
                    && candidate[producer->second].query.cardinality != kernel::QueryCardinality::Many)
                { message = "subject row_source requires a Query with stable collection rows: " + source.query; return false; }
                dependencies.insert(producer->second);
                if (!source.rowSource.empty()) dataDependency(source.rowSource);
            }
        }
        remaining[index] = dependencies.size();
        if (dependencies.empty()) ready.emplace(positions[index], index);
        for (const auto producer : dependencies)
        {
            consumers[producer].push_back(index);
        }
    }
    std::vector<std::size_t> order;
    order.reserve(candidate.size());
    while (!ready.empty())
    {
        const auto producer = ready.begin()->second;
        ready.erase(ready.begin());
        order.push_back(producer);
        for (const auto consumer : consumers[producer])
            if (--remaining[consumer] == 0) ready.emplace(positions[consumer], consumer);
    }
    if (order.size() != count)
    {
        message = "GUI query data dependency cycle:";
        for (std::size_t index = 0; index < count; ++index)
            if (remaining[index] != 0) message += " " + (index < candidate.size()
                ? candidate[index].name : subjectBindings[index - candidate.size()].name);
        return false;
    }
    std::vector<PublicationStep> publicationOrder;
    for (const auto index : order) publicationOrder.push_back({index >= candidate.size(),
        index < candidate.size() ? index : index - candidate.size()});
    auto plan = std::make_shared<Plan>();
    std::vector<std::optional<CachedEvaluation>> evaluations(candidate.size());
    for (const auto& [key, index] : names)
        plan->outputNames.emplace(key, index < candidate.size() ? candidate[index].name : subjectBindings[index - candidate.size()].name);
    plan->bindings = std::move(candidate);
    plan->subjectBindings = std::move(subjectBindings);
    plan->subjectNames = std::move(subjectNames);
    plan->publicationOrder = std::move(publicationOrder);
    plan->subjectDependencies = std::move(subjectDependencies);
    plan->invalidations = std::move(invalidations);
    plan->contextInvalidations = std::move(contextInvalidations);
    plan_ = std::move(plan);
    evaluations_ = std::move(evaluations);
    subjects_.clear();
    subjectResults_.clear();
    results_.clear();
    rows_.clear();
    lists_.clear();
    profiles_.clear();
    snapshotGuard_.reset();
    snapshot_ = nullptr;
    catalog_ = &catalog;
    publishedWorld_ = false;
    message.clear();
    return true;
}

void GuiQueryPublisher::ClearPublication(presentation::gui::GuiDataRegistry& data)
{
    for (const auto& key : published_) { data.Remove(key); data.RemoveList(key); }
    if (publishedWorld_)
    {
        ResetValues(plan_->invalidations, data);
        for (const auto& context : plan_->contextInvalidations) ResetValues(context.second, data);
    }
    published_.clear();
    subjects_.clear();
    subjectResults_.clear();
    results_.clear();
    rows_.clear();
    lists_.clear();
    ClearEvaluations();
    profiles_.clear();
    snapshotGuard_.reset();
    snapshot_ = nullptr;
    publishedWorld_ = false;
}

bool GuiQueryPublisher::WithTemporaryPublication(std::function<bool()> callback)
{
    auto subjects = std::move(subjects_);
    auto subjectResults = std::move(subjectResults_);
    auto results = std::move(results_);
    auto profiles = std::move(profiles_);
    auto published = std::move(published_);
    auto lists = std::move(lists_);
    auto rows = std::move(rows_);
    const auto* catalog = catalog_;
    const auto* snapshot = snapshot_;
    auto snapshotGuard = snapshotGuard_;
    const auto revision = revision_, tick = tick_, publication = publication_;
    const bool publishedWorld = publishedWorld_, temporaryPublication = temporaryPublication_;
    temporaryPublication_ = true;
    const auto restore = [&]() noexcept {
        if (!publishedWorld || !publishedWorld_ || catalog_ != catalog || snapshot_ != snapshot
            || revision_ != revision || tick_ != tick || publication_ != publication
            || !snapshotGuard_ || !snapshotGuard || !SameSnapshotStorage(*snapshotGuard_, *snapshotGuard))
            ClearEvaluations();
        subjects_ = std::move(subjects);
        subjectResults_ = std::move(subjectResults);
        results_ = std::move(results);
        profiles_ = std::move(profiles);
        published_ = std::move(published);
        lists_ = std::move(lists);
        rows_ = std::move(rows);
        catalog_ = catalog;
        snapshot_ = snapshot;
        snapshotGuard_ = std::move(snapshotGuard);
        revision_ = revision;
        tick_ = tick;
        publication_ = publication;
        publishedWorld_ = publishedWorld;
        temporaryPublication_ = temporaryPublication;
    };
    try
    {
        subjects_ = subjects;
        published_ = published;
        const bool succeeded = callback();
        restore();
        return succeeded;
    }
    catch (...)
    {
        restore();
        throw;
    }
}

void GuiQueryPublisher::ClearEvaluations()
{
    for (auto& evaluation : evaluations_) evaluation.reset();
}

void GuiQueryPublisher::ReportProfile(std::uint64_t elapsedMicroseconds) const
{
    const auto* enabled = std::getenv("DILLEN_DESKTOP_PROFILE");
    if (!enabled || !*enabled || std::string_view(enabled) == "0") return;
    std::size_t hits = 0, misses = 0, skipped = 0, cached = 0;
    for (const auto& entry : profiles_)
    {
        if (entry.second.subject) continue;
        hits += entry.second.cacheHit;
        misses += entry.second.evaluated;
        skipped += !entry.second.cacheHit && !entry.second.evaluated;
    }
    for (const auto& evaluation : evaluations_) cached += evaluation.has_value();
    std::clog << "gui_query_publish elapsed_us=" << elapsedMicroseconds << " hits=" << hits
        << " misses=" << misses << " skipped=" << skipped << " cached=" << cached
        << " publication=" << publication_ << " revision=" << revision_ << " tick=" << tick_ << '\n';
    for (const auto& [name, profile] : profiles_)
    {
        if (profile.elapsedMicroseconds <= 10000) continue;
        const auto& result = profile.subject ? subjectResults_.at(name) : results_.at(name);
        std::clog << "gui_query_slow name=" << name << " subject=" << profile.subject
            << " elapsed_us=" << profile.elapsedMicroseconds << " evaluation_us=" << profile.evaluationMicroseconds
            << " projection_us=" << profile.projectionMicroseconds << " cache_hit=" << profile.cacheHit
            << " evaluated=" << profile.evaluated << " instructions=" << profile.instructionsConsumed
            << " status=" << Status(result.status) << '\n';
    }
}

void GuiQueryPublisher::ResetValues(const Invalidations& resets, presentation::gui::GuiDataRegistry& data)
{
    for (const auto& reset : resets)
    {
        if (reset.second.list)
        {
            presentation::gui::GuiListModel empty;
            if (const auto* previous = data.FindList(reset.first))
                empty.revision = previous->revision + !previous->items.empty();
            data.Remove(reset.first);
            data.SetList(reset.first, std::move(empty));
        }
        else if (reset.second.value)
        {
            data.RemoveList(reset.first);
            data.Set(reset.first, *reset.second.value);
        }
        else { data.Remove(reset.first); data.RemoveList(reset.first); }
    }
}

void GuiQueryPublisher::BatchBudget::Record(const std::string& name, bool subject,
    const runtime::QueryEvaluationResult& result, const runtime::AlgorithmExecutionBudget& budget, std::uint64_t prior)
{
    if (!firstFailure_.empty() || (!measure_ && result.status != runtime::QueryEvaluationStatus::BudgetExceeded)) return;
    const bool shared = &budget == &total_;
    const auto charged = budget.Report().instructionsConsumed - (shared ? prior : 0);
    const auto total = prior + charged;
    if (measure_)
    {
        auto& cost = costs_[name];
        cost.total += charged;
        cost.peak = std::max(cost.peak, charged);
        ++cost.calls;
        cost.subject = subject;
    }
    if (result.status != runtime::QueryEvaluationStatus::BudgetExceeded) return;
    firstFailure_ = name + ": " + result.message;
    if (budget.Status() != runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded)
        firstFailure_ += " (reported budget_exceeded";
    else if (shared) firstFailure_ += " (shared query_budget=" + std::to_string(policy_.instructionBudget);
    else firstFailure_ += " (query_binding_budget=" + std::to_string(*bindingLimit_);
    firstFailure_ += ", prior=" + std::to_string(prior) + ", binding consumed=" + std::to_string(charged)
        + ", batch consumed=" + std::to_string(total) + "/" + std::to_string(policy_.instructionBudget) + ")";
    if (!measure_) return;
    using Entry = std::map<std::string, Cost>::value_type;
    std::vector<const Entry*> ranked;
    for (const auto& entry : costs_) if (entry.second.total) ranked.push_back(&entry);
    const auto end = ranked.begin() + std::min<std::size_t>(5, ranked.size());
    std::partial_sort(ranked.begin(), end, ranked.end(), [](const auto* left, const auto* right) {
        if (left->second.total != right->second.total) return left->second.total > right->second.total;
        return left->first < right->first;
    });
    for (auto entry = ranked.begin(); entry != end; ++entry)
    {
        const auto& [key, cost] = **entry;
        firstFailure_ += entry == ranked.begin() ? "; top costs through first failure: " : ", ";
        firstFailure_ += (cost.subject ? "subject " : "") + key + "=" + std::to_string(cost.total)
            + " (peak=" + std::to_string(cost.peak) + ", calls=" + std::to_string(cost.calls) + ")";
    }
}

void GuiQueryPublisher::Publish(const runtime::WorldQuerySnapshot& world, const kernel::FrozenRuntimeCatalog& catalog,
    const std::map<std::string, runtime::QuerySubject>& subjects,
    presentation::gui::GuiDataRegistry& data, const kernel::AlgorithmExecutionPolicy& policy,
    const kernel::MechanismValue::Object& inputs, const kernel::StaticDefinitionRegistry* definitions,
    const std::set<std::string>* selectedAssets)
{
    BatchBudget batch(policy);
    Publish(world, catalog, subjects, data, batch, inputs, definitions, selectedAssets);
}

void GuiQueryPublisher::Publish(const runtime::WorldQuerySnapshot& world, const kernel::FrozenRuntimeCatalog& catalog,
    const std::map<std::string, runtime::QuerySubject>& subjects,
    presentation::gui::GuiDataRegistry& data, BatchBudget& batch,
    const kernel::MechanismValue::Object& inputs, const kernel::StaticDefinitionRegistry* definitions,
    const std::set<std::string>* selectedAssets)
{
    const auto started = std::chrono::steady_clock::now();
    profiles_.clear();
    const bool currentWorld = IsCurrent(world, catalog);
    const bool stampChanged = world.Revision() != revision_ || world.Tick() != tick_ || world.Publication() != publication_;
    const bool resetContext = !publishedWorld_ || &catalog != catalog_
        || (!currentWorld && snapshotGuard_ && !snapshotGuard_->SameLineage(world))
        || (!stampChanged && !currentWorld)
        || world.Revision() < revision_ || world.Tick() < tick_
        || (snapshot_ != &world && world.Publication() <= publication_)
        || (stampChanged && (world.Publication() <= publication_
            || (world.Revision() == revision_ && world.Tick() == tick_)));
    if (!currentWorld)
    {
        if (resetContext || !snapshotGuard_) ClearEvaluations();
        else
        {
            const runtime::WorldQueryTransition transition(*snapshotGuard_, world);
            for (auto& evaluation : evaluations_)
            {
                if (evaluation && !evaluation->dependencies->Unchanged(transition))
                    evaluation.reset();
            }
        }
        ResetValues(plan_->invalidations, data);
        snapshotGuard_ = std::make_shared<const runtime::WorldQuerySnapshot>(world);
    }
    const auto previousSubjects = std::move(subjects_);
    for (const auto& key : published_) { data.Remove(key); data.RemoveList(key); }
    published_.clear();
    results_.clear();
    subjects_.clear();
    subjectResults_.clear();
    rows_.clear();
    publishedWorld_ = &catalog == catalog_;
    revision_ = world.Revision();
    tick_ = world.Tick();
    publication_ = world.Publication();
    snapshot_ = &world;
    std::vector<bool> enabledQueries(plan_->bindings.size(), true), enabledSubjects(plan_->subjectBindings.size(), true);
    if (selectedAssets)
    {
        for (std::size_t index = 0; index < plan_->bindings.size(); ++index)
            enabledQueries[index] = selectedAssets->count(plan_->bindings[index].asset) != 0;
        for (const auto& step : plan_->publicationOrder)
        {
            if (!step.subject) continue;
            const auto& candidates = plan_->subjectBindings[step.index].candidates;
            enabledSubjects[step.index] = std::any_of(candidates.begin(), candidates.end(), [&](const auto& candidate) {
                return candidate.source.empty() ? bool(enabledQueries[candidate.queryIndex])
                    : bool(enabledSubjects[candidate.queryIndex]);
            });
        }
        for (auto step = plan_->publicationOrder.rbegin(); step != plan_->publicationOrder.rend(); ++step)
        {
            if (step->subject ? !enabledSubjects[step->index] : !enabledQueries[step->index]) continue;
            for (const auto alias : plan_->subjectDependencies[step->subject ? plan_->bindings.size() + step->index : step->index])
                enabledSubjects[alias] = true;
        }
    }
    std::map<std::string, kernel::MechanismValue> typedData, typedLists;
    std::map<std::string, std::unordered_map<std::uint64_t, std::size_t>> rowIndices;
    const auto readInput = [&](const Binding::Input& input, kernel::MechanismValue& value,
                               runtime::AlgorithmExecutionBudget& budget, std::string& message) {
        const auto& key = input.key;
        const auto owner = plan_->outputNames.find(key);
        if (owner != plan_->outputNames.end())
        {
            if (!budget.Consume()) { message = "Query input budget exhausted"; return runtime::QueryEvaluationStatus::BudgetExceeded; }
            const auto& values = input.list.empty() ? typedData : typedLists;
            const auto found = values.find(key);
            if (found != values.end())
            {
                if (!input.selectedBy.empty())
                {
                    const auto* selection = data.FindList(input.selectedBy);
                    const auto* available = data.Find(input.selectedBy + ".available");
                    if (!selection || (available && !presentation::gui::GuiDataValueToBool(*available)))
                    { message = "missing selection: " + input.selectedBy; return runtime::QueryEvaluationStatus::Missing; }
                    const auto* model = data.FindList(key);
                    const auto& rows = std::get<kernel::MechanismValue::List>(found->second.data);
                    if (!model || model->size() != rows.size())
                    { message = "selection source mismatch: " + key; return runtime::QueryEvaluationStatus::Fault; }
                    kernel::MechanismValue::List picked;
                    if (!selection->empty())
                    {
                        auto& indices = rowIndices[key];
                        if (indices.empty())
                            for (std::size_t index = 0; index < model->size(); ++index)
                            {
                                if (!budget.Consume())
                                { indices.clear(); message = "selection index budget exhausted"; return runtime::QueryEvaluationStatus::BudgetExceeded; }
                                indices.emplace(model->items[index].id, index);
                            }
                        std::set<std::uint64_t> seen;
                        for (const auto& item : selection->items)
                        {
                            if (!budget.Consume())
                            { message = "selection input budget exhausted"; return runtime::QueryEvaluationStatus::BudgetExceeded; }
                            if (!item.id || !seen.insert(item.id).second)
                            { message = "invalid selection identity: " + input.selectedBy; return runtime::QueryEvaluationStatus::Fault; }
                            const auto index = indices.find(item.id);
                            if (index == indices.end())
                            { message = "selection identity expired: " + key; return runtime::QueryEvaluationStatus::Missing; }
                            picked.push_back(rows[index->second]);
                        }
                    }
                    value = kernel::MechanismValue(std::move(picked));
                    return runtime::QueryEvaluationStatus::Ok;
                }
                if (input.projected && !std::get<kernel::MechanismValue::List>(found->second.data).empty())
                {
                    if (ReadGuiBindingValue(data, {}, key, budget, value, message)) return runtime::QueryEvaluationStatus::Ok;
                    return budget.Status() == runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded
                        ? runtime::QueryEvaluationStatus::BudgetExceeded : runtime::QueryEvaluationStatus::Fault;
                }
                value = found->second;
                if (value.Kind() != kernel::MechanismValueKind::Null) return runtime::QueryEvaluationStatus::Ok;
                message = "typed Query input is null: " + key;
                return runtime::QueryEvaluationStatus::Missing;
            }
            message = "typed Query input is unavailable: " + key;
            const auto query = results_.find(owner->second);
            if (query != results_.end() && !query->second) return query->second.status;
            const auto alias = subjectResults_.find(owner->second);
            if (alias != subjectResults_.end() && !alias->second) return alias->second.status;
            if (query == results_.end() && alias == subjectResults_.end())
                message = "GUI input requires an inactive query package: " + key;
            return runtime::QueryEvaluationStatus::Fault;
        }
        const auto reject = [&](runtime::QueryEvaluationStatus status, const std::string& why) {
            message = why + key;
            if (budget.Consume()) return status;
            message = "Query input budget exhausted";
            return runtime::QueryEvaluationStatus::BudgetExceeded;
        };
        const auto* flag = data.Find(key + ".available");
        if (flag && !std::get_if<bool>(flag)) return reject(runtime::QueryEvaluationStatus::Fault, "invalid GUI input availability: ");
        if (flag && !std::get<bool>(*flag))
        {
            const auto status = data.ResolveText(key + ".status");
            return reject(status == "fault" ? runtime::QueryEvaluationStatus::Fault
                : status == "budget_exceeded" ? runtime::QueryEvaluationStatus::BudgetExceeded
                : status == "empty" ? runtime::QueryEvaluationStatus::Empty : runtime::QueryEvaluationStatus::Missing, "unavailable GUI input: ");
        }
        const auto* scalar = data.Find(key);
        const auto* list = data.FindList(key);
        if (input.list.empty() && (!scalar || std::holds_alternative<std::monostate>(*scalar)))
            return reject(list ? runtime::QueryEvaluationStatus::Fault : runtime::QueryEvaluationStatus::Missing, "missing scalar GUI input: ");
        if (!input.list.empty() && !list)
            return reject(scalar && !std::holds_alternative<std::monostate>(*scalar)
                ? runtime::QueryEvaluationStatus::Fault : runtime::QueryEvaluationStatus::Missing, "missing list GUI input: ");
        if (ReadGuiBindingValue(data, input.data, input.list, budget, value, message)) return runtime::QueryEvaluationStatus::Ok;
        return budget.Status() == runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded
            ? runtime::QueryEvaluationStatus::BudgetExceeded : runtime::QueryEvaluationStatus::Fault;
    };
    const auto publish = [&](const std::string& key, presentation::gui::GuiDataValue value) {
        data.Set(key, std::move(value));
        published_.push_back(key);
    };
    const auto publishSubject = [&](const SubjectBinding& binding) {
        const auto subjectStarted = std::chrono::steady_clock::now();
        auto& budget = batch.total_;
        const auto prior = budget.Report().instructionsConsumed;
        runtime::QueryEvaluationResult result;
        result.status = runtime::QueryEvaluationStatus::Missing;
        result.message = "no subject candidate is available: " + binding.name;
        for (const auto& candidate : binding.candidates)
        {
            if (!budget.Consume())
            { result.status = runtime::QueryEvaluationStatus::BudgetExceeded; result.message = "subject candidate budget exhausted"; break; }
            if (!candidate.source.empty())
            {
                result = subjectResults_.at(candidate.source);
                if (Absent(result.status)) continue;
                break;
            }
            const auto producer = results_.find(candidate.query);
            if (producer == results_.end())
            {
                result = {};
                result.status = runtime::QueryEvaluationStatus::Fault;
                result.message = "subject requires an inactive query package: " + plan_->bindings[candidate.queryIndex].asset;
                break;
            }
            const auto& source = producer->second;
            result = {};
            result.span = plan_->bindings[candidate.queryIndex].query.declaration;
            result.status = source.status;
            result.message = source.message;
            if (!source && !Absent(source.status)) break;
            std::optional<std::uint64_t> row;
            if (!candidate.rowSource.empty())
            {
                kernel::MechanismValue selected;
                auto status = readInput(Binding::Input{{}, candidate.rowSource, {}, candidate.rowSource}, selected, budget, result.message);
                if (status == runtime::QueryEvaluationStatus::Ok)
                {
                    std::uint64_t identity = 0;
                    if (selected.Kind() != kernel::MechanismValueKind::Integer && selected.Kind() != kernel::MechanismValueKind::String
                        && selected.Kind() != kernel::MechanismValueKind::Null) status = runtime::QueryEvaluationStatus::Fault;
                    else
                    {
                        const auto scalar = Scalar(selected);
                        status = RowIdentity(&scalar, identity);
                        if (status == runtime::QueryEvaluationStatus::Ok) row = identity;
                    }
                    if (status != runtime::QueryEvaluationStatus::Ok) result.message = "subject row_source is missing or not an exact stable ID: " + candidate.rowSource;
                }
                if (status != runtime::QueryEvaluationStatus::Ok)
                {
                    result.status = status;
                    if (Absent(status)) continue;
                    break;
                }
            }
            if (Absent(source.status)) continue;
            if (!row && source.items.size() != 1)
            { result.status = runtime::QueryEvaluationStatus::Fault; result.message = "subject Query must return one value: " + candidate.query; break; }
            const auto* whole = FindValue(candidate.query, row);
            const auto* value = whole ? ProjectPath(*whole, candidate.fieldPath) : nullptr;
            if (whole && !candidate.field.empty() && whole->Kind() != kernel::MechanismValueKind::Object
                && whole->Kind() != kernel::MechanismValueKind::Null)
            { result.status = runtime::QueryEvaluationStatus::Fault; result.message = "subject field requires an Object Query value"; break; }
            if (!value || value->Kind() == kernel::MechanismValueKind::Null)
            { result.status = runtime::QueryEvaluationStatus::Missing; result.message = "subject Query value/row/field is missing: " + candidate.query; continue; }
            const auto* reference = std::get_if<kernel::MechanismReference>(&value->data);
            if (!reference)
            { result.status = runtime::QueryEvaluationStatus::Fault; result.message = "subject Query must provide a typed Reference: " + candidate.query; break; }
            runtime::SemanticScopeSubject subject;
            result.status = ResolveReference(*reference, world, catalog, subject, result.message);
            if (result)
            {
                result.valueKind = kernel::MechanismValueKind::Reference;
                result.items.push_back({std::move(subject), *value});
                break;
            }
            if (!Absent(result.status)) break;
        }
        if (result)
        {
            subjects_.emplace(binding.name, result.items.front().subject);
            typedData.emplace(binding.name, result.items.front().value);
            publish(binding.name, Scalar(result.items.front().value));
        }
        else publish(binding.name, "[" + Status(result.status) + "]");
        publish(binding.name + ".status", Status(result.status));
        publish(binding.name + ".message", result.message);
        publish(binding.name + ".available", static_cast<bool>(result));
        typedData.emplace(binding.name + ".status", kernel::MechanismValue(Status(result.status)));
        typedData.emplace(binding.name + ".message", kernel::MechanismValue(result.message));
        typedData.emplace(binding.name + ".available", kernel::MechanismValue(static_cast<bool>(result)));
        batch.Record(binding.name, true, result, budget, prior);
        subjectResults_.emplace(binding.name, std::move(result));
        const auto resets = plan_->contextInvalidations.find(binding.name);
        if (resets != plan_->contextInvalidations.end())
        {
            const auto previous = previousSubjects.find(binding.name);
            const auto current = subjects_.find(binding.name);
            const bool wasAvailable = previous != previousSubjects.end(), isAvailable = current != subjects_.end();
            if (resetContext || wasAvailable != isAvailable
                || (wasAvailable && isAvailable && (previous->second.kind != current->second.kind
                    || previous->second.type != current->second.type || previous->second.id != current->second.id)))
                ResetValues(resets->second, data);
        }
        QueryProfile profile;
        profile.subject = true;
        profile.instructionsConsumed = budget.Report().instructionsConsumed - prior;
        profile.elapsedMicroseconds = ElapsedMicroseconds(subjectStarted);
        profiles_.emplace(binding.name, profile);
    };
    for (const auto& step : plan_->publicationOrder)
    {
        if (step.subject)
        {
            const auto& binding = plan_->subjectBindings[step.index];
            if (enabledSubjects[step.index]) publishSubject(binding);
            else if (resetContext || previousSubjects.count(binding.name))
            {
                const auto resets = plan_->contextInvalidations.find(binding.name);
                if (resets != plan_->contextInvalidations.end()) ResetValues(resets->second, data);
            }
            continue;
        }
        const auto& binding = plan_->bindings[step.index];
        if (!enabledQueries[step.index])
        {
            lists_.erase(binding.name);
            continue;
        }
        const auto queryStarted = std::chrono::steady_clock::now();
        QueryProfile profile;
        const auto consumedBefore = batch.total_.Report().instructionsConsumed;
        QueryAllowance allowance{batch.total_, {}};
        auto instructionLimit = batch.policy_.instructionBudget;
        if (batch.bindingLimit_ && batch.total_.Status() == runtime::AlgorithmBudgetStatus::Available
            && *batch.bindingLimit_ < batch.policy_.instructionBudget - consumedBefore)
        {
            auto policy = batch.policy_;
            policy.instructionBudget = *batch.bindingLimit_;
            instructionLimit = policy.instructionBudget;
            allowance.local.emplace(policy);
        }
        auto& budget = allowance.Budget();
        runtime::QueryEvaluationResult result;
        const auto project = [&](const kernel::MechanismValue& value, const auto& field,
                                 kernel::MechanismValue& metadata) -> const kernel::MechanismValue* {
            const auto& source = field.second.definitionSource;
            const auto* member = field.second.path == "." ? &value : ProjectPath(value, field.second.segments);
            if (source.empty()) return member;
            const auto* reference = member ? std::get_if<kernel::MechanismReference>(&member->data) : nullptr;
            const auto* definition = definitions && reference ? definitions->Resolve(*reference) : nullptr;
            const auto* frozen = definition ? catalog.FindStaticDefinition(definition->id) : nullptr;
            if (!definition || !frozen || frozen->type != definition->type) return nullptr;
            if (source == "virtual_path") metadata = kernel::MechanismValue(definition->source.virtualPath);
            else if (source == "source_name") metadata = kernel::MechanismValue(definition->source.sourceName);
            else if (source == "line") metadata = kernel::MechanismValue(static_cast<std::int64_t>(definition->source.line));
            else metadata = kernel::MechanismValue(static_cast<std::int64_t>(definition->source.column));
            return &metadata;
        };
        const auto subject = subjects.find(binding.subject);
        const bool declaredSubject = binding.declaredSubject;
        const auto declared = subjects_.find(binding.subject);
        const auto selectedSubject = declaredSubject && declared != subjects_.end() ? QuerySubject(declared->second)
            : binding.query.subject == kernel::QuerySubjectKind::World || subject == subjects.end()
            ? runtime::QuerySubject{kernel::QuerySubjectKind::World, 0} : subject->second;
        if (!publishedWorld_)
        {
            result.status = runtime::QueryEvaluationStatus::Fault;
            result.message = "GUI Query Catalog differs from its frozen binding";
            result.span = binding.query.declaration;
        }
        else if (declaredSubject && declared == subjects_.end())
        {
            const auto& unavailable = subjectResults_.at(binding.subject);
            result.status = MissingPolicy(binding.query.missing, unavailable.status);
            result.message = "subject alias is unavailable: " + binding.subject + ": " + unavailable.message;
            result.span = binding.query.declaration;
        }
        else if ((!declaredSubject && subject == subjects.end() && binding.query.subject != kernel::QuerySubjectKind::World)
            || (!selectedSubject.id && selectedSubject.kind != kernel::QuerySubjectKind::World))
        {
            result.status = MissingPolicy(binding.query.missing, runtime::QueryEvaluationStatus::Missing);
            result.message = "missing GUI subject role: " + binding.subject;
            result.span = binding.query.declaration;
        }
        else
        {
            std::vector<std::optional<std::vector<kernel::MechanismReference>>> roles;
            for (const auto& role : binding.query.roles)
            {
                const auto& alias = binding.roles[roles.size()];
                const auto& name = alias.name;
                if (alias.declared)
                {
                    const auto& declaredRole = subjectResults_.at(name);
                    if (declaredRole) roles.push_back(std::vector<kernel::MechanismReference>{std::get<kernel::MechanismReference>(declaredRole.items.front().value.data)});
                    else if (Absent(declaredRole.status)) roles.push_back(std::nullopt);
                    else
                    { result.status = declaredRole.status; result.message = "role alias is unavailable: " + name + ": " + declaredRole.message; break; }
                    continue;
                }
                const auto value = subjects.find(name);
                if (value == subjects.end() || !value->second.id) { roles.push_back(std::nullopt); continue; }
                kernel::MechanismReference reference{role.schema.referenceKind, 0, value->second.id};
                if (value->second.kind == kernel::QuerySubjectKind::Entity)
                {
                    const auto* entity = world.Entities().Find(kernel::EntityId{value->second.id});
                    if (entity) reference.type = entity->type.value;
                    reference.kind = kernel::MechanismReferenceKind::Entity;
                }
                else if (value->second.kind == kernel::QuerySubjectKind::StaticDefinition)
                {
                    const auto* definition = catalog.FindStaticDefinition(kernel::StaticDefinitionId{value->second.id});
                    if (definition) reference.type = definition->type.value;
                    reference.kind = kernel::MechanismReferenceKind::StaticDefinition;
                }
                else if (value->second.kind == kernel::QuerySubjectKind::Relation)
                {
                    const auto* relation = world.Relations().Find(kernel::RelationId{value->second.id});
                    if (relation) reference.type = relation->type.value;
                    reference.kind = kernel::MechanismReferenceKind::Relation;
                }
                else if (value->second.kind == kernel::QuerySubjectKind::MechanismInstance)
                {
                    const auto* mechanism = world.Mechanisms().Find(kernel::MechanismInstanceId{value->second.id});
                    if (mechanism) reference.type = mechanism->type.value;
                    reference.kind = kernel::MechanismReferenceKind::MechanismInstance;
                }
                roles.push_back(std::vector<kernel::MechanismReference>{reference});
            }
            kernel::MechanismValue::Object selectedInputs;
            for (const auto& input : binding.query.inputs)
            {
                const auto value = inputs.find(input.name);
                if (value != inputs.end()) selectedInputs.emplace(input.name, value->second);
            }
            const auto inputFailure = [&](runtime::QueryEvaluationStatus status, const std::string& message) {
                const auto mapped = MissingPolicy(binding.query.missing, status);
                if (result || mapped == runtime::QueryEvaluationStatus::BudgetExceeded
                    || (Absent(result.status) && !Absent(mapped)))
                { result.status = mapped; result.message = message; }
            };
            for (const auto& input : binding.inputs)
            {
                kernel::MechanismValue value;
                if (selectedInputs.count(input.name))
                { inputFailure(runtime::QueryEvaluationStatus::Fault, "Query input supplied twice: " + input.name); continue; }
                std::string message;
                const auto status = readInput(input, value, budget, message);
                if (status != runtime::QueryEvaluationStatus::Ok) inputFailure(status, message);
                else selectedInputs.emplace(input.name, std::move(value));
            }
            for (const auto& schema : binding.query.inputs)
            {
                const auto value = selectedInputs.find(schema.name);
                if (value == selectedInputs.end())
                { if (result) inputFailure(runtime::QueryEvaluationStatus::Missing, "Query input is absent: " + schema.name); }
                else if (value->second.Kind() == kernel::MechanismValueKind::Null)
                    inputFailure(runtime::QueryEvaluationStatus::Missing, "Query input is null: " + schema.name);
                else if (!kernel::MechanismValueMatchesSchema(schema, value->second))
                    inputFailure(runtime::QueryEvaluationStatus::Fault, "Invalid Query input: " + schema.name);
            }
            if (result)
            {
                const auto evaluationStarted = std::chrono::steady_clock::now();
                auto& cached = evaluations_[step.index];
                if (cached && (cached->subject.kind != selectedSubject.kind || cached->subject.id != selectedSubject.id
                    || cached->roles != roles || !SameTypedInputs(cached->inputs, selectedInputs))) cached.reset();
                const auto evaluationBefore = budget.Report().instructionsConsumed;
                if (cached && budget.Status() == runtime::AlgorithmBudgetStatus::Available
                    && cached->instructionsConsumed <= instructionLimit - evaluationBefore
                    && (!cached->instructionsConsumed || budget.Consume(cached->instructionsConsumed)))
                {
                    result = cached->result;
                    profile.cacheHit = true;
                }
                else
                {
                    profile.evaluated = true;
                    auto dependencies = std::make_shared<runtime::WorldQueryDependencies>();
                    {
                        const kernel::WorldReadScope observe(&dependencies->Log());
                        result = runtime::EvaluateQueryBinding(binding.query, world, catalog, selectedSubject, budget, roles, &selectedInputs);
                    }
                    if ((result || result.status == runtime::QueryEvaluationStatus::Empty)
                        && budget.Status() == runtime::AlgorithmBudgetStatus::Available)
                    {
                        dependencies->Seal();
                        if (ElapsedMicroseconds(evaluationStarted) >= 10000 && std::getenv("DILLEN_DESKTOP_PROFILE"))
                        {
                            const auto& log = dependencies->Log();
                            std::clog << "gui_query_dependencies name=" << binding.name
                                << " keys=" << log.query->accesses.size() << " overflow=" << log.overflowed
                                << " unbounded=" << log.everything << " tick=" << log.query->tick << '\n';
                        }
                        cached = CachedEvaluation{std::move(dependencies), selectedSubject, std::move(roles),
                            std::move(selectedInputs), result,
                            static_cast<std::uint32_t>(budget.Report().instructionsConsumed - evaluationBefore)};
                    }
                    else cached.reset();
                }
                profile.evaluationMicroseconds = ElapsedMicroseconds(evaluationStarted);
            }
            else result.span = binding.query.declaration;
        }
        if (!profile.evaluated && !profile.cacheHit) evaluations_[step.index].reset();
        const auto projectionStarted = std::chrono::steady_clock::now();
        if ((result || result.status == runtime::QueryEvaluationStatus::Empty)
            && (binding.query.cardinality == kernel::QueryCardinality::Many || binding.listValue))
        {
            presentation::gui::GuiListModel model;
            kernel::MechanismValue::List typedRows;
            std::set<std::uint64_t> identities;
            bool exceeded = false;
            const auto append = [&](const kernel::MechanismValue& value, std::uint64_t identity) {
                if (!budget.Consume())
                { exceeded = true; result.message = "GUI collection projection exceeded the instruction budget"; return false; }
                if (!binding.rowKey.empty()) identity = Identity(ProjectPath(value, binding.rowPath), binding.name);
                if (!identity)
                { result.message = "GUI collection requires a nonzero subject identity or Integer/Reference/String row_key: " + binding.name; return false; }
                if (!identities.insert(identity).second)
                { result.message = "duplicate or conflicting GUI collection stable identity: " + binding.name + "/" + std::to_string(identity); return false; }
                presentation::gui::GuiListItem row;
                row.id = identity;
                row.fields["value"] = Scalar(value);
                row.text = presentation::gui::GuiDataValueToText(row.fields["value"]);
                kernel::MechanismValue::Object typedFields{{"value", value}};
                if (binding.fields.empty())
                {
                    if (const auto* object = std::get_if<kernel::MechanismValue::Object>(&value.data))
                        for (const auto& field : *object)
                        {
                            if (!budget.Consume()) { exceeded = true; result.message = "GUI projection budget exhausted"; return false; }
                            row.fields[DataKey(field.first)] = Scalar(field.second);
                            typedFields[DataKey(field.first)] = field.second;
                        }
                }
                else
                    for (const auto& field : binding.fields)
                    {
                        if (!budget.Consume()) { exceeded = true; result.message = "GUI projection budget exhausted"; return false; }
                        kernel::MechanismValue metadata;
                        const auto* member = project(value, field, metadata);
                        if (!member || member->Kind() == kernel::MechanismValueKind::Null)
                        { result.message = "missing projected field: " + field.second.path; return false; }
                        row.fields[field.first] = Scalar(*member);
                        typedFields[field.first] = *member;
                    }
                if (!binding.rowKey.empty())
                {
                    const auto& root = binding.rowPath.front();
                    const auto* key = Member(value, root);
                    const auto prior = typedFields.find(root);
                    if (!key || (binding.fields.count(root) && prior != typedFields.end() && prior->second != *key))
                    { result.message = "projection conflicts with its row_key: " + binding.rowKey; return false; }
                    typedFields[root] = *key;
                }
                rows_[binding.name].emplace(identity, value);
                model.items.push_back(std::move(row));
                typedRows.push_back(kernel::MechanismValue(std::move(typedFields)));
                return true;
            };
            if (binding.listValue && result.status != runtime::QueryEvaluationStatus::Empty)
            {
                const auto* list = result.items.size() == 1
                    ? std::get_if<kernel::MechanismValue::List>(&result.items.front().value.data) : nullptr;
                if (!list) { result.status = runtime::QueryEvaluationStatus::Fault; result.message = "projection requires one List value"; }
                else for (const auto& value : *list)
                    if (!append(value, 0)) { result.status = runtime::QueryEvaluationStatus::Fault; break; }
            }
            else for (const auto& item : result.items)
                if (!append(item.value, item.subject.kind == kernel::AlgorithmSemanticScopeSubjectKind::Value ? 0 : item.subject.id))
                {
                    result.status = runtime::QueryEvaluationStatus::Fault;
                    break;
                }
            if (exceeded) result.status = runtime::QueryEvaluationStatus::BudgetExceeded;
            if (result || result.status == runtime::QueryEvaluationStatus::Empty)
            {
                auto& previous = lists_[binding.name];
                model.revision = previous.revision + (model != previous ? 1 : 0);
                previous = model;
                data.SetList(binding.name, std::move(model));
                published_.push_back(binding.name);
                typedLists.emplace(binding.name, kernel::MechanismValue(std::move(typedRows)));
            }
            else
            {
                result.span = binding.query.declaration;
                rows_.erase(binding.name);
                publish(binding.name, std::string("[" + Status(result.status) + "]"));
            }
        }
        else if (result && result.items.size() == 1)
        {
            std::map<std::string, presentation::gui::GuiDataValue> projected;
            std::map<std::string, kernel::MechanismValue> typedProjected;
            for (const auto& field : binding.fields)
            {
                if (!budget.Consume())
                {
                    result.status = runtime::QueryEvaluationStatus::BudgetExceeded;
                    result.message = "GUI projection budget exhausted";
                    result.span = binding.query.declaration;
                    break;
                }
                kernel::MechanismValue metadata;
                const auto* value = project(result.items.front().value, field, metadata);
                if (!value || value->Kind() == kernel::MechanismValueKind::Null)
                {
                    result.status = runtime::QueryEvaluationStatus::Fault;
                    result.message = "missing projected field: " + field.second.path;
                    result.span = binding.query.declaration;
                    break;
                }
                projected.emplace(binding.name + "." + field.first, Scalar(*value));
                typedProjected.emplace(binding.name + "." + field.first, *value);
            }
            if (result)
            {
                publish(binding.name, Scalar(result.items.front().value));
                for (auto& field : projected) publish(field.first, std::move(field.second));
                typedData.emplace(binding.name, result.items.front().value);
                typedData.insert(std::make_move_iterator(typedProjected.begin()), std::make_move_iterator(typedProjected.end()));
            }
        }
        else publish(binding.name, std::string("[" + Status(result.status) + "]"));
        publish(binding.name + ".status", Status(result.status));
        publish(binding.name + ".message", result.message);
        publish(binding.name + ".available", static_cast<bool>(result));
        typedData.emplace(binding.name + ".status", kernel::MechanismValue(Status(result.status)));
        typedData.emplace(binding.name + ".message", kernel::MechanismValue(result.message));
        typedData.emplace(binding.name + ".available", kernel::MechanismValue(static_cast<bool>(result)));
        profile.projectionMicroseconds = ElapsedMicroseconds(projectionStarted);
        profile.instructionsConsumed = budget.Report().instructionsConsumed - (allowance.local ? 0 : consumedBefore);
        batch.Record(binding.name, false, result, budget, consumedBefore);
        profile.elapsedMicroseconds = ElapsedMicroseconds(queryStarted);
        profiles_.emplace(binding.name, profile);
        results_.emplace(binding.name, std::move(result));
    }
    ReportProfile(ElapsedMicroseconds(started));
}

const kernel::MechanismValue* GuiQueryPublisher::FindValue(const std::string& query,
    std::optional<std::uint64_t> row, std::string_view path) const
{
    const auto result = results_.find(query);
    if (result == results_.end() || !result->second) return nullptr;
    if (!row)
        return result->second.items.size() == 1 ? Member(result->second.items.front().value, path) : nullptr;
    const auto collection = rows_.find(query);
    if (collection == rows_.end()) return nullptr;
    const auto found = collection->second.find(*row);
    return found == collection->second.end() ? nullptr : Member(found->second, path);
}

bool GuiQueryPublisher::IsCurrent(const runtime::WorldQuerySnapshot& world,
    const kernel::FrozenRuntimeCatalog& catalog) const
{
    return publishedWorld_ && catalog_ == &catalog && snapshot_ == &world && publication_ == world.Publication()
        && revision_ == world.Revision() && tick_ == world.Tick() && snapshotGuard_
        && SameSnapshotStorage(world, *snapshotGuard_);
}

bool GuiQueryPublisher::PublishesKey(std::string_view key) const
{
    const auto normalized = DataKey(std::string(key));
    return std::any_of(published_.begin(), published_.end(), [&](const auto& published) {
        return DataKey(published) == normalized;
    });
}

bool GuiQueryPublisher::HasSubjectBinding(std::string_view name) const
{
    return plan_->subjectNames.find(std::string(name)) != plan_->subjectNames.end();
}

}
