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
                if (child.key == "part")
                {
                    hasPart = true;
                    if (Value(child, "query").empty()) throw std::runtime_error("readout requires query");
                    const auto precision = Number(child, "precision", 0);
                    if (precision < 0 || precision > 6 || precision != std::floor(precision))
                        throw std::runtime_error("invalid readout precision");
                    Number(child, "scale", 1);
                }
                if (child.key != "tooltip") continue;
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
                if (child.key == "tooltip") text += Localize(Value(child, "key"));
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
            std::string display, diagnostic = name;
            if (!Value(node, "diagnostic").empty()) diagnostic += "\n" + Value(node, "diagnostic");
            bool available = true;
            for (const auto& part : node.children)
            {
                if (part.key != "part") continue;
                const auto query = Value(part, "query");
                std::string formatted;
                const bool known = ReadPart(data, part, formatted);
                if (!known) formatted = missing_;
                available = available && known;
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
            data.Set(name + ".tooltip", Tooltip(node, data));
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
            if (child.key == "part" && Value(child, "query") == query) return &child;
        return nullptr;
    }
    static bool ReadPart(const Data& data, const Node& part, std::string& formatted)
    {
        formatted.clear();
        const auto query = Value(part, "query");
        const auto* raw = data.Find(query);
        if (!data.ResolveBool(query + ".available") || !raw) return false;
        if (const auto* decimal = std::get_if<double>(raw)) formatted = Format(*decimal, part);
        else if (const auto* integer = std::get_if<std::int64_t>(raw)) formatted = Format(static_cast<double>(*integer), part);
        return !formatted.empty();
    }
    static bool ReadText(const Data& data, const std::string& source, std::string& text)
    {
        const auto* raw = data.Find(source);
        const auto* availability = data.Find(source + ".available");
        const auto* value = raw ? std::get_if<std::string>(raw) : nullptr;
        const auto* available = availability ? std::get_if<bool>(availability) : nullptr;
        if (!value || !available || !*available) return false;
        text = *value;
        return true;
    }
    std::string Localize(const std::string& key) const
    {
        const auto translated = localize_ ? localize_(key) : std::string{};
        return translated == key ? std::string{} : translated;
    }
    std::string Tooltip(const Node& node, const Data& data)
    {
        std::string tooltip;
        for (const auto& declaration : node.children)
        {
            if (declaration.key != "tooltip") continue;
            const auto key = Value(declaration, "key");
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
                for (const auto& binding : declaration.children)
                    if (binding.key == "binding" && Value(binding, "token") == token)
                    {
                        const auto textSource = Value(binding, "source");
                        if (!textSource.empty()) bound = ReadText(data, textSource, replacement);
                        else if (const auto* part = FindPart(node, Value(binding, "query")))
                            bound = ReadPart(data, *part, replacement);
                    }
                if (!bound)
                {
                    replacement = source.substr(begin, end - begin + 1);
                    diagnostics_.push_back("topbar.tooltip_unresolved: " + Value(node, "name") + " " + key + " " + replacement);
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
    static std::string Format(double value, const Node& part)
    {
        const auto scaled = value * Number(part, "scale", 1);
        if (!std::isfinite(scaled)) return {};
        std::ostringstream output;
        output.imbue(std::locale::classic());
        output << std::fixed << std::setprecision(static_cast<int>(Number(part, "precision", 0))) << scaled;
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
