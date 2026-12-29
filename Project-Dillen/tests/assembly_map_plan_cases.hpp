#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>
#include "dds_image.hpp"
#include "declared_session.hpp"
#include "gui_action_bridge.hpp"
#include "gui_asset_catalog.hpp"
#include "gui_command_router.hpp"
#include "gui_list_publisher.hpp"
#include "gui_query_publisher.hpp"
#include "gui_runtime.hpp"
#include "gui_text_publisher.hpp"
#include "localisation_csv.hpp"
#include "native_source_layout.hpp"
#include "standalone_session.hpp"
#include "../lib/desktop/desktop_gui_layout.hpp"

namespace dillen::tests::assembly_map_plan {

namespace gui = presentation::gui;
namespace desktopLayout = dillen::desktop::detail;
using Value = kernel::MechanismValue;

inline void Require(bool passed, const std::string& message)
{
    if (!passed) throw std::runtime_error(message);
}

struct StrategicTally
{
    bool held = true;
    bool triggered = true;
    std::size_t met = 0;
    std::size_t counted = 0;
};

template<class Query>
StrategicTally CheckStrategicParts(const std::string& key, const syntax::Node* trigger,
    const kernel::CompiledContextProgram& compiled, bool visible, const Query& query, std::vector<std::string>& icons)
{
    const auto& metadata = std::get<Value::Object>(compiled.metadata.data);
    Require(metadata.count("trigger_parts"), "missing strategic predicate projection: " + key);
    const auto& parts = std::get<Value::List>(metadata.at("trigger_parts").data);
    std::size_t cursor = 0;
    std::set<kernel::ContextPredicateId> probes;
    const auto count = [&](const auto& self, const syntax::Node& block, std::string_view group,
                           std::size_t parent, std::size_t nesting, std::size_t depth, bool inverted) -> StrategicTally {
        Require(block.kind == syntax::NodeKind::Block && nesting <= 64, "invalid strategic trigger block: " + key);
        StrategicTally result;
        bool anyHeld = false, anyTriggered = false;
        for (const auto& entry : block.entries)
        {
            Require(entry.key && entry.value && cursor < parts.size(), "incomplete strategic projection: " + key);
            const auto& part = std::get<Value::Object>(parts.at(cursor++).data);
            const auto index = cursor;
            const std::string original(entry.key->text);
            auto name = original;
            std::transform(name.begin(), name.end(), name.begin(),
                [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
            const auto& input = *entry.value;
            const bool atom = input.kind == syntax::NodeKind::Scalar;
            const bool logical = !atom && (name == "and" || name == "or" || name == "not");
            const bool inherited = name == "any_owned_province" || name == "any_neighbor_province"
                || name == "any_neighbor_country" || name == "any_core" || name == "enemy";
            const auto value = !atom ? std::string{} : input.scalar.kind == syntax::TokenKind::QuotedString
                ? syntax::DecodeQuotedString(input.scalar.text) : std::string(input.scalar.text);
            const auto& kind = std::get<std::string>(part.at("kind").data);
            const bool named = !atom && !logical && (name == "controller" || name.size() == 3
                || name.find_first_not_of("0123456789") == std::string::npos);
            const auto expectedKind = atom ? "atom" : name == "and" ? "all" : name == "or" ? "any"
                : name == "not" ? "not" : inherited || !named ? "inherited" : "scope";
            Require(part.at("parent") == Value(static_cast<std::int64_t>(parent)) && part.at("key") == Value(original)
                && part.at("value") == Value(value) && kind == expectedKind, "wrong strategic part: " + key + "." + original);
            Require(part.count("predicate") == (logical ? 0u : 1u), "wrong strategic probe shape: " + key);
            bool matches = false;
            if (!logical)
            {
                const auto& probe = std::get<std::string>(part.at("predicate").data);
                const auto id = kernel::StableContextPredicateId(compiled.id, probe);
                Require(probe == "trigger_parts." + std::to_string(index) && compiled.predicates.count(id)
                    && probes.insert(id).second, "unbound or repeated strategic probe: " + key);
                if (visible) matches = query(probe);
            }
            const bool hidden = name == "not" || (!depth && (name == "and" || name == "enemy"));
            const auto line = icons.size();
            if (visible && !hidden) icons.emplace_back();
            StrategicTally child{matches, matches, matches ? 1u : 0u, 1};
            if (!atom)
            {
                child = self(self, input, name, index, nesting + 1, hidden ? depth : depth + 1, inverted != (name == "not"));
                if (kind == "scope")
                {
                    child.held = matches && child.held;
                    child.triggered = matches && child.triggered;
                }
                else if (kind == "inherited") child.held = child.triggered = matches;
            }
            if (visible && !hidden)
                icons[line] = std::string(depth * 3, ' ') + (child.held != inverted ? "(\xc2\xa7G*\xc2\xa7W)" : "(\xc2\xa7R*\xc2\xa7W)");
            anyHeld = anyHeld || child.held;
            anyTriggered = anyTriggered || child.triggered;
            result.held = result.held && child.held;
            result.triggered = result.triggered && child.triggered;
            result.met += child.met;
            result.counted += child.counted;
        }
        if (group == "or") return {anyHeld, anyTriggered, anyHeld ? 1u : 0u, 1};
        if (group == "not") return {!anyHeld, !result.triggered, result.counted - result.met, result.counted};
        return result;
    };
    const auto tally = trigger ? count(count, *trigger, "trigger", 0, 0, 0, false) : StrategicTally{};
    Require(cursor == parts.size() && compiled.predicates.size() == probes.size() + 2,
        "extra strategic nodes or duplicated group predicates: " + key);
    return tally;
}

using Aim = std::pair<std::string, std::string>;
using VictoryOrder = std::map<std::string, std::map<std::int64_t, std::string>>;

inline const Value::Object& ObjectAt(const Value::Object& parent, const std::string& field)
{
    static const Value::Object empty;
    return parent.count(field) ? std::get<Value::Object>(parent.at(field).data) : empty;
}

inline bool Recorded(const Value::Object& records, const std::string& key)
{
    return records.count(key) && records.at(key) == Value(true);
}

inline gui::GuiActionContext ClickVictoryAlert(const presentation::GuiAssetCatalog& guiAssets, gui::GuiLayoutContext layout)
{
    desktopLayout::WindowState menubar;
    Require(menubar.runtime.Bind(guiAssets.Interpreter(), "menubar"), "unbound menubar");
    desktopLayout::WindowFrame frame;
    frame.state = &menubar;
    const desktopLayout::Viewport viewport(1600, 900, layout);
    frame.LayoutWindow(layout, viewport);
    const auto found = std::find_if(frame.pixels.begin(), frame.pixels.end(), [](const auto& widget) {
        return widget.definition->name == "alerticon";
    });
    Require(found != frame.pixels.end() && found->visible && found->enabled && found->sourcedFrame == 15
        && found->definition->spriteName == "GFX_alerticons" && found->definition->tooltipSource == "map.vc.alert_tip",
        "missing native victory alert or wrong strip frame");
    const auto hit = desktopLayout::Bounds(*found);
    const int mouseX = hit.x + hit.width / 2, mouseY = hit.y + hit.height / 2;
    Require(desktopLayout::Area(hit) && desktopLayout::FrontControl(frame, mouseX, mouseY) == &*found
        && frame.TooltipAt(mouseX, mouseY) == &*found,
        "victory alert not reachable at " + std::to_string(mouseX) + "," + std::to_string(mouseY));
    gui::GuiEventRouter router;
    router.ProcessPress(frame.pixels, frame.input, mouseX, mouseY);
    const auto released = router.ProcessRelease(frame.pixels, frame.input, mouseX, mouseY);
    gui::GuiLuaActionBridge bridge;
    gui::GuiActionContext click;
    bridge.SetFallbackInvoker([&](const auto& event) {
        if (event.phase != "click") return false;
        click = event;
        return true;
    });
    Require(bridge.DispatchEvents("menubar", released, mouseX, mouseY) == 1 && click.action == "map.vc.alert_open",
        "victory alert did not route its native click");
    return click;
}

inline bool Check(host::StandaloneSession& session, const std::map<std::string, kernel::EntityId>& countries,
    const presentation::GuiAssetCatalog& guiAssets, const presentation::LocalisationCsvCatalog& localisation,
    const adapter::GuiCommandRouter& commands, const kernel::AlgorithmExecutionPolicy& policy,
    const kernel::AlgorithmExecutionPolicy& commandPolicy, const std::shared_ptr<const gui::GuiConditions>& preparedExpressions)
{
    std::string stage = "bind";
    try
    {
        const std::string plans = "dillen.assembly.map.plans", victory = "dillen.assembly.map.victory";
        const std::string alert = "dillen.assembly.map.victory_alert";
        const std::string search = "dillen.assembly.map.goto", effects = "dillen.assembly.map.effects";
        const std::string labelsAsset = "dillen.presentation.map_labels.province_values";
        const std::set<std::string> grouped{plans, victory, alert, search, effects, labelsAsset};
        const std::set<std::string> requiredWindows{"menubar", "battleplans_window", "vc_window", "goto_box", "modifier_window"};
        const std::set<std::string> sources{"dillen.assembly.session.queries", "dillen.assembly.session.selection",
            "dillen.assembly.session.clock"};
        std::vector<presentation_contract::PresentationAsset> assets;
        std::map<std::string, std::string> groups, windows;
        std::string zoomSource, focusSource;
        for (const auto& asset : session.PresentationAssets())
        {
            const auto& name = asset.canonicalName;
            if (asset.kind == "desktop_map" && name == "dillen.assembly.map.desktop")
            {
                zoomSource = asset.properties.at("zoom_source");
                focusSource = asset.properties.at("focus_source");
            }
            if (sources.count(name) || name == "dillen.assembly.session.subjects" || grouped.count(name)
                || name == "dillen.assembly.map.goto_index" || name == "dillen.assembly.map.text"
                || name == "dillen.assembly.map.plans_text" || name == "dillen.assembly.map.plans_invalidation")
                assets.push_back(asset);
            if (asset.kind != "desktop_view") continue;
            for (const auto& node : asset.content)
            {
                if (node.key != "group" && node.key != "window") continue;
                std::string condition;
                for (const auto& field : node.children)
                    if (field.key == "when") condition = field.value;
                for (const auto& field : node.children)
                {
                    if (node.key == "group" && field.key == "asset" && grouped.count(field.value))
                        Require(!condition.empty() && groups.emplace(field.value, condition).second, "invalid group: " + field.value);
                    if (node.key == "window" && field.key == "name" && requiredWindows.count(field.value))
                        Require(windows.emplace(field.value, condition).second, "duplicate window: " + field.value);
                }
            }
        }
        Require(zoomSource == "map.zoom_steps" && focusSource == "map.focus_source_id", "missing desktop zoom or focus binding");
        for (const auto& name : grouped) Require(groups.count(name), "missing desktop map group: " + name);
        for (const auto& name : requiredWindows) Require(windows.count(name), "missing desktop window: " + name);
        adapter::GuiQueryPublisher queries;
        adapter::GuiTextPublisher text;
        adapter::GuiListPublisher lists;
        std::string message;
        if (!queries.Bind(assets, session.Catalog(), message) || !text.Bind(assets, message) || !lists.Bind(assets, message))
            throw std::runtime_error(message);
        const auto lookup = [&](std::string_view key) -> std::optional<std::string> {
            const auto* entry = localisation.Find(key);
            if (!entry || !entry->valid) return {};
            return presentation::ExpandLocalisationNewlines(entry->text);
        };
        const auto& authority = session.Runtime();
        const auto initialRevision = authority.Query().Revision();
        auto copy = authority.Query().ForkWorld(authority.RngSnapshot(), authority.Query().Tick());
        runtime::KernelRuntime engine(copy, session.Catalog(), runtime::WorldEventRetention::DispatchOnly);
        stage = "opening faction";
        const auto lifecycle = kernel::StableComponentTypeId("dillen.country.lifecycle");
        const auto active = session.Catalog().ResolveComponentFieldSlot(lifecycle, 1, "active");
        const auto identity = kernel::StableComponentTypeId("dillen.faction.identity");
        const auto identifier = session.Catalog().ResolveComponentFieldSlot(identity, 1, "identifier");
        Require(active && identifier, "missing faction or lifecycle field");
        std::string tag, faction;
        kernel::MechanismReference factionReference{};
        for (const auto& [candidate, country] : countries)
        {
            const auto* enabled = engine.Query().Components().FindField(country, lifecycle, *active);
            if (!enabled || *enabled != Value(true)) continue;
            const auto& links = engine.Query().Relations().Outgoing(kernel::StableRelationTypeId("dillen.country.in_faction"), country);
            if (links.empty()) continue;
            const auto* link = engine.Query().Relations().Find(links.front());
            const auto* key = link ? engine.Query().Components().FindField(link->target, identity, *identifier) : nullptr;
            Require(links.size() == 1 && key, "invalid faction membership: " + candidate);
            tag = candidate;
            faction = std::get<std::string>(key->data);
            const auto* record = engine.Query().Entities().Find(link->target);
            Require(record != nullptr, "missing faction entity: " + tag);
            factionReference = {kernel::MechanismReferenceKind::Entity, record->type.value, link->target.value};
            break;
        }
        Require(!tag.empty() && !faction.empty(), "no active faction member");
        VictoryOrder ordered;
        std::set<Aim> expected, defaults;
        std::map<Aim, std::int64_t> years;
        for (const auto& definition : session.StaticDefinitions().All())
        {
            if (definition.type != kernel::StableStaticDefinitionTypeId("dillen.faction.aim")) continue;
            const auto& fields = definition.fields;
            const Aim aim{std::get<std::string>(fields.at("faction").data), std::get<std::string>(fields.at("source_key").data)};
            Require(expected.insert(aim).second, "duplicate victory condition");
            if (fields.count("victory_rules"))
            {
                const auto& rules = std::get<Value::Object>(fields.at("victory_rules").data);
                if (rules.count("year")) years.emplace(aim, std::get<std::int64_t>(rules.at("year").data));
            }
            Require(ordered[aim.first].emplace(std::get<std::int64_t>(fields.at("source_order").data),
                aim.second).second, "duplicate victory source order");
            if (fields.at("primary") == Value(true)) defaults.insert(aim);
        }
        Require(ordered.count(faction) && !defaults.empty() && !years.empty(), "missing faction goals or victory year conditions");

        auto local = guiAssets.CreateDataStore();
        auto& data = *local.Registry();
        data.SetConditions(preparedExpressions);
        data.Set("app.world", true);
        data.Set("app.menu", false);
        data.Set("desktop.status", std::string{});
        data.Set("start.date", std::string{"1936.1.1"});
        data.Set("start.tag", tag);
        const auto& interpreter = guiAssets.Interpreter();
        const auto publish = [&] {
            auto selected = sources;
            for (const auto& [asset, condition] : groups)
                if (data.EvaluateCondition(condition)) selected.insert(asset);
            Require(selected.count(plans) && selected.count(alert)
                && (selected.count(victory) != 0) == data.ResolveBool("map.vc.open"),
                "incorrect desktop activation");
            Require((selected.count(effects) != 0) == data.ResolveBool("map.effects.open")
                && !(selected.count(victory) && selected.count(effects)), "strategic effects and victory activation mismatch");
            Require(!data.ResolveBool("map.goto.open") || selected.count(labelsAsset), "goto needs province labels");
            queries.Publish(engine.Query(), session.Catalog(), {}, data, policy, {}, &session.StaticDefinitions(), &selected);
            const auto checkRoot = [&](const std::string& name) {
                const auto found = queries.Results().find(name);
                Require(found != queries.Results().end(), "root query not published: " + name);
                const auto& result = found->second;
                if (!result || !queries.FindValue(name))
                    throw std::runtime_error(name + " status=" + std::to_string(static_cast<int>(result.status))
                        + " year=" + data.ResolveText("session.date.year") + ": " + result.message);
            };
            checkRoot("map.vc.alert");
            if (selected.count(victory)) checkRoot("map.vc.state");
            if (selected.count(effects)) checkRoot("map.effects.state");
            if (selected.count(search)) checkRoot("map.goto.state");
            checkRoot("map.bp.state");
            for (const auto& [name, result] : queries.Results())
                if (!result && result.status != runtime::QueryEvaluationStatus::Empty)
                    throw std::runtime_error(name + ": " + result.message);
            Require(queries.Subjects().at("player").id == countries.at(tag).value, "wrong player subject");
            Require(queries.FindValue("map.bp.state") && (queries.FindValue("map.vc.state") != nullptr) == data.ResolveBool("map.vc.open"),
                "unexpected Lua publication");
            text.Publish(data, lookup);
            if (!lists.Publish(data, message)) throw std::runtime_error("goto list: " + message);
        };
        const auto state = [&](const std::string& query) -> const Value::Object& {
            const auto* value = queries.FindValue(query);
            Require(value != nullptr, "missing Lua result: " + query);
            return std::get<Value::Object>(value->data);
        };
        const auto button = [&](const std::string& window, const std::string& name) {
            for (const auto& widget : interpreter.ResolveWindowLayout(window, data.MakeLayoutContext()))
                if (widget.definition && widget.definition->name == name) return widget;
            throw std::runtime_error("missing widget: " + window + "." + name);
        };
        const auto execute = [&](const gui::GuiActionContext& event) {
            stage = event.windowName + "." + event.widgetName;
            Require(windows.at(event.windowName).empty() || data.EvaluateCondition(windows.at(event.windowName)),
                "inactive desktop window");
            const auto revision = engine.Query().Revision();
            const auto result = commands.Dispatch(event, queries.Subjects(), local, queries, &engine, commandPolicy);
            Require(result.handled && result.succeeded && !result.transaction && engine.Query().Revision() == revision,
                event.action + ": expected local action: " + result.message);
            publish();
        };
        const auto dispatch = [&](const std::string& window, const gui::GuiResolvedWidget& widget,
                                  const gui::GuiKeyboardResult* submission = nullptr) {
            const auto& name = widget.definition->name;
            stage = window + "." + name;
            gui::GuiActionContext event;
            event.windowName = window;
            event.widgetName = name;
            event.action = widget.definition->actions.onClick;
            event.phase = "click";
            if (submission)
            {
                Require(submission->consumed && submission->submitted && submission->actions.empty()
                    && submission->text == data.ResolveText(widget.definition->textSource), "edit did not submit current text");
                event.parameters["target"] = widget.definition->textSource;
                event.parameters["text"] = submission->text;
            }
            Require(widget.visible && widget.enabled && !event.action.empty(), "inaccessible button");
            execute(event);
        };
        const auto press = [&](const std::string& window, const std::string& name) {
            dispatch(window, button(window, name));
        };
        const auto caption = [](const auto& labels, const std::string& name, std::uint64_t rowId = 0) {
            for (const auto& label : labels)
                if (label.definition && label.definition->name == name && (!rowId || label.listItemId == rowId)) return label.text;
            return std::string{};
        };
        const std::string manager = "battleplans_window";
        stage = "initial publication";
        publish();
        Require(state("map.bp.state").at("drawing") == Value(true) && !data.ResolveBool("map.bp.open")
            && !data.ResolveBool("map.vc.open") && std::get<Value::List>(state("map.bp.state").at("rows").data).empty(),
            "unexpected initial plan book");
        const auto requireInteger = [&](const std::string& source, std::int64_t wanted) {
            const auto* raw = data.Find(source);
            const auto* actual = raw ? std::get_if<std::int64_t>(raw) : nullptr;
            Require(actual && *actual == wanted, source + " expected integer " + std::to_string(wanted)
                + ", got " + data.ResolveText(source));
        };
        Require(!data.ResolveBool("map.goto.open") && !data.ResolveBool("map.effects.open")
            && !queries.FindValue("map.goto.state") && !queries.FindValue("map.effects.state"), "unexpected initial map commands");
        requireInteger(zoomSource, 0);
        const auto checkTip = [&](const std::string& widgetName, const std::string& key) {
            const auto tooltip = lookup(key);
            const auto widget = button("menubar", widgetName);
            Require(tooltip && !tooltip->empty() && data.ResolveText(widget.definition->tooltipSource) == *tooltip,
                "wrong menubar tooltip: " + widgetName);
        };
        checkTip("map_zoom_in", "ZOOM_IN");
        checkTip("map_zoom_out", "ZOOM_OUT");
        checkTip("menubar_modifiers_button", "STRATEGIC_EFFECT_BUTTON_TOOLTIP");
        const auto selection = data.ResolveText("province.selected_source_id");
        const auto initialFocus = data.ResolveText(focusSource);
        std::int64_t netSteps = 0;
        for (const int change : {1, 1, -1, -1, -1, -1, 1, 1})
        {
            press("menubar", change > 0 ? "map_zoom_in" : "map_zoom_out");
            netSteps += change;
            requireInteger(zoomSource, netSteps);
            Require(data.ResolveText(focusSource) == initialFocus && data.ResolveText("province.selected_source_id") == selection,
                "zoom changed focus or selection");
        }
        const auto openGoto = [&] {
            press("menubar", "button_goto");
            Require(data.ResolveBool("map.goto.open") && data.ResolveBool("map.goto.index.available"),
                "opening goto did not publish the province index");
        };
        openGoto();
        const auto* indexRows = data.FindList("map.goto.index");
        Require(data.ResolveBool("map.goto.open") && indexRows && !indexRows->empty(), "missing localised province index");
        stage = "goto province index";
        using Province = std::pair<std::int64_t, std::string>;
        std::string prefix;
        std::vector<Province> destinations;
        {
            const auto& components = engine.Query().Components();
            const auto geography = kernel::StableComponentTypeId("dillen.map.geography");
            const auto sourceSlot = session.Catalog().ResolveComponentFieldSlot(geography, 1, "source_id");
            const auto registry = kernel::StableComponentTypeId("dillen.world.province_effects");
            const auto namesSlot = session.Catalog().ResolveComponentFieldSlot(registry, 1, "names");
            Require(sourceSlot && namesSlot && indexRows->size() == components.FindOwners(geography).size(),
                "incomplete map geography projection");
            const auto* names = components.FindField(kernel::EntityId{queries.Subjects().at("world").id}, registry, *namesSlot);
            Require(names != nullptr, "missing province name registry");
            std::map<std::uint64_t, std::string> overrides;
            for (const auto& rename : std::get<Value::List>(names->data))
            {
                const auto& fields = std::get<Value::Object>(rename.data);
                const auto& title = std::get<std::string>(fields.at("name").data);
                if (!title.empty()) overrides.emplace(std::get<kernel::MechanismReference>(fields.at("province").data).value, title);
            }
            std::map<std::string, std::vector<Province>> candidates;
            std::int64_t previousId = 0;
            for (const auto& item : indexRows->items)
            {
                const auto* source = components.FindField(kernel::EntityId{item.id}, geography, *sourceSlot);
                const auto* projected = item.Find("value");
                Require(source && projected && std::holds_alternative<std::int64_t>(*projected)
                    && *source == Value(std::get<std::int64_t>(*projected)), "province index lost entity/source identity");
                const auto id = std::get<std::int64_t>(source->data);
                if (id <= 0) continue;
                Require(id > previousId, "province index not in ascending source order");
                previousId = id;
                const auto translated = lookup("PROV" + std::to_string(id));
                const auto* label = item.Find("label");
                if (!translated || translated->empty()) continue;
                Require(label && gui::GuiDataValueToText(*label) == *translated, "wrong localised province: " + std::to_string(id));
                const auto& title = overrides.count(item.id) ? overrides.at(item.id) : *translated;
                if (static_cast<unsigned char>(title.front()) < 128) continue;
                std::size_t length = 0;
                for (int glyph = 0; glyph < 2 && length < title.size(); ++glyph)
                {
                    ++length;
                    while (length < title.size() && (static_cast<unsigned char>(title[length]) & 0xc0) == 0x80) ++length;
                }
                candidates[title.substr(0, length)].emplace_back(id, title);
            }
            for (const auto& [part, matches] : candidates)
            {
                if (matches.size() != 2 || matches.front().first < 10 || matches.front().second == matches.back().second
                    || matches.front().second == part || matches.back().second == part) continue;
                prefix = part;
                destinations = matches;
                break;
            }
        }
        Require(!destinations.empty(), "no two localised provinces with a shared non-exact prefix");
        const auto provinceId = destinations.front().first;
        const auto& provinceName = destinations.front().second;
        const auto editProvince = [&](const std::string& value, bool submit = false) {
            stage = submit ? "goto_box.goto_edit: Enter" : "goto_box.goto_edit: " + value;
            const auto controls = interpreter.ResolveWindowLayout("goto_box", data.MakeLayoutContext());
            gui::GuiEventRouter router;
            gui::GuiRuntimeInputState input;
            for (const auto& edit : controls)
            {
                if (!edit.definition || edit.definition->name != "goto_edit") continue;
                const auto& source = edit.definition->textSource;
                Require(source == "map.goto.typed" && router.SetFocus(controls, input, &edit)
                    && router.WantsTextInput(input), "goto edit not bound or focusable");
                if (submit)
                {
                    const auto result = router.ProcessKey(controls, input, {gui::GuiKey::Enter});
                    Require(result.text == value, "Enter submitted different province input");
                    dispatch("goto_box", edit, &result);
                    return;
                }
                router.ProcessKey(controls, input, {gui::GuiKey::SelectAll});
                const auto result = router.ProcessTextInput(controls, input, value);
                Require(result.consumed && result.textChanged && result.text == value, "goto text input failed: " + result.error);
                data.Set(source, result.text);
                publish();
                Require(queries.FindValue("map.goto.state") != nullptr, "goto search group inactive after typing");
                return;
            }
            throw std::runtime_error("missing goto edit");
        };
        press("goto_box", "goto_edit");
        Require(data.ResolveBool("map.goto.open"), "clicking the edit field submitted the search");
        editProvince("1");
        Require(!button("goto_box", "goto").enabled && std::get<Value::List>(state("map.goto.state").at("rows").data).empty(),
            "one character enabled Go or listed matches");
        const auto numericInput = " +" + std::to_string(provinceId) + "x";
        editProvince(numericInput);
        const auto* numberRows = data.FindList("map.goto.rows");
        Require(button("goto_box", "goto").enabled && numberRows && !numberRows->empty()
            && numberRows->items.front().Find("source_id")
            && gui::GuiDataValueToText(*numberRows->items.front().Find("source_id")) == std::to_string(provinceId),
            "leading province number did not take priority");
        press("goto_box", "cancel");
        Require(!data.ResolveBool("map.goto.open") && !queries.FindValue("map.goto.state")
            && data.ResolveText(focusSource) == initialFocus, "cancelling goto moved the camera or kept search active");
        Require(data.ResolveText("map.goto.typed") == numericInput, "cancel cleared the province input");
        openGoto();
        Require(button("goto_box", "goto_edit").initialEditText == numericInput, "reopened edit lost the province input");
        if (!queries.FindValue("map.goto.state"))
        {
            Require(!button("goto_box", "goto").enabled, "Go enabled before the province index reached the query");
            press("goto_box", "goto_edit");
        }
        Require(button("goto_box", "goto").enabled && state("map.goto.state").at("target") == Value(provinceId),
            "reopened search did not restore the numeric target");
        press("goto_box", "goto");
        const auto checkJump = [&](std::int64_t destination) {
            Require(!data.ResolveBool("map.goto.open") && data.ResolveText("map.goto.typed").empty()
                && !queries.FindValue("map.goto.state") && data.ResolveText("province.selected_source_id") == selection,
                "goto left search open, retained text or changed province selection");
            requireInteger(focusSource, destination);
            requireInteger(zoomSource, 0);
            data.Set(focusSource, std::int64_t{0});
        };
        checkJump(provinceId);
        openGoto();
        editProvince(provinceName);
        const auto* named = data.FindList("map.goto.rows");
        Require(named && !named->empty() && button("goto_box", "goto").enabled
            && state("map.goto.state").at("target") == Value(provinceId)
            && named->items.front().Find("name") && gui::GuiDataValueToText(*named->items.front().Find("name")) == provinceName,
            "exact localised name did not project its province");
        press("goto_box", "goto");
        checkJump(provinceId);
        openGoto();
        editProvince(prefix);
        const auto* prefixRows = data.FindList("map.goto.rows");
        Require(prefixRows && prefixRows->size() == destinations.size() && !button("goto_box", "goto").enabled
            && state("map.goto.state").at("target") == Value(provinceId), "incomplete prefix results or incorrect Go state");
        stage = "goto_box.provinces";
        auto screenLayout = data.MakeLayoutContext();
        screenLayout.hasRootClientRect = true;
        screenLayout.rootClientRect = {0, 0, 1600, 900};
        screenLayout.localizeStaticText = true;
        screenLayout.localizationResolver = [&](std::string_view key) { return lookup(key).value_or(""); };
        screenLayout.textureSize = [&](std::string_view sprite, int& width, int& height) {
            const auto path = interpreter.ResolveTexture(std::string(sprite), "Dillen-Game/presentation");
            if (path.empty()) return false;
            const auto image = presentation::LoadDds(path.string());
            if (!image) return false;
            width = static_cast<int>(image.width);
            height = static_cast<int>(image.height);
            return true;
        };
        desktopLayout::WindowState gotoWindow;
        Require(gotoWindow.runtime.Bind(interpreter, "goto_box"), "unbound goto window");
        desktopLayout::WindowFrame gotoFrame;
        gotoFrame.state = &gotoWindow;
        gotoFrame.LayoutWindow(screenLayout, desktopLayout::Viewport(1600, 900, screenLayout));
        const auto gotoHeading = lookup("GOTO_LIST_BOX");
        Require(gotoHeading && caption(interpreter.BuildTextCommands("goto_box", screenLayout), "goto_text") == *gotoHeading,
            "goto title is not the native localised label");
        gui::GuiActionContext rowClick;
        for (std::size_t position = 0; position < destinations.size(); ++position)
        {
            const auto sourceId = destinations[position].first;
            const auto& title = destinations[position].second;
            const auto& row = prefixRows->items.at(position);
            const auto* source = row.Find("source_id");
            Require(row.id == static_cast<std::uint64_t>(sourceId * 2 + 1)
                && source && gui::GuiDataValueToText(*source) == std::to_string(sourceId), "wrong province row: " + title);
            const auto found = std::find_if(gotoFrame.pixels.begin(), gotoFrame.pixels.end(), [&](const auto& widget) {
                return widget.definition->name == "game" && widget.listName == "provinces" && widget.listItemId == row.id;
            });
            Require(found != gotoFrame.pixels.end() && found->listSlot && found->enabled
                && found->listIndex == static_cast<int>(position), "missing clickable province: " + title);
            const bool rendered = std::any_of(gotoFrame.captions.begin(), gotoFrame.captions.end(), [&](const auto& entry) {
                return entry.text.listName == "provinces" && entry.text.listItemId == row.id && entry.text.text == title;
            });
            const auto hit = desktopLayout::Intersect(found->rect, found->clipRect);
            const int mouseX = hit.x + hit.width / 2, mouseY = hit.y + hit.height / 2;
            const auto* front = desktopLayout::FrontControl(gotoFrame, mouseX, mouseY);
            Require(rendered && desktopLayout::Area(hit) && front == &*found,
                title + " caption=" + (rendered ? "present" : "missing") + " hit=" + (front ? front->definition->name : "none"));
            if (position == 0) continue;
            gui::GuiEventRouter router;
            router.ProcessPress(gotoFrame.pixels, gotoFrame.input, mouseX, mouseY);
            const auto released = router.ProcessRelease(gotoFrame.pixels, gotoFrame.input, mouseX, mouseY);
            gui::GuiLuaActionBridge bridge;
            bridge.SetFallbackInvoker([&](const auto& event) {
                if (event.phase != "click") return false;
                rowClick = event;
                return true;
            });
            Require(bridge.DispatchEvents("goto_box", released, mouseX, mouseY) == 1 && rowClick.action == "map.goto.choose"
                && rowClick.hasListItemId && rowClick.listItemId == row.id, "wrong province click identity");
            rowClick.listDataBinding = found->listSlot->dataSource;
            rowClick.listDataSource = data.ResolveDataPath(rowClick.listDataBinding);
            Require(rowClick.FindListItem(data) == &row, "province click did not resolve its stable row");
        }
        execute(rowClick);
        checkJump(destinations.back().first);
        openGoto();
        editProvince(prefix);
        editProvince(prefix, true);
        checkJump(provinceId);
        openGoto();
        const auto invalidInput = "-" + std::to_string(provinceId);
        editProvince(invalidInput);
        Require(!button("goto_box", "goto").enabled && state("map.goto.state").at("target") == Value(std::int64_t{0}),
            "negative source ID enabled a jump");
        editProvince(invalidInput, true);
        checkJump(0);
        press("menubar", "menubar_plans_toggle");
        Require(state("map.bp.state").at("drawing") == Value(false), "plans not hidden");
        press("menubar", "menubar_plans_open");
        Require(data.ResolveBool("map.bp.open") && state("map.bp.state").at("drawing") == Value(true)
            && !button("menubar", "menubar_plans_toggle").enabled, "manager did not override hidden plans");
        press(manager, "new_plan");
        const auto title = lookup("BP_NEW_PLAN");
        Require(title && !title->empty() && data.ResolveText("map.bp.draft") == *title
            && data.ResolveText("map.bp.edit") == "rename" && state("map.bp.state").at("title") == Value(*title),
            "new plan title not sourced from BP_NEW_PLAN");
        const auto selectedId = std::get<std::int64_t>(state("map.bp.state").at("selected").data);
        const auto* book = data.FindList("map.bp.book");
        Require(selectedId > 0 && book && book->items.size() == 1 && book->items.front().id == static_cast<std::uint64_t>(selectedId)
            && book->items.front().Find("owner") && gui::GuiDataValueToText(*book->items.front().Find("owner")) == tag,
            "new plan identity or owner mismatch");
        Require(local.SetFromText(button(manager, "save_editbox").definition->textSource, "007", "string"), "edit rejected");
        publish();
        press(manager, "save_confirm");
        Require(state("map.bp.state").at("selected") == Value(selectedId) && state("map.bp.state").at("title") == Value("007")
            && caption(interpreter.BuildListTextCommands(manager, "map.bp.rows", data.MakeLayoutContext()), "title") == "007",
            "plan rename changed identity or coerced title");
        press(manager, "close_button");
        Require(!data.ResolveBool("map.bp.open") && data.ResolveNumber("map.bp.state.visible_count") == 0,
            "manager close lost hidden state");
        press("menubar", "menubar_plans_toggle");
        Require(data.ResolveText("map.bp.legend") == "007", "visible plan legend missing");
        press("menubar", "menubar_plans_open");
        press(manager, "remove_plan");
        press(manager, "save_cancel");
        Require(state("map.bp.state").at("selected") == Value(selectedId), "cancel removed plan");
        press(manager, "remove_plan");
        press(manager, "save_confirm");
        Require(std::get<Value::List>(state("map.bp.state").at("rows").data).empty()
            && data.FindList("map.bp.book") && data.FindList("map.bp.book")->items.empty()
            && data.ResolveNumber("map.bp.state.visible_count") == 0, "confirmed removal failed");
        press(manager, "close_button");

        press("menubar", "menubar_goals_button");
        const auto& goals = state("map.vc.state");
        const auto& rows = std::get<Value::List>(goals.at("rows").data);
        const auto year = std::get<std::int64_t>(goals.at("year").data);
        const auto number = std::get<std::int64_t>(goals.at("number").data);
        const auto toWin = std::get<std::int64_t>(goals.at("to_win").data);
        const auto ledgerType = kernel::StableComponentTypeId("dillen.world.victory");
        const auto ledgerField = session.Catalog().ResolveComponentFieldSlot(ledgerType, 1, "state");
        const kernel::EntityId ledgerOwner{queries.Subjects().at("world").id};
        const auto* rawLedger = ledgerField ? engine.Query().Components().FindField(ledgerOwner, ledgerType, *ledgerField) : nullptr;
        Require(rawLedger && std::holds_alternative<Value::Object>(rawLedger->data), "missing world victory ledger");
        const auto& ledger = std::get<Value::Object>(rawLedger->data);
        const auto& choices = ObjectAt(ledger, "chosen");
        const auto& totals = ObjectAt(ledger, "totals");
        const auto selectedAim = [&](const Aim& aim) {
            const auto& preset = ObjectAt(choices, aim.first);
            return preset.empty() ? defaults.count(aim) != 0 : Recorded(preset, aim.second);
        };
        std::vector<std::string> selectedKeys;
        for (const auto& entry : ordered.at(faction))
            if (selectedAim({faction, entry.second})) selectedKeys.push_back(entry.second);
        Require(goals.at("faction") == Value(faction) && rows.size() == selectedKeys.size()
            && number == static_cast<std::int64_t>(selectedKeys.size()) && toWin > 0 && toWin <= number
            && (!ledger.count("number") || ledger.at("number") == Value(number))
            && (!ledger.count("to_win") || ledger.at("to_win") == Value(toWin)) && year == data.ResolveNumber("session.date.year"),
            "victory result differs from faction or calendar");
        std::map<std::string, std::int64_t> met;
        std::set<Aim> achieved;
        std::map<Aim, bool> liveResults;
        const auto& conditions = std::get<Value::List>(goals.at("conditions").data);
        for (const auto& value : conditions)
        {
            const auto& result = std::get<Value::Object>(value.data);
            const Aim aim{std::get<std::string>(result.at("faction").data), std::get<std::string>(result.at("key").data)};
            const bool chosen = std::get<bool>(result.at("chosen").data);
            const bool held = std::get<bool>(result.at("held").data);
            const bool live = std::get<bool>(result.at("live").data);
            liveResults.emplace(aim, live);
            Require(expected.erase(aim) == 1 && chosen == selectedAim(aim), "wrong victory selection: " + aim.second);
            Require(held == (chosen && Recorded(ObjectAt(ObjectAt(ledger, "held"), aim.first), aim.second)),
                "victory row bypassed daily ledger: " + aim.second);
            Require(!live || !years.count(aim) || year >= years.at(aim), "premature live condition: " + aim.second);
            if (chosen && held)
            {
                ++met[aim.first];
                achieved.insert(aim);
            }
        }
        Require(expected.empty(), "unread victory conditions");
        const auto* displayed = data.FindList("map.vc.rows");
        Require(displayed && displayed->items.size() == rows.size(), "incomplete victory list");
        std::size_t index = 0;
        for (const auto& key : selectedKeys)
        {
            const auto& row = std::get<Value::Object>(rows.at(index).data);
            const auto* tip = displayed->items.at(index++).Find("trigger_tip");
            const std::int64_t frame = achieved.count({faction, key}) ? 2 : 1;
            Require(row.at("key") == Value(key) && row.at("frame") == Value(frame)
                && tip && !gui::GuiDataValueToText(*tip).empty(), "wrong victory row or tooltip: " + key);
            const auto tooltip = gui::GuiDataValueToText(*tip);
            Require(tooltip.find("[+]") == std::string::npos && tooltip.find("[-]") == std::string::npos
                && (tooltip.find("(\xc2\xa7G*\xc2\xa7W)") != std::string::npos
                    || tooltip.find("(\xc2\xa7R*\xc2\xa7W)") != std::string::npos)
                && tooltip.find("$FACTION$") == std::string::npos, "non-native victory condition: " + key);
        }
        auto layout = data.MakeLayoutContext();
        layout.localizeStaticText = true;
        layout.localizationResolver = [&](std::string_view key) { return lookup(key).value_or(""); };
        const auto labels = interpreter.BuildTextCommands("vc_window", layout);
        for (const std::string bloc : {"axis", "allies", "comintern"})
        {
            const auto count = totals.count(bloc) ? std::get<std::int64_t>(totals.at(bloc).data) : 0;
            const auto progress = button("vc_window", "vc_" + bloc + "_progress");
            Require(met[bloc] == count && goals.at(bloc + "_met") == Value(count) && progress.visible && progress.progressValue
                && std::abs(*progress.progressValue - static_cast<double>(count * 100 / number) / 100.0) < 0.000001
                && caption(labels, "vc_" + bloc + "_progress_text") == std::to_string(count) + " / " + std::to_string(number),
                "wrong victory count or progress: " + bloc);
        }
        const auto heading = lookup("VC_VICTORY_CONDITIONS"), first = lookup(selectedKeys.front());
        Require(heading && !heading->empty() && first && !first->empty()
            && caption(labels, "vc_title") == *heading
            && caption(interpreter.BuildListTextCommands("vc_window", "vc_list", layout), "vc_name") == *first,
            "victory title or first goal not sourced from localisation");
        const auto evaluated = conditions.size();
        press("menubar", "menubar_modifiers_button");
        Require(data.ResolveBool("map.effects.open") && !data.ResolveBool("map.vc.open") && !queries.FindValue("map.vc.state"),
            "opening strategic effects did not close victory");
        const auto& strategic = state("map.effects.state");
        const auto& entries = std::get<Value::List>(strategic.at("rows").data);
        const auto* effectsList = data.FindList("map.effects.rows");
        const auto* order = session.Catalog().ContextIdentities("dillen.triggered");
        Require(order && strategic.at("tag") == Value(tag) && effectsList && effectsList->size() == entries.size(),
            "strategic effects publication differs from the active country");
        stage = "modifier_window.modifier_list";
        const auto effectWidgets = interpreter.InstantiateListWidgets("modifier_window", "modifier_list",
            effectsList->size(), 0, data.MakeLayoutContext());
        const auto effectNumber = [](const Value& value) {
            if (const auto* integer = std::get_if<std::int64_t>(&value.data)) return static_cast<double>(*integer);
            return std::get<double>(value.data);
        };
        std::map<std::string, std::int64_t> frames;
        std::map<std::string, std::map<std::string, double>> nonzero;
        for (const auto& definition : session.StaticDefinitions().All())
        {
            if (definition.type != kernel::StableStaticDefinitionTypeId("dillen.triggered_modifier.definition")) continue;
            const auto& fields = definition.fields;
            const auto icon = fields.find("icon");
            const auto key = std::get<std::string>(fields.at("source_key").data);
            frames.emplace(key, 1 + (icon == fields.end() ? 0 : std::get<std::int64_t>(icon->second.data)));
            for (const auto& [field, value] : fields)
                if (const auto* amount = std::get_if<double>(&value.data); amount && *amount != 0)
                    nonzero[key].emplace(field, *amount);
        }
        const auto& player = queries.Subjects().at("player");
        const auto& world = queries.Subjects().at("world");
        const kernel::MechanismReference recipient{kernel::MechanismReferenceKind::Entity, player.type, player.id};
        const kernel::MechanismReference worldRef{kernel::MechanismReferenceKind::Entity, world.type, world.id};
        std::map<std::string, const syntax::Node*> triggers;
        for (const auto& document : session.NativeSources())
        {
            if (!document) continue;
            for (const auto& interaction : document->interactions)
            {
                if (interaction.layout.identityNamespace != "dillen.triggered") continue;
                const syntax::Node* trigger = nullptr;
                for (const auto& field : interaction.fields)
                    if (field.predicate && field.entry->key && field.entry->key->text == "trigger")
                    {
                        Require(!trigger && field.entry->value, "invalid strategic source: " + interaction.identity);
                        trigger = field.entry->value.get();
                    }
                Require(triggers.emplace(interaction.identity, trigger).second, "duplicate strategic source: " + interaction.identity);
            }
        }
        const auto& details = std::get<Value::List>(strategic.at("details").data);
        std::size_t visible = 0, ordinal = 0, reports = 0, projectedValues = 0, checkedLines = 0, counted = 0;
        for (const auto& identityValue : std::get<Value::List>(order->data))
        {
            ++ordinal;
            const auto& key = std::get<std::string>(identityValue.data);
            const auto program = kernel::StableContextProgramId("dillen.triggered::" + key);
            const auto* compiled = session.Catalog().FindContextProgram(program);
            Require(compiled && frames.count(key), "missing strategic definition: " + key);
            runtime::SemanticEffectArguments arguments;
            arguments.subject = player;
            for (const auto& role : compiled->subject.roles)
            {
                const auto& name = role.schema.name;
                Require(name == "world" || name == "action_recipient" || name == "recipient_faction",
                    "unexpected strategic role: " + name);
                arguments.roles.emplace_back(std::vector<kernel::MechanismReference>{
                    name == "world" ? worldRef : name == "action_recipient" ? recipient : factionReference});
            }
            const auto holds = [&](const std::string& predicate) {
                const auto result = engine.QueryContextPredicate(program, kernel::StableContextPredicateId(program, predicate),
                    arguments, policy);
                using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
                Require(result.outcome == Outcome::Match || result.outcome == Outcome::NoMatch,
                    key + "." + predicate + ": " + result.message);
                return result.outcome == Outcome::Match;
            };
            Require(triggers.count(key), "missing strategic trigger source: " + key);
            const bool available = holds("potential");
            std::vector<std::string> icons;
            const auto tally = CheckStrategicParts(key, triggers.at(key), *compiled, available, holds, icons);
            if (!available) continue;
            Require(visible < entries.size(), "missing visible strategic effect: " + key);
            const auto& row = std::get<Value::Object>(entries.at(visible).data);
            const auto& item = effectsList->items.at(visible++);
            const bool triggered = holds("trigger");
            Require(item.id == ordinal && row.at("key") == identityValue && row.at("frame") == Value(frames.at(key))
                && row.at("held") == Value(triggered) && tally.triggered == triggered, "wrong order, strip or state: " + key);
            const auto* titleField = item.Find("caption");
            Require(titleField && gui::GuiDataValueToText(*titleField) == lookup(key).value_or(key),
                "wrong strategic effect title: " + key);
            auto remaining = nonzero[key];
            const auto* effectText = item.Find("effects");
            Require(remaining.empty() || (effectText && !gui::GuiDataValueToText(*effectText).empty()),
                "missing localised strategic values: " + key);
            for (const auto& value : std::get<Value::List>(strategic.at("values").data))
            {
                const auto& line = std::get<Value::Object>(value.data);
                if (line.at("parent") != row.at("id")) continue;
                const auto& field = std::get<std::string>(line.at("field").data);
                const auto& displayKey = std::get<std::string>(line.at("key").data);
                const auto& figure = std::get<std::string>(line.at("figure").data);
                Require(remaining.count(field) && std::abs(effectNumber(line.at("amount")) - remaining.at(field)) < 0.000001
                    && effectText && !figure.empty()
                    && gui::GuiDataValueToText(*effectText).find(lookup(displayKey).value_or(displayKey) + ": " + figure)
                        != std::string::npos, "wrong strategic value: " + key + "." + field);
                remaining.erase(field);
                ++projectedValues;
            }
            Require(remaining.empty(), "incomplete strategic values: " + key);
            const auto status = std::to_string(tally.met) + " / " + std::to_string(tally.counted);
            const double progress = tally.counted ? static_cast<double>(tally.met * 100 / tally.counted) / 100 : 0;
            Require(row.at("has_details") == Value(true) && row.at("count") == Value(status)
                && std::abs(effectNumber(row.at("progress")) - progress) < 0.000001
                && item.Find("count") && gui::GuiDataValueToText(*item.Find("count")) == status,
                "wrong strategic tally or progress: " + key + " expected " + status);
            for (const auto& icon : icons)
            {
                Require(checkedLines < details.size(), "missing strategic condition line: " + key);
                const auto& detail = std::get<Value::Object>(details.at(checkedLines++).data);
                Require(detail.at("parent") == Value(static_cast<std::int64_t>(ordinal)) && detail.at("icon") == Value(icon)
                    && !std::get<std::string>(detail.at("key").data).empty(), "wrong strategic condition line: " + key);
            }
            Require(icons.empty() || (item.Find("trigger_tip") && !gui::GuiDataValueToText(*item.Find("trigger_tip")).empty()),
                "missing strategic condition tooltip: " + key);
            ++reports;
            counted += tally.counted;
            if (visible == 1)
            {
                const auto control = [&](const std::string& name) -> const gui::GuiResolvedWidget& {
                    for (const auto& widget : effectWidgets)
                        if (widget.definition && widget.definition->name == name && widget.listItemId == item.id
                            && widget.listSlot && widget.listSlot->dataSource == "map.effects.rows") return widget;
                    throw std::runtime_error("missing strategic widget for " + key + ": " + name);
                };
                const auto& strip = control("modifier_strip");
                const auto& background = control("modifier_entry_bg");
                Require(strip.visible && background.visible && strip.sourcedFrame == frames.at(key)
                    && strip.enabled == triggered && background.enabled == triggered, "incorrect strategic icon state: " + key);
                for (const auto* name : {"modifier_info", "modifier_progress", "modifier_progress_overlay", "modifier_status"})
                    Require(control(name).visible, "missing strategic detail widget: " + key + "." + name);
                const auto texts = interpreter.BuildListTextCommands("modifier_window", "modifier_list", data.MakeLayoutContext());
                Require(caption(texts, "modifier_name", item.id) == gui::GuiDataValueToText(*titleField)
                    && caption(texts, "modifier_effect", item.id) == (effectText ? gui::GuiDataValueToText(*effectText) : std::string{}),
                    "wrong strategic row caption or effect text: " + key);
                const auto& fraction = control("modifier_progress").progressValue;
                Require(fraction && std::abs(*fraction - progress) < 0.000001
                    && caption(texts, "modifier_status", item.id) == status, "wrong strategic progress or tally: " + key);
            }
        }
        Require(visible > 0 && visible == entries.size() && reports == visible && ordinal == frames.size()
            && triggers.size() == ordinal && counted > 0 && checkedLines == details.size()
            && projectedValues == std::get<Value::List>(strategic.at("values").data).size(), "incomplete strategic directory");
        const auto effectHeading = lookup("MODIFIERS_ACHIEVMENTS");
        Require(effectHeading && caption(interpreter.BuildTextCommands("modifier_window", layout), "modifier_label") == *effectHeading,
            "strategic header did not use native localisation");
        press("modifier_window", "close_button");
        Require(!data.ResolveBool("map.effects.open") && !queries.FindValue("map.effects.state")
            && !data.FindList("map.effects.rows") && !button("modifier_window", "close_button").visible, "effects remained active");
        press("menubar", "menubar_modifiers_button");
        Require(data.ResolveBool("map.effects.open") && data.FindList("map.effects.rows")
            && data.FindList("map.effects.rows")->size() == visible, "reopening strategic effects lost its projected rows");
        press("menubar", "menubar_modifiers_button");
        Require(!data.ResolveBool("map.effects.open"), "effects toggle did not close");
        press("menubar", "menubar_modifiers_button");
        press("menubar", "menubar_goals_button");
        Require(data.ResolveBool("map.vc.open") && !data.ResolveBool("map.effects.open") && !queries.FindValue("map.effects.state"),
            "opening victory did not close strategic effects");
        press("vc_window", "close_button");
        Require(!data.ResolveBool("map.vc.open") && !queries.FindValue("map.vc.state"), "victory group remained active");

        stage = "victory ledger and alert";
        const auto threshold = (toWin * 75 + 99) / 100;
        const auto day = year * 365 + 59;
        const auto hours = day * 24 + 23;
        std::string replacement, opponent;
        for (const auto& entry : ordered.at(faction))
            if (!defaults.count({faction, entry.second})) { replacement = entry.second; break; }
        Require(!replacement.empty(), "missing non-primary victory alternative");
        std::map<std::string, std::vector<std::string>> picked;
        for (const std::string bloc : {"axis", "allies", "comintern"})
        {
            if (bloc != faction) opponent = bloc;
            bool replaced = false;
            for (const auto& entry : ordered.at(bloc))
            {
                const bool primary = defaults.count({bloc, entry.second}) != 0;
                if (bloc == faction && primary && !replaced) { replaced = true; continue; }
                if (primary || (bloc == faction && entry.second == replacement)) picked[bloc].push_back(entry.second);
            }
            Require(static_cast<std::int64_t>(picked[bloc].size()) == number, "missing primary set: " + bloc);
        }
        const auto recordDay = [&](std::int64_t own, std::int64_t rivals, bool lost) {
            Value::Object presets, held, dates, counts;
            for (const auto& [bloc, keys] : picked)
            {
                const auto total = bloc == faction ? own : rivals;
                Value::Object preset, flags, stamps;
                auto remaining = total;
                if (bloc == faction && own > 0) --remaining;
                for (const auto& key : keys)
                {
                    preset[key] = Value(true);
                    const bool swapped = bloc == faction && key == replacement;
                    const bool metToday = swapped ? own > 0 : remaining > 0;
                    if (metToday && !swapped) --remaining;
                    flags[key] = Value(metToday);
                    if (metToday || (lost && swapped)) stamps[key] = Value(hours);
                }
                presets[bloc] = Value(std::move(preset));
                held[bloc] = Value(std::move(flags));
                dates[bloc] = Value(std::move(stamps));
                counts[bloc] = Value(total);
            }
            Value::Object sample;
            sample["chosen"] = Value(std::move(presets));
            sample["held"] = Value(std::move(held));
            sample["dates"] = Value(std::move(dates));
            sample["totals"] = Value(std::move(counts));
            sample["number"] = Value(number);
            sample["to_win"] = Value(toWin);
            sample["day"] = Value(day + (lost ? 1 : 0));
            sample["finished"] = Value(false);
            kernel::WorldTransaction setup;
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(ledgerOwner, ledgerType, *ledgerField, Value(std::move(sample))));
            Require(static_cast<bool>(engine.ApplyImmediate(setup, engine.Query().Tick())), "isolated victory ledger rejected");
            publish();
        };
        const auto month = lookup("March");
        Require(month && !month->empty(), "missing native month key");
        const auto achievedDate = std::to_string(year) + " " + *month + " 1";
        const auto checkPreset = [&](bool marked) {
            const auto& ledgerResult = state("map.vc.state");
            const auto& victoryRows = std::get<Value::List>(ledgerResult.at("rows").data);
            const auto* projectedRows = data.FindList("map.vc.rows");
            auto unmatched = liveResults;
            for (const auto& value : std::get<Value::List>(ledgerResult.at("conditions").data))
            {
                const auto& condition = std::get<Value::Object>(value.data);
                const Aim aim{std::get<std::string>(condition.at("faction").data), std::get<std::string>(condition.at("key").data)};
                const auto& keys = picked.at(aim.first);
                Require(unmatched.count(aim) && condition.at("live") == Value(unmatched.at(aim))
                    && condition.at("chosen") == Value(std::find(keys.begin(), keys.end(), aim.second) != keys.end()),
                    "selection changed live predicate or dropped an aim: " + aim.second);
                unmatched.erase(aim);
            }
            Require(unmatched.empty() && projectedRows && projectedRows->size() == victoryRows.size()
                && victoryRows.size() == picked.at(faction).size(), "victory ledger changed live coverage or row count");
            for (const auto& [bloc, keys] : picked)
            {
                const std::int64_t count = marked ? (bloc == faction ? 1 : threshold) : 0;
                const auto progress = button("vc_window", "vc_" + bloc + "_progress");
                Require(ledgerResult.at(bloc + "_met") == Value(count) && progress.progressValue
                    && std::abs(*progress.progressValue - static_cast<double>(count * 100 / number) / 100.0) < 0.000001
                    && data.ResolveText("map.vc.state." + bloc + "_count") == std::to_string(count) + " / " + std::to_string(keys.size()),
                    "wrong projected daily victory count: " + bloc);
            }
            for (std::size_t position = 0; position < victoryRows.size(); ++position)
            {
                const auto& key = picked.at(faction).at(position);
                const auto& row = std::get<Value::Object>(victoryRows.at(position).data);
                const bool dated = marked && key == replacement;
                const auto* tip = projectedRows->items.at(position).Find("trigger_tip");
                Require(row.at("key") == Value(key) && row.at("frame") == Value(std::int64_t{dated ? 2 : 1})
                    && (dated ? row.at("date_hours") == Value(hours) : !row.count("date_hours"))
                    && tip && !gui::GuiDataValueToText(*tip).empty()
                    && (gui::GuiDataValueToText(*tip).find(achievedDate) != std::string::npos) == dated,
                    "wrong selected victory condition, frame or date: " + key);
            }
        };
        recordDay(0, 0, false);
        press("menubar", "menubar_goals_button");
        checkPreset(false);
        press("vc_window", "close_button");
        recordDay(threshold, threshold - 1, false);
        Require(!data.ResolveBool("map.vc.alert.danger") && !button("menubar", "alerticon").visible,
            "own faction or sub-threshold rival raised a victory alert");
        recordDay(1, threshold, false);
        const auto alertTip = data.ResolveText("map.vc.alert_tip");
        const auto alertTitle = lookup("VC_ALERT"), rivalName = lookup(opponent);
        Require(data.ResolveBool("map.vc.alert.danger") && !queries.FindValue("map.vc.state")
            && data.ResolveText("map.vc.alert.faction") == opponent && data.ResolveNumber("map.vc.alert.met") == threshold
            && alertTitle && rivalName && alertTip.find(*alertTitle) != std::string::npos
            && alertTip.find(*rivalName) != std::string::npos && alertTip.find(std::to_string(threshold)) != std::string::npos
            && alertTip.find("$FACTION$") == std::string::npos && alertTip.find("$NUM$") == std::string::npos,
            "victory alert did not name the last qualifying rival: " + alertTip);
        execute(ClickVictoryAlert(guiAssets, screenLayout));
        Require(data.ResolveBool("map.vc.open") && !button("menubar", "alerticon").enabled, "alert did not open victory once");
        checkPreset(true);
        recordDay(0, 0, true);
        checkPreset(false);
        Require(!data.ResolveBool("map.vc.alert.danger") && !button("menubar", "alerticon").visible,
            "victory alert remained after loss");
        press("vc_window", "close_button");
        Require(authority.Query().Revision() == initialRevision, "map checks modified the original world");
        std::cout << "ASSEMBLY_MAP_PLAN_OK tag=" << tag << " faction=" << faction << " selected=" << selectedKeys.size()
            << " evaluated=" << evaluated << " goto=" << provinceId << "/" << destinations.back().first
            << " zoom_net=" << netSteps << " effects=" << visible << " effect_values=" << projectedValues
            << " trigger_reports=" << reports << " trigger_counted=" << counted << " trigger_lines=" << checkedLines << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_MAP_PLAN_FAILED " << stage << ": " << error.what() << std::endl;
        return false;
    }
}

}
