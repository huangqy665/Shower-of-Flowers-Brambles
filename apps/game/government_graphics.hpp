#pragma once

#include "frontend.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <vector>

namespace dillen::apps {

class GovernmentGraphics
{
    using Widget = presentation::gui::GuiResolvedWidget;
    using Definition = presentation::gui::WidgetDefinition;
    using Type = presentation::gui::WidgetType;
    using Rect = presentation::gui::GuiRect;
public:
    using Rgb = std::uint32_t;
    struct Party {
        std::string key;
        Rgb colour;
        std::optional<double> popularity, organization;
    };

    void Bind(const presentation::gui::GuiInterpreter& gui, const char* pie)
    {
        radius_ = 0;
        for (const auto& doc : gui.Documents())
            for (const auto& types : doc.root.fields)
            {
                if (types.name != "spriteTypes" || !types.value.block) continue;
                for (const auto& entry : types.value.block->fields)
                {
                    if (entry.name != "PieChartType" || !entry.value.block) continue;
                    const auto& fields = entry.value.block->fields;
                    const auto field = [&](const char* key) -> std::string {
                        for (const auto& item : fields) if (item.name == key) return item.value.scalar;
                        return {};
                    };
                    if (field("name") != pie) continue;
                    const auto size = field("size");
                    int radius = 0;
                    const auto result = std::from_chars(size.data(), size.data() + size.size(), radius);
                    if (result.ec == std::errc{} && result.ptr == size.data() + size.size() && radius > 0 && radius <= 512)
                        radius_ = radius;
                }
            }
        if (!radius_) throw std::runtime_error(std::string("Missing native PieChartType size: ") + pie);
    }

    void SetParties(const std::vector<Party>& parties)
    {
        spans_.clear();
        organization_.clear();
        double total = 0;
        bool complete = !parties.empty();
        for (const auto& party : parties)
        {
            if (party.organization && *party.organization >= 0 && *party.organization <= 100)
                organization_.emplace(party.key + "_org", std::make_pair(party.colour, static_cast<int>(*party.organization)));
            if (party.popularity && *party.popularity >= 0) total += *party.popularity;
            else complete = false;
        }
        if (!complete || !std::isfinite(total) || total <= 1) return;
        std::vector<std::pair<int, Rgb>> ends;
        int end = 0;
        for (const auto& party : parties)
        {
            const auto share = static_cast<int>(std::nearbyint(std::floor(*party.popularity * 100000 / total) / 1000));
            if (share > 0) ends.emplace_back(end += share, party.colour);
        }
        constexpr double circle = 6.2831853071795864769;
        for (int row = 0; row < 2 * radius_; ++row)
        {
            const double up = radius_ - row - 0.5;
            const double half = std::sqrt(radius_ * radius_ - up * up);
            const int left = static_cast<int>(std::ceil(radius_ - half - 0.5));
            const int right = static_cast<int>(std::floor(radius_ + half - 0.5));
            for (int column = left; column <= right; ++column)
            {
                auto angle = std::atan2(up, column + 0.5 - radius_);
                if (angle < 0) angle += circle;
                const auto found = std::find_if(ends.begin(), ends.end(), [&](const auto& slice){ return angle * 100 < slice.first * circle; });
                if (found == ends.end()) continue;
                if (!spans_.empty() && spans_.back().colour == found->second && spans_.back().rect.y == row &&
                    spans_.back().rect.x + spans_.back().rect.width == column) ++spans_.back().rect.width;
                else spans_.push_back({{column, row, 1, 1}, found->second});
            }
        }
    }

    bool HasPie() const { return !spans_.empty(); }
    bool HasOrganization() const { return !organization_.empty(); }

    void PaintChart(PlayerFrontend& front, const Widget& widget)
    {
        if (widget.definition->name == "political_popularity_chart")
        {
            for (const auto& span : spans_)
            {
                Rect rect = span.rect;
                rect.x += widget.rect.x - radius_;
                rect.y += widget.rect.y;
                Fill(front, widget, rect, span.colour);
            }
        }
        else if (const auto found = organization_.find(widget.definition->name); found != organization_.end())
        {
            const auto* bar = front.Interpreter().FindProgressBar(widget.spriteName);
            if (!bar || bar->horizontal || bar->width <= 0 || bar->height <= 0) return;
            const int height = found->second.second * bar->height / 100;
            if (height > 0) Fill(front, widget, {widget.rect.x, widget.rect.y + bar->height - height, bar->width, height}, found->second.first);
        }
    }

