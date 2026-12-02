#pragma once

#include <cmath>
#include <functional>
#include <iomanip>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gui_data.hpp"
#include "gui_runtime.hpp"
#include "presentation_asset.hpp"

namespace dillen::apps {

class PlayerTopbarReadings
{
    using Node = presentation_contract::PresentationAssetNode;
    using Asset = presentation_contract::PresentationAsset;
    using Data = presentation::gui::GuiDataRegistry;
    using Widget = presentation::gui::GuiResolvedWidget;

public:
    void SetLocalizer(std::function<std::string(std::string_view)> localize) { localize_ = std::move(localize); }

    void Bind(const std::vector<Asset>& assets, const presentation::gui::GuiInterpreter& interpreter)
    {
        declarations_.clear();
        definitions_.clear();
        messages_.clear();
        diagnostics_.clear();
        readingDiagnostics_.clear();
        interpreter_ = &interpreter;
        for (const auto& asset : assets)
            if (asset.kind == "gui_status_readouts")
            {
                if (!declarations_.empty()) throw std::runtime_error("duplicate status readout declaration");
                declarations_ = asset.content;
                window_ = asset.properties.at("notice_window");
                icon_ = asset.properties.at("notice_icon");
                start_ = asset.properties.at("notice_start");
                offset_ = asset.properties.at("notice_offset");
                missing_ = asset.properties.at("missing_text");
            }
        if (declarations_.empty() || !notices_.Bind(interpreter, window_)
            || !interpreter.FindPosition(start_) || !interpreter.FindPosition(offset_))
            throw std::runtime_error("missing native status readout / alert layout");
        const auto* topbar = interpreter.FindWindow("topbar");
        if (!topbar || !FindWidget(*interpreter.FindWindow(window_), icon_))
            throw std::runtime_error("missing native topbar / alert widget");
        std::set<std::string> names;
        for (const auto& node : declarations_)
        {
            if ((node.key != "reading" && node.key != "notice" && node.key != "diagnostic") || Value(node, "name").empty()
                || !names.insert(Value(node, "name")).second)
                throw std::runtime_error("invalid or duplicate status readout identity");
            if (node.key == "reading")
            {
                if (!FindWidget(*topbar, Value(node, "widget")) || !FindWidget(*topbar, Value(node, "icon")))
                    throw std::runtime_error("readout references missing native topbar widget");
            }
            else if (node.key == "notice")
            {
                const auto frame = Number(node, "frame", 0);
                if (Value(node, "condition").empty() || Value(node, "action").empty()
                    || frame < 1 || frame > 65535 || frame != std::floor(frame))
                    throw std::runtime_error("notice requires condition, action and integral native sprite frame");
            }
            else if (Value(node, "condition").empty() || Value(node, "diagnostic").empty())
                throw std::runtime_error("diagnostic requires condition and text");
            bool hasPart = false, hasTooltip = false;
            for (const auto& child : node.children)
            {
                if (child.key == "label" || child.key == "message" || child.key == "note")
                    throw std::runtime_error("status text requires CSV tooltip keys or separate diagnostics");
                if (child.key == "part" || child.key == "tooltip_part")
                {
                    hasPart = hasPart || child.key == "part";
                    if (Value(child, "query").empty()) throw std::runtime_error("readout requires query");
                    const auto precision = Number(child, "precision", 0);
                    if (precision < 0 || precision > 6 || precision != std::floor(precision))
                        throw std::runtime_error("invalid readout precision");
                    Number(child, "scale", 1);
                    const auto rounding = Value(child, "rounding");
                    if (!rounding.empty() && rounding != "truncate") throw std::runtime_error("invalid readout rounding");
                    for (const auto& option : child.children)
                    {
                        if (option.key == "precision_switch")
                        {
                            const auto alternate = Number(option, "precision", -1);
                            if (!FindPart(node, Value(option, "query")) || Value(option, "minimum").empty()
                                || alternate < 0 || alternate > 6 || alternate != std::floor(alternate))
                                throw std::runtime_error("invalid conditional readout precision");
                            Number(option, "minimum", 0);
                        }
                        if (option.key == "sign_style" && (Value(option, "positive").empty()
                            || Value(option, "zero").empty() || Value(option, "negative").empty() || Value(option, "end").empty()))
                            throw std::runtime_error("invalid signed readout style");
                        if (option.key == "manpower_base_format" && (!FindPart(node, Value(option, "maximum"))
                            || !FindPart(node, Value(option, "modifier")) || !FindPart(node, Value(option, "technology"))))
                            throw std::runtime_error("missing native manpower base operands");
                    }
                    for (const auto& band : child.children)
                        if (band.key == "band")
                        {
                            Number(band, "minimum", 0);
                            if (Value(band, "text").empty() == Value(band, "prefix").empty())
                                throw std::runtime_error("readout band requires text or a prefix");
                        }
                }
                if (child.key != "tooltip" && child.key != "icon_tooltip") continue;
                if (child.key == "icon_tooltip" && node.key != "reading") throw std::runtime_error("icon tooltip requires a reading");
                if (node.key == "diagnostic") throw std::runtime_error("diagnostics cannot declare tooltips");
                hasTooltip = true;
                if (Value(child, "key").empty()) throw std::runtime_error("tooltip requires a localisation key");
                std::set<std::string> tokens;
                for (const auto& binding : child.children)
                {
                    if (binding.key != "binding") continue;
                    const auto token = Value(binding, "token");
                    const auto query = Value(binding, "query");
                    const auto source = Value(binding, "source");
                    std::size_t selectors = 0;
                    for (const auto& field : binding.children)
                        if (field.key == "query" || field.key == "source") ++selectors;
                    if (token.empty() || token.find('$') != std::string::npos || !tokens.insert(token).second
                        || selectors != 1 || (query.empty() && source.empty())
                        || (!query.empty() && !FindPart(node, query)))
                        throw std::runtime_error("tooltip token requires a unique name and exactly one readout query or text source");
                }
            }
            if (node.key == "reading" && !hasPart) throw std::runtime_error("readout requires at least one part");
            if (node.key == "notice" && !hasTooltip) throw std::runtime_error("notice requires CSV tooltip keys");
        }
    }

