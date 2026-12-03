#pragma once

#include <type_traits>

#include "algorithm_execution_budget.hpp"
#include "gui_data.hpp"
#include "mechanism_value.hpp"

namespace dillen::adapter {

inline kernel::MechanismValue GuiBindingValue(const presentation::gui::GuiDataValue& value)
{
    return std::visit([](const auto& item) -> kernel::MechanismValue {
        if constexpr (std::is_same_v<std::decay_t<decltype(item)>, std::monostate>) return {};
        else return kernel::MechanismValue(item);
    }, value);
}

inline bool ReadGuiBindingValue(const presentation::gui::GuiDataRegistry& data,
    const std::string& scalarName, const std::string& listName,
    runtime::AlgorithmExecutionBudget& budget, kernel::MechanismValue& output, std::string& message)
{
    if (!budget.Consume()) { message = "GUI input budget exhausted"; return false; }
    const auto& key = scalarName.empty() ? listName : scalarName;
    const auto* available = data.Find(key + ".available");
    if (available && (!std::get_if<bool>(available) || !std::get<bool>(*available)))
    { message = "GUI input is unavailable: " + key; return false; }
    if (!scalarName.empty())
    {
        const auto* value = data.Find(scalarName);
        if (!value) { message = "GUI input is missing: " + scalarName; return false; }
        output = GuiBindingValue(*value);
        return true;
    }
    const auto* list = data.FindList(listName);
    if (!list) { message = "GUI input list is missing: " + listName; return false; }
    kernel::MechanismValue::List values;
    for (const auto& row : list->items)
    {
        if (!budget.Consume()) { message = "GUI input budget exhausted"; return false; }
        kernel::MechanismValue::Object fields;
        for (const auto& field : row.fields)
        {
            if (!budget.Consume()) { message = "GUI input budget exhausted"; return false; }
            fields.emplace(field.first, GuiBindingValue(field.second));
        }
        values.push_back(kernel::MechanismValue(std::move(fields)));
    }
    output = kernel::MechanismValue(std::move(values));
    return true;
}

}
