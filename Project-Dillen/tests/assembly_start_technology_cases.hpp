#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <variant>
#include <vector>
#include "assembly_service_movement_acceptance.hpp"

namespace dillen::tests::assembly_start_technology {

using assembly_service::Entity;
using assembly_service::Integer;
using assembly_service::Require;
using assembly_service::Scenario;
using assembly_service::Value;
using Definition = kernel::StaticDefinition;
using Countries = std::map<std::string, Entity>;
using Object = Value::Object;
using List = Value::List;
using Amounts = std::map<std::string, Integer>;

inline constexpr const char* projects = "dillen.country.projects";
inline constexpr const char* technology = "dillen.country.technology";

inline std::string Key(std::string text)
{
    for (auto& letter : text)
        if (letter >= 'a' && letter <= 'z') letter = static_cast<char>(letter - 'a' + 'A');
    return text;
}

inline Integer Whole(const Object& row, const char* key)
{
    return std::get<Integer>(row.at(key).data);
}

inline Integer Milli(const Value& value)
{
    if (const auto* integer = std::get_if<Integer>(&value.data)) return *integer * 1000;
    return std::llround(std::get<double>(value.data) * 1000);
}

inline Integer Amount(const Amounts& levels, const std::string& key)
{
    const auto found = levels.find(key);
    return found == levels.end() ? 0 : found->second;
}

struct Database
{
    std::vector<const Definition*> rows;
    std::set<std::string> categories;
    std::set<std::string> keys;

    explicit Database(const kernel::StaticDefinitionRegistry& catalog)
    {
        for (const auto& entry : catalog.All())
        {
            if (entry.type == kernel::StableStaticDefinitionTypeId("dillen.technology.definition"))
            {
                rows.push_back(&entry);
                keys.insert(Key(std::get<std::string>(entry.fields.at("source_key").data)));
            }
            if (entry.type != kernel::StableStaticDefinitionTypeId("dillen.technology.category_group")) continue;
            const auto& group = std::get<std::string>(entry.fields.at("source_key").data);
            if (group != "practical" && group != "theoretical") continue;
            for (const auto& item : std::get<List>(entry.fields.at("members").data))
                categories.insert(Key(std::get<std::string>(item.data)));
        }
        Require(rows.size() == 329 && keys.size() == rows.size() && !categories.empty(), "technology catalog");
        std::map<std::string, std::string> filenames;
        for (const auto* name : {"Aircraft Technology.txt", "Aircraftz Doctrines.txt", "Armour Technologies.txt",
            "ArtilleryTechnologies.txt", "History Naval Technologies.txt", "Land Doctrines.txt", "Naval Doctrines.txt",
            "Naval Technologies.txt", "Secret Weapons.txt", "Theories.txt", "_Industry Technologies.txt", "_Infantry Technologies.txt"})
            filenames.emplace(Key(name), name);
        const auto location = [&](const Definition* item) {
            const auto& path = item->source.virtualPath;
            const auto filename = path.substr(path.find_last_of("/\\") + 1);
            return std::make_tuple(filenames.at(Key(filename)), item->source.line, item->source.column);
        };
        std::sort(rows.begin(), rows.end(), [&](const Definition* left, const Definition* right) {
            return location(left) < location(right);
        });
        Integer ordinal = 0;
        std::set<std::string> files;
        for (const auto* item : rows)
        {
            const auto& source = item->source;
            Require(!source.virtualPath.empty() && source.line && std::get<Integer>(item->fields.at("source_order").data) == ordinal,
                "declaration order " + source.virtualPath + ":" + std::to_string(source.line));
            ++ordinal;
            files.insert(source.virtualPath);
        }
        Require(files.size() == filenames.size()
            && rows.at(291)->fields.at("source_key") == Value("civil_nuclear_research"), "technology file order or split declaration");
    }
};

inline Integer Term(Integer knowledge)
{
    Integer value = std::clamp<Integer>(knowledge, 0, 20000) - 5000;
    if (value <= 1000) return value / 10;
    Integer guess = value / 2;
    Integer difference;
    do
    {
        difference = guess * guess / 1000 - value;
        guess -= difference * 1000 / (2 * guess);
    }
    while (difference > value || difference < -value);
    return guess / 10;
}

inline Integer Price(const Definition& row, const Database& database, const Amounts& knowledge, Integer nuclear)
{
    const auto& fields = row.fields;
    const auto atom = fields.find("is_nuclear");
    Integer bonus = atom != fields.end() && std::get<bool>(atom->second.data) ? nuclear : 0;
    const auto& blocks = std::get<List>(fields.at("research_bonus_from").data);
    if (!blocks.empty())
        for (const auto& entry : std::get<Object>(blocks.front().data))
        {
            const auto key = Key(entry.first);
            if (database.categories.count(key)) bonus += Term(Amount(knowledge, key)) * Milli(entry.second) / 1000;
        }
    const auto difficulty = static_cast<Integer>(std::get<double>(fields.at("difficulty").data));
    return (125000 + 12500 * difficulty) * (1000 - std::min<Integer>(900, bonus)) / 1000;
}

struct Conditions
{
    const Database& database;
    const Object& receipt;
    Amounts levels;

