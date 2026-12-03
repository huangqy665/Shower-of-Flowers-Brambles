#include "gui_text_publisher.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iomanip>
#include <locale>
#include <set>
#include <sstream>

namespace dillen::adapter {
namespace {

using Node = presentation_contract::PresentationAssetNode;

std::string Property(const Node& node, const std::string& key)
{
    for (const auto& child : node.children) if (child.key == key) return child.value;
    return {};
}

bool Shape(const Node& node, std::initializer_list<std::string_view> allowed, bool tokens, std::string& message)
{
    if (!node.block) { message = "text binding must be a block"; return false; }
    std::set<std::string> seen;
    for (const auto& child : node.children)
    {
        if (tokens && child.key == "token" && child.block) continue;
        if (child.block || !seen.insert(child.key).second
            || std::find(allowed.begin(), allowed.end(), child.key) == allowed.end())
        { message = "unknown or duplicate text binding property: " + child.key; return false; }
    }
    return true;
}

bool Available(const presentation::gui::GuiDataRegistry& data, const std::string& name)
{
    const auto* available = data.Find(name + ".available");
    return data.Find(name) && (!available || (std::get_if<bool>(available) && std::get<bool>(*available)));
}

bool Key(const std::string& name)
{
    return !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char character) {
        return (character >= 'a' && character <= 'z') || (character >= '0' && character <= '9')
            || character == '.' || character == '_' || character == '-';
    });
}

}

bool GuiTextPublisher::Bind(const std::vector<presentation_contract::PresentationAsset>& assets, std::string& message)
{
    std::vector<Format> formats;
    std::vector<Text> texts;
    std::set<std::string> names;
    for (const auto& asset : assets)
    {
        if (asset.kind != "gui_text_binding") continue;
        for (const auto& node : asset.content)
        {
            const auto name = Property(node, "name");
            if (!Key(name) || !names.insert(name).second || !names.insert(name + ".available").second
                || !names.insert(name + ".status").second)
            { message = "invalid or duplicate text output: " + name; return false; }
            if (node.key == "format")
            {
                if (!Shape(node, {"name", "source", "precision", "rounding", "prefix", "suffix"}, false, message)) return false;
                Format format{name, Property(node, "source"), Property(node, "prefix"), Property(node, "suffix")};
                const auto precision = Property(node, "precision"), rounding = Property(node, "rounding");
                if (!precision.empty())
                {
                    const auto parsed = std::from_chars(precision.data(), precision.data() + precision.size(), format.precision);
                    if (parsed.ec != std::errc{} || parsed.ptr != precision.data() + precision.size()
                        || format.precision < 0 || format.precision > 12)
                    { message = "text precision must be an integer in [0,12]"; return false; }
                }
                if (!Key(format.source) || format.source == name || (!rounding.empty() && rounding != "nearest" && rounding != "truncate"))
                { message = "invalid numeric text source or rounding"; return false; }
                format.truncate = rounding == "truncate";
                formats.push_back(std::move(format));
            }
            else if (node.key == "text")
            {
                if (!Shape(node, {"name", "key"}, true, message)) return false;
                Text text{name, Property(node, "key"), {}};
                if (text.key.empty()) { message = "localized text requires an explicit key"; return false; }
                for (const auto& child : node.children)
                    if (child.key == "token")
                    {
                        if (!Shape(child, {"name", "source"}, false, message)) return false;
                        const auto token = Property(child, "name"), source = Property(child, "source");
                        if (token.empty() || token.find('$') != std::string::npos || !Key(source)
                            || !text.tokens.emplace(token, source).second)
                        { message = "invalid or duplicate localized token"; return false; }
                    }
                texts.push_back(std::move(text));
            }
            else { message = "unknown text binding: " + node.key; return false; }
        }
    }
    for (const auto& format : formats)
        if (names.count(format.source))
        { message = "numeric formatting must read an upstream value, not another text output"; return false; }
    for (const auto& text : texts)
        for (const auto& token : text.tokens)
            if (names.count(token.second) && std::none_of(formats.begin(), formats.end(),
                [&](const auto& format) { return format.name == token.second; }))
            { message = "localized text cannot depend on another localized text output"; return false; }
    formats_ = std::move(formats);
    texts_ = std::move(texts);
    message.clear();
    return true;
}

void GuiTextPublisher::Publish(presentation::gui::GuiDataRegistry& data, const Localizer& localize)
{
    for (const auto& name : published_) { data.Remove(name); data.Remove(name + ".available"); data.Remove(name + ".status"); }
    published_.clear();
    const auto publish = [&](const std::string& name, std::string text, const std::string& status) {
        data.Set(name, std::move(text));
        data.Set(name + ".available", status == "ok");
        data.Set(name + ".status", status);
        published_.push_back(name);
    };
    for (const auto& format : formats_)
    {
        if (!Available(data, format.source)) { publish(format.name, {}, "missing"); continue; }
        const auto* raw = data.Find(format.source);
        const auto* integer = std::get_if<std::int64_t>(raw);
        const auto* decimal = std::get_if<double>(raw);
        if ((!integer && !decimal) || (decimal && !std::isfinite(*decimal))) { publish(format.name, {}, "fault"); continue; }
        std::string value;
        if (integer)
        {
            value = std::to_string(*integer);
            if (format.precision) value += "." + std::string(format.precision, '0');
        }
        else
        {
            const double scale = std::pow(10.0, format.precision);
            double number = *decimal;
            if (format.truncate)
            {
                const double scaled = number * scale;
                if (!std::isfinite(scaled)) { publish(format.name, {}, "fault"); continue; }
                number = std::trunc(scaled) / scale;
            }
            std::ostringstream stream;
            stream.imbue(std::locale::classic());
            stream << std::fixed << std::setprecision(format.precision) << number;
            value = stream.str();
        }
        publish(format.name, format.prefix + value + format.suffix, "ok");
    }
    for (const auto& text : texts_)
    {
        const auto source = localize ? localize(text.key) : std::nullopt;
        if (!source) { publish(text.name, {}, "missing"); continue; }
        std::string expanded;
        bool complete = true;
        for (std::size_t offset = 0; offset < source->size();)
        {
            const auto begin = source->find('$', offset);
            if (begin == std::string::npos) { expanded.append(*source, offset, std::string::npos); break; }
            expanded.append(*source, offset, begin - offset);
            const auto end = source->find('$', begin + 1);
            if (end == std::string::npos) { expanded.append(*source, begin, std::string::npos); complete = false; break; }
            const auto token = text.tokens.find(source->substr(begin + 1, end - begin - 1));
            if (token == text.tokens.end() || !Available(data, token->second))
            { expanded.append(*source, begin, end - begin + 1); complete = false; }
            else expanded += presentation::gui::GuiDataValueToText(*data.Find(token->second));
            offset = end + 1;
        }
        publish(text.name, std::move(expanded), complete ? "ok" : "missing");
    }
}

}
