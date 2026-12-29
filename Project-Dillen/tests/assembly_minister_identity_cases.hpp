#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <variant>
#include <vector>
#include "algorithm_execution_budget.hpp"
#include "assembly_service_movement_acceptance.hpp"
#include "query_evaluator.hpp"

namespace dillen::tests::assembly_minister_identity {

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

inline void CheckOpeningTerms(const Scenario& state, const Countries& countries, parser::NativeStateDate date)
{
    const auto anchor = [&](const std::string& tag) -> const List& {
        const auto& politics = state.Field<Object>(countries.at(tag), "dillen.country.political_values", "values");
        const auto found = politics.find("last_election");
        const auto* value = found == politics.end() ? nullptr : std::get_if<List>(&found->second.data);
        Require(value && value->size() == 3, tag + " missing election date");
        return *value;
    };
    for (const auto& entry : countries)
        for (const auto& part : anchor(entry.first))
            Require(std::get<Integer>(part.data) > 0, entry.first + " invalid election date");
    const auto expected = [](Integer year, Integer month, Integer day) {
        return List{Value(year), Value(month), Value(day)};
    };
    Require(anchor("SOV") == expected(date.year, date.month, date.day), "missing election should anchor at opening");
    if (date.year == 1944)
        Require(anchor("USA") == expected(1940, 11, 5), "OOB election did not override national election date");
    if (date.year == 1941 && date.month == 12 && date.day == 7)
        Require(anchor("USA") == expected(1940, 11, 8), "applied USA_DayOfInfamy before the 1941.12.11 OOB change");
    if (date.year == 1936)
        Require(anchor("USA") == expected(1932, 11, 8), "term advanced before polling day");
    if (date.year == 1944)
        Require(anchor("CAN") == expected(1940, 10, 14), "historical election did not advance by whole terms");
    std::cout << "ASSEMBLY_OPENING_TERMS countries=" << countries.size() << " year=" << date.year
              << " USA_day=" << std::get<Integer>(anchor("USA").back().data) << std::endl;
}

inline constexpr std::array<const char*, 10> posts{
    "head_of_state", "head_of_government", "foreign_minister", "armament_minister", "minister_of_security",
    "minister_of_intelligence", "chief_of_staff", "chief_of_army", "chief_of_navy", "chief_of_air"};

struct Profile
{
    std::string tag;
    std::string name;
    std::string picture;
    std::map<std::string, std::string> traits;
    std::string party = "paternal_autocrat";
};

struct Collision
{
    Integer id;
    Profile first;
    Profile other;
};

inline const Collision collisions[]{
    {504001,
        {"ROC", "蒋介石", "M52002", {{"head_of_state", "powerful_imperium"}, {"head_of_government", "backroom_backstabber"}}},
        {"CNM", "马鸿逵", "L50235", {{"head_of_state", "power_hungry_demagogue"}, {"chief_of_army", "old_general"},
            {"armament_minister", "administrative_genius"}, {"minister_of_intelligence", "research_specialist"}}}},
    {504006,
        {"ROC", "周至柔", "M52010", {{"chief_of_air", "army_aviation_doctrine"}}},
        {"CNM", "马鸿宾", "L50236", {{"head_of_state", "political_protege"}, {"head_of_government", "compassionate_gentleman"},
            {"foreign_minister", "apologetic_clerk"}}}},
    {504007,
        {"ROC", "宋子文", "M52024", {{"head_of_state", "autocratic_charmer"}, {"head_of_government", "political_protege"},
            {"foreign_minister", "the_cloak_n_dagger_schemer"}}, "social_conservative"},
        {"CQM", "马步青", "M504007", {{"chief_of_staff", "the_cloak_n_dagger_schemer"}, {"armament_minister", "guns_and_butter_doctrine"}}}},
    {504009,
        {"ROC", "孔祥熙", "M52030", {{"head_of_government", "silent_workhorse"}, {"minister_of_security", "man_of_the_people"}}},
        {"CQM", "马步芳", "M504009", {{"head_of_state", "ruthless_powermonger"}, {"minister_of_security", "prince_of_terror"},
            {"minister_of_intelligence", "dismal_enigma"}, {"foreign_minister", "the_cloak_n_dagger_schemer"}}}},
    {3000041,
        {"CGX", "廖磊", "L50193", {{"chief_of_army", "static_defence_doctrine"}}},
        {"CJC", "宋哲元", "L50272", {{"head_of_state", "weary_stiff_neck"}}}},
    {3000042,
        {"CGX", "王公度", "M3000042", {{"minister_of_intelligence", "political_specialist"}}},
        {"CJC", "秦德纯", "L50293", {{"head_of_government", "political_protege"}, {"minister_of_intelligence", "dismal_enigma"}}}},
    {3000052,
        {"CNM", "马敦静", "L4000172", {{"chief_of_staff", "corrupt_kleptocrat"}}},
        {"CDB", "邵力子", "M3000048", {{"foreign_minister", "ideological_crusader"}}}},
    {3000053,
        {"CNM", "卢忠良", "L4000171", {{"minister_of_security", "silent_lawyer"}}},
        {"CDB", "邓宝珊", "L50285", {{"minister_of_security", "man_of_the_people"}}}},
    {3000054,
        {"CQM", "马继援", "M3000054", {{"head_of_government", "military_entrepreneur"}, {"chief_of_staff", "school_of_psychology"}}},
        {"CDB", "王以哲", "L50319", {{"minister_of_intelligence", "technical_specialist"}, {"chief_of_staff", "school_of_fire_support"}}}},
    {3000055,
        {"CQM", "马步銮", "L4000181", {{"minister_of_security", "silent_lawyer"}, {"chief_of_army", "infantry_proponent"}}},
        {"CDB", "于学忠", "L503018", {{"chief_of_army", "guns_and_butter_doctrine"}}}}
};

struct Nation
{
    std::string tag;
    std::array<Integer, posts.size()> holders;
    std::vector<Integer> pool;
};

inline const Nation openingNations[]{
    {"ROC", {504001, 504001, 504002, 504003, 504003, 504004, 504010, 504016, 504005, 504006}, {}},
    {"CNM", {504006, 504006, 504006, 504001, 3000053, 504001, 3000052, 504001, 0, 0},
        {504006, 504001, 3000052, 3000053}},
    {"CGX", {502002, 502001, 502002, 502005, 502003, 3000042, 502007, 3000041, 0, 0},
        {502001, 502002, 502003, 502005, 502007, 3000041, 3000042}},
    {"CJC", {3000041, 3000042, 3000044, 3000045, 3000046, 3000042, 3000044, 3000043, 0, 0},
        {3000041, 3000042, 3000043, 3000044, 3000045, 3000046}},
    {"CQM", {504009, 3000054, 504009, 504007, 504009, 504009, 3000054, 3000055, 0, 0},
        {504009, 504007, 3000054, 3000055}},
    {"CDB", {3000050, 3000051, 3000052, 3000051, 3000053, 3000054, 3000054, 3000055, 0, 0},
        {3000050, 3000051, 3000052, 3000053, 3000054, 3000055}}
};

inline const Profile* Local(const std::string& tag, Integer number)
{
    for (const auto& pair : collisions)
        if (pair.id == number)
        {
            if (pair.first.tag == tag) return &pair.first;
            if (pair.other.tag == tag) return &pair.other;
        }
    return nullptr;
}

template<class Type>
inline const Type& Read(const Object& row, const std::string& key, const std::string& label)
{
    const auto* field = row.get(key);
    const auto* value = field ? std::get_if<Type>(&field->data) : nullptr;
    Require(value != nullptr, label + " missing or mistyped " + key + "=" + Scenario::Describe(field));
    return *value;
}

inline void Expect(const Object& row, const std::string& key, const std::string& expected, const std::string& label)
{
    const auto& actual = Read<std::string>(row, key, label);
    Require(actual == expected, label + " " + key + " expected=" + expected + " actual=" + actual);
}

inline const Object& Unique(const List& rows, const char* key, const Value& expected, const std::string& label)
{
    const Object* found = nullptr;
    for (const auto& entry : rows)
    {
        const auto& row = std::get<Object>(entry.data);
        const auto* field = row.get(key);
        if (!field || *field != expected) continue;
        Require(!found, label + " duplicate row");
        found = &row;
    }
    Require(found != nullptr, label + " missing row");
    return *found;
}

struct Cases
{
    host::StandaloneSession& session;
    const Scenario& state;
    const Countries& countries;
    std::map<Integer, Entity> people{};
    static constexpr const char* identity = "dillen.person.identity";
    static constexpr const char* choose = "dillen.assembly.cabinet::choose";

