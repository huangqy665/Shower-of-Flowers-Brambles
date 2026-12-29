#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>
#include "assembly_disband_cases.hpp"
#include "assembly_supply_distribution_cases.hpp"
#include "assembly_exile_pool_cases.hpp"
#include "declared_session.hpp"
#include "fixed_point.hpp"
#include "gui_asset_catalog.hpp"
#include "gui_command_router.hpp"
#include "gui_list_publisher.hpp"
#include "gui_query_publisher.hpp"
#include "gui_text_publisher.hpp"
#include "localisation_csv.hpp"
#include "runtime_persistence.hpp"

namespace dillen::tests::assembly_military_operations {

namespace gui = presentation::gui;
using Entity = kernel::EntityId;
using Value = kernel::MechanismValue;
using Reference = kernel::MechanismReference;
using Integer = std::int64_t;
using Save = std::vector<std::uint8_t>;
using Assets = std::vector<presentation_contract::PresentationAsset>;
enum class RefitCase { Cancel, Manual, Ordered };

inline void Require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

inline bool EqualAmount(double actual, double expected)
{
    return std::abs(actual - expected) < 0.000001;
}

struct Scenario
{
    host::StandaloneSession& session;
    Entity country;
    Entity world;
    const kernel::AlgorithmExecutionPolicy& policy;
    const kernel::AlgorithmExecutionPolicy& commandPolicy;
    bool prioritizeProject = false;

    static constexpr const char* projects = "dillen.country.projects";
    static constexpr const char* parent = "dillen.force.parent";
    static constexpr const char* location = "dillen.force.location";
    static constexpr const char* node = "dillen.force.node";
    static constexpr unsigned maximumRecruitmentDays = 31;

