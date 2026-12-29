#pragma once

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "algorithm_execution_budget.hpp"
#include "query_evaluator.hpp"
#include "standalone_session.hpp"

namespace dillen::tests::assembly_theatre_rebuild {

using Entity = kernel::EntityId;
using Reference = kernel::MechanismReference;
using Value = kernel::MechanismValue;
using Object = Value::Object;
using List = Value::List;
using Number = std::int64_t;

inline void Require(bool passed, const std::string& reason)
{
    if (!passed) throw std::runtime_error(reason);
}

template<class Type>
inline const Type& Member(const Object& row, const std::string& key)
{
    const auto* value = row.get(key);
    const auto* result = value ? std::get_if<Type>(&value->data) : nullptr;
    Require(result != nullptr, "absent or mistyped field " + key);
    return *result;
}

struct Districts
{
    std::map<Number, Number> territory;
    std::map<Number, Entity> headquarters;
    std::map<Number, Object> stamps;
    std::map<Number, Entity> provinces;
};

struct Probe
{
    host::StandaloneSession& session;
    runtime::KernelRuntime& engine;
    Entity world;
    const kernel::AlgorithmExecutionPolicy& policy;
    const kernel::AlgorithmExecutionPolicy& commandPolicy;

    Reference Ref(Entity entity) const
    {
        const auto* record = engine.Query().Entities().Find(entity);
        Require(record != nullptr, "unresolved entity " + std::to_string(entity.value));
        return {kernel::MechanismReferenceKind::Entity, record->type.value, entity.value};
    }

    const Value& Field(Entity entity, const char* type, const char* field) const
    {
        const auto component = kernel::StableComponentTypeId(type);
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(component, 1, field);
        const auto* result = slot ? engine.Query().Components().FindField(entity, component, *slot) : nullptr;
        Require(result != nullptr, std::string("missing ") + type + "." + field);
        return *result;
    }

    const Object& Values(Entity unit) const
    {
        return std::get<Object>(Field(unit, "dillen.force.node", "values").data);
    }

    Number Source(Entity site) const
    {
        return std::get<Number>(Field(site, "dillen.map.geography", "source_id").data);
    }

    std::vector<Entity> Targets(Entity subject, const char* relation) const
    {
        const auto& links = engine.Query().Relations();
        std::vector<Entity> result;
        for (const auto edge : links.Outgoing(kernel::StableRelationTypeId(relation), subject))
            result.push_back(links.Find(edge)->target);
        return result;
    }

    Entity Controlled(Entity country, Number source) const
    {
        for (const auto site : Targets(country, "dillen.country.controls_region"))
            if (Source(site) == source) return site;
        throw std::runtime_error("missing controlled province " + std::to_string(source));
    }

    bool Dirty(Entity country) const
    {
        return std::get<bool>(Field(country, "dillen.force.theatre_state", "dirty").data);
    }

    std::pair<Number, Number> Border(const Districts& original, const Districts& recipient) const
    {
        const auto& relations = engine.Query().Relations();
        for (const auto& [source, order] : original.territory)
        {
            if (original.headquarters.count(source)) continue;
            const auto site = original.provinces.at(source);
            std::set<Number> adjacent;
            for (const auto* kind : {"dillen.map.borders", "dillen.map.connection"})
            {
                const auto type = kernel::StableRelationTypeId(kind);
                for (const auto edge : relations.Outgoing(type, site)) adjacent.insert(Source(relations.Find(edge)->target));
                for (const auto edge : relations.Incoming(type, site)) adjacent.insert(Source(relations.Find(edge)->source));
            }
            std::set<Number> home, foreign;
            for (const auto id : adjacent)
            {
                if (original.territory.count(id)) home.insert(original.territory.at(id));
                if (recipient.territory.count(id)) foreign.insert(recipient.territory.at(id));
            }
            if (home.size() != 1 || !home.count(order) || foreign.size() != 1) continue;
            for (const auto& entry : recipient.stamps)
                if (Member<Number>(entry.second, "order") == *foreign.begin())
                    return {source, entry.first};
        }
        throw std::runtime_error("no unambiguous historical border between two served districts");
    }