    List Rows(const std::string& name, Entity country, const Object& inputs = {}) const
    {
        for (const auto& asset : session.PresentationAssets())
            for (const auto& query : asset.queries)
                if (query.name == name)
                {
                    kernel::CompiledQueryBinding binding;
                    std::string detail;
                    if (!kernel::CompileQueryBinding(query.binding, session.Catalog(), binding, detail))
                        throw std::runtime_error(name + ": " + detail);
                    runtime::AlgorithmExecutionBudget budget(state.policy);
                    const auto kind = country.value ? kernel::QuerySubjectKind::Entity : kernel::QuerySubjectKind::World;
                    const auto result = runtime::EvaluateQueryBinding(binding, state.engine.Query(), session.Catalog(),
                        {kind, country.value}, budget, {}, &inputs);
                    Require(result || result.status == runtime::QueryEvaluationStatus::Empty,
                        name + " status=" + std::to_string(static_cast<int>(result.status)) + " " + result.message);
                    List rows;
                    for (const auto& item : result.items) rows.push_back(item.value);
                    return rows;
                }
        throw std::runtime_error("missing query " + name);
    }

    Integer Identify(const Reference& person, const std::string& label)
    {
        const Entity entity{person.value};
        Require(person == state.Reference(entity), label + " invalid person reference");
        const auto number = state.Field<Integer>(entity, identity, "source_id");
        Require(people.emplace(number, entity).first->second == entity, label + " split identity " + std::to_string(number));
        return number;
    }

