#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <variant>
#include <vector>
#include "assembly_service_movement_acceptance.hpp"
#include "authoritative_world.hpp"
#include "runtime_persistence.hpp"

namespace dillen::tests::assembly_model {

using assembly_service::Entity;
using assembly_service::Integer;
using assembly_service::Require;
using assembly_service::Scenario;
using assembly_service::Value;
using Object = Value::Object;
using List = Value::List;
using Reference = kernel::MechanismReference;
using Definition = kernel::StaticDefinition;
using Countries = std::map<std::string, Entity>;

inline constexpr const char* node = "dillen.force.node";
inline constexpr const char* military = "dillen.force.military";
inline constexpr const char* projects = "dillen.country.projects";

struct Opening
{
    const char* tag;
    Integer leaves;
    Integer given;
    Integer experienceSum;
    Integer reserves;
    Integer explicitModels;
    Integer orders;
};

inline constexpr Opening opening1936[]{
    {"CDB", 65, 56, 840, 0, 0, 0}, {"CGD", 26, 0, 0, 4, 0, 0}, {"CGX", 63, 0, 0, 59, 0, 0},
    {"CHC", 29, 29, 1960, 0, 0, 0}, {"CHI", 247, 70, 890, 0, 0, 1}, {"CHN", 14, 2, 20, 0, 0, 0},
    {"CJC", 26, 21, 450, 0, 0, 0}, {"CJD", 45, 0, 0, 0, 0, 0}, {"CNM", 27, 0, 0, 0, 0, 0},
    {"CQM", 30, 0, 0, 0, 0, 0}, {"CSC", 72, 0, 0, 0, 0, 0}, {"CSD", 17, 0, 0, 0, 0, 0},
    {"CSX", 37, 0, 0, 11, 0, 0}, {"CSY", 13, 4, 60, 0, 0, 0}, {"CXK", 8, 0, 0, 0, 0, 0},
    {"CXM", 9, 8, 180, 0, 0, 0}, {"CYN", 17, 12, 300, 0, 0, 0}, {"ENG", 274, 0, 0, 33, 0, 3},
    {"FRA", 227, 12, 310, 73, 0, 1}, {"GER", 177, 133, 6125, 109, 0, 0}, {"JAP", 443, 326, 18000, 40, 133, 9},
    {"MAN", 173, 158, 3950, 148, 0, 0}, {"SIA", 16, 0, 0, 6, 0, 0}, {"USA", 259, 0, 0, 72, 103, 0},
    {"ARG", 0, 0, 0, 0, 0, 0}, {"ITA", 0, 0, 0, 0, 0, 0}, {"SOV", 0, 0, 0, 0, 0, 0}
};

struct Results
{
    std::map<std::string, Integer> failures;
    Integer leaves{}, given{}, inherited{}, explicitModels{}, emptyTypes{}, orders{}, headquarters{}, samples{};
    Integer doctrineContrasts{};

    void Verify(bool valid, const std::string& stage, const std::string& detail)
    {
        if (!valid && ++failures[stage] == 1)
            std::cerr << "ASSEMBLY_MODEL_FAILED " << stage << " " << detail << std::endl;
    }

