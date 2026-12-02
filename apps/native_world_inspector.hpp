#pragma once

#include <algorithm>
#include <charconv>
#include <cctype>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "standalone_session.hpp"
#include "query_evaluator.hpp"
#include "algorithm_execution_budget.hpp"

namespace dillen::apps {

struct NativeCountryAudit
{
    std::size_t countries = 0, provinces = 0, active = 0, inactive = 0;
    std::vector<std::string> errors, gaps;

    std::string Summary() const
    {
        std::ostringstream output;
        output << "Country/province audit: countries=" << countries << " provinces=" << provinces
            << " active=" << active << " inactive=" << inactive << " errors=" << errors.size() << " gaps=" << gaps.size();
        for (std::size_t index = 0; index < std::min<std::size_t>(errors.size(), 8); ++index) output << "\nERROR " << errors[index];
        for (std::size_t index = 0; index < std::min<std::size_t>(gaps.size(), 8); ++index) output << "\nGAP " << gaps[index];
        return output.str();
    }
};

class NativeWorldInspector
{
public:
    using Value = kernel::MechanismValue;
    explicit NativeWorldInspector(const host::StandaloneSession& session) : session_(session) {}

    runtime::QueryEvaluationResult DeclaredReading(kernel::EntityId entity, const std::string& assetName,
        const std::string& queryName) const
    {
        runtime::QueryEvaluationResult failure;
        failure.status = runtime::QueryEvaluationStatus::Fault;
        failure.message = "Declared reading not found: " + assetName + "/" + queryName;
        for (const auto& asset : session_.PresentationAssets())
        {
            if (asset.canonicalName != assetName) continue;
            for (const auto& reading : asset.queries)
            {
                if (reading.name != queryName) continue;
                kernel::CompiledQueryBinding binding;
                if (!kernel::CompileQueryBinding(reading.binding, session_.Catalog(), binding, failure.message))
                    return failure;
                kernel::AlgorithmExecutionPolicy policy;
                policy.instructionBudget = 131072;
                runtime::AlgorithmExecutionBudget budget(policy);
                return runtime::EvaluateQueryBinding(binding, Query(), session_.Catalog(),
                    {kernel::QuerySubjectKind::Entity, entity.value}, budget);
            }
        }
        return failure;
    }

    std::string DeclaredReadings(kernel::EntityId entity, const std::string& assetName) const
    {
        std::string output = Name(entity) + " | " + assetName;
        for (const auto& asset : session_.PresentationAssets())
        {
            if (asset.canonicalName != assetName) continue;
            for (const auto& reading : asset.queries)
            {
                const auto result = DeclaredReading(entity, assetName, reading.name);
                output += "\n" + reading.name + "=";
                if (result && result.items.size() == 1) output += Text(&result.items.front().value);
                else output += "UNAVAILABLE: " + result.message;
            }
            return output;
        }
        return output + "\nUNAVAILABLE: content declaration missing";
    }

    const Value* Field(kernel::EntityId entity, const std::string& component, const std::string& name) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session_.Catalog().ResolveComponentFieldSlot(type, 1, name);
        const auto* record = Query().Components().Find(entity, type);
        return record && slot && slot->value < record->values.size() ? &record->values[slot->value] : nullptr;
    }

    static const Value* Member(const Value* object, const std::string& name)
    {
        const auto* members = object ? std::get_if<Value::Object>(&object->data) : nullptr;
        const auto found = members ? members->find(name) : Value::Object::const_iterator{};
        return members && found != members->end() ? &found->second : nullptr;
    }

    static std::string Text(const Value* value)
    {
        if (!value) return "missing";
        if (const auto* item = std::get_if<std::string>(&value->data)) return *item;
        if (const auto* item = std::get_if<bool>(&value->data)) return *item ? "yes" : "no";
        if (const auto* item = std::get_if<std::int64_t>(&value->data)) return std::to_string(*item);
        if (const auto* item = std::get_if<double>(&value->data)) { std::ostringstream output; output << *item; return output.str(); }
        if (const auto* item = std::get_if<kernel::MechanismReference>(&value->data)) return "ref:" + std::to_string(item->value);
        if (const auto* items = std::get_if<Value::Object>(&value->data))
        {
            std::string output = "{";
            for (const auto& item : *items) output += (output.size() > 1 ? ", " : "") + item.first + "=" + Text(&item.second);
            return output + "}";
        }
        if (const auto* items = std::get_if<Value::List>(&value->data)) return "list[" + std::to_string(items->size()) + "]";
        return "null";
    }

