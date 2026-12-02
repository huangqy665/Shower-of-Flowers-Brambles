#pragma once

#include "government_panels.hpp"

#include <iostream>
#include <set>
#include <string_view>

namespace dillen::apps {

inline void CheckGovernmentGraphics(const PlayerFrontend& front, const host::StandaloneSession& session, kernel::EntityId player,
    std::string_view tab, kernel::EntityId expectedTarget = {})
{
    namespace gui = presentation::gui;
    using Value = kernel::MechanismValue;
    using Id = kernel::StaticDefinitionId;
    using Widget = gui::GuiResolvedWidget;
    const bool politics = tab == "politics", ministers = tab == "intelligence-ministers";
    const auto require = [&](bool ok, const std::string& message) {
        if (!ok) throw std::runtime_error("Government graphics (" + std::string(tab) + "): " + message);
    };
    require(politics || ministers || tab == "intelligence", "unrecognised check stage");
    const NativeWorldInspector world(session);
    const auto& catalog = session.Catalog();
    const auto& interpreter = front.Interpreter();
    const auto* root = politics ? "country_politics" : "country_espionage";
    const auto* backing = politics ? "bg_politics" : "bg_intelligence";
    const auto* strip = politics ? "GFX_topcolor_politics" : "GFX_topcolor_espionage";
    const auto widget = [&](const char* name, std::string_view list = {}, std::uint64_t item = 0) -> const Widget* {
        for (const auto& node : front.extraWidgets)
            if (node.visible && node.definition && node.definition->name == name && node.listName == list && (!item || node.listItemId == item)) return &node;
        return nullptr;
    };
    require(widget(root) && widget(backing), "native window or background absent");
    require(std::any_of(front.mapQuads.begin(), front.mapQuads.end(), [&](const auto& quad){
        return quad.texture == strip && quad.zOrder < 0 && quad.destination.width > 0;
    }), "missing top-colour draw hook");
    const auto prop = [&](Id id, const std::string& key) -> const Value* {
        const auto slot = catalog.ResolveStaticDefinitionFieldSlot(id, key);
        return slot ? catalog.FindStaticDefinitionValue(id, *slot) : nullptr;
    };
    const auto string = [](const Value* value) -> std::string {
        const auto* result = value ? std::get_if<std::string>(&value->data) : nullptr;
        return result ? *result : std::string{};
    };
    const auto number = [](const Value* value) -> std::optional<double> {
        if (value)
        {
            if (const auto* decimal = std::get_if<double>(&value->data)) return *decimal;
            if (const auto* integer = std::get_if<std::int64_t>(&value->data)) return static_cast<double>(*integer);
        }
        return {};
    };
    const auto reference = [](const Value* value) {
        const auto* ref = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
        return ref && ref->kind == kernel::MechanismReferenceKind::StaticDefinition ? Id{ref->value} : Id{};
    };
    const auto path = [&](const std::string& relative){ return interpreter.ResolveAssetPath(relative, "Dillen-Game/presentation"); };
    const auto same = [](const Widget& left, const Widget& right) {
        return left.definition == right.definition && left.listName == right.listName && left.listItemId == right.listItemId && left.listIndex == right.listIndex;
    };
    const auto image = [&](const Widget* node, const std::filesystem::path& file) {
        return node && std::any_of(front.images.begin(), front.images.end(), [&](const auto& binding){
            return same(*node, binding.widget) && binding.source == file;
        });
    };
    const auto playerTag = world.Name(player);
    const auto skin = path("gfx/interface/skins/country_bg_" + playerTag + ".dds");
    if (std::filesystem::is_regular_file(skin)) require(image(widget("bg_countryskin"), skin), "player skin " + skin.string());
    std::set<std::string> missing;
    const auto checkFlag = [&](const Widget* node, const std::string& tag, const char* spriteName) {
        const auto file = path("gfx/flags/" + tag + ".tga");
        if (!std::filesystem::is_regular_file(file))
        {
            missing.insert(file.generic_string());
            require(!node, "flag shown without source for " + tag);
            return;
        }
        const auto* sprite = interpreter.FindSprite(spriteName);
        require(node && node->spriteName == spriteName && sprite && !sprite->maskFile.empty() &&
            std::filesystem::is_regular_file(path(sprite->maskFile)) &&
            std::any_of(front.maskedSprites.begin(), front.maskedSprites.end(), [&](const auto& binding){
                return same(*node, binding.widget) && binding.source == file;
            }), "missing or misbound masked flag " + tag + " / " + spriteName);
    };
    auto subject = player;
    if (!politics)
    {
        const auto flag = [&](std::string_view tooltip) -> const Widget* {
            for (const auto& node : front.extraWidgets)
                if (node.visible && node.definition && node.definition->name == "country_flag" && node.definition->tooltipSource == tooltip) return &node;
            return nullptr;
        };
        checkFlag(flag("gov.own_name"), playerTag, "GFX_thinshield");
        const auto tag = front.data.ResolveText("gov.target_tag");
        subject = world.Country(tag);
        require(subject && subject != player && (!expectedTarget || expectedTarget == subject), "wrong selected country: " + tag);
        checkFlag(flag("gov.target_name"), tag, "GFX_thinshield");
        const auto priority = world.Field(player, "dillen.country.political_pools", "spy_placement");
        const auto own = number(world.Member(priority, "home_priority"));
        if (own && *own >= 0 && *own <= 3) require(widget("own_priority") && widget("own_priority")->sourcedFrame == *own + 1, "home priority frame");
        const bool foreign = string(world.Member(priority, "mode")) == "native_home_priorities" &&
            number(world.Member(priority, "foreign_priority")) == std::optional<double>{0};
        const auto targetPriority = widget("target_priority");
        require(foreign ? targetPriority && targetPriority->sourcedFrame == 1 && !targetPriority->enabled : !targetPriority, "foreign priority frame/authority");
        for (const auto& node : front.extraWidgets)
            if (node.visible && node.listName == "country_listbox" && node.definition && node.definition->name == "country_button")
            {
                checkFlag(widget("country_icon", node.listName, node.listItemId), world.Name(kernel::EntityId{node.listItemId}), "GFX_minishield");
                const auto rowPriority = widget("priority", node.listName, node.listItemId);
                require(foreign ? rowPriority && rowPriority->sourcedFrame == 1 && !rowPriority->enabled : !rowPriority, "country row priority");
            }
        for (const auto name : {"button_viewproduction", "button_viewministers"})
        {
            const auto button = widget(name);
            require(button && button->sourcedFrame == ((std::string_view(name) == "button_viewministers") == ministers ? 2 : 1), name);
        }
        for (const auto& asset : session.PresentationAssets())
            if (asset.canonicalName == "dillen.presentation.player_decisions.panel")
            {
                std::istringstream filters(asset.properties.at("faction_filters"));
                for (std::string key; filters >> key;)
                    require(std::any_of(front.extraWidgets.begin(), front.extraWidgets.end(), [&](const auto& node){
                        return node.visible && node.listName == "government.factions" && node.spriteName == "GFX_sort_" + key;
                    }), "missing native faction filter: " + key);
            }
    }
    const auto factions = world.Related(subject, "dillen.country.in_faction");
    const auto* symbol = widget("faction_symbol_icon");
    int factionFrame = 0;
    if (factions.size() == 1)
        for (const auto index : catalog.StaticDefinitionIndexesOfType(kernel::StableStaticDefinitionTypeId("dillen.ideology_group.definition")))
        {
            const auto* faction = prop(catalog.StaticDefinitions()[index].id, "faction");
            if (string(world.Member(faction, "tag")) == world.Name(factions.front()))
                factionFrame = static_cast<int>(number(world.Member(faction, "icon")).value_or(0));
        }
    require(factionFrame ? symbol && symbol->spriteName == "GFX_icon_factions" && symbol->sourcedFrame == factionFrame : !symbol, "selected faction atlas frame");
    const auto colour = [&](Id id) -> std::optional<std::uint32_t> {
        const auto* rgb = prop(id, "color");
        const auto* channels = rgb ? std::get_if<Value::List>(&rgb->data) : nullptr;
        if (!channels || channels->size() != 3) return {};
        return static_cast<std::uint32_t>(std::get<std::int64_t>((*channels)[0].data) |
            (std::get<std::int64_t>((*channels)[1].data) << 8) | (std::get<std::int64_t>((*channels)[2].data) << 16));
    };
    const auto checkLegend = [&](const Widget* icon, Id ideology) {
        const auto rgb = colour(ideology);
        if (!rgb) { require(!icon, "unsourced party colour"); return; }
        require(icon && std::any_of(front.mapQuads.begin(), front.mapQuads.end(), [&](const auto& quad){
            return quad.texture == "GFX_legend_icon" && quad.destination.x == icon->rect.x && quad.destination.y == icon->rect.y &&
                quad.destination.width == icon->rect.width && (quad.colour & 0xffffffu) == *rgb && (quad.colour >> 24) != 0;
        }), "native legend texture not tinted with the frozen ideology colour");
    };
    const auto* values = world.Field(subject, "dillen.country.political_values", "values");
    const auto* pop = world.Member(values, "popularity"); const auto* org = world.Member(values, "organization");
    if (!pop) pop = world.Field(subject, "dillen.country.political_values", "history_popularity");
    if (!org) org = world.Field(subject, "dillen.country.political_values", "history_organization");
    if (politics)
    {
        checkLegend(widget("ruling_ideology_icon"), reference(world.Member(values, "ruling_ideology")));
        for (const auto name : {"convoys_icon", "allies_icon", "bombs_icon"}) require(widget(name), name);
    }
    bool complete = true;
    double total = 0;
    std::map<std::uint32_t, double> weights;
    for (const auto index : catalog.StaticDefinitionIndexesOfType(kernel::StableStaticDefinitionTypeId("dillen.ideology.definition")))
    {
        const auto id = catalog.StaticDefinitions()[index].id;
        const auto key = string(prop(id, "source_key"));
        const auto weight = number(world.Member(pop, key));
        const auto rgb = colour(id);
        if (weight && rgb && *weight >= 0) { weights[*rgb] += *weight; total += *weight; } else complete = false;
        if (!politics) continue;
        if (widget("political_legend_item", "political_legend", id.value)) checkLegend(widget("legend_color", "political_legend", id.value), id);
        const auto height = number(world.Member(org, key));
        const auto bar = widget((key + "_org").c_str());
        const auto* resource = interpreter.FindProgressBar("org_bar");
        if (height && *height >= 1 && *height <= 100 && rgb)
            require(bar && resource && bar->definition->type == gui::WidgetType::ColorBox && bar->rect.height ==
                static_cast<int>(*height) * resource->height / 100 && bar->rect.width == resource->width, "organization bar: " + key);
    }
    std::map<std::uint32_t, int> ink;
    int area = 0;
    for (const auto& node : front.extraWidgets)
        if (node.visible && node.definition && node.definition->type == gui::WidgetType::ColorBox && node.definition->name == "political_popularity_chart")
        {
            const auto* rgb = node.definition->textColor;
            const auto byte = [](float channel){ return static_cast<std::uint32_t>(std::lround(channel * 255)); };
            const auto pixels = node.rect.width * node.rect.height;
            ink[byte(rgb[0]) | (byte(rgb[1]) << 8) | (byte(rgb[2]) << 16)] += pixels;
            area += pixels;
        }
    if (!complete || total <= 1) require(area == 0, "unsourced popularity pie");
    else
    {
        const double radius = politics ? 50 : 60;
        require(std::abs(area / (3.141592653589793 * radius * radius) - 1) <= 0.06, "native pie footprint");
        for (const auto& [rgb, weight] : weights)
            require(std::abs(static_cast<double>(ink[rgb]) / area - weight / total) < 0.025, "popularity slice share or colour");
    }
    int portraits = 0, posts = 0;
    for (const auto& node : front.extraWidgets)
    {
        if (!node.visible || !node.definition) continue;
        if (politics && node.listName == "policies_listbox" && node.definition->name == "current_policy_entry")
            checkFlag(widget("country_icon", node.listName, node.listItemId), world.Name(kernel::EntityId{node.listItemId}), "GFX_minishield_small");
        if (node.definition->name != (politics ? "minister_entry" : "foreign_minister_entry") ||
            (node.listName != "minister_list1" && node.listName != "minister_list2")) continue;
        ++posts;
        const auto post = string(prop(Id{node.listItemId}, "source_key"));
        const auto holders = world.Related(subject, "dillen.country." + post);
        const auto person = holders.size() == 1 ? reference(world.Field(holders.front(), "dillen.source.static_profile", "definition")) : Id{};
        const auto name = string(prop(person, "name"));
        if (!name.empty()) require(std::any_of(front.extraText.begin(), front.extraText.end(), [&](const auto& text){
            return text.listName == node.listName && text.listItemId == node.listItemId && text.definition && text.definition->name == "name" && text.text == name;
        }), "wrong cabinet holder: " + post);
        checkLegend(widget("legend_color", node.listName, node.listItemId), reference(prop(person, "ideology")));
        const auto* photo = widget("photo", node.listName, node.listItemId);
        const auto picture = string(prop(person, "picture"));
        if (picture.empty() || picture == "empty_position" || picture == "empty_minister_position")
        { require(!photo, "substitute portrait: " + post); continue; }
        const auto file = path("gfx/pictures/portraits/" + picture + ".tga");
        if (!std::filesystem::is_regular_file(file) || !LoadMaskedSpriteImage(file, DecodeSdlSpriteJpeg))
        { missing.insert(file.generic_string()); require(!photo, "substitute for " + file.string()); continue; }
        require(image(photo, file), "missing or wrong portrait: " + post + " / " + file.string());
        ++portraits;
    }
    require((posts != 0) == (politics || ministers), "cabinet subtab visibility");
    std::cout << "GOVERNMENT_GRAPHICS_CHECK " << tab << " country=" << world.Name(subject) << " pie_pixels=" << area <<
        " faction_frame=" << factionFrame << " posts=" << posts << " portraits=" << portraits << " missing=" << missing.size() << '\n';
    for (const auto& resource : missing) std::cout << "GOVERNMENT_GRAPHICS_MISSING " << resource << '\n';
}

}