    void Expect(const Value* actual, const Value& expected, const std::string& stage, const std::string& label)
    {
        if (!actual || *actual != expected)
            Verify(false, stage, label + " expected=" + Scenario::Describe(&expected) + " actual=" + Scenario::Describe(actual));
    }
};

inline std::string Lower(std::string key)
{
    for (auto& letter : key)
        if (letter >= 'A' && letter <= 'Z') letter = static_cast<char>(letter - 'A' + 'a');
    return key;
}

inline double Number(const Value& value)
{
    if (const auto* integer = std::get_if<Integer>(&value.data)) return static_cast<double>(*integer);
    return std::get<double>(value.data);
}

inline const Object& Origin(const Object& fields, const char* key)
{
    const auto* value = fields.get(key);
    const auto* object = value ? std::get_if<Object>(&value->data) : nullptr;
    if (!object) throw std::runtime_error(std::string("expected object ") + key + " actual=" + Scenario::Describe(value));
    return *object;
}

inline void RequireOpening(const Scenario& state, Entity world, Integer days)
{
    state.CheckClock(world);
    Require(state.Field<Integer>(world, "dillen.world.clock", "origin_units") == days * 24
        && state.Field<Integer>(world, "dillen.world.clock", "origin_tick") == static_cast<Integer>(state.engine.Query().Tick()),
        "requires untouched opening at origin_units=" + std::to_string(days * 24));
}

inline std::vector<const Definition*> Technologies(Results& result, const kernel::StaticDefinitionRegistry& catalog)
{
    std::vector<const Definition*> technologies;
    const auto technologyType = kernel::StableStaticDefinitionTypeId("dillen.technology.definition");
    const auto modelType = kernel::StableStaticDefinitionTypeId("dillen.technology.unit_model");
    Integer models = 0;
    for (const auto& definition : catalog.All())
    {
        if (definition.type == technologyType) technologies.push_back(&definition);
        if (definition.type == modelType) ++models;
    }
    Require(technologies.size() == 329, "technology catalog size=" + std::to_string(technologies.size()));
    result.Verify(models == 154, "model.catalog", "expected=154 actual=" + std::to_string(models));
    return technologies;
}

inline Integer EntryLevel(const Definition& technology, const Object& levels, const std::string& name, Integer installed)
{
    const auto& fields = technology.fields;
    const auto* reached = levels.get(name);
    if (!reached || !fields.count("change") || fields.at("change") != Value(false)
        || (fields.count("can_upgrade") && fields.at("can_upgrade") != Value(true)))
        return installed;
    return installed + (installed < std::get<Integer>(reached->data) ? 1 : 0);
}

inline void CheckEquipment(Results& result, const Scenario& state, const kernel::StaticDefinitionRegistry& catalog,
    const std::vector<const Definition*>& technologies, const std::string& tag, const Object& levels, Entity unit,
    const Definition& type, const Object& values, const std::string& label, const Object* alternate = nullptr)
{
    const auto key = Lower(std::get<std::string>(type.fields.at("source_key").data));
    const auto number = std::get<Integer>(values.at("historical_model").data);
    Require(number >= 0 && number < 10, "unexpected historical model " + std::to_string(number));
    const auto* model = catalog.Find(kernel::StableStaticDefinitionTypeId("dillen.technology.unit_model"),
        "dillen.technology.model." + Lower(tag) + "." + key + "." + std::to_string(number));
    const auto subject = label + " " + key + "." + std::to_string(number);
    std::map<std::string, Integer> listed;
    if (model)
    {
        ++result.explicitModels;
        const auto* source = values.get("technology_model");
        result.Verify(source && *source == Value(kernel::MakeStaticDefinitionReference(model->type, model->id)),
            "model.source", subject + " expected=" + model->canonicalName);
        for (const auto& entry : std::get<List>(model->fields.at("components").data))
        {
            const auto& row = std::get<Object>(entry.data);
            listed[std::get<std::string>(row.at("technology").data)] = std::get<Integer>(row.at("level").data);
        }
    }
    result.Expect(values.get("technology_component_status"), Value(model ? "historical_model_explicit" : "historical_model_default"),
        "model.status", subject);
    const auto* components = values.get("technology_components");
    const auto* installed = components ? std::get_if<Object>(&components->data) : nullptr;
    result.Verify(installed != nullptr, "model.components", subject + " missing installed levels");
    auto organisation = Number(type.fields.at("default_organisation"));
    std::size_t applicable = 0;
    for (const auto* technology : technologies)
    {
        const auto& fields = technology->fields;
        const auto effect = fields.find(key);
        if (effect == fields.end()) continue;
        ++applicable;
        const auto& name = std::get<std::string>(fields.at("source_key").data);
        const auto& allow = std::get<List>(fields.at("allow").data);
        const bool conditional = std::get<Integer>(fields.at("additional_offset").data) == 0
            && std::any_of(allow.begin(), allow.end(), [](const Value& block) { return !std::get<Object>(block.data).empty(); });
        Integer level = model ? (listed.count(name) ? listed.at(name) : 0) : (conditional ? 0 : number);
        const bool doctrine = !level && fields.count("change") && !std::get<bool>(fields.at("change").data);
        if (doctrine && levels.get(name)) level = std::get<Integer>(levels.at(name).data);
        if (doctrine && alternate && level != (alternate->get(name) ? std::get<Integer>(alternate->at(name).data) : 0))
            ++result.doctrineContrasts;
        if (installed)
            result.Expect(installed->get(name), Value(EntryLevel(*technology, levels, name, level)),
                doctrine ? "model.doctrine" : "model.level", subject + " " + name);
        for (const auto& entry : std::get<List>(effect->second.data))
            if (const auto* bonus = std::get<Object>(entry.data).get("default_organisation"))
                organisation += Number(*bonus) * static_cast<double>(level);
    }
    if (!applicable) ++result.emptyTypes;
    if (installed && installed->size() != applicable)
        for (const auto& entry : *installed)
        {
            const auto* technology = catalog.Find(kernel::StableStaticDefinitionTypeId("dillen.technology.definition"),
                "dillen.technology." + entry.first);
            if (technology && technology->fields.count(key)) continue;
            result.Verify(false, entry.second == Value(Integer{0}) ? "model.foreign_zero" : "model.foreign_nonzero",
                subject + " " + entry.first + "=" + Scenario::Describe(&entry.second));
            break;
        }
    const auto initial = values.get("organisation") ? Number(values.at("organisation")) : 100.0;
    result.Expect(state.FindField(unit, military, "organisation_source"), Value("history.model_capped"), "organisation.source", subject);
    result.Expect(state.FindField(unit, military, "organisation"), Value(std::min(initial, organisation)), "organisation", subject);
}

struct Construction
{
    const char* tag;
    Integer line;
    const char* key;
    const char* name;
    Integer model;
    Integer daysLeft;
    const char* sample;
    Integer level;
};

inline constexpr Construction constructions1936[]{
    {"CHI", 782, "light_cruiser", "平海", 0, 170, "lightcruiser_maingun", 0},
    {"ENG", 738, "destroyer", "第33驱逐支队", 1, 61, "destroyer_engine", 1},
    {"ENG", 748, "destroyer", "第34驱逐支队", 1, 91, "hedgehog_bomb", 0},
    {"ENG", 758, "submarine", "第10潜艇分队", 2, 61, "submarine_engine", 2},
    {"FRA", 594, "battlecruiser", "敦刻尔克号", 3, 451, "battlecruiser_engine", 3},
    {"JAP", 1160, "destroyer", "第二四驱逐队", 1, 91, "destroyer_armour", 2},
    {"JAP", 1170, "heavy_cruiser", "熊野", 1, 280, "cruiser_crew_training", 0},
    {"JAP", 1180, "heavy_cruiser", "利根", 1, 280, "heavycruiser_engine", 1},
    {"JAP", 1190, "heavy_cruiser", "筑摩", 1, 280, "heavycruiser_armour", 1},
    {"JAP", 1200, "escort_carrier", "瑞凤号", 0, 350, "carrier_engine", 0},
    {"JAP", 1210, "cag", "瑞凤号第一飞行战队", 1, 150, "fighter_pilot_training", 0},
    {"JAP", 1220, "shipborne_attack", "瑞凤号第二飞行战队", 1, 180, "air_launched_torpedo", 1},
    {"JAP", 1230, "seaplane_carrier", "千嵗号", 0, 250, "carrier_armour", 0},
    {"JAP", 1240, "seaplane", "千嵗号第一飞行战队", 1, 140, "fighter_pilot_training", 1}
};

inline Integer Milli(const Value& value)
{
    return std::llround(Number(value) * 1000.0);
}

inline Integer PracticalDiscount(Integer ability)
{
    Integer counted = std::max<Integer>(0, ability) - 5000;
    if (counted < 0) return counted * 100 / 1000;
    if (counted > 1000)
    {
        Integer guess = counted / 2;
        Integer error;
        do
        {
            error = guess * guess / 1000 - counted;
            guess -= error * 1000 / (2 * guess);
        }
        while (error > counted || error < -counted);
        counted = guess;
    }
    return counted * 50 / 1000;
}

struct QueueAudit
{
    Results& result;
    const Scenario& state;
    const Countries& countries;
    const kernel::StaticDefinitionRegistry& catalog;
    const std::vector<const Definition*>& technologies;
    Integer priced{}, slots{}, listed{};

