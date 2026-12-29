#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "assembly_service_movement_acceptance.hpp"
#include "fixed_point.hpp"

namespace dillen::tests::assembly_raid {

using assembly_service::Deployment;
using assembly_service::Entity;
using assembly_service::Integer;
using assembly_service::Require;
using assembly_service::Scenario;
using assembly_service::Value;
using Object = Value::Object;
using List = Value::List;
using Reference = kernel::MechanismReference;
using Countries = std::map<std::string, Entity>;
using Save = std::vector<std::uint8_t>;

template<typename Type>
inline const Type& Read(const Object& row, const char* key)
{
    const auto* value = row.get(key);
    const auto* result = value ? std::get_if<Type>(&value->data) : nullptr;
    Require(result != nullptr, std::string("missing or mistyped ") + key);
    return *result;
}

inline Integer Number(const Object& row, const char* key)
{
    return Read<Integer>(row, key);
}

inline Integer Rounded(Integer milli)
{
    const auto whole = milli / 1000;
    return whole + (milli % 1000 > 500 || (milli % 1000 == 500 && whole % 2));
}

struct Cases
{
    const Scenario& state;
    Entity world;
    Entity attacker;
    Entity owner;
    Entity raider{};
    Entity patrol{};
    Integer guardedRoute = -1;
    Entity sea{};
    static constexpr const char* convoys = "dillen.country.convoys";
    static constexpr const char* strategic = "dillen.country.strategic";
    static constexpr const char* production = "dillen.country.production";
    static constexpr const char* node = "dillen.force.node";
    static constexpr const char* mission = Scenario::mission;
    static constexpr const char* navalOrder = "dillen.force.missions::naval_order";
    static constexpr const char* lifecycle = "dillen.force.sea_air_lifecycle::advance";

    Integer Now() const
    {
        return state.Field<Integer>(world, "dillen.world.clock", "origin_units")
            + static_cast<Integer>(state.engine.Query().Tick()) - state.Field<Integer>(world, "dillen.world.clock", "origin_tick");
    }

    void At(Integer units) const
    {
        const auto delta = units - Now();
        Require(delta >= 0, "backwards raid clock");
        if (!delta) return;
        const auto tick = state.engine.Query().Tick() + static_cast<std::uint64_t>(delta);
        Require(state.engine.ApplyImmediate(kernel::WorldTransaction{}, tick) && Now() == units, "advance calendar");
    }

    void Invoke(const char* name, Entity subject) const
    {
        const auto result = state.engine.ApplyContextProgram(kernel::StableContextProgramId(name), std::nullopt,
            state.Arguments(subject, {}), state.engine.Query().Tick(), state.commandPolicy);
        Require(static_cast<bool>(result), std::string(name) + " at " + std::to_string(Now()) + " status="
            + std::to_string(static_cast<int>(result.status)) + " " + result.precondition.message + " " + result.effects.message);
    }

    const List& Routes() const { return state.Field<List>(owner, convoys, "routes"); }
    const List& Events() const { return state.Field<List>(owner, strategic, "events"); }
    const Object& Station() const { return state.Field<Object>(raider, mission, "station"); }
    const Object& Receipt() const { return state.Field<Object>(owner, convoys, "last_settlement"); }
    Integer Sequence() const { return state.Field<Integer>(owner, convoys, "last_settlement_sequence"); }
    Integer Impact() const { return state.Field<Integer>(owner, strategic, "convoy_impact_milli"); }

