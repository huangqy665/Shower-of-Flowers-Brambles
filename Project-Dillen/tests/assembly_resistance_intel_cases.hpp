#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "assembly_diplomacy_acceptance.hpp"
#include "authoritative_world.hpp"

namespace dillen::tests::assembly_resistance_intel {

using assembly_diplomacy::Countries;
using assembly_diplomacy::Entity;
using assembly_diplomacy::Require;
using assembly_diplomacy::Save;
using assembly_diplomacy::Scenario;
using assembly_diplomacy::Value;
using Integer = std::int64_t;
using Ref = kernel::MechanismReference;
using Object = Value::Object;
using List = Value::List;
using Setup = kernel::WorldTransaction;

struct Cases
{
    const Scenario& state;
    static constexpr auto network = "dillen.map.underground";
    static constexpr auto policy = "dillen.country.occupation_policy";
    static constexpr auto buildings = "dillen.map.buildings";
    static constexpr auto control = "dillen.country.controls_region";
    static constexpr auto title = "dillen.country.owns_region";
    static constexpr auto sites = "dillen.country.underground_network";
    static constexpr auto pending = "dillen.country.underground_rising";
    static constexpr auto forces = "dillen.country.force_node";
    static constexpr auto location = "dillen.force.location";
    static constexpr auto military = "dillen.force.military";
    static constexpr auto full = "dillen.underground::full_revolt";

    static Entity Province(Integer number)
    {
        const auto key = "dillen.map.region_" + std::to_string(number);
        return kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.map.region"), key));
    }

    const Object& Fields(Entity entity, const char* type, const char* name) const
    {
        return std::get<Object>(state.Field(entity, type, name).data);
    }

    std::vector<Entity> Links(Entity entity, const char* relation, bool incoming = false) const
    {
        const auto type = kernel::StableRelationTypeId(relation);
        const auto& relations = state.engine.Query().Relations();
        const auto& edges = incoming ? relations.Incoming(type, entity) : relations.Outgoing(type, entity);
        std::vector<Entity> result;
        for (const auto edge : edges)
        {
            const auto* record = relations.Find(edge);
            Require(record != nullptr, relation);
            result.push_back(incoming ? record->source : record->target);
        }
        return result;
    }

    void Commit(Setup& setup, const char* stage) const
    {
        const auto result = state.engine.ApplyImmediate(setup, state.engine.Query().Tick());
        Require(static_cast<bool>(result), std::string(stage) + " fixture status="
            + std::to_string(static_cast<int>(result.status)) + " command=" + std::to_string(result.commandIndex));
    }

    Save Checkpoint() const
    {
        Save bytes;
        const auto report = persistence::RuntimePersistenceService{}.Save(state.engine, bytes);
        Require(static_cast<bool>(report), "save: " + report.message);
        return bytes;
    }

    void Load(const Save& bytes) const
    {
        const auto report = persistence::RuntimePersistenceService{}.Load(state.engine, bytes);
        Require(static_cast<bool>(report), "load: " + report.message);
    }

    std::uint64_t Draws() const
    {
        const auto* stream = state.engine.RngSnapshot().Find(kernel::StableRngStreamId("dillen.events.effects"));
        Require(stream != nullptr, "missing event stream");
        return stream->drawCount;
    }

    void Assign(Entity site, Entity holder) const
    {
        state.Apply("dillen.military.actor.country.controller::assign", site, {holder});
        Require(Links(site, control, true) == std::vector<Entity>{holder}, "controller handover");
    }

    void Network(Entity site, Entity sponsor) const
    {
        auto levels = Fields(site, buildings, "levels");
        Require(Fields(site, network, "record").empty() && Links(site, sites, true).empty()
            && (!levels.count("underground") || levels.at("underground") == Value(Integer{0})), "existing network");
        levels["underground"] = Value(Integer{1});
        Setup setup;
        state.TradeField(setup, site, buildings, "levels", Value(std::move(levels)));
        Commit(setup, "completed building");
        state.Apply("dillen.underground::initialize_build_up", site, {sponsor});
        Require(Links(site, sites, true) == std::vector<Entity>{sponsor}
            && Fields(site, network, "record").at("sponsor") == Value(state.Reference(sponsor)), "network sponsor");
    }

