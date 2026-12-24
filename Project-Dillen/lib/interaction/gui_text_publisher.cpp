#include "gui_text_publisher.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <locale>
#include <set>
#include <sstream>
#include <utility>

namespace dillen::adapter {
namespace {

using Node = presentation_contract::PresentationAssetNode;

std::optional<std::string> OptionalProperty(const Node& node, const std::string& key)
{
    for (const auto& child : node.children) if (child.key == key) return child.value;
    return std::nullopt;
}

std::string Property(const Node& node, const std::string& key)
{
    return OptionalProperty(node, key).value_or("");
}

std::optional<std::string> TextLiteral(const Node& node, const std::string& key)
{
    auto value = OptionalProperty(node, key);
    if (!value || value->find('\\') == std::string::npos) return value;
    std::string decoded;
    decoded.reserve(value->size());
    for (std::size_t offset = 0; offset < value->size(); ++offset)
    {
        if ((*value)[offset] != '\\' || offset + 1 == value->size())
            decoded += (*value)[offset];
        else if (value->compare(offset, 4, "\\r\\n") == 0)
        {
            decoded += '\n';
            offset += 3;
        }
        else if ((*value)[offset + 1] == 'n')
        {
            decoded += '\n';
            ++offset;
        }
        else
        {
            decoded += '\\';
            decoded += (*value)[++offset];
        }
    }
    return decoded;
}

bool Shape(const Node& node, std::initializer_list<std::string_view> allowed, std::string_view repeated, std::string& message)
{
    if (!node.block) { message = "text binding must be a block"; return false; }
    std::set<std::string> seen;
    for (const auto& child : node.children)
    {
        if (!repeated.empty() && child.key == repeated && child.block) continue;
        if (child.block || !seen.insert(child.key).second
            || std::find(allowed.begin(), allowed.end(), child.key) == allowed.end())
        { message = "unknown or duplicate text binding property: " + child.key; return false; }
    }
    return true;
}

bool Available(const presentation::gui::GuiDataRegistry& data, const std::string& name)
{
    const auto* available = data.Find(name + ".available");
    const auto* value = data.Find(name);
    return value && !std::holds_alternative<std::monostate>(*value)
        && (!available || (std::get_if<bool>(available) && std::get<bool>(*available)));
}

bool Key(const std::string& name)
{
    return !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char character) {
        return (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9')
            || character == '.' || character == '_' || character == '-';
    });
}

bool Precision(const std::string& source, int& precision, std::string& message)
{
    const auto parsed = std::from_chars(source.data(), source.data() + source.size(), precision);
    if (parsed.ec != std::errc{} || parsed.ptr != source.data() + source.size()
        || precision < 0 || precision > 12)
    { message = "text precision must be an integer in [0,12]"; return false; }
    return true;
}

std::string Roman(int value)
{
    static constexpr std::pair<int, std::string_view> parts[] = {
        {1000, "M"}, {900, "CM"}, {500, "D"}, {400, "CD"}, {100, "C"}, {90, "XC"},
        {50, "L"}, {40, "XL"}, {10, "X"}, {9, "IX"}, {5, "V"}, {4, "IV"}, {1, "I"}};
    std::string output;
    for (const auto& part : parts)
        while (value >= part.first)
        {
            output += part.second;
            value -= part.first;
        }
    return output;
}

std::optional<std::uint64_t> RowIdentity(const presentation::gui::GuiDataValue& value)
{
    if (const auto* integer = std::get_if<std::int64_t>(&value))
        return *integer >= 0 ? std::optional<std::uint64_t>(static_cast<std::uint64_t>(*integer)) : std::nullopt;
    const auto* text = std::get_if<std::string>(&value);
    if (!text) return std::nullopt;
    std::uint64_t identity = 0;
    const auto parsed = std::from_chars(text->data(), text->data() + text->size(), identity);
    if (parsed.ec != std::errc{} || parsed.ptr != text->data() + text->size()) return std::nullopt;
    return identity;
}

std::vector<std::string> ConditionSources(std::string_view condition)
{
    std::vector<std::string> sources;
    bool operand = true;
    bool numericRight = false;
    bool literalRight = false;
    for (std::size_t offset = 0; offset < condition.size();)
    {
        const char character = condition[offset];
        if (character == '\'' || character == '"')
        {
            const char quote = character;
            ++offset;
            while (offset < condition.size() && condition[offset] != quote)
            {
                if (condition[offset] == '\\' && offset + 1 < condition.size()) ++offset;
                ++offset;
            }
            if (offset < condition.size()) ++offset;
            operand = false;
        }
        else if (character == '&' || character == '|')
        {
            operand = true;
            numericRight = false;
            literalRight = false;
            ++offset;
        }
        else if (std::isspace(static_cast<unsigned char>(character))
            || character == '(' || character == ')' || character == '!') ++offset;
        else if (character == '<' || character == '>')
        {
            operand = !literalRight;
            numericRight = !literalRight;
            ++offset;
            if (offset < condition.size() && condition[offset] == '=') ++offset;
        }
        else if (character == '=')
        {
            operand = false;
            literalRight = true;
            ++offset;
        }
        else
        {
            const auto begin = offset;
            while (offset < condition.size()
                && !std::isspace(static_cast<unsigned char>(condition[offset]))
                && std::string_view("()!<>=&|\"'").find(condition[offset]) == std::string_view::npos) ++offset;
            if (operand)
            {
                std::string source(condition.substr(begin, offset - begin));
                std::transform(source.begin(), source.end(), source.begin(),
                    [](unsigned char value) { return static_cast<char>(std::tolower(value)); });
                char* end = nullptr;
                const double numeric = std::strtod(source.c_str(), &end);
                const bool number = end != source.c_str() && end == source.c_str() + source.size() && std::isfinite(numeric);
                const bool boolean = source == "yes" || source == "true" || source == "on"
                    || source == "no" || source == "false" || source == "off";
                if (Key(source) && !number && (numericRight || !boolean))
                    sources.push_back(std::move(source));
            }
            operand = false;
        }
    }
    return sources;
}

}

