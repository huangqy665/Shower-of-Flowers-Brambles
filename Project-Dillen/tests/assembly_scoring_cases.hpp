#pragma once

#include <cmath>
#include <set>
#include "assembly_diplomacy_acceptance.hpp"

namespace dillen::tests::assembly_scoring {

using assembly_diplomacy::Countries;
using assembly_diplomacy::Entity;
using assembly_diplomacy::Require;
using assembly_diplomacy::Scenario;
using assembly_diplomacy::Value;
using Integer = std::int64_t;

inline const Value::Object& Object(const Value& value)
{
    return std::get<Value::Object>(value.data);
}

inline Integer Points(const Value::Object& values, const char* key)
{
    return values.count(key) ? std::get<Integer>(values.at(key).data) : 0;
}

inline std::vector<Entity> Targets(const Scenario& state, Entity actor, const char* name)
{
    const auto& relations = state.engine.Query().Relations();
    std::vector<Entity> result;
    for (const auto link : relations.Outgoing(kernel::StableRelationTypeId(name), actor))
    {
        const auto* edge = relations.Find(link);
        Require(edge != nullptr, name);
        result.push_back(edge->target);
    }
    return result;
}

inline runtime::SemanticTransactionResult Commit(const Scenario& state, const char* program,
    const runtime::SemanticEffectArguments& arguments)
{
    auto& engine = state.engine;
    const auto revision = engine.Query().Revision();
    auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(program), std::nullopt, arguments,
        engine.Query().Tick(), state.commandPolicy);
    Require(result && engine.Query().Revision() > revision,
        std::string(program) + ": " + result.precondition.message + " " + result.effects.message);
    return result;
}

template<class Visit>
inline void InspectStanding(const Scenario& state, Entity pair, const runtime::SemanticTransactionResult& transaction,
    Visit visit)
{
    const auto component = kernel::StableComponentTypeId("dillen.diplomacy.dispatch_window");
    const auto slot = state.engine.Catalog().ResolveComponentFieldSlot(component, 1, "standing");
    Require(slot.has_value(), "standing slot");
    for (const auto& command : transaction.effects.commands)
    {
        const auto* write = std::get_if<kernel::ComponentSetFieldCommand>(&command.payload);
        if (write && write->owner == pair && write->component == component && write->field == *slot)
            visit(Object(write->value.Read()));
    }
}

inline Entity Channel(const Scenario& state, Entity actor, Entity target)
{
    const auto type = kernel::StableEntityTypeId("dillen.diplomacy.dispatch_pair");
    constexpr auto window = "dillen.diplomacy.dispatch_window";
    Entity pair{};
    for (const auto& [entity, record] : state.engine.Query().Entities().All())
    {
        if (record.type != type || state.Field(entity, window, "sender") != Value(state.Reference(actor))
            || state.Field(entity, window, "receiver") != Value(state.Reference(target))) continue;
        Require(!pair.value, "ambiguous rating channel");
        pair = entity;
    }
    Require(pair.value, "missing rating channel");
    return pair;
}

enum class Selection { Default, Custom, Restored };

inline void ChooseAxis(const Scenario& state, Selection selection)
{
    const auto leader = state.countries.at("GER");
    const auto chosen = [&]() {
        const auto& ledger = Object(state.Field(state.world, "dillen.world.victory", "state"));
        return Object(Object(ledger.at("chosen")).at("axis"));
    };
    const auto axis = chosen();
    Require(axis.count("operation_sealion") && axis.count("operation_barbarossa") && !axis.count("axis_turkey")
        && !axis.count("axis_vichy"), "unexpected opening Axis goals");
    if (selection == Selection::Default) return;
    const auto select = [&](Value::List keys) {
        auto arguments = state.Arguments(state.world, {leader});
        arguments.inputs["choices"] = Value(Value::Object{{"faction", Value("axis")}, {"keys", Value(std::move(keys))}});
        Commit(state, "dillen.faction.victory::select", arguments);
    };
    Value::List original, custom;
    for (const auto& entry : axis)
    {
        original.push_back(Value(entry.first));
        if (entry.first != "operation_sealion" && entry.first != "operation_barbarossa") custom.push_back(Value(entry.first));
    }
    custom.push_back(Value("axis_turkey"));
    custom.push_back(Value("axis_vichy"));
    select(std::move(custom));
    Require(chosen().count("axis_turkey") && !chosen().count("operation_sealion"), "custom choices before AI startup");
    if (selection == Selection::Restored)
    {
        select(std::move(original));
        Require(chosen() == axis, "superseded victory choice remained in the ledger");
    }
}

