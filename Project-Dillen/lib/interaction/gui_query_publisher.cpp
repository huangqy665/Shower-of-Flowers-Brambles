#include "gui_query_publisher.hpp"

#include <set>
#include <algorithm>
#include <cctype>
#include <type_traits>

#include "algorithm_execution_budget.hpp"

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
        const auto subject = asset.properties.find("subject_role");
        if (subject == asset.properties.end() || subject->second.empty())
        {
            message = asset.canonicalName + ": missing subject_role";
            return false;
        }
        for (const auto& declared : asset.queries)
        {
            Binding binding{declared.name, subject->second, {}};
            const auto name = DataKey(binding.name);
            bool unique = !name.empty() && name == binding.name;
            for (const auto& key : {name, name + ".status", name + ".message", name + ".available"})
                unique = names.insert(key).second && unique;
            if (!unique)
            {
                message = "duplicate GUI query: " + binding.name;
                return false;
            }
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
    message.clear();
    return true;
}

void GuiQueryPublisher::Publish(const runtime::WorldQuerySnapshot& world, const kernel::FrozenRuntimeCatalog& catalog,
    const std::map<std::string, runtime::QuerySubject>& subjects,
    presentation::gui::GuiDataRegistry& data, const kernel::AlgorithmExecutionPolicy& policy)
{
    for (const auto& key : published_) { data.Remove(key); data.RemoveList(key); }
    published_.clear();
    results_.clear();
    runtime::AlgorithmExecutionBudget budget(policy);
    const auto publish = [&](const std::string& key, presentation::gui::GuiDataValue value) {
        data.Set(key, std::move(value));
        published_.push_back(key);
    };
    for (const auto& binding : bindings_)
    {
        runtime::QueryEvaluationResult result;
        const auto subject = subjects.find(binding.subject);
        if (subject == subjects.end() || (!subject->second.id && subject->second.kind != kernel::QuerySubjectKind::World))
        {
            result.status = runtime::QueryEvaluationStatus::Missing;
            result.message = "missing GUI subject role: " + binding.subject;
            result.span = binding.query.declaration;
        }
        else result = runtime::EvaluateQueryBinding(binding.query, world, catalog, subject->second, budget);
        publish(binding.name + ".status", Status(result.status));
        publish(binding.name + ".message", result.message);
        publish(binding.name + ".available", static_cast<bool>(result));
        if (result && binding.query.cardinality == kernel::QueryCardinality::Many)
        {
            presentation::gui::GuiListModel model;
            std::set<std::uint64_t> identities;
            for (const auto& item : result.items)
            {
                if (item.subject.kind == kernel::AlgorithmSemanticScopeSubjectKind::Value
                    || !item.subject.id || !identities.insert(item.subject.id).second)
                {
                    result.status = runtime::QueryEvaluationStatus::Fault;
                    result.message = "GUI collection requires unique stable subject identities";
                    result.span = binding.query.declaration;
                    break;
                }
                presentation::gui::GuiListItem row;
                row.id = item.subject.id;
                row.fields["value"] = Scalar(item.value);
                row.text = presentation::gui::GuiDataValueToText(row.fields["value"]);
                if (const auto* object = std::get_if<kernel::MechanismValue::Object>(&item.value.data))
                    for (const auto& field : *object) row.fields[DataKey(field.first)] = Scalar(field.second);
                model.items.push_back(std::move(row));
            }
            if (result)
            {
                auto& previous = lists_[binding.name];
                model.revision = previous.revision + (model != previous ? 1 : 0);
                previous = model;
                data.SetList(binding.name, std::move(model));
                published_.push_back(binding.name);
            }
            else publish(binding.name, std::string("[" + Status(result.status) + "]"));
        }
        else if (result && result.items.size() == 1) publish(binding.name, Scalar(result.items.front().value));
        else publish(binding.name, std::string("[" + Status(result.status) + "]"));
        publish(binding.name + ".status", Status(result.status));
        publish(binding.name + ".message", result.message);
        publish(binding.name + ".available", static_cast<bool>(result));
        results_.emplace(binding.name, std::move(result));
    }
}

}