    runtime::SemanticTransactionResult Apply(const std::string& name, Entity subject, std::initializer_list<Entity> roles) const
    {
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            Ref(subject).type, subject.value, {}};
        for (const auto role : roles) arguments.roles.push_back(std::vector<Reference>{Ref(role)});
        auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(name),
            std::nullopt, arguments, engine.Query().Tick(), commandPolicy);
        Require(static_cast<bool>(result), name + " status=" + std::to_string(static_cast<int>(result.status))
            + " " + result.precondition.message + " " + result.effects.message);
        return result;
    }

    runtime::SemanticTransactionResult Theatre(Entity subject, const std::string& action) const
    {
        return Apply("dillen.force.theatre::" + action, subject, {});
    }

    void Partition(Entity country, const std::string& mode) const
    {
        Apply("dillen.force.theatre::" + mode, country, {world});
        Require(!Dirty(country), mode + " did not clear the theatre mark");
    }

    List Rows(const std::string& name, Entity subject, const Object& inputs, std::optional<Entity> player = {}) const
    {
        for (const auto& asset : session.PresentationAssets())
            for (const auto& query : asset.queries)
                if (query.name == name)
                {
                    kernel::CompiledQueryBinding binding;
                    std::string detail;
                    if (!kernel::CompileQueryBinding(query.binding, engine.Catalog(), binding, detail))
                        throw std::runtime_error(name + ": " + detail);
                    std::vector<std::optional<std::vector<Reference>>> roles;
                    if (player) roles.push_back(std::vector<Reference>{Ref(*player)});
                    runtime::AlgorithmExecutionBudget budget(policy);
                    const auto result = runtime::EvaluateQueryBinding(binding, engine.Query(), engine.Catalog(),
                        {kernel::QuerySubjectKind::Entity, subject.value}, budget, roles, &inputs);
                    Require(result || result.status == runtime::QueryEvaluationStatus::Empty, name + ": " + result.message);
                    List rows;
                    for (const auto& item : result.items) rows.push_back(item.value);
                    return rows;
                }
        throw std::runtime_error("missing query " + name);
    }

    std::size_t CheckSectors(Entity country, const Districts& partitions) const
    {
        const Object inputs{{"countries", Value(Rows("statistics.country_order", country, {}))},
            {"contacts", Value(List{})}};
        std::size_t count = 0;
        for (const auto& [seat, head] : partitions.headquarters)
        {
            const auto& fronts = Member<List>(partitions.stamps.at(seat), "fronts");
            const auto sectors = Rows("theatre.sectors", head, inputs, country);
            for (const auto& item : sectors)
            {
                const auto& sector = std::get<Object>(item.data);
                const auto id = Member<Number>(sector, "id");
                const auto found = std::find_if(fronts.begin(), fronts.end(), [&](const Value& entry) {
                    return Member<Number>(std::get<Object>(entry.data), "id") == id;
                });
                Require(found != fronts.end(), "GUI published a front outside the headquarters");
                const auto& front = std::get<Object>(found->data);
                const auto enemy = Member<Reference>(front, "enemy");
                Require(Member<List>(front, "provinces") == Member<List>(sector, "provinces")
                    && Value(Member<std::string>(sector, "enemy")) == Field({enemy.value}, "dillen.country.identity", "source_tag"),
                    "GUI front or enemy differs from partition");
                ++count;
            }
        }
        return count;
    }

    Districts Read(Entity country) const
    {
        Districts result;
        for (const auto site : Targets(country, "dillen.country.controls_region"))
            result.provinces.emplace(Source(site), site);
        std::set<Number> assigned;
        std::set<Number> orders;
        Number gaps = 0;
        for (const auto unit : Targets(country, "dillen.country.force_node"))
        {
            if (Field(unit, "dillen.force.node", "kind") != Value("theatre")) continue;
            const auto& values = Values(unit);
            const auto& plan = Member<Object>(values, "plan");
            const auto& partition = Member<Object>(values, "theatre_partition");
            const auto& status = Member<std::string>(partition, "status");
            const auto& area = Member<List>(partition, "area");
            const auto& service = Member<Object>(values, "service_area");
            const auto& fronts = Member<List>(partition, "fronts");
            const auto order = Member<Number>(partition, "order");
            Require(Member<List>(plan, "area") == area && Member<List>(plan, "fronts") == fronts
                && service.size() == area.size(), "inconsistent area/front mirrors");
            for (const auto& entry : Member<List>(partition, "gaps"))
            {
                const auto& gap = std::get<Object>(entry.data);
                Require(Member<std::string>(gap, "status") == "unavailable"
                    && Member<std::string>(gap, "reason") == "missing_headquarters",
                    "unmatched supply district was presented as staffed");
                const auto unclaimed = Member<Number>(gap, "order");
                Require(unclaimed > 0 && orders.insert(unclaimed).second, "duplicate unmatched district");
                for (const auto& site : Member<List>(gap, "provinces"))
                {
                    const auto id = std::get<Number>(site.data);
                    Require(result.provinces.count(id) && assigned.insert(id).second, "invalid unclaimed province");
                    result.territory.emplace(id, unclaimed);
                }
                ++gaps;
            }
            if (status != "ready")
            {
                Require((status == "empty_oob" || status == "unassigned") && !order && area.empty() && fronts.empty(),
                    "unsupported headquarters status " + status);
                continue;
            }
            const auto bases = Targets(unit, "dillen.force.location");
            Require(bases.size() == 1, "expected a located historical headquarters");
            const auto seat = Source(bases.front());
            Require(order > 0 && orders.insert(order).second && result.headquarters.emplace(seat, unit).second,
                "duplicate headquarters or district");
            result.stamps.emplace(seat, partition);
            for (const auto& item : area)
            {
                const auto province = std::get<Reference>(item.data);
                const auto id = Source({province.value});
                Require(result.provinces.count(id) && Ref(result.provinces.at(id)) == province
                    && Member<bool>(service, std::to_string(id)) && assigned.insert(id).second,
                    "foreign, duplicate or unserved province " + std::to_string(id));
                result.territory.emplace(id, order);
            }
            std::map<Number, const Object*> sectors;
            for (const auto& entry : Member<List>(partition, "sectors"))
            {
                const auto& sector = std::get<Object>(entry.data);
                Require(sectors.emplace(Member<Number>(sector, "id"), &sector).second, "duplicate sector");
                for (const auto& cell : Member<List>(sector, "provinces"))
                    Require(Member<bool>(service, std::get<std::string>(cell.data)), "AI sector escaped its district");
            }
            for (const auto& entry : fronts)
            {
                const auto& front = std::get<Object>(entry.data);
                const auto id = Member<Number>(front, "id");
                const auto& sector = *sectors.at(id);
                const auto enemy = Member<Reference>(front, "enemy");
                const auto& sites = Member<List>(front, "provinces");
                const auto& cells = Member<List>(sector, "provinces");
                Require(!sites.empty() && cells.size() == sites.size()
                    && Ref({enemy.value}) == enemy && enemy.value != country.value
                    && Field({enemy.value}, "dillen.country.identity", "source_tag") == Value(Member<std::string>(sector, "enemy"))
                    && Member<bool>(front, "hot") == Member<bool>(sector, "hot"), "front and AI sector disagree");
                for (std::size_t index = 0; index < sites.size(); ++index)
                {
                    const auto province = std::get<Reference>(sites[index].data);
                    const auto source = Source({province.value});
                    Require((index || source == id) && result.territory.at(source) == order
                        && Ref(result.provinces.at(source)) == province && cells[index] == Value(std::to_string(source)),
                        "front province missing from authoritative district");
                }
            }
        }
        for (const auto& entry : result.stamps)
            Require(Member<Number>(entry.second, "missing") == gaps, "missing headquarters not accounted for");
        return result;
    }

    void CheckRebuild(Entity country, const std::string& mode) const
    {
        Theatre(country, "dirty");
        auto copy = engine.Query().ForkWorld(engine.RngSnapshot(), engine.Query().Tick());
        runtime::KernelRuntime alternative(copy, session.Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Probe reference{session, alternative, world, policy, commandPolicy};
        reference.Partition(country, mode);
        const auto expected = reference.Read(country);
        Theatre(country, "rebuild");
        const auto actual = Read(country);
        Require(!Dirty(country) && actual.territory == expected.territory && actual.stamps == expected.stamps
            && actual.headquarters == expected.headquarters, "immediate rebuild disagrees with " + mode);
    }

    std::map<std::uint64_t, std::pair<std::vector<Entity>, Object>> Formation(Entity country) const
    {
        std::map<std::uint64_t, std::pair<std::vector<Entity>, Object>> result;
        for (const auto unit : Targets(country, "dillen.country.force_node"))
        {
            Object protectedPlan;
            const auto& values = Values(unit);
            if (values.count("plan"))
            {
                const auto& plan = Member<Object>(values, "plan");
                for (const auto* key : {"active", "objectives", "hold", "stance", "air_stance", "naval_stance"})
                    if (const auto* field = plan.get(key)) protectedPlan[key] = *field;
            }
            result.emplace(unit.value, std::make_pair(Targets(unit, "dillen.force.parent"), protectedPlan));
        }
        return result;
    }
};