    bool Clause(const Object& group, bool any = false) const
    {
        for (const auto& entry : group)
        {
            const auto& name = entry.first;
            if (name == "and" || name == "or" || name == "not")
            {
                for (const auto& nested : std::get<List>(entry.second.data))
                {
                    const bool matches = Clause(std::get<Object>(nested.data), name == "or");
                    if ((name == "not" ? !matches : matches) == any) return any;
                }
            }
            else if (name == "any_owned_province")
            {
                const auto& buildings = std::get<Object>(receipt.at("buildings").data);
                for (const auto& nested : std::get<List>(entry.second.data))
                {
                    const auto& test = std::get<Object>(nested.data);
                    Require(test.size() == 1, "unexpected province test");
                    const auto& kind = std::get<std::string>(test.at("has_building").data);
                    if ((std::get<Integer>(buildings.at(kind).data) > 0) == any) return any;
                }
            }
            else
            {
                const Integer required = std::get<Integer>(entry.second.data);
                Integer value;
                if (name == "num_of_ports") value = Whole(receipt, "home_ports");
                else if (name == "total_ic") value = Whole(receipt, "ic_min");
                else
                {
                    const auto key = Key(name);
                    Require(database.keys.count(key) != 0, "unknown technology condition " + name);
                    value = Amount(levels, key);
                }
                if ((value >= required) == any) return any;
            }
        }
        return !any;
    }

