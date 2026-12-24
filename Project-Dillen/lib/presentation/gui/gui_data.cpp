#include "gui_data.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace dillen::presentation::gui
{

namespace
{

std::string Trim(std::string value)
{
    const auto notSpace = [](unsigned char character)
    {
        return !std::isspace(character);
    };
    value.erase(
        value.begin(),
        std::find_if(value.begin(), value.end(), notSpace)
    );
    value.erase(
        std::find_if(
            value.rbegin(),
            value.rend(),
            notSpace
        ).base(),
        value.end()
    );
    return value;
}

std::string Normalize(std::string value)
{
    value = Trim(std::move(value));
    std::transform(
        value.begin(),
        value.end(),
        value.begin(),
        [](unsigned char character)
        {
            return static_cast<char>(std::tolower(character));
        }
    );
    return value;
}

bool IsTruthy(std::string value)
{
    value = Normalize(std::move(value));
    return value == "yes"
        || value == "true"
        || value == "1"
        || value == "on";
}

std::size_t FindConditionOperator(std::string_view expression, std::string_view operation)
{
    std::size_t depth = 0;
    char quote = 0;
    for (std::size_t index = 0; index < expression.size(); ++index)
    {
        const char character = expression[index];
        if (quote)
        {
            if (character == '\\' && index + 1 < expression.size()) ++index;
            else if (character == quote) quote = 0;
            continue;
        }
        if (character == '\'' || character == '"')
        {
            quote = character;
            continue;
        }
        if (character == '(') ++depth;
        else if (character == ')' && depth) --depth;
        if (!depth && expression.substr(index, operation.size()) == operation) return index;
    }
    return std::string_view::npos;
}

std::vector<std::string> Split(
    const std::string& expression,
    const std::string& separator
)
{
    std::vector<std::string> parts;
    std::string_view remaining(expression);
    auto position = FindConditionOperator(remaining, separator);
    while (position != std::string_view::npos)
    {
        parts.emplace_back(remaining.substr(0, position));
        remaining.remove_prefix(position + separator.size());
        position = FindConditionOperator(remaining, separator);
    }
    parts.emplace_back(remaining);
    return parts;
}

std::string ValueToText(const GuiDataValue& value)
{
    if (const auto* boolean = std::get_if<bool>(&value))
    {
        return *boolean ? "true" : "false";
    }

    if (const auto* integer = std::get_if<int64_t>(&value))
    {
        return std::to_string(*integer);
    }

    if (const auto* number = std::get_if<double>(&value))
    {
        std::ostringstream stream;
        stream << std::setprecision(15) << *number;
        return stream.str();
    }

    if (const auto* string = std::get_if<std::string>(&value))
    {
        return *string;
    }

    return {};
}

double TextToNumber(const std::string& value)
{
    char* end = nullptr;
    const double number = std::strtod(value.c_str(), &end);
    return end == value.c_str() ? 0.0 : number;
}

std::optional<GuiDataValue> NumericLiteral(const std::string& text)
{
    std::string_view digits(text);
    if (digits.size() > 1 && digits.front() == '+' && std::isdigit(static_cast<unsigned char>(digits[1]))) digits.remove_prefix(1);
    std::int64_t integer = 0;
    const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), integer);
    if (parsed.ec == std::errc{} && parsed.ptr == digits.data() + digits.size()) return integer;
    char* end = nullptr;
    const double decimal = std::strtod(text.c_str(), &end);
    if (end != text.c_str() && end == text.c_str() + text.size() && std::isfinite(decimal)) return decimal;
    return std::nullopt;
}

int CompareIntegerDecimal(std::int64_t integer, double decimal)
{
    constexpr double limit = 9223372036854775808.0;
    if (decimal >= limit) return -1;
    if (decimal < -limit) return 1;
    const auto whole = std::trunc(decimal);
    const auto truncated = static_cast<std::int64_t>(whole);
    if (integer < truncated) return -1;
    if (integer > truncated) return 1;
    return whole < decimal ? -1 : whole > decimal ? 1 : 0;
}

