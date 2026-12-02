#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "frontend.hpp"
#include "standalone_session.hpp"

namespace dillen::apps {
namespace theatre_ledger {

using Id = kernel::EntityId;
using Value = kernel::MechanismValue;
using Snapshot = runtime::WorldQuerySnapshot;
using Definition = kernel::StaticDefinition;

inline const Value* Member(const Value* value, const std::string& key)
{
    const auto* object = value ? std::get_if<Value::Object>(&value->data) : nullptr;
    if (!object) return nullptr;
    const auto found = object->find(key);
    return found == object->end() ? nullptr : &found->second;
}

inline const Value* Field(const Definition* definition, const std::string& key)
{
    if (!definition) return nullptr;
    const auto found = definition->fields.find(key);
    return found == definition->fields.end() ? nullptr : &found->second;
}

inline std::string String(const Value* value)
{
    const auto* text = value ? std::get_if<std::string>(&value->data) : nullptr;
    return text ? *text : std::string{};
}

inline std::optional<double> Number(const Value* value)
{
    if (value)
    {
        if (const auto* integer = std::get_if<std::int64_t>(&value->data)) return static_cast<double>(*integer);
        if (const auto* decimal = std::get_if<double>(&value->data); decimal && std::isfinite(*decimal)) return *decimal;
    }
    return {};
}

inline bool Yes(const Value* value)
{
    const auto* flag = value ? std::get_if<bool>(&value->data) : nullptr;
    return flag && *flag;
}

struct Cell
{
    std::string text;
    std::optional<double> number;
    Cell() = default;
    Cell(std::string label) : text(std::move(label)) {}
    explicit Cell(std::optional<double> value) : number(value)
    {
        if (!number) return;
        std::ostringstream formatted;
        formatted << std::setprecision(8) << *number;
        text = formatted.str();
    }
};

struct Row { Id id; std::vector<Cell> cells; };
struct Slice { std::string label; double value; int colour; };
struct Band { int left, top, width, colour; };
struct Pie { std::string title; std::vector<Slice> slices; std::vector<Band> bands; };
struct Page { std::vector<std::string> headers; std::vector<Row> rows; std::vector<Pie> pies; };

inline constexpr std::array<const char*, 26> Titles = {{
    "ELEDGER_NATIONAL_STATISTICS", "Nation Statistics", "LEDGER_ALLARMIES_TITLE", "LEDGER_ALLNAVIES_TITLE",
    "LEDGER_ALLAIR_TITLE", "LEDGER_SUNK_SHIP", "LEDGER_TERRITORIAL_TITLE", "LEDGER_BUILDING_TITLE",
    "LEDGER_FLOW_TITLE", "PW_STRAT_RESOURCES", "PW_STRAT_RESOURCES", "LEDGER_CONVOYS_TITLE",
    "LEDGER_POLITICIANS_TITLE", "LEDGER_BRIGADE_TITLE", "LEDGER_SHIP_TITLE", "LEDGER_PLANE_TITLE",
    "LEDGER_BRIGADE_STATS", "LEDGER_SHIP_STATS", "LEDGER_PLANE_STATS", "LEDGER_LAND_COMMMANDER",
    "LEDGER_SEA_COMMMANDER", "LEDGER_AIR_COMMMANDER", "LEDGER_PIE_ALL", "LEDGER_PIE_LAND",
    "LEDGER_PIE_AIR", "LEDGER_PIE_NAVAL"
}};

class Source
{
public:
    Source(PlayerFrontend& frontend, host::StandaloneSession& session, const Snapshot& snapshot)
        : ui(frontend), hostSession(session), world(snapshot) {}
    PlayerFrontend& ui;
    host::StandaloneSession& hostSession;
    const Snapshot& world;