inline bool Check(host::StandaloneSession& session, const std::map<std::string, Entity>& countries, Entity world,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy)
{
    std::string stage = "opening";
    try
    {
        const auto& authority = session.Runtime();
        const auto revision = authority.Query().Revision();
        auto copy = authority.Query().ForkWorld(authority.RngSnapshot(), authority.Query().Tick());
        runtime::KernelRuntime engine(copy, session.Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Probe probe{session, engine, world, policy, commandPolicy};
        const auto japan = countries.at("JAP");
        const auto manchuria = countries.at("MAN");
        const auto shandong = countries.at("CSD");
        const auto opening = probe.Read(japan);
        Require(opening.headquarters.count(5020) && opening.headquarters.count(5315),
            "opening did not bind both JAP_1936 headquarters (Dalian and Tokyo)");
        const auto mainland = opening.territory.at(5020);
        const auto home = opening.territory.at(5315);
        Require(mainland != home && Member<Number>(opening.stamps.at(5020), "order") == mainland
            && Member<Number>(opening.stamps.at(5315), "order") == home, "opening headquarters overlap");
        const auto original = probe.Formation(japan);
        const auto counterpart = probe.Formation(manchuria);
        const auto neighbor = probe.Read(manchuria);
        const auto dalian = opening.provinces.at(5020);
        Require(neighbor.territory.count(4982) && !neighbor.territory.count(5020), "missing MAN border at Dalian");
        const auto [border, recipient] = probe.Border(opening, neighbor);
        const auto borderSite = opening.provinces.at(border);

        stage = "country initialization and idle hour";
        Require(!probe.Dirty(japan) && !probe.Dirty(manchuria), "dirty at opening");
        Require(probe.Theatre(japan, "hourly").effects.commands.empty(), "clean hour wrote theatre state");
        probe.Theatre(japan, "dirty");
        probe.Theatre(manchuria, "dirty");
        Require(probe.Dirty(japan) && probe.Dirty(manchuria)
            && probe.Theatre(japan, "dirty").effects.commands.empty(), "mark was lost or not idempotent");
        probe.Theatre(japan, "initialize");
        Require(!probe.Dirty(japan) && probe.Dirty(manchuria) && probe.Read(japan).territory == opening.territory,
            "country initializer crossed the subject boundary");
        probe.Partition(manchuria, "refresh");

        stage = "least infrastructure";
        const auto soviet = countries.at("SOV");
        const auto threshold = probe.Controlled(soviet, 306);
        Require(Member<Number>(std::get<Object>(probe.Field(threshold, "dillen.map.buildings", "levels").data), "infra") == 1
            && !probe.Dirty(soviet), "expected the historical one-level infrastructure at Muezerskij");
        Require(probe.Theatre(threshold, "changed").effects.commands.empty() && !probe.Dirty(soviet),
            "control change at exactly the infrastructure threshold marked theatres");

        stage = "missing historical roster";
        std::string emptyOpening;
        for (const auto& [tag, country] : countries)
        {
            if (tag == "REB" || probe.Field(country, "dillen.country.lifecycle", "active") != Value(true)
                || probe.Field(country, "dillen.country.lifecycle", "government_in_exile") != Value(false)
                || probe.Field(country, "dillen.country.officers", "empty_opening_verified") != Value(true)) continue;
            const auto roster = probe.Formation(country);
            Require(roster.size() == 2, tag + ": expected only an empty theatre and its HQ brigade");
            const auto& coverage = std::get<Object>(probe.Field(country, "dillen.force.theatre_state", "coverage").data);
            Require(Member<bool>(coverage, "awaiting_roster"), tag + ": dormant theatre not registered");
            for (const auto unit : probe.Targets(country, "dillen.country.force_node"))
                if (probe.Field(unit, "dillen.force.node", "key") == Value("startup_theatre"))
                {
                    Require(Member<std::string>(Member<Object>(probe.Values(unit), "theatre_partition"), "status") == "empty_oob",
                        tag + ": placeholder treated as a historical command");
                    emptyOpening = tag;
                }
            Require(emptyOpening == tag, tag + ": missing startup headquarters");
            probe.Theatre(country, "dirty");
            probe.Partition(country, "refresh");
            const auto vacant = probe.Read(country);
            Require(vacant.territory.empty() && vacant.headquarters.empty() && probe.Formation(country) == roster,
                tag + ": refresh invented territory or units for an empty roster");
            break;
        }
        Require(!emptyOpening.empty(), "no real empty opening available for the missing-roster check");

        stage = "rebuild";
        probe.Theatre(japan, "dirty");
        probe.Partition(japan, "build");
        const auto rebuilt = probe.Read(japan);
        Require(rebuilt.territory == opening.territory && rebuilt.headquarters == opening.headquarters,
            "unchanged rebuild lost headquarters or changed their districts");
        probe.Theatre(japan, "dirty");
        probe.Partition(japan, "refresh_keep");
        const auto kept = probe.Read(japan);
        Require(kept.territory == opening.territory && kept.headquarters == opening.headquarters,
            "front-only refresh redistributed provinces");

        stage = "running player and AI rebuild";
        probe.Apply("dillen.ai.session::initialize", world, {shandong});
        probe.CheckRebuild(shandong, "refresh");
        probe.CheckRebuild(japan, "build");
        probe.Partition(manchuria, "refresh");

        stage = "Dalian and border " + std::to_string(border) + " change control";
        probe.Theatre(dalian, "changed");
        Require(probe.Dirty(japan) && probe.Dirty(manchuria) && !probe.Dirty(shandong),
            "change did not mark the controller and adjacent owner only");
        probe.Apply("dillen.military.actor.country.controller::assign", dalian, {manchuria});
        probe.Theatre(dalian, "changed");
        probe.Theatre(borderSite, "changed");
        probe.Apply("dillen.military.actor.country.controller::assign", borderSite, {manchuria});
        probe.Theatre(borderSite, "changed");
        probe.Theatre(japan, "hourly");
        Require(!probe.Dirty(japan) && probe.Dirty(manchuria) && probe.Theatre(japan, "hourly").effects.commands.empty(),
            "one country's hour cleared its neighbour or repeated a clean calculation");
        probe.Theatre(manchuria, "hourly");
        Require(!probe.Dirty(manchuria), "recipient remained dirty after its hour");
        const auto lost = probe.Read(japan);
        const auto gained = probe.Read(manchuria);
        auto retained = opening.territory;
        retained.erase(5020);
        retained.erase(border);
        Require(lost.territory == retained && lost.headquarters == opening.headquarters,
            "loss retained a service stamp or moved another province");
        Require(gained.territory.at(5020) == gained.territory.at(4982)
            && gained.territory.at(border) == Member<Number>(gained.stamps.at(recipient), "order")
            && Member<bool>(Member<Object>(probe.Values(gained.headquarters.at(recipient)), "service_area"), std::to_string(border))
            && gained.territory.size() == neighbor.territory.size() + 2, "new controller did not use the adjacent district");

        stage = "singleton returns to its historical headquarters";
        probe.Apply("dillen.military.actor.country.controller::assign", dalian, {japan});
        probe.Apply("dillen.military.actor.country.controller::assign", borderSite, {japan});
        probe.Partition(manchuria, "refresh");
        probe.Partition(japan, "refresh");
        const auto restored = probe.Read(japan);
        Require(restored.territory == opening.territory && restored.headquarters == opening.headquarters
            && probe.Read(manchuria).territory == neighbor.territory, "restored singleton did not return to its top HQ");
        Require(probe.Formation(japan) == original && probe.Formation(manchuria) == counterpart,
            "partition changed OOB, delegation, stance or objectives");

        stage = "GUI sectors";
        const auto localFronts = probe.CheckSectors(shandong, probe.Read(shandong));
        Require(localFronts > 0, "CSD has no visible historical front");
        const auto japanFronts = probe.CheckSectors(japan, restored);
        stage = "AI consumption";
        probe.Apply("dillen.ai.lua.agents::bind", japan, {world});
        probe.Apply("dillen.ai.lua.agents::objectives", japan, {world});
        const auto bound = probe.Read(japan);
        Require(bound.territory == opening.territory && bound.headquarters == opening.headquarters,
            "agent binding rewrote authoritative districts");
        for (const auto& entry : bound.headquarters)
            Require(Member<bool>(Member<Object>(probe.Values(entry.second), "plan"), "active"),
                "AI did not bind a ready theatre");

        stage = "admission and occupied neighbour";
        const auto haiti = countries.at("HAI");
        const auto dominican = countries.at("DOM");
        const auto gonaives = probe.Controlled(haiti, 7645);
        const auto santiago = probe.Controlled(dominican, 7652);
        probe.Theatre(japan, "dirty");
        probe.Theatre(haiti, "dirty");
        probe.Theatre(dominican, "dirty");
        probe.Theatre(haiti, "admit");
        Require(!probe.Dirty(haiti) && !probe.Dirty(dominican) && probe.Dirty(japan),
            "admission missed a self-controlled neighbour or rebuilt an unrelated country");
        probe.Apply("dillen.military.actor.country.controller::assign", santiago, {haiti});
        probe.Theatre(haiti, "hourly");
        probe.Theatre(dominican, "hourly");
        probe.Theatre(gonaives, "changed");
        Require(probe.Dirty(haiti) && probe.Dirty(dominican), "change ignored the owner of the occupied neighbour");
        probe.Theatre(haiti, "admit");
        Require(!probe.Dirty(haiti) && probe.Dirty(dominican), "admission treated an occupied border as self-controlled");
        probe.Theatre(haiti, "dirty");
        probe.Theatre(dominican, "admit");
        Require(!probe.Dirty(dominican) && !probe.Dirty(haiti) && probe.Dirty(japan),
            "admission failed to start from the entrant's owned, occupied land");
        Require(authority.Query().Revision() == revision, "isolated theatre check changed the shared world");
        std::cout << "ASSEMBLY_THEATRE_REBUILD_OK headquarters=" << opening.headquarters.size()
            << " provinces=" << opening.territory.size() << " visible_fronts=" << localFronts + japanFronts
            << " empty=" << emptyOpening << " transfer=5020," << border << " threshold=306 admission=HAI,DOM" << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_THEATRE_REBUILD_FAILED " << stage << ": " << error.what() << std::endl;
        return false;
    }
}

}