    template<class Type>
    const Type& Field(Entity owner, const char* component, const char* field) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, field);
        const auto* raw = slot ? session.Runtime().Query().Components().FindField(owner, type, *slot) : nullptr;
        const auto* value = raw ? std::get_if<Type>(&raw->data) : nullptr;
        Require(value != nullptr, std::string(component) + "." + field + " on " + std::to_string(owner.value));
        return *value;
    }

    std::vector<Entity> Related(Entity owner, const char* relation, bool incoming = false) const
    {
        const auto& graph = session.Runtime().Query().Relations();
        const auto type = kernel::StableRelationTypeId(relation);
        const auto& edges = incoming ? graph.Incoming(type, owner) : graph.Outgoing(type, owner);
        std::vector<Entity> result;
        for (const auto link : edges)
        {
            const auto* edge = graph.Find(link);
            Require(edge != nullptr, relation);
            result.push_back(incoming ? edge->source : edge->target);
        }
        return result;
    }

    Entity One(Entity owner, const char* relation, bool incoming = false) const
    {
        const auto matches = Related(owner, relation, incoming);
        Require(matches.size() == 1, std::string("expected one ") + relation + " on " + std::to_string(owner.value));
        return matches.front();
    }

    void CheckFormation(Entity unit, Entity site, std::size_t count) const
    {
        Require(One(unit, "dillen.country.force_node", true) == country && One(unit, location) == site
            && Field<std::string>(unit, node, "kind") == "division"
            && Related(unit, parent, true).size() == count, "wrong formation owner, location or membership");
    }

    double Manpower() const
    {
        return std::get<double>(Field<Value::Object>(country, "dillen.country.stockpiles", "amounts").at("manpower").data);
    }

    const Value::Object* Find(const char* queue, Integer id, const char* key = "id") const
    {
        const Value::Object* found = nullptr;
        for (const auto& item : Field<Value::List>(country, projects, queue))
        {
            const auto& line = std::get<Value::Object>(item.data);
            if (!line.count(key) || line.at(key) != Value(id)) continue;
            Require(!found, "ambiguous project " + std::to_string(id));
            found = &line;
        }
        return found;
    }

    const Value::Object& Line(const char* queue, Integer id, const char* key = "id") const
    {
        const auto* line = Find(queue, id, key);
        Require(line != nullptr, std::string("missing ") + queue + "." + key + "=" + std::to_string(id));
        return *line;
    }

    const Value::List& Receipts() const
    {
        return Field<Value::List>(country, "dillen.country.modernization", "refit_receipts");
    }

    const Value::Object& Receipt(const char* kind, Integer id, std::size_t previous) const
    {
        Require(Receipts().size() == previous + 1, "wrong refit receipt count");
        const auto& receipt = std::get<Value::Object>(Receipts().back().data);
        Require(receipt.at("kind") == Value(kind)
            && receipt.at(std::string_view(kind) == "deploy" ? "completed_id" : "project_id") == Value(id),
            std::string("wrong refit receipt: ") + kind);
        return receipt;
    }

    runtime::SemanticEffectArguments Arguments(Entity subject, std::initializer_list<Entity> roles) const
    {
        const auto reference = [&](Entity entity) {
            const auto* record = session.Runtime().Query().Entities().Find(entity);
            Require(record != nullptr, "missing command entity " + std::to_string(entity.value));
            return Reference{kernel::MechanismReferenceKind::Entity, record->type.value, entity.value};
        };
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            reference(subject).type, subject.value, {}};
        for (const auto role : roles) arguments.roles.push_back(std::vector<Reference>{reference(role)});
        return arguments;
    }

    void StartPlayer() const
    {
        auto& engine = session.Runtime();
        const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.ai.session::initialize"),
            std::nullopt, Arguments(world, {country}), engine.Query().Tick(), commandPolicy);
        Require(result && Field<bool>(world, "dillen.ai.session", "initialized")
            && Field<Reference>(world, "dillen.ai.session", "player").value == country.value,
            "start player: " + result.precondition.message + " " + result.effects.message);
    }

    void Produce(const char* program, Value::Object request) const
    {
        auto& engine = session.Runtime();
        auto arguments = Arguments(country, {world});
        arguments.inputs["request"] = Value(std::move(request));
        const auto revision = engine.Query().Revision();
        const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(program), std::nullopt,
            arguments, engine.Query().Tick(), commandPolicy);
        Require(result && engine.Query().Revision() > revision,
            std::string(program) + " at " + std::to_string(result.effects.sourceSpan.begin.source) + ":"
                + std::to_string(result.effects.sourceSpan.begin.line) + ":" + std::to_string(result.effects.sourceSpan.begin.column)
                + ": " + result.precondition.message + " " + result.effects.message);
    }

    void Day(bool verifyExile = false) const
    {
        auto& engine = session.Runtime();
        const auto daily = kernel::StableAlgorithmId("dillen.world.daily_update");
        std::optional<kernel::MechanismInstanceId> timer;
        for (const auto& [id, instance] : engine.Query().Mechanisms().All())
        {
            if (instance.algorithm != daily) continue;
            Require(!timer, "ambiguous daily timer");
            timer = id;
        }
        Require(timer.has_value(), "missing daily timer");
        const auto counters = [&] {
            const auto* instance = engine.Query().Mechanisms().Find(*timer);
            Require(instance && !instance->algorithmFault.isolated, "missing or isolated daily timer");
            const auto read = [&](const char* field) {
                const auto slot = session.Catalog().ResolveFieldSlot(instance->type, instance->schemaVersion, field);
                Require(slot && slot->value < instance->values.size(), std::string("missing daily counter: ") + field);
                return std::get<Integer>(instance->values[slot->value].data);
            };
            return std::make_pair(read("days"), read("last_units"));
        };
        const auto before = counters();
        for (unsigned hour = 0; hour < 24; ++hour)
        {
            const auto tick = engine.Query().Tick() + 1;
            const auto result = engine.RunTick(tick);
            Require(result && result.tick == tick && engine.Query().Tick() == tick,
                "RunTick expected=" + std::to_string(tick) + " reported=" + std::to_string(result.tick)
                + " status=" + std::to_string(static_cast<int>(result.status)));
            bool ran = false;
            for (const auto& invocation : engine.LastTickAlgorithms().invocations)
            {
                if (invocation.algorithm != daily || invocation.target != *timer) continue;
                const auto* source = session.Catalog().SourceProvenance().FindDocument(invocation.sourceSpan.begin.source);
                Require(static_cast<bool>(invocation), "daily update at tick " + std::to_string(tick)
                    + " status=" + std::to_string(static_cast<int>(invocation.status))
                    + " fault=" + std::to_string(static_cast<int>(invocation.faultCode))
                    + " source=" + (source ? source->canonicalPath : std::to_string(invocation.sourceSpan.begin.source))
                    + " instructions=" + std::to_string(invocation.budget.instructionsConsumed)
                    + " line=" + std::to_string(invocation.sourceSpan.begin.line) + ": " + invocation.message);
                ran = true;
            }
            const auto after = counters();
            if (after == before) continue;
            Require(ran && after.first == before.first + 1 && after.second > before.second,
                "inconsistent daily boundary at tick " + std::to_string(tick) + " days=" + std::to_string(before.first)
                + "->" + std::to_string(after.first) + " last_units=" + std::to_string(before.second)
                + "->" + std::to_string(after.second));
            if (before.first == 0)
            {
                if (!verifyExile) assembly_supply_distribution::Check(*this);
                assembly_exile_pool::Check(*this, verifyExile);
            }
            std::cout << "ASSEMBLY_MILITARY_DAY tick=" << result.tick << " days=" << before.first << "->" << after.first
                      << " last_units=" << after.second << " manpower=" << Manpower() << std::endl;
            return;
        }
        throw std::runtime_error("daily timer did not advance in 24 hours: days=" + std::to_string(before.first)
            + " last_units=" + std::to_string(before.second) + " tick=" + std::to_string(engine.Query().Tick()));
    }

    Integer Complete(Integer project, bool refit, bool ordered = false) const
    {
        if (prioritizeProject)
        {
            const auto first = [&]() {
                const auto& lines = Field<Value::List>(country, projects, "production");
                return std::get<Value::Object>(lines.at(0).data).at("id") == Value(project);
            };
            if (!first())
                Produce("dillen.assembly.production::move_production",
                    {{"country", Value(Field<std::string>(country, "dillen.country.identity", "source_tag"))},
                     {"project", Value(project)}, {"move", Value("first")}});
            Require(first(), "new project did not take priority over historical orders");
        }
        Day();
        if (const auto* priced = Find("production", project))
        {
            const double duration = std::get<double>(priced->at("duration").data);
            const double progress = std::get<double>(priced->at("progress").data);
            Require(duration > progress && progress > 0.0, "no actual investment: " + std::to_string(project));
            if (refit)
                Require(std::get<Value::Object>(priced->at("refit").data).at("quote_applied") == Value(true),
                    "daily repricing skipped refit");
            if (progress < duration - 0.001)
            {
                const auto type = kernel::StableComponentTypeId(projects);
                const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, "production");
                Require(slot.has_value(), "missing production field");
                auto lines = Field<Value::List>(country, projects, "production");
                for (std::size_t index = 0; index < lines.size(); ++index)
                {
                    auto& line = std::get<Value::Object>(lines[index].data);
                    if (line.at("id") == Value(project)) line["progress"] = Value(duration - 0.001);
                }
                kernel::WorldTransaction nearCompletion;
                nearCompletion.commands.push_back(kernel::WorldCommand::SetComponentField(country, type, *slot, Value(std::move(lines))));
                auto& engine = session.Runtime();
                Require(static_cast<bool>(engine.ApplyImmediate(nearCompletion, engine.Query().Tick())), "near completion");
            }
            Day();
        }
        const auto& ready = Line("completed", project, "project_id");
        Require(!Find("production", project) && ready.at("kind") == Value("military")
            && ready.at("id") != Value(project), "completion identity");
        Require(ready.at("state") == Value(ordered ? "deployed" : "ready_military"),
            std::string(ordered ? "ordered return" : "manual deployment") + ": " + std::get<std::string>(ready.at("state").data));
        if (refit)
        {
            const auto& record = std::get<Value::Object>(ready.at("refit").data);
            Require(record.at("quote_applied") == Value(true) && record.at("practical_applied") == Value(true),
                "refit quote or practice not applied");
        }
        if (refit)
            CheckOfficerLedger(ordered ? "ordered return" : "refit awaiting deployment");
        return std::get<Integer>(ready.at("id").data);
    }

    double CheckOfficerLedger(const char* stage) const
    {
        constexpr const char* officers = "dillen.country.officers";
        const auto& catalog = session.Catalog();
        std::set<std::uint64_t> living;
        double active = 0.0;
        for (const auto& entry : Field<Value::List>(country, officers, "sources"))
        {
            const auto& row = std::get<Value::Object>(entry.data);
            Require(living.insert(std::get<Reference>(row.at("part").data).value).second,
                std::string(stage) + ": duplicate officer source");
            active += std::get<double>(row.at("officers").data);
        }
        double pending = 0.0;
        for (const auto& entry : Field<Value::List>(country, projects, "completed"))
        {
            const auto& line = std::get<Value::Object>(entry.data);
            if (line.at("state") != Value("ready_military")) continue;
            for (const auto& part : std::get<Value::List>(line.at("parts").data))
            {
                const auto& fields = std::get<Value::Object>(part.data);
                const kernel::StaticDefinitionId unit{std::get<Reference>(fields.at("definition").data).value};
                const auto slot = catalog.ResolveStaticDefinitionFieldSlot(unit, "officers");
                const auto* raw = slot ? catalog.FindStaticDefinitionValue(unit, *slot) : nullptr;
                if (!raw) continue;
                if (const auto* figure = std::get_if<Integer>(&raw->data)) pending += static_cast<double>(*figure);
                else pending += std::get<double>(raw->data);
            }
        }
        const auto required = Field<double>(country, officers, "required");
        Require(EqualAmount(required, active + pending), std::string(stage)
            + ": officer requirement " + std::to_string(required) + ", active=" + std::to_string(active)
            + ", pending=" + std::to_string(pending));
        return pending;
    }

    double UnitValue(const char* key, const char* field) const
    {
        const auto type = kernel::StableStaticDefinitionTypeId("dillen.unit.definition");
        const auto unit = kernel::StableStaticDefinitionId(type, std::string("dillen.unit.") + key);
        const auto& catalog = session.Catalog();
        const auto slot = catalog.ResolveStaticDefinitionFieldSlot(unit, field);
        const auto* base = slot ? catalog.FindStaticDefinitionValue(unit, *slot) : nullptr;
        Require(base && std::holds_alternative<double>(base->data), std::string("missing ") + key + "." + field);
        return std::get<double>(base->data);
    }

    double RegularManpower(const char* key) const
    {
        const auto base = UnitValue(key, "build_cost_manpower");
        const auto& costs = Field<Value::Object>(country, "dillen.country.technology", "unit_costs");
        double modifier = 0.0;
        if (costs.count(key))
        {
            const auto& fields = std::get<Value::Object>(costs.at(key).data);
            if (fields.count("manpower")) modifier = std::get<double>(fields.at("manpower").data);
        }
        return std::floor(base * std::max(0.05, 1.0 + modifier) * 1000.0) / 1000.0;
    }

    void CheckRecruitmentSite() const
    {
        const auto site = One(country, "dillen.country.capital_region");
        const auto province = Field<Integer>(site, "dillen.map.geography", "source_id");
        const auto& levels = Field<Value::Object>(site, "dillen.map.buildings", "levels");
        const auto infrastructure = levels.count("infra") ? std::get<Integer>(levels.at("infra").data) : 0;
        const auto known = Field<bool>(site, "dillen.supply.province", "area_known");
        const auto available = Field<double>(country, "dillen.country.daily", "available_ic");
        const auto& tag = Field<std::string>(country, "dillen.country.identity", "source_tag");
        std::cout << "ASSEMBLY_MILITARY_SITE " << tag << " province=" << province << " infra=" << infrastructure
                  << " area_known=" << known << " distance_known=" << Field<bool>(site, "dillen.supply.province", "distance_known")
                  << " supply=" << Field<std::string>(site, "dillen.supply.province", "status")
                  << " network=" << Field<std::string>(world, "dillen.supply.world", "network_stage")
                  << " ic=" << available << " manpower=" << Manpower() << std::endl;
        Require(Field<bool>(country, "dillen.country.lifecycle", "active")
            && !Field<bool>(country, "dillen.country.lifecycle", "government_in_exile") && available > 0.0,
            tag + " cannot fund production");
        Require(province > 0 && infrastructure > 1 && Field<Integer>(site, "dillen.map.geography", "is_sea") == 0
            && One(site, "dillen.country.owns_region", true) == country
            && One(site, "dillen.country.controls_region", true) == country, tag + " capital does not admit deployment");
        Require(known && Field<Reference>(site, "dillen.supply.province", "owner_area").value != 0,
            tag + " capital has no known owner supply area for refit");
    }

    bool Eligible(const char* name, const runtime::SemanticEffectArguments& arguments) const
    {
        const auto program = kernel::StableContextProgramId(name);
        const auto result = session.Runtime().QueryContextPredicate(program,
            kernel::StableContextPredicateId(program, "trigger"), arguments, policy);
        using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
        Require(result.outcome == Outcome::Match || result.outcome == Outcome::NoMatch,
            std::string(name) + " eligibility: " + result.message);
        return result.outcome == Outcome::Match;
    }

    void FundFromDisbandment() const
    {
        const auto initial = Manpower();
        const auto required = 3.0 * RegularManpower("militia_brigade") + RegularManpower("infantry_brigade")
            + 2.0 * UnitValue("hq_brigade", "build_cost_manpower");
        auto& engine = session.Runtime();
        constexpr auto program = "dillen.assembly.reorg::disband";
        std::vector<Entity> formations;
        for (const auto member : Related(country, "dillen.country.force_node"))
            if (Field<std::string>(member, node, "kind") == "division") formations.push_back(member);
        unsigned released = 0;
        for (const auto formation : formations)
        {
            if (Manpower() >= required) break;
            const auto request = Arguments(formation, {country, world});
            if (!Eligible(program, request)) continue;
            const auto before = Manpower();
            const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(program), std::nullopt,
                request, engine.Query().Tick(), commandPolicy);
            Require(result && !engine.Query().Entities().Find(formation) && Manpower() >= before,
                "release recruits through disbandment: " + result.precondition.message + " " + result.effects.message);
            ++released;
        }
        std::cout << "ASSEMBLY_MILITARY_DISBAND_FUNDING divisions=" << released << " initial=" << initial
                  << " manpower=" << Manpower() << " required=" << required << std::endl;
        Require(released && Manpower() > initial && Manpower() >= required, "insufficient disbandment proceeds");
    }

    void AwaitRecruitment(unsigned& days, Entity formation = {}) const
    {
        constexpr unsigned maximumDays = maximumRecruitmentDays;
        const bool refit = formation.value != 0;
        const std::string phase = refit ? "refit" : "division";
        runtime::SemanticEffectArguments request;
        if (refit)
        {
            Require(Eligible("dillen.assembly.reorg::split", Arguments(formation, {country})),
                "deployed division cannot split");
            request = Arguments(Related(formation, parent, true).at(0), {country, formation});
            request.inputs["target"] = Value("infantry_brigade");
        }
        for (; days <= maximumDays; ++days)
        {
            const auto before = Manpower();
            const auto price = refit ? RegularManpower("infantry_brigade") : 3.0 * RegularManpower("militia_brigade");
            if (refit ? Eligible("dillen.military.panel::refit", request) : before >= price)
            {
                std::cout << "ASSEMBLY_MILITARY_RECRUITMENT " << Field<std::string>(country, "dillen.country.identity", "source_tag")
                    << " phase=" << phase << " days=" << days
                          << " manpower=" << before << " gross_cost=" << price << " tick=" << session.Runtime().Query().Tick() << std::endl;
                return;
            }
            Require(days < maximumDays && before < price,
                phase + (days == maximumDays ? " recruitment limit" : " ineligible despite full manpower")
                    + " days=" + std::to_string(days) + " manpower=" + std::to_string(before)
                    + " gross_cost=" + std::to_string(price));
            Day();
            const auto& settlement = Field<Value::Object>(country, "dillen.country.daily", "economy_settlement");
            const auto status = settlement.count("manpower_status")
                ? std::get<std::string>(settlement.at("manpower_status").data) : "missing";
            Require(status == "applied" && Manpower() > before,
                phase + " no manpower accrual on recruitment day " + std::to_string(days + 1)
                    + ", status=" + status + ", before=" + std::to_string(before) + ", after=" + std::to_string(Manpower()));
        }
    }

    Entity CreateDivision() const
    {
        const auto site = One(country, "dillen.country.capital_region");
        const auto province = Field<Integer>(site, "dillen.map.geography", "source_id");
        const auto project = Field<Integer>(country, projects, "next_id");
        const auto before = Manpower();
        const Value brigade(Value::Object{{"key", Value("militia_brigade")}});
        Produce("dillen.assembly.production::order_division",
            {{"design", Value(Value::List{brigade, brigade, brigade})}, {"serial", Value(Integer{1})},
             {"expected_id", Value(project)}, {"before_manpower", Value(before)},
             {"before_queue", Value(Field<Value::List>(country, projects, "production"))}});
        const auto paid = std::get<double>(Line("production", project).at("manpower").data);
        Require(paid > 0.0 && EqualAmount(paid, 3.0 * RegularManpower("militia_brigade"))
            && EqualAmount(Manpower(), before - paid), "division was not paid for");
        const auto completed = Complete(project, false);
        const auto waiting = CheckOfficerLedger("before division deployment");
        Require(waiting > 0.0, "paid militia missing officer requirement");
        const auto awaitingRoster = [&]() {
            const auto& coverage = Field<Value::Object>(country, "dillen.force.theatre_state", "coverage");
            return coverage.count("awaiting_roster") && coverage.at("awaiting_roster") == Value(true);
        };
        const bool firstDeployment = awaitingRoster();
        Produce("dillen.assembly.production::deploy", {{"project", Value(completed)}, {"province", Value(province)}});
        const auto& deployed = Line("completed", completed);
        Require(deployed.at("state") == Value("deployed"), "paid division did not deploy");
        const Entity unit{std::get<Reference>(deployed.at("unit").data).value};
        CheckFormation(unit, site, 3);
        const auto remaining = CheckOfficerLedger("after division deployment");
        Require(remaining < waiting, "deployed division remained in the pending officer requirement");
        std::cout << "ASSEMBLY_OFFICER_LEDGER ready=" << waiting << " after_deployment=" << remaining << '\n';
        if (firstDeployment)
        {
            Require(!awaitingRoster(), "deployment left the first theatre dormant");
            const auto& coverage = Field<Value::Object>(country, "dillen.force.theatre_state", "coverage");
            const auto& heads = std::get<Value::Object>(coverage.at("heads").data);
            Require(heads.size() == 1, "first deployment did not activate the existing headquarters");
            Require(Field<bool>(country, "dillen.country.officers", "empty_opening_verified"),
                "first deployment changed the historical source status");
        }
        for (const auto part : Related(unit, parent, true))
        {
            const auto& levels = Field<Value::Object>(part, "dillen.force.military", "paid_components");
            const auto& totals = Field<Value::Object>(part, "dillen.force.military", "paid_attributes");
            const auto antiTank = std::get<Integer>(levels.at("militia_at").data);
            Require(antiTank > 0 && EqualAmount(std::get<double>(totals.at("ap_attack").data), 0.5 * antiTank),
                "technology-only armour piercing did not start at zero");
        }
        return unit;
    }
};

