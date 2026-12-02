#pragma once

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

#include "frontend.hpp"
#include "production_builder.hpp"
#include "standalone_session.hpp"

namespace dillen::apps {

template<class Click, class Draw, class Escape>
void CheckProductionBuilders(PlayerFrontend& ui, host::StandaloneSession& session, Click click, Draw draw, Escape escape)
{
    namespace gui = presentation::gui;
    using Widget = gui::GuiResolvedWidget;
    const auto before = session.Runtime().AcquireQuerySnapshot();
    const auto require = [](bool condition, const std::string& message) {
        if (!condition) throw std::runtime_error("production builder: " + message);
    };
    const auto widget = [&](std::string_view name, std::string_view list = {}, std::uint64_t id = 0) -> const Widget* {
        for (const auto& item : ui.Widgets())
            if (item.visible && item.definition && item.definition->name == name && item.listName == list
                && (!id || item.listItemId == id)) return &item;
        return nullptr;
    };
    const auto text = [&](std::string_view name, std::string_view list = {}, std::uint64_t id = 0) {
        for (const auto& item : ui.extraText)
            if (item.definition && item.definition->name == name && item.listName == list && (!id || item.listItemId == id)) return item.text;
        return std::string{};
    };
    const auto sprite = [](const Widget& item) { return item.spriteName.empty() ? item.definition->spriteName : item.spriteName; };
    const auto hitPoint = [&](const Widget& item) -> std::optional<std::pair<int,int>> {
        auto bounds = item.rect;
        if (item.hasClipRect)
        {
            const int left = std::max(bounds.x,item.clipRect.x), top = std::max(bounds.y,item.clipRect.y);
            bounds = {left,top,std::min(bounds.x+bounds.width,item.clipRect.x+item.clipRect.width)-left,
                std::min(bounds.y+bounds.height,item.clipRect.y+item.clipRect.height)-top};
        }
        if (bounds.width <= 0 || bounds.height <= 0) return {};
        for (const auto vertical : {bounds.y + bounds.height / 2,bounds.y,bounds.y + bounds.height - 1})
            for (const auto horizontal : {bounds.x + bounds.width / 2,bounds.x,bounds.x + bounds.width - 1})
                if (gui::HitTestGuiWidgets(ui.Widgets(),horizontal,vertical) == &item) return std::pair{horizontal,vertical};
        return {};
    };
    const auto pick = [&](std::uint64_t id) {
        const auto* select = widget("select","queue",id);
        const auto point = select ? hitPoint(*select) : std::nullopt;
        require(point.has_value(),"cannot hit original row for " + std::to_string(id));
        ui.Press(point->first,point->second); ui.Release(point->first,point->second); ui.Layout();
        require(widget("select","stats_pos",id) != nullptr,"row click did not select its frozen ID");
    };
    const auto verifySprite = [&](const Widget* item, const std::string& expected, int frames, int frame) {
        require(item && sprite(*item) == expected, expected + " not used by the resolved row");
        const auto* resource = ui.Interpreter().FindSprite(expected);
        require(resource && resource->frameCount == frames, expected + " declaration");
        const auto context = ui.Context(ui.data);
        int width{}, height{};
        require(context.textureSize(expected, width, height), expected + " texture");
        const auto index = gui::ResolveSpriteFrameIndex(*resource, *item->definition, 0, item->sourcedFrame, item->sourcedFrame > 0);
        const auto rect = gui::ResolveSpriteFrameSourceRect(*resource, width, height, index);
        require(index == frame && rect.width == item->rect.width && rect.height == item->rect.height && item->hasClipRect,
            expected + " native texture frame or list clip");
    };
    struct Branch { const char* key; const char* open; const char* window; const char* photo; const char* label; };
    const auto playerTag = ui.data.ResolveText("app.player");
    NativeWorldInspector inspector(session);
    const auto player = inspector.Country(playerTag);
    require(static_cast<bool>(player),"no authoritative player for " + playerTag);
    for (const auto branch : {Branch{"land","brig_attach","brigade_builder_window","selected_brigade_photo","selected_brigade_label"},
        Branch{"air","build_air_button","air_builder_window","selected_plane_photo","selected_plane_label"},
        Branch{"naval","build_ship_button","ship_builder_window","selected_ship_photo","selected_ship_label"}})
    {
        std::optional<builder_check::CountryView> witness;
        auto tag = playerTag;
        click(branch.open, std::nullopt, "");
        const auto initial = [&] {
            require(widget(branch.window) && !widget("country_production"), std::string(branch.key) + " did not replace the production frame");
            require(widget("accept") && !widget("accept")->enabled && !widget(branch.photo) && !widget("select", "stats_pos")
                && text(branch.label).empty() && text("serial_value") == "1" && text("paralell_value") == "1",
                std::string(branch.key) + " has a fabricated initial selection or quantity");
        };
        initial();
        if (!widget("select","queue"))
        {
            require(builder_check::LockedBranch(session,player,tag,branch.key),tag + " has an empty " + branch.key + " list without proof that all units are locked");
            require(!widget("model_overlay") && !widget("counter_type","queue") && text("name","queue").empty(),"empty list rendered a design");
            draw(std::string("production-builder-") + branch.key);
            click("cancel",std::nullopt,"");
            require(widget("country_production") && !widget(branch.window) && session.Runtime().AcquireQuerySnapshot() == before,
                "empty builder did not return to the unchanged production page");
            tag = playerTag == "GER" ? "ENG" : "GER";
            const auto country = inspector.Country(tag);
            require(static_cast<bool>(country),"missing positive-coverage country " + tag);
            witness.emplace(ui,session);
            witness->Open(country);
            click(branch.open,std::nullopt,"");
            initial();
        }
        struct Candidate { std::uint64_t id; std::string key, column; };
        std::vector<std::uint64_t> hittable;
        std::vector<Candidate> candidates;
        for (const auto& item : ui.Widgets())
        {
            if (!item.definition || item.definition->name != "select" || !item.enabled || !item.visible || item.listName != "queue") continue;
            if (!hitPoint(item)) continue;
            const auto* definition = session.StaticDefinitions().Find(kernel::StaticDefinitionId{item.listItemId});
            require(definition && definition->type == kernel::StableStaticDefinitionTypeId("dillen.unit.definition"), "row without a frozen unit ID");
            const auto& type = std::get<std::string>(definition->fields.at("type").data);
            require(type == branch.key, "row from another branch");
            const auto& unitKey = std::get<std::string>(definition->fields.at("source_key").data);
            hittable.push_back(item.listItemId);
            const auto localized = ui.localize(unitKey);
            if (localized.empty() || localized == unitKey || text("name","queue",item.listItemId) != localized || !widget("counter_type","queue",item.listItemId)) continue;
            for (const auto* stat : {"cw", "range", "org", "off", "speed"})
                if (!text(stat,"queue",item.listItemId).empty()) { candidates.push_back({item.listItemId,unitKey,stat}); break; }
        }
        const auto owner = inspector.Country(tag);
        std::filesystem::path expectedPhoto;
        const auto candidate = std::find_if(candidates.begin(),candidates.end(),[&](const Candidate& row) {
            expectedPhoto = builder_check::NativePhoto(ui,session,owner,tag,row.key);
            pick(row.id);
            require((widget(branch.photo) != nullptr) == !expectedPhoto.empty(),"wrong model photo visibility for " + tag + "/" + row.key);
            return !expectedPhoto.empty();
        });
        require(candidate != candidates.end(),tag + " " + branch.key + " has no native row with art; hittable=" + std::to_string(hittable.size())
            + " localized/counter/stat=" + std::to_string(candidates.size()));
        const auto id = candidate->id;
        const auto& key = candidate->key;
        const auto& column = candidate->column;
        const auto other = std::find_if(hittable.begin(),hittable.end(),[&](auto value) { return value != id; });
        if (other != hittable.end())
        {
            pick(*other);
            pick(id);
        }
        draw(std::string("production-builder-") + branch.key + (witness ? "-" + tag : ""));
        const auto* selected = widget("select", "stats_pos", id);
        require(selected && !selected->enabled && !text(branch.label).empty(), "selected model or read-only stats row missing: " + key);
        const auto* rowCounter = widget("counter_type", "queue", id);
        verifySprite(rowCounter, "GFX_counter_" + key, 1, 1);
        verifySprite(widget("counter_size", "queue", id), "GFX_counter_size", 6, 1);
        verifySprite(widget("counter_type", "stats_pos", id), "GFX_counter_" + key, 1, 1);
        verifySprite(widget("counter_size", "stats_pos", id), "GFX_counter_size", 6, 1);
        const auto* listRow = widget("select", "queue", id);
        require(listRow && selected->clipRect.width == listRow->clipRect.width, "selected stats clipped to a half-width native anchor");
        require(!text(column, "queue", id).empty() && text(column, "queue", id) == text(column, "stats_pos", id)
            && text("name", "queue", id) == text("name", "stats_pos", id), "selected columns disagree with the clicked row");
        const auto* photo = widget(branch.photo);
        require(photo && widget("model_overlay"), "missing original model window art");
        const auto binding = std::find_if(ui.images.begin(), ui.images.end(), [&](const auto& image) {
            return image.widget.definition == photo->definition;
        });
        require(binding != ui.images.end() && std::filesystem::is_regular_file(binding->source)
            && binding->source.parent_path().filename() == "models", "selected photo is not a local model");
        require(binding->source == expectedPhoto,"wrong native model fallback for " + tag + "/" + key + ": expected " + expectedPhoto.string()
            + ", displayed " + binding->source.string());
        const auto* accept = widget("accept");
        const auto regularMp = text("mp_cost_value");
        require(accept && (!accept->enabled || (!regularMp.empty() && regularMp == text("mp", "stats_pos", id))),
            "enabled order lacks its manpower quote");
        const auto* type = session.StaticDefinitions().Find(kernel::StaticDefinitionId{id});
        const auto practice = type->fields.find("on_completion");
        if (practice != type->fields.end())
        {
            const auto expected = "icon_" + std::get<std::string>(practice->second.data);
            if (const auto* resource = ui.Interpreter().FindSprite(expected); resource && resource->frameCount == 1
                && std::filesystem::is_regular_file(ui.Interpreter().ResolveTexture(expected, "Dillen-Game/presentation")))
                require(widget("on_complete_icon") && sprite(*widget("on_complete_icon")) == expected, "wrong practical for " + key);
        }
        for (const auto* control : {"serial_plus", "serial_minus"})
        {
            click(control, std::nullopt, "");
            require(text("serial_value") == (std::string_view(control) == "serial_plus" ? "2" : "1")
                && widget("select", "stats_pos", id), "quantity change lost the selection");
            if (!regularMp.empty() && !text("mp_cost_value").empty())
                require(std::llround(std::stod(text("mp_cost_value")) * 100) == std::llround(std::stod(regularMp) * 100)
                    * (std::string_view(control) == "serial_plus" ? 2 : 1), "serial total is not the unit's manpower times the quantity");
        }
        if (std::string_view(branch.key) == "land")
        {
            for (const auto frame : {2, 1})
            {
                click("as_reserves", std::nullopt, "");
                const auto* box = widget("as_reserves");
                require(box && box->sourcedFrame == frame && widget("select", "stats_pos", id), "reserve toggle lost its frame or unit");
            }
            require(text("mp_cost_value") == regularMp, "regular quote changed after toggling reserves twice");
        }
        if (const auto* sort = widget("sort_prio"); sort && sort->enabled)
        {
            click("sort_prio", std::nullopt, "");
            click("sort_prio", std::nullopt, "");
            require(widget("select", "stats_pos", id) != nullptr, "re-sorting selected another unit");
        }
        const auto* cancel = widget("cancel");
        require(cancel && cancel->enabled && cancel->definition->actions.onClick == "economy.builder_close", "missing original builder Cancel");
        const int cancelX = cancel->rect.x + cancel->rect.width / 2;
        const int cancelY = cancel->rect.y + cancel->rect.height / 2;
        const auto* hit = gui::HitTestGuiWidgets(ui.Widgets(), cancelX, cancelY);
        require(hit == cancel, std::string(branch.key) + " Cancel hit " + (hit && hit->definition ? hit->definition->name : "nothing"));
        ui.Press(cancelX,cancelY);
        ui.Release(cancelX,cancelY);
        ui.Layout();
        require(!widget(branch.window) && !widget("select", "stats_pos"), std::string(branch.key) + " back retained the builder");
        require(widget("country_production") && widget("brig_attach") && widget("build_air_button") && widget("build_ship_button"),
            std::string(branch.key) + " back did not restore the production page");
        require(session.Runtime().AcquireQuerySnapshot() == before, "browsing or quoting published a different world");
        if (witness)
        {
            witness.reset(); ui.Layout();
            require(widget("country_production") && ui.data.ResolveText("app.player") == playerTag, "did not restore the player's production view");
        }
        std::cout << "PLAYER_NATIVE_PRODUCTION_BUILDER branch=" << branch.key << " player=" << playerTag
            << " player_locked_empty=" << (playerTag != tag) << " positive_country=" << tag << " unit=" << key
            << " photo=" << expectedPhoto.filename().string() << " frozen_world=unchanged\n";
    }
    click("build_air_button", std::nullopt, "");
    click("serial_plus", std::nullopt, "");
    escape();
    require(widget("country_production") && widget("brig_attach") && !widget("air_builder_window"), "focused Escape did not return to production");
    require(session.Runtime().AcquireQuerySnapshot() == before, "Escape published a different world");
}

}