    static double CentProjection(Integer milli)
    {
        const Integer remainder = milli % 10;
        const Integer adjustment = remainder >= 5 ? 1 : (remainder <= -5 ? -1 : 0);
        return static_cast<double>(milli / 10 + adjustment) / 100.0;
    }

    Integer Modifier(Entity country, const std::string& field) const
    {
        const auto& triggers = state.Field<Object>(country, "dillen.country.political_values", "triggered_fields");
        const auto& trigger = Origin(triggers, field.c_str());
        Require(trigger.at("complete") == Value(true), "incomplete " + field);
        Integer total = Milli(trigger.at("total"));
        for (const std::string group : {"law_sources", "minister_sources", "event_sources", "difficulty_sources"})
        {
            const auto& sources = state.Field<Object>(country, "dillen.country.modifier_inputs", group.c_str());
            for (const auto& source : sources)
            {
                if (group == "difficulty_sources" && source.first != "modifier") continue;
                const auto* definition = catalog.Resolve(std::get<Reference>(source.second.data));
                Require(definition, "unresolved " + group + "." + source.first);
                const auto bonus = definition->fields.find(field);
                if (bonus != definition->fields.end()) total += Milli(bonus->second);
            }
        }
        return total;
    }

    Integer TechnologyEfficiency(Entity country) const
    {
        Integer total = 0;
        const auto& levels = state.Field<Object>(country, projects, "levels");
        for (const auto* technology : technologies)
        {
            const auto bonus = technology->fields.find("ic_efficiency");
            if (bonus == technology->fields.end()) continue;
            const auto& key = std::get<std::string>(technology->fields.at("source_key").data);
            if (const auto* level = levels.get(key)) total += Milli(bonus->second) * std::get<Integer>(level->data);
        }
        return total;
    }

    Integer Ability(Entity country, const std::string& category) const
    {
        const auto own = [&](Entity owner) {
            const auto* value = state.Field<Object>(owner, projects, "knowledge").get(category);
            return value ? Milli(*value) : Integer{0};
        };
        const auto& sharing = state.Field<Object>(country, "dillen.country.political_leadership", "sharing");
        if (!sharing.get("providers")) return own(country);
        const auto& providers = Origin(sharing, "providers");
        if (!providers.get(category)) return own(country);
        const auto& sender = Origin(providers, category.c_str()).at("sender");
        return std::max(own(country), own(Entity{std::get<Reference>(sender.data).value}));
    }

    Integer Model(const Construction& order, const Object& components, const std::string& label)
    {
        const auto* model = catalog.Find(kernel::StableStaticDefinitionTypeId("dillen.technology.unit_model"),
            "dillen.technology.model." + Lower(order.tag) + "." + order.key + "." + std::to_string(order.model));
        std::map<std::string, Integer> specified;
        if (model)
            for (const auto& entry : std::get<List>(model->fields.at("components").data))
            {
                const auto& row = std::get<Object>(entry.data);
                specified[std::get<std::string>(row.at("technology").data)] = std::get<Integer>(row.at("level").data);
            }
        std::vector<std::string> keys;
        std::vector<Integer> levels;
        for (const auto* technology : technologies)
        {
            const auto& fields = technology->fields;
            if (!fields.count(order.key)) continue;
            const auto& key = std::get<std::string>(fields.at("source_key").data);
            keys.push_back(key);
            if (model)
            {
                if (specified.count(key)) levels.push_back(specified.at(key));
                continue;
            }
            const auto& allow = std::get<List>(fields.at("allow").data);
            const bool conditional = std::get<Integer>(fields.at("additional_offset").data) == 0
                && std::any_of(allow.begin(), allow.end(), [](const Value& block) { return !std::get<Object>(block.data).empty(); });
            levels.push_back(conditional ? 0 : order.model);
        }
        const auto stage = std::string("queue.model.") + order.tag;
        result.Verify(components.size() == keys.size(), stage, label + " expected slots=" + std::to_string(keys.size())
            + " actual=" + std::to_string(components.size()));
        result.Expect(components.get(order.sample), Value(order.level), stage, label + " " + order.sample);
        listed += static_cast<Integer>(levels.size());
        slots += static_cast<Integer>(keys.size());
        levels.resize(keys.size(), 0);
        Integer total = 0;
        for (std::size_t index = 0; index < keys.size(); ++index)
        {
            result.Expect(components.get(keys[index]), Value(levels[index]), stage, label + " slot="
                + std::to_string(index) + " " + keys[index]);
            total += levels[index];
        }
        return total;
    }