    std::vector<kernel::EntityId> Entities(const std::string& type) const
    {
        return Query().Entities().FindByType(kernel::StableEntityTypeId(type));
    }

    static std::string ProjectQueue(const Value* value)
    {
        const auto* items = value ? std::get_if<Value::List>(&value->data) : nullptr;
        if (!items) return "missing";
        std::string output = std::to_string(items->size()) + " [";
        for (std::size_t index = 0; index < std::min<std::size_t>(items->size(), 3); ++index)
        {
            const auto& item = (*items)[index];
            output += (index ? "; " : "") + Text(Member(&item, "id")) + ":"
                + Text(Member(&item, "key")) + "@" + Text(Member(&item, "progress"));
            if (const auto* duration = Member(&item, "duration")) output += "/" + Text(duration);
            if (const auto* state = Member(&item, "state")) output += " state=" + Text(state);
            if (const auto* remaining = Member(&item, "remaining")) output += " remaining=" + Text(remaining);
            if (const auto* site = Member(&item, "province"))
                output += " site=" + Text(site);
        }
        return output + (items->size() > 3 ? "; ...]" : "]");
    }

    kernel::EntityId Country(std::string tag) const
    {
        std::transform(tag.begin(), tag.end(), tag.begin(), [](unsigned char character) { return static_cast<char>(std::toupper(character)); });
        kernel::EntityId result;
        for (const auto entity : Entities("dillen.country"))
            if (Text(Field(entity, "dillen.country.identity", "source_tag")) == tag)
            {
                if (result) return {};
                result = entity;
            }
        return result;
    }

    kernel::EntityId Province(const std::string& identity) const
    {
        std::int64_t number = 0;
        const auto parsed = std::from_chars(identity.data(), identity.data() + identity.size(), number);
        if (parsed.ec != std::errc{} || parsed.ptr != identity.data() + identity.size() || number <= 0) return {};
        kernel::EntityId result;
        for (const auto entity : Entities("dillen.map.region"))
        {
            const auto* value = Field(entity, "dillen.map.geography", "source_id");
            if (value && *value == Value(number))
            {
                if (result) return {};
                result = entity;
            }
        }
        return result;
    }

    std::string Name(kernel::EntityId entity) const
    {
        if (!entity) return "none";
        if (const auto* tag = Field(entity, "dillen.country.identity", "source_tag")) return Text(tag);
        if (const auto* tag = Field(entity, "dillen.rebel.identity", "source_tag")) return Text(tag);
        if (const auto* faction = Field(entity, "dillen.faction.identity", "identifier")) return Text(faction);
        if (const auto* identity = Field(entity, "dillen.map.geography", "source_id")) return Text(identity);
        if (const auto* identity = Field(entity, "dillen.war.state", "key")) return Text(identity);
        if (const auto* identity = Field(entity, "dillen.force.node", "key")) return Text(identity);
        return "entity:" + std::to_string(entity.value);
    }

    std::vector<kernel::EntityId> Related(kernel::EntityId entity, const std::string& relation, bool incoming = false) const
    {
        const auto type = kernel::StableRelationTypeId(relation);
        const auto& edges = incoming ? Query().Relations().Incoming(type, entity) : Query().Relations().Outgoing(type, entity);
        std::vector<kernel::EntityId> result;
        for (const auto identity : edges)
            if (const auto* edge = Query().Relations().Find(identity)) result.push_back(incoming ? edge->source : edge->target);
        std::sort(result.begin(), result.end());
        return result;
    }

    std::string Names(const std::vector<kernel::EntityId>& entities) const
    {
        if (entities.empty()) return "none";
        std::string output;
        for (std::size_t index = 0; index < std::min<std::size_t>(entities.size(), 12); ++index)
            output += (output.empty() ? "" : ",") + Name(entities[index]);
        if (entities.size() > 12) output += ",...";
        return output;
    }

    std::vector<kernel::EntityId> MilitaryOwners(kernel::EntityId force) const
    {
        auto owners = Related(force, "dillen.country.force_node", true);
        const auto rebels = Related(force, "dillen.rebel.force_node", true);
        owners.insert(owners.end(), rebels.begin(), rebels.end());
        std::sort(owners.begin(), owners.end());
        return owners;
    }

