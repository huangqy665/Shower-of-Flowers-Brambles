#pragma once

#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <vector>

#include "research_readings.hpp"

namespace dillen::apps::research {

struct Figure
{
    const char* key;
    const char* label;
    int places;
    const char* unit = "";
    double multiplier = 1;
    bool lessIsBetter = false;
    bool unsignedGain = false;
};

inline constexpr Figure unitFigures[] = {
    {"max_strength","MAX_STRENGTH",0},{"officers","NEEDED_OFFICERS",0},{"default_organisation","DEFAULT_ORG",1},
    {"default_morale","DEFAULT_MORALE",1,"%",100},{"build_cost_ic","BUILD_COST_IC",2,"IC",1,true},
    {"build_cost_manpower","BUILD_COST_MP",2,"",1,true},{"build_time","BUILD_TIME",0,"DAYS",1,true},
    {"maximum_speed","MAXIMUM_SPEED",2,"KPH"},{"transport_weight","TRANSPORT_WEIGHT",2,"",1,true},
    {"supply_consumption","SUPPLY_CONSUMPTION",2,"",1,true},{"fuel_consumption","FUEL_CONSUMPTION",2,"",1,true},
    {"defensiveness","DEFENSIVENESS",2},{"toughness","TOUGHNESS",2},{"softness","SOFTNESS",2,"",1,true},
    {"armor_value","ARMOR_VALUE",2},{"air_defence","AIR_DEFENCE",2},{"suppression","SUPPRESSION",2},
    {"soft_attack","SOFT_ATTACK",2},{"hard_attack","HARD_ATTACK",2},{"ap_attack","AP_ATTACK",2},
    {"air_attack","AIR_ATTACK",2},{"combat_width","COMBAT_WIDTH",2,"",1,true},
    {"transport_capability","TRANSPORT_CAPABILITY",2},{"amphibious_invasion_speed","AMPH_INVASION_SPEED_BONUS",2},
    {"amphibious_invasion_defence","AMPH_INVASION_DEFENCE_BONUS",2},{"range","RANGE",0,"KM"},
    {"distance","DISTANCE",1,"KM"},{"surface_detection","SURFACE_DETECTION",2},{"air_detection","AIR_DETECTION",2},
    {"sub_detection","SUB_DETECTION",2},{"visibility","VISIBILITY",2,"",1,true},{"sea_defence","SEA_DEFENCE",2},
    {"convoy_attack","CONVOY_ATTACK",2},{"sea_attack","SEA_ATTACK",2},{"sub_attack","SUB_ATTACK",2},
    {"shore_bombardment","SHORE_BOMBARDMENT",2},{"surface_defence","SURFACE_DEFENCE",2},
    {"strategic_attack","STRATEGIC_ATTACK",2},{"radio_strength","RADIO_STRENGTH",2,"",1,true},
    {"hull","HULL",2},{"positioning","POSITIONING",2},{"carrier_size","CARRIER_CAPACITY",2}
};
inline constexpr Figure countryFigures[] = {
    {"ground_defence_effiency","GDE_FROM_TECH",2,"%",100,false,true},{"dig_in_cap","DIGIN_FROM_TECH",0,"",1,false,true},
    {"attack_delay","ATTACK_DELAY_FROM_TECH",0,"AD_HOURS",1,false,true},{"division_size","DIVISION_SIZE_FROM_TECH",0},
    {"supply_transfer_cost","SUPPLY_TRANSFER_COST_TECH",2,"",1,true},{"supply_throughput","SUPPLY_THROUGHPUT_TECH",2,"%",100},
    {"refinery_efficiency","REFINERY_EFFICIENCY_TECH",2,"%",100},{"radar_efficiency","RADAR_EFFICIENCY_TECH",2,"",100},
    {"radio_strength","RADIO_STRENGTH_TECH",0,"%"},{"decryption","DECRYPTION_TECH",1},{"encryption","ENCRYPTION_TECH",1},
    {"attack_movement_speed","ATTACK_MOVEMENT_SPEED_TECH",2,"%",100},{"reinforce_chance","REINFORCE_CHANCE_TECH",2,"%",100},
    {"unit_cooperation","UNIT_COOP_TECH",2,"%",100},{"naval_base_efficiency","NAVAL_BASE_EFF_TECH",2,"%",100},
    {"targeting_chance","TARGET_CHANCE_TECH",2,"%",100},{"targeting_choice","TARGET_CHOICE_TECH",2,"%",100},
    {"escort_efficiency","ESCORT_EFFICIENCY_TECH",2,"%",100},{"casualty_trickleback","CASUALTY_TRICKLEBACK_TECH",2,"%",100},
    {"maximum_attrition","MAX_ATTRITION_TECH",2,"%",100,true},{"manpower_gain","MANPOWER_GAIN_TECH",2,"%",100},
    {"ic_modifier","IC_MOD_TECH",2,"%",100},{"ic_efficiency","IC_EFFICIENCY_TECH",2,"%",100},
    {"energy_to_oil_conversion","ENERGY_TO_OIL_TECH",2,"%",100},{"ic_to_supplies","IC_TO_SUPPLIES_TECH",2,"%",100},
    {"provincial_aa_efficiency","PROV_AA_TECH",2,"%",100},{"combat_efficiency","COMBAT_EFF_TECH",2,"%",100},
    {"research_efficiency","RESEARC_EFF_TECH",2,"%",100},{"metal_production","METAL_PROD_TECH",2,"%",100},
    {"rares_production","RARES_PROD_TECH",2,"%",100},{"energy_production","ENERGY_PROD_TECH",2,"%",100},
    {"leadership_gain","LEADERSHIP_GAIN_TECH",2,"%",100},{"nuclear_production","NUKE_PROD_GAIN_TECH",2,"%",100},
    {"radar_impact","RADAR_IMPACT_TECH",2,"%",100},{"repair_rate","REPAIR_RATE_TECH",2,"%",100},
    {"bomber_targeting","BOMBER_TARGET_TECH",2,"%",100},{"fighter_targeting","FIGHTER_TARGET_TECH",2,"%",100},
    {"frontline_focus","FRONTLINE_FOCUS_TECH",2,"%",100},{"reserve_focus","RESERVE_FOCUS_TECH",2,"%",100},
    {"naval_air_target_chance","NAVAL_AIR_TARGET_CHANCE_TECH",2,"%",100}
};

template<class Local>
std::vector<std::string> Effects(const kernel::StaticDefinition& def, double levels, const std::string& tag,
    const std::map<std::string, const kernel::StaticDefinition*>& units, const std::set<std::string>& buildings, Local local)
{
    std::vector<std::string> rows;
    if (!std::isfinite(levels) || levels < 1 || levels != std::floor(levels)) return rows;
    const auto usable = [&](const std::string& key) {
        const auto unit = units.find(key);
        if (unit == units.end()) return false;
        const auto* restriction = Get(unit->second->fields, "usable_by");
        const auto* tags = As<Value::List>(restriction);
        return !restriction || (tags && (tags->empty() || std::any_of(tags->begin(), tags->end(), [&](const auto& item) {
            const auto* country = As<std::string>(&item);
            return country && *country == tag;
        })));
    };
    const auto figure = [&](const Value* value, const Figure& spec, const std::string& label, const char* separator) -> std::string {
        const auto number = Number(value);
        if (!number || !*number || label.empty()) return {};
        const auto amount = *number * levels * spec.multiplier;
        if (!std::isfinite(amount)) return {};
        const std::string unit = spec.unit;
        const auto suffix = unit == "%" || unit.empty() ? unit : local(unit);
        if (!unit.empty() && suffix.empty()) return {};
        std::ostringstream result;
        result << label << separator << (spec.unsignedGain || (amount > 0) != spec.lessIsBetter ? "§G" : "§R")
            << (amount > 0 && !spec.unsignedGain ? "+" : "") << std::fixed << std::setprecision(spec.places) << amount
            << (unit != "%" && !unit.empty() ? " " : "") << suffix << "§W";
        return result.str();
    };
    if (levels == 1)
        for (const bool unit : {true, false})
        {
            const auto* keys = As<Value::List>(Get(def.fields, unit ? "activate_unit" : "activate_building"));
            const auto label = local(unit ? "ENABLE_UNIT_TECH" : "ENABLE_BUILDING_TECH");
            if (!keys || label.empty()) continue;
            for (const auto& item : *keys)
                if (const auto* key = As<std::string>(&item); key && (unit ? usable(*key) : buildings.count(*key) != 0))
                    if (const auto name = local(*key); !name.empty()) rows.push_back(label + " §Y" + name + "§W");
        }
    for (const auto& [key, value] : def.fields)
    {
        const auto* blocks = As<Value::List>(&value);
        if (!blocks || !usable(key)) continue;
        const auto name = local(key + "_short");
        if (name.empty()) continue;
        std::string figures;
        const auto append = [&](const std::string& part) {
            if (!part.empty()) { if (!figures.empty()) figures += ", "; figures += part; }
        };
        for (const auto& block : *blocks)
        {
            for (const auto& stat : unitFigures)
                if (const auto* amount = Member(&block, stat.key)) append(figure(amount, stat, local(stat.label), " "));
            if (const auto* stats = As<Value::Object>(&block))
                for (const auto& [place, changes] : *stats)
                {
                    if (!As<Value::Object>(&changes)) continue;
                    const auto terrain = local(place == "night" ? "NIGHT_ADJUSTER" : place == "fort" ? "FORT_ADJUSTER"
                        : place == "river" ? "RIVER_ADJUSTER" : place == "amphibious" ? "AMPH_ADJUSTER" : place);
                    if (terrain.empty()) continue;
                    constexpr Figure adjusters[]{{"attack","UA_ATTACK",1,"%",100},{"defence","UA_DEFENCE",1,"%",100},
                        {"movement","UA_MOVEMENT",1,"%",100},{"attrition","UA_ATTRITION",1,"%",1,true}};
                    for (const auto& stat : adjusters)
                        if (auto part = figure(Member(&changes, stat.key), stat, local(stat.label), " "); !part.empty())
                            append(terrain + ": " + part);
                }
        }
        if (!figures.empty()) rows.push_back(name + ": " + figures);
    }
    for (const auto& spec : countryFigures)
        if (const auto* amount = Get(def.fields, spec.key))
            if (auto line = figure(amount, spec, local(spec.label), ": "); !line.empty()) rows.push_back(std::move(line));
    for (const auto& [key, label] : {std::pair{"allow_escorts","ALLOW_ESCORTS_TECH"}, {"listening_station","LISTENING_STATION_TECH"}})
        if (const auto* yes = As<bool>(Get(def.fields, key)); yes && *yes)
            if (const auto line = local(label); !line.empty()) rows.push_back(line);
    for (const auto& [key, value] : def.fields)
        if (key.compare(0, 6, "tactic_") == 0 || key == "armor_unit_type")
        {
            const Figure spec{"","",0,"%",key == "armor_unit_type" ? 100.0 : 1.0};
            if (auto line = figure(&value, spec, local(key), ": "); !line.empty()) rows.push_back(std::move(line));
        }
    constexpr std::pair<const char*, const char*> missions[]{
        {"sortie","ORDER_SORTIE"},{"convoy_escort","ORDER_CONVOY_ESCORT"},{"convoy_raid","ORDER_CONVOY_RAID"},
        {"air_convoy_raid","ORDER_AIR_CONVOY_RAID"},{"strategic_bomb","STRAT_BOMB"},{"logistical_strike","LOG_BOMB"},
        {"runway_cratering","AIRFIELD_BOMB"},{"installation_strike","INSTALLATION_BOMB"},{"ground_attack","GROUNDATTACK_BOMB"},
        {"interdiction","INTERDICT_BOMB"},{"naval_strike","NAVALSTRIKE_BOMB"},{"port_strike","PORTSTRIKE_BOMB"},
        {"paradrop_mission","PARADROP_MISSION"},{"air_intercept","INTERCEPT"},{"air_superiority","AIRSUP"}};
    for (const auto& [mission, key] : missions)
        if (const auto* blocks = As<Value::List>(Get(def.fields, mission)))
            for (const auto& block : *blocks)
                for (const bool reduction : {false, true})
                {
                    const Figure spec{reduction ? "reduction_modifier" : "efficiency", reduction ? "ORD_RED" : "ORD_EFF",1,"%",100,reduction};
                    const auto name = local(key), label = local(spec.label);
                    if (name.empty() || label.empty()) continue;
                    if (auto line = figure(Member(&block, spec.key), spec, name + label, " "); !line.empty()) rows.push_back(std::move(line));
                }
    if (const auto* decay = As<Value::Object>(Get(def.fields, "decay")))
        for (const auto& [category, amount] : *decay)
        {
            const auto name = local(category), label = local("DECAY");
            if (name.empty() || label.empty()) continue;
            if (auto line = figure(&amount, {"","",1,"%",100,true}, name + " " + label, ": "); !line.empty()) rows.push_back(std::move(line));
        }
    return rows;
}

}
