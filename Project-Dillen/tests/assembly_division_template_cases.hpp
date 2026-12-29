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
#include <variant>
#include <vector>
#include "declared_session.hpp"
#include "gui_asset_catalog.hpp"
#include "gui_command_router.hpp"
#include "gui_list_publisher.hpp"
#include "gui_query_publisher.hpp"
#include "gui_resource_publisher.hpp"
#include "gui_runtime.hpp"
#include "gui_text_publisher.hpp"
#include "localisation_csv.hpp"
#include "runtime_persistence.hpp"

namespace dillen::tests::assembly_division_template {

using Value = kernel::MechanismValue;
using Integer = std::int64_t;
using Units = Value::List;
using Save = std::vector<std::uint8_t>;
inline constexpr Integer orderSerial = 3;
namespace gui = presentation::gui;

inline void Require(bool passed, const std::string& message)
{
    if (!passed) throw std::runtime_error(message);
}

inline Units ReadUnits(const gui::GuiDataRegistry& data, const std::string& source)
{
    const auto* rows = data.FindList(source);
    Require(rows != nullptr, "missing list: " + source);
    Units units;
    for (const auto& row : rows->items)
    {
        const auto* key = std::get_if<std::string>(row.Find("key"));
        Require(key && !key->empty() && data.FindStableListItem(source, row.id), "invalid brigade row: " + source);
        units.push_back(Value(*key));
    }
    return units;
}

inline std::string DescribeUnits(const Units& units)
{
    std::string description;
    for (const auto& unit : units)
    {
        if (!description.empty()) description += ",";
        description += std::get<std::string>(unit.data);
    }
    return "[" + description + "]";
}

inline Integer ProjectId(const Value& line)
{
    return std::get<Integer>(std::get<Value::Object>(line.data).at("id").data);
}

inline double CheckParallelLines(const Value::List& before, const Value::List& after, Integer first,
    const Units& design, bool reserve)
{
    Require(after.size() == before.size() + 2 && std::equal(before.begin(), before.end(), after.begin()),
        "expected two appended lines, got " + std::to_string(before.size()) + " -> " + std::to_string(after.size()));
    double total = 0.0;
    for (std::size_t index = 0; index < 2; ++index)
    {
        const auto& line = after[before.size() + index];
        const auto& record = std::get<Value::Object>(line.data);
        Require(ProjectId(line) == first + static_cast<Integer>(index * design.size())
            && record.at("kind") == Value("military") && record.at("remaining") == Value(orderSerial)
            && record.at("reserve") == Value(reserve) && record.at("key") == design.front(),
            "wrong project, serial or reserve for line " + std::to_string(index));
        Units parts;
        for (const auto& part : std::get<Value::List>(record.at("parts").data))
            parts.push_back(std::get<Value::Object>(part.data).at("key"));
        Require(parts == design, "wrong parts in line " + std::to_string(index) + ": " + DescribeUnits(parts));
        const auto men = std::get<double>(record.at("manpower").data);
        Require(men > 0.0, "missing line manpower");
        total += men * orderSerial;
    }
    return total;
}

inline gui::GuiActionContext Click(const std::string& window, const gui::GuiResolvedWidget& widget,
    const gui::GuiDataRegistry& data)
{
    gui::GuiActionContext event;
    event.windowName = window;
    event.widgetName = widget.definition->name;
    event.action = widget.definition->actions.onClick;
    event.phase = "click";
    Require(!event.action.empty(), "missing click binding: " + event.widgetName);
    if (widget.listSlot)
    {
        event.listName = widget.listName;
        event.listDataBinding = widget.listSlot->dataSource;
        event.listDataSource = data.ResolveDataPath(event.listDataBinding);
        event.listIndex = widget.listIndex;
        event.hasListItemId = true;
        event.listItemId = widget.listItemId;
        Require(event.FindListItem(data) != nullptr, "invalid click source: " + event.listName);
    }
    return event;
}

template<class SelectQueries>
inline bool Check(host::StandaloneSession& session, const std::map<std::string, kernel::EntityId>& countries,
    const presentation::GuiAssetCatalog& guiAssets, const presentation::LocalisationCsvCatalog& localisation,
    const adapter::GuiCommandRouter& commands, const kernel::AlgorithmExecutionPolicy& policy,
    const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening, const SelectQueries& selectQueries,
    const std::shared_ptr<const gui::GuiConditions>& preparedExpressions)
{
    const persistence::RuntimePersistenceService storage;
    const auto& authority = session.Runtime();
    bool passed = false;
    std::string stage = "bind";
    try
    {
        auto copy = authority.Query().ForkWorld(authority.RngSnapshot(), authority.Query().Tick());
        runtime::KernelRuntime engine(copy, session.Catalog(), runtime::WorldEventRetention::DispatchOnly);
        std::vector<presentation_contract::PresentationAsset> assets, startAssets;
        for (const auto& asset : session.PresentationAssets())
        {
            if (asset.kind == "gui_query_binding")
            {
                selectQueries(asset, [](const auto& query) {
                    return query.name == "session.world" || query.name == "start.selected" || query.name == "session.player";
                }, startAssets);
                selectQueries(asset, [](const auto& query) {
                    const auto& name = query.name;
                    return name == "app.idle" || name == "app.world" || name == "app.command" || name == "economy"
                        || name == "production.world" || name == "production.unit_figures" || name == "production.prices"
                        || name == "production.controls" || name == "production.reset" || name == "production.automation"
                        || name == "build_queue" || name == "queue" || name == "production.selection"
                        || name == "production.unit.request" || name == "builder.presentation" || name == "builder.selected_price"
                        || name == "division.maximum" || name == "division.catalog" || name.rfind("division.catalog.", 0) == 0
                        || name.rfind("division.template", 0) == 0 || name == "division.choices" || name == "division.parts"
                        || name == "division.state" || name == "division.cost" || name == "division.order_request";
                }, assets);
            }
            else if (asset.canonicalName == "dillen.assembly.production.text"
                || asset.canonicalName == "dillen.assembly.production.resources"
                || asset.canonicalName == "dillen.assembly.production.list_views") assets.push_back(asset);
        }
        adapter::GuiTextPublisher text;
        adapter::GuiResourcePublisher resources;
        adapter::GuiListPublisher lists;
        std::string message;
        if (!text.Bind(assets, message) || !resources.Bind(assets, message) || !lists.Bind(assets, message))
            throw std::runtime_error(message);
        const auto lookup = [&](std::string_view key) -> std::optional<std::string> {
            const auto* entry = localisation.Find(key);
            if (!entry || !entry->valid) return {};
            return presentation::ExpandLocalisationNewlines(entry->text);
        };
        const auto snapshotField = [&](const runtime::WorldQuerySnapshot& snapshot, kernel::EntityId country,
            const char* type, const char* name) -> Value {
            const auto component = kernel::StableComponentTypeId(type);
            const auto slot = session.Catalog().ResolveComponentFieldSlot(component, 1, name);
            const auto* value = slot ? snapshot.Components().FindField(country, component, *slot) : nullptr;
            Require(value != nullptr, std::string("missing field: ") + type + "." + name);
            return *value;
        };
        const auto field = [&](kernel::EntityId country, const char* type, const char* name) {
            return snapshotField(engine.Query(), country, type, name);
        };
        const auto variables = [&](const char* tag) {
            return field(countries.at(tag), "dillen.script.variables", "variables");
        };
        const auto owner = countries.at("ARG");
        stage = "ARG start.initialize_player";
        {
            auto local = guiAssets.CreateDataStore();
            auto& data = *local.Registry();
            data.SetConditions(preparedExpressions);
            data.Set("start.tag", "ARG");
            adapter::GuiQueryPublisher start;
            if (!start.Bind(startAssets, session.Catalog(), message)) throw std::runtime_error(message);
            const auto refresh = [&] {
                start.Publish(engine.Query(), session.Catalog(), {}, data, policy, {}, &session.StaticDefinitions());
            };
            refresh();
            const auto* selected = start.FindValue("start.selected");
            const auto* country = selected ? std::get_if<kernel::MechanismReference>(&selected->data) : nullptr;
            Require(country && country->value == owner.value && !start.FindValue("session.player"), "wrong opening selection");
            gui::GuiActionContext initialize;
            initialize.action = "start.initialize_player";
            initialize.phase = "click";
            const auto result = commands.Dispatch(initialize, {}, local, start, &engine, commandPolicy);
            Require(result.handled && result.succeeded && result.transaction && *result.transaction,
                "player initialization failed: " + result.message);
            refresh();
            const auto* player = start.FindValue("session.player");
            const auto* active = player ? std::get_if<kernel::MechanismReference>(&player->data) : nullptr;
            Require(active && active->value == owner.value, "wrong initialized player");
        }
        const auto initial = variables("ARG"), peer = variables("BEL");
        const auto queue = field(owner, "dillen.country.projects", "production");
        const auto amounts = field(owner, "dillen.country.stockpiles", "amounts");
        const auto verifyState = [&](const Units& units) {
            auto expected = std::get<Value::Object>(initial.data);
            expected["dillen.assembly.production.division_templates"] = Value(Value::List{Value(Value::Object{
                {"slot", Value(std::int64_t{2})}, {"name", Value("generic_milita")}, {"units", Value(units)}})});
            Require(variables("ARG") == Value(expected) && variables("BEL") == peer, "incorrect country or slot replacement");
            Require(field(owner, "dillen.country.projects", "production") == queue
                && field(owner, "dillen.country.stockpiles", "amounts") == amounts, "template changed queue or stockpiles");
        };
        const Value militia("militia_brigade"), infantry("infantry_brigade");
        const Units original{militia, militia, militia}, edited{infantry, militia, militia};
        const auto& interpreter = guiAssets.Interpreter();
        const std::set<std::string> closed{"dillen.assembly.session.display", "dillen.assembly.production.queries",
            "dillen.assembly.production.controls"};
        auto designer = closed, builder = closed;
        designer.insert({"dillen.assembly.production.figures", "dillen.assembly.production.prices",
            "dillen.assembly.production.division_candidates", "dillen.assembly.production.division_queries"});
        builder.insert({"dillen.assembly.production.figures", "dillen.assembly.production.prices",
            "dillen.assembly.production.builder_candidates"});
        Save saved;
        const auto visit = [&](const std::string& tag, const Units& expected, bool edit, bool theatreOnly = false) {
            stage = tag + (edit ? " edit" : " reload");
            auto local = guiAssets.CreateDataStore();
            auto& data = *local.Registry();
            data.SetConditions(preparedExpressions);
            data.Set("app.panel", "production");
            data.Set("host.ready", true);
            data.Set("host.has_session", true);
            data.Set("host.preview", false);
            data.Set("host.busy", false);
            const auto country = countries.at(tag);
            const runtime::SemanticScopeSubject actor{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                kernel::StableEntityTypeId("dillen.country").value, country.value, {}};
            const adapter::GuiCommandRouter::Subjects subjects{{"player", actor}};
            adapter::GuiQueryPublisher queries;
            if (!queries.Bind(assets, session.Catalog(), message)) throw std::runtime_error(message);
            const auto publish = [&] {
                const auto* active = data.ResolveBool("division.open") ? &designer
                    : data.ResolveBool("production.builder.open") ? &builder : &closed;
                queries.Publish(engine.Query(), session.Catalog(), {{"player", {kernel::QuerySubjectKind::Entity, country.value}}},
                    data, policy, {}, &session.StaticDefinitions(), active);
                for (const auto& [name, result] : queries.Results())
                    if (!result && result.status != runtime::QueryEvaluationStatus::Empty)
                        throw std::runtime_error(name + ": " + result.message);
                Require(data.ResolveBool("app.command") && data.ResolveBool("economy.producer"), "production unavailable");
                text.Publish(data, lookup);
                if (active == &closed) return;
                resources.PublishWithMetadata(data, [&](const std::string& kind, const std::string& name)
                    -> std::optional<adapter::GuiResourcePublisher::Resource> {
                    const auto* sprite = kind == "sprite" ? interpreter.FindSprite(name) : nullptr;
                    if (!sprite || sprite->frameCount <= 0) return {};
                    return adapter::GuiResourcePublisher::Resource{sprite->name, static_cast<std::uint32_t>(sprite->frameCount), {}, {}};
                });
                if (!lists.Publish(data, message)) throw std::runtime_error(message);
            };
            const auto button = [&](const std::string& name, const std::string& window = "division_designer") {
                for (const auto& widget : interpreter.ResolveWindowLayout(window, data.MakeLayoutContext()))
                    if (widget.definition && (widget.definition->type == gui::WidgetType::Button
                        || widget.definition->type == gui::WidgetType::Checkbox)
                        && widget.definition->name == name) return widget;
                throw std::runtime_error("missing button: " + window + "." + name);
            };
            const auto dispatch = [&](const std::string& window, const gui::GuiResolvedWidget& widget, bool blocked = false) {
                const auto event = Click(window, widget, data);
                Require(blocked ? !widget.visible || !widget.enabled : widget.visible && widget.enabled,
                    "unexpected button state: " + window + "." + event.widgetName);
                const auto revision = engine.Query().Revision();
                const auto result = commands.Dispatch(event, subjects, local, queries, &engine, commandPolicy,
                    [&](const std::string& operation, const gui::GuiActionContext&, std::string& error) {
                        if (operation != "refresh") { error = "unexpected host operation: " + operation; return false; }
                        publish();
                        return true;
                    });
                Require(result.handled && result.succeeded != blocked, event.action + ": " + result.message);
                const bool move = event.action.rfind("economy.move_", 0) == 0;
                const bool assign = event.action == "economy.theatre.assign";
                if (assign && edit)
                    Require(result.transaction && result.transaction->effects.commands.empty(),
                        "placeholder headquarters received theatre assignments");
                const bool commit = !blocked && (move || assign || event.widgetName == "save_template" || event.widgetName == "accept");
                Require(commit ? result.transaction && *result.transaction && (move || assign || engine.Query().Revision() > revision)
                               : !result.transaction && engine.Query().Revision() == revision,
                    "unexpected transaction: " + event.action);
            };
            const auto press = [&](const std::string& name) { dispatch("division_designer", button(name)); };
            const auto saveRequest = [&](const Units& units) {
                const auto* request = queries.FindValue("division.template_request");
                Require(request && *request == Value(Value::Object{{"country", Value(tag)}, {"slot", Value(std::int64_t{2})},
                    {"name", Value("generic_milita")}, {"units", Value(units)}}), "incorrect save request");
                return std::get<Value::Object>(request->data);
            };
            const auto select = [&](const Units& units) {
                press("divdesign_button2");
                const auto draft = ReadUnits(data, "division.design");
                const auto parts = ReadUnits(data, "division.parts");
                const bool unpricedPeer = country != owner && data.ResolveText("production.prices.status") == "empty";
                const bool expectsQuote = !unpricedPeer && !units.empty();
                if (data.ResolveNumber("division.preset") != 2 || draft != units || (unpricedPeer ? !parts.empty() : parts != units)
                    || data.ResolveBool("division.state.fits") != !units.empty() || data.ResolveBool("division.cost.available") != expectsQuote)
                {
                    std::string details = "slot 2 expected=" + DescribeUnits(units) + " draft=" + DescribeUnits(draft)
                        + " parts=" + DescribeUnits(parts);
                    for (const auto* key : {"division.preset", "division.state.size", "division.state.fits", "division.serial",
                        "division.maximum", "division.template_request.status", "division.cost.status", "production.builder.branch",
                        "production.prices.message"})
                        details += " " + std::string(key) + "=" + data.ResolveText(key);
                    for (const auto* key : {"division.catalog", "production.unit_figures", "production.prices", "division.choices"})
                    {
                        const auto* rows = data.FindList(key);
                        details += " " + std::string(key) + "=" + (rows ? std::to_string(rows->size()) : "missing")
                            + "/" + data.ResolveText(std::string(key) + ".status");
                    }
                    const auto ready = field(country, "dillen.country.technology", "catalog_ready");
                    const auto levels = field(country, "dillen.country.technology", "source_levels");
                    const auto political = field(country, "dillen.country.political_values", "values");
                    const auto& values = std::get<Value::Object>(political.data);
                    const auto modifiers = values.find("production_modifier_fields");
                    const auto* inputs = modifiers == values.end() ? nullptr : std::get_if<Value::Object>(&modifiers->second.data);
                    for (const auto* key : {"land_build_speed", "unit_recruitment_time"})
                        details += " " + std::string(key) + (inputs && inputs->count(key) ? "=present" : "=missing");
                    throw std::runtime_error(details + " catalog_ready=" + (ready == Value(true) ? "yes" : "no")
                        + " levels_current=" + (levels == field(country, "dillen.country.projects", "levels") ? "yes" : "no"));
                }
                const auto save = button("save_template");
                Require(save.visible && save.enabled && save.definition->actions.onClick == "division.save_template",
                    "save not available for selected template");
                saveRequest(units);
                Units design;
                for (const auto& unit : units) design.push_back(Value(Value::Object{{"key", unit}}));
                const auto* order = queries.FindValue("division.order_request", {}, "design");
                Require(order && *order == Value(design), "production request lost brigade order or duplicates");
            };
            publish();
            if (edit || theatreOnly)
            {
                const auto assign = button("theatres_assign_button", "country_production");
                const auto help = lookup("THEATRE_ASSIGN_TROOPS_DESC");
                Require(help && data.ResolveText("production.theatre.assign_tip") == *help
                    && assign.definition->actions.onClick == "economy.theatre.assign"
                    && !button("theatres_calc_button", "country_production").visible,
                    "production theatre command and help binding");
                dispatch("country_production", assign);
                publish();
                Require(data.ResolveText("app.panel") == "production" && !data.ResolveBool("division.open"),
                    "theatre assignment unexpectedly switched panels");
                std::cout << "ASSEMBLY_PRODUCTION_THEATRE " << tag << " click=ok tooltip=ok" << std::endl;
                if (theatreOnly) return;
            }
            dispatch("country_production", button("build_division_button", "country_production"));
            const auto hidden = button("save_template");
            Require(data.ResolveBool("division.open") && !hidden.visible && !queries.FindValue("division.template_request"),
                "save visible without selection");
            dispatch("division_designer", hidden, true);
            const auto spare = button("divdesign_button12");
            Require(spare.visible && !spare.enabled, "spare slot is selectable");
            dispatch("division_designer", spare, true);
            const auto caption = lookup("generic_milita");
            Require(caption && !caption->empty() && data.ResolveText(button("divdesign_button2").definition->textSource) == *caption,
                "incorrect template caption");
            Require(ReadUnits(data, "division.template_2") == expected, "wrong published template");
            const auto* overridden = queries.FindValue("division.templates", 2, "overridden");
            Require(overridden && *overridden == Value(country == owner && !edit), "wrong country override flag");
            select(expected);
            if (!edit && country != owner) return;

            const auto rowClick = [&](const std::string& window, const std::string& list, const std::string& name,
                const std::string& source, std::uint64_t id) {
                const auto* rows = data.FindList(source);
                Require(rows && data.FindStableListItem(source, id), "missing list item: " + source);
                const auto context = data.MakeLayoutContext();
                const auto layout = gui::BuildGuiListRuntimeLayout(interpreter, window, list, *rows, {}, {}, context);
                int offset = 0;
                for (const auto& item : layout.items)
                    if (item.itemId == id) offset = item.rect.y - layout.viewport.y;
                for (const auto& widget : interpreter.InstantiateListWidgets(window, list, rows->size(), offset, context))
                    if (widget.definition && widget.definition->name == name && widget.listItemId == id && widget.listSlot
                        && data.ResolveDataPath(widget.listSlot->dataSource) == source)
                    {
                        dispatch(window, widget);
                        return;
                    }
                throw std::runtime_error("missing list button: " + list + "." + name);
            };
            if (!edit)
            {
                const auto projects = kernel::StableComponentTypeId("dillen.country.projects");
                const auto queueSlot = session.Catalog().ResolveComponentFieldSlot(projects, 1, "production");
                Require(queueSlot.has_value(), "missing production field");
                const auto lines = [&](const runtime::WorldQuerySnapshot& snapshot) {
                    const auto* value = snapshot.Components().FindField(owner, projects, *queueSlot);
                    Require(value != nullptr, "missing production queue");
                    return std::get<Value::List>(value->data);
                };
                const auto nextId = [&] {
                    return std::get<Integer>(field(owner, "dillen.country.projects", "next_id").data);
                };
                const auto stockpiles = [&] { return field(owner, "dillen.country.stockpiles", "amounts"); };
                const auto manpower = [&](const runtime::WorldQuerySnapshot& snapshot) {
                    const auto amounts = snapshotField(snapshot, owner, "dillen.country.stockpiles", "amounts");
                    return std::get<double>(std::get<Value::Object>(amounts.data).at("manpower").data);
                };
                const auto setManpower = [&](double amount) {
                    const auto type = kernel::StableComponentTypeId("dillen.country.stockpiles");
                    const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, "amounts");
                    Require(slot.has_value(), "missing stockpiles field");
                    auto values = std::get<Value::Object>(stockpiles().data);
                    values["manpower"] = Value(amount);
                    kernel::WorldTransaction setup;
                    setup.commands.push_back(kernel::WorldCommand::SetComponentField(owner, type, *slot, Value(values)));
                    Require(static_cast<bool>(engine.ApplyImmediate(setup, engine.Query().Tick())), "isolated manpower setup");
                    publish();
                };
                const auto orderArguments = [&](const Value::Object& input) {
                    const auto* role = queries.FindValue("production.world");
                    Require(role != nullptr, "missing production world");
                    runtime::SemanticEffectArguments arguments;
                    arguments.subject = actor;
                    arguments.roles.push_back(std::vector<kernel::MechanismReference>{std::get<kernel::MechanismReference>(role->data)});
                    arguments.inputs["request"] = Value(input);
                    return arguments;
                };
                const auto rejectOrder = [&](const char* command, const Value::Object& input,
                    const char* reason = "required Trigger is not satisfied") {
                    const auto arguments = orderArguments(input);
                    const auto revision = engine.Query().Revision();
                    const auto before = lines(engine.Query());
                    const auto balances = stockpiles();
                    const auto first = nextId();
                    const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(command), std::nullopt,
                        arguments, engine.Query().Tick(), commandPolicy);
                    Require(result.status == runtime::SemanticTransactionStatus::EffectsRejected
                        && result.effects.message.find(reason) != std::string::npos
                        && engine.Query().Revision() == revision && lines(engine.Query()) == before
                        && nextId() == first && stockpiles() == balances,
                        std::string("expected atomic rejection: ") + command + " " + result.effects.message);
                };
                const auto templates = variables("ARG");
                const auto peerLines = field(countries.at("BEL"), "dillen.country.projects", "production");
                const auto verifyRows = [&](const Value::List& ordered) {
                    const auto* rows = data.FindList("build_queue");
                    Require(rows && rows->size() == ordered.size(), "wrong published queue size");
                    for (std::size_t index = 0; index < ordered.size(); ++index)
                        Require(rows->items[index].id == static_cast<std::uint64_t>(ProjectId(ordered[index])),
                            "wrong published project at " + std::to_string(index));
                };
                const auto order = [&](const std::string& window, const Units& design, bool reserve) {
                    const bool composite = design.size() > 1;
                    const std::string editor = composite ? "division" : "economy";
                    const std::string quote = composite ? "division.cost" : "builder.selected_price";
                    const auto click = [&](const char* name) { dispatch(window, button(name, window)); };
                    stage = "ARG " + window + " parallel controls";
                    Require(data.ResolveNumber(editor + ".serial") == 1 && data.ResolveNumber(editor + ".parallel") == 1,
                        "wrong initial counts");
                    dispatch(window, button("parallel_minus", window), true);
                    for (Integer count = 1; count < orderSerial; ++count) click("serial_plus");
                    const auto daily = data.ResolveNumber(quote + ".ic");
                    const auto men = data.ResolveNumber(quote + ".total_mp");
                    const auto duration = data.ResolveNumber(quote + ".duration");
                    const auto period = data.ResolveText(quote + ".duration_key");
                    Require(daily > 0 && men > 0 && duration > 0 && !period.empty(), "missing serial quote: " + quote);
                    click("parallell_plus");
                    click("parallel_minus");
                    Require(data.ResolveNumber(editor + ".parallel") == 1 && data.ResolveNumber(editor + ".serial") == orderSerial,
                        "parallel decrement changed serial");
                    click("parallell_plus");
                    Require(data.ResolveNumber(editor + ".parallel") == 2
                        && data.ResolveNumber(composite ? "division.state.parallel" : "builder.presentation.parallel") == 2
                        && std::abs(data.ResolveNumber(quote + ".ic") - 2 * daily) < 1e-6
                        && std::abs(data.ResolveNumber(quote + ".total_mp") - 2 * men) < 1e-6
                        && data.ResolveNumber(quote + ".duration") == duration && data.ResolveText(quote + ".duration_key") == period,
                        "parallel quote must double daily IC and serial manpower, not duration");
                    const auto orderRequest = [&] {
                        const auto* request = queries.FindValue(composite ? "division.order_request" : "production.unit.request");
                        Require(request != nullptr, "missing order request");
                        return std::get<Value::Object>(request->data);
                    };
                    auto input = orderRequest();
                    Require(input.at("serial") == Value(orderSerial) && input.at("parallel") == Value(Integer{2}),
                        "lost order counts");
                    if (!composite)
                        Require(data.ResolveNumber("builder.selected_price.quantity") == orderSerial * 2, "wrong quota quantity");
                    const auto* program = composite ? "dillen.assembly.production::order_division" : "dillen.assembly.production::order_unit";
                    if (composite || reserve)
                    {
                        stage = "ARG " + window + " parallel guards";
                        input["parallel"] = Value(Integer{0});
                        rejectOrder(program, input);
                        input["parallel"] = Value(Integer{100});
                        rejectOrder(program, input);
                        stage = "ARG " + window + " insufficient aggregate manpower";
                        setManpower(1.5 * men);
                        click("parallel_minus");
                        Require(button("accept", window).enabled, "one line should be affordable");
                        click("parallell_plus");
                        dispatch(window, button("accept", window), true);
                        rejectOrder(program, orderRequest());
                        setManpower(1000.0);
                    }
                    stage = "ARG " + window + " published request";
                    const auto before = lines(engine.Query());
                    const auto first = nextId();
                    const auto balance = manpower(engine.Query());
                    const auto revision = engine.Query().Revision();
                    const auto live = orderRequest();
                    Require(live.at("serial") == Value(orderSerial) && live.at("parallel") == Value(Integer{2})
                        && live.at("before_queue") == Value(before) && live.at("before_manpower") == Value(balance)
                        && live.at("expected_id") == Value(first), "stale order request");
                    stage = "ARG " + window + " order projection";
                    runtime::WorldQuerySnapshotHandle projection;
                    const auto result = engine.PreviewContextProgram(kernel::StableContextProgramId(program), std::nullopt,
                        orderArguments(live), commandPolicy, projection);
                    Require(result && projection, std::string(program) + " precondition: " + result.precondition.message
                        + " effects: " + result.effects.message);
                    Require(engine.Query().Revision() == revision && lines(engine.Query()) == before
                        && manpower(engine.Query()) == balance && nextId() == first, "order projection mutated live state");
                    const auto projected = lines(*projection);
                    const auto paid = CheckParallelLines(before, projected, first, design, reserve);
                    const auto previewPaid = balance - manpower(*projection);
                    Require(std::abs(previewPaid - paid) < 1e-6,
                        "preview debit=" + std::to_string(previewPaid) + " queued=" + std::to_string(paid));
                    stage = "ARG " + window + " accept";
                    click("accept");
                    const auto committed = lines(engine.Query());
                    Require(committed == projected && nextId() == first + static_cast<Integer>(2 * design.size()),
                        "committed lines or IDs differ from preview");
                    const auto actualPaid = balance - manpower(engine.Query());
                    Require(std::abs(actualPaid - paid) < 1e-6,
                        "actual debit=" + std::to_string(actualPaid) + " queued=" + std::to_string(paid));
                    Require(!data.ResolveBool(composite ? "division.open" : "production.builder.open")
                        && data.ResolveNumber(editor + ".serial") == 1 && data.ResolveNumber(editor + ".parallel") == 1,
                        "builder did not reset counts");
                    verifyRows(committed);
                };
                order("division_designer", edited, false);
                const auto unit = [&](const char* opener, const std::string& window, const std::string& key, bool reserve) {
                    stage = "ARG select " + key;
                    dispatch("country_production", button(opener, "country_production"));
                    const auto* choices = data.FindList("production.sorted");
                    Require(choices != nullptr, "missing unit picker");
                    std::uint64_t selectedId = 0;
                    for (const auto& row : choices->items)
                        if (const auto* type = std::get_if<std::string>(row.Find("key")); type && *type == key) selectedId = row.id;
                    Require(selectedId != 0, "missing unit choice: " + key);
                    rowClick(window, "queue", "select", "production.sorted", selectedId);
                    if (reserve) dispatch(window, button("as_reserves", window));
                    Require(data.ResolveText("production.selection.key") == key && data.ResolveBool("production.selection.matches")
                        && data.ResolveBool("production.builder.reserve") == reserve, "selection lost: " + key);
                    order(window, Units{Value(key)}, reserve);
                };
                unit("brig_attach", "brigade_builder_window", "militia_brigade", true);
                unit("build_ship_button", "ship_builder_window", "submarine", false);
                unit("build_air_button", "air_builder_window", "interceptor", false);

                stage = "ARG queue guards";
                auto ordered = lines(engine.Query());
                const auto balances = stockpiles();
                const auto next = nextId();
                const auto last = ordered.size() - 1;
                const auto move = [&](const char* widget, std::size_t from, std::size_t to) {
                    stage = std::string("ARG queue ") + widget + " " + std::to_string(from) + " -> " + std::to_string(to);
                    const auto project = ordered.at(from);
                    rowClick("country_production", "build_queue", widget, "build_queue", static_cast<std::uint64_t>(ProjectId(project)));
                    ordered.erase(ordered.begin() + from);
                    ordered.insert(ordered.begin() + to, project);
                    Require(lines(engine.Query()) == ordered && nextId() == next && stockpiles() == balances,
                        "move changed project data, other positions or balances");
                    verifyRows(ordered);
                };
                const auto* request = queries.FindValue("build_queue", static_cast<std::uint64_t>(ProjectId(ordered.back())), "move_first");
                Require(request != nullptr, "missing stable movement request");
                auto invalid = std::get<Value::Object>(request->data);
                invalid["country"] = Value("BEL");
                rejectOrder("dillen.assembly.production::move_production", invalid);
                invalid["country"] = Value(tag);
                invalid["project"] = Value(next);
                rejectOrder("dillen.assembly.production::move_production", invalid, "declared match count");
                invalid["project"] = Value(ProjectId(ordered.back()));
                invalid["move"] = Value("unknown");
                rejectOrder("dillen.assembly.production::move_production", invalid, "declared match count");
                move("max_prio", last - 1, 0);
                move("prio", 0, 0);
                move("non_prio", 0, 1);
                move("max_non_prio", 1, last);
                move("non_prio", last, last);
                move("prio", last, last - 1);
                move("max_prio", last, 0);
                stage = "ARG queue reload";
                Save production;
                Require(storage.Save(engine, production) && storage.Load(engine, production)
                    && lines(engine.Query()) == ordered && nextId() == next && stockpiles() == balances
                    && variables("ARG") == templates && variables("BEL") == peer
                    && field(countries.at("BEL"), "dillen.country.projects", "production") == peerLines,
                    "production persistence or isolation failed");
                publish();
                verifyRows(ordered);
                return;
            }
            const auto remove = [&](std::size_t index) {
                const auto* parts = data.FindList("division.parts");
                Require(parts && index < parts->size(), "missing draft member");
                const auto id = parts->items[index].id;
                const auto size = parts->size();
                rowClick("division_designer", "brigade_queue", "cancel", "division.parts", id);
                const auto* draft = data.FindList("division.design");
                Require(draft && draft->size() == size - 1 && !data.FindStableListItem("division.design", id),
                    "removed wrong brigade instance");
            };
            remove(1);
            const auto* choices = data.FindList("division.sorted");
            Require(choices != nullptr, "missing picker");
            std::uint64_t infantryId = 0;
            for (const auto& row : choices->items)
                if (const auto* key = std::get_if<std::string>(row.Find("key")); key && *key == "infantry_brigade") infantryId = row.id;
            rowClick("brigade_picker", "queue", "select", "division.sorted", infantryId);
            Require(ReadUnits(data, "division.design") == edited && ReadUnits(data, "division.template_2") == original
                && variables("ARG") == initial, "draft edit leaked or lost sort order");
            stage = "ARG command guards";
            const auto request = saveRequest(edited);
            const auto* world = queries.FindValue("production.world");
            Require(world != nullptr, "missing production world role");
            const auto reject = [&](const char* key, const Value& invalid) {
                auto input = request;
                input[key] = invalid;
                runtime::SemanticEffectArguments arguments;
                arguments.subject = actor;
                arguments.roles.push_back(std::vector<kernel::MechanismReference>{std::get<kernel::MechanismReference>(world->data)});
                arguments.inputs["request"] = Value(input);
                const auto revision = engine.Query().Revision();
                const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.assembly.production::set_division_template"),
                    std::nullopt, arguments, engine.Query().Tick(), commandPolicy);
                Require(result.status == runtime::SemanticTransactionStatus::EffectsRejected
                    && result.effects.message.find("required Trigger is not satisfied") != std::string::npos
                    && engine.Query().Revision() == revision && variables("ARG") == initial && variables("BEL") == peer,
                    std::string("expected template guard: ") + key + " " + result.effects.message);
            };
            reject("country", Value("BEL"));
            reject("slot", Value(std::int64_t{12}));
            reject("name", Value("generic_infantry"));
            reject("units", Value(Units{militia, Value("no_such_brigade")}));
            reject("units", Value(Units{militia, Value("destroyer")}));
            stage = "ARG save and reuse";
            press("save_template");
            verifyState(edited);
            Require(ReadUnits(data, "division.template_2") == edited, "save did not refresh template");
            press("divdesign_button1");
            Require(ReadUnits(data, "division.design") == Units{infantry, infantry, infantry}, "changed adjacent slot");
            select(edited);
            Require(storage.Save(engine, saved) && saved != opening, "template save failed");
            stage = "ARG overwrite";
            for (std::size_t count = edited.size(); count; --count) remove(0);
            saveRequest({});
            press("save_template");
            verifyState({});
            press("divdesign_button1");
            select({});
            Require(!button("accept").enabled, "empty template is orderable");
        };
        visit("ARG", original, true);
        stage = "reload";
        Save reread;
        Require(storage.Load(engine, saved) && storage.Save(engine, reread) && reread == saved, "round trip mismatch");
        verifyState(edited);
        visit("BEL", original, false);
        visit("ARG", edited, false);
        visit("JAP", {}, false, true);
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_DIVISION_TEMPLATE_FAILED " << stage << ": " << error.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "ASSEMBLY_DIVISION_TEMPLATE_FAILED " << stage << ": unexpected exception" << std::endl;
    }
    Save unchanged;
    if (!storage.Save(authority, unchanged) || unchanged != opening)
    {
        std::cerr << "ASSEMBLY_DIVISION_TEMPLATE_OPENING_CHANGED" << std::endl;
        return false;
    }
    if (passed) std::cout << "ASSEMBLY_DIVISION_TEMPLATE gui=ok guards=ok overwrite=ok reload=ok isolation=ok opening=unchanged"
        << " parallel=land,naval,air,division queue_moves=ok" << std::endl;
    return passed;
}

}