    std::vector<kernel::EntityId> ProvinceControllers(kernel::EntityId province) const
    {
        auto controllers = Related(province, "dillen.country.controls_region", true);
        const auto rebels = Related(province, "dillen.rebel.controls_region", true);
        controllers.insert(controllers.end(), rebels.begin(), rebels.end());
        std::sort(controllers.begin(), controllers.end());
        return controllers;
    }

    std::string Origin(kernel::EntityId entity, const std::string& field) const
    {
        const auto* metadata = Field(entity, "dillen.source.initialization", "history");
        const auto* origin = Member(Member(metadata, "fields"), field);
        std::string output = Text(Member(metadata, "path"));
        if (const auto* line = Member(origin, "line")) output += ":" + Text(line);
        return output + " [" + field + "=" + Text(Member(origin, "status")) + "]";
    }

    std::string Describe(kernel::EntityId entity) const
    {
        const auto* record = Query().Entities().Find(entity);
        if (!record) return "Unknown entity";
        if (record->type == kernel::StableEntityTypeId("dillen.force.node")) return DescribeForce(entity);
        if (record->type == kernel::StableEntityTypeId("dillen.war")) return DescribeWar(entity);
        if (record->type == kernel::StableEntityTypeId("dillen.rebel"))
            return "Rebel " + Name(entity) + " | entity=" + std::to_string(entity.value)
                + "\nforces=" + std::to_string(Related(entity, "dillen.rebel.force_node").size())
                + " controlled=" + std::to_string(Related(entity, "dillen.rebel.controls_region").size());
        std::ostringstream output;
        const bool country = record->type == kernel::StableEntityTypeId("dillen.country");
        output << (country ? "Country " : "Province ") << Name(entity) << " | entity=" << entity.value
            << " | revision=" << Query().Stamp().revision;
        if (country)
        {
            output << "\nactive=" << Text(Field(entity, "dillen.country.lifecycle", "active"))
                << " exile=" << Text(Field(entity, "dillen.country.lifecycle", "government_in_exile"))
                << " owned=" << Related(entity, "dillen.country.owns_region").size()
                << " controlled=" << Related(entity, "dillen.country.controls_region").size();
            output << "\ncapital=" << Names(Related(entity, "dillen.country.capital_region"))
                << " cores=" << Related(entity, "dillen.country.core_on_region").size();
            output << "\nstockpiles=" << Text(Field(entity, "dillen.country.stockpiles", "amounts"))
                << " political=" << Text(Field(entity, "dillen.country.political_values", "values"))
                << " dissent=" << Text(Field(entity, "dillen.country.sentiment", "dissent"));
            output << "\ngovernment=" << Text(Field(entity, "dillen.country.government", "identifier"))
                << " faction=" << Names(Related(entity, "dillen.country.in_faction"));
            if (Field(entity, "dillen.country.officers", "initialized"))
                output << "\nofficers=" << Text(Field(entity, "dillen.country.officers", "status"))
                    << " initialized=" << Text(Field(entity, "dillen.country.officers", "initialized"))
                    << " pool=" << Text(Field(entity, "dillen.country.officers", "pool"))
                    << " required=" << Text(Field(entity, "dillen.country.officers", "required"))
                    << " ratio=" << Text(Field(entity, "dillen.country.officers", "ratio"))
                    << "\nofficer sources=" << Text(Field(entity, "dillen.country.officers", "sources"));
            if (Field(entity, "dillen.country.occupation_policy", "selections"))
                output << "\noccupation selections=" << Text(Field(entity, "dillen.country.occupation_policy", "selections"));
            if (const auto* updates = Field(entity, "dillen.country.daily", "day_updates"))
            {
                output << "\ndaily updates=" << Text(updates);
                const auto* count = std::get_if<std::int64_t>(&updates->data);
                if (count && *count > 0)
                    output << " IC=" << Text(Field(entity, "dillen.country.daily", "available_ic"))
                        << '/' << Text(Field(entity, "dillen.country.daily", "ic"))
                        << " leadership=" << Text(Field(entity, "dillen.country.daily", "leadership"))
                        << "\nmissing inventories=" << Text(Field(entity, "dillen.country.daily", "missing_stocks"));
                else
                    output << " (awaiting first daily update; IC and inventory audit not computed)";
                output << "\nproduction=" << ProjectQueue(Field(entity, "dillen.country.projects", "production"))
                    << "\nresearch(%)=" << ProjectQueue(Field(entity, "dillen.country.projects", "research"))
                    << "\nunselected research(%)=" << Text(Field(entity, "dillen.country.projects", "research_progress"))
                    << "\ncompleted=" << ProjectQueue(Field(entity, "dillen.country.projects", "completed"));
            }
            if (Field(entity, "dillen.country.technology", "status"))
                output << "\ntechnology=" << Text(Field(entity, "dillen.country.technology", "status"))
                    << " ready=" << Text(Field(entity, "dillen.country.technology", "catalog_ready"))
                    << " missing=" << Text(Field(entity, "dillen.country.technology", "missing"))
                    << "\neffective technology=" << Text(Field(entity, "dillen.country.technology", "scalars"))
                    << "\ntechnology sources=" << Text(Field(entity, "dillen.country.technology", "sources"));
            if (Field(entity, "dillen.country.modifier_inputs", "status"))
                output << "\nnon-tech=" << Text(Field(entity, "dillen.country.modifier_inputs", "status"))
                    << " complete=" << Text(Field(entity, "dillen.country.modifier_inputs", "complete"))
                    << "\nselected laws=" << Text(Field(entity, "dillen.country.laws", "selected"))
                    << "\nknown contributions=" << Text(Field(entity, "dillen.country.modifier_inputs", "contributions"))
                    << "\nmodifier gaps=" << Text(Field(entity, "dillen.country.modifier_inputs", "missing"))
                    << "\nunconnected sources=" << Text(Field(entity, "dillen.country.modifier_inputs", "unresolved_sources"))
                    << "\ndifficulty ready=" << Text(Field(entity, "dillen.country.modifier_inputs", "difficulty_ready"))
                    << " source=" << Text(Field(entity, "dillen.country.modifier_inputs", "difficulty_sources"))
                    << "\ndifficulty values=" << Text(Field(entity, "dillen.country.modifier_inputs", "difficulty_values"));
            for (const auto* role : {"policy", "modifier"})
            {
                const auto* value = Member(Field(entity, "dillen.country.modifier_inputs", "difficulty_sources"), role);
                const auto* reference = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
                if (reference && reference->kind == kernel::MechanismReferenceKind::StaticDefinition)
                    if (const auto* definition = session_.StaticDefinitions().Find(kernel::StaticDefinitionId{reference->value}))
                        output << "\ndifficulty " << role << '=' << definition->canonicalName
                            << " source=" << definition->source.virtualPath << ':' << definition->source.line;
            }
            const auto* profile = Field(entity, "dillen.source.static_profile", "definition");
            const auto* reference = profile ? std::get_if<kernel::MechanismReference>(&profile->data) : nullptr;
            if (reference)
                if (const auto* definition = session_.StaticDefinitions().Find(kernel::StaticDefinitionId{reference->value}))
                    output << "\nstatic=" << definition->source.virtualPath << ':' << definition->source.line;
            output << "\ninitial source: " << Origin(entity, "capital");
            if (Field(entity, "dillen.country.convoys", "status"))
                output << "\nconvoys=" << Text(Field(entity, "dillen.country.production", "convoys"))
                    << " escorts=" << Text(Field(entity, "dillen.country.production", "escorts"))
                    << " routes=" << Text(Field(entity, "dillen.country.convoys", "routes"))
                    << " status=" << Text(Field(entity, "dillen.country.convoys", "status"));
            output << "\nallies=" << Names(Related(entity, "dillen.diplomacy.alliance"))
                << " overlord=" << Names(Related(entity, "dillen.diplomacy.overlord"))
                << " subjects=" << Names(Related(entity, "dillen.diplomacy.overlord", true))
                << "\naccess into=" << Names(Related(entity, "dillen.diplomacy.military_access"))
                << " granted to=" << Names(Related(entity, "dillen.diplomacy.military_access", true));
            const auto* diplomaticHistory = Member(Field(entity, "dillen.source.initialization", "history"), "diplomacy");
            if (const auto* records = diplomaticHistory ? std::get_if<kernel::MechanismValue::List>(&diplomaticHistory->data) : nullptr)
                for (const auto& item : *records)
                    if (const auto* source = std::get_if<kernel::MechanismReference>(&item.data))
                        if (source->kind == kernel::MechanismReferenceKind::StaticDefinition)
                            if (const auto* definition = session_.StaticDefinitions().Find(kernel::StaticDefinitionId{source->value}))
                                output << "\ndiplomacy initial source=" << definition->source.virtualPath << ':' << definition->source.line;
        }
        else
        {
            output << "\nowner=" << Names(Related(entity, "dillen.country.owns_region", true))
                << " controller=" << Names(ProvinceControllers(entity))
                << " sea=" << Text(Field(entity, "dillen.map.geography", "is_sea"))
                << "\nmetric valid=" << Text(Field(entity, "dillen.map.geography", "has_position"))
                << " x=" << Text(Field(entity, "dillen.map.geography", "center_x"))
                << " y=" << Text(Field(entity, "dillen.map.geography", "center_y"))
                << " raster_bounds=" << Text(Field(entity, "dillen.map.geography", "width_pixels"))
                << "x" << Text(Field(entity, "dillen.map.geography", "height_pixels"))
                << " wrap=" << Text(Field(entity, "dillen.map.geography", "wrap_width"));
            output << "\ncores=" << Names(Related(entity, "dillen.country.core_on_region", true))
                << " capital_of=" << Names(Related(entity, "dillen.country.capital_region", true));
            output << "\nport_sea=" << Names(Related(entity, "dillen.map.port_sea"));
            output << "\nbase=" << Text(Field(entity, "dillen.map.base_values", "amounts"))
                << "\nbuildings=" << Text(Field(entity, "dillen.map.buildings", "levels"));
            output << "\ninitial source: " << Origin(entity, "owner") << " | " << Origin(entity, "controller");
            if (const auto* resource = Field(entity, "dillen.map.strategic_resource", "status"))
            {
                output << "\nstrategic deposit=" << Text(Field(entity, "dillen.map.strategic_resource", "source_key"))
                    << " status=" << Text(resource)
                    << "\nresource source=" << Origin(entity, "strategic_resource");
                if (*resource == kernel::MechanismValue("declared"))
                {
                    const auto* value = Field(entity, "dillen.map.strategic_resource", "definition");
                    const auto* reference = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
                    if (reference)
                        if (const auto* definition = session_.StaticDefinitions().Find(kernel::StaticDefinitionId{reference->value}))
                            output << "\nresource definition=" << definition->source.virtualPath << ':' << definition->source.line
                                << "\neffective availability unresolved (deposit is not a national multiplier)";
                }
            }
            if (Field(entity, "dillen.supply.province", "status"))
                output << "\nsupply=" << Text(Field(entity, "dillen.supply.province", "status"))
                    << " connected=" << Text(Field(entity, "dillen.supply.province", "connected"))
                    << " distance=" << Text(Field(entity, "dillen.supply.province", "distance"))
                    << "\ncapital alias=" << Text(Field(entity, "dillen.supply.province", "capital_alias"))
                    << " pool country=" << Text(Field(entity, "dillen.supply.province", "pool_country"))
                    << "\nlocal pool=" << Text(Field(entity, "dillen.supply.province", "amounts"))
                    << " demand=" << Text(Field(entity, "dillen.supply.province", "demand"))
                    << " missing=" << Text(Field(entity, "dillen.supply.province", "missing"));
        }
        output << "\nMissing members stay missing; source describes initialization, not later effects.";
        return output.str();
    }