template<class SelectQueries>
inline Assets Bindings(host::StandaloneSession& session, const SelectQueries& selectQueries)
{
    const std::set<std::string> wanted{
        "app.idle", "app.world", "app.command", "session.world", "outliner.units",
        "military.roster", "military.counters", "military.parents", "military.detail", "military.superior",
        "military.subunits", "military.readiness", "military.part_count", "military.candidates", "military.orders",
        "division.maximum", "division.catalog"};
    Assets result;
    for (const auto& asset : session.PresentationAssets())
    {
        if (asset.kind == "gui_query_binding")
            selectQueries(asset, [&](const auto& query) {
                const auto& name = query.name;
                return wanted.count(name) || name.rfind("division.catalog.", 0) == 0
                    || name.rfind("military.oob.", 0) == 0 || name.rfind("military.refit.", 0) == 0
                    || name.rfind("military.reorg.", 0) == 0;
            }, result);
        else if (asset.canonicalName == "dillen.assembly.military.subjects")
        {
            auto subjects = asset;
            subjects.content.erase(std::remove_if(subjects.content.begin(), subjects.content.end(), [](const auto& entry) {
                return std::none_of(entry.children.begin(), entry.children.end(), [](const auto& field) {
                    return field.key == "name" && (field.value == "military.unit"
                        || field.value == "military.refit.part" || field.value == "military.reorg.peer");
                });
            }), subjects.content.end());
            result.push_back(std::move(subjects));
        }
        else if (asset.canonicalName == "dillen.assembly.military.text"
            || asset.canonicalName == "dillen.assembly.military.lists"
            || asset.canonicalName == "dillen.assembly.military.selection_reset")
            result.push_back(asset);
    }
    return result;
}