    std::string Repertoire() const
    {
        std::string text = missing_;
        for (const auto& node : declarations_)
        {
            text += Value(node, "diagnostic");
            for (const auto& child : node.children)
            {
                text += Value(child, "suffix") + Value(child, "diagnostic");
                if (child.key == "tooltip" || child.key == "icon_tooltip") text += Localize(Value(child, "key"));
                for (const auto& band : child.children)
                    if (band.key == "band") text += Value(band, "prefix") + Value(band, "text");
            }
        }
        return text;
    }

    void Publish(Data& data)
    {
        diagnostics_.clear();
        readingDiagnostics_.clear();
        for (const auto& node : declarations_)
        {
            if (node.key != "reading") continue;
            const auto name = Value(node, "name");
            const auto styledSource = Value(node, "styled_source");
            std::string display, styled, diagnostic = name;
            if (!Value(node, "diagnostic").empty()) diagnostic += "\n" + Value(node, "diagnostic");
            bool available = true;
            bool hasIconTooltip = false;
            for (const auto& part : node.children)
            {
                if (part.key == "icon_tooltip") hasIconTooltip = true;
                if (part.key != "part") continue;
                const auto query = Value(part, "query");
                std::string formatted, prefix;
                const bool known = ReadPart(data, part, formatted, &prefix);
                if (!known) formatted = missing_;
                available = available && known;
                if (!styledSource.empty())
                {
                    if (!styled.empty()) styled += Value(node, "separator");
                    styled += prefix + formatted;
                }
                if (!display.empty()) display += Value(node, "separator");
                display += formatted;
                diagnostic += "\n" + query + ": " + formatted;
                if (!known)
                {
                    std::string gap = "topbar.query_unavailable: " + query + " (" + data.ResolveText(query + ".status") + ")";
                    const auto message = data.ResolveText(query + ".message");
                    if (!message.empty()) gap += "\n" + message;
                    if (!Value(part, "diagnostic").empty()) gap += "\n" + Value(part, "diagnostic");
                    diagnostic += "\n" + gap;
                    diagnostics_.push_back(std::move(gap));
                }
            }
            data.Set(name, display);
            if (!styledSource.empty()) data.Set(styledSource, std::move(styled));
            data.Set(name + ".tooltip", Tooltip(node, data));
            if (hasIconTooltip) data.Set(name + ".icon_tooltip", Tooltip(node, data, "icon_tooltip"));
            data.Set(name + ".available", available);
            readingDiagnostics_[name] = std::move(diagnostic);
        }
        for (const auto& node : declarations_)
        {
            if (node.key == "notice") data.Set(Value(node, "name") + ".tooltip", Tooltip(node, data));
            else if (node.key == "diagnostic" && data.EvaluateCondition(Value(node, "condition")))
            {
                std::string diagnostic = Value(node, "name") + ": " + Value(node, "diagnostic");
                const auto detail = readingDiagnostics_.find(Value(node, "detail"));
                if (detail != readingDiagnostics_.end()) diagnostic += "\n" + detail->second;
                diagnostics_.push_back(std::move(diagnostic));
            }
        }
    }