    void Prepare(Entity site, double strength, bool due) const
    {
        auto record = Fields(site, network, "record");
        record["strength"] = Value(strength);
        Setup setup;
        if (due)
        {
            const auto yesterday = std::get<Integer>(record.at("last_checked_day").data) - 1;
            record["created_day"] = Value(yesterday);
            record["last_checked_day"] = Value(yesterday);
            const auto holder = Links(site, control, true).at(0);
            const auto owner = Links(site, title, true).at(0);
            const auto tag = std::get<std::string>(state.Field(owner, "dillen.country.identity", "source_tag").data);
            auto selections = Fields(holder, policy, "selections");
            if (!selections.count(tag))
            {
                const auto type = kernel::StableStaticDefinitionTypeId("dillen.occupation_policy.definition");
                const auto id = kernel::StableStaticDefinitionId(type, "dillen.occupation_policy.collaboration_government");
                const auto* definition = state.engine.Catalog().FindStaticDefinition(id);
                Require(definition && definition->type == type, "collaboration policy missing");
                selections[tag] = Value(kernel::MakeStaticDefinitionReference(type, id));
                state.TradeField(setup, holder, policy, "selections", Value(std::move(selections)));
            }
        }
        state.TradeField(setup, site, network, "record", Value(std::move(record)));
        Commit(setup, "network readiness");
    }

    void Report(Entity country, const char* key, Integer province) const
    {
        const auto& messages = std::get<List>(Fields(country, policy, "resistance_reports").at("rows").data);
        Require(std::count_if(messages.begin(), messages.end(), [&](const Value& message) {
            const auto& row = std::get<Object>(message.data);
            return row.at("template") == Value(key) && row.at("province") == Value(province);
        }) == 1, std::string("missing or duplicate ") + key + " " + std::to_string(province));
    }

    void Removed(Entity site, const char* reason) const
    {
        Require(Fields(site, buildings, "levels").at("underground") == Value(Integer{0})
            && Fields(site, network, "record").empty() && Links(site, sites, true).empty()
            && Links(site, pending, true).empty()
            && Fields(site, network, "last_removal").at("reason") == Value(reason), std::string("removal: ") + reason);
    }

    void Known(Entity site, const char* tag, bool expected) const
    {
        const auto program = kernel::StableContextProgramId("dillen.force.missions::air_known");
        const auto result = state.engine.QueryContextPredicate(program, kernel::StableContextPredicateId(program, "trigger"),
            state.Arguments(site, {state.countries.at(tag)}), state.policy);
        using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
        const auto number = std::get<Integer>(state.Field(site, "dillen.map.geography", "source_id").data);
        Require(result.outcome == (expected ? Outcome::Match : Outcome::NoMatch),
            std::string("air_known ") + tag + " site=" + std::to_string(number) + " expected=" + std::to_string(expected)
            + " outcome=" + std::to_string(static_cast<int>(result.outcome)) + " " + result.message);
    }

    void Shared() const
    {
        const auto china = state.countries.at("CHI"), communists = state.countries.at("CHC");
        const auto ally = state.countries.at("CDB");
        const auto coast = Province(14183), inland = Province(5474);
        const auto known = [&](const char* tag, bool expected) { Known(coast, tag, expected); };
        Require(state.Linked(china, title, coast) && state.Linked(china, control, inland)
            && state.Linked(china, "dillen.diplomacy.alliance", ally)
            && state.Linked(china, "dillen.diplomacy.military_access", state.countries.at("CJC")), "opening China links");
        Assign(coast, communists);
        known("CHI", true);
        known("CDB", true);
        known("CJC", false);
        Assign(inland, communists);
        known("CHI", false);
        known("CDB", false);
        Network(coast, china);
        known("CHI", true);
        known("CDB", true);
        known("CJC", false);
        state.Apply("dillen.underground::set_revolt", coast, {china});
        Assign(coast, state.countries.at("JAP"));
        Removed(coast, "controller_changed");
        known("CHI", false);
        known("CDB", false);
        known("MAN", true);
        Assign(coast, communists);
        Network(coast, china);
        Require(Fields(coast, network, "record").at("mission") == Value("revolt"), "rebuilt cell forgot its mission");
        Assign(inland, state.countries.at("MAN"));
        known("JAP", true);
        Assign(inland, state.countries.at("FRA"));
        known("ENG", true);
        known("JAP", false);
        Require(state.Linked(china, title, coast), "intel changed title");

        const auto occupied = Province(4517);
        Require(state.Linked(communists, title, occupied), "opening CHC title");
        Assign(occupied, china);
        Network(occupied, communists);
        const auto before = Fields(occupied, network, "record");
        Assign(occupied, ally);
        Require(Fields(occupied, network, "record") == before && state.Linked(communists, sites, occupied),
            "second hostile controller dissolved the network");
        Assign(occupied, communists);
        Removed(occupied, "controller_changed");

        const auto wars = Links(communists, "dillen.war.defender", true);
        const auto civil = std::find_if(wars.begin(), wars.end(), [&](Entity war) {
            return state.Linked(war, "dillen.war.attacker", china) && state.Linked(war, "dillen.war.attacker", ally);
        });
        Require(civil != wars.end(), "opening civil war");
        state.Apply("dillen.war.commands::leave", *civil, {ally});
        Assign(occupied, china);
        Network(occupied, communists);
        state.Apply("dillen.war.commands::peace", *civil, {china});
        Require(state.Linked(communists, control, occupied) && state.Linked(communists, title, occupied),
            "settlement did not return 4517 to its owner");
        Removed(occupied, "controller_changed");
        Removed(coast, "controller_changed");
    }

