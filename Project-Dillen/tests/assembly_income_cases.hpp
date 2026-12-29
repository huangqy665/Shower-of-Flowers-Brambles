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

#include "algorithm_execution_budget.hpp"
#include "standalone_session.hpp"

namespace dillen::tests::assembly_income {

using Entity = kernel::EntityId;
using Reference = kernel::MechanismReference;
using Value = kernel::MechanismValue;
using Object = Value::Object;
using Integer = std::int64_t;
using Policy = kernel::AlgorithmExecutionPolicy;

inline constexpr auto daily = "dillen.country.daily";
inline constexpr auto supply = "dillen.country.supply";
inline constexpr auto local = "dillen.supply.province";
inline constexpr auto stocks = "dillen.country.stockpiles";
inline constexpr auto startup = "dillen.country.startup_production";
inline constexpr const char* resources[] = {"energy", "metal", "rare_materials", "crude_oil"};

inline void Require(bool passed, const std::string& reason)
{
    if (!passed) throw std::runtime_error(reason);
}

template<class Type>
inline const Type& Read(const Object& row, const std::string& key)
{
    const auto* value = row.get(key);
    const auto* typed = value ? std::get_if<Type>(&value->data) : nullptr;
    Require(typed != nullptr, "absent or mistyped field " + key);
    return *typed;
}

inline Integer Milli(double amount)
{
    Require(std::isfinite(amount) && std::abs(amount) < 1e12, "invalid goods amount");
    return std::llround(amount * 1000.0);
}

inline Integer Balance(const Object& pool, const std::string& good)
{
    const auto amount = pool.count(good) ? Milli(Read<double>(pool, good)) : Integer{0};
    Integer carry = 0;
    if (good == "money")
    {
        if (pool.count("money_remainder_milli")) carry = Read<Integer>(pool, "money_remainder_milli");
    }
    else if (pool.count("trade_remainders_milli"))
    {
        const auto& remainders = Read<Object>(pool, "trade_remainders_milli");
        if (remainders.count(good)) carry = Read<Integer>(remainders, good);
    }
    Require(amount % 10 == 0 && carry >= 0 && carry < 10, "bad millesimal carry: " + good);
    return amount + carry;
}

struct Probe
{
    runtime::KernelRuntime& engine;
    Entity world;
    const Policy& commands;

    const Value& Field(Entity owner, const char* type, const char* field) const
    {
        const auto component = kernel::StableComponentTypeId(type);
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(component, 1, field);
        const auto* value = slot ? engine.Query().Components().FindField(owner, component, *slot) : nullptr;
        Require(value != nullptr, std::string("missing ") + type + "." + field);
        return *value;
    }

    const Object& Row(Entity owner, const char* type, const char* field) const
    {
        return std::get<Object>(Field(owner, type, field).data);
    }

    const Object& Receipt(Entity country) const
    {
        return Read<Object>(Row(country, daily, "economy_settlement"), "income");
    }

    const Object& Snapshot(Entity country) const
    {
        return Read<Object>(Row(country, supply, "inputs"), "convoy_income_raw");
    }

    const Value& Rule(kernel::StaticDefinitionId definition, const char* name) const
    {
        const auto& catalog = engine.Catalog();
        const auto slot = catalog.ResolveStaticDefinitionFieldSlot(definition, name);
        const auto* value = slot ? catalog.FindStaticDefinitionValue(definition, *slot) : nullptr;
        Require(value != nullptr, std::string("missing rule ") + name);
        return *value;
    }

    Integer Rate(const char* type, const char* definition, const char* name) const
    {
        const auto id = kernel::StableStaticDefinitionId(kernel::StableStaticDefinitionTypeId(type), definition);
        return Milli(std::get<double>(Rule(id, name).data));
    }

