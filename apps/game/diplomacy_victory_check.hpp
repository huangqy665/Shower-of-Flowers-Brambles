#pragma once

#include "../native_world_inspector.hpp"
#include "dds_image.hpp"
#include "gui_draw_list.hpp"

#include <cmath>
#include <filesystem>
#include <map>
#include <stdexcept>

namespace dillen::apps {

struct DiplomacyVictoryCheck
{
    struct Country { double owned = 0, held = 0, unresolved = 0; };
    std::map<kernel::EntityId, Country> countries;
    std::map<std::string, double> factions;
    double total = 0;

    static std::optional<int> Standing(const NativeWorldInspector& inspector, kernel::EntityId observer, kernel::EntityId target)
    {
        const auto endpoint = [](const kernel::MechanismValue* value) {
            const auto* ref = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
            return ref && ref->kind == kernel::MechanismReferenceKind::Entity ? kernel::EntityId{ref->value} : kernel::EntityId{};
        };
        const kernel::MechanismValue* live = nullptr;
        unsigned pairs = 0;
        for (const auto channel : inspector.Entities("dillen.diplomacy.dispatch_pair"))
        {
            constexpr auto component = "dillen.diplomacy.dispatch_window";
            if (endpoint(inspector.Field(channel, component, "sender")) != observer || endpoint(inspector.Field(channel, component, "receiver")) != target) continue;
            ++pairs;
            live = inspector.Member(inspector.Field(channel, component, "standing"), "value");
        }
        if (pairs > 1) return {};
        if (live) return static_cast<int>(std::get<double>(live->data));
        const auto history = inspector.Field(observer, "dillen.source.initialization", "history");
        const auto tag = inspector.Text(inspector.Field(target, "dillen.country.identity", "source_tag"));
        const auto proof = inspector.Member(inspector.Member(history, "opening_relation"), tag);
        if (endpoint(inspector.Member(proof, "observer")) != observer || endpoint(inspector.Member(proof, "target")) != target
            || inspector.Text(inspector.Member(proof, "state")) != "found") return {};
        const auto value = inspector.Member(proof, "value");
        return value ? std::optional<int>{static_cast<int>(std::get<double>(value->data))} : std::nullopt;
    }

    explicit DiplomacyVictoryCheck(const NativeWorldInspector& inspector)
    {
        std::map<kernel::EntityId, std::string> membership;
        for (const auto country : inspector.Entities("dillen.country"))
        {
            const auto entries = inspector.Related(country, "dillen.country.in_faction");
            if (entries.size() > 1) throw std::runtime_error("Ambiguous test faction");
            if (!entries.empty()) membership[country] = inspector.Text(inspector.Field(entries.front(), "dillen.faction.identity", "identifier"));
        }
        for (const auto province : inspector.Entities("dillen.map.region"))
        {
            const auto* value = inspector.Member(inspector.Field(province, "dillen.map.base_values", "amounts"), "points");
            if (!value) continue;
            const auto* decimal = std::get_if<double>(&value->data);
            const double points = decimal ? *decimal : static_cast<double>(std::get<std::int64_t>(value->data));
            total += points;
            const auto owner = inspector.Related(province, "dillen.country.owns_region", true);
            const auto holder = inspector.Related(province, "dillen.country.controls_region", true);
            const auto rebels = inspector.Related(province, "dillen.rebel.controls_region", true);
            if (owner.size() > 1 || holder.size() + rebels.size() > 1) throw std::runtime_error("Non-unique victory point rights");
            if (!owner.empty())
            {
                auto& country = countries[owner.front()];
                country.owned += points;
                if (holder == owner) country.held += points;
                if (holder.empty() && rebels.empty()) country.unresolved += points;
            }
            if (!holder.empty() && membership.count(holder.front())) factions[membership.at(holder.front())] += points;
        }
    }

    static void VerifyBar(const presentation::gui::GuiInterpreter& gui, const presentation::gui::GuiResolvedWidget& widget,
        const char* resource, double fraction)
    {
        namespace ui = presentation::gui;
        const auto* bar = gui.FindProgressBar(resource);
        const auto& sprite = widget.spriteName.empty() ? widget.definition->spriteName : widget.spriteName;
        if (!bar || !bar->horizontal || !bar->HasTexturePair() || sprite != resource
            || !widget.progressValue || std::abs(*widget.progressValue - fraction) > 1e-6
            || widget.rect.width != bar->width || widget.rect.height != bar->height)
            throw std::runtime_error(std::string("Native VP bar does not reflect the province tally: ") + resource + " sprite=" + sprite
                + " fraction=" + (widget.progressValue ? std::to_string(*widget.progressValue) : "missing") + " expected=" + std::to_string(fraction)
                + " size=" + std::to_string(widget.rect.width) + "x" + std::to_string(widget.rect.height));
        ui::GuiDrawListContext context;
        context.textureFile = [&](const std::string& path, int& width, int& height) {
            const auto resolved = gui.ResolveAssetPath(path, "Dillen-Game/presentation");
            const auto image = presentation::LoadDds(resolved.string());
            if (!image) throw std::runtime_error("Could not decode declared VP texture: " + resolved.string());
            width = static_cast<int>(image.width); height = static_cast<int>(image.height);
            return resolved.filename().string();
        };
        const std::vector<ui::GuiResolvedWidget> widgets{widget};
        ui::GuiDrawListReport report;
        const auto quads = ui::BuildGuiDrawList(gui, ui::BuildGuiRenderQueue(widgets, {}), context, report);
        const int green = static_cast<int>(std::lround(fraction * bar->width));
        const int red = bar->width - green;
        if (report.unresolvedTexture || quads.size() != static_cast<unsigned>((green != 0) + (red != 0)))
            throw std::runtime_error("Wrong number of textured VP bar segments");
        for (const auto& quad : quads)
        {
            const bool first = quad.texture == "progress_bar_green.dds";
            if ((!first && quad.texture != "progress_bar_red.dds") || !quad.hasClip || quad.clip.width != (first ? green : red)
                || quad.clip.x != widget.rect.x + (first ? 0 : green) || quad.clip.y != widget.rect.y || quad.clip.height != bar->height)
                throw std::runtime_error("VP bar does not clip the original red/green textures to the correct extent");
        }
    }
};

}
