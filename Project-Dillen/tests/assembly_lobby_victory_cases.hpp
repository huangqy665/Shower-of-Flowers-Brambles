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
#include "gui_asset_catalog.hpp"
#include "gui_command_router.hpp"
#include "gui_query_publisher.hpp"
#include "gui_text_publisher.hpp"
#include "localisation_csv.hpp"
#include "standalone_session.hpp"

namespace dillen::tests::assembly_lobby_victory {

namespace gui = presentation::gui;
using Value = kernel::MechanismValue;

inline void Require(bool passed, const std::string& message)
{
    if (!passed) throw std::runtime_error(message);
}

inline bool Check(host::StandaloneSession& session, const std::map<std::string, kernel::EntityId>& countries,
    const presentation::GuiAssetCatalog& guiAssets, const presentation::LocalisationCsvCatalog& localisation,
    const adapter::GuiCommandRouter& commands, const kernel::AlgorithmExecutionPolicy& policy,
    const kernel::AlgorithmExecutionPolicy& commandPolicy, const std::shared_ptr<const gui::GuiConditions>& preparedExpressions)
{
    try
    {
        const std::string window = "victory_conditions_window", binding = "dillen.assembly.session.lobby_victory";
        std::set<std::string> sources{"dillen.assembly.session.queries", "dillen.assembly.session.selection",
            "dillen.assembly.session.display", "dillen.assembly.session.subjects", binding + "_context", binding + "_text"};
        std::vector<presentation_contract::PresentationAsset> assets;
        std::string groupCondition, windowCondition;
        for (const auto& asset : session.PresentationAssets())
        {
            if (sources.count(asset.canonicalName) || asset.canonicalName == binding) assets.push_back(asset);
            if (asset.kind != "desktop_view") continue;
            for (const auto& node : asset.content)
            {
                if (node.key != "group" && node.key != "window") continue;
                std::string condition;
                for (const auto& field : node.children)
                    if (field.key == "when") condition = field.value;
                for (const auto& field : node.children)
                {
                    if (node.key == "group" && field.key == "asset" && field.value == binding) groupCondition = condition;
                    if (node.key == "window" && field.key == "name" && field.value == window) windowCondition = condition;
                }
            }
        }
        Require(!groupCondition.empty() && !windowCondition.empty(), "missing lobby victory group or window");
        adapter::GuiQueryPublisher queries;
        adapter::GuiTextPublisher text;
        std::string error;
        if (!queries.Bind(assets, session.Catalog(), error) || !text.Bind(assets, error)) throw std::runtime_error(error);
        const auto lookup = [&](std::string_view key) -> std::optional<std::string> {
            const auto* entry = localisation.Find(key);
            if (!entry || !entry->valid) return {};
            return presentation::ExpandLocalisationNewlines(entry->text);
        };
        const auto& original = session.Runtime();
        const auto revision = original.Query().Revision();
        auto copy = original.Query().ForkWorld(original.RngSnapshot(), original.Query().Tick());
        runtime::KernelRuntime engine(copy, session.Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const auto previewRevision = engine.Query().Revision();
        auto local = guiAssets.CreateDataStore();
        auto& data = *local.Registry();
        data.SetConditions(preparedExpressions);
        const std::string date = "1936.1.1", leader = "GER", other = "USA";
        data.Set("app.start_page", true);
        data.Set("app.menu", true);
        data.Set("start.date", date);
        data.Set("start.tag", other);
        data.Set("host.ready", true);
        data.Set("host.has_session", true);
        data.Set("host.busy", false);
        data.Set("host.preparing", false);
        data.Set("host.operation_pending", false);
        data.Set("host.begun", false);
        data.Set("host.preview", true);
        data.Set("host.preview_date", date);
        const auto publish = [&] {
            auto selected = sources;
            if (data.EvaluateCondition(groupCondition)) selected.insert(binding);
            queries.Publish(engine.Query(), session.Catalog(), {}, data, policy, {}, &session.StaticDefinitions(), &selected);
            for (const auto& [name, result] : queries.Results())
                if (!result && result.status != runtime::QueryEvaluationStatus::Empty)
                    throw std::runtime_error(name + ": " + result.message);
            text.Publish(data, lookup);
        };
        const auto& interpreter = guiAssets.Interpreter();
        const auto button = [&](const std::string& panel, const std::string& name) {
            for (const auto& widget : interpreter.ResolveWindowLayout(panel, data.MakeLayoutContext()))
                if (widget.definition && widget.definition->name == name) return widget;
            throw std::runtime_error("missing button: " + panel + "." + name);
        };
        const auto click = [&](const std::string& panel, const std::string& name) {
            const auto control = button(panel, name);
            Require(control.visible && control.enabled && !control.definition->actions.onClick.empty(), "disabled: " + name);
            gui::GuiActionContext event;
            event.phase = "click";
            event.action = control.definition->actions.onClick;
            event.windowName = panel;
            event.widgetName = name;
            return event;
        };
        const auto dispatch = [&](const gui::GuiActionContext& event, bool success = true) {
            const auto result = commands.Dispatch(event, queries.Subjects(), local, queries, &engine, commandPolicy);
            Require(result.handled && result.succeeded == success && !result.transaction && engine.Query().Revision() == previewRevision,
                "unexpected preview action " + event.action + ": " + result.message);
        };
        const auto press = [&](const std::string& name) {
            dispatch(click(name == "victoryconditions_button" ? "lobby" : window, name));
            publish();
        };
        const auto draft = [&]() -> const gui::GuiListModel& {
            const auto* rows = data.FindList("start.vc.draft");
            Require(rows && !rows->items.empty(), "missing draft");
            return *rows;
        };
        const auto choices = [&]() -> const Value::List& {
            const auto* result = queries.FindValue("start.vc.choices");
            Require(result != nullptr, "missing accepted choices");
            const auto& object = std::get<Value::Object>(result->data);
            Require(object.at("faction") == Value(data.ResolveText("start.vc.leader.faction")), "wrong choices faction");
            return std::get<Value::List>(object.at("keys").data);
        };
        publish();
        Require(data.ResolveBool("start.ready") && !button("lobby", "victoryconditions_button").enabled
            && data.ResolveText("start.vc.button_tip") == lookup("VC_BUTTON_DISABLED_INVALID").value_or("")
            && !data.EvaluateCondition(windowCondition), "non-leader may choose or has the wrong tooltip");
        data.Set("start.tag", leader);
        publish();
        Require(queries.Subjects().at("player").id == countries.at(leader).value && !queries.FindValue("start.vc.choices")
            && data.ResolveText("start.vc.button_tip").empty(), "leader preview or default state mismatch");
        const auto world = kernel::EntityId{queries.Subjects().at("world").id};
        const auto victory = kernel::StableComponentTypeId("dillen.world.victory");
        const auto slot = session.Catalog().ResolveComponentFieldSlot(victory, 1, "state");
        const auto ledger = [&]() -> const Value::Object& {
            const auto* state = slot ? engine.Query().Components().FindField(world, victory, *slot) : nullptr;
            Require(state != nullptr, "missing victory ledger");
            return std::get<Value::Object>(state->data);
        };
        const auto originalChoices = std::get<Value::Object>(ledger().at("chosen").data);
        const auto faction = data.ResolveText("start.vc.leader.faction");
        const auto& defaults = std::get<Value::Object>(originalChoices.at(faction).data);
        const auto number = std::get<std::int64_t>(ledger().at("number").data);
        std::map<std::int64_t, std::string> aims;
        for (const auto& definition : session.StaticDefinitions().All())
            if (definition.type == kernel::StableStaticDefinitionTypeId("dillen.faction.aim")
                && definition.fields.at("faction") == Value(faction))
                Require(aims.emplace(std::get<std::int64_t>(definition.fields.at("source_order").data),
                    std::get<std::string>(definition.fields.at("source_key").data)).second, "duplicate source order");
        const auto play = click("lobby", "play_button");
        press("victoryconditions_button");
        Require(data.EvaluateCondition(windowCondition) && !button("lobby", "play_button").enabled
            && draft().size() == aims.size() && aims.size() > defaults.size() && defaults.size() == static_cast<std::size_t>(number)
            && !data.ResolveText("start.vc.header").empty() && data.ResolveText("start.vc.accept_tip").empty(),
            "default victory window mismatch");
        dispatch(play, false);
        std::size_t index = 0;
        for (const auto& [order, key] : aims)
        {
            const auto& row = draft().items.at(index++);
            Require(std::get<std::string>(row.fields.at("key")) == key && std::get<std::int64_t>(row.fields.at("position")) == order
                && std::get<bool>(row.fields.at("checked")) == (defaults.count(key) != 0)
                && gui::GuiDataValueToText(row.fields.at("check_frame")) == (defaults.count(key) ? "2" : "1")
                && gui::GuiDataValueToText(row.fields.at("caption")) == lookup(key).value_or("")
                && !gui::GuiDataValueToText(row.fields.at("trigger_tip")).empty(), "invalid lobby row: " + key);
        }
        auto layout = data.MakeLayoutContext();
        layout.hasRootClientRect = true;
        layout.rootClientRect = {0, 0, 1280, 800};
        const auto rows = interpreter.InstantiateListWidgets(window, "conditions_list", draft().size(), 100000, layout);
        const auto last = std::find_if(rows.begin(), rows.end(), [&](const auto& widget) {
            return widget.definition && widget.definition->name == "active" && widget.listItemId == draft().items.back().id;
        });
        Require(last != rows.end() && last->listSlot && last->visible && last->enabled, "last option unreachable after scroll");
        gui::GuiActionContext toggle;
        toggle.phase = "click";
        toggle.action = last->definition->actions.onClick;
        toggle.windowName = window;
        toggle.widgetName = last->definition->name;
        toggle.listName = last->listName;
        toggle.listDataBinding = last->listSlot->dataSource;
        toggle.listDataSource = data.ResolveDataPath(toggle.listDataBinding);
        toggle.listItemId = last->listItemId;
        toggle.hasListItemId = true;
        const auto tick = [&](std::uint64_t id) {
            auto event = toggle;
            event.listItemId = id;
            dispatch(event);
        };
        const auto tickAll = [&](bool checked) {
            const auto snapshot = draft().items;
            for (const auto& row : snapshot)
                if (std::get<bool>(row.fields.at("checked")) != checked) tick(row.id);
            publish();
        };
        dispatch(toggle);
        publish();
        Require(data.ResolveText("start.vc.edits") == "1", "last row did not change");
        press("cancel_button");
        press("victoryconditions_button");
        dispatch(toggle, false);
        Require(data.ResolveText("start.vc.edits") == "0", "cancel retained draft or stale click");
        press("accept_button");
        Require(!queries.FindValue("start.vc.choices") && !data.ResolveBool("start.vc.accepted"), "default became custom");
        press("victoryconditions_button");
        tickAll(false);
        Require(data.ResolveText("start.vc.info") == "§R0§W / " + std::to_string(number)
            && !data.ResolveText("start.vc.accept_tip").empty(), "empty selection count or tooltip");
        press("accept_button");
        Require(choices().empty(), "empty accepted list lost or fitted in preview");
        press("victoryconditions_button");
        Require(data.ResolveText("start.vc.count") == "0", "reopen lost the accepted empty list");
        tickAll(true);
        press("accept_button");
        Require(choices().size() == aims.size(), "all goals were not accepted");
        press("victoryconditions_button");
        tick(draft().items.front().id);
        publish();
        press("cancel_button");
        Require(choices().size() == aims.size(), "cancel overwrote accepted choices");
        data.Set("start.tag", other);
        publish();
        data.Set("start.tag", leader);
        publish();
        Require(!queries.FindValue("start.vc.choices") && !data.ResolveBool("start.vc.accepted"), "country switch leaked choices");
        press("victoryconditions_button");
        tick(draft().items.back().id);
        publish();
        press("accept_button");
        data.Set("start.date", std::string{"1944.6.22"});
        publish();
        Require(!queries.FindValue("start.vc.choices") && !data.ResolveBool("start.ready"), "bookmark mismatch reused choices");
        queries.ClearPublication(data);
        data.Set("start.date", date);
        publish();
        Require(!data.ResolveBool("start.vc.accepted") && !queries.FindValue("start.vc.choices")
            && !data.ResolveBool("start.vc.open"), "replacement world retained a selection");
        press("victoryconditions_button");
        auto expected = originalChoices;
        auto& picked = std::get<Value::Object>(expected.at(faction).data);
        bool removed = false, added = false;
        const auto snapshot = draft().items;
        for (const auto& row : snapshot)
        {
            const auto& key = std::get<std::string>(row.fields.at("key"));
            if (defaults.count(key) && !removed) removed = picked.erase(key) == 1;
            else if (!defaults.count(key) && !added) added = picked.emplace(key, Value(true)).second;
            else continue;
            tick(row.id);
        }
        publish();
        Require(added && removed && data.ResolveBool("start.vc.exact.available"), "custom exact count not restored");
        press("accept_button");
        Require(choices().size() == picked.size(), "accepted count mismatch");
        for (const auto& key : choices()) Require(picked.count(std::get<std::string>(key.data)), "wrong accepted source key");
        unsigned refreshes = 0;
        bool preloaded = false;
        const auto hostStep = [&](const std::string& operation, const gui::GuiActionContext& action, std::string&) {
            if (operation == "begin")
            {
                Require(data.ResolveBool("host.preview") && engine.Query().Revision() == previewRevision, "preview committed early");
                data.Set("host.begun", true);
                data.Set("host.preview", false);
                data.Set("host.preview_date", std::string{});
                data.Set(action.parameters.at("success_target"), action.parameters.at("success_value"));
                return true;
            }
            if (operation == "preload")
            {
                Require(refreshes == 4 && !preloaded && data.ResolveBool("app.world") && queries.FindValue("session.player")
                    && !data.ResolveBool("app.start_page") && !queries.FindValue("start.vc.choices")
                    && ledger().at("chosen") == Value(expected), "preload before player selection was committed");
                preloaded = true;
                return true;
            }
            if (operation != "refresh" || !data.ResolveBool("host.begun")) return false;
            publish();
            ++refreshes;
            if (refreshes == 1)
                Require(choices().size() == picked.size() && !queries.FindValue("session.player")
                    && engine.Query().Revision() == previewRevision, "begin lost choices or initialized the player early");
            if (refreshes == 2)
                Require(!queries.FindValue("session.player") && !queries.FindValue("start.vc.choices")
                    && ledger().at("chosen") == Value(expected), "victory selection not committed before player setup");
            return true;
        };
        const auto result = commands.Dispatch(play, queries.Subjects(), local, queries, &engine, commandPolicy, hostStep);
        Require(result.handled && result.succeeded && preloaded && refreshes == 5 && queries.FindValue("session.player")
            && queries.Subjects().at("player").id == countries.at(leader).value && ledger().at("chosen") == Value(expected)
            && !data.ResolveBool("start.vc.accepted") && !data.ResolveBool("app.start_page")
            && original.Query().Revision() == revision, "start sequence or isolation: " + result.message);
        std::cout << "ASSEMBLY_LOBBY_VICTORY leader=" << leader << " selected=" << picked.size()
            << " bookmark_reset=ok country_reset=ok begin=ok preload_dispatched=ok" << std::endl;
        return true;
    }
    catch (const std::exception& failure)
    {
        std::cerr << "assembly lobby victory: " << failure.what() << '\n';
        return false;
    }
}

}