    Deployment Fleet(Entity country) const
    {
        Deployment best;
        double power = 0;
        for (const auto unit : state.Related(country, "dillen.country.force_node"))
        {
            if (state.Field<std::string>(unit, node, "kind") != "navy"
                || state.Field<std::string>(unit, Scenario::movement, "status") != "idle"
                || state.Field<bool>(unit, mission, "enabled") || !state.Related(unit, "dillen.battle.member", true).empty()
                || !state.Related(unit, "dillen.force.carried_by", true).empty()) continue;
            const auto sites = state.Related(unit, Scenario::location);
            if (sites.size() != 1) continue;
            Deployment choice{country, unit, sites.front()};
            double attack = 0;
            double detection = 0;
            for (const auto member : state.Related(unit, "dillen.force.parent", true))
            {
                if (state.Field<std::string>(member, node, "kind") != "ship") continue;
                const auto& model = Read<Reference>(state.Field<Object>(member, node, "values"), "type");
                const auto* fire = state.DefinitionField(model, "convoy_attack");
                const auto* spot = state.DefinitionField(model, "surface_detection");
                if (fire) attack += std::get<double>(fire->data);
                if (spot) detection = std::max(detection, std::get<double>(spot->data));
                const auto& actual = state.Field<Object>(member, Scenario::transport, "actual");
                if (!actual.get("range")) { attack = 0; break; }
                const auto range = Read<double>(actual, "range");
                choice.range = choice.range ? std::min(choice.range, range) : range;
            }
            if (attack <= power || detection < 1 || choice.range <= 0
                || !state.Predicate("dillen.force.movement::fleet_ready", state.Arguments(unit, {country}))) continue;
            best = choice;
            power = attack;
        }
        Require(power > 0, "no ready fleet with convoy attack and detection for "
            + state.Field<std::string>(country, "dillen.country.identity", "source_tag"));
        return best;
    }

    Entity NearestBase(const Deployment& fleet, Entity zone) const
    {
        Entity port{};
        double reach = fleet.range / 4.0;
        for (const auto site : state.Related(fleet.country, Scenario::control))
        {
            if (!state.Field<bool>(site, Scenario::geography, "has_position") || !state.Built(site, "naval_base")
                || state.Related(site, "dillen.map.port_sea").empty()) continue;
            const auto distance = state.Distance(site, zone);
            if (distance > reach) continue;
            port = site;
            reach = distance;
        }
        return port;
    }