inline const Value::Object& GermanStrategy(const Scenario& state)
{
    return Object(state.Field(state.countries.at("GER"), "dillen.country.ai", "strategy"));
}

inline Integer Antagonism(const Scenario& state, const char* tag)
{
    return Points(Object(GermanStrategy(state).at("antagonists")), tag);
}

inline Entity Province(Integer number)
{
    return kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.map.region"),
        "dillen.map.region_" + std::to_string(number)));
}

inline Integer ClockUnits(const Scenario& state, const char* name)
{
    const auto& catalog = state.engine.Catalog();
    const auto& reference = std::get<kernel::MechanismReference>(state.Field(state.world, "dillen.world.clock", "calendar").data);
    const kernel::StaticDefinitionId calendar{reference.value};
    const auto slot = catalog.ResolveStaticDefinitionFieldSlot(calendar, name);
    const auto* units = slot ? catalog.FindStaticDefinitionValue(calendar, *slot) : nullptr;
    Require(units && std::get<Integer>(units->data) > 0, name);
    return std::get<Integer>(units->data);
}

inline void CheckControllers(const Scenario& state)
{
    auto& engine = state.engine;
    const auto& catalog = engine.Catalog();
    const auto definition = kernel::StableStaticDefinitionId(kernel::StableStaticDefinitionTypeId("dillen.faction.aim"),
        "dillen.faction.aim.axis.axis_turkey");
    const auto slot = catalog.ResolveStaticDefinitionFieldSlot(definition, "controllers");
    const auto* sites = slot ? catalog.FindStaticDefinitionValue(definition, *slot) : nullptr;
    Require(sites && std::get<Value::List>(sites->data).size() == 4, "axis_turkey controller scopes");
    const auto germany = state.countries.at("GER"), turkey = state.countries.at("TUR"), sweden = state.countries.at("SWE");
    const auto transfer = [&](Entity prior, Entity current) {
        for (const auto& site : std::get<Value::List>(sites->data))
        {
            const auto province = Province(std::get<Integer>(site.data));
            Require(state.Linked(prior, "dillen.country.controls_region", province), "unexpected victory controller");
            state.Apply("dillen.military.actor.country.controller::assign", province, {current});
            Require(state.Linked(current, "dillen.country.controls_region", province)
                && state.Linked(turkey, "dillen.country.owns_region", province), "control transfer changed ownership");
        }
    };
    const auto hour = [&]() { return std::get<Integer>(Object(GermanStrategy(state).at("basis")).at("hour").data); };
    const auto initialHour = hour();
    const auto start = engine.Query().Tick();
    const auto day = ClockUnits(state, "units_per_day"), tick = ClockUnits(state, "units_per_tick");
    const auto review = [&](Integer days) {
        Require((days * day) % tick == 0, "strategy review not on a tick boundary");
        const auto at = start + static_cast<std::uint64_t>(days * day / tick);
        const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.ai.lua.strategy::ratings"),
            std::nullopt, state.Arguments(state.world, {}), at, state.commandPolicy);
        Require(result && hour() == initialHour + days * day, "strategy review: " + result.effects.message);
        for (const auto* tag : {"TUR", "SWE"})
            Require(state.Standing(germany, state.countries.at(tag)).at("antagonism") == Value(Antagonism(state, tag)),
                std::string("stale dispatch rating for ") + tag);
    };
    const auto turkeyBefore = Antagonism(state, "TUR"), swedenBefore = Antagonism(state, "SWE");
    transfer(turkey, sweden);
    review(10);
    const auto occupied = Antagonism(state, "SWE");
    Require(occupied > swedenBefore && Antagonism(state, "TUR") < turkeyBefore,
        "victory hostility stayed with the owner rather than the controller");
    transfer(sweden, germany);
    review(20);
    Require(Antagonism(state, "SWE") < occupied && Antagonism(state, "TUR") < turkeyBefore
        && !Object(GermanStrategy(state).at("antagonists")).count("GER"), "satisfied goals retained obsolete hostility");
    std::cout << "ASSEMBLY_SCORING_CONTROL SWE=" << swedenBefore << "/" << occupied << "/"
        << Antagonism(state, "SWE") << std::endl;
}