struct Panel
{
    const Scenario& scenario;
    const presentation::GuiAssetCatalog& assets;
    const presentation::LocalisationCsvCatalog& localisation;
    const adapter::GuiCommandRouter& commands;
    gui::GuiDeclarativeDataStore local;
    gui::GuiDataRegistry& data;
    adapter::GuiQueryPublisher queries;
    adapter::GuiListPublisher lists;
    adapter::GuiTextPublisher text;

    Panel(const Scenario& state, const presentation::GuiAssetCatalog& guiAssets,
        const presentation::LocalisationCsvCatalog& labels, const adapter::GuiCommandRouter& router,
        const Assets& bindings, const std::shared_ptr<const gui::GuiConditions>& expressions, Entity unit)
        : scenario(state), assets(guiAssets), localisation(labels), commands(router),
          local(assets.CreateDataStore()), data(*local.Registry())
    {
        std::string message;
        if (!queries.Bind(bindings, scenario.session.Catalog(), message)
            || !lists.Bind(bindings, message) || !text.Bind(bindings, message))
            throw std::runtime_error(message);
        data.SetConditions(expressions);
        data.Set("app.panel", std::string("none"));
        data.Set("app.menu", false);
        data.Set("desktop.status", std::string{});
        data.Set("host.ready", true);
        data.Set("host.has_session", true);
        data.Set("host.preview", false);
        data.Set("host.busy", false);
        data.Set("military.selected", std::to_string(unit.value));
        Publish();
        Require(queries.Subjects().at("military.unit").id == unit.value, "wrong selected formation");
    }

    void Publish(bool expectDeselected = false)
    {
        auto& session = scenario.session;
        queries.Publish(session.Runtime().Query(), session.Catalog(),
            {{"player", {kernel::QuerySubjectKind::Entity, scenario.country.value}}},
            data, scenario.policy, {}, &session.StaticDefinitions());
        for (const auto& [name, result] : queries.Results())
            if (!result && result.status != runtime::QueryEvaluationStatus::Empty
                && result.status != runtime::QueryEvaluationStatus::Missing)
                throw std::runtime_error(name + ": " + result.message);
        Require(data.ResolveBool("app.command") && data.ResolveBool("military.unit.available") != expectDeselected
            && (!expectDeselected || data.ResolveText("military.selected") == "0"), "unexpected military selection");
        std::string message;
        if (!lists.Publish(data, message)) throw std::runtime_error(message);
        text.Publish(data, [&](std::string_view key) -> std::optional<std::string> {
            const auto* entry = localisation.Find(key);
            if (!entry || !entry->valid) return {};
            return presentation::ExpandLocalisationNewlines(entry->text);
        });
    }

    const gui::GuiListModel& Rows(const std::string& list) const
    {
        const auto* model = data.FindList(list);
        Require(model != nullptr, list + ": " + data.ResolveText(list + ".message"));
        return *model;
    }

    void RequireScheduled(const std::string& name, bool window = false) const
    {
        for (const auto& asset : scenario.session.PresentationAssets())
        {
            if (asset.kind != "desktop_view") continue;
            for (const auto& group : asset.content)
            {
                if (group.key != (window ? "window" : "group")) continue;
                bool includes = false;
                std::string condition;
                for (const auto& property : group.children)
                {
                    if (property.key == "when") condition = property.value;
                    if (property.key == (window ? "name" : "asset") && property.value == name) includes = true;
                }
                if (includes && !condition.empty() && data.EvaluateCondition(condition)) return;
            }
        }
        throw std::runtime_error("inactive desktop binding: " + name);
    }

    void CheckButton(const std::string& action, const std::string& name, bool enabled, int frame = 0) const
    {
        const auto widgets = assets.Interpreter().ResolveWindowLayout("single_unitpanel", data.MakeLayoutContext());
        std::size_t visible = 0;
        for (const auto& item : widgets)
        {
            if (!item.visible || !item.definition || item.definition->actions.onClick != action) continue;
            ++visible;
            Require(item.definition->name == name && item.enabled == enabled && (!frame || item.sourcedFrame == frame),
                "wrong military button, availability or frame: " + action + "/" + name);
        }
        Require(visible == (name.empty() ? 0u : 1u), "wrong visible button count: " + action);
    }