    void Detection() const
    {
        const auto site = Province(4517);
        const auto sponsor = state.countries.at("CHC"), holder = state.countries.at("CHI");
        Require(state.Linked(sponsor, title, site), "4517 legal owner");
        Assign(site, holder);
        Network(site, sponsor);
        state.Apply("dillen.underground::set_revolt", site, {sponsor});
        Prepare(site, 1.0, true);
        Entity guard{};
        for (const auto formation : Links(site, location, true))
        {
            if (!state.Linked(holder, forces, formation)) continue;
            for (const auto part : Links(formation, "dillen.force.parent", true))
            {
                if (state.Field(part, "dillen.force.node", "kind") != Value("regiment")) continue;
                if (!Fields(part, military, "combat_values").count("service_profile"))
                    state.Apply("dillen.force.initialization::service_profile", part, {});
                const auto& profile = std::get<Object>(Fields(part, military, "combat_values").at("service_profile").data);
                const auto& stats = std::get<Object>(profile.at("stats").data);
                if (std::get<double>(stats.at("suppression").data) > 0.0
                    && std::get<double>(state.Field(part, military, "strength").data) > 0.0) guard = part;
            }
        }
        Require(guard.value != 0, "missing 4517 opening garrison");
        state.Apply("dillen.occupation.runtime::recompute_suppression", site, {});
        const auto suppression = std::get<double>(Fields(site, network, "suppression").at("value").data);
        Require(suppression > 0.0, "4517 garrison gave no suppression");
        const auto ready = Checkpoint();
        const auto before = Draws();
        const auto process = [&] {
            state.Apply("dillen.occupation.runtime::process_day_revolt", site, {});
            const auto& daily = Fields(site, network, "daily");
            const auto roll = std::get<Integer>(daily.at("detection_roll").data);
            const auto threshold = std::get<Integer>(daily.at("detection_threshold").data);
            const auto tested = std::get<double>(daily.at("suppression").data);
            const auto scaled = static_cast<Integer>(std::floor(tested * 2.0 * 1000.0));
            const auto whole = scaled / 1000;
            const auto fraction = scaled % 1000;
            const auto rounded = whole + (fraction > 500 || (fraction == 500 && whole % 2 != 0));
            Require(Draws() == before + 1 && roll >= 0 && roll < 1000 && daily.at("processed") == Value(true)
                && tested > 0.0 && threshold == rounded, "detection roll or threshold");
            return std::make_pair(roll, threshold);
        };
        const auto checkFound = [&] {
            Removed(site, "detected");
            const auto& removal = Fields(site, network, "last_removal");
            Require(state.Field(site, network, "status") == Value("detected")
                && removal.at("daily") == state.Field(site, network, "daily")
                && std::get<Object>(removal.at("previous_record").data).at("sponsor") == Value(state.Reference(sponsor))
                && Fields(site, network, "last_rising").empty(), "discovery must precede raising");
            Report(sponsor, "OURUNDERGROUNDREMOVED_LOG", 4517);
            Report(holder, "UNDERGROUNDREMOVED_LOG", 4517);
            state.Predicate("dillen.underground::spawn_partisan", "trigger", site, {sponsor}, false);
        };
        const auto natural = process();
        if (natural.first < natural.second) checkFound();
        else Require(state.Linked(sponsor, pending, site) && state.Linked(sponsor, sites, site),
            "undiscovered ready cell was not queued");
        Load(ready);
        auto combat = Fields(guard, military, "combat_values");
        auto& profile = std::get<Object>(combat.at("service_profile").data);
        std::get<Object>(profile.at("stats").data).at("suppression") = Value(100000.0);
        Setup setup;
        state.TradeField(setup, guard, military, "combat_values", Value(std::move(combat)));
        Commit(setup, "guaranteed detection formula");
        const auto controlled = process();
        Require(controlled.first == natural.first && controlled.second >= 1000, "formula fixture changed RNG or missed");
        checkFound();
        Load(Checkpoint());
        checkFound();
        std::cout << "ASSEMBLY_RESISTANCE_INTEL garrison=" << suppression << " roll=" << natural.first
            << " threshold=" << natural.second << " garrison_found=" << (natural.first < natural.second)
            << " guaranteed_formula=ok" << std::endl;
    }