    std::vector<Widget> ResolveNotices(const Data& data, presentation::gui::GuiLayoutContext context)
    {
        messages_.clear();
        std::vector<Widget> output;
        if (!data.ResolveBool("app.world")) return output;
        const auto* start = interpreter_->FindPosition(start_);
        const auto* offset = interpreter_->FindPosition(offset_);
        std::size_t visible = 0, identity = 0;
        for (const auto& node : declarations_)
        {
            if (node.key != "notice") continue;
            ++identity;
            if (!data.EvaluateCondition(Value(node, "condition"))) continue;
            auto layout = notices_.ResolveLayout(context);
            for (auto widget : layout)
            {
                if (!widget.definition || widget.definition->name != icon_) continue;
                auto& definition = definitions_[identity];
                definition = *widget.definition;
                definition.name = Value(node, "name");
                definition.frame = static_cast<int>(Number(node, "frame", 1));
                if (widget.spriteName.empty()) widget.spriteName = definition.spriteName;
                const auto* sprite = interpreter_->FindSprite(widget.spriteName);
                if (!sprite || definition.frame > sprite->frameCount)
                    throw std::runtime_error("notice frame exceeds native sprite strip");
                definition.actions.onClick = Value(node, "action");
                definition.tooltip.clear();
                definition.tooltipSource = definition.name + ".tooltip";
                definition.tooltipLocalizationKey.clear();
                definition.localizeTooltip = false;
                std::string diagnostic = Value(node, "diagnostic");
                const auto detail = readingDiagnostics_.find(Value(node, "detail"));
                if (detail != readingDiagnostics_.end()) diagnostic += "\n" + detail->second;
                widget.definition = &definition;
                widget.rect.x = context.rootClientRect.x + context.rootClientRect.width + start->x
                    - static_cast<int>(visible) * offset->x + definition.rect.x;
                widget.rect.y = context.rootClientRect.y + start->y
                    + static_cast<int>(visible) * offset->y + definition.rect.y;
                widget.zOrder = 100;
                widget.listName = "status.notices";
                widget.listItemId = identity;
                widget.listIndex = static_cast<int>(identity - 1);
                widget.visible = widget.enabled = true;
                messages_.emplace(identity, std::move(diagnostic));
                output.push_back(widget);
                ++visible;
                break;
            }
        }
        return output;
    }

    std::string Notice(std::uint64_t identity) const
    {
        const auto found = messages_.find(identity);
        return found == messages_.end() ? std::string{} : found->second;
    }

