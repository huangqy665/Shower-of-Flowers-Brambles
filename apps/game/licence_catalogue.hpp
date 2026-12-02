#pragma once

#include "economy_panels.hpp"

namespace dillen::apps {

class LicenceCatalogue
{
    using Panels = EconomyPanels;
    using Unit = Panels::Unit;
    using Value = kernel::MechanismValue;
    using Country = kernel::EntityId;
    using Session = host::StandaloneSession;
    static void Read(Panels& view, PlayerFrontend& ui, Session& session, Country country)
    {
        view.session_ = &session;
        view.player_ = country;
        view.designSnapshot_ = session.Runtime().AcquireQuerySnapshot();
        view.LoadProductionDefinitions(ui.Interpreter(), session);
        const auto field = [&](const char* component, const char* name) {
            return Panels::Field(session, *view.designSnapshot_, country, component, name);
        };
        if (const auto* active = field("dillen.country.technology", "active_units")) view.activeUnits_ = *active;
        const auto* levels = field("dillen.country.projects", "levels");
        const auto* source = field("dillen.country.technology", "source_levels");
        view.catalogReady_ = Panels::Flag(field("dillen.country.technology", "catalog_ready")) && levels && source && *levels == *source;
    }
    static bool Unlocked(const Panels& view, const Unit& unit)
    {
        const auto* active = Panels::As<bool>(Panels::Lookup(unit.definition->fields, "active"));
        if (!active || *active) return true;
        if (view.catalogReady_) return Panels::Flag(Panels::Member(&view.activeUnits_, unit.key));
        const auto* levels = Panels::Field(*view.session_, *view.designSnapshot_, view.player_, "dillen.country.projects", "levels");
        return std::any_of(unit.activators.begin(), unit.activators.end(), [&](const auto& key) {
            const auto* level = Panels::As<std::int64_t>(Panels::Member(levels, key));
            return level && *level > 0;
        });
    }
    static bool ProjectCosts(const Panels& home, Country seller, const Unit& unit, Value& costs, Value& modifiers)
    {
        const auto& session = *home.session_;
        const auto* command = session.FindNativeEffectCommand("game.diplomacy.licence","model_price");
        if (!command) return false;
        kernel::AlgorithmSemanticContextTransaction transaction;
        kernel::AlgorithmSemanticBuildReport report;
        if (!authoring::ResolveNativeEffectCommand(*command,{Value(unit.key),Value(std::int64_t{0})},session.Catalog(),transaction,report)) return false;
        auto args = Panels::Arguments(home.player_,1);
        args.roles[0] = std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,kernel::StableEntityTypeId("dillen.country").value,seller.value}};
        runtime::AlgorithmExecutionBudget budget(Policy());
        runtime::SemanticQueryContext query{*home.designSnapshot_,home.designSnapshot_->Mechanisms(),session.Catalog(),budget};
        query.subject = args.subject; query.roles = args.roles;
        if (!Panels::Matched(runtime::EvaluateSemanticPredicate(transaction.Precondition(),query))) return false;
        const auto proposed = runtime::LowerSemanticContextEffects(transaction.effects,{session.World(),session.Catalog(),budget,
            home.designSnapshot_->Tick(),args.subject,args.roles});
        if (!proposed) return false;
        const auto projected = [&](const char* component, const char* key) -> const Value* {
            const auto type = kernel::StableComponentTypeId(component);
            const auto field = session.Catalog().ResolveComponentFieldSlot(type,1,key);
            if (!field) return nullptr;
            for (auto it = proposed.commands.rbegin(); it != proposed.commands.rend(); ++it)
                if (const auto* set = std::get_if<kernel::ComponentSetFieldCommand>(&it->payload);
                    set && set->owner == home.player_ && set->component == type && set->field == *field) return &set->value.Read();
            return Field(session,*home.designSnapshot_,home.player_,component,key);
        };
        const auto* prices = projected("dillen.country.technology","unit_costs");
        const auto* reserve = Panels::Member(projected("dillen.country.political_values","values"),"production_modifier_fields");
        if (!Panels::As<Value::Object>(prices) || !Panels::As<Value::Object>(reserve)) return false;
        costs = *prices; modifiers = *reserve;
        return true;
    }
    static std::optional<std::int64_t> Power(const Panels& view, const Unit& unit)
    {
        const auto* levels = Panels::Field(*view.session_, *view.designSnapshot_, view.player_, "dillen.country.projects", "levels");
        if (!Panels::As<Value::Object>(levels)) return {};
        std::map<std::string, std::int64_t> stat;
        for (const char* name : {"soft_attack","hard_attack","ap_attack","toughness","defensiveness","armor_value","softness",
            "air_attack","air_defence","sea_attack","sea_defence","hull"})
        {
            const auto base = Milli(Panels::Number(Panels::Lookup(unit.definition->fields, name)).value_or(0));
            if (!base || *base < -100000000 || *base > 100000000) return {};
            stat.emplace(name,*base);
        }
        for (const auto* tech : unit.technologies)
        {
            const auto* techKey = Panels::As<std::string>(Panels::Lookup(tech->fields, "source_key"));
            const auto* level = techKey ? Panels::As<std::int64_t>(Panels::Member(levels, *techKey)) : nullptr;
            const auto* effects = Panels::As<Value::List>(Panels::Lookup(tech->fields, unit.key));
            if (!effects || !level || *level < 0) return {};
            for (const auto& entry : *effects)
                if (const auto* fields = Panels::As<Value::Object>(&entry))
                    for (auto& [key, raw] : stat)
                        if (const auto delta = Panels::Number(Panels::Lookup(*fields, key)))
                        {
                            const auto added = Milli(*delta * static_cast<double>(*level));
                            if (!added || std::abs(static_cast<double>(raw) + *added) > 100000000) return {};
                            raw += *added;
                        }
        }
        if (unit.domain == "land") return (stat["soft_attack"] + stat["hard_attack"] + stat["ap_attack"]
            + (stat["toughness"] + stat["defensiveness"]) / 10 + stat["armor_value"]) * (2000 - stat["softness"]) / 1000;
        if (unit.domain == "air") return stat["air_attack"] + stat["air_defence"] + 500;
        if (unit.domain == "naval") return (500 + stat["sea_attack"] + stat["sea_defence"]) * stat["hull"] / 1000;
        return {};
    }