    void Apply(const std::string& name, Entity subject, const Policy& policy, bool idle = false,
        Object request = {}) const
    {
        const auto* record = engine.Query().Entities().Find(subject);
        Require(record != nullptr, "missing subject for " + name);
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            record->type.value, subject.value, {}};
        if (!request.empty()) arguments.inputs["request"] = Value(std::move(request));
        const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(name),
            std::nullopt, arguments, engine.Query().Tick(), policy);
        Require(static_cast<bool>(result), name + " line " + std::to_string(result.effects.sourceSpan.begin.line)
            + ": " + result.precondition.message + " " + result.effects.message);
        Require(!idle || result.effects.commands.empty(), name + " posted again");
    }

    void Income(Entity country, const std::string& action, bool idle = false) const
    {
        Apply("dillen.country.income::" + action, country, commands, idle);
    }

    std::map<Integer, Entity> Sites(Entity holder) const
    {
        std::map<Integer, Entity> result;
        const auto& relations = engine.Query().Relations();
        const auto control = kernel::StableRelationTypeId("dillen.country.controls_region");
        for (const auto edge : relations.Outgoing(control, holder))
        {
            const auto site = relations.Find(edge)->target;
            if (Field(site, "dillen.map.geography", "is_sea") != Value(Integer{0})) continue;
            const auto source = std::get<Integer>(Field(site, "dillen.map.geography", "source_id").data);
            if (source > 0) result.emplace(source, site);
        }
        return result;
    }

    void Production(Entity country, Integer day, bool opening) const
    {
        const auto& totals = Row(country, daily, "totals");
        const auto& projection = Read<Object>(totals, "home_production");
        const auto& status = Read<std::string>(projection, "status");
        Require(status == "ready" && Read<bool>(projection, "opening") == opening
            && Read<Integer>(projection, "day") == day, "JAP projection: " + status);
        const auto& raw = Read<Object>(projection, "raw");
        const auto base = Rate("dillen.economy.base", "dillen.economy.base_values", "ic");
        std::map<std::string, Integer> expected{{"energy", base * 2}, {"metal", base},
            {"rare_materials", base / 2}, {"crude_oil", 0}};
        const auto sites = Sites(country);
        const auto& capital = Field(sites.at(5315), local, "supply_area");
        std::size_t homeCount = 0, awayCount = 0;
        for (const auto& [source, site] : sites)
        {
            const auto& inputs = Row(site, local, "inputs");
            const auto& current = Read<Object>(inputs, "current_producing_raw");
            const auto& nominal = Row(site, "dillen.map.base_values", "amounts");
            const auto* adjusted = inputs.count("air_production_raw") ? &Read<Object>(inputs, "air_production_raw") : nullptr;
            const auto label = std::to_string(source);
            Require(Read<Integer>(current, "day") == day, "stale current production " + label);
            bool producing = false;
            for (const std::string good : {"money", "energy", "metal", "rare_materials", "crude_oil"})
            {
                const auto amount = adjusted && adjusted->count(good) ? Read<Integer>(*adjusted, good)
                    : nominal.count(good) ? Milli(Read<double>(nominal, good)) : Integer{0};
                Require(Read<Integer>(current, good) == amount, "unpriced input " + label + " " + good);
                if (good != "money" && amount != 0) producing = true;
            }
            if (!producing)
            {
                Require(!inputs.count("resource_yield_raw"), "stale producer " + label);
                continue;
            }
            const auto& yield = Read<Object>(inputs, "resource_yield_raw");
            Require(Read<Integer>(yield, "day") == day && Read<Reference>(yield, "holder").value == country.value,
                "stale yield " + label);
            bool home = Field(site, local, "supply_area_known") == Value(true) && Field(site, local, "supply_area") == capital;
            if (!home && Field(site, local, "root_assigned") == Value(true))
            {
                const Entity depot{std::get<Reference>(Field(site, local, "root").data).value};
                home = Field(depot, local, "supply_area_known") == Value(true) && Field(depot, local, "supply_area") == capital;
            }
            Require(Read<Integer>(yield, "home") == (home ? 1 : 0), "wrong depot classification " + label);
            if (home)
            {
                ++homeCount;
                for (const auto* good : resources) expected.at(good) += Read<Integer>(yield, good);
            }
            else ++awayCount;
        }
        Require(homeCount > 0 && awayCount > 0, "no mixed home and cut-off production");
        for (const auto& [good, total] : expected)
            Require(Read<Integer>(raw, good) == total, "home yield counted incorrectly: " + good);
    }

    void Opening(Entity japan, Integer day) const
    {
        const auto& stamp = Receipt(japan);
        Require(Read<Integer>(stamp, "opening") == day && Read<Integer>(stamp, "after_fill") == day
            && Read<Integer>(stamp, "quote_day") == day && !stamp.count("money_day") && !stamp.count("home_day"),
            "warmup did not separate the two island gathers from daily income");
        Require(Read<std::string>(stamp, "gather_status") == "ready" && Read<Integer>(stamp, "moved") > 0,
            "opening gather: " + Read<std::string>(stamp, "gather_status"));
        Production(japan, day, true);
        const auto& account = Snapshot(japan);
        const auto& home = Read<Object>(account, "home_produced");
        const auto& raw = Read<Object>(Read<Object>(Row(japan, daily, "totals"), "home_production"), "raw");
        const auto& records = Row(japan, "dillen.country.resource_initialization", "records");
        Require(Read<Integer>(account, "day") == day, "opening snapshot day");
        for (const auto* good : resources)
        {
            const auto& record = Read<Object>(records, good);
            Require(Read<Integer>(raw, good) == Read<Integer>(home, good), std::string("rounded opening income ") + good);
            Require(Read<std::string>(record, "status") == "computed_controlled_province_base_values"
                && Milli(Read<double>(record, "amount")) == 30 * Milli(Read<double>(record, "base_total")),
                std::string("opening multiplier changed: ") + good);
        }
        const auto& price = Row(japan, startup, "money");
        const auto gross = Read<Integer>(price, "gross_milli");
        Require(Read<Integer>(home, "money") == gross && Milli(Read<double>(price, "amount")) == 30 * gross,
            "money quote is not the pre-multiplier amount");
        const auto sites = Sites(japan);
        const auto& taipei = Row(sites.at(5737), local, "amounts");
        const auto& port = Row(sites.at(5809), local, "amounts");
        const auto& yield = Read<Object>(Row(sites.at(5737), local, "inputs"), "resource_yield_raw");
        Require(Balance(taipei, "energy") == 0 && Read<Integer>(yield, "energy") > 0
            && Balance(port, "energy") >= Read<Integer>(yield, "energy"), "no second Taipei load at Kaohsiung");
        for (const auto* action : {"opening", "after_fill", "credit_home", "gather", "money"})
            Income(japan, action, true);
    }

    void BeginDay(Entity japan, Entity hungary) const
    {
        const auto calendar = std::get<Reference>(Field(world, "dillen.world.clock", "calendar").data);
        const auto units = std::get<Integer>(Rule(kernel::StaticDefinitionId{calendar.value}, "units_per_day").data);
        const auto step = std::get<Integer>(Rule(kernel::StaticDefinitionId{calendar.value}, "units_per_tick").data);
        Require(step > 0 && units >= step && units % step == 0, "non-integral day for income check");
        const auto component = kernel::StableComponentTypeId(daily);
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(component, 1, "totals");
        Require(slot.has_value(), "no daily totals");
        kernel::WorldTransaction reset;
        for (const auto country : {japan, hungary})
            reset.commands.push_back(kernel::WorldCommand::SetComponentField(country, component, *slot, Value(Object{})));
        const auto target = engine.Query().Tick() + static_cast<std::uint64_t>(units / step);
        const auto result = engine.ApplyImmediate(reset, target);
        Require(result && engine.Query().Tick() == target, "failed to enter the next day on the fork");
        const auto& catalog = engine.Catalog();
        const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
            kernel::StableMechanismTypeId("dillen.world.daily"), "dillen.world.daily.default"));
        Require(definition && definition->algorithm == kernel::StableAlgorithmId("dillen.world.daily_update"), "daily timer");
        const auto* algorithm = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
        Require(algorithm != nullptr, "daily execution policy");
        Apply("dillen.supply.sources::refresh", world, algorithm->executionPolicy);
        for (const auto country : {japan, hungary})
        {
            Apply("dillen.country.capacity.country::refresh", country, commands);
            Apply("dillen.country.political_producers::update", country, commands);
        }
    }

    void Credit(Entity country, Integer day) const
    {
        const auto before = Row(country, stocks, "amounts");
        Income(country, "credit_home");
        const auto& cleared = Snapshot(country);
        Require(Read<Integer>(cleared, "day") == day && !cleared.count("traded_for") && !cleared.count("convoyed_in"),
            "stale receipts survived the day boundary");
        const auto& projection = Read<Object>(Row(country, daily, "totals"), "home_production");
        Require(Read<Integer>(Receipt(country), "home_day") == day,
            "home credit absent: " + Read<std::string>(projection, "status"));
        const auto& raw = Read<Object>(projection, "raw");
        const auto& after = Row(country, stocks, "amounts");
        for (const auto* good : resources)
            Require(Balance(after, good) == (std::min)(Integer{999999000}, Balance(before, good) + Read<Integer>(raw, good)),
                std::string("home balance mismatch: ") + good);
        Require(Balance(after, "money") == Balance(before, "money"), "premature money");
        Income(country, "credit_home", true);
    }

    void Island(Entity japan, Integer day) const
    {
        const auto sites = Sites(japan);
        const auto taipei = sites.at(5737), port = sites.at(5809);
        const auto& area = Field(port, local, "supply_area");
        Require(Field(taipei, local, "supply_area") == area && Field(sites.at(5315), local, "supply_area") != area,
            "Taiwan is not cut off from Tokyo");
        std::map<std::string, Integer> waiting;
        std::map<Integer, Object> prior;
        for (const auto& [source, site] : sites)
        {
            if (Field(site, local, "supply_area_known") != Value(true) || Field(site, local, "supply_area") != area) continue;
            Require(Field(site, local, "capital_alias") == Value(false), "unexpected national pool in Taiwan");
            const auto& pool = Row(site, local, "amounts");
            prior.emplace(source, pool);
            const auto& inputs = Row(site, local, "inputs");
            for (const auto* good : resources)
            {
                waiting[good] += Balance(pool, good);
                if (inputs.count("resource_yield_raw")) waiting[good] += Read<Integer>(Read<Object>(inputs, "resource_yield_raw"), good);
            }
            waiting["money"] += Balance(pool, "money");
        }
        Require(prior.count(5737) && prior.count(5809), "missing Taiwan holdings");
        const auto treasury = Row(japan, stocks, "amounts");
        const auto previousWork = Row(japan, supply, "auto_work");
        const auto previousMissing = Row(japan, supply, "auto_convoy_missing");
        Income(japan, "gather");
        const auto& receipt = Receipt(japan);
        Require(Read<Integer>(receipt, "gather") == day && Read<std::string>(receipt, "gather_status") == "ready"
            && Read<Integer>(receipt, "moved") > 0, "daily gather: " + Read<std::string>(receipt, "gather_status"));
        Require(Row(japan, stocks, "amounts") == treasury && Row(japan, supply, "auto_work") == previousWork
            && Row(japan, supply, "auto_convoy_missing") == previousMissing, "gather changed home or convoy state");
        for (const auto& [source, previous] : prior)
        {
            const auto& pool = Row(sites.at(source), local, "amounts");
            for (const auto& [good, amount] : waiting)
                Require(Balance(pool, good) == (source == 5809 ? amount : 0),
                    "loading balance " + std::to_string(source) + " " + good);
            for (const auto* good : {"supplies", "fuel"})
                Require(Balance(pool, good) == Balance(previous, good), std::string("gather moved ") + good);
        }
        Income(japan, "gather", true);
    }

    Integer Money(Entity country, Integer day, bool requireSettlement) const
    {
        Apply("dillen.country.capacity.country::constrain", country, commands);
        Apply("dillen.country.economy_details::refresh_law_quote", country, commands);
        if (requireSettlement) Apply("dillen.supply.income::turnover", country, commands);
        const auto account = Snapshot(country);
        if (requireSettlement)
            Require(account.count("traded_for") && account.count("convoyed_in"), "missing real same-day turnover");
        const auto prior = Row(country, stocks, "amounts");
        const auto startupPrice = Row(country, startup, "money");
        const auto& modifier = Read<Object>(Row(country, "dillen.country.political_values", "values"), "law_money_modifier");
        Require(Read<bool>(modifier, "complete") && Field(country, daily, "capacity_known") == Value(true),
            "money modifier or constrained IC unavailable");
        const auto base = static_cast<Integer>(std::floor(std::get<double>(Field(country, daily, "base_ic").data)));
        const auto available = std::floor(std::get<double>(Field(country, daily, "available_ic").data));
        const auto rate = Rate("dillen.supply.rules", "dillen.supply.native", "ic_to_money");
        const auto factor = 1000 + Milli(Read<double>(modifier, "total"));
        Require(base > 0 && available > 0.0 && rate > 0, "inactive payment: base=" + std::to_string(base)
            + " available=" + std::to_string(available) + " rate_milli=" + std::to_string(rate));
        const auto expected = base * rate * factor / 1000;
        Income(country, "money");
        const auto& receipt = Receipt(country);
        const auto& updated = Snapshot(country);
        Require(Read<Integer>(updated, "day") == day && Read<Integer>(receipt, "money_day") == day
            && Read<Integer>(receipt, "money_milli") == expected, "daily money: " + Read<std::string>(receipt, "money_status"));
        const auto& after = Row(country, stocks, "amounts");
        Require(Balance(after, "money") - Balance(prior, "money") == expected
            && Read<Integer>(receipt, "balance_milli") == Balance(after, "money"), "money was lost or multiplied");
        const auto& home = Read<Object>(updated, "home_produced");
        const auto& raw = Read<Object>(Read<Object>(Row(country, daily, "totals"), "home_production"), "raw");
        Require(Read<Integer>(home, "money") == expected && Row(country, startup, "money") == startupPrice,
            "wrong money snapshot or startup price overwritten");
        for (const auto* good : resources)
            Require(Read<Integer>(home, good) == Read<Integer>(raw, good) && Balance(prior, good) == Balance(after, good),
                std::string("money changed resource ") + good);
        auto merged = account;
        merged["home_produced"] = Value(home);
        Require(updated == merged, "home publication erased or altered another income source");
        Income(country, "money", true);
        return expected;
    }

    Integer JapanPayment(Entity japan, Integer day) const
    {
        auto before = engine.Query().ForkWorld(engine.RngSnapshot(), engine.Query().Tick());
        const auto historical = Money(japan, day, false);
        if (historical != 0) return historical;
        const auto& quote = Read<Object>(Row(japan, "dillen.country.political_values", "values"), "law_money_modifier");
        Require(Milli(Read<double>(quote, "total")) == -1000, "unexplained zero JAP income");

        runtime::KernelRuntime alternative(before, engine.Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Probe changed{alternative, world, commands};
        changed.Apply("dillen.country.capacity.country::constrain", japan, commands);
        changed.Apply("dillen.country.economy_details::refresh_law_quote", japan, commands);
        const auto& initial = Read<Object>(changed.Row(japan, "dillen.country.political_values", "values"), "law_money_modifier");
        Require(Read<bool>(initial, "complete") && Milli(Read<double>(initial, "total")) == -1000,
            "training-law price is not zero on the unpaid branch");
        const auto type = kernel::StableStaticDefinitionTypeId("dillen.law.definition");
        const auto law = kernel::StableStaticDefinitionId(type, "dillen.law.training_laws.minimal_training");
        const auto candidate = Value(kernel::MakeStaticDefinitionReference(type, law));
        const auto& selected = changed.Row(japan, "dillen.country.laws", "selected");
        const auto owner = Reference{kernel::MechanismReferenceKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, japan.value};
        changed.Apply("dillen.assembly.law::adopt", japan, commands, false, {
            {"owner", Value(owner)}, {"group", Value("training_laws")}, {"candidate", candidate},
            {"previous", selected.at("training_laws")}, {"price", Value(0.0)}});
        Require(changed.Row(japan, "dillen.country.laws", "selected").at("training_laws") == candidate,
            "training law did not change");
        const auto paid = changed.Money(japan, day, false);
        Require(Read<Integer>(Receipt(japan), "money_milli") == historical, "payment branch altered historical JAP");
        return paid;
    }
};