    NativeCountryAudit Audit() const
    {
        NativeCountryAudit audit;
        std::set<std::string> tags, ids;
        for (const auto country : Entities("dillen.country"))
        {
            ++audit.countries;
            auto tag = Name(country);
            std::transform(tag.begin(), tag.end(), tag.begin(), [](unsigned char character) { return static_cast<char>(std::toupper(character)); });
            if (!Field(country, "dillen.country.identity", "source_tag") || !tags.insert(tag).second)
                audit.errors.push_back("country identity missing/duplicated: " + tag);
            const auto* activeValue = Field(country, "dillen.country.lifecycle", "active");
            const auto* exileValue = Field(country, "dillen.country.lifecycle", "government_in_exile");
            const auto* active = activeValue ? std::get_if<bool>(&activeValue->data) : nullptr;
            const auto* exile = exileValue ? std::get_if<bool>(&exileValue->data) : nullptr;
            const auto owned = Related(country, "dillen.country.owns_region");
            if (!active || !exile || *active != (!owned.empty() || *exile))
                audit.errors.push_back(tag + ": active != (owned or exile)");
            if (active && *active) ++audit.active; else ++audit.inactive;
            const auto capital = Related(country, "dillen.country.capital_region");
            if (capital.size() > 1) audit.errors.push_back(tag + ": multiple declared capitals");
            if (active && *active && capital.empty()) audit.gaps.push_back(tag + ": capital missing; " + Origin(country, "capital"));
            if (active && *active && capital.size() == 1 && std::find(owned.begin(), owned.end(), capital.front()) == owned.end())
                audit.gaps.push_back(tag + ": declared capital not owned; awaiting eligible relocation; " + Origin(country, "capital"));
        }
        for (const auto province : Entities("dillen.map.region"))
        {
            ++audit.provinces;
            const auto* value = Field(province, "dillen.map.geography", "source_id");
            const auto* identity = value ? std::get_if<std::int64_t>(&value->data) : nullptr;
            const auto name = Name(province);
            if (!identity || *identity <= 0 || !ids.insert(name).second) audit.errors.push_back("province identity missing/duplicated: " + name);
            const auto owners = Related(province, "dillen.country.owns_region", true);
            const auto controllers = ProvinceControllers(province);
            if (owners.size() > 1) audit.errors.push_back(name + ": multiple owners");
            if (controllers.size() > 1) audit.errors.push_back(name + ": multiple controllers");
            if (owners.empty() && !controllers.empty()) audit.gaps.push_back(name + ": controller without owner; " + Origin(province, "owner"));
            const auto cores = Related(province, "dillen.country.core_on_region", true);
            if (std::set<kernel::EntityId>(cores.begin(), cores.end()).size() != cores.size())
                audit.errors.push_back(name + ": duplicate cores");
        }
        return audit;
    }