    void Position(kernel::WorldTransaction& setup, Entity fleet, Entity port) const
    {
        const auto link = [&](Entity subject, const char* name, Entity target) {
            const auto kind = kernel::StableRelationTypeId(name);
            const auto existing = state.Related(subject, name);
            if (existing == std::vector<Entity>{target}) return;
            for (const auto previous : existing)
                setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(kind, subject, previous)));
            setup.commands.push_back(kernel::WorldCommand::AddRelation(kind, subject, target));
        };
        link(fleet, Scenario::base, port);
        link(fleet, Scenario::location, sea);
        for (const auto member : state.Related(fleet, "dillen.force.parent", true))
        {
            link(member, Scenario::location, sea);
            for (const auto wing : state.Related(member, "dillen.force.parent", true))
                link(wing, Scenario::location, sea);
        }
    }

    runtime::SemanticEffectArguments Order(const Deployment& fleet, const char* kind, std::optional<Integer> route = std::nullopt) const
    {
        auto args = state.Arguments(fleet.unit, {fleet.country, sea});
        Object request{{"kind", Value(kind)}, {"province", Value(state.Field<Integer>(sea, Scenario::geography, "source_id"))},
            {"stance", Value(Integer{0})}, {"priority", Value(Integer{1})}};
        if (route) request["convoy"] = Value(*route);
        args.inputs.emplace("request", Value(std::move(request)));
        return args;
    }

    void Issue(const Deployment& fleet, const char* kind, std::optional<Integer> route = std::nullopt) const
    {
        const auto args = Order(fleet, kind, route);
        state.Predicate(navalOrder, args, true);
        state.Apply(navalOrder, args);
        Require(state.Field<bool>(fleet.unit, mission, "enabled") && state.Field<std::string>(fleet.unit, mission, "mode") == kind
            && state.Field<std::string>(fleet.unit, mission, "phase") == "cruise"
            && state.Field<Reference>(fleet.unit, mission, "issuer") == state.Reference(fleet.country)
            && state.Field<Reference>(fleet.unit, mission, "outbound") == state.Reference(sea), std::string("order ") + kind);
        if (route) Require(Number(state.Field<Object>(fleet.unit, mission, "station"), "convoy") == *route, "escort route");
    }

    void Prepare(const Countries& countries)
    {
        state.CheckClock(world);
        const auto* day = state.DefinitionField(state.Field<Reference>(world, "dillen.world.clock", "calendar"), "units_per_day");
        Require(day && *day == Value(Integer{24}), "expected 24 hours per day");
        std::size_t count = 0;
        for (const auto& entry : countries) count += state.Field<List>(entry.second, convoys, "routes").size();
        Require(state.Field<bool>(owner, strategic, "native_stream") && state.Field<bool>(owner, strategic, "events_initialized")
            && state.Field<bool>(owner, "dillen.country.daily", "capacity_known") && Events().empty() && Impact() == 0
            && Sequence() == 0 && state.Field<Integer>(owner, strategic, "last_sequence") == 0, "JAP opening statistics");
        std::map<Entity, std::vector<Integer>> lanes;
        std::map<Entity, Integer> patrols;
        for (const auto& entry : Routes())
        {
            const auto& route = std::get<Object>(entry.data);
            if (!Number(route, "ships") || !Number(route, "escorts")) continue;
            Require(Number(route, "created_year") == 1936 && Number(route, "created_month") == 1
                && Number(route, "created_day") == 1 && (!route.get("last_attack_units") || Number(route, "last_attack_units") < 0),
                "expected untouched 1936 route");
            const auto& path = Read<List>(route, "sea_path");
            for (const auto& leg : path)
            {
                const Entity zone{std::get<Reference>(leg.data).value};
                lanes[zone].push_back(Number(route, "id"));
                if (path.size() > 1) patrols.emplace(zone, Number(route, "id"));
            }
        }
        Require(!lanes.empty(), "no commissioned, escorted JAP routes; world routes=" + std::to_string(count));
        std::vector<Entity> zones;
        for (const auto& patrolRoute : patrols) zones.push_back(patrolRoute.first);
        std::stable_sort(zones.begin(), zones.end(), [&](Entity left, Entity right) {
            return lanes.at(left).size() > lanes.at(right).size();
        });
        const auto fleet = Fleet(attacker);
        const auto escort = Fleet(owner);
        raider = fleet.unit;
        bool atWar = false;
        for (const auto zone : zones)
        {
            if (lanes.at(zone).size() < 2) break;
            const auto base = NearestBase(fleet, zone);
            const auto home = NearestBase(escort, zone);
            if (!base.value || !home.value) continue;
            sea = zone;
            kernel::WorldTransaction setup;
            Position(setup, raider, base);
            Position(setup, escort.unit, home);
            if (!atWar)
            {
                state.CommitContact(setup, world, attacker, owner);
                atWar = true;
            }
            else Require(static_cast<bool>(state.engine.ApplyImmediate(setup, state.engine.Query().Tick())), "fleet positioning");
            const auto route = patrols.at(zone);
            if (!state.Predicate(navalOrder, Order(fleet, "convoy_raid"))
                || !state.Predicate(navalOrder, Order(escort, "convoy_escort", route))) continue;
            std::cout << "ASSEMBLY_RAID_START routes=" << count << " JAP=" << Routes().size() << " lanes=" << lanes.at(zone).size()
                << " sea=" << state.Field<Integer>(sea, Scenario::geography, "source_id") << " ENG=" << raider.value
                << " escort=" << escort.unit.value << " route=" << route << std::endl;
            state.Predicate(navalOrder, Order(escort, "convoy_escort", -1), false);
            patrol = escort.unit;
            guardedRoute = route;
            Issue(escort, "convoy_escort", route);
            Issue(fleet, "convoy_raid");
            CheckRequirements();
            return;
        }
        throw std::runtime_error("no reachable defended crossing; zones=" + std::to_string(zones.size())
            + " war=" + std::to_string(atWar) + " range=" + std::to_string(fleet.range));
    }

    void CheckRequirements() const
    {
        auto expected = Routes();
        for (auto& entry : expected.MutableItems())
        {
            auto& route = std::get<Object>(entry.data);
            const auto ships = Number(route, "ships");
            Integer wanted = ships / 2 + 1 + (ships < Number(route, "required_ships") ? 3 : 0) + (ships > 10 ? 4 : 0);
            if (route.get("last_attack_units") && Number(route, "last_attack_units") >= 0)
            {
                const auto days = Now() / 24 - Number(route, "last_attack_units") / 24;
                wanted += days < 3 ? 5 : days < 7 ? 3 : days < 15 ? 1 : 0;
            }
            route["required_escorts"] = Value(wanted);
            route["escort_requirements_units"] = Value(Now());
        }
        Invoke("dillen.country.convoys.statistics::escorts", owner);
        Require(Routes() == expected, "escort requirements or collateral changes at " + std::to_string(Now()));
    }

    static double StoredDecimal(Integer milli)
    {
        constexpr Integer scale = kernel::kDecimalInternalScale / 1000;
        static_assert(kernel::kDecimalInternalScale % 1000 == 0 && scale > 0);
        double stored = 0.0;
        Require(milli >= std::numeric_limits<Integer>::min() / scale && milli <= std::numeric_limits<Integer>::max() / scale
            && kernel::InternalToStorage(milli * scale, stored), "unrepresentable strategic milli=" + std::to_string(milli));
        return stored;
    }

    std::string ImpactTrace(Integer expected) const
    {
        const auto& political = state.Field<Object>(owner, "dillen.country.political_values", "values");
        const auto& event = state.Field<Object>(owner, strategic, "last_event");
        return " units=" + std::to_string(Now()) + " expected_impact_milli=" + std::to_string(expected)
            + " actual_impact_milli=" + std::to_string(Impact()) + " stored_projection=" + std::to_string(StoredDecimal(expected))
            + " political=" + Scenario::Describe(political.get("strat_convoy_impact"))
            + " last_amount=" + Scenario::Describe(event.get("amount"))
            + " last_amount_milli=" + Scenario::Describe(event.get("amount_milli"))
            + " retained=" + std::to_string(Events().size());
    }

    void CheckImpact(Integer expected) const
    {
        const auto& political = state.Field<Object>(owner, "dillen.country.political_values", "values");
        Require(expected >= -2000 && expected <= 2000 && Impact() == expected
            && Read<double>(political, "strat_convoy_impact") == StoredDecimal(expected),
            "convoy impact" + ImpactTrace(expected));
    }

    Entity Encounter() const
    {
        Entity found{};
        for (const auto candidate : state.Related(raider, "dillen.battle.attacker", true))
        {
            const auto* stamp = state.FindField(candidate, "dillen.battle.sea_air", "recorded_units");
            if (!stamp || *stamp != Value(Now())) continue;
            Require(!found.value, "multiple battles in one patrol hour");
            found = candidate;
        }
        return found;
    }

    void CheckBattle(const Object& report) const
    {
        const auto battle = Encounter();
        Require(battle.value != 0, "missing battle for settlement");
        const auto* combat = "dillen.battle.sea_air";
        const auto& frame = state.Field<Object>(battle, combat, "frame");
        Require(state.Field<std::string>(battle, "dillen.battle.state", "status") == "sea_air_complete"
            && state.Field<std::string>(battle, combat, "reason") == "convoy_raid_ended"
            && state.Field<Integer>(battle, "dillen.battle.state", "hours") == 5
            && state.Field<Integer>(battle, combat, "recorded_units") == Now()
            && state.Field<Reference>(battle, combat, "attacker_owner") == state.Reference(attacker)
            && state.Field<Reference>(battle, combat, "defender_owner") == state.Reference(owner)
            && state.Related(battle, "dillen.battle.attacker") == std::vector<Entity>{raider}
            && state.Related(battle, "dillen.battle.field") == std::vector<Entity>{sea}, "naval battle provenance");
        Require(Read<bool>(frame, "is_convoy") && Read<std::string>(frame, "order") == "convoy_raid"
            && Read<List>(frame, "reports") == List{Value(report)}
            && Read<std::string>(report, "owner") == "JAP" && Read<bool>(report, "fought") && !Read<bool>(report, "beaten")
            && Read<std::string>(report, "combat") == "naval_combat" && Number(report, "rounds") == 5
            && !Read<Object>(report, "losses").empty() && Number(report, "convoy_loss_raw") > 0, "raid battle report");
        Require(std::llround(state.Field<double>(battle, "dillen.battle.resolution", "defender_actual_loss") * 1000)
            == Number(report, "convoy_loss_raw"), "battle strength loss");
        if (Number(Receipt(), "escorts_before") == 0) return;
        const auto& levels = state.Field<Object>(owner, "dillen.country.projects", "levels");
        Integer armour = 0;
        for (const auto key : {"smallnaval_armour", "destroyer_armour"})
            if (levels.get(key)) armour += Number(levels, key);
        Require(armour > 0 && Number(report, "escort_hull_raw") == 1000 + 50 * armour, "JAP destroyer armour");
    }

    void CheckLoss(List before, List events, Integer priorScore) const
    {
        const auto& receipt = Receipt();
        const auto& report = Read<Object>(Station(), "raid");
        const auto sequence = static_cast<Integer>(events.size()) + 1;
        const auto count = static_cast<Integer>(before.size());
        Require(state.Field<bool>(owner, convoys, "settlement_ready") && state.Field<Object>(owner, convoys, "settlement") == receipt
            && Read<std::string>(receipt, "state") == "committed" && Number(receipt, "sequence") == sequence && Sequence() == sequence
            && Number(receipt, "units") == Now() && Number(receipt, "route_count") == count
            && Read<Reference>(receipt, "raider") == state.Reference(raider) && Read<Reference>(receipt, "sea") == state.Reference(sea)
            && Number(receipt, "route_id") == Number(report, "id"), "loss receipt provenance");
        CheckBattle(report);
        for (const auto key : {"ships_lost", "escorts_lost", "ships_lost_milli", "escorts_lost_milli"})
            Require(Number(receipt, key) == Number(report, key), std::string("battle/receipt mismatch: ") + key);
        const auto ships = Number(receipt, "ships_lost_milli");
        const auto escorts = Number(receipt, "escorts_lost_milli");
        const auto hullLoss = Number(report, "transport_loss_raw");
        const auto screenLoss = Number(report, "escort_loss_raw");
        auto transportMilli = hullLoss / 50;
        if (transportMilli > 300 && transportMilli < 1000) transportMilli = 1000;
        Require(hullLoss >= 0 && screenLoss >= 0 && hullLoss + screenLoss == Number(report, "convoy_loss_raw")
            && ships == transportMilli && escorts == screenLoss / 50 && (ships >= 1000 || escorts >= 1000),
            "strength loss, transport promotion or whole-ship threshold");
        int selected = 0;
        for (auto& entry : before.MutableItems())
        {
            auto& route = std::get<Object>(entry.data);
            if (Number(route, "id") != Number(receipt, "route_id")) continue;
            const auto& path = Read<List>(route, "sea_path");
            Require(std::find(path.begin(), path.end(), Value(state.Reference(sea))) != path.end(), "off-route raid");
            ++selected;
            const auto debit = [&](const char* kind, const char* initial, const char* loss, Integer milli) {
                const auto available = Number(route, kind);
                const auto lost = Number(receipt, loss);
                Require(available == Number(receipt, initial) && lost == std::min(available, Rounded(milli)),
                    std::string("incorrect rounding/cap for ") + kind);
                route[kind] = Value(available - lost);
            };
            debit("ships", "ships_before", "ships_lost", ships);
            debit("escorts", "escorts_before", "escorts_lost", escorts);
            route["last_attack_units"] = Value(Now());
        }
        Require(selected == 1 && Routes() == before, "selected inventory or unrelated route changed");
        const auto& event = state.Field<Object>(owner, strategic, "last_event");
        Require(state.Field<Object>(owner, strategic, "last_input") == state.Field<Object>(owner, strategic, "pending_event")
            && state.Field<Integer>(owner, strategic, "last_sequence") == sequence && Number(event, "sequence") == sequence
            && Read<std::string>(event, "source") == "convoy_selected_encounter" && Number(event, "source_sequence") == sequence
            && Read<std::string>(event, "channel") == "convoy" && Number(event, "units") == Now(), "strategic source");
        events.push_back(Value(event));
        Require(Events() == events && state.Field<Integer>(owner, strategic, "published_units") == Now(), "event append");
        const auto ic = static_cast<Integer>(std::floor(state.Field<double>(owner, "dillen.country.daily", "available_ic")));
        Integer amount = (ships + escorts) * (-500 / count) / 1000;
        if (Number(receipt, "escorts_before") > 0) amount /= 2;
        amount = amount * std::clamp<Integer>(ic * 10, 100, 10000) / 1000;
        Require(amount < 0 && event.get("amount_milli") && Number(event, "amount_milli") == amount
            && Read<double>(event, "amount") == StoredDecimal(amount),
            "raid damage/escort/IC scaling sequence=" + std::to_string(sequence)
            + " route=" + std::to_string(Number(receipt, "route_id")) + " route_count=" + std::to_string(count)
            + " before=" + std::to_string(Number(receipt, "ships_before")) + "/" + std::to_string(Number(receipt, "escorts_before"))
            + " lost=" + std::to_string(Number(receipt, "ships_lost")) + "/" + std::to_string(Number(receipt, "escorts_lost"))
            + " strength_raw=" + std::to_string(hullLoss) + "/" + std::to_string(screenLoss)
            + " lost_milli=" + std::to_string(ships) + "/" + std::to_string(escorts)
            + " damage_per_route=" + std::to_string(-500 / count)
            + " before_escort=" + std::to_string((ships + escorts) * (-500 / count) / 1000)
            + " escort_divisor=" + std::to_string(Number(receipt, "escorts_before") > 0 ? 2 : 1)
            + " available_ic=" + Scenario::Describe(state.FindField(owner, "dillen.country.daily", "available_ic"))
            + " ic_scale=" + std::to_string(std::clamp<Integer>(ic * 10, 100, 10000))
            + " expected_event_milli=" + std::to_string(amount) + " stored_event=" + std::to_string(StoredDecimal(amount))
            + " input_amount=" + Scenario::Describe(state.Field<Object>(owner, strategic, "last_input").get("amount"))
            + " prior_milli=" + std::to_string(priorScore) + " actual_delta_milli=" + std::to_string(Impact() - priorScore)
            + ImpactTrace(std::clamp<Integer>(priorScore + amount, -2000, 2000)));
        CheckImpact(std::clamp<Integer>(priorScore + amount, -2000, 2000));
    }

    List Proof() const
    {
        return List{Value(Routes()), Value(Receipt()), Value(Sequence()), Value(Events()), Value(Impact()), Value(Station()),
            Value(state.Field<Integer>(owner, production, "convoys")), Value(state.Field<Integer>(owner, production, "escorts")),
            Value(state.Field<Object>(owner, convoys, "settlement")), Value(state.Field<Object>(owner, strategic, "last_event")),
            Value(state.Field<Integer>(owner, strategic, "last_sequence")), Value(state.Field<Object>(owner, strategic, "last_input")),
            Value(state.Field<Object>(owner, strategic, "pending_event")), Value(state.Field<Integer>(owner, strategic, "published_units")),
            Value(static_cast<Integer>(state.Related(raider, "dillen.battle.attacker", true).size()))};
    }

    void Repeat() const
    {
        const auto before = Proof();
        const auto impact = Impact();
        const auto revision = state.engine.Query().Revision();
        Invoke("dillen.country.convoys.statistics::settle", owner);
        Invoke("dillen.strategic.statistics::record", owner);
        Require(Proof() == before && state.engine.Query().Revision() == revision, "duplicate settlement/event wrote state");
        CheckImpact(impact);
    }

    void CheckDispatch() const
    {
        const auto& station = state.Field<Object>(patrol, mission, "station");
        const auto& reason = state.Field<std::string>(patrol, mission, "reason");
        Require(state.Field<bool>(patrol, mission, "enabled") && Number(station, "convoy") == guardedRoute
            && station.get("next") && (reason == "escort_turn" || reason == "escort_leg"), "escort stalled: " + reason);
        const auto& work = state.Field<Object>(raider, Scenario::combat, "work");
        Require(Read<Object>(work, "weather").get("source_id"), "missing battle weather");
        for (const auto ship : state.Related(raider, "dillen.force.parent", true))
        {
            if (state.Field<std::string>(ship, node, "kind") != "ship") continue;
            const auto stamp = state.Field<Integer>(ship, Scenario::combat, "inputs_units");
            Require(stamp == Now(), "unprepared ship " + state.Field<std::string>(ship, node, "key")
                + " inputs=" + std::to_string(stamp) + " now=" + std::to_string(Now()));
        }
    }

    void CheckEscortLeg() const
    {
        const auto& station = state.Field<Object>(patrol, mission, "station");
        Require(Number(station, "convoy") == guardedRoute && state.Field<bool>(patrol, mission, "enabled")
            && state.Field<std::string>(patrol, mission, "reason") == "escort_leg"
            && state.Field<std::string>(patrol, Scenario::movement, "status") == "moving"
            && state.Field<Reference>(patrol, Scenario::movement, "actor") == state.Reference(owner)
            && !state.Field<List>(patrol, Scenario::movement, "route").empty(), "escort did not sail");
        const auto portOfCall = state.Field<Reference>(patrol, Scenario::transport, "destination");
        for (const auto& entry : Routes())
        {
            const auto& route = std::get<Object>(entry.data);
            if (Number(route, "id") != guardedRoute) continue;
            const auto& path = Read<List>(route, "sea_path");
            for (std::size_t index = 1; index < path.size(); ++index)
                if ((path[index - 1] == Value(state.Reference(sea)) && path[index] == Value(portOfCall))
                    || (path[index] == Value(state.Reference(sea)) && path[index - 1] == Value(portOfCall))) return;
        }
        throw std::runtime_error("escort left the commissioned sea path");
    }

    List Raid() const
    {
        const auto reserve = state.Field<Integer>(owner, production, "convoys");
        const auto screens = state.Field<Integer>(owner, production, "escorts");
        List trace;
        Integer sunk = 0;
        Integer lost = 0;
        const auto start = Now();
        Integer limit = start + 13 * 12;
        for (auto hours = start; hours <= limit; hours += 12)
        {
            At(hours);
            const auto before = Routes();
            const auto events = Events();
            const auto prior = Impact();
            const auto sequence = Sequence();
            Invoke(lifecycle, world);
            Require(Station().get("raid_after") && Number(Station(), "raid_after") == Now() + 12,
                "raid not dispatched: phase=" + state.Field<std::string>(raider, mission, "phase")
                + " reason=" + state.Field<std::string>(raider, mission, "reason"));
            Require(state.Field<Integer>(owner, production, "convoys") == reserve
                && state.Field<Integer>(owner, production, "escorts") == screens, "reserve inventory charged");
            if (hours == start) CheckDispatch();
            if (hours == start + 12) CheckEscortLeg();
            trace.push_back(Value(Station()));
            if (Sequence() == sequence)
            {
                if (Encounter().value)
                {
                    const auto& report = Read<Object>(Station(), "raid");
                    Require(!Number(report, "ships_lost") && !Number(report, "escorts_lost"), "battle loss without receipt");
                }
                Require(before == Routes() && Events() == events && prior == Impact(), "unreceipted convoy change");
                continue;
            }
            CheckLoss(before, events, prior);
            if (!sequence) limit = hours + 7 * 24;
            std::cout << "ASSEMBLY_RAID_HIT units=" << Now() << " route=" << Number(Receipt(), "route_id")
                << " transports=" << Number(Receipt(), "ships_lost") << " escorts=" << Number(Receipt(), "escorts_lost")
                << " impact_milli=" << Impact() << std::endl;
            trace.push_back(Value(Receipt()));
            sunk += Number(Receipt(), "ships_lost");
            lost += Number(Receipt(), "escorts_lost");
            if (Sequence() < 2 || !sunk || !lost) continue;
            const auto proof = Proof();
            Invoke(lifecycle, world);
            Require(Proof() == proof, "same-hour reattack");
            Repeat();
            trace.push_back(Value(proof));
            return trace;
        }
        throw std::runtime_error("insufficient actual losses: hours=" + std::to_string(Now() - start)
            + " receipts=" + std::to_string(Sequence()) + " ships=" + std::to_string(sunk) + " escorts=" + std::to_string(lost)
            + " battles=" + std::to_string(state.Related(raider, "dillen.battle.attacker", true).size()));
    }

    void Roll() const
    {
        const auto all = Events();
        const auto first = Number(std::get<Object>(all.front().data), "units");
        const auto last = Number(std::get<Object>(all.back().data), "units");
        Require(first < last && Now() == last, "need two distinct loss hours");
        const auto lastDay = last - last % 24;
        const std::set<Integer> samples{last, lastDay + 3 * 24, first + 168, first + 169,
            lastDay + 7 * 24, last + 168, last + 169, lastDay + 15 * 24};
        for (const auto units : samples)
        {
            At(units);
            CheckRequirements();
            List kept;
            Integer total = 0;
            for (const auto& entry : all)
            {
                const auto& event = std::get<Object>(entry.data);
                if (Number(event, "units") < units - 168) continue;
                kept.push_back(entry);
                total += Number(event, "amount_milli");
            }
            const auto hadEvents = !Events().empty();
            Invoke("dillen.strategic.statistics::refresh", owner);
            Require(Events() == kept && (!hadEvents || state.Field<Integer>(owner, strategic, "published_units") == units),
                "seven-day window at " + std::to_string(units) + " retained=" + std::to_string(Events().size())
                + " expected=" + std::to_string(kept.size()));
            CheckImpact(std::clamp<Integer>(total, -2000, 2000));
            const auto projection = Proof();
            Invoke("dillen.strategic.statistics::refresh", owner);
            Require(Proof() == projection, "non-idempotent strategic refresh");
        }
        Require(Events().empty() && Impact() == 0, "expired loss still counted");
        Repeat();
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const Scenario state{session.Runtime(), policy, commandPolicy};
    const persistence::RuntimePersistenceService storage;
    const auto load = [&](const Save& bytes) {
        Require(static_cast<bool>(storage.Load(state.engine, bytes)), "raid load");
    };
    const auto save = [&] {
        Save bytes;
        Require(static_cast<bool>(storage.Save(state.engine, bytes)), "raid save");
        return bytes;
    };
    const char* stage = "opening";
    bool passed = false;
    try
    {
        load(opening);
        Cases cases{state, Entity{worldId}, countries.at("ENG"), countries.at("JAP")};
        stage = "orders";
        cases.Prepare(countries);
        {
            const auto ordered = save();
            stage = "encounter";
            const auto trace = cases.Raid();
            stage = "order replay";
            load(ordered);
            Require(cases.Raid() == trace, "battle, receipt or statistics diverged on replay");
        }
        stage = "settled reload";
        const auto settled = cases.Proof();
        load(save());
        Require(cases.Proof() == settled, "loss ledger changed on reload");
        cases.Repeat();
        stage = "seven-day roll";
        cases.Roll();
        std::cout << "ASSEMBLY_RAID_ROLL receipts=" << cases.Sequence() << " retained=" << cases.Events().size()
            << " impact=" << cases.Impact() << std::endl;
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_RAID_FAILED " << stage << " " << error.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "ASSEMBLY_RAID_FAILED " << stage << " unknown exception" << std::endl;
    }
    try
    {
        load(opening);
        Require(save() == opening, "opening bytes changed");
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_RAID_RESTORE_FAILED " << error.what() << std::endl;
        return false;
    }
    if (passed) std::cout << "ASSEMBLY_RAID_OK" << std::endl;
    return passed;
}

}