inline bool Check(host::StandaloneSession& session, const std::map<std::string, Entity>& countries, Entity world,
    const Policy& policy, const Policy& commandPolicy)
{
    const char* stage = "opening";
    try
    {
        const auto& authority = session.Runtime();
        const auto revision = authority.Query().Revision();
        auto copy = authority.Query().ForkWorld(authority.RngSnapshot(), authority.Query().Tick());
        runtime::KernelRuntime engine(copy, session.Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Probe probe{engine, world, commandPolicy};
        const auto japan = countries.at("JAP"), hungary = countries.at("HUN");
        const auto day = std::get<Integer>(probe.Field(world, "dillen.supply.world", "warmup_day").data);
        Require(day >= 0 && probe.Field(world, "dillen.supply.world", "warmup_active") == Value(false), "incomplete fill");
        probe.Opening(japan, day);
        stage = "opening turnover";
        probe.Apply("dillen.supply.income::turnover", hungary, policy);
        const auto& prior = probe.Snapshot(hungary);
        Require(Read<Integer>(prior, "day") == day && prior.count("convoyed_in") && prior.count("traded_for"),
            "missing opening turnover for HUN");
        stage = "fresh daily sources";
        probe.BeginDay(japan, hungary);
        stage = "JAP home production";
        probe.Credit(japan, day + 1);
        probe.Production(japan, day + 1, false);
        stage = "Taipei to Kaohsiung";
        probe.Island(japan, day + 1);
        stage = "JAP daily money";
        const auto gross = probe.JapanPayment(japan, day + 1);
        Require(gross > 0, "no positive daily payment");
        stage = "HUN day rollover and turnover merge";
        probe.Credit(hungary, day + 1);
        probe.Income(hungary, "gather");
        const auto hungarian = probe.Money(hungary, day + 1, true);
        Require(hungarian > 0, "no positive HUN daily payment");
        Require(authority.Query().Revision() == revision, "isolated income check altered the shared world");
        std::cout << "ASSEMBLY_INCOME_OK day=" << day + 1 << " JAP_historical_milli=" << Read<Integer>(probe.Receipt(japan), "money_milli")
            << " JAP_paid_milli=" << gross << " HUN_paid_milli=" << hungarian
            << " loading=5737,5809 merge=HUN" << std::endl;
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_INCOME_FAILED " << stage << ": " << error.what() << std::endl;
        return false;
    }
}

}