    gui::GuiActionContext ClickEvent(const std::string& window, const std::string& action,
        const std::string& list = {}, std::uint64_t id = 0, bool blocked = false) const
    {
        const auto& interpreter = assets.Interpreter();
        const auto widgets = list.empty() ? interpreter.ResolveWindowLayout(window, data.MakeLayoutContext())
            : interpreter.InstantiateListWidgets(window, list, Rows(list).size(), 0, data.MakeLayoutContext());
        const auto widget = std::find_if(widgets.begin(), widgets.end(), [&](const auto& item) {
            return item.visible && item.definition && item.definition->actions.onClick == action
                && (list.empty() || (item.listName == list && item.listItemId == id));
        });
        if (widget == widgets.end() || widget->enabled == blocked)
        {
            std::string detail = widget == widgets.end() ? " absent" : " enabled=" + std::to_string(widget->enabled);
            if (!list.empty())
            {
                const auto* row = data.FindStableListItem(list, id);
                detail += row ? (row->Find("can_refit") ? " refit-option" : " no-refit-option") : " no-row";
                for (const auto* key : {"division.catalog", "military.refit.parts", "military.subunits"})
                    if (const auto* rows = data.FindList(key)) detail += " " + std::string(key) + "=" + std::to_string(rows->size());
            }
            throw std::runtime_error("wrong widget state: " + window + "/" + list + "/" + action + "/" + std::to_string(id) + detail);
        }
        gui::GuiActionContext event;
        event.windowName = window;
        event.widgetName = widget->definition->name;
        event.phase = "click";
        event.action = widget->definition->actions.onClick;
        if (!list.empty())
        {
            Require(widget->listSlot != nullptr, "missing list slot: " + list);
            event.listName = widget->listName;
            event.listDataBinding = widget->listSlot->dataSource;
            event.listDataSource = data.ResolveDataPath(event.listDataBinding);
            event.listIndex = widget->listIndex;
            event.hasListItemId = true;
            event.listItemId = widget->listItemId;
            Require(event.FindListItem(data) != nullptr, "stale row: " + list);
        }
        return event;
    }

    gui::GuiActionContext Click(const std::string& window, const std::string& action, bool commit = false,
        const std::string& list = {}, std::uint64_t id = 0, bool blocked = false)
    {
        auto event = ClickEvent(window, action, list, id, blocked);
        Dispatch(event, commit, blocked);
        return event;
    }

    void Dispatch(const gui::GuiActionContext& event, bool commit, bool blocked)
    {
        auto& engine = scenario.session.Runtime();
        const runtime::SemanticScopeSubject actor{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, scenario.country.value, {}};
        const auto revision = engine.Query().Revision();
        const bool deselect = commit && event.action == "military.disband.accept";
        const auto result = commands.Dispatch(event, {{"player", actor}}, local, queries, &engine, scenario.commandPolicy,
            [&](const std::string& operation, const gui::GuiActionContext&, std::string& message) {
                if (operation != "refresh") { message = "unexpected host operation: " + operation; return false; }
                Publish(deselect);
                return true;
            });
        Require(result.handled && result.succeeded != blocked, event.action + ": " + result.message);
        Require(commit ? result.transaction && *result.transaction && engine.Query().Revision() > revision
                       : !result.transaction && engine.Query().Revision() == revision, "wrong transaction: " + event.action);
        if (!blocked) Publish(deselect);
    }

    std::uint64_t Option(const std::string& target) const
    {
        for (const auto& row : Rows("military.refit.menu").items)
        {
            const auto* key = std::get_if<std::string>(row.Find("key"));
            if (!key || *key != target) continue;
            const auto* label = localisation.Find(target);
            const auto* caption = std::get_if<std::string>(row.Find("caption"));
            Require(label && label->valid && caption && *caption == presentation::ExpandLocalisationNewlines(label->text),
                "unsourced upgrade label: " + target);
            return row.id;
        }
        throw std::runtime_error("missing upgrade option: " + target);
    }
};

inline void CheckBrowser(Panel& panel, Entity unit)
{
    panel.RequireScheduled("dillen.assembly.military.hierarchy");
    panel.Click("single_unitpanel", "military.oob.toggle");
    panel.Click("oobbrowser", "military.oob.toggle_split");
    Require(panel.data.ResolveBool("military.oob.split")
        && panel.data.FindStableListItem("military.oob.tree", unit.value)
        && panel.data.FindStableListItem("military.oob.peer", unit.value), "missing split OOB selection");
    panel.Click("oobbrowser", "military.oob.peer_collapse");
    Require(panel.data.ResolveNumber("military.oob.peer_folded") == 1
        && panel.data.ResolveNumber("military.oob.folded") == 0, "OOB folds not independent");
    panel.Click("oobbrowser", "military.oob.match");
    Require(panel.data.ResolveNumber("military.oob.peer_folded") == 0, "OOB match did not copy left");
    panel.Click("oobbrowser", "military.oob.toggle_split");
    Require(!panel.data.ResolveBool("military.oob.split"), "OOB secondary view stayed open");
    const auto& state = panel.scenario;
    const auto site = state.One(unit, Scenario::location);
    const auto* tooltip = panel.localisation.Find("THEATRE_ASSIGN_TROOPS_DESC");
    Require(tooltip && tooltip->valid && panel.data.ResolveText("military.oob.assign_tip")
        == presentation::ExpandLocalisationNewlines(tooltip->text), "OOB theatre assignment tooltip");
    panel.Click("oobbrowser", "military.oob.assign", true);
    const auto head = state.One(unit, Scenario::parent);
    Require(state.Field<std::string>(head, Scenario::node, "kind") == "theatre"
        && state.One(head, "dillen.country.force_node", true) == state.country
        && state.One(unit, Scenario::location) == site, "OOB theatre assignment did not preserve the deployed division");
}

inline void CheckSupport(Panel& panel, Entity unit)
{
    panel.RequireScheduled("dillen.assembly.military.orders");
    const auto& state = panel.scenario;
    const auto before = state.Manpower();
    const auto part = state.Related(unit, Scenario::parent, true).at(0);
    auto request = state.Arguments(unit, {state.country});
    request.inputs["request"] = Value(Value::Object{{"setting", Value("other")}, {"enabled", Value(true)}});
    Require(!state.Eligible("dillen.assembly.military::set_support", request), "unknown support flag accepted");
    request.subject = state.Arguments(part, {}).subject;
    request.inputs["request"] = Value(Value::Object{{"setting", Value("priority")}, {"enabled", Value(true)}});
    Require(!state.Eligible("dillen.assembly.military::set_support", request), "individual brigade accepted support order");
    const auto partValues = state.Field<Value::Object>(part, Scenario::node, "values");
    auto expected = state.Field<Value::Object>(unit, Scenario::node, "values");
    struct Flag { const char* setting; const char* widget; const char* field; const char* label; bool initial; };
    const Flag flags[] = {
        {"priority", "prio_checkbox", "is_prioritised", "PRIO", false},
        {"reinforcement", "reinf_checkbox", "may_reinforce", "REINF", true},
        {"upgrade", "upgrade_checkbox", "may_upgrade", "UPGRADE", true}};
    for (const auto& flag : flags)
    {
        const auto action = std::string("military.support.") + flag.setting;
        const auto current = std::string("military.orders.") + flag.setting;
        Require(panel.data.ResolveBool(current) == flag.initial, "wrong initial flag: " + current);
        panel.CheckButton(action, flag.widget, true, flag.initial ? 2 : 1);
        for (const bool enabled : {!flag.initial, flag.initial})
        {
            panel.Click("single_unitpanel", action, true);
            expected[flag.field] = Value(enabled);
            Require(state.Field<Value::Object>(unit, Scenario::node, "values") == expected
                && panel.data.ResolveBool(current) == enabled, "support order changed the wrong setting: " + current);
            const auto key = std::string(enabled ? "UW_TURN_OFF_" : "UW_TURN_ON_") + flag.label;
            const auto* label = panel.localisation.Find(key);
            Require(label && label->valid && panel.data.ResolveText(action + "_tip") == presentation::ExpandLocalisationNewlines(label->text),
                "support tooltip did not follow the committed flag: " + key);
            panel.CheckButton(action, flag.widget, true, enabled ? 2 : 1);
        }
    }
    Require(state.Manpower() == before && state.Field<Value::Object>(part, Scenario::node, "values") == partValues,
        "support order charged manpower or changed a brigade");
}