    void CheckSources() const
    {
        for (const auto& pair : collisions)
        {
            const auto number = std::to_string(pair.id);
            Require(people.count(pair.id) == 1, "unobserved identity " + number);
            const auto& sources = state.Field<Object>(people.at(pair.id), identity, "post_sources");
            for (const auto* expected : {&pair.first, &pair.other})
            {
                const auto label = expected->tag + " source " + number;
                const auto& fields = Read<Object>(sources, expected->tag, label);
                Expect(fields, "name", expected->name, label);
                Expect(fields, "picture", expected->picture, label);
                Expect(fields, "ideology", expected->party, label);
                for (const auto* post : posts)
                {
                    const auto trait = expected->traits.find(post);
                    if (trait == expected->traits.end())
                        Require(!fields.get(post), label + " borrowed " + post);
                    else
                    {
                        const auto& types = Read<List>(fields, post, label);
                        Require(!types.empty() && types.front() == Value(trait->second), label + " wrong type " + post);
                    }
                }
            }
            Require(sources.get("fallback") && *sources.get("fallback") == sources.at(pair.first.tag),
                number + " history fallback must be " + pair.first.tag);
        }
    }

    void CheckProjection(const Object& row, const Profile& expected, const std::string& post, const std::string& label) const
    {
        Expect(row, "gov.title_key", post, label);
        Expect(row, "gov.name", expected.name, label);
        Expect(row, "gov.portrait_key", expected.picture, label);
        Expect(row, "gov.party_name_key", expected.party, label);
        Expect(row, "gov.trait_key", expected.traits.at(post), label);
    }