    void Mobilize() const
    {
        const auto sponsor = state.countries.at("CHI"), occupier = state.countries.at("CHC");
        const auto first = Province(14183), second = Province(14187), limit = Province(5453);
        const auto allied = Province(7425);
        state.Apply(full, sponsor, {}, nullptr, false);
        Setup setup;
        state.TradeField(setup, sponsor, "dillen.country.lifecycle", "government_in_exile", Value(true));
        Commit(setup, "organized revolt exile");
        for (const auto site : {second, first, limit, Province(5474), Province(7510)})
        {
            Require(state.Linked(sponsor, title, site) && state.Linked(sponsor, control, site), "opening CHI district");
            Assign(site, occupier);
        }
        const auto frontier = Province(5707);
        const auto stationed = Links(frontier, location, true);
        Require(state.Linked(state.countries.at("CHN"), control, frontier)
            && std::any_of(stationed.begin(), stationed.end(), [&](Entity unit) {
                return state.Linked(sponsor, forces, unit) && state.Field(unit, "dillen.force.node", "kind") == Value("division");
            }), "opening CHI division in 5707");
        Known(second, "CHI", true);
        Known(second, "CDB", false);
        Require(state.Linked(state.countries.at("CDB"), title, allied), "opening Tongchuan title");
        Assign(allied, occupier);
        for (const auto site : {second, first, limit, allied}) Network(site, sponsor);
        Known(second, "CDB", true);
        Prepare(first, 0.501, false);
        Prepare(second, 1.0, true);
        Prepare(limit, 0.5, false);
        Prepare(allied, 1.0, false);
        state.Apply("dillen.underground::set_revolt", second, {sponsor});
        state.Apply("dillen.occupation.runtime::process_day_revolt", second, {});
        Require(Links(sponsor, pending) == std::vector<Entity>{second}, "one pending daily cell expected");
        state.Predicate("dillen.underground::spawn_partisan", "trigger", limit, {sponsor}, true);
        const auto ready = Checkpoint();
        const auto verify = [&] {
            Require(Links(sponsor, pending).empty() && Fields(limit, network, "last_rising").empty()
                && Fields(limit, network, "record").at("strength") == Value(0.5), "national threshold or pending cleanup");
            Require(state.Linked(sponsor, sites, allied) && Fields(allied, network, "last_rising").empty()
                && Fields(allied, network, "record").at("strength") == Value(1.0), "mobilized a cell on allied soil");
            const auto raised = [&](Entity site, Integer destination, double remainder, Integer number) {
                const auto& receipt = Fields(site, network, "last_rising");
                const auto target = Province(destination);
                const Entity army{std::get<Ref>(receipt.at("army").data).value};
                const auto parts = Links(army, "dillen.force.parent", true);
                const auto factions = Links(army, "dillen.rebel.faction_force", true);
                const auto& name = std::get<Object>(Fields(army, "dillen.force.node", "values").at("rising_name").data);
                Require(state.Field(site, network, "status") == Value("underground_raised")
                    && receipt.at("target") == Value(state.Reference(target))
                    && receipt.at("sponsor") == Value(state.Reference(sponsor)) && receipt.at("cost") == Value(0.5)
                    && std::abs(std::get<double>(Fields(site, network, "record").at("strength").data) - remainder) < 0.000001
                    && state.Linked(sponsor, sites, site) && state.Linked(occupier, control, site)
                    && name.at("number") == Value(number), "wrong order, charge or landing " + std::to_string(destination));
                Require(parts.size() == 1 && factions.size() == 1
                    && Links(parts.front(), "dillen.rebel.faction_force", true) == factions
                    && state.Field(parts.front(), military, "initialized") == Value(true)
                    && Fields(parts.front(), "dillen.force.node", "values").at("equipment_source") == Value(state.Reference(occupier))
                    && state.Linked(sponsor, control, target) && state.Linked(sponsor, title, target),
                    "unopposed partisan landing or equipment source");
                const auto& values = Fields(parts.front(), "dillen.force.node", "values");
                const auto& profile = std::get<Object>(Fields(parts.front(), military, "combat_values").at("service_profile").data);
                Require(profile.at("definition") == values.at("type") && profile.at("components") == values.at("technology_components"),
                    "partisan garrison profile did not use its actual equipment");
                for (const auto unit : {army, parts.front()})
                    Require(Links(unit, forces, true) == std::vector<Entity>{sponsor} && state.Target(unit, location) == target,
                        "partisan has wrong sponsor or location");
                Report(sponsor, "PARTISANS_LOG", destination);
                Report(occupier, "REVOLT_LOG", destination);
                return std::make_pair(army, factions.front());
            };
            const auto earlier = raised(first, 5474, 0.001, 1);
            const auto later = raised(second, 7510, 0.5, 2);
            Require(earlier.first != later.first && earlier.second == later.second
                && Links(earlier.second, "dillen.rebel.faction_enemy") == std::vector<Entity>{occupier}
                && Links(earlier.second, "dillen.rebel.faction_force").size() == 4, "sponsored faction not reused");
        };
        state.Apply(full, sponsor, {});
        verify();
        const auto completed = Checkpoint();
        Load(ready);
        state.Apply(full, sponsor, {});
        verify();
        Require(Checkpoint() == completed, "reloaded simultaneous revolt diverged");
        Load(completed);
        verify();
        const auto recovered = Province(5474);
        state.Apply("dillen.occupation.runtime::recompute_suppression", recovered, {});
        Require(std::get<double>(Fields(recovered, network, "suppression").at("value").data) > 0.0,
            "recovered Nantong has no usable partisan garrison");
    }