    void BindLegend(Widget& widget, Rgb colour)
    {
        widget.definition = Ink(*widget.definition, colour, Type::Window);
    }

    static void AppendGraphics(PlayerFrontend& front)
    {
        constexpr auto graphicsOrder = std::numeric_limits<std::size_t>::max();
        auto& output = front.mapQuads;
        output.erase(std::remove_if(output.begin(), output.end(), [](const auto& quad) {
            return quad.order == std::numeric_limits<std::size_t>::max() && (quad.texture == "GFX_legend_icon" ||
                quad.texture == "GFX_topcolor_politics" || quad.texture == "GFX_topcolor_espionage");
        }), output.end());
        const auto root = std::find_if(front.extraWidgets.begin(), front.extraWidgets.end(), [](const auto& widget) {
            return widget.visible && widget.definition && (widget.definition->name == "country_politics" || widget.definition->name == "country_espionage");
        });
        if (root == front.extraWidgets.end()) return;
        const auto context = front.Context(front.data);
        presentation::gui::GuiWindowRuntime top;
        if (top.Bind(front.Interpreter(), root->definition->name == "country_politics" ? "topcolor_politics" : "topcolor_espionage"))
            for (const auto& icon : top.ResolveLayout(context))
            {
                if (!icon.definition) continue;
                const auto& spriteName = icon.spriteName.empty() ? icon.definition->spriteName : icon.spriteName;
                const auto* sprite = front.Interpreter().FindSprite(spriteName);
                int width = 0, height = 0;
                if (!icon.visible || !sprite || !sprite->tiled || !context.textureSize(spriteName, width, height) || width <= 0 || height <= 0) continue;
                const int right = std::min(icon.rect.x + sprite->tileWidth, context.rootClientRect.x + context.rootClientRect.width);
                const int bottom = std::min(icon.rect.y + sprite->tileHeight, context.rootClientRect.y + context.rootClientRect.height);
                for (int topY = icon.rect.y; topY < bottom; topY += height)
                    for (int left = icon.rect.x; left < right; left += width)
                    {
                        presentation::gui::GuiDrawQuad quad;
                        quad.texture = sprite->name;
                        quad.source = {0, 0, std::min(width, right - left), std::min(height, bottom - topY)};
                        quad.destination = {left, topY, quad.source.width, quad.source.height};
                        quad.zOrder = -1;
                        quad.order = graphicsOrder;
                        output.push_back(std::move(quad));
                    }
            }
        for (const auto& widget : front.extraWidgets)
        {
            if (!widget.visible || !widget.definition || widget.definition->type != Type::Window || widget.spriteName != "GFX_legend_icon") continue;
            int width = 0, height = 0;
            if (!context.textureSize(widget.spriteName, width, height)) continue;
            presentation::gui::GuiDrawQuad quad;
            quad.texture = widget.spriteName;
            quad.source = {0, 0, width, height};
            quad.destination = widget.rect;
            const auto byte = [](float value){ return static_cast<Rgb>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255)); };
            const auto* colour = widget.definition->textColor;
            quad.colour = byte(colour[0]) | (byte(colour[1]) << 8) | (byte(colour[2]) << 16) | (byte(widget.opacity) << 24);
            quad.zOrder = widget.zOrder;
            quad.clip = widget.clipRect;
            quad.hasClip = widget.hasClipRect;
            quad.order = graphicsOrder;
            output.push_back(std::move(quad));
        }
    }
private:
    struct Span { Rect rect; Rgb colour; };
    const Definition* Ink(const Definition& native, Rgb colour, Type type)
    {
        auto [found, inserted] = inks_.try_emplace({&native, colour}, native);
        if (inserted)
        {
            found->second.type = type;
            for (int channel = 0; channel < 3; ++channel)
                found->second.textColor[channel] = ((colour >> (16 - channel * 8)) & 255u) / 255.0f;
        }
        return &found->second;
    }
    void Fill(PlayerFrontend& front, Widget widget, Rect rect, Rgb colour)
    {
        widget.definition = Ink(*widget.definition, colour, Type::ColorBox);
        widget.rect = rect;
        widget.enabled = false;
        widget.order = front.extraWidgets.size();
        front.extraWidgets.push_back(std::move(widget));
    }
    int radius_ = 0;
    std::map<std::pair<const Definition*, Rgb>, Definition> inks_;
    std::map<std::string, std::pair<Rgb, int>> organization_;
    std::vector<Span> spans_;
};

}