inline void CheckDelegation(const Scenario& state)
{
    const auto germany = state.countries.at("GER"), turkey = state.countries.at("TUR");
    const auto channel = Channel(state, germany, turkey);
    const auto original = state.Standing(germany, turkey);
    Require(original.at("antagonism") == Value(Antagonism(state, "TUR")), "player opening projection");
    const auto delegate = [&](const char* command) {
        auto arguments = state.Arguments(germany, {});
        arguments.inputs["mode"] = Value(Integer{1});
        Commit(state, command, arguments);
    };
    const auto rate = [&](bool production) {
        auto missing = original;
        missing.erase("antagonism");
        kernel::WorldTransaction setup;
        state.TradeField(setup, channel, "dillen.diplomacy.dispatch_window", "standing", Value(missing));
        Require(static_cast<bool>(state.engine.ApplyImmediate(setup, state.engine.Query().Tick())), "uncached standing");
        const auto result = Commit(state, "dillen.diplomacy.offer_ai::strategy_pair", state.Arguments(germany, {turkey}));
        Integer victoryPoints = 0;
        bool ratingPeers = false;
        InspectStanding(state, channel, result, [&](const Value::Object& row) {
            if (row.count("rank_pending") && !Object(row.at("rank_pending")).empty()) ratingPeers = true;
            if (!ratingPeers && row.count("rank_top"))
                victoryPoints = std::max(victoryPoints, Points(Object(row.at("rank_top")), "TUR"));
        });
        const auto after = state.Standing(germany, turkey);
        const auto score = std::get<Integer>(after.at("antagonism").data);
        missing["antagonism"] = Value(score);
        missing["inbox_antagonism"] = Value(true);
        Require(after == missing && victoryPoints == (production ? 4 * 200 : 0),
            "victory controller contribution or transient ranking cleanup");
        return score;
    };
    delegate("dillen.ai.control::diplomacy");
    const auto manual = rate(false);
    delegate("dillen.ai.control::production");
    const auto automated = rate(true);
    Require(automated > manual, "production delegation did not enable the selected controller goals");
    std::cout << "ASSEMBLY_SCORING_DELEGATION manual=" << manual << " automated=" << automated << std::endl;
}

inline Integer Strength(const Scenario& state, Entity country)
{
    Integer total = 0;
    for (const auto node : Targets(state, country, "dillen.country.force_node"))
    {
        const auto& kind = state.Field(node, "dillen.force.node", "kind");
        if (kind == Value("regiment") || kind == Value("wing") || kind == Value("ship"))
            total += std::llround(std::get<double>(state.Field(node, "dillen.force.military", "strength").data) * 1000);
    }
    return total;
}