inline void CheckHigher(Panel& panel, Entity division, unsigned days)
{
    panel.RequireScheduled("dillen.assembly.military.orders");
    const auto& state = panel.scenario;
    const auto site = state.One(division, Scenario::location);
    const auto price = state.UnitValue("hq_brigade", "build_cost_manpower");
    const auto twentieth = [](double value) { return std::floor(value * 1000.0 / 20.0) / 1000.0; };
    const auto charge = std::round(twentieth(price) * kernel::kDecimalStorageScale) / kernel::kDecimalStorageScale;
    const auto strength = twentieth(state.UnitValue("hq_brigade", "max_strength"));
    Require(charge > 0.0 && strength > 0.0, "missing headquarters manpower or strength");
    const auto canRaise = [&](Entity subject) {
        return state.Eligible("dillen.assembly.military::create_higher", state.Arguments(subject, {state.country, state.world}));
    };
    Require(!canRaise(state.Related(division, Scenario::parent, true).at(0)), "brigade could raise headquarters");
    const auto awaitPrice = [&](Entity subject, const std::string& button) {
        while (state.Manpower() < price)
        {
            Require(days < Scenario::maximumRecruitmentDays && !canRaise(subject), button + ": manpower gate or recruitment limit");
            panel.CheckButton("military.create_higher", button, false);
            const auto before = state.Manpower();
            state.Day();
            ++days;
            Require(state.Manpower() > before, button + ": no headquarters manpower accrual");
            panel.Publish();
        }
    };
    const auto label = [&](const std::string& list, Entity member) {
        const auto* row = panel.data.FindStableListItem(list, member.value);
        const auto* title = row ? std::get_if<std::string>(row->Find("formation_name")) : nullptr;
        const auto& values = state.Field<Value::Object>(member, Scenario::node, "values");
        Require(title && !title->empty() && title->find('$') == std::string::npos && Value(*title) != values.at("name"),
            "unresolved headquarters name: " + list);
        return *title;
    };
    auto unit = division;
    for (const std::string kind : {"corps", "army", "armygroup", "theatre"})
    {
        const auto button = "create_" + kind;
        awaitPrice(unit, button);
        const auto before = state.Manpower();
        const auto sequence = state.Field<Integer>(state.world, "dillen.world.instance_sequence", "next");
        Require(canRaise(unit) && state.Related(unit, Scenario::parent).empty(), kind + ": unexpected parent or ineligible");
        panel.CheckButton("military.create_higher", button, true);
        panel.Click("single_unitpanel", "military.create_higher", true);
        const auto headquarters = state.One(unit, Scenario::parent);
        Require(state.Field<std::string>(headquarters, Scenario::node, "kind") == kind, kind + ": wrong echelon");
        Require(state.One(headquarters, Scenario::location) == site, kind + ": wrong site");
        Require(state.One(headquarters, "dillen.country.force_node", true) == state.country, kind + ": wrong country");
        const auto reserved = state.Field<Integer>(state.world, "dillen.world.instance_sequence", "next") - sequence;
        Require(reserved == 3, kind + ": reserved=" + std::to_string(reserved));
        const auto paid = before - state.Manpower();
        Require(EqualAmount(paid, charge), kind + ": paid=" + std::to_string(paid) + " expected=" + std::to_string(charge));
        const auto members = state.Related(headquarters, Scenario::parent, true);
        Require(members.size() == 2 && std::count(members.begin(), members.end(), unit) == 1, kind + ": wrong subordinates");
        const auto brigade = members.front() == unit ? members.back() : members.front();
        const auto& values = state.Field<Value::Object>(brigade, Scenario::node, "values");
        const auto& technology = std::get<Value::Object>(values.at("technology_components").data);
        Require(state.One(brigade, "dillen.country.force_node", true) == state.country
            && state.One(brigade, Scenario::location) == site && state.One(brigade, Scenario::parent) == headquarters
            && state.Field<std::string>(brigade, Scenario::node, "kind") == "regiment"
            && state.Field<std::string>(brigade, Scenario::node, "key") == "hq_brigade"
            && std::get<Reference>(values.at("home").data).value == site.value && values.at("experience") == Value(0.0)
            && values.at("is_reserve") == Value(false) && !technology.empty()
            && std::all_of(technology.begin(), technology.end(), [](const auto& entry) { return entry.second == Value(Integer{0}); })
            && state.Field<bool>(brigade, "dillen.force.military", "initialized")
            && state.Field<bool>(brigade, "dillen.force.military", "paid_effective_ready")
            && EqualAmount(state.Field<double>(brigade, "dillen.force.military", "strength"), strength)
            && EqualAmount(state.Field<double>(brigade, "dillen.force.military", "highest_strength"), strength),
            kind + ": uninitialized or incorrectly staffed headquarters brigade");
        Require(panel.queries.Subjects().at("military.unit").id == unit.value && !canRaise(unit),
            kind + ": lost selection or duplicate immediate headquarters allowed");
        panel.CheckButton("military.create_higher", button, false);
        const auto parentName = label("military.parents", headquarters);
        panel.Click("single_unitpanel", "military.select", false, "military.parents", headquarters.value);
        Require(panel.queries.Subjects().at("military.unit").id == headquarters.value
            && panel.data.ResolveText("military.detail.kind") == kind
            && panel.data.ResolveText("military.detail.formation_name") == parentName, kind + ": parent navigation failed");
        label("military.brigades", brigade);
        unit = headquarters;
    }
    Require(!canRaise(unit) && state.Related(unit, Scenario::parent).empty(), "theatre admits a higher command");
    panel.CheckButton("military.create_higher", "", false);
    const auto corps = state.One(division, Scenario::parent);
    const auto army = state.One(corps, Scenario::parent);
    auto& engine = state.session.Runtime();
    const auto moved = engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.force.commands::reparent"),
        std::nullopt, state.Arguments(division, {state.country, army}), engine.Query().Tick(), state.commandPolicy);
    Require(moved && state.One(division, Scenario::parent) == army, "cannot exercise a skipped command level");
    panel.data.Set("military.selected", std::to_string(division.value));
    panel.Publish();
    awaitPrice(division, "create_corps");
    const auto before = state.Manpower();
    panel.Click("single_unitpanel", "military.create_higher", true);
    const auto inserted = state.One(division, Scenario::parent);
    Require(inserted != corps && state.Field<std::string>(inserted, Scenario::node, "kind") == "corps"
        && state.One(inserted, Scenario::parent) == army && state.One(corps, Scenario::parent) == army
        && EqualAmount(before - state.Manpower(), charge), "new corps lost its superior or displaced the former corps");
    state.CheckFormation(division, site, 3);
}