    void CheckChoices(const Nation& nation, const List& pool)
    {
        const auto country = countries.at(nation.tag);
        const auto parties = Rows("gov.political_legend", country);
        for (std::size_t index = 0; index < posts.size(); ++index)
        {
            const std::string post = posts[index];
            const auto label = nation.tag + " choices " + post;
            const auto rows = Rows("minister_list_select_new", {}, {{"pool", Value(pool)}, {"parties", Value(parties)},
                {"popup", Value("cabinet")}, {"post", Value(post)}});
            std::set<Integer> seen;
            for (const auto& entry : rows)
            {
                const auto& row = std::get<Object>(entry.data);
                const auto number = Identify(Read<Reference>(row, "id", label), label);
                const auto detail = label + " id=" + std::to_string(number);
                Require(std::find(nation.pool.begin(), nation.pool.end(), number) != nation.pool.end(), detail + " outside local roster");
                Require(seen.insert(number).second, detail + " duplicate candidate");
                if (const auto* expected = Local(nation.tag, number))
                {
                    Require(expected->traits.count(post) == 1, detail + " borrowed post");
                    CheckProjection(row, *expected, post, detail);
                    Require(Read<bool>(row, "gov.can_appoint", detail) == (nation.holders[index] != number),
                        detail + " wrong appointment eligibility");
                }
            }
            for (const auto number : nation.pool)
                if (const auto* expected = Local(nation.tag, number))
                    Require(seen.count(number) == expected->traits.count(post), label + " missing or foreign candidate " + std::to_string(number));
        }
    }

    void CheckNation(const Nation& nation, bool checkChoices)
    {
        const auto country = countries.at(nation.tag);
        const auto& government = state.Field<std::string>(country, "dillen.country.government", "identifier");
        Require(government == (nation.tag == "ROC" ? "" : "chinese_warlord"), nation.tag + " government=" + government);
        const auto pool = Rows("gov.minister_pool", country, {{"page", Value("politics")}});
        Require(pool.size() == nation.pool.size(), nation.tag + " player pool expected=" + std::to_string(nation.pool.size())
            + " actual=" + std::to_string(pool.size()));
        std::set<Integer> seen;
        for (const auto& entry : pool)
        {
            const auto& row = std::get<Object>(entry.data);
            const auto number = Identify(Read<Reference>(row, "id", nation.tag), nation.tag);
            const auto label = nation.tag + " pool id=" + std::to_string(number);
            const auto order = Read<Integer>(row, "order", label);
            Require(Read<Reference>(row, "owner", label) == state.Reference(country) && seen.insert(number).second
                && order > 0 && order <= static_cast<Integer>(nation.pool.size())
                && nation.pool[static_cast<std::size_t>(order - 1)] == number, label + " wrong owner/order=" + std::to_string(order));
            if (const auto* expected = Local(nation.tag, number))
            {
                const auto& profile = Read<Object>(row, "profile", label);
                Expect(profile, "name", expected->name, label);
                Expect(profile, "picture", expected->picture, label);
                Expect(row, "party", expected->party, label);
            }
        }
        const auto cabinet = Rows("gov.cabinet", country, {{"pool", Value(pool)}});
        const auto holders = Rows("ledger.ministers.people", country);
        const auto traits = Rows("ledger.ministers.personalities", country);
        const auto parties = Rows("ledger.ministers.ideologies", country);
        const auto& modifiers = state.Field<Object>(country, "dillen.country.modifier_inputs", "minister_sources");
        Require(cabinet.size() == posts.size(), nation.tag + " cabinet rows=" + std::to_string(cabinet.size()));
        for (std::size_t index = 0; index < posts.size(); ++index)
        {
            const std::string post = posts[index];
            const auto number = nation.holders[index];
            const auto label = nation.tag + " " + post + " expected=" + std::to_string(number);
            const auto related = state.Related(country, ("dillen.country." + post).c_str());
            const auto& seat = Unique(cabinet, "gov.title_key", Value(post), label + " cabinet");
            Require(related.size() == (number ? 1u : 0u) && Read<bool>(seat, "gov.has_holder", label) == (number != 0),
                label + " relations=" + std::to_string(related.size()) + " inconsistent vacancy");
            if (!number) continue;
            const auto person = state.Reference(related.front());
            const auto actual = Identify(person, label);
            Require(actual == number, label + " actual=" + std::to_string(actual));
            const auto* expected = Local(nation.tag, number);
            if (!expected) continue;
            CheckProjection(seat, *expected, post, label);
            const auto& trait = expected->traits.at(post);
            const auto type = kernel::StableStaticDefinitionTypeId("dillen.minister_type.definition");
            const auto id = kernel::StableStaticDefinitionId(type, "dillen.minister_type." + trait);
            Require(Read<Reference>(modifiers, post, label) == kernel::MakeStaticDefinitionReference(type, id),
                label + " wrong modifier source " + trait);
            const auto& holder = Unique(holders, "job", Value(post), label + " ledger");
            Require(Read<Reference>(holder, "person", label) == person, label + " ledger person");
            Expect(holder, "name", expected->name, label + " ledger");
            const auto& key = holder.at("id");
            Expect(Unique(traits, "id", key, label + " ledger trait"), "personality", trait, label);
            Expect(Unique(parties, "id", key, label + " ledger party"), "ideology", expected->party, label);
        }
        if (checkChoices && !nation.pool.empty()) CheckChoices(nation, pool);
    }