    kernel::EntityId MilitaryEntity(const std::string& type, const std::string& identity) const
    {
        kernel::EntityId result;
        for (const auto entity : Entities(type))
            if (Name(entity) == identity || std::to_string(entity.value) == identity)
            {
                if (result) return {};
                result = entity;
            }
        return result;
    }

    bool WarActive(kernel::EntityId war) const
    {
        return !Related(war, "dillen.war.attacker").empty() && !Related(war, "dillen.war.defender").empty();
    }

    std::string DescribeWar(kernel::EntityId war) const
    {
        return "War " + Name(war) + " | entity=" + std::to_string(war.value)
            + "\nactive=" + (WarActive(war) ? "yes" : "no")
            + " | " + Text(Field(war, "dillen.war.state", "values"))
            + "\nattackers=" + Names(Related(war, "dillen.war.attacker"))
            + "\ndefenders=" + Names(Related(war, "dillen.war.defender"))
            + "\ninitial source: " + Origin(war, "name");
    }

    std::string DescribeForce(kernel::EntityId force) const
    {
        std::ostringstream output;
        const auto* values = Field(force, "dillen.force.node", "values");
        output << "Force " << std::to_string(force.value) << " | " << Text(Field(force, "dillen.force.node", "kind"))
            << "\n" << Name(force) << "\nactor=" << Names(MilitaryOwners(force))
            << " | name=" << Text(Member(values, "name"))
            << "\nparent=";
        const auto parents = Related(force, "dillen.force.parent");
        output << (parents.empty() ? "none" : std::to_string(parents.front().value))
            << " children=" << Related(force, "dillen.force.parent", true).size()
            << " location=" << Names(Related(force, "dillen.force.location"))
            << " base=" << Names(Related(force, "dillen.force.base"))
            << "\nexplicit values=" << Text(values)
            << "\nnode military fields (not formation totals): initialized=" << Text(Field(force, "dillen.force.military", "initialized"))
            << " strength=" << Text(Field(force, "dillen.force.military", "strength"))
            << " organisation=" << Text(Field(force, "dillen.force.military", "organisation"))
            << "\nstrength source=" << Text(Field(force, "dillen.force.military", "strength_source"))
            << " organisation source=" << Text(Field(force, "dillen.force.military", "organisation_source"))
            << "\npaid component subtotal=" << Text(Field(force, "dillen.force.military", "paid_attributes_status"))
            << " ready=" << Text(Field(force, "dillen.force.military", "paid_attributes_ready"))
            << "\npaid attributes (not final organisation)=" << Text(Field(force, "dillen.force.military", "paid_attributes"))
            << "\npaid effective=" << Text(Field(force, "dillen.force.military", "paid_effective_status"))
            << " ready=" << Text(Field(force, "dillen.force.military", "paid_effective_ready"))
            << "\neffective deployment attributes=" << Text(Field(force, "dillen.force.military", "paid_effective_attributes"))
            << "\npaid missing bases=" << Text(Field(force, "dillen.force.military", "paid_missing_bases"))
            << " unresolved effects=" << Text(Field(force, "dillen.force.military", "paid_unresolved_effects"))
            << "\nmovement=" << Text(Field(force, "dillen.force.movement", "status"))
            << " speed(map units/hour)=" << Text(Field(force, "dillen.force.movement", "speed"))
            << " progress=" << Text(Field(force, "dillen.force.movement", "progress"))
            << " crossed=" << Text(Field(force, "dillen.force.movement", "steps"))
            << "\nroute=" << Text(Field(force, "dillen.force.movement", "route"));
        const auto* route = Field(force, "dillen.force.movement", "route");
        const auto* legs = route ? std::get_if<Value::List>(&route->data) : nullptr;
        if (legs && !legs->empty())
        {
            const auto* province = Member(&legs->front(), "province");
            const auto* destination = province ? std::get_if<kernel::MechanismReference>(&province->data) : nullptr;
            if (destination && destination->kind == kernel::MechanismReferenceKind::Entity)
                output << " next=" << Names({kernel::EntityId{destination->value}})
                    << " edge_length=" << Text(Member(&legs->front(), "length"));
        }
        const auto* type = Member(values, "type");
        const auto* reference = type ? std::get_if<kernel::MechanismReference>(&type->data) : nullptr;
        if (reference)
            if (const auto* definition = session_.StaticDefinitions().Find(kernel::StaticDefinitionId{reference->value}))
                output << "\nunit definition=" << definition->source.virtualPath << ':' << definition->source.line;
        output << "\ninitial source: " << Origin(force, "type");
        if (Field(force, "dillen.force.transport", "profile_source"))
            output << "\ntransport profile=" << Text(Field(force, "dillen.force.transport", "profile_source"))
                << " weight_ready=" << Text(Field(force, "dillen.force.transport", "weight_ready"))
                << " capacity_ready=" << Text(Field(force, "dillen.force.transport", "capacity_ready"))
                << "\ncarrier=" << Names(Related(force, "dillen.force.carried_by"))
                << " cargo=" << Names(Related(force, "dillen.force.carried_by", true));
        if (Field(force, "dillen.supply.unit", "settled"))
            output << "\nsupply settled=" << Text(Field(force, "dillen.supply.unit", "settled"))
                << " demand=" << Text(Field(force, "dillen.supply.unit", "demand"))
                << " drawn=" << Text(Field(force, "dillen.supply.unit", "drawn"))
                << " satisfaction=" << Text(Field(force, "dillen.supply.unit", "satisfaction"));
        if (Field(force, "dillen.supply.unit", "direct_land_status"))
            output << "\ndirect land route=" << Text(Field(force, "dillen.supply.unit", "direct_land_status"))
                << " day=" << Text(Field(force, "dillen.supply.unit", "direct_land_day"))
                << "\nshared supply provinces=" << Names(Related(force, "dillen.force.location"))
                << " demand day=" << Text(Field(force, "dillen.supply.unit", "demand_day"))
                << "; arrival receipts are not private inventory";
        if (Field(force, "dillen.force.battle_history", "initialized"))
            output << "\nbattle history initialized=" << Text(Field(force, "dillen.force.battle_history", "initialized"))
                << " latest completion=" << Text(Field(force, "dillen.force.battle_history", "latest_completion_sequence"));
        if (Field(force, "dillen.force.strategic", "status"))
            output << "\nstrategic=" << Text(Field(force, "dillen.force.strategic", "status"))
                << " mission=" << Text(Field(force, "dillen.force.strategic", "mission"));
        if (Field(force, "dillen.force.intelligence", "observations"))
            output << "\nobserver intelligence=" << Text(Field(force, "dillen.force.intelligence", "observations"));
        return output.str();
    }