    bool Eligible(const Definition& row, Integer level) const
    {
        const auto& fields = row.fields;
        if (Key(std::get<std::string>(fields.at("folder").data)) == "THEORY_FOLDER"
            || level >= std::max<Integer>(1, std::get<Integer>(fields.at("max_level").data))
            || (!std::get<Integer>(fields.at("additional_offset").data) && level >= 1)) return false;
        for (const auto& block : std::get<List>(fields.at("allow").data))
            if (!Clause(std::get<Object>(block.data))) return false;
        return true;
    }
};

inline Integer Due(const Definition& row, Integer level)
{
    const auto& fields = row.fields;
    return level < 2 ? std::get<Integer>(fields.at("start_year").data)
        : std::get<Integer>(fields.at("first_offset").data) + (level - 2) * std::get<Integer>(fields.at("additional_offset").data);
}

struct Coverage
{
    Integer purchases{}, nulls{}, doubled{}, empty{}, preserved{}, ties{};
};

inline Integer Building(const Scenario& state, Entity province, const char* key)
{
    const auto* level = state.Field<Object>(province, "dillen.map.buildings", "levels").get(key);
    return level ? std::get<Integer>(level->data) : 0;
}

inline void CheckMapInputs(const Scenario& state, Entity country, const Object& receipt)
{
    std::set<std::uint64_t> owned, cores, ports;
    for (const auto province : state.Related(country, "dillen.country.core_on_region"))
        cores.insert(province.value);
    Integer reactors = 0, rockets = 0, unassigned = 0;
    for (const auto province : state.Related(country, "dillen.country.owns_region"))
    {
        owned.insert(province.value);
        if (state.Built(province, "nuclear_reactor")) ++reactors;
        if (state.Built(province, "rocket_test")) ++rockets;
        if (state.Built(province, "naval_base") && !state.Related(province, "dillen.map.port_sea").empty())
        {
            ports.insert(province.value);
            if (Building(state, province, "infra") <= 1 || state.Related(province, Scenario::control, true).empty())
                ++unassigned;
        }
    }
    const auto& buildings = std::get<Object>(receipt.at("buildings").data);
    Require(Whole(buildings, "rocket_test") == rockets && Whole(buildings, "nuclear_reactor") == reactors,
        "owned building condition");
    Integer home = 5, controlled = 5;
    for (const auto province : state.Related(country, Scenario::control))
    {
        const auto industry = Building(state, province, "industry");
        controlled += industry;
        if (owned.count(province.value) && cores.count(province.value)) home += industry;
    }
    Require(Whole(receipt, "ic_min") == home && Whole(receipt, "ic_max") == controlled
        && (home >= 50 || controlled < 50), "gun_base industry threshold");
    Integer count = unassigned;
    const auto seats = state.Related(country, "dillen.country.acting_capital");
    Require(seats.size() <= 1, "acting capital cardinality");
    if (!ports.empty() && !seats.empty() && Building(state, seats.front(), "infra") > 1)
    {
        const auto holder = state.Related(seats.front(), Scenario::control, true);
        if (!holder.empty()) count = 0;
        std::set<std::uint64_t> visited;
        std::vector<Entity> pending{seats.front()};
        while (!pending.empty() && !holder.empty())
        {
            const auto site = pending.back();
            pending.pop_back();
            if (!visited.insert(site.value).second || Building(state, site, "infra") <= 1
                || state.Related(site, Scenario::control, true) != holder) continue;
            if (ports.count(site.value)) ++count;
            for (const auto* relation : {"dillen.map.borders", "dillen.map.connection"})
                for (const bool incoming : {false, true})
                    for (const auto next : state.Related(site, relation, incoming))
                        if (!visited.count(next.value)) pending.push_back(next);
        }
    }
    Require(Whole(receipt, "home_ports") == count, "home ports expected=" + std::to_string(count));
}

inline void CheckCountry(const Scenario& state, const Database& database, Entity country, const std::string& tag,
    Integer year, Integer month, Coverage& coverage)
{
    const auto& receipt = state.Field<Object>(country, technology, "opening_purchase");
    Require(receipt.get("status") && receipt.at("status") == Value("applied"),
        "missing/unsupported purchase: " + Scenario::Describe(receipt.get("reason")));
    Require(Whole(receipt, "year") == year && Whole(receipt, "month") == month && Whole(receipt, "start_year") == 1931,
        "bookmark/defines date");
    Integer leadership = 0;
    for (const auto region : state.Related(country, "dillen.country.core_on_region"))
    {
        const auto* amount = state.Field<Object>(region, "dillen.map.base_values", "amounts").get("leadership");
        if (amount) leadership += Milli(*amount);
    }
    const Integer years = (year - 1931) * 1000 + (month * 1000 - 2000) * 1000 / 12000 + 2000;
    Integer balance = years * 3650 / 1000 * std::min<Integer>(leadership, 5000) / 1000;
    Require(Whole(receipt, "core_raw") == leadership && Whole(receipt, "initial_raw") == balance, "core leadership budget");
    CheckMapInputs(state, country, receipt);
    Require(Whole(receipt, "nuclear_raw") == 0, "unexpected pre-distribution nuclear bonus");
    const auto& purchases = std::get<List>(receipt.at("purchases").data);
    if (balance == 0) ++coverage.empty;
    const auto& prior = std::get<Object>(receipt.at("prior_levels").data);
    const auto& progress = state.Field<Object>(country, projects, "research_progress");
    for (const auto& before : std::get<Object>(receipt.at("prior_progress").data))
        Require(progress.get(before.first) && progress.at(before.first) == before.second, "lost progress " + before.first);
    Conditions conditions{database, receipt, {}};
    for (const auto& entry : prior) conditions.levels[Key(entry.first)] = std::get<Integer>(entry.second.data);
    coverage.preserved += static_cast<Integer>(prior.size());
    Amounts knowledge;
    for (const auto& entry : state.Field<Object>(country, projects, "knowledge"))
        knowledge[Key(entry.first)] = Milli(entry.second);
    const auto& sharing = state.Field<Object>(country, "dillen.country.political_leadership", "sharing");
    if (const auto* providers = sharing.get("providers"))
        for (const auto& entry : std::get<Object>(providers->data))
        {
            const auto& provider = std::get<Object>(entry.second.data);
            const auto sender = std::get<kernel::MechanismReference>(provider.at("sender").data);
            const auto* shared = state.Field<Object>(Entity{sender.value}, projects, "knowledge").get(entry.first);
            if (shared) knowledge[Key(entry.first)] = std::max(knowledge[Key(entry.first)], Milli(*shared));
        }
    std::vector<Integer> prices;
    for (const auto* row : database.rows)
        prices.push_back(Price(*row, database, knowledge, Whole(receipt, "nuclear_raw")));
    std::size_t next = 0;
    bool boughtNull = false;
    while (balance > 0)
    {
        Integer best = boughtNull ? 99999000 : 125000;
        std::size_t winner = 0;
        bool tie = false;
        for (std::size_t index = 0; index < database.rows.size(); ++index)
        {
            const auto& row = *database.rows[index];
            const auto& key = std::get<std::string>(row.fields.at("source_key").data);
            const Integer level = Amount(conditions.levels, Key(key));
            if (Due(row, level) >= year || !conditions.Eligible(row, level)) continue;
            const Integer score = prices[index] * (Due(row, level + 1) >= year ? 2 : 1);
            if (score == best) tie = true;
            if (score >= best) continue;
            best = score;
            winner = index + 1;
            tie = false;
        }
        if (best == 99999000) break;
        const auto key = winner ? std::get<std::string>(database.rows.at(winner - 1)->fields.at("source_key").data)
            : std::string("notech");
        const auto cost = winner ? prices.at(winner - 1) : 125000;
        const Integer level = winner ? ++conditions.levels[Key(key)] : 1;
        const auto stage = "purchase " + std::to_string(next + 1) + " expected=" + key + ":" + std::to_string(level);
        Require(next < purchases.size(), stage + " missing");
        const auto& item = std::get<Object>(purchases.at(next).data);
        Require(item.at("key") == Value(key) && Whole(item, "level") == level
            && Whole(item, "source_order") == static_cast<Integer>(winner) - 1, stage + " got=" + Scenario::Describe(item.get("key")));
        Require(Whole(item, "ranked_raw") == best && Whole(item, "cost_raw") == cost, stage + " price");
        if (!winner) { boughtNull = true; ++coverage.nulls; }
        if (cost != best) ++coverage.doubled;
        if (tie) ++coverage.ties;
        Require(cost >= 100, stage + " nonpositive debit");
        balance -= cost / 100;
        ++coverage.purchases;
        ++next;
    }
    Require(next == purchases.size() && Whole(receipt, "remaining_raw") == balance
        && Whole(receipt, "null_level") == (boughtNull ? 1 : 0), "ledger mismatch");
    const auto& live = state.Field<Object>(country, projects, "levels");
    Require(!live.get("notech") && live.size() == conditions.levels.size()
        && live == state.Field<Object>(country, technology, "source_levels"), "published levels");
    for (const auto* row : database.rows)
    {
        const auto& key = std::get<std::string>(row->fields.at("source_key").data);
        const auto expected = conditions.levels.find(Key(key));
        if (expected != conditions.levels.end())
            Require(live.get(key) && std::get<Integer>(live.at(key).data) == expected->second, "installed level " + key);
    }
    if (tag == "GER")
    {
        Require(Whole(prior, "mobile_warfare") == (year == 1936 ? 2 : 5)
            && Whole(prior, "industral_efficiency") == (year == 1936 ? 4 : 7), "explicit German levels");
        Require(Whole(receipt, "initial_raw") == (year == 1936 ? 126235 : 234200) && Whole(receipt, "home_ports") > 0,
            "German budget or home port");
    }
    if (tag == "CQM")
        Require(Whole(prior, "militia_support") == 1 && Whole(live, "militia_support") >= 2
            && Whole(receipt, "home_ports") == 0 && next == (year == 1936 ? 9u : 16u)
            && balance == (year == 1936 ? -1586 : -1453), "CQM opening purchases");
    if (tag == "SLO")
        Require(prior.empty() && leadership == (year == 1936 ? 0 : 400) && next == (year == 1936 ? 0u : 11u)
            && balance == (year == 1936 ? 0 : -1264), "SLO history-free opening");
    if (tag == "USA")
        Require(Whole(receipt, "ic_min") >= 50 && !prior.get("gun_base") && Whole(live, "gun_base") == 1,
            "US industry prerequisite");
}

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy)
{
    const Scenario state{session.Runtime(), policy, commandPolicy};
    std::string subject = "opening";
    try
    {
        const Entity world{worldId};
        state.CheckClock(world);
        const auto origin = state.Field<Integer>(world, "dillen.world.clock", "origin_units");
        const bool first = origin == (1936 - 1) * 365 * 24;
        Require((first || origin == ((1941 - 1) * 365 + 340) * 24)
            && state.Field<Integer>(world, "dillen.world.clock", "origin_tick") == static_cast<Integer>(state.engine.Query().Tick()),
            "requires untouched 1936.1.1 or 1941.12.7");
        Require(countries.size() == 146 && countries.count("GER") && countries.count("USA")
            && countries.count("CQM") && countries.count("SLO"), "requires full country map");
        const Database database(session.StaticDefinitions());
        Coverage coverage;
        for (const auto& entry : countries)
        {
            subject = entry.first;
            CheckCountry(state, database, entry.second, entry.first, first ? 1936 : 1941, first ? 1 : 12, coverage);
        }
        subject = "coverage";
        Require(coverage.purchases && coverage.nulls && coverage.ties && coverage.empty && coverage.preserved
            && (!first || coverage.doubled), "missing opening cases");
        std::cout << "ASSEMBLY_START_TECHNOLOGY date=" << (first ? "1936.1.1" : "1941.12.7")
            << " countries=" << countries.size() << " purchases=" << coverage.purchases << " nulls=" << coverage.nulls
            << " ties=" << coverage.ties << " doubled=" << coverage.doubled << " explicit=" << coverage.preserved
            << " no_budget=" << coverage.empty << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_START_TECHNOLOGY_FAILED " << subject << ": " << error.what() << std::endl;
        return false;
    }
}

}