bool GuiTextPublisher::Bind(const std::vector<presentation_contract::PresentationAsset>& assets, std::string& message,
    const std::set<std::string>& views, GuiTextPublisher* afterViews)
{
    std::vector<Binding> bindings;
    std::map<std::pair<std::string, std::string>, std::size_t> names;
    for (const auto& asset : assets)
    {
        if (asset.kind != "gui_text_binding") continue;
        for (const auto& node : asset.content)
        {
            const auto name = Property(node, "name");
            const auto list = OptionalProperty(node, "list");
            if (list && !Key(*list)) { message = "text list requires a valid source"; return false; }
            const auto scope = list.value_or("");
            if (!Key(name) || !names.emplace(std::make_pair(scope, name), bindings.size()).second
                || !names.emplace(std::make_pair(scope, name + ".available"), bindings.size()).second
                || !names.emplace(std::make_pair(scope, name + ".status"), bindings.size()).second)
            { message = "invalid or duplicate text output: " + name; return false; }
            if (node.key == "format")
            {
                if (!Shape(node, {"name", "source", "precision", "rounding", "prefix", "suffix",
                        "list", "notation", "prefix_source", "suffix_source", "divisor", "divisor_source", "integer_mode"}, "variant", message)) return false;
                Format format{name, Property(node, "source"), TextLiteral(node, "prefix").value_or(""), TextLiteral(node, "suffix").value_or("")};
                format.list = scope;
                const auto notation = OptionalProperty(node, "notation");
                if (notation && *notation != "decimal" && *notation != "roman" && *notation != "general")
                { message = "text notation must be decimal, roman or general"; return false; }
                format.roman = notation && *notation == "roman";
                format.general = notation && *notation == "general";
                const auto integerMode = OptionalProperty(node, "integer_mode");
                if (integerMode && (!format.general || (*integerMode != "exact" && *integerMode != "precision")))
                { message = "general integer_mode must be exact or precision"; return false; }
                format.preciseInteger = !integerMode || *integerMode == "exact";
                if (format.general) format.precision = 6;
                const auto divisor = OptionalProperty(node, "divisor");
                const auto divisorSource = OptionalProperty(node, "divisor_source");
                if ((divisor && divisorSource) || ((divisor || divisorSource) && format.roman)
                    || (divisorSource && !Key(*divisorSource)))
                { message = "text divisor requires one numeric literal or source, outside roman notation"; return false; }
                if (divisor)
                {
                    const auto parsed = std::from_chars(divisor->data(), divisor->data() + divisor->size(), format.divisor);
                    if (parsed.ec != std::errc{} || parsed.ptr != divisor->data() + divisor->size()
                        || !std::isfinite(format.divisor) || format.divisor == 0)
                    { message = "text divisor must be finite and nonzero"; return false; }
                }
                format.divisorSource = divisorSource.value_or("");
                const auto prefixSource = OptionalProperty(node, "prefix_source");
                const auto suffixSource = OptionalProperty(node, "suffix_source");
                if ((prefixSource && (!Key(*prefixSource) || OptionalProperty(node, "prefix")))
                    || (suffixSource && (!Key(*suffixSource) || OptionalProperty(node, "suffix"))))
                { message = "text affix requires either a literal or a valid source"; return false; }
                format.prefixSource = prefixSource.value_or("");
                format.suffixSource = suffixSource.value_or("");
                const auto precision = OptionalProperty(node, "precision");
                const auto rounding = Property(node, "rounding");
                if (precision && !Precision(*precision, format.precision, message)) return false;
                if (!Key(format.source) || format.source == name || (!rounding.empty() && rounding != "nearest" && rounding != "truncate"))
                { message = "invalid numeric text source or rounding"; return false; }
                format.truncate = rounding == "truncate";
                for (const auto& child : node.children)
                    if (child.key == "variant")
                    {
                        if (!Shape(child, {"condition", "precision", "prefix", "suffix", "text"}, {}, message)) return false;
                        const auto condition = Property(child, "condition");
                        if (condition.find_first_not_of(" \t\r\n") == std::string::npos)
                        { message = "text variant requires a condition"; return false; }
                        FormatVariant variant{presentation::gui::GuiCondition(condition), ConditionSources(condition)};
                        const auto overridePrecision = OptionalProperty(child, "precision");
                        if (overridePrecision)
                        {
                            int value = 0;
                            if (!Precision(*overridePrecision, value, message)) return false;
                            variant.precision = value;
                        }
                        variant.prefix = TextLiteral(child, "prefix");
                        variant.suffix = TextLiteral(child, "suffix");
                        variant.text = TextLiteral(child, "text");
                        format.variants.push_back(std::move(variant));
                    }
                bindings.emplace_back(std::move(format));
            }
            else if (node.key == "text")
            {
                if (!Shape(node, {"name", "key", "key_source", "template_source", "list", "fallback_source", "no_token_source", "key_echo_missing", "token_mode"}, "token", message)) return false;
                Text text{name, Property(node, "key"), {}};
                text.list = scope;
                text.fallbackSource = Property(node, "fallback_source");
                text.noTokenSource = Property(node, "no_token_source");
                const auto keyEcho = Property(node, "key_echo_missing"), tokenMode = Property(node, "token_mode");
                if ((!text.fallbackSource.empty() && !Key(text.fallbackSource))
                    || (!text.noTokenSource.empty() && !Key(text.noTokenSource))
                    || (!keyEcho.empty() && keyEcho != "yes" && keyEcho != "no")
                    || (!tokenMode.empty() && tokenMode != "first" && tokenMode != "all")
                    || !names.emplace(std::make_pair(scope, name + ".key_echo"), bindings.size()).second)
                { message = "invalid localized fallback, token mode or key echo output"; return false; }
                text.keyEchoMissing = keyEcho == "yes";
                text.firstTokenOnly = tokenMode == "first";
                const auto key = OptionalProperty(node, "key");
                auto keySource = OptionalProperty(node, "key_source");
                if (const auto source = OptionalProperty(node, "template_source"))
                {
                    if (keySource || !keyEcho.empty())
                    { message = "template_source cannot use a localization key source or key echo"; return false; }
                    keySource = source;
                    text.templateSource = true;
                }
                if (key.has_value() == keySource.has_value() || (key && key->empty())
                    || (keySource && !Key(*keySource)))
                { message = "text requires exactly one key, key_source or template_source"; return false; }
                text.keySource = keySource.value_or("");
                for (const auto& child : node.children)
                    if (child.key == "token")
                    {
                        if (!Shape(child, {"name", "source"}, {}, message)) return false;
                        const auto token = Property(child, "name"), source = Property(child, "source");
                        if (token.empty() || token.find('$') != std::string::npos || !Key(source)
                            || !text.tokens.emplace(token, source).second)
                        { message = "invalid or duplicate localized token"; return false; }
                    }
                bindings.emplace_back(std::move(text));
            }
            else if (node.key == "join")
            {
                if (!Shape(node, {"name", "separator", "list", "source_list", "field", "condition", "match_field", "limit"}, "part", message)) return false;
                Join join{name, TextLiteral(node, "separator").value_or(""), {}};
                join.list = scope;
                const auto sourceList = OptionalProperty(node, "source_list");
                const auto field = OptionalProperty(node, "field");
                const auto condition = OptionalProperty(node, "condition");
                const auto matchField = OptionalProperty(node, "match_field");
                const auto limit = OptionalProperty(node, "limit");
                if (sourceList)
                {
                    if (!Key(*sourceList) || !field || !Key(*field)
                        || (!scope.empty() != matchField.has_value()) || (matchField && !Key(*matchField))
                        || (condition && condition->find_first_not_of(" \t\r\n") == std::string::npos))
                    { message = "list join requires source_list/field and paired list/match_field"; return false; }
                    join.sourceList = *sourceList;
                    join.field = *field;
                    join.matchField = matchField.value_or("");
                    if (condition)
                    {
                        join.condition.emplace(*condition);
                        join.dependencies = ConditionSources(*condition);
                    }
                    if (limit)
                    {
                        const auto parsed = std::from_chars(limit->data(), limit->data() + limit->size(), join.limit);
                        if (parsed.ec != std::errc{} || parsed.ptr != limit->data() + limit->size() || !join.limit)
                        { message = "list join limit must be a positive integer"; return false; }
                    }
                }
                else if (field || condition || matchField || limit)
                { message = "join field/condition/match_field/limit requires source_list"; return false; }
                for (const auto& child : node.children)
                    if (child.key == "part")
                    {
                        if (!Shape(child, {"source", "optional"}, {}, message)) return false;
                        const auto source = Property(child, "source");
                        const auto optional = Property(child, "optional");
                        if (!optional.empty() && optional != "yes" && optional != "no")
                        { message = "join optional must be yes or no"; return false; }
                        if (!Key(source)) { message = "join part requires a valid source"; return false; }
                        join.parts.push_back(source);
                        join.optionalParts.push_back(optional == "yes");
                    }
                if (sourceList ? !join.parts.empty() : join.parts.empty())
                { message = "join requires either source_list or one or more parts"; return false; }
                bindings.emplace_back(std::move(join));
            }
            else { message = "unknown text binding: " + node.key; return false; }
        }
    }
    std::vector<bool> deferred(bindings.size());
    for (std::size_t index = 0; index < bindings.size(); ++index)
    {
        const auto scope = std::visit([](const auto& binding) { return binding.list; }, bindings[index]);
        deferred[index] = views.count(scope) != 0;
        const auto dependencyIn = [&](const std::string& sourceScope, const std::string& source) {
            const auto found = names.find({sourceScope, source});
            if (found == names.end()) return true;
            if (found->second < index)
            {
                if (deferred[found->second]) deferred[index] = true;
                return true;
            }
            message = "text dependency must name a previously published output: " + source;
            return false;
        };
        const auto dependency = [&](const std::string& source) { return dependencyIn(scope, source); };
        if (const auto* format = std::get_if<Format>(&bindings[index]))
        {
            if (names.count({scope, format->source}))
            { message = "numeric formatting must read an upstream value, not another text output"; return false; }
            if (!format->divisorSource.empty() && names.count({scope, format->divisorSource}))
            { message = "text divisor must read an upstream numeric value"; return false; }
            if ((!format->prefixSource.empty() && !dependency(format->prefixSource))
                || (!format->suffixSource.empty() && !dependency(format->suffixSource))) return false;
            for (const auto& variant : format->variants)
                for (const auto& source : variant.dependencies)
                    if (!dependency(source)) return false;
        }
        else if (const auto* text = std::get_if<Text>(&bindings[index]))
        {
            if (!text->keySource.empty() && !dependency(text->keySource)) return false;
            if ((!text->fallbackSource.empty() && !dependency(text->fallbackSource))
                || (!text->noTokenSource.empty() && !dependency(text->noTokenSource))) return false;
            if (!text->noTokenSource.empty() && text->tokens.empty())
            { message = "no_token_source requires a declared token"; return false; }
            for (const auto& token : text->tokens)
                if (!dependency(token.second)) return false;
        }
        else
        {
            const auto& join = std::get<Join>(bindings[index]);
            if (views.count(join.sourceList)) deferred[index] = true;
            for (const auto& source : join.parts)
                if (!dependency(source)) return false;
            if (!join.sourceList.empty())
            {
                if (!dependencyIn({}, join.sourceList) || !dependencyIn(join.sourceList, join.field)
                    || (!join.matchField.empty() && !dependencyIn(join.sourceList, join.matchField))) return false;
                for (const auto& source : join.dependencies)
                    if (!dependencyIn(join.sourceList, source)) return false;
            }
        }
    }
    if (afterViews)
    {
        std::vector<Binding> before, after;
        for (std::size_t index = 0; index < bindings.size(); ++index)
            (deferred[index] ? after : before).push_back(std::move(bindings[index]));
        afterViews->bindings_ = std::make_shared<const std::vector<Binding>>(std::move(after));
        bindings_ = std::make_shared<const std::vector<Binding>>(std::move(before));
    }
    else bindings_ = std::make_shared<const std::vector<Binding>>(std::move(bindings));
    message.clear();
    return true;
}