    std::string DescribeDefection(kernel::EntityId world) const
    {
        std::ostringstream output;
        output << "Army defection | world=" << world.value
            << "\nstatus=" << Text(Field(world, "dillen.defection.state", "status"))
            << " day=" << Text(Field(world, "dillen.defection.state", "last_day"))
            << " checks=" << Text(Field(world, "dillen.defection.state", "checks"))
            << "\ndaily receipts=" << Text(Field(world, "dillen.defection.state", "receipts"))
            << "\nShared province pools are counted once; capacity uses declared pool days and unit daily demand."
            << "\nUninitialized pools/demand are not zero; unknown route is not encirclement."
            << "\nTransfers change control only, never province ownership or national manpower.";
        return output.str();
    }

    std::string DescribeCommander(kernel::EntityId commander) const
    {
        if (!Field(commander, "dillen.commander.identity", "source_id")) return "Not a registered commander";
        std::ostringstream output;
        output << "commander=" << commander.value
            << " source_id=" << Text(Field(commander, "dillen.commander.identity", "source_id"))
            << "\ncountry=" << Names(Related(commander, "dillen.commander.country"))
            << " assignment=" << Names(Related(commander, "dillen.force.commander", true))
            << "\nlive state=" << Text(Field(commander, "dillen.commander.state", "values"));
        const auto* profile = Field(commander, "dillen.source.static_profile", "definition");
        const auto* reference = profile ? std::get_if<kernel::MechanismReference>(&profile->data) : nullptr;
        if (reference)
            if (const auto* definition = session_.StaticDefinitions().Find(kernel::StaticDefinitionId{reference->value}))
                output << "\nstatic source=" << definition->source.virtualPath << ':' << definition->source.line;
        return output.str();
    }

