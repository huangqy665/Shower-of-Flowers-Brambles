#pragma once

#include <algorithm>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>
#include "dds_image.hpp"
#include "gui_action_bridge.hpp"
#include "gui_asset_catalog.hpp"
#include "gui_command_router.hpp"
#include "gui_query_publisher.hpp"
#include "gui_text_publisher.hpp"
#include "localisation_csv.hpp"
#include "map_mode.hpp"
#include "standalone_session.hpp"
#include "../lib/desktop/desktop_gui_layout.hpp"

namespace dillen::tests::assembly_map_plan_icons {

namespace gui = presentation::gui;
namespace layout = dillen::desktop::detail;
using Value = kernel::MechanismValue;
using Asset = presentation_contract::PresentationAsset;

inline void Require(bool passed, const std::string& detail)
{
    if (!passed) throw std::runtime_error(detail);
}

struct Route
{
    std::string action, target, when, accept;
};

template<class SelectQueries>
inline bool Check(host::StandaloneSession& session, const std::map<std::string, kernel::EntityId>& countries,
    const presentation::GuiAssetCatalog& guiAssets, const presentation::LocalisationCsvCatalog& localisation,
    const adapter::GuiCommandRouter& commands, const kernel::AlgorithmExecutionPolicy& policy,
    const kernel::AlgorithmExecutionPolicy& commandPolicy, const SelectQueries& selectQueries,
    const std::shared_ptr<const gui::GuiConditions>& preparedExpressions)
{
    std::string stage = "desktop declarations";
    try
    {
        const auto& catalog = session.Catalog();
        auto& engine = session.Runtime();
        const auto opening = engine.AcquireQuerySnapshot();
        Require(opening && opening->IsPublished(), "no published map");
        const auto& declared = session.PresentationAssets();
        const auto asset = [&](const std::string& name) -> const Asset& {
            const auto found = std::find_if(declared.begin(), declared.end(),
                [&](const auto& entry) { return entry.canonicalName == name; });
            if (found == declared.end()) throw std::runtime_error("missing asset: " + name);
            return *found;
        };
        const auto& profile = asset("dillen.assembly.map.desktop").properties;
        Require(profile.at("icon_query") == "map.bp.overlay" && profile.at("icon_frame_query") == "map.building_frames",
            "plan overlay or building frames disconnected");
        std::string message;
        presentation::MapEntityIndex index;
        if (index.Bind(catalog, asset(profile.at("source_ids")), message) != presentation::MapEntityIndexStatus::Ok)
            throw std::runtime_error(message);
        Require(index.Resolve(presentation::PresentationView(opening)) == presentation::MapEntityIndexStatus::Ok,
            "cannot resolve native map identities");
        std::string tag, alternate;
        for (const auto& [candidate, country] : countries)
        {
            if (opening->Relations().Outgoing(kernel::StableRelationTypeId("dillen.country.owns_region"), country).empty()) continue;
            if (tag.empty()) tag = candidate;
            else { alternate = candidate; break; }
        }
        Require(!alternate.empty(), "need two active countries");
        std::vector<std::uint32_t> cells;
        for (std::uint32_t dense = 1; dense <= index.Count() && cells.size() < 2; ++dense)
            if (index.EntityFor(dense).value && index.SourceIdFor(dense)) cells.push_back(index.SourceIdFor(dense));
        Require(cells.size() == 2, "need two real map cells");

        std::vector<Asset> bindings;
        for (const auto* name : {"dillen.assembly.session.queries", "dillen.assembly.session.selection",
            "dillen.assembly.session.subjects", "dillen.assembly.map.plans", "dillen.assembly.map.plans_text",
            "dillen.assembly.map.plans_invalidation", "dillen.assembly.map.plan_icons", "dillen.assembly.province.picture_identity"})
            bindings.push_back(asset(name));
        selectQueries(asset("dillen.assembly.session.display"), [](const auto& query) {
            return query.name == "app.idle" || query.name == "app.world" || query.name == "app.command";
        }, bindings);
        selectQueries(asset("dillen.presentation.player_province.values"), [](const auto& query) {
            return query.name == "province.source_id" || query.name == "province.terrain";
        }, bindings);
        selectQueries(asset("dillen.assembly.map.province_buildings"), [](const auto& query) {
            return query.name == "map.building_graphics" || query.name == "map.building_inventory" || query.name == "map.province_icons";
        }, bindings);
        std::map<std::string, std::string> groups;
        std::vector<Route> picks;
        Route erase;
        for (const auto& node : asset("dillen.assembly.session.desktop_view").content)
        {
            std::map<std::string, std::string> fields;
            for (const auto& field : node.children) fields[field.key] = field.value;
            if (node.key == "group")
                for (const auto& field : node.children)
                    if (field.key == "asset") groups.emplace(field.value, fields["when"]);
            if (node.key == "pick") picks.push_back({fields["action"], fields["target"], fields["when"], fields["accept_when"]});
            if (node.key == "key" && fields["code"] == "76") erase = {fields["action"], {}, fields["when"], {}};
        }
        Require(erase.action == "map.bp.erase_key" && !erase.when.empty(), "Delete binding missing");
        adapter::GuiQueryPublisher queries;
        adapter::GuiTextPublisher text;
        if (!queries.Bind(bindings, catalog, message) || !text.Bind(bindings, message)) throw std::runtime_error(message);
        auto local = guiAssets.CreateDataStore();
        auto& data = *local.Registry();
        data.SetConditions(preparedExpressions);
        data.Set("app.menu", false);
        data.Set("app.world", true);
        data.Set("host.has_session", true);
        data.Set("host.ready", true);
        data.Set("host.preview", false);
        data.Set("host.busy", false);
        data.Set("start.date", std::string{"1936.1.1"});
        data.Set("start.tag", tag);
        data.Set("desktop.status", std::string{});
        const auto lookup = [&](std::string_view key) -> std::optional<std::string> {
            const auto* entry = localisation.Find(key);
            if (!entry || !entry->valid) return {};
            return presentation::ExpandLocalisationNewlines(entry->text);
        };
        const auto publish = [&] {
            std::set<std::string> active;
            for (const auto& binding : bindings)
                if (binding.kind == "gui_query_binding" && data.EvaluateCondition(groups.at(binding.canonicalName)))
                    active.insert(binding.canonicalName);
            queries.Publish(engine.Query(), catalog, {}, data, policy, {}, &session.StaticDefinitions(), &active);
            for (const auto* name : {"map.bp.state", "map.province_icons", "map.bp.layers", "map.bp.overlay"})
            {
                const auto found = queries.Results().find(name);
                Require(found != queries.Results().end(), std::string("inactive query: ") + name);
                if (!found->second) throw std::runtime_error(std::string(name) + ": " + found->second.message);
            }
            for (const auto& [name, result] : queries.Results())
                if (!result && result.status != runtime::QueryEvaluationStatus::Empty)
                    throw std::runtime_error(name + ": " + result.message);
            text.Publish(data, lookup);
        };
        stage = "initial projection";
        publish();
        Require(data.ResolveBool("app.command") && queries.Subjects().at("player").id == countries.at(tag).value,
            "no commandable player");
        const auto icons = [&] {
            const auto* base = queries.FindValue("map.province_icons");
            const auto* overlay = queries.FindValue("map.bp.overlay");
            Require(base && overlay, "missing typed icon projection");
            const auto& buildings = std::get<Value::List>(std::get<Value::Object>(base->data).at("icons").data);
            const auto& layers = std::get<Value::List>(std::get<Value::Object>(overlay->data).at("icons").data);
            Require(!buildings.empty() && layers.size() >= buildings.size()
                && std::equal(buildings.begin(), buildings.end(), layers.begin()), "building groups or entity references changed");
            auto projected = presentation::ComposeMapIcons(*overlay, index);
            projected.erase(std::remove_if(projected.begin(), projected.end(),
                [](const auto& entry) { return entry.graphicType != "mapinfo"; }), projected.end());
            return projected;
        };
        Require(icons().empty(), "unexpected initial plan symbols");
        const auto invoke = [&](const gui::GuiActionContext& command) {
            stage = command.action;
            const auto subjects = queries.Subjects();
            const auto result = commands.Dispatch(command, subjects, local, queries, &engine, commandPolicy,
                [&](const std::string& operation, const gui::GuiActionContext&, std::string&) {
                    if (operation != "refresh") return false;
                    publish();
                    return true;
                });
            Require(result.handled && result.succeeded && !result.transaction && engine.Query().Revision() == opening->Revision(),
                "expected local command: " + result.message);
            publish();
        };
        const auto trigger = [&](const std::string& action) {
            gui::GuiActionContext event;
            event.action = action;
            event.phase = "click";
            invoke(event);
        };
        const auto pick = [&](std::uint32_t source, const std::string& expected) {
            stage = "pick " + expected;
            const auto route = std::find_if(picks.begin(), picks.end(),
                [&](const auto& candidate) { return candidate.when.empty() || data.EvaluateCondition(candidate.when); });
            Require(route != picks.end() && route->action == expected, "wrong first eligible desktop pick");
            data.Set(route->target, static_cast<std::int64_t>(source));
            publish();
            Require(route->accept.empty() || data.EvaluateCondition(route->accept), "desktop pick rejected");
            trigger(route->action);
        };
        const auto& interpreter = guiAssets.Interpreter();
        const auto press = [&](const std::string& name, std::uint64_t id = 0) {
            stage = "click " + name;
            const std::string window = name.rfind("menubar_", 0) == 0 ? "menubar" : "battleplans_window";
            auto context = data.MakeLayoutContext();
            context.hasRootClientRect = true;
            context.rootClientRect = {0, 0, 1600, 900};
            context.textureSize = [&](std::string_view sprite, int& width, int& height) {
                const auto path = interpreter.ResolveTexture(std::string(sprite), "Dillen-Game/presentation");
                if (path.empty()) return false;
                const auto image = presentation::LoadDds(path.string());
                if (!image) return false;
                width = static_cast<int>(image.width);
                height = static_cast<int>(image.height);
                return true;
            };
            layout::WindowState state;
            Require(state.runtime.Bind(interpreter, window), "missing window " + window);
            layout::WindowFrame frame;
            frame.state = &state;
            frame.LayoutWindow(context, layout::Viewport(1600, 900, context));
            const auto found = std::find_if(frame.pixels.begin(), frame.pixels.end(), [&](const auto& widget) {
                return widget.definition->name == name && widget.listItemId == id;
            });
            Require(found != frame.pixels.end() && found->enabled && found->visible, "control not accessible");
            const auto hit = layout::Intersect(found->rect, found->clipRect);
            const int mouseX = hit.x + hit.width / 2, mouseY = hit.y + hit.height / 2;
            const auto* front = layout::FrontControl(frame, mouseX, mouseY);
            Require(layout::Area(hit) && front == &*found,
                "control obscured by " + (front ? front->definition->name : std::string("nothing")));
            if (name == "battleplan_tool_option_entry")
            {
                const auto* row = data.FindStableListItem("map.bp.options", id);
                Require(row && row->Find("sprite") && found->spriteName == gui::GuiDataValueToText(*row->Find("sprite"))
                    && found->sourcedFrame == static_cast<int>(id), "incorrect option sprite/frame");
            }
            gui::GuiEventRouter router;
            router.ProcessPress(frame.pixels, frame.input, mouseX, mouseY);
            const auto events = router.ProcessRelease(frame.pixels, frame.input, mouseX, mouseY);
            gui::GuiActionContext click;
            gui::GuiLuaActionBridge bridge;
            bridge.SetFallbackInvoker([&](const auto& event) {
                if (event.phase != "click") return false;
                click = event;
                return true;
            });
            Require(bridge.DispatchEvents(window, events, mouseX, mouseY) == 1 && click.widgetName == name
                && click.listItemId == id && click.hasListItemId == (id != 0), "wrong native click identity");
            if (id)
            {
                Require(found->listSlot != nullptr, "missing list slot");
                click.listDataBinding = found->listSlot->dataSource;
                click.listDataSource = data.ResolveDataPath(click.listDataBinding);
                Require(click.FindListItem(data) != nullptr, "missing stable click row");
            }
            invoke(click);
        };
        const auto rows = [&](const std::string& name) -> const gui::GuiListModel& {
            const auto* list = data.FindList(name);
            Require(list != nullptr, "missing list " + name);
            return *list;
        };
        const auto canErase = [&] {
            const bool enabled = data.ResolveBool("map.bp.state.can_erase");
            Require(data.EvaluateCondition(erase.when) == enabled, "Delete gate differs from selection");
            for (const auto& widget : interpreter.ResolveWindowLayout("battleplans_window", data.MakeLayoutContext()))
                if (widget.definition && widget.definition->name == "erase")
                {
                    Require((widget.visible && widget.enabled) == enabled, "erase button differs from selection");
                    return enabled;
                }
            throw std::runtime_error("missing erase control");
        };

        press("menubar_plans_open");
        Require(!data.ResolveBool("map.bp.state.editing"), "empty book exposed drawing tools");
        press("new_plan");
        Require(!data.ResolveBool("map.bp.state.editing"), "naming exposed drawing tools");
        press("save_confirm");
        const auto first = rows("map.bp.book").items.front().id;
        press("icons");
        stage = "configured palette";
        Require(!canErase() && data.ResolveBool("map.bp.state.placing")
            && !data.EvaluateCondition(profile.at("icon_pick_when")) && !data.EvaluateCondition(profile.at("marker_box_when")),
            "placement conflicted with other map controls");
        std::vector<std::string> types, labels;
        for (const auto& definition : session.StaticDefinitions().All())
        {
            if (definition.type != kernel::StableStaticDefinitionTypeId("dillen.assembly.plan.tool")
                || definition.fields.at("source_key") != Value("tool_icons")) continue;
            const auto& sprite = std::get<std::string>(definition.fields.at("icon").data);
            const auto& options = std::get<Value::List>(definition.fields.at("options").data);
            const auto* sheet = interpreter.FindSprite(sprite);
            const auto& palette = rows("map.bp.options");
            Require(sheet && sheet->frameCount == static_cast<int>(options.size()) && options.size() == palette.size(),
                "settings and native palette disagree");
            for (std::size_t offset = 0; offset < options.size(); ++offset)
            {
                const auto& option = std::get<Value::Object>(options[offset].data);
                const auto& graphic = std::get<std::string>(option.at("type").data);
                const auto label = lookup(std::get<std::string>(option.at("name").data));
                const auto& row = palette.items[offset];
                Require(row.id == offset + 1 && row.Find("option_tip") && label && !label->empty()
                    && gui::GuiDataValueToText(*row.Find("option_tip")) == *label
                    && row.Find("sprite") && gui::GuiDataValueToText(*row.Find("sprite")) == sprite
                    && row.Find("graphic") && gui::GuiDataValueToText(*row.Find("graphic")) == graphic
                    && guiAssets.FindGraphic(profile.at("marker_gfx_section"), "mapinfo", graphic),
                    "unresolved tool option " + graphic);
                types.push_back(graphic);
                labels.push_back(*label);
            }
        }
        Require(types.size() == 11, "expected the complete native icon sheet");
        for (const auto* conflict : {"production.placement.open", "military.tactical.open"})
        {
            data.Set(conflict, true);
            publish();
            Require(!data.ResolveBool("map.bp.state.editing") && rows("map.bp.options").empty(),
                std::string("editing during ") + conflict);
            data.Set(conflict, false);
        }
        data.Set("map.bp.pick_source", std::int64_t{2147483647});
        publish();
        Require(rows("map.bp.placement").empty() && icons().empty(), "unmapped pick became a plan icon");
        data.Set("map.bp.pick_source", std::int64_t{0});
        publish();
        const auto originalProvince = data.ResolveText("province.selected_source_id");
        press("battleplan_tool_option_entry", types.size());
        pick(cells.front(), "map.bp.place");
        const auto firstIcon = data.ResolveText("map.bp.object");
        const auto placed = icons();
        Require(placed.size() == 1 && placed.front().graphic == types.back()
            && placed.front().dense == index.IndexForSource(cells.front()) && !placed.front().centre
            && data.ResolveText("map.bp.selected_title") == labels.back() && canErase()
            && data.ResolveText("province.selected_source_id") == originalProvince
            && data.ResolveNumber("map.bp.pick_source") == 0, "placement, selection, or province isolation failed");
        press("battleplan_tool_option_entry", 1);
        Require(icons().size() == 1 && icons().front().graphic == types.back(), "changing tool option rewrote a placed object");
        pick(cells.front(), "map.bp.place");
        const auto otherIcon = data.ResolveText("map.bp.object");
        Require(otherIcon != firstIcon && icons().size() == 2, "same-cell icon was lost");
        press("select");
        pick(cells.front(), "map.bp.select_pick");
        Require(data.ResolveText("map.bp.object") == firstIcon && canErase() && data.ResolveBool("province.open")
            && data.ResolveNumber("province.view.source_id") == cells.front(), "selection did not pass through to province");
        pick(cells.front(), "map.bp.select_pick");
        Require(data.ResolveText("map.bp.object") == otherIcon && data.ResolveText("map.bp.selected_title") == labels.front(),
            "cannot cycle overlapping symbols");
        trigger(erase.action);
        Require(!canErase() && icons().size() == 1 && icons().front().graphic == types.back(), "Delete removed wrong symbol");
        pick(cells.front(), "map.bp.select_pick");
        pick(cells.back(), "map.bp.select_pick");
        Require(!canErase() && icons().size() == 1, "empty cell did not clear selection");
        pick(cells.front(), "map.bp.select_pick");
        press("visibility", first);
        Require(!canErase() && icons().empty() && !data.ResolveBool("map.bp.state.editing")
            && rows("map.bp.objects").size() == 1, "hidden plan remained editable or lost objects");
        press("visibility", first);
        press("new_plan");
        press("save_confirm");
        const auto second = rows("map.bp.book").items.back().id;
        press("icons");
        pick(cells.back(), "map.bp.place");
        Require(second != first && icons().size() == 2, "visible plans did not compose");
        press("visibility", first);
        Require(canErase() && icons().size() == 1 && icons().front().dense == index.IndexForSource(cells.back()),
            "hiding another plan changed the selected object");
        press("visibility", first);
        press("background_button", first);
        Require(!canErase(), "plan switch kept another plan's selection");
        press("remove_plan");
        press("save_cancel");
        Require(icons().size() == 2, "cancel removed plan objects");
        press("remove_plan");
        press("save_confirm");
        Require(icons().size() == 1 && rows("map.bp.objects").size() == 1 && rows("map.bp.book").size() == 1
            && icons().front().dense == index.IndexForSource(cells.back()) && rows("map.bp.book").items.front().id == second,
            "plan removal did not purge exactly its own objects");
        press("select");
        pick(cells.back(), "map.bp.select_pick");
        press("erase");
        Require(!canErase() && icons().empty() && rows("map.bp.objects").empty(), "toolbar erase left a stale selection");
        press("icons");
        pick(cells.front(), "map.bp.place");
        press("close_button");
        Require(icons().size() == 1 && !data.ResolveBool("map.bp.state.can_erase")
            && !data.ResolveBool("map.bp.state.placing"), "closing plan manager lost a symbol or kept a tool active");
        press("menubar_plans_toggle");
        Require(icons().empty() && rows("map.bp.objects").size() == 1, "global hide deleted an object");
        press("menubar_plans_toggle");
        Require(icons().size() == 1, "global show did not restore objects");
        stage = "player invalidation";
        data.Set("start.tag", alternate);
        publish();
        Require(queries.Subjects().at("player").id == countries.at(alternate).value && rows("map.bp.objects").empty()
            && rows("map.bp.book").empty() && icons().empty() && data.ResolveNumber("map.bp.object_serial") == 0
            && data.ResolveText("map.bp.tool") == "select" && engine.AcquireQuerySnapshot() == opening,
            "plan context leaked or simulation changed");
        std::cout << "ASSEMBLY_MAP_PLAN_ICONS_OK tag=" << tag << " options=" << types.size()
            << " cells=" << cells.front() << "/" << cells.back() << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_MAP_PLAN_ICONS_FAILED " << stage << ": " << error.what() << std::endl;
        return false;
    }
}

}