    std::string Local(const std::string& key) const
    {
        if (key.empty() || !ui.localize) return key;
        auto result = ui.localize(key);
        return result.empty() ? key : result;
    }
    const Value* Get(Id owner, const std::string& component, const std::string& field) const
    {
        auto key = std::make_pair(component, field);
        auto found = slots_.find(key);
        if (found == slots_.end())
        {
            const auto type = kernel::StableComponentTypeId(component);
            found = slots_.emplace(std::move(key),
                std::make_pair(type, hostSession.Catalog().ResolveComponentFieldSlot(type, 1, field))).first;
        }
        return found->second.second ? world.Components().FindField(owner, found->second.first, *found->second.second) : nullptr;
    }
    std::vector<Id> Related(Id entity, const std::string& relation, bool incoming = false) const
    {
        const auto type = kernel::StableRelationTypeId(relation);
        const auto& links = incoming ? world.Relations().Incoming(type, entity) : world.Relations().Outgoing(type, entity);
        std::vector<Id> endpoints;
        for (auto link : links)
            if (const auto* edge = world.Relations().Find(link)) endpoints.push_back(incoming ? edge->source : edge->target);
        return endpoints;
    }
    Id Single(Id entity, const std::string& relation, bool incoming = false) const
    {
        auto ends = Related(entity, relation, incoming);
        return ends.size() == 1 ? ends.front() : Id{};
    }
    const std::vector<Id>& Entities(const std::string& type) const
    { return world.Entities().FindByType(kernel::StableEntityTypeId(type)); }
    const Definition* Resolve(const Value* value) const
    {
        const auto* ref = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
        return ref && ref->kind == kernel::MechanismReferenceKind::StaticDefinition ? hostSession.StaticDefinitions().Resolve(*ref) : nullptr;
    }
    Id RegionRef(const Value* value) const
    {
        const auto* ref = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
        if (!ref || ref->kind != kernel::MechanismReferenceKind::Entity || ref->type != kernel::StableEntityTypeId("dillen.map.region").value) return {};
        return Id{ref->value};
    }
    std::string Province(Id region) const
    {
        const auto* value = Get(region, "dillen.map.geography", "source_id");
        const auto* number = value ? std::get_if<std::int64_t>(&value->data) : nullptr;
        if (!number || *number <= 0) return {};
        const auto id = std::to_string(*number);
        const auto key = "PROV" + id, name = Local(key);
        return name == key ? id : name;
    }
    std::string Tag(Id country) const { return String(Get(country, "dillen.country.identity", "source_tag")); }
    std::string Country(Id country) const { return Local(Tag(country)); }
    std::string Faction(Id country) const
    { return Local(String(Get(Single(country, "dillen.country.in_faction"), "dillen.faction.identity", "identifier"))); }
    bool Assembled(Id country) const
    {
        const auto* fields = Member(Get(country, "dillen.source.initialization", "history"), "fields");
        return String(Member(Member(fields, "oob"), "status")) == "assembled";
    }
    std::optional<double> Day() const
    {
        const auto& clocks = world.Components().FindOwners(kernel::StableComponentTypeId("dillen.world.clock"));
        if (clocks.size() != 1) return {};
        auto clock = clocks.front();
        if (!Yes(Get(clock,"dillen.world.clock","initialized"))) return {};
        const auto* calendar = Resolve(Get(clock,"dillen.world.clock","calendar"));
        auto units = Number(Get(clock,"dillen.world.clock","origin_units")), tick = Number(Get(clock,"dillen.world.clock","origin_tick"));
        auto perDay = Number(Field(calendar,"units_per_day")), perTick = Number(Field(calendar,"units_per_tick"));
        if (!units || !tick || !perDay || !perTick || *perDay <= 0 || *perTick <= 0 || world.Tick() < *tick) return {};
        return std::floor((*units + (static_cast<double>(world.Tick()) - *tick) * *perTick) / *perDay);
    }
    std::vector<Id> Allies(Id player) const
    {
        std::vector<Id> result;
        std::set<Id> seen{player};
        const auto add = [&](Id other) { if (seen.insert(other).second) result.push_back(other); };
        for (bool incoming : {false, true})
            for (auto other : Related(player, "dillen.diplomacy.alliance", incoming))
                if (!Related(other, "dillen.country.owns_region").empty()) add(other);
        if (auto faction = Single(player, "dillen.country.in_faction"))
            for (auto other : Related(faction, "dillen.country.in_faction", true)) add(other);
        return result;
    }
private:
    mutable std::map<std::pair<std::string, std::string>,
        std::pair<kernel::ComponentTypeId, std::optional<kernel::ComponentFieldSlotId>>> slots_;
};

inline const char* KindKey(const std::string& kind)
{
    if (kind == "theatre") return "LEDGER_THEATRE";
    if (kind == "armygroup") return "LEDGER_ARMYGROUP";
    if (kind == "army") return "LEDGER_ARMY";
    if (kind == "corps") return "LEDGER_CORP";
    if (kind == "division") return "LEDGER_DIVISION";
    if (kind == "navy") return "LEDGER_FLEET";
    if (kind == "air") return "LEDGER_WING";
    return "";
}

struct Force
{
    Id id, owner, parent;
    std::string kind, name, unitType;
    const Definition* definition;
    std::vector<Id> children;
};
using Forces = std::map<Id, Force>;

inline Forces ReadForces(const Source& source, Id country)
{
    Forces result;
    for (auto id : source.Related(country, "dillen.country.force_node"))
    {
        if (source.Single(id, "dillen.country.force_node", true) != country) continue;
        const auto kind = String(source.Get(id, "dillen.force.node", "kind"));
        if (kind.empty() || kind == "manifest") continue;
        const auto* values = source.Get(id, "dillen.force.node", "values");
        const auto* definition = source.Resolve(Member(values, "type"));
        const auto type = String(Field(definition, "source_key"));
        result.emplace(id, Force{id, country, source.Single(id, "dillen.force.parent"), kind,
            String(Member(values, "name")), type, definition, {}});
    }
    for (auto& entry : result)
    {
        auto& force = entry.second;
        auto parent = result.find(force.parent);
        if (parent != result.end() && parent->first != force.id) parent->second.children.push_back(force.id);
        else force.parent = {};
    }
    return result;
}

inline std::string Display(const Source& source, const Force& node)
{
    if (!node.name.empty()) return node.name;
    if (!node.unitType.empty()) return source.Local(node.unitType);
    const std::string key = KindKey(node.kind);
    return source.Local(key.empty() ? node.kind : key);
}

inline std::vector<Pie> Charts(const Source& source, Id player, int index, const Forces& own)
{
    std::vector<Pie> pies;
    for (auto key : {"LEDGER_UNIT_SPLIT","LEDGER_SUPPLY_CONSUMPTION","LEDGER_FUEL_CONSUMPTION","LEDGER_UNIT_REINFORCE_NEED"})
        pies.push_back({source.Local(key),{},{}});
    if (!source.Assembled(player)) return pies;
    std::map<std::string,std::array<double,4>> totals;
    std::array<bool,4> complete{{true,true,true,true}};
    const std::array<std::string,3> branches{{"land","air","naval"}};
    for (const auto& entry : own)
    {
        const auto& node = entry.second;
        int branch = node.kind == "regiment" ? 0 : node.kind == "wing" ? 1 : node.kind == "ship" ? 2 : -1;
        if (branch < 0 || (index > 22 && index - 23 != branch)) continue;
        if (!node.definition || node.unitType.empty() || String(Field(node.definition,"type")) != branches[branch]) return pies;
        auto& sum = totals[index == 22 ? branches[branch] : node.unitType];
        ++sum[0];
        const auto* effective = Yes(source.Get(node.id,"dillen.force.military","paid_effective_ready"))
            ? source.Get(node.id,"dillen.force.military","paid_effective_attributes") : nullptr;
        const auto supply = Number(Member(effective,"supply_consumption")), fuel = Number(Member(effective,"fuel_consumption"));
        const auto maximum = Number(Member(effective,"max_strength")), strength = Number(source.Get(node.id,"dillen.force.military","strength"));
        if (supply) sum[1] += *supply; else complete[1] = false;
        if (fuel) sum[2] += *fuel; else complete[2] = false;
        if (maximum && strength) sum[3] += std::max(0.0,*maximum - *strength); else complete[3] = false;
    }
    std::vector<std::string> groups;
    if (index == 22) groups.assign(branches.begin(),branches.end());
    else for (const auto& group : totals) groups.push_back(group.first);
    static constexpr const char* counts[] = {"LEDGER_BRIGADE_TITLE","AIRWINGS","LEDGER_SHIP_TITLE"};
    static constexpr const char* branchesText[] = {"LEDGER_LAND","LEDGER_AIR","LEDGER_NAVAL"};
    for (std::size_t metric = 0; metric < pies.size(); ++metric)
    {
        if (!complete[metric]) continue;
        auto& pie = pies[metric];
        double total = 0;
        for (std::size_t indexInGroup = 0; indexInGroup < groups.size(); ++indexInGroup)
        {
            const auto found = totals.find(groups[indexInGroup]);
            if (found == totals.end() || found->second[metric] <= 0) continue;
            auto label = index == 22 ? source.Local(metric == 0 ? counts[indexInGroup] : branchesText[indexInGroup]) : source.Local(found->first);
            int colour = index == 22 ? static_cast<int>(indexInGroup) : 3 + static_cast<int>(indexInGroup % 20);
            pie.slices.push_back({std::move(label),found->second[metric],colour});
            total += found->second[metric];
        }
        if (total <= 0.1) { pie.slices.clear(); continue; }
        std::vector<double> ends;
        double end = 0;
        for (const auto& slice : pie.slices) { end += slice.value / total; ends.push_back(end); }
        constexpr double turn = 6.2831853071795864769;
        constexpr int size = 70, radius = size / 2;
        for (int top = 0; top < size; ++top)
        {
            int previous = -1, start = 0;
            for (int left = 0; left <= size; ++left)
            {
                int colour = -1;
                double horizontal = left + 0.5 - radius, vertical = top + 0.5 - radius;
                if (left < size && horizontal * horizontal + vertical * vertical <= radius * radius)
                {
                    double angle = std::atan2(horizontal,-vertical) / turn;
                    if (angle < 0) angle += 1;
                    auto at = std::min<std::size_t>(std::upper_bound(ends.begin(),ends.end(),angle) - ends.begin(),pie.slices.size() - 1);
                    colour = pie.slices[at].colour;
                }
                if (colour == previous) continue;
                if (previous >= 0) pie.bands.push_back({start,top,left - start,previous});
                start = left; previous = colour;
            }
        }
    }
    return pies;
}

inline Page MakePage(const Source& source, Id player, int index, const std::function<const Forces&(Id)>& forces)
{
    Page page;
    const auto headers = [&](std::initializer_list<const char*> keys) {
        for (auto key : keys) page.headers.push_back(source.Local(key));
    };
    const auto amount = [&](Id region, const char* key) {
        return Number(Member(source.Get(region, "dillen.map.base_values", "amounts"), key));
    };
    if (index == 0)
    {
        headers({"LEDGER_COUNTRY","LEDGER_FACTION","LEDGER_VP","LEDGER_OFFMAP_VP","LEDGER_TOTAL_VP"});
        for (auto country : source.Entities("dillen.country"))
        {
            if (source.Related(country, "dillen.country.owns_region").empty()) continue;
            std::optional<double> sum{0.0};
            for (auto region : source.Related(country, "dillen.country.controls_region"))
            {
                auto points = amount(region, "points");
                if (points) *sum += *points;
                else
                {
                    const auto* history = source.Get(region,"dillen.source.initialization","history");
                    if (String(Member(history,"path")).empty() || String(Member(Member(Member(history,"fields"),"points"),"status")) != "missing")
                    { sum.reset(); break; }
                }
            }
            page.rows.push_back({country, {source.Country(country), source.Faction(country), Cell(sum), {}, {}}});
        }
    }
    else if (index == 1)
    {
        headers({"LEDGER_PROVINCE","LEDGER_VALUE","LEDGER_CONTROLLER","LEDGER_NEUTRAL"});
        const auto& factions = source.Entities("dillen.faction");
        for (auto faction : factions)
            page.headers.push_back(source.Local(String(source.Get(faction,"dillen.faction.identity","identifier"))));
        for (auto region : source.Entities("dillen.map.region"))
            if (auto points = amount(region, "points"); points && *points > 0)
            {
                auto country = source.Single(region,"dillen.country.controls_region",true);
                auto member = source.Single(country,"dillen.country.in_faction");
                Row row{region, {source.Province(region),Cell(points),source.Country(country),country && !member ? Cell(points) : Cell{}}};
                for (auto faction : factions) row.cells.push_back(country && faction == member ? Cell(points) : Cell{});
                page.rows.push_back(std::move(row));
            }
    }
    else if (index >= 2 && index <= 4)
    {
        const char* kind = index == 2 ? "regiment" : index == 3 ? "ship" : "wing";
        auto countries = source.Allies(player);
        countries.insert(countries.begin(), player);
        for (auto subject : source.Related(player, "dillen.diplomacy.overlord", true))
            if (!source.Related(subject,"dillen.country.owns_region").empty() &&
                std::find(countries.begin(), countries.end(), subject) == countries.end()) countries.push_back(subject);
        headers({"LEDGER_COUNTRY"});
        std::vector<std::string> types;
        const auto definitionType = kernel::StableStaticDefinitionTypeId("dillen.unit.definition");
        const std::string branch = index == 2 ? "land" : index == 3 ? "naval" : "air";
        for (const auto& definition : source.hostSession.StaticDefinitions().All())
        {
            if (definition.type != definitionType || String(Field(&definition,"type")) != branch) continue;
            const auto* buildable = Field(&definition,"is_buildable");
            if (buildable && std::holds_alternative<bool>(buildable->data) && !Yes(buildable)) continue;
            const auto key = String(Field(&definition,"source_key"));
            if (!key.empty()) types.push_back(key);
        }
        std::sort(types.begin(),types.end());
        for (const auto& type : types)
        {
            const auto shortKey = type + "_short", name = source.Local(shortKey);
            page.headers.push_back(name == shortKey ? source.Local(type) : name);
        }
        headers({"LEDGER_TOTAL"});
        for (auto country : countries)
        {
            const auto& own = forces(country);
            bool complete = source.Assembled(country) && !types.empty();
            std::map<std::string,int> counts;
            int total = 0;
            for (const auto& entry : own)
            {
                const auto& node = entry.second;
                if (node.kind != kind) continue;
                if (!node.definition || node.unitType.empty() || String(Field(node.definition,"type")) != branch) complete = false;
                else if (std::binary_search(types.begin(),types.end(),node.unitType)) { ++counts[node.unitType]; ++total; }
            }
            Row row{country,{source.Country(country)}};
            for (const auto& key : types) row.cells.push_back(complete ? Cell(static_cast<double>(counts[key])) : Cell{});
            row.cells.push_back(complete ? Cell(static_cast<double>(total)) : Cell{});
            page.rows.push_back(std::move(row));
        }
    }
    else if (index == 5) headers({"LEDGER_OWNER","LEDGER_SHIP","LEDGER_TYPE","LEDGER_SINKER_NAME","LEDGER_SINKER_TYPE","LEDGER_SINKER_COUNTRY"});
    else if (index == 6 || index == 7)
    {
        static constexpr const char* buildings[] = {"air_base","naval_base","coastal_fort","land_fort","anti_air","radar_station",
            "underground","nuclear_reactor","rocket_test","industry","infra"};
        headers({"LEDGER_PROVINCE"});
        if (index == 6) headers({"LEDGER_ENERGY","LEDGER_METAL","LEDGER_RARE","LEDGER_OIL","LEDGER_MP","LEDGER_LEADER"});
        else for (auto key : buildings) page.headers.push_back(source.Local(key));
        for (auto region : source.Related(player, "dillen.country.controls_region"))
        {
            Row row{region, {source.Province(region)}};
            if (index == 6)
            {
                row.cells.resize(5);
                row.cells.emplace_back(amount(region,"manpower"));
                row.cells.emplace_back(amount(region,"leadership"));
            }
            else
            {
                const auto* levels = source.Get(region, "dillen.map.buildings", "levels");
                for (auto key : buildings) row.cells.emplace_back(Number(Member(levels, key)));
            }
            page.rows.push_back(std::move(row));
        }
    }
    else if (index == 8)
    {
        headers({"LEDGER_CATEGORY","supplies","fuel","money","crude_oil","metal","energy","rare_materials"});
        const auto* receipt = source.Get(player,"dillen.country.supply","refinery_receipt");
        const auto day = source.Day();
        const bool settled = day && Number(Member(receipt,"day")) == day && String(source.Get(player,"dillen.country.supply","refinery_status")) == "settled";
        const auto* income = day && Number(source.Get(player,"dillen.country.supply","refinery_income_day")) == day
            ? source.Get(player,"dillen.country.supply","refinery_income") : nullptr;
        for (const auto& category : std::vector<std::pair<const char*,const char*>>{
            {"LEDGER_HOME_PRODUCED","home"},{"LEDGER_CONVOYED_IN","convoyed_in"},{"LEDGER_CONVOYED_OUT",""},
            {"LEDGER_REPAID_DEBT","repayment"},{"LEDGER_INCOMING_DEBT",""},{"LEDGER_CONVERTED_TO",""},{"LEDGER_CONVERTED_FROM",""},
            {"LEDGER_PUPPET_FROM","vassal_transfer"},{"LEDGER_PUPPET_TO",""},{"LEDGER_USED_INDUSTRY",""},{"LEDGER_USED_TROOPS",""},
            {"Into Network",""},{"LEDGER_STOCKPILE","back"},{"LEDGER_FROM_EXILES","exile_transfer"},{"LEDGER_TRADED_FOR","traded_for"},{"LEDGER_TRADED_AWAY",""}})
        {
            Row row{{},std::vector<Cell>(page.headers.size())};
            row.cells[0] = source.Local(category.first);
            if (*category.second) row.cells[4] = Cell(Number(Member(income,category.second)));
            if (settled && std::string_view(category.first) == "LEDGER_CONVERTED_TO") row.cells[2] = Cell(Number(Member(receipt,"fuel")));
            if (settled && std::string_view(category.first) == "LEDGER_CONVERTED_FROM") row.cells[4] = Cell(Number(Member(receipt,"crude_used")));
            page.rows.push_back(std::move(row));
        }
    }
    else if (index == 9 || index == 10)
    {
        std::vector<const Definition*> definitions;
        const auto type = kernel::StableStaticDefinitionTypeId("dillen.strategic_resource.definition");
        for (const auto& definition : source.hostSession.StaticDefinitions().All())
            if (definition.type == type) definitions.push_back(&definition);
        std::sort(definitions.begin(),definitions.end(),[](const auto* left, const auto* right) {
            return std::tie(left->source.virtualPath,left->source.line,left->source.column,left->canonicalName)
                < std::tie(right->source.virtualPath,right->source.line,right->source.column,right->canonicalName);
        });
        std::map<kernel::StaticDefinitionId,std::size_t> columns;
        const std::size_t start = index == 9 ? 0 : 9, end = index == 9 ? std::min<std::size_t>(9,definitions.size()) : definitions.size();
        for (std::size_t resource = start; resource < end; ++resource)
        {
            auto* definition = definitions[resource];
            columns.emplace(definition->id,page.headers.size());
            page.headers.push_back(source.Local(String(Field(definition,"source_key"))));
        }
        std::vector<std::size_t> nextRow(columns.size(),0);
        for (auto region : source.Related(player,"dillen.country.controls_region"))
        {
            auto* resource = source.Resolve(source.Get(region,"dillen.map.strategic_resource","definition"));
            if (!resource || String(source.Get(region,"dillen.map.strategic_resource","status")) != "declared") continue;
            auto found = columns.find(resource->id);
            if (found == columns.end()) continue;
            auto row = nextRow[found->second]++;
            if (row == page.rows.size()) page.rows.push_back({{},std::vector<Cell>(columns.size())});
            page.rows[row].cells[found->second] = source.Province(region);
        }
    }
    else if (index == 11)
    {
        headers({"LEDGER_FROM","LEDGER_TO","LEDGER_TRANSPORTS","LEDGER_ESCORTS"});
        const auto* value = source.Get(player, "dillen.country.convoys", "routes");
        if (const auto* routes = value ? std::get_if<Value::List>(&value->data) : nullptr)
            for (const auto& route : *routes)
                page.rows.push_back({{}, {source.Province(source.RegionRef(Member(&route,"origin"))),
                    source.Province(source.RegionRef(Member(&route,"destination"))),
                    Cell(Number(Member(&route,"ships"))), Cell(Number(Member(&route,"escorts")))}});
    }
    else if (index == 12)
    {
        headers({"LEDGER_NAME","LEDGER_IDEOLOGY","LEDGER_POSSIBLE","LEDGER_PERSONALITY","LEDGER_JOB"});
        for (const auto* position : {"head_of_state","head_of_government","foreign_minister","armament_minister","minister_of_security",
            "minister_of_intelligence","chief_of_staff","chief_of_army","chief_of_navy","chief_of_air"})
        {
            auto person = source.Single(player, std::string("dillen.country.") + position);
            if (!person) continue;
            const auto* profile = source.Resolve(source.Get(person, "dillen.source.static_profile", "definition"));
            const auto* ideology = source.Resolve(Field(profile,"ideology"));
            const std::string prefix = "dillen.ideology.";
            auto ideologyKey = ideology && ideology->canonicalName.compare(0, prefix.size(), prefix) == 0 ? ideology->canonicalName.substr(prefix.size()) : "";
            page.rows.push_back({person, {String(Field(profile,"name")), source.Local(ideologyKey), {},
                source.Local(String(Field(profile,position))), source.Local(position)}});
        }
    }
    else if (index >= 13 && index <= 18)
    {
        const int branch = (index - 13) % 3;
        const char* kind = branch == 0 ? "regiment" : branch == 1 ? "ship" : "wing";
        headers({"LEDGER_NAME","LEDGER_TYPE"});
        if (index < 16)
        {
            headers({"LEDGER_STRENGTH","LEDGER_ORG","LEDGER_LOCATION"});
            if (branch == 0) headers({"LEDGER_DIVISION","LEDGER_CORP","LEDGER_ARMY","LEDGER_ARMYGROUP","LEDGER_THEATRE"});
            else headers({branch == 1 ? "LEDGER_FLEET" : "LEDGER_WING","LEDGER_BASE"});
            headers({"LEDGER_ORDER"});
        }
        const std::vector<std::string> stats = branch == 0 ? std::vector<std::string>{"soft_attack","hard_attack","defensiveness","air_defence","maximum_speed"}
            : branch == 1 ? std::vector<std::string>{"range","sea_attack","sea_defence","air_attack","convoy_attack"}
            : std::vector<std::string>{"range","air_attack","air_defence","soft_attack","maximum_speed"};
        if (index >= 16) for (const auto& key : stats) page.headers.push_back(source.Local(key));
        const auto& own = forces(player);
        for (const auto& entry : own)
        {
            const auto& node = entry.second;
            if (node.kind != kind) continue;
            Row row{node.id, {node.name, source.Local(node.unitType)}};
            if (index >= 16)
            {
                const auto* attributes = Yes(source.Get(node.id,"dillen.force.military","paid_effective_ready"))
                    ? source.Get(node.id,"dillen.force.military","paid_effective_attributes") : nullptr;
                for (const auto& key : stats) row.cells.emplace_back(Number(Member(attributes,key)));
            }
            else
            {
                for (auto key : {"strength","organisation"})
                    row.cells.emplace_back(Number(source.Get(node.id,"dillen.force.military",key)));
                std::map<std::string, const Force*> chain;
                Id location = source.Single(node.id, "dillen.force.location"), base = source.Single(node.id, "dillen.force.base");
                std::set<Id> visited{node.id};
                for (auto ancestor = node.parent; ancestor && visited.insert(ancestor).second; )
                {
                    auto found = own.find(ancestor);
                    if (found == own.end()) break;
                    const auto& parent = found->second;
                    chain.emplace(parent.kind, &parent);
                    if (ancestor == node.parent)
                    {
                        if (!location) location = source.Single(ancestor,"dillen.force.location");
                        if (!base) base = source.Single(ancestor,"dillen.force.base");
                    }
                    ancestor = parent.parent;
                }
                row.cells.emplace_back(source.Province(location));
                const auto higher = [&](const char* level) {
                    auto found = chain.find(level);
                    row.cells.emplace_back(found != chain.end() ? Display(source, *found->second) : "");
                };
                if (branch == 0) for (auto level : {"division","corps","army","armygroup","theatre"}) higher(level);
                else { higher(branch == 1 ? "navy" : "air"); row.cells.emplace_back(source.Province(base)); }
                row.cells.emplace_back();
            }
            page.rows.push_back(std::move(row));
        }
    }
    else if (index >= 19 && index <= 21)
    {
        headers({"LEDGER_NAME","LEDGER_RANK","LEDGER_SKILL","LEDGER_EXPERIENCE","LEDGER_COMMISION","LEDGER_TRAIT1","LEDGER_TRAIT2","LEDGER_TRAIT3","LEDGER_TRAIT4"});
        const auto& own = forces(player);
        for (auto commander : source.Related(player,"dillen.commander.country",true))
        {
            const auto* profile = source.Resolve(source.Get(commander,"dillen.source.static_profile","definition"));
            const auto* values = source.Get(commander,"dillen.commander.state","values");
            auto rank = Number(Member(values,"rank"));
            if (!rank || *rank <= 0 || String(Field(profile,"type")) != (index == 19 ? "land" : index == 20 ? "sea" : "air")) continue;
            auto assignment = own.find(source.Single(commander,"dillen.force.commander",true));
            Row row{commander, {String(Field(profile,"name")), Cell(rank), Cell(Number(Member(values,"skill"))),
                Cell(Number(Member(values,"experience"))), assignment == own.end() ? std::string{} : Display(source,assignment->second)}};
            const auto* traits = Field(profile,"traits");
            if (const auto* list = traits ? std::get_if<Value::List>(&traits->data) : nullptr)
                for (const auto& trait : *list)
                    if (row.cells.size() < page.headers.size()) row.cells.emplace_back(source.Local(String(&trait)));
            row.cells.resize(page.headers.size());
            page.rows.push_back(std::move(row));
        }
    }
    else if (index >= 22 && index < 26) page.pies = Charts(source,player,index,forces(player));
    return page;
}

}

class TheatreLedgerPanels
{
    using Id = kernel::EntityId;
    using Source = theatre_ledger::Source;
    using Force = theatre_ledger::Force;
    using Forces = theatre_ledger::Forces;
    using Page = theatre_ledger::Page;
    using Data = presentation::gui::GuiDataRegistry;
    using Rect = presentation::gui::GuiRect;
    using Widget = presentation::gui::GuiResolvedWidget;
    using Text = presentation::gui::GuiTextCommand;
    using Window = presentation::gui::GuiWindowRuntime;
    enum class Panel { Closed, Theatre, Ledger };
    static constexpr int panelZ = 3200;
    static constexpr int pageCount = static_cast<int>(theatre_ledger::Titles.size());
    static constexpr int visibleLedgerRows = 16;