    void CheckForeignHistory()
    {
        const auto country = countries.at("CWJ");
        const auto links = state.Related(country, "dillen.country.chief_of_staff");
        Require(links.size() == 1 && Identify(state.Reference(links.front()), "CWJ history") == 600001,
            "CWJ must retain foreign historical chief_of_staff=600001");
        Require(links == state.Related(countries.at("CXM"), "dillen.country.head_of_state"),
            "CWJ historical minister does not resolve to CXM's 600001");
        const auto pool = Rows("gov.minister_pool", country, {{"page", Value("politics")}});
        for (const auto& entry : pool)
            Require(Read<Reference>(std::get<Object>(entry.data), "id", "CWJ pool") != state.Reference(links.front()),
                "CWJ borrowed CXM's 600001 into the pool");
        const auto cabinet = Rows("gov.cabinet", country, {{"pool", Value(pool)}});
        const auto& seat = Unique(cabinet, "gov.title_key", Value("chief_of_staff"), "CWJ");
        Require(Read<bool>(seat, "gov.has_holder", "CWJ"), "CWJ historical holder shown as vacant");
        Expect(seat, "gov.name", "马虎山", "CWJ history");
        Expect(seat, "gov.portrait_key", "L50236", "CWJ history");
        Expect(seat, "gov.trait_key", "", "CWJ history");
        Require(!state.Field<Object>(country, "dillen.country.modifier_inputs", "minister_sources").get("chief_of_staff"),
            "CWJ invented chief_of_staff modifier");
    }

    void CheckHolder(const std::string& tag, const std::string& post, Integer expected)
    {
        const auto holders = state.Related(countries.at(tag), ("dillen.country." + post).c_str());
        const auto label = tag + " " + post;
        Require(holders.size() == (expected ? 1u : 0u), label + " wrong vacancy");
        if (!expected) return;
        const auto actual = Identify(state.Reference(holders.front()), label);
        Require(actual == expected, label + " expected=" + std::to_string(expected) + " actual=" + std::to_string(actual));
    }

    void AtHour(Entity world, std::uint64_t elapsed) const
    {
        const auto tick = static_cast<std::uint64_t>(state.Field<Integer>(world, "dillen.world.clock", "origin_tick")) + elapsed;
        Require(state.engine.ApplyImmediate(kernel::WorldTransaction{}, tick) && state.engine.Query().Tick() == tick,
            "minister clock failed at hour " + std::to_string(elapsed));
    }

    void CheckRefillOrder(Entity world)
    {
        state.CheckClock(world);
        Require(state.Field<Integer>(world, "dillen.world.clock", "origin_units") == Integer{1935} * 365 * 24,
            "minister order requires the 1936 opening");
        const auto* appoint = "dillen.assembly.cabinet::appoint";
        state.Apply(appoint, state.Arguments(countries.at("AFG"), {}));
        CheckHolder("AFG", "foreign_minister", 54026);
        AtHour(world, 365 * 24);
        state.Apply(appoint, state.Arguments(countries.at("AFG"), {}));
        CheckHolder("AFG", "foreign_minister", 54025);
        CheckHolder("AFG", "armament_minister", 54025);
        state.Apply(appoint, state.Arguments(countries.at("IRQ"), {}));
        CheckHolder("IRQ", "minister_of_security", 91106);
    }