std::optional<int> CompareNumbers(const GuiDataValue& left, const GuiDataValue& right)
{
    const auto* leftInteger = std::get_if<std::int64_t>(&left);
    const auto* rightInteger = std::get_if<std::int64_t>(&right);
    if (leftInteger && rightInteger)
        return *leftInteger < *rightInteger ? -1 : *leftInteger > *rightInteger ? 1 : 0;
    const auto* leftDecimal = std::get_if<double>(&left);
    const auto* rightDecimal = std::get_if<double>(&right);
    if ((!leftInteger && !leftDecimal) || (!rightInteger && !rightDecimal)) return std::nullopt;
    if ((leftDecimal && !std::isfinite(*leftDecimal)) || (rightDecimal && !std::isfinite(*rightDecimal))) return std::nullopt;
    if (leftInteger) return CompareIntegerDecimal(*leftInteger, *rightDecimal);
    if (rightInteger) return -CompareIntegerDecimal(*rightInteger, *leftDecimal);
    return *leftDecimal < *rightDecimal ? -1 : *leftDecimal > *rightDecimal ? 1 : 0;
}

}

std::string GuiDataValueToText(const GuiDataValue& value)
{
    return ValueToText(value);
}

double GuiDataValueToNumber(const GuiDataValue& value)
{
    if (const auto* integer = std::get_if<int64_t>(&value))
    {
        return static_cast<double>(*integer);
    }
    if (const auto* number = std::get_if<double>(&value))
    {
        return *number;
    }
    if (const auto* boolean = std::get_if<bool>(&value))
    {
        return *boolean ? 1.0 : 0.0;
    }
    return TextToNumber(ValueToText(value));
}

bool GuiDataValueToBool(const GuiDataValue& value)
{
    return IsTruthy(ValueToText(value));
}

void GuiDataRegistry::Clear()
{
    values_.clear();
    lists_.clear();
}

void GuiDataRegistry::PrepareListConditions(GuiConditions& conditions) const
{
    for (const auto& entry : lists_)
        for (const auto& item : entry.second.items)
            for (const auto* key : {"visiblewhen", "enabledwhen"})
                if (const auto* expression = item.Find(key)) conditions.Prepare(ValueToText(*expression));
}

void GuiDataRegistry::Set(
    std::string name,
    GuiDataValue value
)
{
    values_[Normalize(std::move(name))] = std::move(value);
}

void GuiDataRegistry::Set(
    std::string name,
    bool value
)
{
    Set(std::move(name), GuiDataValue(value));
}

void GuiDataRegistry::Set(
    std::string name,
    int64_t value
)
{
    Set(std::move(name), GuiDataValue(value));
}

void GuiDataRegistry::Set(
    std::string name,
    int value
)
{
    Set(std::move(name), static_cast<int64_t>(value));
}

void GuiDataRegistry::Set(
    std::string name,
    uint64_t value
)
{
    Set(
        std::move(name),
        static_cast<int64_t>(value)
    );
}

void GuiDataRegistry::Set(
    std::string name,
    double value
)
{
    Set(std::move(name), GuiDataValue(value));
}

void GuiDataRegistry::Set(
    std::string name,
    std::string value
)
{
    Set(std::move(name), GuiDataValue(std::move(value)));
}

void GuiDataRegistry::Set(
    std::string name,
    const char* value
)
{
    Set(
        std::move(name),
        std::string(value ? value : "")
    );
}

void GuiDataRegistry::SetList(
    std::string name,
    GuiListModel value
)
{
    lists_[Normalize(std::move(name))] = std::move(value);
}

bool GuiDataRegistry::Remove(std::string_view name)
{
    return values_.erase(Normalize(std::string(name))) > 0;
}

bool GuiDataRegistry::RemoveList(std::string_view name)
{
    return lists_.erase(Normalize(std::string(name))) > 0;
}

const GuiDataValue* GuiDataRegistry::Find(
    std::string_view name
) const
{
    const auto iterator = values_.find(Normalize(std::string(name)));
    return iterator == values_.end() ? nullptr : &iterator->second;
}

