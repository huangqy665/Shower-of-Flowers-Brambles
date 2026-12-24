#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "gui_data_value.hpp"
#include "gui_interpreter.hpp"
#include "gui_list_model.hpp"

namespace dillen::presentation::gui
{

std::string GuiDataValueToText(const GuiDataValue& value);
double GuiDataValueToNumber(const GuiDataValue& value);
bool GuiDataValueToBool(const GuiDataValue& value);

class GuiDataRegistry;

class GuiCondition
{
public:
    using Resolver = std::function<std::optional<bool>(std::string_view)>;
    explicit GuiCondition(std::string expression);
    bool Evaluate(const GuiDataRegistry& data, const Resolver& resolveLeaf = {}) const;

private:
    friend class GuiConditions;
    enum class Op { Empty, Any, All, Not, Truth, Equal, Different, GreaterEqual, LessEqual, Greater, Less };
    Op op_ = Op::Empty;
    std::vector<GuiCondition> children_;
    std::string leaf_, left_, right_;
    std::optional<GuiDataValue> literal_;
};

class GuiConditions
{
public:
    explicit GuiConditions(std::shared_ptr<const GuiConditions> parent = {}) : parent_(std::move(parent)) {}
    void Prepare(const std::string& expression);
    const GuiCondition* Find(std::string_view expression) const;

private:
    std::shared_ptr<const GuiConditions> parent_;
    std::map<std::string, GuiCondition, std::less<>> expressions_;
};

class GuiDataRegistry
{
public:
    void Clear();
    void PrepareListConditions(GuiConditions& conditions) const;
    void SetConditions(std::shared_ptr<const GuiConditions> conditions) { conditions_ = std::move(conditions); }
    const std::shared_ptr<const GuiConditions>& Conditions() const { return conditions_; }

    void Set(
        std::string name,
        GuiDataValue value
    );

    void Set(
        std::string name,
        bool value
    );

    void Set(
        std::string name,
        int64_t value
    );

    void Set(
        std::string name,
        int value
    );

    void Set(
        std::string name,
        uint64_t value
    );

    void Set(
        std::string name,
        double value
    );

    void Set(
        std::string name,
        std::string value
    );

    void Set(
        std::string name,
        const char* value
    );

    void SetList(
        std::string name,
        GuiListModel value
    );

    bool Remove(std::string_view name);

    bool RemoveList(std::string_view name);

    const GuiDataValue* Find(
        std::string_view name
    ) const;

    const GuiListModel* FindList(
        std::string_view name
    ) const;

    const GuiListItem* FindStableListItem(
        const std::string& source,
        std::uint64_t identity
    ) const;

    std::string ResolveText(
        std::string_view name
    ) const;

    double ResolveNumber(
        std::string_view name
    ) const;

    bool ResolveBool(
        std::string_view name
    ) const;

    bool EvaluateCondition(
        std::string_view expression,
        const std::function<std::optional<bool>(std::string_view)>& resolveLeaf = {}
    ) const;

    gui::GuiLayoutContext MakeLayoutContext() const;

    std::string ResolveDataPath(
        std::string_view path,
        int depth = 0
    ) const;

private:
    std::shared_ptr<const GuiConditions> conditions_;
    std::unordered_map<std::string, GuiDataValue> values_;
    std::unordered_map<std::string, GuiListModel> lists_;
};

}
