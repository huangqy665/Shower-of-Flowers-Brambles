#include "gui_query_publisher.hpp"

#include <set>
#include <algorithm>
#include <cctype>
#include <type_traits>
#include <limits>

#include "algorithm_execution_budget.hpp"
#include "gui_binding_value.hpp"

namespace dillen::adapter {
namespace {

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

const kernel::MechanismValue* Member(const kernel::MechanismValue& value, std::string_view path)
{
    const auto* current = &value;
    while (!path.empty())
    {
        const auto separator = path.find('/');
        const auto key = path.substr(0, separator);
        const auto* object = std::get_if<kernel::MechanismValue::Object>(&current->data);
        if (!object || key.empty()) return nullptr;
        const auto found = object->find(std::string(key));
        if (found == object->end()) return nullptr;
        current = &found->second;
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

std::uint64_t Identity(const kernel::MechanismValue* value)
{
    if (!value) return 0;
    if (const auto* integer = std::get_if<std::int64_t>(&value->data))
        return *integer > 0 ? static_cast<std::uint64_t>(*integer) : 0;
    if (const auto* reference = std::get_if<kernel::MechanismReference>(&value->data)) return reference->value;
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

}

bool GuiQueryPublisher::Bind(const std::vector<presentation_contract::PresentationAsset>& assets,
    const kernel::FrozenRuntimeCatalog& catalog, std::string& message)
{
    std::vector<Binding> candidate;
    std::set<std::string> names;
    for (const auto& asset : assets)
    {
        if (asset.kind != "gui_query_binding") continue;
        for (const auto& projection : asset.content)
        {
            if (projection.key == "input" || projection.key == "role")
            {
                const bool input = projection.key == "input";
                if (!Properties(projection, input ? std::initializer_list<std::string_view>{"query", "name", "data", "list"}
                    : std::initializer_list<std::string_view>{"query", "name", "source"}, message)) return false;
                const auto query = Property(projection, "query"), name = Property(projection, "name");
                if (name.empty() || std::none_of(asset.queries.begin(), asset.queries.end(), [&](const auto& declared) {
                    if (!query.empty() && query != declared.name) return false;
                    if (input) return std::any_of(declared.binding.inputs.begin(), declared.binding.inputs.end(),
                        [&](const auto& field) { return field.name == name; });
                    return std::any_of(declared.binding.roles.begin(), declared.binding.roles.end(),
                        [&](const auto& role) { return role.schema.name == name; });
                })) { message = "Query input/role binding has no matching declaration: " + name; return false; }
                continue;
            }
            if (projection.key != "projection") continue;
            const auto name = Property(projection, "query");
            if (std::none_of(asset.queries.begin(), asset.queries.end(), [&](const auto& declared) { return declared.name == name; }))
            { message = "projection names an undeclared Query: " + name; return false; }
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
            bool projected = false;
            for (const auto& projection : asset.content)
            {
                if (projection.key != "projection" || Property(projection, "query") != declared.name) continue;
                if (projected) { message = "duplicate query projection: " + declared.name; return false; }
                projected = true;
                const auto mode = Property(projection, "rows");
                if (!mode.empty() && mode != "results" && mode != "list")
                { message = "invalid query projection rows: " + declared.name; return false; }
                binding.listValue = mode == "list";
                binding.rowKey = Property(projection, "row_key");
                if (binding.listValue && binding.rowKey.empty())
                { message = "value list requires explicit row_key: " + declared.name; return false; }
                for (const auto& field : projection.children)
                    if (field.key == "field")
                    {
                        if (!Properties(field, {"name", "path"}, message)) return false;
                        const auto name = Property(field, "name"), path = Property(field, "path");
                        if (name.empty() || name != DataKey(name) || path.empty()
                            || !binding.fields.emplace(name, path).second)
                        { message = "invalid or duplicate query projection field: " + declared.name; return false; }
                    }
            }
            for (const auto& node : asset.content)
            {
                const auto query = Property(node, "query"), name = Property(node, "name");
                if (!query.empty() && query != declared.name) continue;
                if (node.key == "input" && std::any_of(declared.binding.inputs.begin(), declared.binding.inputs.end(),
                    [&](const auto& field) { return field.name == name; }))
                {
                    Binding::Input input{name, Property(node, "data"), Property(node, "list")};
                    if (input.data.empty() == input.list.empty() || std::any_of(binding.inputs.begin(), binding.inputs.end(),
                        [&](const auto& previous) { return previous.name == name; }))
                    { message = "invalid or duplicate Query input source: " + name; return false; }
                    binding.inputs.push_back(std::move(input));
                }
                else if (node.key == "role" && std::any_of(declared.binding.roles.begin(), declared.binding.roles.end(),
                    [&](const auto& role) { return role.schema.name == name; }))
                {
                    const auto source = Property(node, "source");
                    if (source.empty() || !binding.roles.emplace(name, source).second)
                    { message = "invalid or duplicate Query role source: " + name; return false; }
                }
            }
            const auto name = DataKey(binding.name);
            bool unique = !name.empty() && name == binding.name;
            for (const auto& key : {name, name + ".status", name + ".message", name + ".available"})
                unique = names.insert(key).second && unique;
            if (!unique)
            {
                message = "duplicate GUI query: " + binding.name;
                return false;
            }
            if (!binding.listValue && declared.binding.cardinality != kernel::QueryCardinality::Many)
                for (const auto& field : binding.fields)
                    if (!names.insert(name + "." + field.first).second)
                    { message = "query projection key collision: " + name + "." + field.first; return false; }
            if (!kernel::CompileQueryBinding(declared.binding, catalog, binding.query, message))
            {
                message = asset.canonicalName + "/" + binding.name + ": " + message;
                return false;
            }
            candidate.push_back(std::move(binding));
        }
    }
    bindings_ = std::move(candidate);
    results_.clear();
    rows_.clear();
    lists_.clear();
    catalog_ = &catalog;
    publishedWorld_ = false;
    message.clear();
    return true;
}

void GuiQueryPublisher::Publish(const runtime::WorldQuerySnapshot& world, const kernel::FrozenRuntimeCatalog& catalog,
    const std::map<std::string, runtime::QuerySubject>& subjects,
    presentation::gui::GuiDataRegistry& data, const kernel::AlgorithmExecutionPolicy& policy,
    const kernel::MechanismValue::Object& inputs)
{
    for (const auto& key : published_) { data.Remove(key); data.RemoveList(key); }
    published_.clear();
    results_.clear();
    rows_.clear();
    publishedWorld_ = &catalog == catalog_;
    revision_ = world.Revision();
    tick_ = world.Tick();
    publication_ = world.Publication();
    snapshot_ = &world;
    runtime::AlgorithmExecutionBudget budget(policy);
    const auto publish = [&](const std::string& key, presentation::gui::GuiDataValue value) {
        data.Set(key, std::move(value));
        published_.push_back(key);
    };
    for (const auto& binding : bindings_)
    {
        runtime::QueryEvaluationResult result;
        const auto subject = subjects.find(binding.subject);
        const auto selectedSubject = subject == subjects.end() ? runtime::QuerySubject{kernel::QuerySubjectKind::World, 0} : subject->second;
        if (!publishedWorld_)
        {
            result.status = runtime::QueryEvaluationStatus::Fault;
            result.message = "GUI Query Catalog differs from its frozen binding";
            result.span = binding.query.declaration;
        }
        else if ((subject == subjects.end() && binding.query.subject != kernel::QuerySubjectKind::World)
            || (!selectedSubject.id && selectedSubject.kind != kernel::QuerySubjectKind::World))
        {
            result.status = runtime::QueryEvaluationStatus::Missing;
            result.message = "missing GUI subject role: " + binding.subject;
            result.span = binding.query.declaration;
        }
        else
        {
            std::vector<std::optional<std::vector<kernel::MechanismReference>>> roles;
            for (const auto& role : binding.query.roles)
            {
                const auto alias = binding.roles.find(role.schema.name);
                const auto value = subjects.find(alias == binding.roles.end() ? role.schema.name : alias->second);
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
            bool validInputs = true;
            for (const auto& input : binding.inputs)
            {
                kernel::MechanismValue value;
                if (selectedInputs.count(input.name))
                { result.message = "Query input supplied twice: " + input.name; validInputs = false; break; }
                if (!ReadGuiBindingValue(data, input.data, input.list, budget, value, result.message))
                { validInputs = false; break; }
                selectedInputs.emplace(input.name, std::move(value));
            }
            if (validInputs) result = runtime::EvaluateQueryBinding(binding.query, world, catalog, selectedSubject, budget, roles, &selectedInputs);
            else
            {
                result.status = budget.Status() == runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded
                    ? runtime::QueryEvaluationStatus::BudgetExceeded : runtime::QueryEvaluationStatus::Fault;
                result.span = binding.query.declaration;
            }
        }
        publish(binding.name + ".status", Status(result.status));
        publish(binding.name + ".message", result.message);
        publish(binding.name + ".available", static_cast<bool>(result));
        if (result && (binding.query.cardinality == kernel::QueryCardinality::Many || binding.listValue))
        {
            presentation::gui::GuiListModel model;
            std::set<std::uint64_t> identities;
            bool exceeded = false;
            const auto append = [&](const kernel::MechanismValue& value, std::uint64_t identity) {
                if (!budget.Consume())
                { exceeded = true; result.message = "GUI collection projection exceeded the instruction budget"; return false; }
                if (!binding.rowKey.empty()) identity = Identity(Member(value, binding.rowKey));
                if (!identity || !identities.insert(identity).second)
                { result.message = "GUI collection requires unique explicit stable identities"; return false; }
                presentation::gui::GuiListItem row;
                row.id = identity;
                row.fields["value"] = Scalar(value);
                row.text = presentation::gui::GuiDataValueToText(row.fields["value"]);
                if (binding.fields.empty())
                {
                    if (const auto* object = std::get_if<kernel::MechanismValue::Object>(&value.data))
                        for (const auto& field : *object)
                        {
                            if (!budget.Consume()) { exceeded = true; result.message = "GUI projection budget exhausted"; return false; }
                            row.fields[DataKey(field.first)] = Scalar(field.second);
                        }
                }
                else
                    for (const auto& field : binding.fields)
                    {
                        if (!budget.Consume()) { exceeded = true; result.message = "GUI projection budget exhausted"; return false; }
                        const auto* member = Member(value, field.second);
                        if (!member || std::holds_alternative<std::monostate>(Scalar(*member)))
                        { result.message = "missing or non-scalar projected field: " + field.second; return false; }
                        row.fields[field.first] = Scalar(*member);
                    }
                rows_[binding.name].emplace(identity, value);
                model.items.push_back(std::move(row));
                return true;
            };
            if (binding.listValue)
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
            if (result)
            {
                auto& previous = lists_[binding.name];
                model.revision = previous.revision + (model != previous ? 1 : 0);
                previous = model;
                data.SetList(binding.name, std::move(model));
                published_.push_back(binding.name);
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
            for (const auto& field : binding.fields)
            {
                if (!budget.Consume())
                {
                    result.status = runtime::QueryEvaluationStatus::BudgetExceeded;
                    result.message = "GUI projection budget exhausted";
                    result.span = binding.query.declaration;
                    break;
                }
                const auto* value = Member(result.items.front().value, field.second);
                if (!value || std::holds_alternative<std::monostate>(Scalar(*value)))
                {
                    result.status = runtime::QueryEvaluationStatus::Fault;
                    result.message = "missing or non-scalar projected field: " + field.second;
                    result.span = binding.query.declaration;
                    break;
                }
                projected.emplace(binding.name + "." + field.first, Scalar(*value));
            }
            if (result)
            {
                publish(binding.name, Scalar(result.items.front().value));
                for (auto& field : projected) publish(field.first, std::move(field.second));
            }
        }
        else publish(binding.name, std::string("[" + Status(result.status) + "]"));
        publish(binding.name + ".status", Status(result.status));
        publish(binding.name + ".message", result.message);
        publish(binding.name + ".available", static_cast<bool>(result));
        results_.emplace(binding.name, std::move(result));
    }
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
        && revision_ == world.Revision() && tick_ == world.Tick();
}

bool GuiQueryPublisher::PublishesKey(std::string_view key) const
{
    const auto normalized = DataKey(std::string(key));
    return std::any_of(published_.begin(), published_.end(), [&](const auto& published) {
        return DataKey(published) == normalized;
    });
}

}
