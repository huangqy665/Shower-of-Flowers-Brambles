#pragma once

#include <cmath>
#include <cstdint>
#include <functional>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "../native_world_inspector.hpp"
#include "../native_world_session.hpp"
#include "runtime_persistence.hpp"

namespace dillen::apps {

namespace round9_supply_detail {

using Value = kernel::MechanismValue;
using Entity = kernel::EntityId;
using Bytes = std::vector<std::uint8_t>;

inline void Require(bool accepted, const std::string& message)
{
    if (!accepted) throw std::runtime_error("round9 real supply: " + message);
}

inline const Value* Member(const Value& object, const std::string& name)
{
    return NativeWorldInspector::Member(&object, name);
}

inline double Amount(const Value& object, const std::string& name)
{
    const auto* value = Member(object, name);
    Require(value && std::holds_alternative<double>(value->data), "missing Decimal " + name);
    const auto amount = std::get<double>(value->data);
    Require(std::isfinite(amount) && amount >= 0.0, "invalid amount " + name);
    return amount;
}

inline std::int64_t Integer(const Value& value)
{
    return std::get<std::int64_t>(value.data);
}

class Fixture
{
public:
    explicit Fixture(host::StandaloneSession& session)
        : session(session), world(session.World()), runtime(world, session.Catalog())
    {
        Load(Save(session.Runtime()));
    }

    Bytes Save(const runtime::KernelRuntime& source) const
    {
        Bytes result;
        const auto saved = persistence.Save(source, result);
        Require(static_cast<bool>(saved), saved.message);
        return result;
    }

    Bytes Save() const { return Save(runtime); }

    void Load(const Bytes& bytes)
    {
        const auto loaded = persistence.Load(runtime, bytes);
        Require(static_cast<bool>(loaded), loaded.message);
    }

    const Value& Field(Entity entity, const std::string& component, const std::string& name) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, name);
        const auto* record = world.Components().Find(entity, type);
        Require(record && slot, "missing field " + component + "." + name);
        return record->values.at(slot->value);
    }

    const std::vector<Entity>& Entities(const char* name) const
    {
        return world.Entities().FindByType(kernel::StableEntityTypeId(name));
    }

    runtime::SemanticTransactionResult Execute(const kernel::AlgorithmSemanticContextTransaction& program,
        const kernel::AlgorithmExecutionPolicy& policy)
    {
        const auto entity = NativeWorldClockBinding().entity;
        const auto type = kernel::StableEntityTypeId("dillen.world.state");
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            type.value, entity.value, {}};
        for (const auto& role : program.effects.subject.roles)
        {
            if (role.schema.name == "world") arguments.roles.push_back(std::vector<kernel::MechanismReference>{
                {kernel::MechanismReferenceKind::Entity, type.value, entity.value}});
            else arguments.roles.push_back(std::nullopt);
        }
        return runtime.ApplySemanticTransaction(program, arguments, world.Tick(), policy);
    }

    host::StandaloneSession& session;
    world::AuthoritativeWorld world;
    runtime::KernelRuntime runtime;
    persistence::RuntimePersistenceService persistence;
};

}