inline void CheckDisband(Panel& panel, Entity unit)
{
    panel.RequireScheduled("dillen.assembly.military.orders");
    const auto& state = panel.scenario;
    const auto site = state.One(unit, Scenario::location);
    const auto parts = state.Related(unit, Scenario::parent, true);
    const auto before = state.Manpower();
    const auto ask = [&] {
        panel.Click("single_unitpanel", "military.disband.ask");
        panel.RequireScheduled("military_disband_confirm", true);
        Require(panel.data.ResolveBool("military.disband.open")
            && panel.data.ResolveText("military.disband.target") == std::to_string(unit.value)
            && panel.data.ResolveNumber("military.orders.confirmation_matches") == 1
            && !panel.data.ResolveText("military.disband.description").empty(), "missing or untargeted disband confirmation");
    };
    ask();
    const auto stale = panel.ClickEvent("military_disband_confirm", "military.disband.accept");
    panel.Click("military_disband_confirm", "military.disband.decline");
    panel.Dispatch(stale, false, true);
    state.CheckFormation(unit, site, parts.size());
    Require(!panel.data.ResolveBool("military.disband.open") && panel.data.ResolveText("military.disband.target") == "0"
        && panel.data.ResolveNumber("military.orders.confirmation_matches") == 0
        && panel.queries.Subjects().at("military.unit").id == unit.value && state.Manpower() == before
        && state.Related(unit, Scenario::parent, true) == parts, "declining disband changed the formation");
    ask();
    assembly_disband::Check(state, unit, [&] {
        panel.Click("military_disband_confirm", "military.disband.accept", true);
    });
    Require(!panel.data.ResolveBool("military.disband.open") && panel.data.ResolveText("military.disband.target") == "0"
        && state.Manpower() > before, "disband did not close or refund the paid militia");
}

inline void CheckSplit(Panel& panel, Entity unit)
{
    panel.RequireScheduled("dillen.assembly.military.reorganization");
    const auto& state = panel.scenario;
    const auto parts = state.Related(unit, Scenario::parent, true);
    const auto site = state.One(unit, Scenario::location);
    const auto before = state.Manpower();
    panel.Click("single_unitpanel", "military.reorg.new_unit");
    Require(panel.data.ResolveBool("military.reorg.open") && panel.Rows("military.reorg.left").size() == parts.size(),
        "split chooser missing roster");
    panel.Click("single_unitpanel", "military.reorg.split", true);
    std::set<std::uint64_t> parents;
    for (const auto part : parts)
    {
        const auto owner = state.One(part, Scenario::parent);
        Require(parents.insert(owner.value).second && panel.data.FindStableListItem("military.selection_ids", owner.value),
            "split did not select distinct divisions");
        state.CheckFormation(owner, site, 1);
    }
    Require(parents.count(unit.value) && !panel.data.ResolveBool("military.reorg.open")
        && panel.Rows("military.selection_ids").size() == parts.size()
        && panel.data.ResolveText("military.selected") == std::to_string(unit.value)
        && state.Manpower() == before, "split lost the original division or changed manpower");
}

inline void CheckTransfers(Panel& panel, Entity unit)
{
    const auto& state = panel.scenario;
    const auto parts = state.Related(unit, Scenario::parent, true);
    const auto site = state.One(unit, Scenario::location);
    const auto before = state.Manpower();
    panel.Click("single_unitpanel", "military.reorg.new_unit");
    panel.Click("single_unitpanel", "military.reorg.move", true, "military.reorg.left", parts.at(0).value);
    const auto peer = state.One(parts.at(0), Scenario::parent);
    Require(peer != unit && panel.data.ResolveBool("military.multi")
        && panel.data.ResolveNumber("military.selection_count") == 2
        && panel.queries.Subjects().at("military.reorg.peer").id == peer.value, "wrong detachment selection");
    panel.RequireScheduled("dillen.assembly.military.reorganization");
    state.CheckFormation(unit, site, 2);
    state.CheckFormation(peer, site, 1);
    panel.Click("multi_unitpanel", "military.reorg.move", false, "military.reorg.right", parts.at(0).value, true);
    panel.Click("multi_unitpanel", "military.reorg.close");
    panel.Click("multi_unitpanel", "military.reorg.organize");
    Require(!state.Eligible("dillen.force.commands::reparent", state.Arguments(parts.at(1), {state.country, peer})),
        "ordinary reparent did not reject a regiment");
    panel.Click("multi_unitpanel", "military.reorg.move", true, "military.reorg.left", parts.at(1).value);
    Require(state.One(parts.at(1), Scenario::parent) == peer, "left to right did not move requested brigade");
    panel.Click("multi_unitpanel", "military.reorg.move", true, "military.reorg.right", parts.at(0).value);
    Require(state.One(parts.at(0), Scenario::parent) == unit && state.One(parts.at(1), Scenario::parent) == peer
        && state.One(parts.at(2), Scenario::parent) == unit && state.Manpower() == before,
        "round trip transfer changed other brigades or manpower");
    state.CheckFormation(unit, site, 2);
    state.CheckFormation(peer, site, 1);
}

inline void CheckRefit(Panel& panel, Entity unit, RefitCase operation)
{
    panel.RequireScheduled("dillen.assembly.military.refit");
    panel.RequireScheduled("dillen.assembly.production.division_candidates");
    const auto& state = panel.scenario;
    auto& engine = state.session.Runtime();
    const bool ordered = operation == RefitCase::Ordered;
    const auto site = state.One(unit, Scenario::location);
    const auto source = state.Related(unit, Scenario::parent, true).at(0);
    const auto values = state.Field<Value::Object>(source, Scenario::node, "values");
    const auto before = state.Manpower();
    const auto previous = state.Receipts().size();
    const auto project = state.Field<Integer>(state.country, Scenario::projects, "next_id");
    const auto open = [&] {
        panel.Click("single_unitpanel", "military.refit.open", false, "military.brigades", source.value);
        Require(panel.queries.Subjects().at("military.refit.part").id == source.value, "upgrade selected wrong brigade");
    };
    open();
    panel.Click("single_unitpanel", "military.refit.choose", false, "military.refit.menu", panel.Option("UPGRADE_CANCEL"));
    Require(!panel.data.ResolveBool("military.refit.part.available") && !state.Find("production", project)
        && state.Manpower() == before && state.Receipts().size() == previous, "dismissing chooser paid for a refit");
    open();
    panel.Click("single_unitpanel", "military.refit.choose", true, "military.refit.menu", panel.Option("infantry_brigade"));
    const auto& line = state.Line("production", project);
    const auto& record = std::get<Value::Object>(line.at("refit").data);
    const auto& submitted = state.Receipt("submit", project, previous);
    const double paid = std::get<double>(line.at("manpower").data);
    const auto returned = std::get<Integer>(record.at("old_manpower_returned_raw").data);
    const double balance = state.Manpower();
    Require(!engine.Query().Entities().Find(source) && record.at("actual_source_destroyed") == Value(true)
        && record.at("source_definition") == values.at("type") && record.at("source_experience") == values.at("experience")
        && std::get<Reference>(record.at("original_parent").data).value == unit.value
        && line.at("key") == Value("infantry_brigade") && submitted.at("quote") == record.at("quote")
        && paid > 0.0 && returned > 0 && submitted.at("new_manpower_paid") == Value(paid)
        && EqualAmount(balance, before + static_cast<double>(returned) / 1000.0 - paid), "incorrect refit debit or provenance");
    state.CheckFormation(unit, site, 2);
    const auto rowId = [&](Integer id, bool ready) {
        const auto& rows = panel.Rows("military.refit.lines");
        Require(rows.size() == 1, "wrong refit queue for original division");
        const auto& row = rows.items.front();
        const auto* key = std::get_if<Integer>(row.Find("project"));
        const auto* phase = std::get_if<Integer>(row.Find("ready"));
        Require(key && *key == id && phase && *phase == (ready ? 1 : 0), "wrong refit queue identity or phase");
        return row.id;
    };
    const auto action = [&](Integer id, bool ready) {
        const auto event = panel.Click("single_unitpanel", ready ? "military.refit.deploy" : "military.refit.cancel",
            true, "military.refit.lines", rowId(id, ready));
        panel.Dispatch(event, false, true);
        Require(panel.Rows("military.refit.lines").size() == 0, "consumed refit still actionable");
    };
    if (operation == RefitCase::Cancel)
    {
        action(project, false);
        const auto& canceled = state.Receipt("cancel", project, previous + 1);
        Require(!state.Find("production", project) && !engine.Query().Entities().Find(source)
            && canceled.at("restored_source") == Value(false) && canceled.at("manpower_refund") == Value(paid)
            && EqualAmount(state.Manpower(), balance + paid), "cancel duplicated the source or refunded the wrong cost");
        state.CheckFormation(unit, site, 2);
        return;
    }
    const auto completed = state.Complete(project, true, ordered);
    panel.Publish();
    if (ordered)
    {
        Require(panel.Rows("military.refit.lines").size() == 0 && state.Receipts().size() == previous + 1,
            "ordered delivery left a manual action or duplicated a receipt");
    }
    else
    {
        state.CheckFormation(unit, site, 2);
        Require(state.Receipts().size() == previous + 1, "completion unexpectedly deployed a refit");
        action(completed, true);
        const auto& receipt = state.Receipt("deploy", completed, previous + 1);
        const auto& delivered = state.Line("completed", completed);
        Require(delivered.at("unit") == receipt.at("unit") && delivered.at("refit_return") == receipt.at("deployment"),
            "manual deployment disagrees with its receipt");
    }
    const auto& deployed = state.Line("completed", completed);
    const Entity destination{std::get<Reference>(deployed.at("unit").data).value};
    const auto kind = kernel::StableStaticDefinitionTypeId("dillen.force.kind.definition");
    const auto regiment = kernel::StableStaticDefinitionId(kind, "dillen.force.kind.regiment");
    const auto& catalog = state.session.Catalog();
    const auto slot = catalog.ResolveStaticDefinitionFieldSlot(regiment, "reparentable");
    const auto* reparentable = slot ? catalog.FindStaticDefinitionValue(regiment, *slot) : nullptr;
    Require(reparentable && *reparentable == Value(false), "ordinary regiment reparent must remain disabled");
    Require(destination == unit && deployed.at("state") == Value("deployed") && !engine.Query().Entities().Find(source)
        && deployed.at("refit_return") == Value("original_parent"), "eligible refit did not rejoin its original division");
    state.CheckFormation(unit, site, 3);
    state.CheckOfficerLedger("after refit return");
    std::size_t replacements = 0;
    for (const auto part : state.Related(destination, Scenario::parent, true))
    {
        if (state.Field<std::string>(part, Scenario::node, "key") != "infantry_brigade") continue;
        const auto& sources = state.Field<Value::Object>(part, "dillen.force.military", "paid_effective_sources");
        Require(state.Field<bool>(part, "dillen.force.military", "initialized")
            && state.One(part, Scenario::parent) == destination && state.One(part, Scenario::location) == site
            && sources.at("parent") == deployed.at("unit"), "replacement still references its temporary formation");
        ++replacements;
    }
    Require(replacements == 1, "expected exactly one initialized replacement");
    std::cout << "ASSEMBLY_MILITARY_DEPLOY mode=" << (ordered ? "ordered" : "manual")
              << " destination=original_parent\n";
}