    void Price(Entity country, const Construction& order, const Object& line, const Definition& type,
        Integer levels, Integer technologyEfficiency, const std::string& label)
    {
        const auto& inputs = state.Field<Object>(country, "dillen.country.production", "unit_inputs");
        Require(inputs.get(order.key), label + " missing unit_inputs");
        const auto& input = Origin(inputs, order.key);
        const auto& branch = std::get<std::string>(type.fields.at("type").data);
        const auto& category = std::get<std::string>(type.fields.at("on_completion").data);
        const auto stage = std::string("queue.price.") + order.tag;
        const auto speedKey = branch + "_build_speed";
        result.Expect(input.get("speed_modifier_key"), Value(speedKey), stage, label + " build speed");
        result.Expect(line.get("practice_category"), Value(category), stage, label + " practical");
        const Integer ability = Ability(country, category);
        const Integer industrial = Modifier(country, "industrial_efficiency");
        const Integer efficiency = industrial + technologyEfficiency;
        result.Expect(line.get("practice_value"), Value(static_cast<double>(std::max<Integer>(0, ability)) / 1000.0),
            stage, label + " " + category);
        const Integer discount = std::min<Integer>(990, PracticalDiscount(ability) + efficiency);
        const Integer factor = 1000 + levels * 10 - discount;
        const Integer speed = 1000 + Modifier(country, speedKey);
        const Integer recruitment = Modifier(country, "unit_recruitment_time");
        const Integer scaled = std::max<Integer>(50, speed * (factor + recruitment) / 1000);
        const Integer days = scaled * Milli(type.fields.at("build_time")) / 1000000;
        const Integer cost = factor * Milli(type.fields.at("build_cost_ic")) / 1000;
        const Integer progress = std::max<Integer>(0, days - order.daysLeft);
        const auto detail = label + " levels=" + std::to_string(levels) + " ability_milli=" + std::to_string(ability)
            + " industrial_milli=" + std::to_string(industrial) + " technology_milli=" + std::to_string(technologyEfficiency)
            + " efficiency_milli=" + std::to_string(efficiency) + " discount_milli=" + std::to_string(discount)
            + " speed_milli=" + std::to_string(speed) + " recruitment_milli=" + std::to_string(recruitment)
            + " input_speed=" + Scenario::Describe(input.get("speed_modifier"))
            + " input_recruitment=" + Scenario::Describe(input.get("recruitment_time"))
            + " cost_milli=" + std::to_string(cost);
        Require(cost > 0 && days > 0, detail + " invalid opening quote");
        bool valid = true;
        const auto verify = [&](const char* key, const Value& expected) {
            const auto* actual = line.get(key);
            if (actual && *actual == expected) return;
            valid = false;
            result.Verify(false, stage + "." + key + "." + order.key, detail + " remaining=" + std::to_string(order.daysLeft)
                + " expected=" + Scenario::Describe(&expected) + " actual=" + Scenario::Describe(actual));
        };
        verify("practice_modifier_milli", Value(efficiency));
        verify("practice_modifier", Value(CentProjection(efficiency)));
        verify("recruitment_time_milli", Value(recruitment));
        verify("cost_milli", Value(cost));
        verify("cost", Value(CentProjection(cost)));
        verify("duration", Value(static_cast<double>(days)));
        verify("progress", Value(static_cast<double>(progress)));
        if (valid) ++priced;
    }

    void Manifest(const Scenario& current, const std::string& tag, const std::string& stage) const
    {
        const auto country = countries.at(tag);
        const auto& history = current.Field<Object>(country, "dillen.source.initialization", "history");
        const auto& selection = Origin(Origin(history, "fields"), "oob");
        result.Expect(selection.get("assembly_status"), Value("complete_source"), stage, tag + " assembly");
        const auto& identity = std::get<std::string>(selection.at("identity").data);
        result.Verify(Lower(identity) == Lower("units/" + tag + "_1936.txt"), stage, tag + " OOB source=" + identity);
        const auto& root = selection.at("root");
        const Entity manifest{std::get<Reference>(root.data).value};
        result.Expect(current.FindField(manifest, node, "kind"), Value("manifest"), stage, tag + " OOB root");
        const auto& values = current.Field<Object>(manifest, node, "values");
        result.Expect(values.get("construction_lines"), Value(List{}), stage, tag + " unconsumed orders");
        const auto& fields = Origin(current.Field<Object>(manifest, "dillen.source.initialization", "history"), "fields");
        Integer ordinal = 0;
        for (const auto& order : constructions1936)
        {
            if (tag != order.tag) continue;
            const auto key = "military_construction:" + std::to_string(++ordinal);
            Require(fields.get(key), tag + " missing provenance " + key);
            const auto& origin = Origin(fields, key.c_str());
            result.Expect(origin.get("status"), Value("applied"), stage, tag + " " + key);
            result.Expect(origin.get("line"), Value(order.line), stage, tag + " " + key);
        }
        result.Verify(!fields.get("military_construction:" + std::to_string(ordinal + 1)), stage, tag + " extra order");
        if (tag != "CHI") return;
        const auto& access = Origin(values, "access_by_tag");
        result.Expect(values.get("access_applied"), Value(true), stage, tag + " OOB access processed");
        const auto& records = Origin(history, "military_access");
        const auto grants = current.Related(country, "dillen.diplomacy.military_access");
        for (const char* grantor : {"CJC", "CHN"})
        {
            const auto target = countries.at(grantor);
            const auto label = tag + " -> " + grantor;
            result.Expect(access.get(grantor), Value(true), stage, label + " manifest access");
            const auto& record = Origin(records, grantor);
            result.Expect(record.get("source"), root, stage, label + " access source");
            result.Expect(record.get("holder"), Value(current.Reference(country)), stage, label + " access holder");
            result.Expect(record.get("grantor"), Value(current.Reference(target)), stage, label + " grantor");
            result.Expect(record.get("value"), Value(true), stage, label + " access value");
            result.Verify(std::count(grants.begin(), grants.end(), target) == 1, stage, label + " access relation");
        }
    }

