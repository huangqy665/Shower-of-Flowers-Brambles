#pragma once

#include <algorithm>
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
#include <tuple>
#include <utility>
#include <variant>
#include <vector>
#include "dds_image.hpp"
#include "gui_action_bridge.hpp"
#include "gui_asset_catalog.hpp"
#include "gui_command_router.hpp"
#include "gui_draw_list.hpp"
#include "gui_list_publisher.hpp"
#include "gui_query_publisher.hpp"
#include "gui_text_publisher.hpp"
#include "localisation_csv.hpp"
#include "map_mode.hpp"
#include "standalone_session.hpp"
#include "../lib/desktop/desktop_gui_layout.hpp"

namespace dillen::tests::assembly_theatre_fronts {

namespace gui = presentation::gui;
namespace layout = dillen::desktop::detail;
using Value = kernel::MechanismValue;
using Object = Value::Object;
using Integer = std::int64_t;
using Orders = std::vector<std::pair<std::string, Integer>>;
using Asset = presentation_contract::PresentationAsset;

inline void Require(bool passed, const std::string& detail)
{
    if (!passed) throw std::runtime_error(detail);
}

template<class Type>
inline const Type& Field(const Object& row, const std::string& key)
{
    const auto* value = row.get(key);
    const auto* field = value ? std::get_if<Type>(&value->data) : nullptr;
    if (!field) throw std::runtime_error("absent or mistyped field: " + key);
    return *field;
}

inline std::vector<const Object*> Rows(const adapter::GuiQueryPublisher& queries, const std::string& name)
{
    const auto& result = queries.Results().at(name);
    if (!result && result.status != runtime::QueryEvaluationStatus::Empty)
        throw std::runtime_error(name + ": " + result.message);
    std::vector<const Object*> rows;
    for (const auto& entry : result.items) rows.push_back(&std::get<Object>(entry.value.data));
    return rows;
}

inline std::string Cell(const gui::GuiDataRegistry& data, const std::string& list, std::uint64_t id,
    const std::string& key)
{
    const auto* row = data.FindStableListItem(list, id);
    const auto* value = row ? row->Find(key) : nullptr;
    Require(value != nullptr, list + ":" + std::to_string(id) + " missing " + key);
    return gui::GuiDataValueToText(*value);
}

inline gui::GuiActionContext Click(const presentation::GuiAssetCatalog& guiAssets, const gui::GuiDataRegistry& data,
    const std::string& widgetName, const std::string& slot = {}, std::uint64_t id = 0, bool enabled = true)
{
    const auto& interpreter = guiAssets.Interpreter();
    const std::string window = "country_theatres";
    auto context = data.MakeLayoutContext();
    const layout::Viewport viewport(1600, 900, context);
    context.textureSize = [&](std::string_view sprite, int& width, int& height) {
        const auto path = interpreter.ResolveTexture(std::string(sprite), "Dillen-Game/presentation").lexically_normal();
        if (path.empty()) return false;
        const auto image = presentation::LoadDds(path.string());
        if (!image) return false;
        width = static_cast<int>(image.width);
        height = static_cast<int>(image.height);
        return true;
    };
    layout::WindowState state;
    Require(state.runtime.Bind(interpreter, window), "missing " + window);
    layout::WindowFrame frame;
    frame.state = &state;
    frame.LayoutWindow(context, viewport);
    const auto found = std::find_if(frame.pixels.begin(), frame.pixels.end(), [&](const auto& widget) {
        return widget.definition && widget.definition->name == widgetName && widget.listName == slot && widget.listItemId == id;
    });
    const auto label = slot + ":" + std::to_string(id) + "/" + widgetName;
    Require(found != frame.pixels.end() && found->visible && found->enabled == enabled, "wrong control state: " + label);
    gui::GuiEventRouter router;
    router.SynchronizeInput(frame.pixels, frame.input);
    const auto index = static_cast<std::size_t>(found - frame.pixels.begin());
    const auto& logical = frame.logical[index];
    const auto queue = gui::BuildGuiRenderQueue(frame.logical, {});
    const auto button = std::find_if(queue.begin(), queue.end(), [&](const auto& command) {
        return command.widget == &logical && command.type == gui::GuiRenderCommandType::Button;
    });
    Require(button != queue.end(), "missing button draw command: " + label);
    gui::GuiDrawListContext draw;
    draw.textureSize = context.textureSize;
    draw.inputState = &frame.input;
    gui::GuiDrawListReport report;
    const auto quads = gui::BuildGuiDrawList(interpreter, {*button}, draw, report);
    const auto& sprite = logical.spriteName.empty() ? logical.definition->spriteName : logical.spriteName;
    if (quads.empty() || report.unresolvedTexture || report.unresolvedEffect)
        throw std::runtime_error(label + " unresolved button: " + sprite + " path="
            + interpreter.ResolveTexture(sprite, "Dillen-Game/presentation").string());
    layout::Rect art{};
    for (const auto& quad : quads)
    {
        const auto destination = viewport.Pixels(quad.destination);
        const auto clip = quad.hasClip ? layout::Intersect(viewport.Pixels(quad.clip), viewport.Screen()) : viewport.Screen();
        if ((quad.colour >> 24) && layout::Area(layout::Intersect(destination, clip)))
            art = layout::Unite(art, destination);
    }
    layout::ChangeBounds(*found, art);
    const auto hit = layout::Bounds(*found);
    if (!layout::Area(art) || !layout::Area(hit))
    {
        const auto describe = [](layout::Rect rect) {
            return std::to_string(rect.x) + "," + std::to_string(rect.y) + ","
                + std::to_string(rect.width) + "," + std::to_string(rect.height);
        };
        throw std::runtime_error(label + " no visible button: " + sprite + " root=" + describe(frame.pixels.front().rect)
            + " rect=" + describe(logical.rect) + " draw=" + describe(quads.front().destination) + " clip=" + describe(found->clipRect));
    }
    if (!enabled) return {};
    const int mouseX = hit.x + hit.width / 2, mouseY = hit.y + hit.height / 2;
    const auto* front = layout::FrontControl(frame, mouseX, mouseY);
    Require(layout::Contains(*found, mouseX, mouseY) && front == &*found, label + " at " + std::to_string(mouseX)
        + "," + std::to_string(mouseY) + " obscured by " + (front ? front->definition->name : std::string("nothing")));
    router.ProcessPress(frame.pixels, frame.input, mouseX, mouseY);
    Require(frame.input.pressed == front, "press missed button: " + label);
    const auto events = router.ProcessRelease(frame.pixels, frame.input, mouseX, mouseY);
    gui::GuiActionContext click;
    gui::GuiLuaActionBridge bridge;
    bridge.SetFallbackInvoker([&](const auto& event) {
        if (event.phase != "click") return false;
        click = event;
        return true;
    });
    Require(bridge.DispatchEvents(window, events, mouseX, mouseY) == 1 && click.widgetName == widgetName
        && click.listName == slot && click.listItemId == id && click.hasListItemId == (id != 0), "wrong event: " + label);
    if (id)
    {
        const auto* source = frame.ListSource(*front);
        Require(source && source->dataBinding == slot && source->dataSource == data.ResolveDataPath(slot),
            "wrong binding: " + label);
        click.listDataBinding = source->dataBinding;
        click.listDataSource = source->dataSource;
        Require(click.FindListItem(data) != nullptr, "missing stable row: " + label);
    }
    return click;
}

struct Report
{
    std::map<Integer, Orders> needs, orders;
    std::vector<Integer> fronts;
};

inline Report Inspect(host::StandaloneSession& session, const adapter::GuiQueryPublisher& queries,
    const gui::GuiDataRegistry& data, const Value& headquarters, const Value::List& production)
{
    std::map<std::string, Integer> queued;
    for (const auto& project : production)
    {
        const auto& line = std::get<Object>(project.data);
        if (line.at("kind") != Value("military") || !line.contains("target") || line.at("target") != headquarters) continue;
        for (const auto& part : Field<Value::List>(line, "parts"))
            queued[Field<std::string>(std::get<Object>(part.data), "key")] += Field<Integer>(line, "remaining");
    }
    using Source = std::tuple<std::string, std::uint64_t, std::size_t>;
    std::map<Source, const Object*> models;
    for (const auto* model : Rows(queries, "theatre.catalog"))
    {
        const auto* definition = session.StaticDefinitions().Resolve(Field<kernel::MechanismReference>(*model, "id"));
        Require(definition != nullptr, "unresolved theatre unit definition");
        models.emplace(Source{definition->source.virtualPath, definition->source.line, models.size()}, model);
    }
    Require(!models.empty(), "empty unit catalogue");
    Report report;
    for (const auto* demand : Rows(queries, "theatre.requirements"))
    {
        const auto sector = Field<Integer>(*demand, "sector");
        Require(report.needs.emplace(sector, Orders{}).second, "duplicate demand sector");
        std::map<std::string, Integer> wanted, groups;
        for (const std::string role : {"armour", "fast", "mountain", "garrison"})
            wanted[Field<std::string>(*demand, role + "_type")] += Field<Integer>(*demand, role);
        wanted["infantry_brigade"] += Field<Integer>(*demand, "infantry");
        wanted["tactical_bomber"] += Field<Integer>(*demand, "tactical");
        wanted["interceptor"] += Field<Integer>(*demand, "interceptors");
        for (const auto& entry : models)
        {
            const auto& model = *entry.second;
            auto& delta = wanted[Field<std::string>(model, "type")];
            delta -= Field<Integer>(model, "held");
            groups[Field<std::string>(model, "group")] += delta;
        }
        for (const auto& entry : models)
        {
            const auto& model = *entry.second;
            const auto& type = Field<std::string>(model, "type");
            auto& group = groups[Field<std::string>(model, "group")];
            const auto assigned = std::min(wanted.at(type), group);
            if (assigned <= 0) continue;
            group -= assigned;
            if (assigned > queued[type]) report.needs.at(sector).emplace_back(type, assigned - queued[type]);
        }
    }
    Require(report.needs.count(0) == 1, "missing HQ demand");
    for (const auto* row : Rows(queries, "theatre.fronts"))
    {
        const auto id = Field<Integer>(*row, "id");
        Require(id > 0 && Field<Integer>(*row, "evaluated") == 1 && report.needs.count(id),
            "unevaluated front " + std::to_string(id));
        report.fronts.push_back(id);
    }
    Require(report.fronts.size() >= 2 && report.fronts.size() + 1 == report.needs.size(), "not enough independent fronts");
    std::map<Integer, Orders> actual;
    std::map<Integer, std::string> captions;
    for (const auto* line : Rows(queries, "theatre.front_shortages"))
    {
        const auto sector = Field<Integer>(*line, "sector");
        Require(sector > 0 && report.needs.count(sector), "shortage outside its front");
        actual[sector].emplace_back(Field<std::string>(*line, "type"), Field<Integer>(*line, "count"));
        auto& caption = captions[sector];
        if (!caption.empty()) caption += ", ";
        caption += Cell(data, "theatre.front_shortages", Field<Integer>(*line, "row"), "text");
    }
    for (const auto* line : Rows(queries, "theatre.needs"))
        actual[0].emplace_back(Field<std::string>(*line, "type"), Field<Integer>(*line, "count"));
    for (const auto& [sector, expected] : report.needs)
    {
        const auto label = "sector " + std::to_string(sector);
        Require(actual[sector] == expected, label + " wrong allocation, order or queue deduction");
        const auto* request = sector ? queries.FindValue("theatre.front_orders", sector, "request")
                                     : queries.FindValue("theatre.build_request");
        if (sector)
        {
            const auto* front = queries.FindValue("theatre.fronts", sector);
            Require(front != nullptr, label + " missing stable row");
            const auto& fields = std::get<Object>(front->data);
            Require(Field<Integer>(fields, "need_count") == static_cast<Integer>(expected.size())
                && Field<Integer>(fields, "can_build") == (request ? 1 : 0), label + " stale count or eligibility");
            const auto caption = expected.empty() ? Cell(data, "theatre.fronts", sector, "no_needs") : captions[sector];
            Require(!caption.empty() && Cell(data, "theatre.fronts", sector, "front_needs") == caption,
                label + " text does not match the ordered shortages");
        }
        else Require(data.ResolveNumber("theatre.need_count") == static_cast<double>(expected.size()), "stale HQ need count");
        if (!request) continue;
        const auto& order = std::get<Object>(request->data);
        Require(order.at("headquarters") == headquarters, label + " wrong order target");
        for (const auto& batch : Field<Value::List>(order, "batches"))
            for (const auto& job : std::get<Value::List>(batch.data))
            {
                const auto& fields = std::get<Object>(job.data);
                const auto& key = Field<std::string>(fields, "key");
                const auto quantity = Field<Integer>(fields, "count");
                Require(quantity > 0 && std::find(expected.begin(), expected.end(), std::make_pair(key, quantity)) != expected.end(),
                    label + " mismatched job " + key);
                report.orders[sector].emplace_back(key, quantity);
            }
        Require(!report.orders[sector].empty(), label + " empty build request");
    }
    return report;
}

template<class SelectQueries>
inline bool Check(host::StandaloneSession& session, const std::map<std::string, kernel::EntityId>& countries,
    const presentation::GuiAssetCatalog& guiAssets, const presentation::LocalisationCsvCatalog& localisation,
    const adapter::GuiCommandRouter& commands, const kernel::AlgorithmExecutionPolicy& policy,
    const kernel::AlgorithmExecutionPolicy& commandPolicy, const SelectQueries& selectQueries,
    const std::shared_ptr<const gui::GuiConditions>& preparedExpressions)
{
    std::string stage = "bind";
    try
    {
        const auto& authority = session.Runtime();
        const auto initialRevision = authority.Query().Revision();
        auto copy = authority.Query().ForkWorld(authority.RngSnapshot(), authority.Query().Tick());
        const auto& catalog = session.Catalog();
        runtime::KernelRuntime engine(copy, catalog, runtime::WorldEventRetention::DispatchOnly);
        const auto& declared = session.PresentationAssets();
        const auto asset = [&](const std::string& name) -> const Asset& {
            const auto found = std::find_if(declared.begin(), declared.end(),
                [&](const auto& entry) { return entry.canonicalName == name; });
            if (found == declared.end()) throw std::runtime_error("missing asset: " + name);
            return *found;
        };
        std::map<std::string, std::string> groups;
        for (const auto& node : asset("dillen.assembly.session.desktop_view").content)
            if (node.key == "group")
            {
                std::string condition;
                for (const auto& field : node.children) if (field.key == "when") condition = field.value;
                for (const auto& field : node.children) if (field.key == "asset") groups.emplace(field.value, condition);
            }
        std::vector<Asset> bindings;
        for (const auto* name : {"dillen.assembly.session.queries", "dillen.assembly.session.selection",
            "dillen.assembly.session.subjects", "dillen.assembly.statistics.subjects", "dillen.assembly.statistics.theatre_context"})
            bindings.push_back(asset(name));
        for (const auto& binding : declared)
            if (binding.canonicalName == "dillen.assembly.statistics.text"
                || binding.canonicalName == "dillen.assembly.statistics.theatre_text"
                || binding.canonicalName == "dillen.assembly.statistics.summary_text")
                bindings.push_back(binding);
        for (const auto* suffix : {"country_order", "force_identity", "hierarchy", "hq_selection", "selected_theatre",
            "theatre_focus", "theatre_plan", "theatre_needs", "theatre_build", "theatre_requirements", "theatre_catalog",
            "theatre_summary", "theatres"})
            bindings.push_back(asset(std::string("dillen.assembly.statistics.") + suffix));
        selectQueries(asset("dillen.assembly.session.display"), [](const auto& query) {
            return query.name == "app.idle" || query.name == "app.world" || query.name == "app.command";
        }, bindings);
        selectQueries(asset("dillen.assembly.military.counters"), [](const auto& query) {
            return query.name == "military.roster";
        }, bindings);
        for (const auto* name : {"dillen.assembly.statistics.lists", "dillen.assembly.military.subjects"})
        {
            auto subset = asset(name);
            subset.content.erase(std::remove_if(subset.content.begin(), subset.content.end(), [](const auto& entry) {
                for (const auto& property : entry.children)
                    if (property.key == "name")
                        return property.value.rfind("theatre.", 0) != 0 && property.value != "military.unit";
                return true;
            }), subset.content.end());
            bindings.push_back(std::move(subset));
        }
        adapter::GuiQueryPublisher queries;
        adapter::GuiListPublisher lists;
        adapter::GuiTextPublisher text, viewText;
        std::string message;
        if (!queries.Bind(bindings, catalog, message) || !lists.Bind(bindings, message)
            || !text.Bind(bindings, message, lists.ViewNames(), &viewText)) throw std::runtime_error(message);
        const auto translate = [&](std::string_view key) -> std::optional<std::string> {
            const auto* entry = localisation.Find(key);
            if (!entry || !entry->valid) return {};
            return presentation::ExpandLocalisationNewlines(entry->text);
        };
        const auto country = countries.at("CSD");
        auto local = guiAssets.CreateDataStore();
        auto& data = *local.Registry();
        data.SetConditions(preparedExpressions);
        data.Set("start.tag", std::string{"CSD"});
        data.Set("start.date", std::string{"1936.1.1"});
        data.Set("host.has_session", true);
        data.Set("host.ready", true);
        data.Set("host.preview", false);
        data.Set("host.busy", false);
        data.Set("app.menu", false);
        data.Set("app.world", true);
        const auto publish = [&] {
            std::set<std::string> active;
            for (const auto& binding : bindings)
                if (binding.kind == "gui_query_binding" && data.EvaluateCondition(groups.at(binding.canonicalName)))
                    active.insert(binding.canonicalName);
            queries.Publish(engine.Query(), catalog, {}, data, policy, {}, &session.StaticDefinitions(), &active);
            for (const auto& [name, result] : queries.Results())
                if (result.status == runtime::QueryEvaluationStatus::Fault
                    || result.status == runtime::QueryEvaluationStatus::BudgetExceeded)
                    throw std::runtime_error(name + ": " + result.message);
            if (data.ResolveText("app.panel") != "theatre") return;
            text.Publish(data, translate);
            if (!lists.Publish(data, message)) throw std::runtime_error(message);
            viewText.Publish(data, translate);
        };
        const auto read = [&](kernel::EntityId entity, const char* component, const char* key) -> Value {
            const auto schema = kernel::StableComponentTypeId(component);
            const auto slot = catalog.ResolveComponentFieldSlot(schema, 1, key);
            const auto* value = slot ? engine.Query().Components().FindField(entity, schema, *slot) : nullptr;
            Require(value != nullptr, std::string("missing ") + component + "." + key);
            return *value;
        };
        const auto production = [&] {
            return std::get<Value::List>(read(country, "dillen.country.projects", "production").data);
        };
        const auto manpower = [&] {
            return Field<double>(std::get<Object>(read(country, "dillen.country.stockpiles", "amounts").data), "manpower");
        };
        stage = "CSD player";
        publish();
        const auto invoke = [&](const std::string& name) {
            gui::GuiActionContext event;
            event.action = name;
            event.phase = "click";
            const auto result = commands.Dispatch(event, queries.Subjects(), local, queries, &engine, commandPolicy);
            Require(result.handled && result.succeeded, name + ": " + result.message);
            publish();
        };
        invoke("start.initialize_player");
        const auto* player = queries.FindValue("session.player");
        Require(player && std::get<kernel::MechanismReference>(player->data).value == country.value
            && data.ResolveBool("app.command"), "player not initialized");
        stage = "open theatre";
        invoke("desktop.theatre");
        const auto headquarters = queries.Subjects().at("statistics.theatre").id;
        const auto* selected = queries.FindValue("theatre.selected_reference");
        Require(selected && std::get<kernel::MechanismReference>(selected->data).value == headquarters
            && data.ResolveBool("theatre.own_hq"), "no owned theatre");
        const Value target = *selected;
        const auto clickLocal = [&](const gui::GuiActionContext& click) {
            const auto revision = engine.Query().Revision();
            const auto result = commands.Dispatch(click, queries.Subjects(), local, queries, &engine, commandPolicy);
            Require(result.handled && result.succeeded && !result.transaction && engine.Query().Revision() == revision,
                click.action + ": " + result.message);
            publish();
        };
        stage = "choose headquarters";
        clickLocal(Click(guiAssets, data, "background_button", "theatre.my_rows", headquarters));
        Require(data.ResolveText("theatre.selected_id") == std::to_string(headquarters)
            && queries.Subjects().at("statistics.theatre").id == headquarters, "HQ selection did not persist");
        stage = "opening fronts";
        const auto before = production();
        const auto opening = Inspect(session, queries, data, target, before);
        const auto originalMen = manpower();
        if (originalMen == 0.0) Require(opening.orders.empty(), "build enabled without manpower");
        stage = "release existing divisions";
        std::vector<kernel::MechanismReference> divisions;
        for (const auto* unit : Rows(queries, "theatre.oob"))
        {
            const auto& member = Field<kernel::MechanismReference>(*unit, "id");
            if (read(kernel::EntityId{member.value}, "dillen.force.node", "kind") == Value("division"))
                divisions.push_back(member);
        }
        Require(!divisions.empty(), "no historical divisions under this HQ");
        runtime::SemanticEffectArguments arguments;
        for (const auto* role : {"player", "world"})
        {
            const auto& actor = queries.Subjects().at(role);
            arguments.roles.push_back(std::vector<kernel::MechanismReference>{
                {kernel::MechanismReferenceKind::Entity, actor.type, actor.id}});
        }
        for (const auto& member : divisions)
        {
            arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                member.type, member.value, {}};
            const auto released = engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.assembly.reorg::disband"),
                std::nullopt, arguments, engine.Query().Tick(), commandPolicy);
            Require(static_cast<bool>(released), "division " + std::to_string(member.value) + ": "
                + released.precondition.message + " " + released.effects.message);
        }
        Require(manpower() > originalMen && production() == before, "no manpower refund or unexpected production change");
        stage = "front allocations";
        publish();
        const auto initial = Inspect(session, queries, data, target, before);
        Require(initial.fronts == opening.fronts && initial.needs != opening.needs, "OOB changes did not refresh the same fronts");
        const auto first = initial.fronts.front();
        const auto second = initial.fronts.at(1);
        Require(Cell(data, "theatre.fronts", first, "continent") == Cell(data, "theatre.fronts", second, "continent")
            && initial.needs.at(first) != initial.needs.at(second), "expected two distinct demands on one continent");
        Require(initial.orders.count(first) && initial.orders.count(second)
            && initial.orders.at(first) != initial.orders.at(second), "two distinct actionable rows required, manpower="
            + std::to_string(manpower()) + " orders=" + std::to_string(initial.orders.size()));
        const auto& requested = initial.orders.at(second);
        Require(!initial.orders.count(0) || initial.orders.at(0) != requested, "second front indistinguishable from HQ order");
        stage = "stance preview";
        const auto previous = Cell(data, "theatre.fronts", first, "stance_text");
        const auto next = Cell(data, "theatre.fronts", second, "next_stance");
        clickLocal(Click(guiAssets, data, "stance", "theatre.fronts", second));
        Require(Cell(data, "theatre.fronts", second, "preview") == next
            && Cell(data, "theatre.fronts", first, "stance_text") == previous && production() == before,
            "preview leaked to another front or queue");
        stage = "second front build";
        const auto buy = Click(guiAssets, data, "build", "theatre.fronts", second);
        const auto firstId = std::get<Integer>(read(country, "dillen.country.projects", "next_id").data);
        const auto reserve = manpower();
        unsigned refreshes = 0;
        const auto refresh = [&](const std::string& operation, const gui::GuiActionContext&, std::string&) {
            if (operation != "refresh") return false;
            publish();
            ++refreshes;
            return true;
        };
        const auto subjects = queries.Subjects();
        const auto result = commands.Dispatch(buy, subjects, local, queries, &engine, commandPolicy, refresh);
        Require(result.handled && result.succeeded && result.transaction && *result.transaction && refreshes == 2
            && queries.IsCurrent(engine.Query(), catalog), "build or refresh failed: " + result.message);
        const auto after = production();
        Require(after.size() == before.size() + requested.size() && std::equal(before.begin(), before.end(), after.begin()),
            "production queue was replaced or unexpected orders appended");
        double consumed = 0;
        for (std::size_t index = 0; index < requested.size(); ++index)
        {
            const auto& line = std::get<Object>(after[before.size() + index].data);
            const auto& [type, quantity] = requested[index];
            const auto& parts = Field<Value::List>(line, "parts");
            Require(line.at("kind") == Value("military") && line.at("target") == target
                && line.at("id") == Value(firstId + static_cast<Integer>(index)) && line.at("remaining") == Value(quantity)
                && line.at("key") == Value(type) && parts.size() == 1
                && std::get<Object>(parts.front().data).at("key") == Value(type), "wrong queued order for " + type);
            consumed += Field<double>(line, "manpower") * static_cast<double>(quantity);
        }
        Require(consumed > 0 && std::abs(reserve - manpower() - consumed) < 0.000001, "manpower debit differs from queue");
        stage = "recomputed shortages";
        const auto revised = Inspect(session, queries, data, target, after);
        Require(revised.fronts == initial.fronts && revised.needs.at(first) != initial.needs.at(first)
            && revised.needs.at(second) != initial.needs.at(second) && !revised.orders.count(second),
            "stale sector identity, HQ-wide queue deduction or eligibility");
        Click(guiAssets, data, "build", "theatre.fronts", second, false);
        const auto stale = commands.Dispatch(buy, subjects, local, queries, &engine, commandPolicy, refresh);
        Require(stale.handled && !stale.succeeded && !stale.transaction && refreshes == 2 && production() == after,
            "stale click enqueued the same jobs twice");
        stage = "front goto";
        const auto province = Cell(data, "theatre.fronts", second, "source_id");
        clickLocal(Click(guiAssets, data, "goto_button", "theatre.fronts", second));
        Require(data.ResolveText("app.panel") == "none" && data.ResolveText("statistics.panel") == "closed"
            && data.ResolveText("map.focus_source_id") == province && data.ResolveText("military.selected") == "0",
            "front goto did not centre on its naming province");
        stage = "headquarters goto";
        invoke("desktop.theatre");
        Require(Cell(data, "theatre.fronts", second, "preview") == "0", "dismissed stance preview leaked");
        const auto locations = engine.Query().Relations().Outgoing(kernel::StableRelationTypeId("dillen.force.location"),
            kernel::EntityId{headquarters});
        Require(locations.size() == 1, "HQ needs a unique location");
        const auto location = engine.Query().Relations().Find(locations.front())->target;
        presentation::MapEntityIndex mapIndex;
        const auto& profile = asset("dillen.assembly.map.desktop").properties;
        if (mapIndex.Bind(catalog, asset(profile.at("source_ids")), message) != presentation::MapEntityIndexStatus::Ok)
            throw std::runtime_error(message);
        Require(mapIndex.Resolve(presentation::PresentationView(engine.AcquireQuerySnapshot()))
            == presentation::MapEntityIndexStatus::Ok, "cannot resolve actual map");
        const auto dense = mapIndex.IndexFor(location);
        unsigned focused = 0;
        const auto focus = [&](const std::string& operation, const gui::GuiActionContext& event, std::string&) {
            if (operation != "focus") return false;
            const auto* value = queries.FindValue(event.parameters.at("entity_source"));
            const auto* reference = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
            Require(reference && reference->kind == kernel::MechanismReferenceKind::Entity && reference->value == location.value
                && dense && mapIndex.EntityFor(dense) == location && mapIndex.SourceIdFor(dense)
                    == std::get<Integer>(read(location, "dillen.map.geography", "source_id").data), "invalid focus target");
            ++focused;
            return true;
        };
        const auto locate = commands.Dispatch(Click(guiAssets, data, "goto_button"), queries.Subjects(),
            local, queries, &engine, commandPolicy, focus);
        Require(locate.handled && locate.succeeded && !locate.transaction && focused == 1, "HQ goto: " + locate.message);
        publish();
        Require(data.ResolveText("app.panel") == "none" && data.ResolveText("statistics.panel") == "closed"
            && !data.ResolveBool("province.open") && !data.ResolveBool("military.multi")
            && data.ResolveText("military.selected") == std::to_string(headquarters)
            && queries.Subjects().at("military.unit").id == headquarters, "HQ not selected in military roster");
        Require(production() == after && authority.Query().Revision() == initialRevision, "goto or test changed authority");
        std::cout << "ASSEMBLY_THEATRE_FRONTS CSD first=" << first << " second=" << second
            << " queued=" << requested.size() << " recalculated=ok goto=ok" << std::endl;
        return true;
    }
    catch (const std::exception& exception)
    {
        std::cerr << "ASSEMBLY_THEATRE_FRONTS_FAILED " << stage << ": " << exception.what() << std::endl;
        return false;
    }
}

}