void GuiTextPublisher::Publish(presentation::gui::GuiDataRegistry& data, const Localizer& localize)
{
    for (const auto& name : published_) { data.Remove(name); data.Remove(name + ".available"); data.Remove(name + ".status"); }
    published_.clear();
    std::map<std::string, presentation::gui::GuiListModel> lists;
    const auto listFor = [&](const std::string& name) -> presentation::gui::GuiListModel* {
        const auto found = lists.find(name);
        if (found != lists.end()) return &found->second;
        const auto* source = data.FindList(name);
        return source ? &lists.emplace(name, *source).first->second : nullptr;
    };
    for (const auto& [name, outputs] : publishedRows_)
        if (auto* list = listFor(name))
            for (auto& row : list->items)
                for (const auto& output : outputs)
                {
                    row.fields.erase(output);
                    row.fields.erase(output + ".available");
                    row.fields.erase(output + ".status");
                    if (output == "text") row.text.clear();
                }
    publishedRows_.clear();
    presentation::gui::GuiListItem* row = nullptr;
    std::string rowList;
    const auto find = [&](const std::string& name) {
        return row ? row->Find(name) : data.Find(name);
    };
    const auto available = [&](const std::string& name) {
        if (!row) return Available(data, name);
        const auto* value = find(name);
        const auto* flag = find(name + ".available");
        return value && !std::holds_alternative<std::monostate>(*value)
            && (!flag || (std::get_if<bool>(flag) && std::get<bool>(*flag)));
    };
    const auto publish = [&](const std::string& name, std::string text, const std::string& status) {
        if (row)
        {
            if (name == "text") row->text = text;
            row->fields[name] = std::move(text);
            row->fields[name + ".available"] = status == "ok";
            row->fields[name + ".status"] = status;
            publishedRows_[rowList].insert(name);
        }
        else
        {
            data.Set(name, std::move(text));
            data.Set(name + ".available", status == "ok");
            data.Set(name + ".status", status);
            published_.push_back(name);
        }
    };
    const auto publishFormat = [&](const Format& format)
    {
        if (!available(format.source)) { publish(format.name, {}, "missing"); return; }
        const auto* raw = find(format.source);
        const auto* integer = std::get_if<std::int64_t>(raw);
        const auto* decimal = std::get_if<double>(raw);
        if ((!integer && !decimal) || (decimal && !std::isfinite(*decimal))) { publish(format.name, {}, "fault"); return; }
        double divisor = format.divisor;
        if (!format.divisorSource.empty())
        {
            if (!available(format.divisorSource)) { publish(format.name, {}, "missing"); return; }
            const auto* operand = find(format.divisorSource);
            if (const auto* whole = std::get_if<std::int64_t>(operand)) divisor = static_cast<double>(*whole);
            else if (const auto* fraction = std::get_if<double>(operand)) divisor = *fraction;
            else { publish(format.name, {}, "fault"); return; }
        }
        if (!std::isfinite(divisor) || divisor == 0) { publish(format.name, {}, "fault"); return; }
        presentation::gui::GuiDataRegistry rowData;
        if (row && !format.variants.empty())
            for (const auto& field : row->fields) rowData.Set(field.first, field.second);
        const auto& conditions = row ? rowData : data;
        const FormatVariant* selected = nullptr;
        for (const auto& variant : format.variants)
        {
            if (std::any_of(variant.dependencies.begin(), variant.dependencies.end(),
                    [&](const auto& source) { return !available(source); }))
            { publish(format.name, {}, "missing"); return; }
            if (variant.condition.Evaluate(conditions))
            {
                selected = &variant;
                break;
            }
        }
        const int precision = selected && selected->precision ? *selected->precision : format.precision;
        std::string prefix = selected && selected->prefix ? *selected->prefix : format.prefix;
        std::string suffix = selected && selected->suffix ? *selected->suffix : format.suffix;
        if ((!selected || !selected->prefix) && !format.prefixSource.empty())
        {
            if (!available(format.prefixSource)) { publish(format.name, {}, "missing"); return; }
            prefix = presentation::gui::GuiDataValueToText(*find(format.prefixSource));
        }
        if ((!selected || !selected->suffix) && !format.suffixSource.empty())
        {
            if (!available(format.suffixSource)) { publish(format.name, {}, "missing"); return; }
            suffix = presentation::gui::GuiDataValueToText(*find(format.suffixSource));
        }
        std::string value;
        if (selected && selected->text) value = *selected->text;
        else if (format.roman && integer && *integer >= 1 && *integer <= 3999)
            value = Roman(static_cast<int>(*integer));
        else if (format.roman && decimal && *decimal >= 1 && *decimal <= 3999 && std::floor(*decimal) == *decimal)
            value = Roman(static_cast<int>(*decimal));
        else if (integer && divisor == 1.0 && format.preciseInteger)
        {
            value = std::to_string(*integer);
            if (precision && !format.general) value += "." + std::string(precision, '0');
        }
        else
        {
            const double scale = std::pow(10.0, precision);
            const double original = integer ? static_cast<double>(*integer) : *decimal;
            double number = original / divisor;
            if (!std::isfinite(number)) { publish(format.name, {}, "fault"); return; }
            if (format.truncate)
            {
                const double factor = scale / divisor;
                const double scaled = original * factor;
                if (!std::isfinite(scaled)) { publish(format.name, {}, "fault"); return; }
                const double nearest = std::round(scaled);
                const double digits = factor != 0 && nearest / factor == original ? nearest : std::trunc(scaled);
                number = digits == 0 ? 0 : digits / scale;
            }
            std::ostringstream stream;
            stream.imbue(std::locale::classic());
            stream << (format.general ? std::defaultfloat : std::fixed) << std::setprecision(precision) << number;
            value = stream.str();
        }
        publish(format.name, prefix + value + suffix, "ok");
    };
    const auto publishText = [&](const Text& text)
    {
        const auto echo = [&](bool value) {
            const auto name = text.name + ".key_echo";
            if (row) { row->fields[name] = value; publishedRows_[rowList].insert(name); }
            else { data.Set(name, value); published_.push_back(name); }
        };
        echo(false);
        const auto failedSource = [&](const std::string& source) {
            const auto* raw = find(source + ".status");
            const auto* status = raw ? std::get_if<std::string>(raw) : nullptr;
            return status && (*status == "fault" || *status == "budget_exceeded");
        };
        const auto fallback = [&](const std::string& source) {
            if (source.empty() || !available(source))
            { publish(text.name, {}, !source.empty() && failedSource(source) ? "fault" : "missing"); return; }
            publish(text.name, presentation::gui::GuiDataValueToText(*find(source)), "ok");
        };
        std::string key = text.key;
        if (!text.keySource.empty())
        {
            if (!available(text.keySource))
            {
                if (failedSource(text.keySource)) publish(text.name, {}, "fault");
                else fallback(text.fallbackSource);
                return;
            }
            const auto* selectedKey = std::get_if<std::string>(find(text.keySource));
            if (!selectedKey) { publish(text.name, {}, "fault"); return; }
            if (selectedKey->empty()) { fallback(text.fallbackSource); return; }
            key = *selectedKey;
        }
        const auto source = text.templateSource ? std::optional<std::string>{std::move(key)}
            : localize ? localize(key) : std::nullopt;
        echo(!text.templateSource && source && *source == key);
        if (!source || (text.keyEchoMissing && *source == key) || (!text.fallbackSource.empty() && source->empty()))
        { fallback(text.fallbackSource); return; }
        if (!text.noTokenSource.empty() && std::none_of(text.tokens.begin(), text.tokens.end(),
            [&](const auto& token) { return source->find("$" + token.first + "$") != std::string::npos; }))
        { fallback(text.noTokenSource); return; }
        std::string expanded;
        bool complete = true;
        bool fault = false;
        std::set<std::string> replaced;
        for (std::size_t offset = 0; offset < source->size();)
        {
            const auto begin = source->find('$', offset);
            if (begin == std::string::npos) { expanded.append(*source, offset, std::string::npos); break; }
            expanded.append(*source, offset, begin - offset);
            const auto end = source->find('$', begin + 1);
            if (end == std::string::npos) { expanded.append(*source, begin, std::string::npos); complete = complete && text.firstTokenOnly; break; }
            const auto tokenName = source->substr(begin + 1, end - begin - 1);
            const auto token = text.tokens.find(tokenName);
            if (text.firstTokenOnly && replaced.count(tokenName))
                expanded.append(*source, begin, end - begin + 1);
            else if (token == text.tokens.end())
            { expanded.append(*source, begin, end - begin + 1); if (!text.firstTokenOnly) complete = false; }
            else if (!available(token->second))
            { expanded.append(*source, begin, end - begin + 1); complete = false; fault = fault || failedSource(token->second); }
            else { expanded += presentation::gui::GuiDataValueToText(*find(token->second)); replaced.insert(tokenName); }
            offset = end + 1;
        }
        publish(text.name, std::move(expanded), fault ? "fault" : complete ? "ok" : "missing");
    };
    const auto publishJoin = [&](const Join& join)
    {
        std::string value;
        if (!join.sourceList.empty())
        {
            const auto buffered = lists.find(join.sourceList);
            const auto* source = buffered == lists.end() ? data.FindList(join.sourceList) : &buffered->second;
            const auto* flag = data.Find(join.sourceList + ".available");
            const auto* statusValue = data.Find(join.sourceList + ".status");
            const auto* status = statusValue ? std::get_if<std::string>(statusValue) : nullptr;
            if (status && (*status == "fault" || *status == "budget_exceeded"))
            { publish(join.name, {}, "fault"); return; }
            const bool empty = status && *status == "empty";
            if (empty && source && !source->items.empty()) { publish(join.name, {}, "fault"); return; }
            if (!source || (status && *status == "missing")
                || (!empty && flag && (!std::get_if<bool>(flag) || !std::get<bool>(*flag))))
            { publish(join.name, {}, "missing"); return; }
            std::size_t count = 0;
            for (const auto& item : source->items)
            {
                const auto fieldAvailable = [&](const std::string& name) {
                    const auto* member = item.Find(name);
                    const auto* available = item.Find(name + ".available");
                    return member && !std::holds_alternative<std::monostate>(*member)
                        && (!available || (std::get_if<bool>(available) && std::get<bool>(*available)));
                };
                if (!join.matchField.empty())
                {
                    if (!fieldAvailable(join.matchField)) { publish(join.name, {}, "missing"); return; }
                    const auto identity = RowIdentity(*item.Find(join.matchField));
                    if (!identity || !row) { publish(join.name, {}, "fault"); return; }
                    if (*identity != row->id) continue;
                }
                if (std::any_of(join.dependencies.begin(), join.dependencies.end(),
                        [&](const auto& dependency) { return !fieldAvailable(dependency); }))
                { publish(join.name, {}, "missing"); return; }
                if (join.condition)
                {
                    presentation::gui::GuiDataRegistry conditions;
                    for (const auto& field : item.fields) conditions.Set(field.first, field.second);
                    if (!join.condition->Evaluate(conditions)) continue;
                }
                if (!fieldAvailable(join.field)) { publish(join.name, {}, "missing"); return; }
                if (count) value += join.separator;
                value += presentation::gui::GuiDataValueToText(*item.Find(join.field));
                if (++count == join.limit) break;
            }
            publish(join.name, std::move(value), "ok");
            return;
        }
        bool appended = false;
        for (std::size_t index = 0; index < join.parts.size(); ++index)
        {
            const auto& source = join.parts[index];
            if (!available(source))
            {
                const auto* statusValue = find(source + ".status");
                const auto* status = statusValue ? std::get_if<std::string>(statusValue) : nullptr;
                if (join.optionalParts[index] && (!status || *status == "missing" || *status == "empty")) continue;
                publish(join.name, {}, status && (*status == "fault" || *status == "budget_exceeded") ? "fault" : "missing"); return;
            }
            if (join.optionalParts[index] && presentation::gui::GuiDataValueToText(*find(source)).empty()) continue;
            if (appended) value += join.separator;
            value += presentation::gui::GuiDataValueToText(*find(source));
            appended = true;
        }
        publish(join.name, std::move(value), "ok");
    };
    const auto publishBinding = [&](const Binding& binding) {
        if (const auto* format = std::get_if<Format>(&binding)) publishFormat(*format);
        else if (const auto* text = std::get_if<Text>(&binding)) publishText(*text);
        else publishJoin(std::get<Join>(binding));
    };
    for (const auto& binding : *bindings_)
    {
        rowList = std::visit([](const auto& item) { return item.list; }, binding);
        if (rowList.empty()) publishBinding(binding);
        else if (auto* list = listFor(rowList))
        {
            const auto* flag = data.Find(rowList + ".available");
            const bool valid = !flag || (std::get_if<bool>(flag) && std::get<bool>(*flag));
            for (auto& item : list->items)
            {
                row = &item;
                if (valid) publishBinding(binding);
                else std::visit([&](const auto& output) { publish(output.name, {}, "missing"); }, binding);
            }
            row = nullptr;
        }
    }
    for (auto& [name, list] : lists)
    {
        const auto* original = data.FindList(name);
        if (original && list != *original) ++list.revision;
        data.SetList(name, std::move(list));
    }
}

}