    void FrenchDefections(Entity world)
    {
        const auto france = countries.at("FRA");
        const auto vichy = countries.at("VIC");
        const auto* owns = "dillen.country.owns_region";
        const auto& relations = state.engine.Query().Relations();
        kernel::WorldTransaction fixture;
        if (state.Related(vichy, owns).empty())
        {
            const auto title = kernel::StableRelationTypeId(owns);
            const auto& lands = relations.Outgoing(title, france);
            const auto capital = state.Related(france, "dillen.country.capital_region");
            const auto region = std::find_if(lands.begin(), lands.end(), [&](const auto link) {
                return capital.empty() || relations.Find(link)->target != capital.front();
            });
            Require(region != lands.end(), "no French region for the Vichy event");
            fixture.commands.push_back(kernel::WorldCommand::RemoveRelation(*region));
            fixture.commands.push_back(kernel::WorldCommand::AddRelation(title, vichy, relations.Find(*region)->target));
        }
        const auto& ministers = state.engine.Query().Entities().FindByType(kernel::StableEntityTypeId("dillen.person"));
        const auto historical = std::find_if(ministers.begin(), ministers.end(), [&](Entity minister) {
            return state.Field<Integer>(minister, identity, "source_id") == 2034;
        });
        const auto office = kernel::StableRelationTypeId("dillen.country.head_of_government");
        const auto& seats = relations.Outgoing(office, france);
        Require(historical != ministers.end() && seats.size() == 1, "missing French historical cabinet fixture");
        fixture.commands.push_back(kernel::WorldCommand::RemoveRelation(seats.front()));
        fixture.commands.push_back(kernel::WorldCommand::AddRelation(office, france, *historical));
        Require(static_cast<bool>(state.engine.ApplyImmediate(fixture, state.engine.Query().Tick())), "FRA 2901 fixture failed");
        CheckHolder("FRA", "head_of_government", 2034);
        CheckHolder("FRA", "foreign_minister", 2003);
        const auto event = kernel::StableContextProgramId("dillen.events::2901");
        const auto result = state.engine.ApplyContextProgram(event, kernel::StableContextEntryId(event, "$index:0"),
            state.Arguments(france, {france, france, world}), state.engine.Query().Tick(), state.commandPolicy);
        Require(static_cast<bool>(result), "FRA 2901 " + result.precondition.message + " " + result.effects.message);
    }

    void CheckDismissals(bool alreadyJoined)
    {
        const auto& removed = state.Field<List>(countries.at("FRA"), "dillen.country.political_pools", "removed_ministers");
        Require(std::count(removed.begin(), removed.end(), Value(Integer{2003})) == 1, "FRA did not remove the incumbent");
        for (const Integer number : {2034, 2112})
            Require(std::count(removed.begin(), removed.end(), Value(number)) == (alreadyJoined ? 1 : 0),
                "FRA wrong dismissal for " + std::to_string(number));
        CheckHolder("FRA", "foreign_minister", 0);
        CheckHolder("FRA", "head_of_government", 0);
        CheckHolder("FRA", "armament_minister", 2004);
    }

    void CheckFrenchPool(bool joined)
    {
        const auto pool = Rows("gov.minister_pool", countries.at("FRA"), {{"page", Value("politics")}});
        std::set<Integer> members;
        for (const auto& entry : pool)
            members.insert(Identify(Read<Reference>(std::get<Object>(entry.data), "id", "FRA pool"), "FRA pool"));
        Require(!members.count(2003) && members.count(2034) == (joined ? 1u : 0u), "FRA pool ignored entry or dismissal date");
    }