    void Defection() const
    {
        constexpr auto journal = "dillen.defection.state";
        constexpr auto daily = "dillen.defection::daily";
        const auto& catalog = state.engine.Catalog();
        const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
            kernel::StableMechanismTypeId("dillen.world.daily"), "dillen.world.daily.default"));
        Require(definition && definition->algorithm == kernel::StableAlgorithmId("dillen.world.daily_update"),
            "defection missing daily update binding");
        const auto* update = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
        Require(update != nullptr, "defection missing daily update descriptor");
        const Scenario dailyState{state.engine, state.policy, state.countries, state.world, update->executionPolicy};
        const auto count = [&] { return std::get<Integer>(state.Field(state.world, journal, "checks").data); };
        const auto before = count();
        const auto previousDay = std::get<Integer>(state.Field(state.world, journal, "last_day").data);
        std::map<Entity, Entity> owners;
        for (const auto& country : state.countries)
            for (const auto site : Links(country.second, title)) owners.emplace(site, country.second);
        dailyState.Apply(daily, state.world, {});
        const auto day = state.Field(state.world, journal, "last_day");
        const auto status = state.Field(state.world, journal, "status");
        const auto receipts = state.Field(state.world, journal, "receipts");
        Require(std::get<Integer>(day.data) > previousDay
            && (status == Value("evaluated") || status == Value("incomplete_inputs")), "defection day did not advance");
        Integer scored = 0, sampled = 0, transferred = 0;
        for (const auto& entry : std::get<List>(receipts.data))
        {
            const auto& row = std::get<Object>(entry.data);
            const auto probability = std::get<Integer>(row.at("probability_million").data);
            const auto roll = std::get<Integer>(row.at("roll").data);
            const auto moved = row.at("status") == Value("transferred");
            if (moved || row.at("status") == Value("scored")) ++scored;
            Require(probability >= 0 && probability <= 750000
                && (probability ? roll >= 0 && roll < 1000000 : roll == -1)
                && moved == (roll >= 0 && roll < probability), "defection probability or verdict");
            if (roll >= 0) ++sampled;
            if (!moved) continue;
            ++transferred;
            const Entity origin{std::get<Ref>(row.at("origin").data).value};
            const auto& recipients = std::get<List>(row.at("recipients").data);
            const auto holders = Links(origin, control, true);
            Require(holders.size() == 1 && state.Linked(owners.at(origin), title, origin)
                && std::find(recipients.begin(), recipients.end(), Value(state.Reference(holders.front()))) != recipients.end(),
                "pocket handover changed title or missed the recipient");
        }
        constexpr auto supply = "dillen.supply.unit";
        Integer inherited = 0, blocked = 0;
        std::map<std::string, Integer> unknown;
        if (!transferred)
        {
            for (const auto& [tag, country] : state.countries)
            for (const auto unit : Links(country, forces))
            {
                if (state.Field(unit, "dillen.force.node", "kind") != Value("regiment")) continue;
                const auto& route = state.Field(unit, supply, "direct_land_status");
                Require(state.Field(unit, supply, "direct_land_day") == day
                    && state.Field(unit, supply, "direct_land_country") == Value(state.Reference(country)), tag + " stale route");
                if (route == Value("unknown")) ++unknown[tag];
                auto positions = Links(unit, location);
                if (positions.empty())
                {
                    const auto parents = Links(unit, "dillen.force.parent");
                    if (parents.size() == 1 && state.Linked(country, forces, parents.front())
                        && Links(unit, "dillen.force.carried_by").empty() && Links(parents.front(), "dillen.force.carried_by").empty())
                    {
                        const auto parent = parents.front();
                        const auto& kind = state.Field(parent, "dillen.force.node", "kind");
                        if (kind == Value("division") || kind == Value("corps") || kind == Value("army")
                            || kind == Value("armygroup") || kind == Value("theatre"))
                        {
                            positions = Links(parent, location);
                            Require(route == state.Field(parent, supply, "direct_land_status"), tag + " parent route lost");
                            if (positions.size() == 1) ++inherited;
                        }
                    }
                }
                if (positions.size() != 1)
                {
                    Require(route == Value("unknown"), tag + " missing location treated as a route");
                    continue;
                }
                const auto site = positions.front();
                Require(state.Field(unit, supply, "direct_land_origin") == Value(state.Reference(site)), tag + " wrong route origin");
                if (route != Value("unreachable")) continue;
                ++blocked;
                const auto& checked = std::get<List>(state.Field(site, "dillen.defection.visit", "checked_actors").data);
                Require(state.Field(site, "dillen.defection.visit", "day") == day
                    && std::find(checked.begin(), checked.end(), Value(state.Reference(country))) != checked.end(),
                    tag + " blocked regiment missing from pocket");
            }
            Require(inherited > 0 && (!blocked || !std::get<List>(receipts.data).empty())
                && (unknown.empty() || status == Value("incomplete_inputs")), "defection route coverage");
        }
        for (const auto& [tag, total] : unknown)
            std::cout << "ASSEMBLY_DEFECTION_UNKNOWN " << tag << " regiments=" << total << " country_route="
                << std::get<std::string>(state.Field(state.countries.at(tag), "dillen.country.supply", "direct_land_status").data)
                << std::endl;
        const auto draws = Draws();
        Require(count() == before + scored && Fields(state.world, journal, "work").empty(), "defection receipts or work");
        Load(Checkpoint());
        const auto repeat = state.engine.ApplyContextProgram(kernel::StableContextProgramId(daily), std::nullopt,
            state.Arguments(state.world, {}), state.engine.Query().Tick(), update->executionPolicy);
        Require(repeat && state.Field(state.world, journal, "last_day") == day
            && state.Field(state.world, journal, "receipts") == receipts && state.Field(state.world, journal, "status") == status
            && count() == before + scored && Draws() == draws, "same-day defection replay changed checks, rolls or receipts");
        std::cout << "ASSEMBLY_RESISTANCE_INTEL opening_defection=" << std::get<std::string>(status.data)
            << " scored=" << scored << " sampled=" << sampled << " observed_transfers=" << transferred
            << " pockets=" << std::get<List>(receipts.data).size()
            << " inherited=" << (transferred ? -1 : inherited) << " blocked=" << (transferred ? -1 : blocked)
            << " same_day_reload=ok" << std::endl;
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const char* stage = "shared";
    try
    {
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, countries, Entity{worldId}, commandPolicy};
        const Cases cases{state};
        cases.Load(opening);
        cases.Shared();
        stage = "detection";
        cases.Load(opening);
        cases.Detection();
        stage = "organized_revolt";
        cases.Load(opening);
        cases.Mobilize();
        stage = "defection";
        cases.Load(opening);
        cases.Defection();
        std::cout << "ASSEMBLY_RESISTANCE_INTEL shared=ok handover=ok organized_revolt=2 reload=ok" << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_RESISTANCE_INTEL_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