inline void CheckRoundNineSupply(host::StandaloneSession& session,
    const std::function<kernel::AlgorithmSemanticContextTransaction(
        const std::string&, const std::string&, const std::string&)>& compile,
    const kernel::AlgorithmExecutionPolicy& normalPolicy, std::ostream& output = std::cout)
{
    using namespace round9_supply_detail;
    Require(session.IsReady(), "requires a loaded native world");
    Fixture fixture(session);
    const auto liveBefore = fixture.Save(session.Runtime());
    try
    {
        const auto binding = NativeWorldClockBinding();
        const auto clock = binding.entity;
        const auto worldField = [&](const char* name) -> const Value& {
            return fixture.Field(clock, "dillen.supply.world", name);
        };
        const auto countryField = [&](Entity country, const char* name) -> const Value& {
            return fixture.Field(country, "dillen.country.supply", name);
        };
        const auto readClock = [&]() {
            host::WorldClockReading reading;
            std::string message;
            Require(host::ReadWorldClock(fixture.runtime, binding, reading, message), message);
            return reading;
        };
        const auto opening = readClock();
        const auto* definition = session.StaticDefinitions().Find(opening.calendar);
        Require(definition != nullptr, "missing actual calendar");
        kernel::FixedCalendar calendar;
        calendar.unitsPerDay = static_cast<std::uint64_t>(Integer(definition->fields.at(binding.unitsPerDayField)));
        calendar.unitsPerTick = static_cast<std::uint64_t>(Integer(definition->fields.at(binding.unitsPerTickField)));
        for (const auto& length : std::get<Value::List>(definition->fields.at(binding.monthLengthsField).data))
            calendar.monthLengths.push_back(static_cast<std::uint64_t>(Integer(length)));
        Require(calendar.unitsPerDay > 0 && calendar.unitsPerTick > 0, "invalid calendar units");
        const auto units = [&]() {
            std::uint64_t encoded = 0;
            std::string message;
            Require(calendar.Encode(readClock().date, encoded, message), message);
            return encoded;
        };
        const auto openingUnits = units();
        const auto openingDays = Integer(worldField("days"));
        Require(openingUnits == static_cast<std::uint64_t>(Integer(fixture.Field(clock,
            "dillen.world.clock", "origin_units"))), "requires a fresh selected-date world; do not reseed played state");
        Require(Integer(worldField("warmup_iteration")) == 0 && worldField("warmup_active") == Value(false)
            && worldField("warmup_completed") == Value(false), "warmup already started or completed");
        const auto enable = compile("enable_supply_network = yes", "dillen.world.state", "game.supply.network");
        const auto begin = compile("begin_supply_warmup = yes", "dillen.world.state", "game.supply.warmup");
        const auto step = compile("step_supply_warmup = yes", "dillen.world.state", "game.supply.warmup");
        const auto finish = compile("finish_supply_warmup = yes", "dillen.world.state", "game.supply.warmup");
        const auto daily = compile("run_supply_network_day = yes", "dillen.world.state", "game.supply.network");
        const auto execute = [&](const auto& program, const std::string& label) {
            const auto before = fixture.Save();
            const auto result = fixture.Execute(program, normalPolicy);
            output << "ROUND9 SUPPLY COST " << label << " limit=" << normalPolicy.instructionBudget
                << " consumed=" << result.budget.instructionsConsumed << " elapsed_us=" << result.budget.elapsedMicroseconds
                << " committed=" << static_cast<bool>(result) << '\n' << std::flush;
            if (!result) Require(fixture.Save() == before, label + " failure changed authoritative bytes");
            Require(static_cast<bool>(result), label + ": " + result.precondition.message + result.effects.message);
            return result;
        };
        const auto unchangedTime = [&]() {
            Require(fixture.world.Tick() == opening.tick && units() == openingUnits
                && Integer(worldField("days")) == openingDays, "warmup advanced ordinary game time or supply days");
        };
        const auto summarizeCountries = [&](const std::string& stage, const char* readyStatus) {
            std::size_t ready = 0, missing = 0;
            for (const auto country : fixture.Entities("dillen.country"))
            {
                const auto& status = countryField(country, "warmup_status");
                if (status == Value(readyStatus)) ++ready;
                else if (status != Value("uninitialized"))
                {
                    ++missing;
                    output << "ROUND9 SUPPLY GAP " << stage << " tag="
                        << NativeWorldInspector::Text(&fixture.Field(country, "dillen.country.identity", "source_tag"))
                        << " status=" << NativeWorldInspector::Text(&status) << " inputs="
                        << NativeWorldInspector::Text(&countryField(country, "warmup_missing")) << '\n';
                }
            }
            output << "ROUND9 SUPPLY COUNTRIES " << stage << " ready=" << ready << " missing=" << missing << '\n' << std::flush;
            return ready;
        };
        if (worldField("mode") != Value("network")) execute(enable, "enable");
        Require(worldField("mode") == Value("network"), "native enable did not select network");
        execute(begin, "begin");
        unchangedTime();
        Require(summarizeCountries("prepared", "running") > 0, "no actual country ready; source gaps are not success");
        Require(worldField("warmup_active") == Value(true), "no active startup relaxation");
        const auto iterations = Integer(worldField("warmup_iterations"));
        Require(iterations > 0, "missing source-derived relaxation count");
        while (Integer(worldField("warmup_iteration")) < iterations)
        {
            const auto previous = Integer(worldField("warmup_iteration"));
            std::map<Entity, Value> restoredStocks;
            for (const auto country : fixture.Entities("dillen.country"))
                if (countryField(country, "warmup_status") == Value("running"))
                    restoredStocks.emplace(country, fixture.Field(country, "dillen.country.stockpiles", "amounts"));
            const auto before = previous == 0 ? fixture.Save() : Bytes{};
            const auto result = execute(step, "warmup-" + std::to_string(previous + 1));
            Require(Integer(worldField("warmup_iteration")) == previous + 1, "relaxation made no progress");
            unchangedTime();
            for (const auto& [country, stock] : restoredStocks)
                Require(fixture.Field(country, "dillen.country.stockpiles", "amounts") == stock,
                    "same-time relaxation failed to restore its actual national stock snapshot");
            if (previous == 0)
            {
                const auto after = fixture.Save();
                fixture.Load(before);
                execute(step, "warmup-reload-replay");
                Require(fixture.Save() == after, "warmup reload/replay differs");
                if (result.budget.instructionsConsumed > 1)
                {
                    fixture.Load(before);
                    auto limited = normalPolicy;
                    limited.instructionBudget = static_cast<std::uint32_t>(result.budget.instructionsConsumed - 1);
                    const auto rejected = fixture.Execute(step, limited);
                    Require(!rejected && rejected.budget.status == runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded
                        && fixture.Save() == before, "late warmup budget failure did not roll back pools and receipts");
                    fixture.Load(after);
                }
            }
        }
        Require(worldField("warmup_limit_known") == Value(true), "only lower-bound warmup reached; global distance remains unknown");
        execute(finish, "finish");
        unchangedTime();
        Require(worldField("warmup_active") == Value(false), "finish left warmup active");
        const auto completedCountries = summarizeCountries("finished", "completed");
        Require(completedCountries > 0, "no country completed actual source-driven warmup");
        const auto afterWarmup = fixture.Save();
        const auto duplicateFinish = fixture.Execute(finish, normalPolicy);
        Require(!duplicateFinish && fixture.Save() == afterWarmup, "duplicate finish changed actual shared inventory");
        const auto untilBoundary = calendar.unitsPerDay - units() % calendar.unitsPerDay;
        const auto ticks = (untilBoundary + calendar.unitsPerTick - 1) / calendar.unitsPerTick;
        const auto advance = [&]() {
            std::uint64_t advanced = 0;
            std::string message;
            const auto accepted = host::AdvanceWorldClock(fixture.runtime, binding, ticks, advanced, message);
            output << "ROUND9 SUPPLY SCHEDULED ticks=" << advanced << '/' << ticks << " accepted=" << accepted
                << " existing_scheduler_policies_unmodified=1 message=" << message << '\n' << std::flush;
            Require(accepted && advanced == ticks, "actual scheduled day failed: " + message);
        };
        advance();
        const auto day = static_cast<std::int64_t>(units() / calendar.unitsPerDay);
        Require(Integer(worldField("days")) == openingDays + 1 && Integer(worldField("last_network_day")) == day,
            "actual daily schedule did not commit exactly one supply cycle");
        std::size_t produced = 0, refined = 0, settled = 0, arrived = 0, convoys = 0;
        for (const auto country : fixture.Entities("dillen.country"))
        {
            const auto& receipt = countryField(country, "production_receipt");
            if (Integer(countryField(country, "last_distribution_day")) == day)
            {
                const auto& distribution = countryField(country, "production_distribution");
                Require(Member(receipt, "day") && Integer(*Member(receipt, "day")) == day,
                    "distributed stale national production");
                for (const std::string resource : {"supplies", "fuel"})
                {
                    const auto producedAmount = Amount(receipt, resource);
                    Require(std::abs(Amount(distribution, resource + "_output") - producedAmount) < 0.000001
                        && std::abs(Amount(distribution, resource + "_distributed")
                            + Amount(distribution, resource + "_retained") - producedAmount) < 0.000001,
                        "actual distribution receipt violates " + resource + " conservation");
                }
                if (Amount(receipt, "supplies") > 0.0) ++produced;
            }
            if (Integer(countryField(country, "refinery_day")) == day)
            {
                const auto& refinery = countryField(country, "refinery_receipt");
                if (Amount(refinery, "fuel") > 0.0) ++refined;
            }
            const auto& routes = fixture.Field(country, "dillen.country.convoys", "routes");
            convoys += std::get<Value::List>(routes.data).size();
        }
        for (const auto unit : fixture.Entities("dillen.force.node"))
        {
            if (fixture.Field(unit, "dillen.supply.unit", "settled") == Value(true)
                && Integer(fixture.Field(unit, "dillen.supply.unit", "demand_day")) == day)
            {
                const auto& drawn = fixture.Field(unit, "dillen.supply.unit", "drawn");
                if (Amount(drawn, "supplies") > 0.0 || Amount(drawn, "fuel") > 0.0) ++settled;
            }
            if (Integer(fixture.Field(unit, "dillen.supply.unit", "arrival_day")) == day) ++arrived;
        }
        output << "ROUND9 SUPPLY OBSERVED countries_with_positive_production=" << produced
            << " countries_with_positive_refining=" << refined << " units_with_actual_draw=" << settled
            << " arrival_receipts=" << arrived << " existing_routes=" << convoys << '\n' << std::flush;
        Require(produced > 0 && settled > 0, "no positive actual production/distribution/consumption; not a closed supply cycle");
        const auto afterDay = fixture.Save();
        const auto duplicateDay = fixture.Execute(daily, normalPolicy);
        Require(!duplicateDay && fixture.Save() == afterDay, "same-day native retry drew stock twice");
        fixture.Load(afterWarmup);
        advance();
        Require(fixture.Save() == afterDay, "actual scheduled day differs after save/reload");
        output << "ROUND9 SUPPLY REAL CYCLE PASS completed_countries=" << completedCountries
            << " unobserved_refining_arrival_convoy_branches_remain_uncovered=1 not_full_world_supply_PASS=1\n" << std::flush;
    }
    catch (...)
    {
        Require(fixture.Save(session.Runtime()) == liveBefore, "failed acceptance changed live GUI world");
        throw;
    }
    Require(fixture.Save(session.Runtime()) == liveBefore, "acceptance changed live GUI world");
}

}