    void Choose(const std::string& tag, Integer number, const std::string& post, bool allowed) const
    {
        const auto country = countries.at(tag);
        const auto person = people.at(number);
        const auto label = tag + " choose " + post + "=" + std::to_string(number);
        auto arguments = state.Arguments(country, {person});
        arguments.inputs["post"] = Value(post);
        Require(state.Predicate(choose, arguments) == allowed, label + " wrong trigger");
        if (!allowed) return;
        state.Apply(choose, arguments);
        Require(state.Related(country, ("dillen.country." + post).c_str()) == std::vector<Entity>{person}
            && !state.Predicate(choose, arguments), label + " not committed or repeatable");
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const Scenario state{session.Runtime(), policy, commandPolicy};
    const persistence::RuntimePersistenceService storage;
    const auto load = [&](const Save& bytes) {
        Require(static_cast<bool>(storage.Load(state.engine, bytes)), "minister identity load");
    };
    const auto save = [&] {
        Save bytes;
        Require(static_cast<bool>(storage.Save(state.engine, bytes)), "minister identity save");
        return bytes;
    };
    std::string stage = "opening";
    bool passed = false;
    try
    {
        load(opening);
        Require(state.Field<bool>(Entity{worldId}, "dillen.world.clock", "initialized"), "missing opening clock");
        Cases cases{session, state, countries};
        for (const auto& nation : openingNations)
        {
            stage = "opening " + nation.tag;
            cases.CheckNation(nation, true);
        }
        stage = "local and first declarations";
        cases.CheckSources();
        stage = "foreign history";
        cases.CheckForeignHistory();
        stage = "appointment guards";
        cases.Choose("CNM", 504001, "head_of_government", false);
        cases.Choose("CGX", 3000041, "head_of_state", false);
        cases.Choose("CQM", 3000054, "minister_of_intelligence", false);
        cases.Choose("CDB", 3000055, "minister_of_security", false);
        stage = "CNM appointment";
        cases.Choose("CNM", 504001, "head_of_state", true);
        stage = "CQM appointment";
        cases.Choose("CQM", 3000055, "minister_of_security", true);
        stage = "save and reload";
        load(save());
        for (auto nation : openingNations)
        {
            stage = "reloaded " + nation.tag;
            if (nation.tag == "CNM") nation.holders[0] = 504001;
            if (nation.tag == "CQM") nation.holders[4] = 3000055;
            cases.CheckNation(nation, nation.tag == "CNM" || nation.tag == "CQM");
        }
        stage = "reloaded declarations";
        cases.CheckSources();
        stage = "reloaded foreign history";
        cases.CheckForeignHistory();
        stage = "cabinet pool order";
        const Entity world{worldId};
        cases.CheckRefillOrder(world);
        stage = "dismissal before entry";
        cases.AtHour(world, 4 * 365 * 24 - 1);
        cases.FrenchDefections(world);
        cases.CheckDismissals(false);
        cases.CheckFrenchPool(false);
        stage = "vacancies after reload";
        load(save());
        cases.CheckDismissals(false);
        cases.Choose("FRA", 2034, "head_of_government", false);
        cases.CheckHolder("AFG", "foreign_minister", 54025);
        stage = "entry after early dismissal";
        cases.AtHour(world, 4 * 365 * 24);
        cases.CheckFrenchPool(true);
        cases.Choose("FRA", 2034, "head_of_government", true);
        cases.CheckHolder("FRA", "foreign_minister", 0);
        stage = "dismissal on entry date";
        load(opening);
        cases.AtHour(world, 5 * 365 * 24);
        cases.FrenchDefections(world);
        cases.CheckDismissals(true);
        cases.CheckFrenchPool(false);
        cases.Choose("FRA", 2034, "head_of_government", false);
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_MINISTER_IDENTITY_FAILED " << stage << " " << error.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "ASSEMBLY_MINISTER_IDENTITY_FAILED " << stage << " unexpected exception" << std::endl;
    }
    try
    {
        load(opening);
        Require(save() == opening, "opening bytes changed");
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_MINISTER_IDENTITY_RESTORE_FAILED " << error.what() << std::endl;
        return false;
    }
    if (passed) std::cout << "ASSEMBLY_MINISTER_IDENTITY_OK collisions=10 appointments=3 foreign_history=ok reload=ok restored=ok"
        << " refill_order=ok dismissal_dates=ok" << std::endl;
    return passed;
}

}