template<class SelectQueries>
inline bool Check(host::StandaloneSession& session, const std::map<std::string, Entity>& countries,
    std::uint64_t worldId, const presentation::GuiAssetCatalog& guiAssets,
    const presentation::LocalisationCsvCatalog& localisation, const adapter::GuiCommandRouter& commands,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy,
    const Save& opening, const SelectQueries& selectQueries, const std::shared_ptr<const gui::GuiConditions>& preparedExpressions,
    bool fundFromDisbandment = false)
{
    const persistence::RuntimePersistenceService storage;
    auto& engine = session.Runtime();
    const auto restore = [&] {
        Save restored;
        return storage.Load(engine, opening) && storage.Save(engine, restored) && restored == opening;
    };
    bool passed = true;
    std::string stage = "recruitment";
    try
    {
        Require(static_cast<bool>(storage.Load(engine, opening)), "opening unavailable");
        const Scenario state{session, countries.at(fundFromDisbandment ? "GER" : "SOV"), Entity{worldId}, policy, commandPolicy,
            fundFromDisbandment};
        assembly_exile_pool::CheckOpening(state);
        unsigned recruitmentDays = 0;
        Save paid;
        const auto pay = [&]() {
            state.CheckRecruitmentSite();
            recruitmentDays = 0;
            state.AwaitRecruitment(recruitmentDays);
            stage = "paid division";
            const auto unit = state.CreateDivision();
            stage = "refit recruitment";
            state.AwaitRecruitment(recruitmentDays, unit);
            Require(storage.Save(engine, paid) && paid != opening, "paid division snapshot");
            return unit;
        };
        if (fundFromDisbandment) state.FundFromDisbandment();
        auto unit = pay();
        const auto bindings = Bindings(session, selectQueries);
        const auto run = [&](const char* name, const auto& check) {
            stage = name;
            try
            {
                Require(static_cast<bool>(storage.Load(engine, paid)), "cannot reload paid division");
                {
                    Panel panel(state, guiAssets, localisation, commands, bindings, preparedExpressions, unit);
                    check(panel, unit);
                }
                Save after, reloaded;
                const auto saved = storage.Save(engine, after);
                Require(static_cast<bool>(saved), "save after command: " + saved.message);
                const auto restored = storage.Load(engine, after);
                Require(static_cast<bool>(restored), "restore after command: " + restored.message);
                const auto repeated = storage.Save(engine, reloaded);
                Require(repeated && reloaded == after, "branch round trip: " + repeated.message);
            }
            catch (const std::exception& error)
            {
                passed = false;
                std::cerr << "ASSEMBLY_MILITARY_OPERATIONS_FAILED " << name << ": " << error.what() << std::endl;
            }
            Require(restore(), "opening did not restore after " + stage);
        };
        run("oob", CheckBrowser);
        run("support", CheckSupport);
        run("create_higher", [&](Panel& panel, Entity selected) { CheckHigher(panel, selected, recruitmentDays); });
        run("disband", CheckDisband);
        run("split", CheckSplit);
        run("transfer", CheckTransfers);
        run("cancel_refit", [](Panel& panel, Entity selected) { CheckRefit(panel, selected, RefitCase::Cancel); });
        run("deploy_refit", [](Panel& panel, Entity selected) { CheckRefit(panel, selected, RefitCase::Manual); });
        stage = "ordered deployment session";
        state.StartPlayer();
        if (fundFromDisbandment) state.FundFromDisbandment();
        unit = pay();
        run("ordered_refit", [](Panel& panel, Entity selected) { CheckRefit(panel, selected, RefitCase::Ordered); });
    }
    catch (const std::exception& error)
    {
        passed = false;
        std::cerr << "ASSEMBLY_MILITARY_OPERATIONS_FAILED " << stage << ": " << error.what() << std::endl;
    }
    catch (...)
    {
        passed = false;
        std::cerr << "ASSEMBLY_MILITARY_OPERATIONS_FAILED " << stage << ": unexpected exception" << std::endl;
    }
    if (!restore())
    {
        std::cerr << "ASSEMBLY_MILITARY_OPERATIONS_RESTORE_FAILED" << std::endl;
        return false;
    }
    if (passed)
        std::cout << "ASSEMBLY_MILITARY_OPERATIONS oob=ok support=ok higher=4 insert=ok disband=decline+accept split=ok detach=ok transfer=ok refit=paid cancel=ok deploy=ok "
                  << "ordered=ok opening=restored" << std::endl;
    return passed;
}

}