const GuiListModel* GuiDataRegistry::FindList(
    std::string_view name
) const
{
    const auto iterator = lists_.find(Normalize(std::string(name)));
    return iterator == lists_.end() ? nullptr : &iterator->second;
}

const GuiListItem* GuiDataRegistry::FindStableListItem(
    const std::string& source,
    std::uint64_t identity
) const
{
    if (!identity || source.empty()) return nullptr;
    const auto* list = FindList(source);
    const auto* available = Find(source + ".available");
    if (!list || (available && !GuiDataValueToBool(*available))) return nullptr;
    const GuiListItem* selected = nullptr;
    for (const auto& item : list->items)
    {
        if (item.id != identity) continue;
        if (selected) return nullptr;
        selected = &item;
    }
    return selected;
}

std::string GuiDataRegistry::ResolveDataPath(
    std::string_view path,
    int depth
) const
{
    std::string resolved(path);
    if (depth >= 8)
    {
        return resolved;
    }

    size_t open = resolved.find('{');
    while (open != std::string::npos)
    {
        const size_t close = resolved.find('}', open + 1);
        if (close == std::string::npos)
        {
            break;
        }

        const std::string binding = resolved.substr(
            open + 1,
            close - open - 1
        );
        const std::string bindingPath = ResolveDataPath(
            binding,
            depth + 1
        );
        const GuiDataValue* bindingValue = Find(bindingPath);
        const std::string replacement = bindingValue
            ? ValueToText(*bindingValue)
            : std::string{};
        resolved.replace(
            open,
            close - open + 1,
            replacement
        );
        open = resolved.find('{', open + replacement.size());
    }
    return resolved;
}

std::string GuiDataRegistry::ResolveText(
    std::string_view name
) const
{
    const GuiDataValue* value = Find(ResolveDataPath(name));
    return value ? ValueToText(*value) : std::string{};
}

double GuiDataRegistry::ResolveNumber(
    std::string_view name
) const
{
    const GuiDataValue* value = Find(ResolveDataPath(name));
    if (!value)
    {
        return 0.0;
    }
    if (const auto* integer = std::get_if<int64_t>(value))
    {
        return static_cast<double>(*integer);
    }
    if (const auto* number = std::get_if<double>(value))
    {
        return *number;
    }
    if (const auto* boolean = std::get_if<bool>(value))
    {
        return *boolean ? 1.0 : 0.0;
    }
    return TextToNumber(ValueToText(*value));
}

bool GuiDataRegistry::ResolveBool(
    std::string_view name
) const
{
    const GuiDataValue* value = Find(ResolveDataPath(name));
    return value && IsTruthy(ValueToText(*value));
}

GuiCondition::GuiCondition(std::string expression)
{
    auto value = Trim(std::move(expression));
    while (value.size() >= 2 && value.front() == '(' && value.back() == ')'
        && FindConditionOperator(value, ")") == value.size() - 1)
        value = Trim(value.substr(1, value.size() - 2));
    if (value.empty()) return;
    for (const auto op : {Op::Any, Op::All})
    {
        auto parts = Split(value, op == Op::Any ? "||" : "&&");
        if (parts.size() <= 1) continue;
        op_ = op;
        children_.reserve(parts.size());
        for (auto& part : parts) children_.emplace_back(std::move(part));
        return;
    }
    if (value.front() == '!')
    {
        op_ = Op::Not;
        children_.emplace_back(value.substr(1));
        return;
    }
    leaf_ = std::move(value);
    static constexpr std::pair<std::string_view, Op> operators[] = {
        {"==", Op::Equal}, {"!=", Op::Different}, {">=", Op::GreaterEqual},
        {"<=", Op::LessEqual}, {">", Op::Greater}, {"<", Op::Less}
    };
    for (const auto& [symbol, op] : operators)
    {
        const auto position = FindConditionOperator(leaf_, symbol);
        if (position == std::string::npos) continue;
        op_ = op;
        left_ = Trim(leaf_.substr(0, position));
        right_ = Trim(leaf_.substr(position + symbol.size()));
        if (op == Op::Equal || op == Op::Different)
        {
            left_ = Normalize(std::move(left_));
            if (right_.size() >= 2 && ((right_.front() == '"' && right_.back() == '"')
                || (right_.front() == '\'' && right_.back() == '\'')))
                right_ = right_.substr(1, right_.size() - 2);
            right_ = Normalize(std::move(right_));
        }
        else literal_ = NumericLiteral(right_);
        return;
    }
    op_ = Op::Truth;
    left_ = Normalize(leaf_);
}