    void Country(const Opening& expected)
    {
        const std::string tag = expected.tag;
        const auto country = countries.at(tag);
        const auto stage = "queue." + tag;
        std::vector<const Construction*> orders;
        for (const auto& order : constructions1936)
            if (tag == order.tag) orders.push_back(&order);
        Require(static_cast<Integer>(orders.size()) == expected.orders, tag + " fixture count");
        Integer technologyEfficiency = 0;
        Integer previous = 0;
        std::size_t count = 0;
        for (const auto& entry : state.Field<List>(country, projects, "production"))
        {
            const auto& line = std::get<Object>(entry.data);
            if (!line.get("kind") || line.at("kind") != Value("military")) continue;
            ++result.orders;
            Require(count < orders.size(), tag + " excess military order=" + std::to_string(count + 1));
            const auto& order = *orders[count++];
            const auto label = tag + "_1936.txt:" + std::to_string(order.line) + " order=" + std::to_string(count)
                + " " + order.name;
            const auto id = std::get<Integer>(line.at("id").data);
            result.Verify(id > previous, stage, label + " id=" + std::to_string(id) + " previous=" + std::to_string(previous));
            previous = id;
            result.Expect(line.get("oob_country"), Value(tag), stage, label + " OOB owner");
            result.Expect(line.get("state"), Value("queued"), stage, label + " state");
            result.Expect(line.get("key"), Value(order.key), stage, label + " key");
            result.Expect(line.get("name"), Value(order.name), stage, label + " name");
            result.Expect(line.get("remaining"), Value(Integer{1}), stage, label + " remaining");
            result.Expect(line.get("reserve"), Value(false), stage, label + " reserve");
            result.Expect(line.get("experience_accumulated_raw"), Value(Integer{0}), stage, label + " accumulated experience");
            result.Expect(line.get("experience_progress_raw"), Value(Integer{0}), stage, label + " experience progress");
            const auto& parts = std::get<List>(line.at("parts").data);
            Require(parts.size() == 1, label + " expected one historical part");
            const auto& part = std::get<Object>(parts.front().data);
            result.Expect(part.get("name"), Value(order.name), stage, label + " part name");
            result.Expect(part.get("key"), Value(order.key), stage, label + " part key");
            result.Expect(part.get("historical_model"), Value(order.model), stage, label + " model");
            result.Expect(part.get("experience"), Value(0.0), stage, label + " initial part experience");
            const auto* type = catalog.Find(kernel::StableStaticDefinitionTypeId("dillen.unit.definition"),
                std::string("dillen.unit.") + order.key);
            Require(type, label + " missing unit definition");
            result.Expect(part.get("definition"), Value(kernel::MakeStaticDefinitionReference(type->type, type->id)),
                stage, label + " part definition");
            const auto levels = Model(order, Origin(part, "component_levels"), label);
            if (count == 1) technologyEfficiency = TechnologyEfficiency(country);
            Price(country, order, line, *type, levels, technologyEfficiency, label);
        }
        result.Verify(count == orders.size(), stage, "root military_construction expected=" + std::to_string(expected.orders)
            + " actual=" + std::to_string(count));
        if (!orders.empty())
            result.Verify(state.Field<Integer>(country, projects, "next_id") > previous, stage, tag + " next_id not advanced");
    }
};

inline void CheckCountry(Results& result, const Scenario& state, const kernel::StaticDefinitionRegistry& catalog,
    const std::vector<const Definition*>& technologies, Entity country, const Opening& expected)
{
    const std::string tag = expected.tag;
    const auto& countryHistory = state.Field<Object>(country, "dillen.source.initialization", "history");
    const auto& selection = Origin(std::get<Object>(countryHistory.at("fields").data), "oob");
    result.Expect(selection.get("assembly_status"), Value(expected.leaves ? "complete_source" : "missing_source"),
        "selector." + tag, tag + " OOB");
    const auto& levels = state.Field<Object>(country, projects, "levels");
    const auto& sources = state.Field<Object>(country, "dillen.country.modifier_inputs", "law_sources");
    const auto& modifiers = state.Field<Object>(country, "dillen.country.modifier_inputs", "contributions");
    const auto& politics = state.Field<Object>(country, "dillen.country.political_values", "values");
    const bool mobilized = politics.get("mobilized") && politics.at("mobilized") == Value(true);
    const bool atWar = !state.Related(country, "dillen.war.attacker", true).empty()
        || !state.Related(country, "dillen.war.defender", true).empty();
    const auto& missing = state.Field<Object>(country, "dillen.country.modifier_inputs", "missing");
    const auto* vacant = politics.get("unassigned_start_laws");
    const auto* vacancies = vacant ? std::get_if<Object>(&vacant->data) : nullptr;
    const auto input = [&](const char* group, const char* key) -> const Value* {
        if (missing.get(group)) return nullptr;
        if (sources.get(group)) return modifiers.get(key);
        if (!vacancies || !vacancies->get(group) || vacancies->at(group) != Value(true)) return nullptr;
        const auto* amount = modifiers.get(key);
        result.Verify(amount && Number(*amount) == 0.0, "law.vacancy", tag + " " + group);
        return amount;
    };
    const auto* penalty = input("conscription_law", "reserves_penalty_size");
    const auto* training = input("training_laws", "unit_start_experience");
    const auto before = result;
    double givenSum = 0.0;
    for (const auto unit : state.Related(country, "dillen.country.force_node"))
    {
        const auto& kind = state.Field<std::string>(unit, node, "kind");
        if (kind != "regiment" && kind != "ship" && kind != "wing") continue;
        const auto& values = state.Field<Object>(unit, node, "values");
        std::string label = tag + " unit=" + std::to_string(unit.value);
        try
        {
            const auto* type = catalog.Resolve(std::get<Reference>(values.at("type").data));
            Require(type && type->type == kernel::StableStaticDefinitionTypeId("dillen.unit.definition"), "unit definition");
            if (values.get("origin") && values.at("origin") == Value("startup_theatre"))
            {
                ++result.headquarters;
                Require(type->fields.at("source_key") == Value("hq_brigade") && !values.get("historical_model"),
                    "generated HQ incorrectly treated as historical");
                result.Expect(values.get("technology_component_status"), Value("startup_theatre"), "hq.source", label);
                const auto& installed = std::get<Object>(values.at("technology_components").data);
                result.Verify(installed.size() == 8 && std::all_of(installed.begin(), installed.end(),
                    [&](const auto& entry) {
                        const auto* technology = catalog.Find(kernel::StableStaticDefinitionTypeId("dillen.technology.definition"),
                            "dillen.technology." + entry.first);
                        return technology && technology->fields.count("hq_brigade")
                            && entry.second == Value(EntryLevel(*technology, levels, entry.first, 0));
                    }), "hq.levels", label);
                Require(training, "generated HQ missing opening training input");
                const Integer raw = std::llround(Number(*training) * 1000.0) / 5;
                result.Expect(values.get("experience"), Value(static_cast<double>(std::min<Integer>(100000, raw)) / 1000.0),
                    "hq.experience", label + " generated HQ");
                continue;
            }
            const auto& history = state.Field<Object>(unit, "dillen.source.initialization", "history");
            const auto& fields = std::get<Object>(history.at("fields").data);
            const auto& origin = Origin(fields, "type");
            label += " " + Scenario::Describe(history.get("path")) + ":" + Scenario::Describe(origin.get("line"));
            Require(history.get("as_of") && !values.get("historical_model_lender"), "unexpected 1936 model source");
            Require(origin.at("status") == Value("applied") && Origin(fields, "historical_model").at("status") == Value("applied"),
                "expected declared type and historical_model");
            Require(std::get<Integer>(values.at("historical_model").data) <= 3, "unexpected 1936 model");
            ++result.leaves;
            const auto parents = state.Related(unit, "dillen.force.parent");
            Require(parents.size() == 1, "OOB parent");
            const auto& parent = state.Field<Object>(parents.front(), node, "values");
            const bool reserve = kind == "regiment" && parent.get("is_reserve") && parent.at("is_reserve") == Value(true);
            if (reserve) ++result.inherited;
            result.Expect(values.get("is_reserve"), Value(reserve), "reserve", label + " parent=" + std::to_string(parents.front().value));
            const auto& experience = Origin(fields, "experience").at("status");
            const auto* actual = values.get("experience");
            if (experience == Value("applied"))
            {
                ++result.given;
                result.Verify(actual && std::get_if<double>(&actual->data), "experience.given", label + " missing explicit experience");
                if (actual) givenSum += Number(*actual);
                const auto sample = [&](const char* name, double amount) {
                    if (!values.get("name") || values.at("name") != Value(name)) return;
                    ++result.samples;
                    result.Expect(actual, Value(amount), "experience.named", label + " " + name);
                };
                if (tag == "CHC") sample("中共中央", 90.0);
                if (tag == "CHI") sample("第1大队", 25.0);
                if (tag == "GER") sample("国防军第1步兵团", 45.0);
                if (tag == "JAP") sample("飞行第4联队", 55.0);
            }
            else
            {
                Require(experience == Value("missing"), "unexpected experience provenance");
                if (!training || (reserve && !penalty))
                    result.Verify(false, "experience.input", label + " omitted; training=" + Scenario::Describe(training)
                        + " penalty=" + Scenario::Describe(penalty));
                else
                {
                    Integer raw = std::llround(Number(*training) * 1000.0);
                    if (reserve) raw = raw * (1000 + std::llround(Number(*penalty) * 1000.0)) / 1000;
                    result.Expect(actual, Value(static_cast<double>(std::min<Integer>(100000, raw)) / 1000.0),
                        reserve ? "experience.reserve" : "experience.regular", label + " omitted in OOB");
                }
            }
            CheckEquipment(result, state, catalog, technologies, tag, levels, unit, *type, values, label);
            auto maximum = std::llround(Number(type->fields.at("max_strength")) * 1000.0);
            if (reserve && !atWar && !mobilized)
            {
                Require(penalty, "unmobilized reserve missing opening conscription input");
                maximum = maximum * (1000 + std::llround(Number(*penalty) * 1000.0)) / 1000;
            }
            const auto initial = values.get("strength") ? Number(values.at("strength")) : 100.0;
            const Value strength(std::min(initial, static_cast<double>(maximum) / 1000.0));
            result.Expect(state.FindField(unit, military, "strength"), strength, reserve ? "strength.reserve" : "strength.regular", label);
            result.Expect(state.FindField(unit, military, "highest_strength"), strength, "strength.highest", label);
        }
        catch (const std::exception& error)
        {
            result.Verify(false, "fields." + tag, label + " " + error.what());
        }
    }
    const auto total = [&](const char* name, Integer actual, Integer wanted) {
        result.Verify(actual == wanted, "source." + tag, std::string(name) + " expected=" + std::to_string(wanted)
            + " actual=" + std::to_string(actual));
    };
    total("leaves", result.leaves - before.leaves, expected.leaves);
    total("explicit_experience", result.given - before.given, expected.given);
    total("explicit_experience_milli", std::llround(givenSum * 1000.0), expected.experienceSum * 1000);
    total("parent_reserve", result.inherited - before.inherited, expected.reserves);
    total("explicit_models", result.explicitModels - before.explicitModels, expected.explicitModels);
}

inline bool CheckOpening1936(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy)
{
    const Scenario state{session.Runtime(), policy, commandPolicy};
    Results result;
    try
    {
        RequireOpening(state, Entity{worldId}, (1936 - 1) * 365);
        const auto& catalog = session.StaticDefinitions();
        const auto technologies = Technologies(result, catalog);
        for (const auto& expected : opening1936)
        {
            try
            {
                CheckCountry(result, state, catalog, technologies, countries.at(expected.tag), expected);
            }
            catch (const std::exception& error)
            {
                result.Verify(false, std::string("country.") + expected.tag, error.what());
            }
        }
        result.Verify(result.emptyTypes == 42, "model.no_applicable", "expected=42 actual=" + std::to_string(result.emptyTypes));
        result.Verify(result.samples == 4, "experience.samples", "expected=4 actual=" + std::to_string(result.samples));
    }
    catch (const std::exception& error)
    {
        result.Verify(false, "opening", error.what());
    }
    std::cout << "ASSEMBLY_MODEL leaves=" << result.leaves << " explicit_models=" << result.explicitModels
        << " no_applicable_tech=" << result.emptyTypes << " given_xp=" << result.given
        << " omitted_xp=" << result.leaves - result.given << " parent_reserve=" << result.inherited
        << " generated_hq=" << result.headquarters;
    for (const auto& failure : result.failures) std::cout << " failed." << failure.first << "=" << failure.second;
    std::cout << std::endl;
    return result.failures.empty();
}

inline bool CheckOrders(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy)
{
    const Scenario state{session.Runtime(), policy, commandPolicy};
    Results result;
    std::vector<const Definition*> technologies;
    QueueAudit audit{result, state, countries, session.StaticDefinitions(), technologies};
    Integer restoredOrders = 0;
    try
    {
        RequireOpening(state, Entity{worldId}, (1936 - 1) * 365);
        technologies = Technologies(result, audit.catalog);
        std::sort(technologies.begin(), technologies.end(), [](const Definition* left, const Definition* right) {
            return std::get<Integer>(left->fields.at("source_order").data) < std::get<Integer>(right->fields.at("source_order").data);
        });
        Integer ordinal = 0;
        for (const auto* technology : technologies)
            Require(std::get<Integer>(technology->fields.at("source_order").data) == ordinal++, "technology source order");
        for (const auto& expected : opening1936)
        {
            try
            {
                audit.Country(expected);
            }
            catch (const std::exception& error)
            {
                result.Verify(false, std::string("queue.") + expected.tag, error.what());
            }
        }
        result.Verify(result.orders == 14 && audit.priced == 14, "queue.priced", "expected 14 queued and priced orders");
        result.Verify(audit.listed == 173 && audit.slots == 187, "queue.slots", "expected 173 levels in 187 slots");
        const auto manifests = [&](const Scenario& current, const std::string& phase) {
            for (const auto& expected : opening1936)
                if (expected.orders)
                {
                    const auto stage = phase + ".manifest." + expected.tag;
                    try
                    {
                        audit.Manifest(current, expected.tag, stage);
                    }
                    catch (const std::exception& error)
                    {
                        result.Verify(false, stage, error.what());
                    }
                }
        };
        manifests(state, "queue");
        const persistence::RuntimePersistenceService storage;
        std::vector<std::uint8_t> bytes;
        const auto saved = storage.Save(state.engine, bytes);
        Require(saved && !bytes.empty(), "queue save: " + saved.message);
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, state.engine.Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const auto loaded = storage.Load(sandbox, bytes);
        Require(static_cast<bool>(loaded), "queue load: " + loaded.message);
        const Scenario restored{sandbox, policy, commandPolicy};
        RequireOpening(restored, Entity{worldId}, (1936 - 1) * 365);
        for (const auto& [tag, country] : countries)
        {
            const auto& queue = restored.Field<List>(country, projects, "production");
            result.Verify(queue == state.Field<List>(country, projects, "production"), "queue.reload", tag + " production changed");
            result.Verify(restored.Field<Integer>(country, projects, "next_id") == state.Field<Integer>(country, projects, "next_id"),
                "queue.reload", tag + " next_id changed");
            for (const auto& entry : queue)
            {
                const auto* kind = std::get<Object>(entry.data).get("kind");
                if (kind && *kind == Value("military")) ++restoredOrders;
            }
        }
        result.Verify(restoredOrders == 14, "queue.reload", "expected 14 military orders across all countries");
        manifests(restored, "queue.reload");
    }
    catch (const std::exception& error)
    {
        result.Verify(false, "orders", error.what());
    }
    std::cout << "ASSEMBLY_MODEL_ORDERS historical_orders=" << result.orders << " priced=" << audit.priced
        << " listed=" << audit.listed << " slots=" << audit.slots << " reloaded=" << restoredOrders;
    for (const auto& failure : result.failures) std::cout << " failed." << failure.first << "=" << failure.second;
    std::cout << std::endl;
    return result.failures.empty();
}

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy)
{
    const bool forces = CheckOpening1936(session, countries, worldId, policy, commandPolicy);
    const bool orders = CheckOrders(session, countries, worldId, policy, commandPolicy);
    return forces && orders;
}