    struct List
    {
        Rect bounds{};
        int first = 0, maximum = 0;
        void Limit(std::size_t count, int visible)
        {
            maximum = std::max(0, static_cast<int>(std::min<std::size_t>(count, std::numeric_limits<int>::max())) - visible);
            first = std::clamp(first, 0, maximum);
        }
        bool Scroll(int horizontal, int vertical, int steps)
        {
            if (!Contains(bounds,horizontal,vertical)) return false;
            first = static_cast<int>(std::clamp<std::int64_t>(static_cast<std::int64_t>(first) - steps, 0, maximum));
            return true;
        }
    };
    struct Theatre
    {
        Id owner;
        std::string label;
        std::filesystem::path flag;
    };
    struct Formation { Id id; std::string name, type; int depth; bool branch; };
public:
    static std::vector<host::StandaloneSourceLayerConfig> SourceLayers()
    {
        return {{"player_native_theatre_ledger","Dillen-Game/presentation/interface",300,{},"",
            {"theatre_ledger_hq.dasset","theatre_ledger_hq_sprites.dasset","theatre_ledger_book.dasset",
             "theatre_ledger_book_sprites.dasset","theatre_ledger_controls.dasset","packages/native_theatre_ledger.dpackage"}}};
    }
    bool Open(const std::string& action, PlayerFrontend& frontend, host::StandaloneSession& session, Id player)
    {
        const auto next = action == "panel.theatre" ? Panel::Theatre : action == "panel.statistics" ? Panel::Ledger : Panel::Closed;
        if (next == Panel::Closed) return false;
        Close();
        pendingFocusProvince_ = {};
        panel_ = next;
        const auto bind = [&](Window& target, const char* name) {
            if (!target.Bind(frontend.Interpreter(), name)) throw std::runtime_error(std::string("Missing native theatre/ledger window: ") + name);
        };
        bind(window_, next == Panel::Theatre ? "country_theatres" : "ledger");
        if (next == Panel::Theatre)
        {
            bind(entry_, "theatre_entry");
            bind(formation_, "theatre_oob_entry");
        }
        else { bind(sortHit_, "ledger_header_hit"); bind(emptyPie_, "no_pie_data_window"); }
        Synchronize(frontend, session, player);
        return true;
    }
    void Close()
    {
        panel_ = Panel::Closed;
        snapshot_.reset();
        session_ = nullptr;
        catalog_ = nullptr;
        player_ = {};
        page_ = 0;
        sorts_.clear();
        ResetContents();
    }
    bool IsOpen() const { return panel_ != Panel::Closed; }
    kernel::EntityId TakeFocusProvince() { return std::exchange(pendingFocusProvince_, Id{}); }
    bool Handle(const presentation::gui::GuiActionEvent& event, PlayerFrontend& frontend, host::StandaloneSession& session, Id player)
    {
        if (!IsOpen() || event.phase != presentation::gui::GuiActionPhase::Click) return false;
        const auto& action = event.action;
        if (panel_ == Panel::Theatre)
        {
            if (action == "theatre.close") { Close(); return true; }
            if (action == "theatre.goto")
            {
                const auto hq = selected_;
                if (session_ == &session && player_ == player && selectedProvince_ && event.sourceListName.empty() &&
                    Synchronize(frontend,session,player) && selected_ == hq && selectedProvince_)
                {
                    pendingFocusProvince_ = selectedProvince_;
                    Close();
                }
                return true;
            }
            if (action != "theatre.select" && action != "theatre.fold") return false;
            if (!Synchronize(frontend,session,player)) return true;
            if (action == "theatre.fold" && detailDirty_) ReadDetail(Source(frontend,session,*snapshot_));
            const Id id{event.itemId};
            if (action == "theatre.select")
            {
                const auto found = theatres_.find(id);
                if (!event.hasItemId || found == theatres_.end() ||
                    event.sourceListName != (found->second.owner == player_ ? "my_theatres" : "allied_theatres")) return true;
                if (selected_ != id)
                {
                    selected_ = id; collapsed_.clear(); hierarchy_.first = 0; detailDirty_ = true;
                    selectedProvince_ = SelectedHqProvince(Source(frontend,session,*snapshot_));
                }
            }
            else if (event.hasItemId && event.sourceListName == "theatre.oob" &&
                std::any_of(tree_.begin(),tree_.end(),[&](const Formation& row) { return row.id == id && row.branch; }))
            {
                if (!collapsed_.erase(id)) collapsed_.insert(id);
                detailDirty_ = true;
            }
            return true;
        }
        if (action == "ledger.close") { Close(); return true; }
        if (action == "ledger.sort")
        {
            if (!Synchronize(frontend,session,player)) return true;
            auto& book = LedgerPage(frontend,session);
            if (!event.hasItemId || event.sourceListName != "ledger.columns." + std::to_string(page_) || !event.itemId ||
                event.itemId > book.headers.size()) return true;
            int column = static_cast<int>(event.itemId - 1);
            auto previous = sorts_.find(page_);
            const bool ascending = previous == sorts_.end() || previous->second.first != column || !previous->second.second;
            sorts_[page_] = {column,ascending};
            Sort(book,column,ascending);
        }
        else if (action == "ledger.overview") page_ = 0;
        else if (action == "ledger.economy") page_ = 6;
        else if (action == "ledger.misc") page_ = 12;
        else if (action == "ledger.military") page_ = 13;
        else if (action == "ledger.next") page_ = (page_ + 1) % pageCount;
        else if (action == "ledger.previous") page_ = (page_ + pageCount - 1) % pageCount;
        else return false;
        table_ = {};
        return true;
    }
    void Append(PlayerFrontend& frontend, host::StandaloneSession& session, Id player)
    {
        if (!IsOpen()) return;
        const bool ready = Synchronize(frontend,session,player);
        Data data;
        if (panel_ == Panel::Theatre)
        {
            if (ready && detailDirty_)
            {
                Source source(frontend,session,*snapshot_);
                ReadDetail(source);
            }
            auto current = theatres_.find(selected_);
            const bool selected = current != theatres_.end();
            data.Set("theatre.selected",selected);
            data.Set("theatre.own_hq",selected && current->second.owner == player_);
            data.Set("theatre.can_focus",static_cast<bool>(selectedProvince_));
            data.Set("theatre.flag",selected && !current->second.flag.empty());
            if (selected)
            {
                data.Set("theatre.name",current->second.label);
                data.Set("theatre.forces",forceSummary_);
                data.Set("theatre.oob_label",oobLabel_);
            }
            auto context = frontend.Context(data);
            auto widgets = window_.ResolveLayout(context);
            auto labels = window_.BuildTextCommands(context);
            auto ownSlot = Find(widgets,"my_theatres"), alliedSlot = Find(widgets,"allied_theatres"), treeSlot = Find(widgets,"areas");
            panelBounds_ = Find(widgets,"country_theatres").rect;
            Add(frontend,widgets,labels,selected ? current->second.flag : std::filesystem::path{});
            const auto theatreList = [&](const Widget& slot, List& list, const std::vector<Id>& ids) {
                AppendList(frontend,slot,list,entry_,ids.size(),slot.definition ? slot.definition->name : "",
                    [&](int index, Data& row, std::filesystem::path& flag) {
                        auto id = ids[index];
                        const auto& theatre = theatres_.at(id);
                        flag = theatre.flag;
                        row.Set("theatre.flag",!flag.empty());
                        row.Set("theatre.name",(id == selected_ ? "> " : "") + theatre.label);
                        return id;
                    });
            };
            theatreList(ownSlot,ownList_,own_);
            theatreList(alliedSlot,alliedList_,allied_);
            AppendList(frontend,treeSlot,hierarchy_,formation_,tree_.size(),"theatre.oob",
                [&](int index, Data& row, std::filesystem::path&) {
                    const auto& node = tree_[index];
                    auto label = std::string(static_cast<std::size_t>(std::min(12,node.depth)) * 2, ' ');
                    if (node.branch) label += collapsed_.count(node.id) ? "+ " : "- ";
                    row.Set("theatre.formation",label + node.name);
                    row.Set("theatre.type",node.type);
                    row.Set("theatre.branch",node.branch);
                    return node.id;
                });
        }
        else
        {
            const Page* page = ready ? &LedgerPage(frontend,session) : nullptr;
            const auto& title = theatre_ledger::Titles[page_];
            data.Set("ledger.title",frontend.localize ? frontend.localize(title) : std::string(title));
            data.Set("ledger.page",page_ + 1);
            data.Set("ledger.table",page_ < 22);
            data.Set("ledger.no_graph",!page || (page->headers.empty() && page->pies.empty()));
            auto context = frontend.Context(data);
            auto widgets = window_.ResolveLayout(context);
            auto labels = window_.BuildTextCommands(context);
            panelBounds_ = Find(widgets,"ledger").rect;
            Add(frontend,widgets,labels,{});
            if (page && !page->headers.empty()) AppendTable(frontend,*page);
            else { table_ = {}; if (page) AppendCharts(frontend,*page); }
        }
    }
    bool Scroll(int horizontal, int vertical, int delta)
    {
        if (!IsOpen()) return false;
        if (panel_ == Panel::Ledger)
        {
            if (Contains(panelBounds_,horizontal,vertical))
            {
                table_.Scroll(table_.bounds.x,table_.bounds.y,delta);
                return true;
            }
        }
        else if (ownList_.Scroll(horizontal,vertical,delta) || alliedList_.Scroll(horizontal,vertical,delta) ||
            hierarchy_.Scroll(horizontal,vertical,delta)) return true;
        return Contains(panelBounds_,horizontal,vertical);
    }
private:
    static bool Contains(const Rect& rect, int horizontal, int vertical)
    { return horizontal >= rect.x && vertical >= rect.y && horizontal < rect.x + rect.width && vertical < rect.y + rect.height; }
    static Rect Intersect(const Rect& left, const Rect& right)
    {
        const int horizontal = std::max(left.x,right.x), vertical = std::max(left.y,right.y);
        return {horizontal,vertical,std::max(0,std::min(left.x + left.width,right.x + right.width) - horizontal),
            std::max(0,std::min(left.y + left.height,right.y + right.height) - vertical)};
    }
    static Widget Find(const std::vector<Widget>& widgets, const char* name)
    {
        auto found = std::find_if(widgets.begin(),widgets.end(),[&](const Widget& item) {
            return item.visible && item.definition && item.definition->name == name;
        });
        return found == widgets.end() ? Widget{} : *found;
    }
    void ResetContents()
    {
        ownList_ = alliedList_ = hierarchy_ = table_ = {};
        panelBounds_ = {};
        selected_ = {};
        selectedProvince_ = {};
        collapsed_.clear();
        pages_.clear(); forces_.clear(); theatres_.clear(); own_.clear(); allied_.clear(); tree_.clear();
        forceSummary_.clear(); oobLabel_.clear(); flags_.clear();
        detailDirty_ = true;
    }
    const Forces& CountryForces(const Source& source, Id country)
    {
        auto found = forces_.find(country);
        if (found == forces_.end()) found = forces_.emplace(country,theatre_ledger::ReadForces(source,country)).first;
        return found->second;
    }
    Page& LedgerPage(PlayerFrontend& frontend, host::StandaloneSession& session)
    {
        auto found = pages_.find(page_);
        if (found != pages_.end()) return found->second;
        Source source(frontend,session,*snapshot_);
        auto& page = pages_.emplace(page_,theatre_ledger::MakePage(source,player_,page_,
            [&](Id country) -> const Forces& { return CountryForces(source,country); })).first->second;
        auto sort = sorts_.find(page_);
        if (sort != sorts_.end()) Sort(page,sort->second.first,sort->second.second);
        return page;
    }
    const std::filesystem::path& Flag(const Source& source, Id country)
    {
        auto inserted = flags_.try_emplace(country);
        if (!inserted.second || flagDirectory_.empty() || flagExtension_.empty()) return inserted.first->second;
        const auto tag = source.Tag(country);
        if (tag.size() != 3 || tag.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != std::string::npos) return inserted.first->second;
        auto path = source.ui.Interpreter().ResolveAssetPath(flagDirectory_ / (tag + flagExtension_), "Dillen-Game/presentation");
        if (std::filesystem::is_regular_file(path)) inserted.first->second = path;
        return inserted.first->second;
    }
    bool Synchronize(PlayerFrontend& frontend, host::StandaloneSession& session, Id player)
    {
        if (!session.IsReady())
        {
            if (session_ || snapshot_) ResetContents();
            session_ = nullptr; catalog_ = nullptr; snapshot_.reset(); valid_ = false;
            return false;
        }
        auto publication = session.Runtime().AcquireQuerySnapshot();
        const bool newContext = session_ != &session || catalog_ != &session.Catalog() || player_ != player ||
            (publication && snapshot_ && publication != snapshot_ && publication->Publication() <= stamp_);
        if (!newContext && publication && publication == snapshot_ && publication->Publication() == stamp_) return valid_;
        if (newContext || !publication)
        {
            ResetContents();
            if (newContext)
            {
                page_ = 0;
                sorts_.clear();
                flagDirectory_.clear(); flagExtension_.clear();
                for (const auto& asset : session.PresentationAssets())
                    if (asset.canonicalName == "dillen.presentation.player_topbar.flag")
                    {
                        const auto directory = asset.properties.find("flag_directory"), extension = asset.properties.find("flag_extension");
                        if (directory != asset.properties.end() && extension != asset.properties.end())
                        { flagDirectory_ = directory->second; flagExtension_ = extension->second; }
                        break;
                    }
            }
        }
        session_ = &session; catalog_ = &session.Catalog(); player_ = player; snapshot_ = std::move(publication);
        stamp_ = snapshot_ ? snapshot_->Publication() : 0;
        const auto* subject = snapshot_ && snapshot_->IsPublished() ? snapshot_->Entities().Find(player) : nullptr;
        valid_ = subject && subject->type == kernel::StableEntityTypeId("dillen.country");
        pages_.clear(); forces_.clear(); theatres_.clear(); own_.clear(); allied_.clear(); tree_.clear();
        forceSummary_.clear(); oobLabel_.clear(); detailDirty_ = true;
        selectedProvince_ = {};
        if (!valid_ || panel_ != Panel::Theatre) return valid_;
        Source source(frontend,session,*snapshot_);
        const auto add = [&](Id owner, std::vector<Id>& list) {
            for (const auto& entry : CountryForces(source,owner))
            {
                const auto& force = entry.second;
                if (force.kind != "theatre") continue;
                std::string label = theatre_ledger::Display(source,force);
                if (auto name = source.Country(owner); !name.empty()) label += " (" + name + ")";
                theatres_.emplace(force.id,Theatre{owner,std::move(label),Flag(source,owner)});
                list.push_back(force.id);
            }
        };
        add(player,own_);
        for (auto ally : source.Allies(player)) add(ally,allied_);
        if (!theatres_.count(selected_))
        {
            selected_ = !own_.empty() ? own_.front() : !allied_.empty() ? allied_.front() : Id{};
            collapsed_.clear(); hierarchy_.first = 0;
        }
        selectedProvince_ = SelectedHqProvince(source);
        return true;
    }
    Id SelectedHqProvince(const Source& source) const
    {
        const auto theatre = theatres_.find(selected_);
        if (theatre == theatres_.end() || theatre->second.owner != player_) return {};
        const auto region = source.Single(selected_,"dillen.force.location");
        const auto* entity = region ? source.world.Entities().Find(region) : nullptr;
        if (!entity || entity->type != kernel::StableEntityTypeId("dillen.map.region") ||
            !theatre_ledger::Yes(source.Get(region,"dillen.map.geography","has_position"))) return {};
        const auto sourceId = theatre_ledger::Number(source.Get(region,"dillen.map.geography","source_id"));
        return sourceId && *sourceId > 0 ? region : Id{};
    }
    void ReadDetail(const Source& source)
    {
        detailDirty_ = false;
        tree_.clear(); forceSummary_.clear(); oobLabel_.clear();
        const auto theatre = theatres_.find(selected_);
        if (theatre == theatres_.end()) return;
        const auto& own = CountryForces(source,theatre->second.owner);
        const auto& root = own.at(selected_);
        oobLabel_ = source.Local("OOB_LABEL");
        const std::string token = "$COUNTRY_ADJ$";
        const auto at = oobLabel_.find(token);
        if (at != std::string::npos)
        {
            const auto key = source.Tag(root.owner) + "_ADJ";
            const auto adjective = source.Local(key);
            oobLabel_.replace(at,token.size(),adjective == key ? source.Country(root.owner) : adjective);
        }
        struct Visit { Id id; int depth; bool visible; };
        std::vector<Visit> stack;
        std::set<Id> seen{selected_};
        std::map<std::string,std::size_t> types;
        bool allTyped = true;
        for (auto child = root.children.rbegin(); child != root.children.rend(); ++child) stack.push_back({*child,0,true});
        while (!stack.empty())
        {
            const auto visit = stack.back(); stack.pop_back();
            if (!seen.insert(visit.id).second) continue;
            const auto& node = own.at(visit.id);
            if (node.kind == "regiment" || node.kind == "ship" || node.kind == "wing")
            {
                if (!node.unitType.empty()) ++types[node.unitType];
                else allTyped = false;
            }
            if (visit.visible)
            {
                auto type = node.unitType.empty() ? source.Local(theatre_ledger::KindKey(node.kind)) : source.Local(node.unitType);
                tree_.push_back({node.id,theatre_ledger::Display(source,node),std::move(type),visit.depth,!node.children.empty()});
            }
            const bool show = visit.visible && !collapsed_.count(node.id);
            for (auto child = node.children.rbegin(); child != node.children.rend(); ++child)
                stack.push_back({*child,visit.depth + 1,show});
        }
        if (!allTyped) return;
        for (const auto& type : types)
        {
            if (!forceSummary_.empty()) forceSummary_ += ", ";
            forceSummary_ += std::to_string(type.second) + " " + source.Local(type.first);
        }
    }
    static void Sort(Page& page, int column, bool ascending)
    {
        if (column < 0 || static_cast<std::size_t>(column) >= page.headers.size()) return;
        std::stable_sort(page.rows.begin(),page.rows.end(),[&](const theatre_ledger::Row& left, const theatre_ledger::Row& right) {
            const auto& first = left.cells.at(column);
            const auto& second = right.cells.at(column);
            if (first.text.empty() != second.text.empty()) return !first.text.empty();
            if (first.number && second.number) return ascending ? *first.number < *second.number : *second.number < *first.number;
            return ascending ? first.text < second.text : second.text < first.text;
        });
    }
    static void Add(PlayerFrontend& frontend, std::vector<Widget>& widgets, std::vector<Text>& labels,
        const std::filesystem::path& flag, int layer = panelZ)
    {
        for (auto& widget : widgets)
        {
            if (!widget.visible || !widget.definition) continue;
            widget.zOrder += layer;
            widget.order = frontend.extraWidgets.size();
            if (widget.definition->name == "country_icon" && !flag.empty()) frontend.maskedSprites.push_back({widget,flag});
            frontend.extraWidgets.push_back(std::move(widget));
        }
        for (auto& label : labels) { label.zOrder += layer; frontend.extraText.push_back(std::move(label)); }
    }
    template<class Bind>
    static void AppendList(PlayerFrontend& frontend, const Widget& slot, List& list, const Window& window,
        std::size_t count, const std::string& listName, const Bind& bind)
    {
        if (!slot.definition || !window.Definition()) { list = {}; return; }
        Data empty;
        auto viewport = frontend.Context(empty).rootClientRect;
        list.bounds = Intersect(slot.rect,slot.hasClipRect ? Intersect(slot.clipRect,viewport) : viewport);
        if (!list.bounds.width || !list.bounds.height) return;
        const int step = std::max(1,window.Definition()->rect.height + slot.definition->spacing);
        const int inset = slot.definition->textBorderY;
        const int visible = std::max(1,(list.bounds.height - 2 * inset + slot.definition->spacing) / step);
        list.Limit(count,visible);
        for (int index = list.first; static_cast<std::size_t>(index) < count && index - list.first <= visible; ++index)
        {
            Data row;
            std::filesystem::path flag;
            auto id = bind(index,row,flag);
            auto context = frontend.Context(row);
            context.rootClientRect = slot.rect;
            context.windowOffsetX += slot.definition->textBorderX;
            context.windowOffsetY += inset + (index - list.first) * step;
            auto widgets = window.ResolveLayout(context);
            auto labels = window.BuildTextCommands(context);
            const auto clip = [&](auto& item) {
                item.listName = listName; item.listItemId = id.value; item.listIndex = index;
                item.clipRect = item.hasClipRect ? Intersect(item.clipRect,list.bounds) : list.bounds;
                item.hasClipRect = true;
            };
            for (auto& widget : widgets) { clip(widget); widget.depth += slot.depth + 1; }
            for (auto& label : labels) clip(label);
            Add(frontend,widgets,labels,flag,panelZ + 10);
        }
    }
    static void Label(PlayerFrontend& frontend, const presentation::gui::WidgetDefinition& style, const std::string& value,
        Rect cell, Rect clip, const std::string& list, int index, std::uint64_t id, const float* tint = nullptr)
    {
        if (value.empty()) return;
        Text command;
        command.definition = &style; command.font = style.font; command.fontSize = style.fontSize;
        command.text = value; command.lineSpacing = style.lineSpacing; command.rect = cell;
        command.rect.x += style.textBorderX; command.rect.y += style.textBorderY;
        command.rect.width = std::max(0,command.rect.width - 2 * style.textBorderX);
        command.clipRect = Intersect(cell,clip); command.hasClipRect = true;
        command.zOrder = panelZ + 12; command.listName = list; command.listIndex = index; command.listItemId = id;
        std::copy_n(tint ? tint : style.textColor,3,command.color);
        frontend.extraText.push_back(std::move(command));
    }
    void AppendCharts(PlayerFrontend& frontend, const Page& page)
    {
        if (page.pies.empty()) return;
        const auto& gui = frontend.Interpreter();
        const auto* title = gui.FindTemplate("pie_heading"), *legend = gui.FindTemplate("pie_text");
        const auto* headingOffset = gui.FindPosition("pie_header_offset"), *labelOffset = gui.FindPosition("pie_text_offset");
        if (!title || !legend || !headingOffset || !labelOffset) throw std::runtime_error("Missing native ledger pie text or positions");
        std::array<const presentation::gui::WidgetDefinition*,23> palette{};
        for (std::size_t index = 0; index < palette.size(); ++index)
        {
            palette[index] = gui.FindTemplate("ledger_pie_colour_" + std::to_string(index));
            if (!palette[index]) throw std::runtime_error("Missing ledger pie palette");
        }
        static constexpr const char* offsets[] = {"pie_one_offset","pie_two_offset","pie_three_offset","pie_four_offset"};
        Data empty;
        const auto context = frontend.Context(empty);
        const auto clip = Intersect(context.rootClientRect,panelBounds_);
        for (std::size_t chart = 0; chart < page.pies.size(); ++chart)
        {
            const auto* offset = gui.FindPosition(offsets[chart]);
            if (!offset) throw std::runtime_error("Missing native ledger pie offset");
            const int left = panelBounds_.x + 500 + offset->x, top = panelBounds_.y + 330 + offset->y;
            const auto& pie = page.pies[chart];
            const auto list = "ledger.pie." + std::to_string(chart);
            Label(frontend,*title,pie.title,{left + headingOffset->x,top + headingOffset->y,300,24},clip,list,-1,0);
            if (pie.slices.empty())
            {
                auto position = context;
                position.rootClientRect = {left,top,70,70};
                auto widgets = emptyPie_.ResolveLayout(position);
                auto labels = emptyPie_.BuildTextCommands(position);
                Add(frontend,widgets,labels,{},panelZ + 10);
                continue;
            }
            for (const auto& band : pie.bands)
            {
                Widget ink;
                ink.definition = palette[band.colour]; ink.rect = {left + band.left,top + band.top,band.width,1};
                ink.enabled = false; ink.zOrder = panelZ + 10; ink.order = frontend.extraWidgets.size();
                ink.hasClipRect = true; ink.clipRect = clip;
                frontend.extraWidgets.push_back(std::move(ink));
            }
            for (std::size_t index = 0; index < pie.slices.size(); ++index)
            {
                const auto& slice = pie.slices[index];
                const auto label = slice.label + " " + theatre_ledger::Cell(slice.value).text;
                Label(frontend,*legend,label,{left + labelOffset->x,top + static_cast<int>(index) * 14,240,16},
                    clip,list,static_cast<int>(index),0,palette[slice.colour]->textColor);
            }
        }
    }
    void AppendTable(PlayerFrontend& frontend, const Page& page)
    {
        const auto* heading = frontend.Interpreter().FindTemplate("TableHeaderText");
        const auto* item = frontend.Interpreter().FindTemplate("TableItemText");
        if (!heading || !item) throw std::runtime_error("Missing native ledger table text templates");
        Data empty;
        const auto context = frontend.Context(empty);
        const auto hit = Find(sortHit_.ResolveLayout(context),"column_sort");
        if (!hit.definition) throw std::runtime_error("Missing native ledger column hit target");
        const Rect content{panelBounds_.x + 66,panelBounds_.y + 139,967,35 + 30 * visibleLedgerRows};
        table_.bounds = Intersect(content,context.rootClientRect);
        table_.Limit(page.rows.size(),visibleLedgerRows);
        const std::string columnList = "ledger.columns." + std::to_string(page_);
        const std::string rowList = "ledger.rows." + std::to_string(page_);
        const int columns = static_cast<int>(page.headers.size());
        const int first = columns == 1 ? content.width : std::min(220,std::max(130,content.width / columns));
        const auto boundary = [&](int column) {
            return column == 0 ? 0 : first + (column - 1) * (content.width - first) / std::max(1,columns - 1);
        };
        for (int column = 0; column < columns; ++column)
        {
            Rect cell{content.x + boundary(column),content.y,boundary(column + 1) - boundary(column),30};
            auto button = hit;
            button.rect = cell; button.listName = columnList; button.listIndex = column;
            button.listItemId = static_cast<std::uint64_t>(column + 1); button.zOrder = panelZ + 11;
            button.clipRect = Intersect(cell,table_.bounds); button.hasClipRect = true; button.order = frontend.extraWidgets.size();
            frontend.extraWidgets.push_back(std::move(button));
            Label(frontend,*heading,page.headers[column],cell,table_.bounds,columnList,column,static_cast<std::uint64_t>(column + 1));
            for (int offset = 0; offset < visibleLedgerRows; ++offset)
            {
                int index = table_.first + offset;
                if (static_cast<std::size_t>(index) >= page.rows.size()) break;
                const auto& row = page.rows[index];
                if (static_cast<std::size_t>(column) >= row.cells.size()) continue;
                cell.y = content.y + 35 + offset * 30;
                Label(frontend,*item,row.cells[column].text,cell,table_.bounds,rowList,index,row.id.value);
            }
        }
    }
    Panel panel_ = Panel::Closed;
    Window window_, entry_, formation_, sortHit_, emptyPie_;
    host::StandaloneSession* session_ = nullptr;
    const kernel::FrozenRuntimeCatalog* catalog_ = nullptr;
    runtime::WorldQuerySnapshotHandle snapshot_;
    std::uint64_t stamp_ = 0;
    Id player_{}, selected_{}, selectedProvince_{}, pendingFocusProvince_{};
    bool valid_ = false, detailDirty_ = true;
    int page_ = 0;
    List ownList_, alliedList_, hierarchy_, table_;
    Rect panelBounds_{};
    std::filesystem::path flagDirectory_;
    std::string flagExtension_, forceSummary_, oobLabel_;
    std::map<Id,std::filesystem::path> flags_;
    std::map<Id,Forces> forces_;
    std::map<Id,Theatre> theatres_;
    std::vector<Id> own_, allied_;
    std::set<Id> collapsed_;
    std::vector<Formation> tree_;
    std::map<int,Page> pages_;
    std::map<int,std::pair<int,bool>> sorts_;
};

}