bool GuiCondition::Evaluate(const GuiDataRegistry& data, const Resolver& resolveLeaf) const
{
    const auto evaluate = [&](const auto& child) { return child.Evaluate(data, resolveLeaf); };
    if (op_ == Op::Empty) return true;
    if (op_ == Op::Any) return std::any_of(children_.begin(), children_.end(), evaluate);
    if (op_ == Op::All) return std::all_of(children_.begin(), children_.end(), evaluate);
    if (op_ == Op::Not) return !evaluate(children_.front());
    if (resolveLeaf)
        if (const auto delegated = resolveLeaf(leaf_)) return *delegated;
    const auto* actual = data.Find(data.ResolveDataPath(left_));
    if (op_ == Op::Truth) return IsTruthy(actual ? ValueToText(*actual) : left_);
    if (op_ == Op::Equal || op_ == Op::Different)
    {
        const bool same = (actual ? Normalize(ValueToText(*actual)) : left_) == right_;
        return op_ == Op::Equal ? same : !same;
    }
    const auto* expected = literal_ ? &*literal_ : data.Find(data.ResolveDataPath(right_));
    if (!actual || !expected) return false;
    const auto comparison = CompareNumbers(*actual, *expected);
    if (!comparison) return false;
    if (op_ == Op::GreaterEqual) return *comparison >= 0;
    if (op_ == Op::LessEqual) return *comparison <= 0;
    if (op_ == Op::Greater) return *comparison > 0;
    return *comparison < 0;
}

void GuiConditions::Prepare(const std::string& expression)
{
    if (expression.empty()) return;
    const auto [entry, inserted] = expressions_.try_emplace(expression, expression);
    if (!inserted) return;
    const auto indexLeaves = [&](const auto& self, const GuiCondition& condition) -> void {
        if (!condition.leaf_.empty()) expressions_.try_emplace(condition.leaf_, condition);
        for (const auto& child : condition.children_) self(self, child);
    };
    indexLeaves(indexLeaves, entry->second);
}

const GuiCondition* GuiConditions::Find(std::string_view expression) const
{
    const auto found = expressions_.find(expression);
    if (found != expressions_.end()) return &found->second;
    return parent_ ? parent_->Find(expression) : nullptr;
}

bool GuiDataRegistry::EvaluateCondition(std::string_view expression, const GuiCondition::Resolver& resolveLeaf) const
{
    if (expression.empty()) return true;
    if (conditions_)
    {
        if (const auto* prepared = conditions_->Find(expression)) return prepared->Evaluate(*this, resolveLeaf);
        if (expression.find_first_of("!<>=&|()") != std::string_view::npos)
            throw std::logic_error("GUI condition was not prepared: " + std::string(expression));
        if (resolveLeaf)
            if (const auto delegated = resolveLeaf(expression)) return *delegated;
        const auto name = Normalize(std::string(expression));
        const auto* actual = Find(ResolveDataPath(name));
        return IsTruthy(actual ? ValueToText(*actual) : name);
    }
    return GuiCondition(std::string(expression)).Evaluate(*this, resolveLeaf);
}

gui::GuiLayoutContext GuiDataRegistry::MakeLayoutContext() const
{
    gui::GuiLayoutContext context{
        [this](std::string_view expression)
        {
            return EvaluateCondition(expression);
        },
        [this](std::string_view name)
        {
            return ResolveText(name);
        },
        [this](std::string_view name)
            -> const GuiListModel*
        {
            return FindList(ResolveDataPath(name));
        },
        [this](std::string_view name)
        {
            return ResolveNumber(name);
        }
    };
    context.dataPathResolver = [this](std::string_view path) { return ResolveDataPath(path); };
    context.conditions = conditions_;
    return context;
}

}