inline bool CheckExpedition1941(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy)
{
    const Scenario state{session.Runtime(), policy, commandPolicy};
    Results result;
    std::set<std::uint64_t> formations;
    Integer direct{}, ancestorOnly{}, omitted{};
    const std::map<std::string, Integer> expectedPairs{
        {"CHI/CSD", 11}, {"CHI/CDB", 15}, {"CHI/CQM", 3}, {"CHI/CGX", 77}, {"CHI/CJC", 40}, {"CHI/CYN", 27},
        {"CQM/CHI", 1}, {"GER/SLO", 11}, {"GER/ROM", 42}, {"GER/ITA", 9}, {"GER/HUN", 28}, {"GER/FIN", 15}, {"ITA/GER", 14}
    };
    std::map<std::string, Integer> pairs;
    try
    {
        RequireOpening(state, Entity{worldId}, (1941 - 1) * 365 + 334 + 6);
        const auto& catalog = session.StaticDefinitions();
        const auto technologies = Technologies(result, catalog);
        const auto unitType = kernel::StableStaticDefinitionTypeId("dillen.unit.definition");
        if (!catalog.Find(unitType, "dillen.unit.ski_brigade")) ++omitted;
        if (!catalog.Find(unitType, "dillen.unit.paratrooper_brigade")) omitted += 2;
        for (const std::string receiver : {"CHI", "CQM", "GER", "ITA"})
        {
            const auto country = countries.at(receiver);
            const auto& local = state.Field<Object>(country, projects, "levels");
            for (const auto unit : state.Related(country, "dillen.country.force_node"))
            {
                const auto& kind = state.Field<std::string>(unit, node, "kind");
                if (kind != "regiment" && kind != "ship" && kind != "wing") continue;
                const auto& history = state.Field<Object>(unit, "dillen.source.initialization", "history");
                if (!history.get("as_of")) continue;
                const auto& values = state.Field<Object>(unit, node, "values");
                std::string label = receiver + " unit=" + std::to_string(unit.value);
                try
                {
                    const auto& fields = std::get<Object>(history.at("fields").data);
                    label += " " + Scenario::Describe(history.get("path")) + ":" + Scenario::Describe(Origin(fields, "type").get("line"));
                    const auto parents = state.Related(unit, "dillen.force.parent");
                    Require(parents.size() == 1, "OOB parent");
                    auto formation = parents.front();
                    std::set<std::uint64_t> seen;
                    const Value* marker = nullptr;
                    while (formation.value)
                    {
                        Require(seen.insert(formation.value).second, "OOB parent cycle");
                        marker = state.Field<Object>(formation, node, "values").get("expeditionary_owner");
                        if (marker) break;
                        const auto next = state.Related(formation, "dillen.force.parent");
                        Require(next.size() <= 1, "multiple OOB parents");
                        if (next.empty()) break;
                        formation = next.front();
                    }
                    const auto* stored = values.get("historical_model_lender");
                    if (!marker)
                    {
                        result.Verify(!stored, "expedition.unmarked", label);
                        continue;
                    }
                    const bool immediate = formation == parents.front();
                    const auto& tag = std::get<std::string>(marker->data);
                    const auto lender = countries.find(tag);
                    const bool useLender = immediate && lender != countries.end();
                    label += std::string(immediate ? " direct=" : " ancestor=") + tag;
                    if (immediate)
                    {
                        ++direct;
                        ++pairs[receiver + "/" + tag];
                        formations.insert(formation.value);
                    }
                    else ++ancestorOnly;
                    if (useLender)
                        result.Verify(stored && *stored == Value(state.Reference(lender->second)), "expedition.lender", label);
                    else
                        result.Verify(!stored, "expedition.receiver", label);
                    const auto& foreign = lender != countries.end() ? state.Field<Object>(lender->second, projects, "levels") : local;
                    const auto* type = catalog.Resolve(std::get<Reference>(values.at("type").data));
                    Require(type && type->type == unitType, "unit definition");
                    CheckEquipment(result, state, catalog, technologies, useLender ? tag : receiver, useLender ? foreign : local,
                        unit, *type, values, label, useLender ? &local : &foreign);
                }
                catch (const std::exception& error)
                {
                    result.Verify(false, "expedition.fields." + receiver, label + " " + error.what());
                }
            }
        }
        for (const auto& pair : expectedPairs)
            result.Verify(pairs[pair.first] == pair.second, "expedition.pairs", pair.first + " expected="
                + std::to_string(pair.second) + " actual=" + std::to_string(pairs[pair.first]));
        result.Verify(formations.size() == 115 && direct == 293, "expedition.direct", "expected 115 formations and 293 leaves");
        result.Verify(ancestorOnly + omitted == 177, "expedition.ancestor", "expected 177 source leaves including undefined types");
    }
    catch (const std::exception& error)
    {
        result.Verify(false, "expedition.opening", error.what());
    }
    std::cout << "ASSEMBLY_MODEL_EXPEDITION_1941 formations=" << formations.size() << " direct=" << direct
        << " ancestor_only=" << ancestorOnly << " undefined_types=" << omitted << " differing_doctrines=" << result.doctrineContrasts;
    for (const auto& failure : result.failures) std::cout << " failed." << failure.first << "=" << failure.second;
    std::cout << std::endl;
    return result.failures.empty();
}

}