inline void CheckRadar(const Scenario& state)
{
    constexpr auto controls = "dillen.country.controls_region";
    constexpr auto receipt = "dillen.diplomacy.white_peace_state";
    constexpr auto intelligence = "dillen.force.intelligence";
    constexpr auto clock = "dillen.world.clock";
    const auto china = state.countries.at("CHI"), observer = state.countries.at("CHC");
    const auto channel = Channel(state, observer, china);
    const auto standing = state.Standing(observer, china);
    for (const auto* key : {"intel_factor_milli", "own_strength_milli", "perceived_strength_milli"})
        Require(!standing.count(key), std::string("precomputed peace input: ") + key);
    const auto station = Province(4517), sector = Province(5383);
    Require(state.Linked(observer, controls, station) && state.Linked(china, controls, sector), "radar geography");
    const auto& catalog = state.engine.Catalog();
    const auto expires = std::get<Integer>(state.Field(state.world, clock, "origin_units").data) / ClockUnits(state, "units_per_day") + 1;

    kernel::WorldTransaction setup;
    for (const auto actor : {china, observer})
    {
        const auto owned = Targets(state, actor, "dillen.country.owns_region");
        Require(!owned.empty() && std::all_of(owned.begin(), owned.end(), [&](Entity region) {
            return state.Linked(actor, controls, region);
        }), "peace fixture requires intact territories");
        Require(state.Field(actor, "dillen.country.daily", "surrender_progress") == Value(0.0), "opening surrender progress");
        if (state.Field(actor, "dillen.country.daily", "surrender_known") == Value(false))
            state.TradeField(setup, actor, "dillen.country.daily", "surrender_known", Value(true));
    }
    auto placement = Object(state.Field(observer, "dillen.country.political_pools", "spy_placement"));
    auto foreign = placement.count("foreign_by_tag") ? Object(placement.at("foreign_by_tag")) : Value::Object{};
    auto spies = foreign.count("CHI") ? Object(foreign.at("CHI")) : Value::Object{};
    spies["level_milli"] = Value(Integer{4000});
    Value::List shares{Value(Integer{1000})};
    while (shares.size() < 9) shares.push_back(Value(Integer{0}));
    spies["shares_milli"] = Value(std::move(shares));
    foreign["CHI"] = Value(std::move(spies));
    placement["foreign_by_tag"] = Value(std::move(foreign));
    state.TradeField(setup, observer, "dillen.country.political_pools", "spy_placement", Value(std::move(placement)));

    std::set<Entity> reported;
    std::uint64_t formations = 0;
    for (const auto unit : Targets(state, china, "dillen.country.force_node"))
    {
        const auto& kind = std::get<std::string>(state.Field(unit, "dillen.force.node", "kind").data);
        if (kind != "theatre" && kind != "armygroup" && kind != "army" && kind != "corps"
            && kind != "division" && kind != "air" && kind != "navy") continue;
        ++formations;
        const auto location = state.Target(unit, "dillen.force.location");
        if (location == sector || !reported.insert(location).second) continue;
        auto reports = Object(state.Field(unit, intelligence, "observations"));
        reports["CHC"] = Value(Value::Object{{"observer", Value(state.Reference(observer))}, {"level", Value(Integer{2})},
            {"expires_day", Value(expires)}});
        state.TradeField(setup, unit, intelligence, "observations", Value(std::move(reports)));
    }
    Require(static_cast<bool>(state.engine.ApplyImmediate(setup, state.engine.Query().Tick())), "peace intelligence inputs");
    Entity conflict{};
    const auto& graph = state.engine.Query().Relations();
    for (const auto edge : graph.Incoming(kernel::StableRelationTypeId("dillen.war.attacker"), china))
    {
        const auto* record = graph.Find(edge);
        Require(record != nullptr, "war participant");
        if (!state.Linked(record->source, "dillen.war.defender", observer)) continue;
        Require(!conflict.value, "parallel civil wars");
        conflict = record->source;
    }
    Require(conflict.value, "Chinese civil war");
    state.Apply("dillen.assembly.diplomacy::send_white_peace", china, {observer, conflict});
    Entity offer{};
    for (const auto& [entity, record] : state.engine.Query().Entities().All())
    {
        if (record.type != kernel::StableEntityTypeId("dillen.diplomacy.white_peace")
            || state.Field(entity, receipt, "status") != Value("pending")
            || state.Field(entity, receipt, "war") != Value(state.Reference(conflict))) continue;
        Require(!offer.value, "multiple white peace proposals");
        offer = entity;
    }
    Require(offer.value, "missing white peace proposal");
    state.Predicate("dillen.diplomacy.white_peace::respond", "can_accept", observer, {china, conflict, offer}, true);
    const auto test = [&](Integer level, bool listening, bool encrypted, bool reached) {
        auto copy = state.engine.Query().ForkWorld(state.engine.RngSnapshot(), state.engine.Query().Tick());
        runtime::KernelRuntime sandbox(copy, catalog, runtime::WorldEventRetention::DispatchOnly);
        const Scenario replay{sandbox, state.policy, state.countries, state.world, state.commandPolicy};
        kernel::WorldTransaction radar;
        auto buildings = Object(replay.Field(station, "dillen.map.buildings", "levels"));
        buildings["radar_station"] = Value(level);
        replay.TradeField(radar, station, "dillen.map.buildings", "levels", Value(std::move(buildings)));
        auto flags = Object(replay.Field(observer, "dillen.country.technology", "flags"));
        flags["listening_station"] = Value(listening);
        replay.TradeField(radar, observer, "dillen.country.technology", "flags", Value(std::move(flags)));
        if (encrypted)
        {
            auto scalars = Object(replay.Field(china, "dillen.country.technology", "scalars"));
            scalars["encryption"] = Value(0.1);
            replay.TradeField(radar, china, "dillen.country.technology", "scalars", Value(std::move(scalars)));
        }
        Require(static_cast<bool>(sandbox.ApplyImmediate(radar, sandbox.Query().Tick())), "radar inputs");
        const auto stream = kernel::StableRngStreamId("dillen.ai.diplomacy");
        const auto& initial = sandbox.RngSnapshot();
        const auto* before = initial.Find(stream);
        Require(before != nullptr, "diplomacy stream not initialized");
        const auto draws = before->drawCount;
        const auto roll = initial.Preview(stream, formations + 1) % 100;
        const auto decision = Commit(replay, "dillen.diplomacy.offer_ai::special_inbox", replay.Arguments(observer, {}));
        Integer hidden = -1, radio = 0;
        bool sighted = false;
        InspectStanding(replay, channel, decision, [&](const Value::Object& row) {
            if (!row.count("concealed_milli")) return;
            hidden = Points(row, "concealed_milli");
            radio = std::max(radio, Points(row, "radar_radio"));
            sighted = sighted || Points(row, "radar_sighted") == 1;
        });
        Require(hidden >= 0 && (hidden == 0) == reached && sighted == reached && radio == (listening ? 2000 : 0),
            "radar range or HQ radio: level=" + std::to_string(level) + " encrypted=" + std::to_string(encrypted)
                + " concealed=" + std::to_string(hidden)
                + " radio=" + std::to_string(radio));
        Require(replay.Standing(observer, china) == standing, "temporary detection data escaped the offer");
        const auto& status = replay.Field(offer, receipt, "status");
        Require(status == Value("accepted") || status == Value("rejected"), "unanswered peace offer");
        if (reached)
        {
            const double own = static_cast<float>(Strength(state, observer) / 1000.0);
            const double seen = static_cast<float>(Strength(state, china) / 1000.0);
            Require(own > 0 && seen > 0 && Targets(state, china, controls).size() >= 2 * Targets(state, observer, controls).size(),
                "invalid opening strength or territory ratio");
            const auto score = std::nearbyint((own / seen - 0.5) * 100 + 100
                + (Points(standing, "friendliness") - Points(standing, "antagonism")) / 2.0);
            Require(status == Value(score > 30 && roll < score ? "accepted" : "rejected")
                && sandbox.RngSnapshot().Find(stream)->drawCount - draws == formations + 1 + (score > 30),
                "fully detected peace score or diplomacy draws");
        }
        return hidden;
    };
    const auto disabled = test(3, false, false, false);
    const auto outside = test(2, true, false, false);
    const auto encrypted = test(3, true, true, false);
    const auto inside = test(3, true, false, true);
    Require(disabled == outside && disabled == encrypted, "unusable radar changed concealed strength");
    std::cout << "ASSEMBLY_SCORING_RADAR station=4517 sector=5383 concealed=" << disabled << "/" << outside
        << "/" << encrypted << "/" << inside << std::endl;
}