    const std::vector<std::string>& Diagnostics() const { return diagnostics_; }

private:
    static const presentation::gui::WidgetDefinition* FindWidget(
        const presentation::gui::WidgetDefinition& root, const std::string& name)
    {
        if (name.empty()) return nullptr;
        if (root.name == name) return &root;
        for (const auto& child : root.children)
            if (const auto* found = FindWidget(child, name)) return found;
        return nullptr;
    }
    static const Node* FindPart(const Node& node, const std::string& query)
    {
        if (query.empty()) return nullptr;
        for (const auto& child : node.children)
            if ((child.key == "part" || child.key == "tooltip_part") && Value(child, "query") == query) return &child;
        return nullptr;
    }
    static bool Available(const Data& data, const std::string& name)
    {
        const auto* flag = data.Find(name + ".available");
        const auto* available = flag ? std::get_if<bool>(flag) : nullptr;
        return available && *available;
    }
    static bool ReadPart(const Data& data, const Node& part, std::string& formatted, std::string* prefix = nullptr)
    {
        formatted.clear();
        const auto query = Value(part, "query");
        const auto* raw = data.Find(query);
        if (!Available(data, query) || !raw) return false;
        double value;
        if (const auto* decimal = std::get_if<double>(raw)) value = *decimal;
        else if (const auto* integer = std::get_if<std::int64_t>(raw)) value = static_cast<double>(*integer);
        else return false;
        auto precision = static_cast<int>(Number(part, "precision", 0));
        for (const auto& option : part.children)
        {
            if (option.key == "precision_switch" && Available(data, Value(option, "query"))
                && data.ResolveNumber(Value(option, "query")) >= Number(option, "minimum", 0))
                precision = static_cast<int>(Number(option, "precision", precision));
            if (option.key == "manpower_base_format")
            {
                const auto maximum = Value(option, "maximum"), modifier = Value(option, "modifier"), technology = Value(option, "technology");
                if (!Available(data, maximum) || !Available(data, modifier) || !Available(data, technology)) return false;
                const auto fixed = [&](const std::string& operand) { return static_cast<float>(static_cast<float>(data.ResolveNumber(operand)) / 1000.0); };
                const float denominator = (fixed(modifier) + 1.0f) + fixed(technology);
                if (denominator == 0.0f) return false;
                value = static_cast<float>(static_cast<double>(fixed(maximum) * 0.5f) / denominator);
            }
        }
        formatted = Format(value, part, precision, prefix);
        if (!formatted.empty() && !prefix)
            for (const auto& option : part.children)
                if (option.key == "sign_style")
                    formatted = Value(option, value > 0 ? "positive" : value < 0 ? "negative" : "zero") + formatted + Value(option, "end");
        return !formatted.empty();
    }
    static bool ReadText(const Data& data, const std::string& source, std::string& text)
    {
        const auto* raw = data.Find(source);
        const auto* value = raw ? std::get_if<std::string>(raw) : nullptr;
        if (!value || !Available(data, source)) return false;
        text = *value;
        return true;
    }
    std::string Localize(const std::string& key) const
    {
        const auto translated = localize_ ? localize_(key) : std::string{};
        return translated == key ? std::string{} : translated;
    }
    std::string Tooltip(const Node& node, Data& data, std::string_view channel = "tooltip")
    {
        std::string tooltip;
        for (const auto& declaration : node.children)
        {
            if (declaration.key != channel) continue;
            const auto key = Value(declaration, "key");
            const auto tokenPrefix = Value(node, "name") + "." + std::string(channel) + ".";
            for (const auto& binding : declaration.children)
                if (binding.key == "binding" && Value(binding, "missing") == "marker")
                {
                    const auto name = tokenPrefix + Value(binding, "token");
                    data.Set(name, missing_);
                    data.Set(name + ".available", false);
                }
            const auto source = Localize(key);
            if (source.empty())
            {
                diagnostics_.push_back("topbar.localisation_missing: " + Value(node, "name") + " " + key);
                continue;
            }
            std::string expanded;
            for (std::size_t offset = 0; offset < source.size();)
            {
                const auto begin = source.find('$', offset);
                if (begin == std::string::npos) { expanded += source.substr(offset); break; }
                expanded += source.substr(offset, begin - offset);
                const auto end = source.find('$', begin + 1);
                if (end == std::string::npos) { expanded += source.substr(begin); break; }
                const auto token = source.substr(begin + 1, end - begin - 1);
                std::string replacement;
                bool bound = false;
                bool markMissing = false;
                for (const auto& binding : declaration.children)
                    if (binding.key == "binding" && Value(binding, "token") == token)
                    {
                        markMissing = Value(binding, "missing") == "marker";
                        const auto textSource = Value(binding, "source");
                        if (!textSource.empty()) bound = ReadText(data, textSource, replacement);
                        else if (const auto* part = FindPart(node, Value(binding, "query")))
                            bound = ReadPart(data, *part, replacement);
                    }
                if (!bound)
                {
                    replacement = source.substr(begin, end - begin + 1);
                    diagnostics_.push_back("topbar.tooltip_unresolved: " + Value(node, "name") + " " + key + " " + replacement);
                    if (markMissing) replacement = missing_;
                }
                if (markMissing && bound)
                {
                    data.Set(tokenPrefix + token, replacement);
                    data.Set(tokenPrefix + token + ".available", true);
                }
                expanded += replacement;
                offset = end + 1;
            }
            if (!tooltip.empty() && tooltip.back() != '\n') tooltip += '\n';
            tooltip += expanded;
        }
        return tooltip;
    }
    static std::string Value(const Node& node, const std::string& key)
    {
        for (const auto& child : node.children) if (child.key == key) return child.value;
        return {};
    }
    static double Number(const Node& node, const std::string& key, double fallback)
    {
        const auto value = Value(node, key);
        if (value.empty()) return fallback;
        std::size_t consumed = 0;
        const auto number = std::stod(value, &consumed);
        if (consumed != value.size() || !std::isfinite(number)) throw std::runtime_error("invalid readout number: " + key);
        return number;
    }
    static std::string Format(double value, const Node& part, int precision, std::string* prefix)
    {
        const auto scale = Number(part, "scale", 1);
        auto scaled = value * scale;
        if (!std::isfinite(scaled)) return {};
        if (Value(part, "rounding") == "truncate")
        {
            const auto places = std::pow(10.0, precision);
            const auto factor = scale * places;
            const auto digits = value * factor;
            if (!std::isfinite(digits)) return {};
            const auto nearest = std::round(digits);
            const auto whole = factor != 0 && nearest / factor == value ? nearest : std::trunc(digits);
            scaled = whole == 0 ? 0 : whole / places;
        }
        for (const auto& band : part.children)
            if (band.key == "band" && (Value(band, "minimum").empty() || value >= Number(band, "minimum", 0)))
            {
                const auto text = Value(band, "text");
                if (!text.empty()) return text;
                if (prefix) *prefix = Value(band, "prefix");
                break;
            }
        std::ostringstream output;
        output.imbue(std::locale::classic());
        output << std::fixed << std::setprecision(precision) << scaled;
        return output.str() + Value(part, "suffix");
    }
    const presentation::gui::GuiInterpreter* interpreter_ = nullptr;
    presentation::gui::GuiWindowRuntime notices_;
    std::vector<Node> declarations_;
    std::map<std::uint64_t, presentation::gui::WidgetDefinition> definitions_;
    std::map<std::uint64_t, std::string> messages_;
    std::function<std::string(std::string_view)> localize_;
    std::map<std::string, std::string> readingDiagnostics_;
    std::vector<std::string> diagnostics_;
    std::string window_, icon_, start_, offset_, missing_;
};

}