public:
    struct Row
    {
        kernel::StaticDefinitionId id;
        std::string key, model, counter;
        std::optional<std::int64_t> manpower;
    };
    std::vector<Row> rows;
    std::optional<std::int64_t> cash, men;
    runtime::WorldQuerySnapshotHandle publication;
    static std::optional<std::int64_t> Milli(double number)
    {
        const auto internal = kernel::DecimalToInternal(number);
        if (!internal) return {};
        return internal.scaled / (kernel::kDecimalInternalScale / 1000);
    }
    static const Value* Field(const Session& session, const runtime::WorldQuerySnapshot& snapshot,
        Country entity, const char* component, const char* name)
    { return Panels::Field(session, snapshot, entity, component, name); }
    static kernel::AlgorithmExecutionPolicy Policy() { return Panels::Policy(); }
    void Refresh(PlayerFrontend& ui, Session& session, Country buyer, Country seller)
    {
        rows.clear();
        cash.reset(); men.reset();
        publication = session.Runtime().AcquireQuerySnapshot();
        if (!buyer || !seller || buyer == seller || !session.IsReady()) return;
        Panels home, foreign;
        Read(home, ui, session, buyer);
        Read(foreign, ui, session, seller);
        const auto amount = [&](const char* key) -> std::optional<std::int64_t> {
            const auto* stocks = Field(session, *publication, buyer, "dillen.country.stockpiles", "amounts");
            const auto number = Panels::Number(Panels::Member(stocks, key));
            return number ? Milli(*number) : std::nullopt;
        };
        cash = amount("money"); men = amount("manpower");
        Value prices, modifiers;
        bool projected = false;
        for (const auto* branch : {"land","air","naval"})
        {
            foreign.builder_ = branch;
            foreign.ReadBuildLimits();
            home.reserve_ = foreign.builder_ == "land";
            for (const auto& [id, unit] : foreign.units_)
            {
                const auto local = home.units_.find(id);
                if (unit.domain != branch || local == home.units_.end() || !Unlocked(foreign, unit)
                    || Panels::Flag(Panels::Lookup(unit.definition->fields, "capital"))
                    || (foreign.buildLimits_.count(unit.key) && foreign.buildLimits_.at(unit.key) < 1)) continue;
                if (Unlocked(home, local->second))
                {
                    const auto ours = Power(home, local->second), theirs = Power(foreign, unit);
                    if (!ours || !theirs || *ours > *theirs) continue;
                }
                if (!Power(foreign, unit)) continue;
                foreign.equipment_.clear(); foreign.designPhoto_.clear();
                foreign.SetModel(ui, unit);
                auto quote = home.ReadFigures(local->second);
                if (!quote.manpower)
                {
                    if (!projected) projected = ProjectCosts(home,seller,unit,prices,modifiers);
                    if (projected) home.PriceDesign(quote,local->second,&prices,&modifiers);
                }
                rows.push_back({unit.definition->id,unit.key,foreign.root_.ResolveText("economy.unit_name"),unit.counter,
                    quote.manpower ? Milli(*quote.manpower) : std::nullopt});
            }
        }
        std::sort(rows.begin(), rows.end(), [&](const auto& left, const auto& right) {
            const auto& first = foreign.units_.at(left.id.value).definition->source;
            const auto& second = foreign.units_.at(right.id.value).definition->source;
            return std::tie(first.virtualPath, first.line, first.column, left.key) < std::tie(second.virtualPath, second.line, second.column, right.key);
        });
    }
    const Row* Find(kernel::StaticDefinitionId id) const
    {
        const auto found = std::find_if(rows.begin(), rows.end(), [id](const auto& row) { return row.id == id; });
        return found == rows.end() ? nullptr : &*found;
    }
};

}