inline bool Check(const runtime::KernelRuntime& authority, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy)
{
    try
    {
        const auto run = [&](const char* player, Selection selection, const auto& inspect) {
            auto copy = authority.Query().ForkWorld(authority.RngSnapshot(), authority.Query().Tick());
            runtime::KernelRuntime sandbox(copy, authority.Catalog(), runtime::WorldEventRetention::DispatchOnly);
            const Scenario state{sandbox, policy, countries, Entity{worldId}, commandPolicy};
            ChooseAxis(state, selection);
            if (countries.at(player) != countries.at("GER"))
                for (const auto* tag : {"TUR", "SWE"})
                    state.Apply("dillen.diplomacy.channels::open", countries.at("GER"), {countries.at(tag), state.world});
            state.Apply("dillen.ai.session::initialize", state.world, {countries.at(player)});
            inspect(state);
        };
        Value::Object original;
        Integer selected = 0;
        run("CHI", Selection::Default, [&](const Scenario& state) {
            original = GermanStrategy(state);
        });
        run("CHI", Selection::Custom, [&](const Scenario& state) {
            const auto baseline = Points(Object(original.at("antagonists")), "TUR");
            selected = Antagonism(state, "TUR");
            const auto view = state.Standing(countries.at("GER"), countries.at("TUR"));
            Require(GermanStrategy(state).at("conquer") == original.at("conquer"),
                "controller faction conditions were converted to territorial conquest scores");
            Require(selected > baseline && view.at("antagonism") == Value(selected),
                "selected Turkish controller goals did not reach the German AI strategy and dispatch window");
            std::cout << "ASSEMBLY_SCORING_STRATEGY default=" << baseline << " selected=" << selected << std::endl;
            CheckControllers(state);
        });
        run("CHI", Selection::Restored, [&](const Scenario& state) {
            const auto view = state.Standing(countries.at("GER"), countries.at("TUR"));
            Require(GermanStrategy(state).at("antagonists") == original.at("antagonists")
                && GermanStrategy(state).at("conquer") == original.at("conquer")
                && view.at("antagonism") == Value(Points(Object(original.at("antagonists")), "TUR")),
                "revoked lobby choices reached the opening ratings");
            std::cout << "ASSEMBLY_SCORING_REVOKED restored=ok" << std::endl;
            CheckRadar(state);
        });
        run("GER", Selection::Custom, [&](const Scenario& state) {
            Require(Antagonism(state, "TUR") < selected, "manual production counted victory objectives");
            CheckDelegation(state);
        });
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_SCORING_FAILED " << error.what() << std::endl;
        return false;
    }
}

}