    NativeCountryAudit MilitaryAudit() const
    {
        NativeCountryAudit audit;
        for (const auto force : Entities("dillen.force.node"))
        {
            const auto owner = MilitaryOwners(force);
            const auto parents = Related(force, "dillen.force.parent");
            if (owner.size() != 1 || parents.size() > 1) audit.errors.push_back(Name(force) + ": ambiguous owner/parent");
            if (!parents.empty() && MilitaryOwners(parents.front()) != owner)
                audit.errors.push_back(Name(force) + ": cross-actor parent");
            const auto carriers = Related(force, "dillen.force.carried_by");
            if (carriers.size() > 1) audit.errors.push_back(Name(force) + ": multiple carriers");
            for (const auto carrier : carriers)
            {
                if (carrier == force || MilitaryOwners(carrier) != owner)
                    audit.errors.push_back(Name(force) + ": invalid carrier ownership");
                if (Related(carrier, "dillen.force.location") != Related(force, "dillen.force.location"))
                    audit.errors.push_back(Name(force) + ": cargo and carrier locations differ");
            }
            std::set<kernel::EntityId> visited{force};
            auto cursor = parents;
            while (!cursor.empty())
            {
                if (!visited.insert(cursor.front()).second) { audit.errors.push_back(Name(force) + ": hierarchy cycle"); break; }
                cursor = Related(cursor.front(), "dillen.force.parent");
            }
            for (const auto* relation : {"dillen.force.location", "dillen.force.base", "dillen.force.commander"})
                if (Related(force, relation).size() > 1) audit.errors.push_back(Name(force) + ": multiple " + relation);
            const auto* origin = Member(Member(Field(force, "dillen.source.initialization", "history"), "fields"), "type");
            if (Text(Member(origin, "status")) == "unresolved")
                audit.gaps.push_back(Name(force) + ": unresolved type=" + Text(Member(origin, "identity")) + " " + Origin(force, "type"));
        }
        for (const auto war : Entities("dillen.war"))
        {
            const auto attackers = Related(war, "dillen.war.attacker");
            const auto defenders = Related(war, "dillen.war.defender");
            for (const auto country : attackers)
                if (std::find(defenders.begin(), defenders.end(), country) != defenders.end())
                    audit.errors.push_back(Name(war) + ": country belongs to both sides: " + Name(country));
        }
        return audit;
    }

private:
    const runtime::WorldQuerySnapshot& Query() const { return session_.Runtime().Query(); }
    const host::StandaloneSession& session_;
};

}
