#pragma once

#include <locale>

#include "algorithm_execution_budget.hpp"
#include "fixed_point.hpp"

namespace dillen::apps {
namespace production_ic_detail {

inline std::string Amount(std::int64_t milli)
{
    const auto hundredths = (milli + 5) / 10;
    return std::to_string(hundredths / 100) + (hundredths % 100 < 10 ? ".0" : ".") + std::to_string(hundredths % 100);
}

inline std::string Whole(double value)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(0) << std::trunc(value);
    return stream.str();
}

inline bool Same(const ProductionIcBudget& first, const ProductionIcBudget& second)
{
    return first.shares == second.shares && first.total == second.total && first.locks == second.locks && first.aidLimit == second.aidLimit;
}

inline std::optional<std::int64_t> SupplyNeed(std::int64_t requestedMilli, std::int64_t perIcMilli, std::int64_t bonusQ15)
{
    constexpr auto scale = ProductionIcBudget::scale;
    constexpr auto maximum = std::numeric_limits<std::int64_t>::max();
    if (requestedMilli < 0 || perIcMilli < 0 || requestedMilli > maximum / scale || perIcMilli > maximum / scale
        || bonusQ15 > maximum - scale) return {};
    if (!requestedMilli || !perIcMilli || bonusQ15 <= -scale) return 0;
    const auto base = perIcMilli * scale / 1000;
    if (base > maximum / (scale + bonusQ15)) return {};
    const auto rate = base * (scale + bonusQ15) / scale;
    if (!rate) return 0;
    const auto demand = requestedMilli * scale / 1000;
    if (demand > maximum / scale) return {};
    const auto needed = demand * scale / rate;
    return needed <= maximum / 1000 ? std::optional<std::int64_t>{needed * 1000 / scale} : std::nullopt;
}

inline std::optional<double> ProjectedShare(std::int64_t share)
{
    const auto numerator = kernel::IntegerToInternal(share), divisor = kernel::IntegerToInternal(ProductionIcBudget::scale);
    if (!numerator || !divisor) return {};
    const auto divided = kernel::FixedDivide(numerator.scaled, divisor.scaled);
    double stored = 0;
    if (!divided || !kernel::InternalToStorage(divided.scaled, stored)) return {};
    return stored;
}

}

namespace production_builder_detail {

struct Column { const char* widget; const char* field; };
inline constexpr Column columns[] = {
    {"prio", "priority"}, {"str", "max_strength"}, {"org", "default_organisation"}, {"cw", "combat_width"},
    {"sa", "soft_attack"}, {"soft_a", "soft_attack"}, {"ha", "hard_attack"}, {"hard_a", "hard_attack"},
    {"piercing", "ap_attack"}, {"armored", "armor_value"}, {"aa", "air_attack"}, {"air_a", "air_attack"},
    {"def", "defensiveness"}, {"tou", "toughness"}, {"ad", "air_defence"}, {"air_d", "air_defence"},
    {"sof", "softness"}, {"speed", "maximum_speed"}, {"sup", "suppression"}, {"sc", "supply_consumption"},
    {"fc", "fuel_consumption"}, {"off", "officers"}, {"ic", "build_cost_ic"}, {"mp", "build_cost_manpower"},
    {"time", "build_time"}, {"con_a", "convoy_attack"}, {"sea_a", "sea_attack"}, {"sub_a", "sub_attack"},
    {"shore", "shore_bombardment"}, {"sea_d", "sea_defence"}, {"sur_det", "surface_detection"},
    {"air_det", "air_detection"}, {"sub_det", "sub_detection"}, {"visibi", "visibility"}, {"trans", "transport_capability"},
    {"range", "range"}, {"distance", "distance"}, {"hull", "hull"}, {"pos", "positioning"},
    {"strat_a", "strategic_attack"}, {"surf_d", "surface_defence"}
};

inline bool HasSprite(const presentation::gui::GuiInterpreter& gui, const std::string& name, int frames = 1)
{
    const auto* sprite = gui.FindSprite(name);
    std::error_code error;
    return sprite && sprite->frameCount == frames
        && std::filesystem::is_regular_file(gui.ResolveTexture(name, "Dillen-Game/presentation"), error);
}

inline double Stored(double value)
{
    const auto internal = kernel::DecimalToInternal(value);
    double stored{};
    return internal && kernel::InternalToStorage(internal.scaled, stored) ? stored : std::numeric_limits<double>::quiet_NaN();
}

inline double Multiply(double left, double right)
{
    const auto first = kernel::DecimalToInternal(left), second = kernel::DecimalToInternal(right);
    if (first && second)
    {
        const auto product = kernel::FixedMultiply(first.scaled, second.scaled);
        if (product) return static_cast<double>(product.scaled) / kernel::kDecimalInternalScale;
    }
    return std::numeric_limits<double>::quiet_NaN();
}

inline std::string Figure(std::string_view column, std::optional<double> value)
{
    if (!value) return {};
    const auto number = kernel::DecimalToInternal(*value);
    if (!number) return {};
    const auto raw = number.scaled;
    constexpr auto scale = kernel::kDecimalInternalScale;
    const bool percent = column == "sof" || column == "pos";
    const int decimals = column == "pos" ? 1 : column == "sc" || column == "fc" || column == "mp" || column == "ic"
        || column == "hull" || (column == "speed" && raw < 2 * scale && std::abs(std::remainder(*value, 1.0)) > 0.09) ? 2 : 0;
    std::int64_t divisor = scale / (percent || column == "distance" || column == "str" ? 100 : 1);
    if (column == "str" && raw / divisor >= 1000)
    {
        constexpr const char* suffixes[] = {"", "k", "M", "G"};
        auto amount = raw / divisor;
        std::size_t index = 0;
        while (amount >= 1000 && index + 1 < std::size(suffixes)) { amount /= 1000; ++index; }
        return std::to_string(amount) + suffixes[index];
    }
    for (int place = 0; place < decimals; ++place) divisor /= 10;
    const auto cut = raw / divisor;
    std::ostringstream out;
    out.imbue(std::locale::classic());
    if (decimals)
    {
        const auto factor = decimals == 1 ? 10 : 100;
        if (cut < 0 && cut / factor == 0) out << '-';
        out << cut / factor << '.' << std::setw(decimals) << std::setfill('0') << std::abs(cut % factor);
    }
    else out << cut;
    if (percent) out << '%';
    return out.str();
}

}

inline void EconomyPanels::LoadProductionDefinitions(const Interpreter& gui, const Session& session)
{
    using production_builder_detail::HasSprite;
    const auto view = session.Runtime().AcquireQuerySnapshot();
    const auto* tag = As<std::string>(Field(session, *view, player_, "dillen.country.identity", "source_tag"));
    countryTag_ = tag ? *tag : std::string{};
    for (const auto& asset : session.PresentationAssets())
        if (asset.canonicalName == "dillen.presentation.economy_panels.builder_bindings")
        {
            const auto found = asset.properties.find("historical_model_max");
            if (found == asset.properties.end()) break;
            const auto& text = found->second;
            int count{};
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), count);
            if (parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && count >= 0) defaultModelCount_ = count;
            break;
        }
    const auto unitType = kernel::StableStaticDefinitionTypeId("dillen.unit.definition");
    const auto buildingType = kernel::StableStaticDefinitionTypeId("dillen.building.definition");
    const auto techType = kernel::StableStaticDefinitionTypeId("dillen.technology.definition");
    const auto modelType = kernel::StableStaticDefinitionTypeId("dillen.technology.unit_model");
    std::map<std::string, Unit*> byKey;
    sizeCounter_ = HasSprite(gui, "GFX_counter_size", 6);
    for (const auto& definition : session.StaticDefinitions().All())
    {
        if (definition.type != unitType && definition.type != buildingType) continue;
        const auto* key = As<std::string>(Lookup(definition.fields, "source_key"));
        if (!key) continue;
        if (definition.type == buildingType)
        {
            buildings_.emplace(*key, Flag(Lookup(definition.fields, "capital"))
                && Number(Lookup(definition.fields, "local_underground")).value_or(0) <= 0
                && Number(Lookup(definition.fields, "cost")).value_or(0) > 0 && Number(Lookup(definition.fields, "time")).value_or(0) > 0);
            continue;
        }
        const auto* domain = As<std::string>(Lookup(definition.fields, "type"));
        const auto* buildable = As<bool>(Lookup(definition.fields, "is_buildable"));
        if (domain)
        {
            auto group = *key;
            if (*domain == "naval")
            {
                if (Number(Lookup(definition.fields, "carrier_size")).value_or(0) > 0) group = "carrier";
                else if (*key != "heavy_cruiser")
                {
                    if (Flag(Lookup(definition.fields, "capital"))) group = "battleship";
                    else if (!Flag(Lookup(definition.fields, "transport")) && !Flag(Lookup(definition.fields, "is_sub"))) group = "destroyer";
                }
            }
            else if (*domain == "land" && *key != "hq_brigade" && Number(Lookup(definition.fields, "combat_width")).value_or(0) > 0)
            {
                if (Number(Lookup(definition.fields, "softness")).value_or(0) < 0.5) group = "armor_brigade";
                else if (!Flag(Lookup(definition.fields, "can_paradrop")) && *key != "bergsjaeger_brigade" && *key != "marine_brigade")
                    group = "infantry_brigade";
            }
            rationGroups_.emplace(*key, std::move(group));
        }
        if (!domain || (buildable && !*buildable)) continue;
        if (const auto* tags = As<Value::List>(Lookup(definition.fields, "usable_by")); tags && !tags->empty()
            && std::none_of(tags->begin(), tags->end(), [&](const auto& entry) {
                const auto* allowed = As<std::string>(&entry);
                return allowed && *allowed == countryTag_;
            })) continue;
        auto& unit = units_[definition.id.value];
        unit.key = *key;
        unit.domain = *domain;
        unit.definition = &definition;
        byKey[*key] = &unit;
        if (HasSprite(gui, "GFX_counter_" + *key)) unit.counter = "GFX_counter_" + *key;
        if (const auto* practical = As<std::string>(Lookup(definition.fields, "on_completion")))
        {
            unit.practical = *practical;
            if (HasSprite(gui, "icon_" + *practical)) unit.practicalIcon = "icon_" + *practical;
        }
        if (const auto* group = As<std::string>(Lookup(definition.fields, "unit_group")); group && *domain == "land")
        {
            constexpr const char* groups[] = {"infantry_unit_type", "armor_unit_type", "artillery_unit_type", "direct_fire_unit_type", "support_unit_type"};
            for (std::size_t index = 0; index < std::size(groups); ++index)
                if (*group == groups[index])
                {
                    const auto button = "GFX_brigade_listbutton" + std::to_string(index + 1);
                    if (HasSprite(gui, button)) unit.button = button;
                }
        }
    }
    for (const auto& definition : session.StaticDefinitions().All())
    {
        if (definition.type == techType)
        {
            const auto* key = As<std::string>(Lookup(definition.fields, "source_key"));
            if (!key) continue;
            for (const auto& [field, value] : definition.fields)
                if (const auto unit = byKey.find(field); unit != byKey.end() && As<Value::List>(&value))
                    unit->second->technologies.push_back(&definition);
            if (const auto* activates = As<Value::List>(Lookup(definition.fields, "activate_unit")))
                for (const auto& entry : *activates)
                    if (const auto* name = As<std::string>(&entry))
                        if (const auto found = byKey.find(*name); found != byKey.end()) found->second->activators.push_back(*key);
        }
        else if (definition.type == modelType)
        {
            const auto* owner = As<std::string>(Lookup(definition.fields, "country_tag"));
            const auto* key = As<std::string>(Lookup(definition.fields, "unit_key"));
            const auto* index = As<std::int64_t>(Lookup(definition.fields, "model"));
            const auto* parts = As<Value::List>(Lookup(definition.fields, "components"));
            if (!owner || *owner != countryTag_ || !key || !index || *index < 0 || *index >= std::numeric_limits<int>::max()
                || !parts || !byKey.count(*key)) continue;
            auto& levels = byKey.at(*key)->models[static_cast<int>(*index)];
            for (const auto& part : *parts)
            {
                const auto* technology = As<std::string>(Member(&part, "technology"));
                const auto* level = As<std::int64_t>(Member(&part, "level"));
                if (technology && level) levels.emplace(*technology, *level);
            }
        }
    }
    for (auto& [key, group] : rationGroups_) if (!rationGroups_.count(group)) group = key;
    for (auto& [id, unit] : units_)
        std::sort(unit.technologies.begin(), unit.technologies.end(), [](const auto* first, const auto* second) {
            return std::tie(first->source.virtualPath, first->source.line, first->source.column, first->canonicalName)
                < std::tie(second->source.virtualPath, second->source.line, second->source.column, second->canonicalName);
        });
}

inline EconomyPanels::DesignFigures EconomyPanels::ReadFigures(const Unit& unit) const
{
    DesignFigures result;
    for (const auto& [field, value] : unit.definition->fields)
        if (const auto base = Number(&value)) result.stats.emplace(field, *base);
    const auto* levels = Field(*session_, *designSnapshot_, player_, "dillen.country.projects", "levels");
    for (const auto* technology : unit.technologies)
    {
        const auto& key = *As<std::string>(Lookup(technology->fields, "source_key"));
        const auto* level = As<std::int64_t>(Member(levels, key));
        for (const auto& block : *As<Value::List>(Lookup(technology->fields, unit.key)))
            if (const auto* fields = As<Value::Object>(&block))
                for (const auto& [field, delta] : *fields)
                {
                    const auto stat = result.stats.find(field);
                    const auto change = Number(&delta);
                    if (stat == result.stats.end() || !change || !*change) continue;
                    if (!level || *level < 0) result.stats.erase(stat);
                    else stat->second += production_builder_detail::Multiply(*change, static_cast<double>(*level));
                }
    }
    if (catalogReady_)
        PriceDesign(result, unit, Field(*session_, *designSnapshot_, player_, "dillen.country.technology", "unit_costs"),
            Member(Field(*session_, *designSnapshot_, player_, "dillen.country.political_values", "values"), "production_modifier_fields"));
    return result;
}

inline std::optional<double> EconomyPanels::DesignEfficiency() const
{
    const auto& session = *session_;
    const auto& snapshot = *designSnapshot_;
    const auto field = [&](Country owner, const char* component, const char* key) {
        return Field(session, snapshot, owner, component, key);
    };
    const auto* permanent = As<Value::Object>(field(player_, "dillen.country.modifiers", "permanent"));
    const auto* timed = As<Value::Object>(field(player_, "dillen.country.modifiers", "timed"));
    if (!permanent || !timed) return {};
    double total = 0;
    const auto addEvent = [&](const Value* value) {
        const auto* ref = As<kernel::MechanismReference>(value);
        if (!ref || ref->type != kernel::StableStaticDefinitionTypeId("dillen.event_modifier.definition").value) return false;
        const auto* definition = session.StaticDefinitions().Resolve(*ref);
        if (!definition) return false;
        total += Number(Lookup(definition->fields, "industrial_efficiency")).value_or(0);
        return true;
    };
    for (const auto& [key, value] : *permanent) if (!addEvent(&value)) return {};
    if (!timed->empty())
    {
        const auto& worlds = snapshot.Entities().FindByType(kernel::StableEntityTypeId("dillen.world.state"));
        if (worlds.size() != 1) return {};
        const auto clock = [&](const char* name) { return field(worlds.front(), "dillen.world.clock", name); };
        const auto* origin = As<std::int64_t>(clock("origin_units"));
        const auto* anchor = As<std::int64_t>(clock("origin_tick"));
        const auto* reference = As<kernel::MechanismReference>(clock("calendar"));
        const auto* calendar = reference ? session.StaticDefinitions().Resolve(*reference) : nullptr;
        const auto* perTick = calendar ? As<std::int64_t>(Lookup(calendar->fields, "units_per_tick")) : nullptr;
        if (!Flag(clock("initialized")) || !origin || *origin < 0 || !anchor || *anchor < 0 || !perTick || *perTick <= 0
            || snapshot.Tick() < static_cast<std::uint64_t>(*anchor)) return {};
        const auto elapsed = snapshot.Tick() - static_cast<std::uint64_t>(*anchor);
        if (elapsed > static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max() - *origin) / *perTick)) return {};
        const auto now = *origin + static_cast<std::int64_t>(elapsed) * *perTick;
        for (const auto& [key, value] : *timed)
        {
            const auto* expires = As<std::int64_t>(Member(&value, "expires_units"));
            if (!expires || (*expires >= now && !addEvent(Member(&value, "definition")))) return {};
        }
    }
    const auto ministers = kernel::StableStaticDefinitionTypeId("dillen.person.minister_definition");
    const auto traits = kernel::StableStaticDefinitionTypeId("dillen.minister_type.definition");
    for (const char* office : {"head_of_state", "head_of_government", "foreign_minister", "armament_minister",
        "minister_of_security", "minister_of_intelligence", "chief_of_staff", "chief_of_army", "chief_of_navy", "chief_of_air"})
    {
        const auto relation = kernel::StableRelationTypeId(std::string("dillen.country.") + office);
        for (const auto edgeId : snapshot.Relations().Outgoing(relation, player_))
        {
            const auto* edge = snapshot.Relations().Find(edgeId);
            const auto* person = edge ? As<std::int64_t>(field(edge->target, "dillen.person.identity", "source_id")) : nullptr;
            if (!person) return {};
            const auto* record = session.StaticDefinitions().Find(ministers, "dillen.minister." + std::to_string(*person));
            const auto* type = record ? As<std::string>(Lookup(record->fields, office)) : nullptr;
            const auto* trait = type ? session.StaticDefinitions().Find(traits, "dillen.minister_type." + *type) : nullptr;
            if (trait) total += Number(Lookup(trait->fields, "industrial_efficiency")).value_or(0);
        }
    }
    return production_builder_detail::Stored(total);
}

inline void EconomyPanels::PriceDesign(DesignFigures& quote, const Unit& unit, const Value* costs, const Value* modifiers) const
{
    using namespace production_builder_detail;
    if (!As<Value::Object>(costs)) return;
    const auto* ownCosts = Member(costs, unit.key);
    const auto base = [&](const char* key) { return Number(Lookup(unit.definition->fields, key)); };
    const auto modifier = [&](const char* key) { return Number(Member(Member(modifiers, key), "total")); };
    const auto reserve = reserve_ ? modifier("reserves_penalty_size") : std::optional<double>{0};
    if (const auto men = base("build_cost_manpower"); men && reserve)
    {
        const auto cost = Stored(std::floor(Multiply(Multiply(*men,
            std::max(0.05, 1.0 + Number(Member(ownCosts, "manpower")).value_or(0) + *reserve)), 1000)) / 1000);
        if (std::isfinite(cost) && cost >= 0) quote.manpower = cost;
    }
    const auto* knowledge = Field(*session_, *designSnapshot_, player_, "dillen.country.projects", "knowledge");
    const auto practical = Number(Member(knowledge, unit.practical));
    if (!practical || !designEfficiency_) return;
    const auto delta = std::max(0.0, *practical) - 5.0;
    double adjusted = delta;
    if (delta > 1)
    {
        const auto internal = kernel::DecimalToInternal(delta);
        if (!internal) return;
        const auto root = kernel::FixedSquareRoot(internal.scaled);
        if (!root) return;
        adjusted = static_cast<double>(root.scaled) / kernel::kDecimalInternalScale;
    }
    const auto discount = Stored(std::min(0.99, Stored(Multiply(adjusted, delta < 0 ? 0.1 : 0.05)) + *designEfficiency_));
    const auto* levels = Field(*session_, *designSnapshot_, player_, "dillen.country.projects", "levels");
    double levelSum = 0;
    for (const auto* technology : unit.technologies)
    {
        const auto* level = As<std::int64_t>(Member(levels, *As<std::string>(Lookup(technology->fields, "source_key"))));
        if (!level || *level < 0) return;
        levelSum += static_cast<double>(*level);
    }
    const auto factor = 1.0 + Multiply(levelSum, 0.01) - discount;
    if (const auto industrial = base("build_cost_ic"); industrial && reserve)
    {
        auto price = Stored(Multiply(*industrial, factor + Number(Member(ownCosts, "ic")).value_or(0)));
        if (reserve_) price = Stored(std::trunc(Multiply(Multiply(price, 1000), 1 + *reserve)) / 1000);
        if (std::isfinite(price) && price >= 0) quote.ic = price;
    }
    const auto days = base("build_time");
    const auto recruit = modifier("unit_recruitment_time");
    const auto speed = modifier(Flag(Lookup(unit.definition->fields, "is_rocket")) ? "rocket_build_speed"
        : Flag(Lookup(unit.definition->fields, "is_armor")) ? "tank_build_speed" : (unit.domain + "_build_speed").c_str());
    if (days && recruit && speed)
    {
        const auto adjustedTime = Multiply(1 + *speed, factor + *recruit + Number(Member(ownCosts, "time")).value_or(0));
        const auto duration = std::floor(Multiply(*days, std::max(0.05, std::floor(Multiply(adjustedTime, 1000)) / 1000)));
        if (std::isfinite(duration) && duration > 0) quote.days = duration;
    }
}

inline void EconomyPanels::ReadBuildLimits()
{
    buildLimits_.clear();
    for (const auto& [id, unit] : units_)
        if (unit.domain == builder_ && (Number(Lookup(unit.definition->fields, "minimum_of_type")).value_or(0) > 0
            || Number(Lookup(unit.definition->fields, "max_percentage_of_type")).value_or(0) > 0)) buildLimits_.emplace(unit.key, 0);
    if (buildLimits_.empty()) return;
    std::map<std::string, std::int64_t> owned, grouped;
    const auto field = [&](Country owner, const char* component, const char* key) {
        return Field(*session_, *designSnapshot_, owner, component, key);
    };
    for (const auto id : designSnapshot_->Relations().Outgoing(kernel::StableRelationTypeId("dillen.country.force_node"), player_))
    {
        const auto* edge = designSnapshot_->Relations().Find(id);
        const auto* kind = edge ? As<std::string>(field(edge->target, "dillen.force.node", "kind")) : nullptr;
        if (!kind) return;
        if (*kind != "regiment" && *kind != "wing" && *kind != "ship") continue;
        const auto* ref = As<kernel::MechanismReference>(Member(field(edge->target, "dillen.force.node", "values"), "type"));
        const auto* definition = ref ? session_->StaticDefinitions().Resolve(*ref) : nullptr;
        const auto* key = definition ? As<std::string>(Lookup(definition->fields, "source_key")) : nullptr;
        if (!key || !rationGroups_.count(*key)) return;
        ++owned[*key];
        ++grouped[rationGroups_.at(*key)];
    }
    for (const auto* name : {"production", "completed"})
    {
        const auto* projects = As<Value::List>(field(player_, "dillen.country.projects", name));
        if (!projects) return;
        for (const auto& project : *projects)
        {
            const auto* kind = As<std::string>(Member(&project, "kind"));
            if (!kind || *kind != "military") continue;
            const auto* state = As<std::string>(Member(&project, "state"));
            if (std::string_view(name) == "completed" && (!state || *state != "ready_military")) continue;
            const auto* count = As<std::int64_t>(Member(&project, "remaining"));
            const auto* parts = As<Value::List>(Member(&project, "parts"));
            if (!count || *count < 0 || !parts || parts->empty()) return;
            for (const auto& part : *parts)
            {
                const auto* key = As<std::string>(Member(&part, "key"));
                if (!key || *count > std::numeric_limits<std::int64_t>::max() - owned[*key]) return;
                owned[*key] += *count;
            }
        }
    }
    for (const auto& [id, unit] : units_)
        if (auto limit = buildLimits_.find(unit.key); limit != buildLimits_.end())
        {
            const auto floor = Number(Lookup(unit.definition->fields, "minimum_of_type")).value_or(0);
            const auto share = Number(Lookup(unit.definition->fields, "max_percentage_of_type")).value_or(0);
            const auto cap = std::floor(std::max(floor, production_builder_detail::Multiply(share,
                static_cast<double>(grouped[rationGroups_.at(unit.key)]))));
            if (cap >= 0 && cap < static_cast<double>(std::numeric_limits<std::int64_t>::max()))
                limit->second = std::max<std::int64_t>(0, static_cast<std::int64_t>(cap) - owned[unit.key]);
        }
}

inline void EconomyPanels::SortChoices()
{
    const char* field = "priority";
    for (const auto& column : production_builder_detail::columns)
        if (sortColumn_ == column.widget) field = column.field;
    std::sort(choices_.begin(), choices_.end(), [&](const Project& first, const Project& second) {
        const auto& left = figures_.at(first.id).stats;
        const auto& right = figures_.at(second.id).stats;
        const auto firstValue = left.find(field), secondValue = right.find(field);
        if ((firstValue != left.end()) != (secondValue != right.end())) return firstValue != left.end();
        if (firstValue != left.end() && firstValue->second != secondValue->second)
            return sortAscending_ ? firstValue->second < secondValue->second : firstValue->second > secondValue->second;
        const auto& firstSource = units_.at(first.id).definition->source;
        const auto& secondSource = units_.at(second.id).definition->source;
        return std::tie(firstSource.virtualPath, firstSource.line, first.id)
            < std::tie(secondSource.virtualPath, secondSource.line, second.id);
    });
}

inline void EconomyPanels::SetChoices(const PlayerFrontend& frontend)
{
    using namespace production_builder_detail;
    choices_.clear();
    figures_.clear();
    designEfficiency_ = DesignEfficiency();
    ReadBuildLimits();
    const auto* levels = Field(*session_, *designSnapshot_, player_, "dillen.country.projects", "levels");
    for (const auto& column : columns) root_.Set(std::string("builder.sort_") + column.widget, false);
    for (const auto& [id, unit] : units_)
    {
        if (unit.domain != builder_) continue;
        const bool unlocked = catalogReady_ ? Flag(Member(&activeUnits_, unit.key))
            : std::any_of(unit.activators.begin(), unit.activators.end(), [&](const auto& key) {
                const auto* level = As<std::int64_t>(Member(levels, key));
                return level && *level > 0;
            });
        const auto* active = As<bool>(Lookup(unit.definition->fields, "active"));
        if ((!unlocked && active && !*active) || (buildLimits_.count(unit.key) && !buildLimits_.at(unit.key))) continue;
        auto& figures = figures_[id] = ReadFigures(unit);
        Project choice{id, unit.key, {}};
        auto& data = choice.data;
        data.Set("economy.name", Local(frontend, unit.key));
        data.Set("builder.pick", true);
        data.Set("builder.has_counter", !unit.counter.empty());
        data.Set("builder.counter", unit.counter);
        data.Set("builder.has_size", sizeCounter_ && !unit.counter.empty());
        data.Set("builder.size_frame", 1);
        data.Set("builder.button", unit.button);
        for (const auto& column : columns)
        {
            const auto found = figures.stats.find(column.field);
            const std::string widget = column.widget;
            if (found != figures.stats.end()) root_.Set("builder.sort_" + widget, true);
            const auto number = widget == "mp" ? figures.manpower : widget == "ic" ? figures.ic : widget == "time" ? figures.days
                : found != figures.stats.end() ? std::optional<double>{found->second} : std::nullopt;
            data.Set("builder.col." + widget, Figure(widget, number));
        }
        choices_.push_back(std::move(choice));
    }
    SortChoices();
    if (!Row(choices_, unit_)) { unit_ = 0; equipmentScroll_ = {}; }
    SetDesign(frontend);
}

inline std::optional<double> EconomyPanels::PreviewOrder(const Unit& unit)
{
    if (!session_ || !designSnapshot_ || !root_.ResolveBool("economy.producer")) return {};
    const auto& entry = ResolveCommand(*session_, {"game.production", reserve_ ? "queue_reserve" : "queue_unit"},
        unit.key, std::to_string(serial_));
    const auto& transaction = entry.transaction;
    if (!entry.issue.empty() || !transaction.resolved || !transaction.Precondition().resolved || !transaction.effects.resolved
        || transaction.catalogFingerprint != session_->Catalog().Fingerprint()) return {};
    const auto arguments = Arguments(player_, transaction.effects.subject.roles.size());
    runtime::AlgorithmExecutionBudget budget(Policy());
    runtime::SemanticQueryContext query{*designSnapshot_, designSnapshot_->Mechanisms(), session_->Catalog(), budget};
    query.subject = arguments.subject;
    query.roles = arguments.roles;
    if (!Matched(runtime::EvaluateSemanticPredicate(transaction.Precondition(), query))) return {};
    const auto proposed = runtime::LowerSemanticContextEffects(transaction.effects, {session_->World(), session_->Catalog(),
        budget, designSnapshot_->Tick(), arguments.subject, arguments.roles});
    if (!proposed) return {};
    const auto projected = [&](const char* component, const char* field) -> const Value* {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session_->Catalog().ResolveComponentFieldSlot(type, 1, field);
        if (!slot) return nullptr;
        for (auto iterator = proposed.commands.rbegin(); iterator != proposed.commands.rend(); ++iterator)
        {
            const auto* write = std::get_if<kernel::ComponentSetFieldCommand>(&iterator->payload);
            if (write && write->owner == player_ && write->component == type && write->field == *slot) return &write->value.Read();
        }
        return designSnapshot_->Components().FindField(player_, type, *slot);
    };
    const auto* previous = As<Value::List>(Field(*session_, *designSnapshot_, player_, "dillen.country.projects", "production"));
    const auto* next = As<Value::List>(projected("dillen.country.projects", "production"));
    if (!previous || !next || next->size() != previous->size() + 1) return {};
    const auto* line = &next->back();
    const auto* key = As<std::string>(Member(line, "key"));
    const auto* kind = As<std::string>(Member(line, "kind"));
    const auto* remaining = As<std::int64_t>(Member(line, "remaining"));
    const auto* reserve = As<bool>(Member(line, "reserve"));
    const auto manpower = Number(Member(line, "manpower"));
    if (!key || *key != unit.key || !kind || *kind != "military" || !remaining || *remaining != serial_
        || !reserve || *reserve != reserve_ || !manpower || *manpower < 0) return {};
    PriceDesign(figures_.at(unit_), unit, projected("dillen.country.technology", "unit_costs"),
        Member(projected("dillen.country.political_values", "values"), "production_modifier_fields"));
    return manpower;
}

inline void EconomyPanels::SetModel(const PlayerFrontend& frontend, const Unit& unit)
{
    const auto* levels = Field(*session_, *designSnapshot_, player_, "dillen.country.projects", "levels");
    struct Component { std::string key; std::int64_t level; bool change, defaultZero; };
    std::vector<Component> components;
    std::string equipmentText;
    bool complete = As<Value::Object>(levels) != nullptr;
    for (const auto* technology : unit.technologies)
    {
        const auto& fields = technology->fields;
        const auto& key = *As<std::string>(Lookup(fields, "source_key"));
        const auto* level = As<std::int64_t>(Member(levels, key));
        if (!level || *level < 0) { complete = false; continue; }
        const auto* change = As<bool>(Lookup(fields, "change"));
        const auto additional = Number(Lookup(fields, "additional_offset"));
        const auto* allow = As<Value::List>(Lookup(fields, "allow"));
        const bool single = additional && *additional == 0;
        components.push_back({key, *level, !change || *change, single && allow && std::any_of(allow->begin(), allow->end(), [](const Value& clause) {
            const auto* object = As<Value::Object>(&clause);
            return object && !object->empty();
        })});
        const auto title = Local(frontend, key);
        if (title.empty()) continue;
        std::string levelName;
        if (!*level || (builder_ == "land" && single)) levelName = Local(frontend, *level ? "YES" : "NO");
        else
        {
            const auto suffix = key + "_" + std::to_string(*level);
            if (builder_ != "air" && !countryTag_.empty()) levelName = Local(frontend, countryTag_ + "_" + suffix);
            if (levelName.empty()) levelName = Local(frontend, suffix);
            if (levelName.empty())
            {
                const auto first = Number(Lookup(fields, *level == 1 ? "start_year" : "first_offset"));
                if (first && *first > 0 && (*level == 1 || additional))
                {
                    const auto year = *first + (*level == 1 ? 0 : (*level - 2) * *additional);
                    const auto model = Local(frontend, "MODEL_TAG");
                    if (!model.empty()) levelName = model + " " + Format(year);
                }
            }
        }
        if (levelName.empty()) continue;
        const auto line = title + " : " + levelName;
        if (builder_ == "land")
        {
            if (!equipmentText.empty()) equipmentText += '\n';
            equipmentText += line;
        }
        else
        {
            Project row{technology->id.value, key, {}};
            row.data.Set("builder.component", title);
            row.data.Set("builder.level", levelName);
            row.data.Set("builder.equipment", line);
            equipment_.push_back(std::move(row));
        }
    }
    root_.Set("economy.unit_desc", equipmentText);
    int nearest = -1, exact = -1;
    if (complete)
    {
        const int count = unit.models.empty() ? defaultModelCount_ : std::max(defaultModelCount_, unit.models.rbegin()->first + 1);
        long double least = std::numeric_limits<long double>::infinity();
        for (int model = 0; model < count; ++model)
        {
            long double distance = 0;
            bool matches = true;
            const auto listed = unit.models.find(model);
            for (const auto& part : components)
            {
                std::int64_t wanted = part.defaultZero ? 0 : model;
                if (listed != unit.models.end())
                {
                    const auto found = listed->second.find(part.key);
                    if (found == listed->second.end()) { matches = false; continue; }
                    wanted = found->second;
                }
                if (part.change && wanted != part.level)
                { matches = false; distance += std::abs(static_cast<long double>(part.level) - wanted); }
            }
            if (matches && exact < 0) exact = model;
            if (distance < least) { least = distance; nearest = model; }
        }
    }
    auto label = Local(frontend, unit.key);
    std::vector<std::string> photos;
    if (nearest >= 0)
    {
        const auto suffix = unit.key + "_" + std::to_string(nearest);
        auto model = countryTag_.empty() ? std::string{} : Local(frontend, countryTag_ + "_" + suffix);
        if (model.empty()) model = Local(frontend, suffix);
        if (model.empty() && !label.empty() && nearest < 3999)
        {
            static constexpr std::pair<int, const char*> roman[] = {{1000,"M"},{900,"CM"},{500,"D"},{400,"CD"},
                {100,"C"},{90,"XC"},{50,"L"},{40,"XL"},{10,"X"},{9,"IX"},{5,"V"},{4,"IV"},{1,"I"}};
            int number = nearest + 1;
            model = label + " (";
            for (const auto& [value, digits] : roman)
                while (number >= value) { model += digits; number -= value; }
            model += ")";
        }
        if (!model.empty()) label = "(" + model + (nearest == exact ? ")" : "+*)");
        if (!countryTag_.empty()) photos.push_back(countryTag_ + "_" + suffix);
        photos.push_back(suffix);
    }
    root_.Set("economy.unit_name", label);
    photos.push_back(unit.key + "_0");
    for (const auto& photo : photos)
    {
        auto path = frontend.Interpreter().ResolveAssetPath(std::filesystem::path("gfx/models") / (photo + ".tga"), "Dillen-Game/presentation");
        std::error_code error;
        if (std::filesystem::is_regular_file(path, error)) { designPhoto_ = std::move(path); break; }
    }
    root_.Set("builder.has_photo", !designPhoto_.empty());
}

inline void EconomyPanels::SetDesign(const PlayerFrontend& frontend)
{
    using production_builder_detail::Figure;
    equipment_.clear();
    designPhoto_.clear();
    root_.Set("economy.serial", serial_);
    root_.Set("economy.serial_multiple", serial_ > 1);
    root_.Set("builder.serial_less_than_limit", serial_ < 99);
    root_.Set("builder.parallel", 1);
    for (const char* key : {"economy.can_order", "builder.has_photo", "builder.has_practical", "builder.has_impact",
            "builder.green", "builder.orange", "builder.red"}) root_.Set(key, false);
    for (const char* key : {"economy.unit_name", "economy.unit_desc", "builder.impact", "builder.total_mp",
            "builder.ic", "builder.duration"}) root_.Set(key, "");
    const auto found = std::find_if(choices_.begin(), choices_.end(), [&](const Project& row) { return row.id == unit_; });
    if (found == choices_.end()) return;
    const auto& unit = units_.at(unit_);
    SetModel(frontend, unit);
    auto& figures = figures_.at(unit_);
    const auto key = std::make_tuple(unit_, reserve_, serial_);
    auto cached = previews_.find(key);
    if (cached == previews_.end())
    {
        if (previews_.size() >= commandCapacity_) previews_.clear();
        const auto paid = PreviewOrder(unit);
        cached = previews_.emplace(key, OrderPreview{paid, figures.ic, figures.days}).first;
    }
    const auto paid = cached->second.manpower;
    if (paid)
    {
        figures.manpower = paid;
        figures.ic = cached->second.ic;
        figures.days = cached->second.days;
    }
    const auto available = Number(&manpower_);
    const auto limit = buildLimits_.find(unit.key);
    root_.Set("economy.can_order", (limit == buildLimits_.end() || serial_ <= limit->second)
        && paid && available && *available >= production_builder_detail::Stored(*paid * serial_));
    if (figures.manpower) root_.Set("builder.total_mp", Figure("mp", *figures.manpower * serial_));
    root_.Set("builder.ic", Figure("ic", figures.ic));
    found->data.Set("builder.col.ic", Figure("ic", figures.ic));
    found->data.Set("builder.col.mp", Figure("mp", figures.manpower));
    found->data.Set("builder.col.time", Figure("time", figures.days));
    if (figures.days)
    {
        const auto days = *figures.days * serial_;
        const auto period = Local(frontend, days > 365 ? "MONTHS" : "DAYS");
        if (!period.empty()) root_.Set("builder.duration", Figure("time", days > 365 ? std::floor(days / 30) : days) + " " + period);
    }
    if (figures.ic && ic_.knownCapacity && ic_.knownShares && ic_.needs[2])
    {
        const auto spare = ic_.budget.amounts[2] - *ic_.needs[2];
        if (const auto milli = ProductionIcBudget::Milli(*figures.ic))
            root_.Set(spare >= *milli ? "builder.green" : spare > 0 ? "builder.orange" : "builder.red", true);
    }
    if (const auto impact = figures.stats.find("completion_size"); !unit.practical.empty() && impact != figures.stats.end())
    {
        root_.Set("builder.impact", (impact->second >= 0 ? "+" : "") + Format(impact->second));
        root_.Set("builder.has_impact", true);
    }
    root_.Set("builder.practical", unit.practicalIcon);
    root_.Set("builder.has_practical", !unit.practicalIcon.empty());
}

inline void EconomyPanels::ReadProductionIc(const Session& session, const Snapshot& snapshot, bool producer)
{
    using Budget = ProductionIcBudget;
    const auto field = [&](const char* component, const char* name) { return Field(session, snapshot, player_, component, name); };
    const auto integer = [&](const Value* object, const std::string& key) { return As<std::int64_t>(Member(object, key)); };
    const auto* live = field("dillen.country.supply", "allocation");
    const auto* initial = field("dillen.country.startup_supplies", "allocation");
    const auto* edited = Member(live, "ic_budget");
    const auto* stock = field("dillen.country.stockpiles", "amounts");
    const auto* queue = As<Value::List>(field("dillen.country.projects", "production"));
    const auto* readings = field("dillen.country.daily", "economy_readings");
    const auto* day = integer(readings, "day");
    const auto* liveDay = integer(live, "day");
    const auto* source = As<std::string>(Member(initial, "source"));
    const auto* seedStamp = integer(initial, "valid_at_units");
    const auto& worlds = snapshot.Entities().FindByType(kernel::StableEntityTypeId("dillen.world.state"));
    const auto clock = [&](const char* name) -> const Value* {
        return worlds.size() == 1 ? Field(session, snapshot, worlds.front(), "dillen.world.clock", name) : nullptr;
    };
    const auto* origin = As<std::int64_t>(clock("origin_units"));
    const auto* originTick = As<std::int64_t>(clock("origin_tick"));
    const auto* reference = As<kernel::MechanismReference>(clock("calendar"));
    const auto* calendar = reference && reference->kind == kernel::MechanismReferenceKind::StaticDefinition
        ? session.StaticDefinitions().Find(kernel::StaticDefinitionId{reference->value}) : nullptr;
    const auto* perDay = calendar ? As<std::int64_t>(Lookup(calendar->fields, "units_per_day")) : nullptr;
    const auto* perTick = calendar ? As<std::int64_t>(Lookup(calendar->fields, "units_per_tick")) : nullptr;
    std::optional<std::int64_t> today;
    if (Flag(clock("initialized")) && origin && *origin >= 0 && originTick && *originTick >= 0
        && perDay && *perDay > 0 && perTick && *perTick > 0 && snapshot.Tick() >= static_cast<std::uint64_t>(*originTick))
    {
        const auto elapsed = snapshot.Tick() - static_cast<std::uint64_t>(*originTick);
        if (elapsed <= static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max() - *origin) / *perTick))
            today = (*origin + static_cast<std::int64_t>(elapsed) * *perTick) / *perDay;
    }
    const bool fresh = today && day && *day == *today;
    const bool seed = source && *source == "native_0065B50A_to_0065B620" && origin && seedStamp && *origin == *seedStamp;
    ic_ = {};
    const auto ic = Number(field("dillen.country.daily", "available_ic"));
    const auto capacity = Flag(field("dillen.country.daily", "capacity_known")) && ic ? Budget::Milli(*ic) : std::nullopt;
    ic_.knownCapacity = capacity.has_value();
    root_.Set("economy.ic", capacity ? Format(ic) : "—");
    for (const char* key : {"energy", "metal", "rare_materials", "crude_oil", "supplies", "money", "fuel"})
    {
        const auto held = Number(Member(stock, key));
        root_.Set(std::string("economy.") + key, held ? production_ic_detail::Whole(*held) : "—");
    }
    const auto bombs = Number(field("dillen.country.production", "nukes"));
    const auto bombsMilli = bombs ? Budget::Milli(*bombs) : std::nullopt;
    root_.Set("economy.nukes", bombsMilli ? production_ic_detail::Amount(*bombsMilli) : "—");

    const auto* batches = session.StaticDefinitions().Find(kernel::StableStaticDefinitionTypeId("dillen.production.convoy_definition"),
        "dillen.production.convoy_values");
    const auto* size = batches ? As<std::int64_t>(Lookup(batches->fields, "batch_size")) : nullptr;
    const auto* convoyInputs = field("dillen.country.production", "convoy_inputs");
    std::optional<std::int64_t> queueCost = queue ? std::optional<std::int64_t>{0} : std::nullopt;
    std::array<std::int64_t, 2> ships{};
    if (queue) for (const auto& line : *queue)
    {
        const auto* kind = As<std::string>(Member(&line, "kind"));
        const auto* remaining = integer(&line, "remaining");
        if (kind && (*kind == "convoy" || *kind == "escort") && remaining && *remaining > 0 && size && *size > 0)
        {
            auto& building = ships[*kind == "escort" ? 1 : 0];
            if (*remaining <= (std::numeric_limits<std::int64_t>::max() - building) / *size) building += *remaining * *size;
        }
        auto cost = Number(Member(&line, "cost"));
        if (!cost && batches && kind && (*kind == "convoy" || *kind == "escort"))
        {
            const auto base = Number(Lookup(batches->fields, *kind + "_cost"));
            const auto modifier = Number(Member(Member(convoyInputs, *kind), "cost_modifier"));
            if (base && modifier)
            {
                const auto price = kernel::DecimalToInternal(*base), factor = kernel::DecimalToInternal(1.0 + *modifier);
                double stored = 0;
                if (price && factor)
                {
                    const auto product = kernel::FixedMultiply(price.scaled, factor.scaled);
                    if (product && kernel::InternalToStorage(product.scaled, stored)) cost = std::max(0.01, stored);
                }
            }
        }
        const auto milli = cost ? Budget::Milli(*cost) : std::nullopt;
        if (!milli || !queueCost || *milli > std::numeric_limits<std::int64_t>::max() - *queueCost) queueCost.reset();
        else *queueCost += *milli;
    }
    for (int type = 0; type < 2; ++type)
    {
        const auto key = type ? "escorts" : "convoys";
        const auto* held = As<std::int64_t>(field("dillen.country.production", key));
        root_.Set(std::string("economy.") + key, held ? std::to_string(*held)
            + (ships[type] ? " (+" + std::to_string(ships[type]) + ")" : "") : "—");
    }
    ic_.needs[2] = queueCost;
    const auto& forces = snapshot.Relations().Outgoing(kernel::StableRelationTypeId("dillen.country.force_node"), player_);
    const bool noTrade = snapshot.Relations().Incoming(kernel::StableRelationTypeId("dillen.diplomacy.trade_from"), player_).empty()
        && snapshot.Relations().Incoming(kernel::StableRelationTypeId("dillen.diplomacy.trade_to"), player_).empty();
    if (forces.empty())
    {
        ic_.needs[4] = ic_.needs[5] = 0;
        if (noTrade) ic_.needs[3] = 0;
    }
    else if (today && noTrade)
    {
        const auto* productionDay = As<std::int64_t>(field("dillen.country.supply", "last_production_day"));
        const auto* status = As<std::string>(field("dillen.country.supply", "production_status"));
        const auto* bonus = integer(field("dillen.country.supply", "economic_work"), "modifier_q15");
        const auto* rules = session.StaticDefinitions().Find(kernel::StableStaticDefinitionTypeId("dillen.supply.rules"), "dillen.supply.native");
        const auto base = rules ? Number(Lookup(rules->fields, "ic_to_supplies")) : std::nullopt;
        const auto perIc = base ? Budget::Milli(*base) : std::nullopt;
        if (productionDay && *productionDay == *today && status && *status == "credited_daily_supply_output" && bonus && perIc)
        {
            std::optional<std::int64_t> demand = 0;
            for (const auto id : forces)
            {
                const auto* edge = snapshot.Relations().Find(id);
                if (!edge) { demand.reset(); break; }
                const auto unitField = [&](const char* name) { return Field(session, snapshot, edge->target, "dillen.supply.unit", name); };
                const auto* unit = Field(session, snapshot, edge->target, "dillen.force.node", "values");
                if (!As<Value::Object>(unit)) { demand.reset(); break; }
                if (!Member(unit, "type")) continue;
                const auto* demandDay = As<std::int64_t>(unitField("demand_day"));
                const auto supplies = Number(Member(unitField("demand"), "supplies"));
                const auto used = supplies ? Budget::Milli(*supplies) : std::nullopt;
                if (!Flag(unitField("demand_known")) || !demandDay || *demandDay != *today || !used
                    || *used > std::numeric_limits<std::int64_t>::max() - *demand) { demand.reset(); break; }
                *demand += *used;
            }
            if (demand) ic_.needs[3] = production_ic_detail::SupplyNeed(*demand, *perIc, *bonus);
        }
    }
    if (fresh && capacity)
    {
        const auto* demand = integer(readings, "dissent_demand_milli");
        const auto* modifier = integer(readings, "dissent_modifier_raw");
        if (demand && *demand >= 10 && *demand <= 990 && modifier)
            ic_.needs[1] = Budget::Milli(std::max(0.0, (*demand / 1000.0 + *modifier / 1000.0) * *ic));
        const auto* spending = field("dillen.country.daily", "production_spending");
        const auto* spentDay = integer(spending, "day");
        if (spentDay && *spentDay == *day && Flag(Member(spending, "no_reinforcement_work"))) ic_.needs[4] = 0;
    }
    Budget::Slots shares{};
    bool complete = true;
    for (int slot = 0; slot < Budget::count; ++slot)
    {
        const auto key = Budget::keys[slot];
        const auto* share = integer(edited ? edited : seed ? initial : nullptr, key);
        if (!edited && today && liveDay && *liveDay == *today && Member(live, key)) share = integer(live, key);
        if (!share || *share < 0 || *share > Budget::scale) { complete = false; continue; }
        shares[slot] = *share;
        if (edited || (slot != 2 && slot != 3)) continue;
        const auto projection = Number(slot == 2 ? field("dillen.country.projects", "production_share") : Member(live, "supplies_share"));
        const auto* seeded = Member(Member(Member(field("dillen.country.startup_production", "anchor"), "budget_seed"), "ic"), key);
        if (!projection || (slot == 2 && !seeded)) continue;
        if (*projection < 0 || *projection > 1) { complete = false; continue; }
        if (production_ic_detail::ProjectedShare(*share) != projection)
            shares[slot] = static_cast<std::int64_t>(std::floor(*projection * Budget::scale));
    }
    const auto* mask = integer(live, "ic_slider_locks");
    const auto* limit = integer(live, "lend_lease_limit_q15");
    const bool validMask = !Member(live, "ic_slider_locks") || (mask && *mask >= 0 && *mask < 64);
    const bool validLimit = !Member(live, "lend_lease_limit_q15") || (limit && *limit >= 0 && *limit <= Budget::scale);
    ic_.budget.total = capacity.value_or(0);
    ic_.knownShares = complete && validMask && validLimit && ic_.budget.Load(capacity.value_or(0), shares,
        mask ? static_cast<int>(*mask) : 0, capacity.value_or(0) * (limit ? *limit : 0) / Budget::scale);
    ic_.editable = producer && capacity && *capacity > 0 && ic_.knownShares && session.FindNativeEffectCommand("game.production.ic_budget", "set_distribution")
        && session.FindNativeEffectCommand("game.production.ic_budget", "set_locks");
    if (!ic_.editable || !ic_.budget.total || (icDrag_ && !production_ic_detail::Same(icDrag_->before, ic_.budget))) icDrag_.reset();
}

inline void EconomyPanels::AppendProductionIc(PlayerFrontend& frontend, const Widget& panel, Rect viewport)
{
    using Budget = ProductionIcBudget;
    const auto& gui = frontend.Interpreter();
    const auto* first = gui.FindPosition("domestic_eco_slider_start");
    const auto* step = gui.FindPosition("domestic_eco_slider_offset");
    const auto clip = VisibleArea(panel, viewport);
    icGeometry_ = {};
    if (!first || !step || clip.width <= 0 || clip.height <= 0) return;
    const auto& budget = icDrag_ ? icDrag_->preview : ic_.budget;
    for (int row = 0; row < Budget::count; ++row)
    {
        const int slot = Budget::ScreenRow(row);
        const auto need = ic_.needs[slot];
        Data data;
        data.Set("economy.ic_title", ProjectName(frontend, Budget::titles[slot]));
        const bool measurable = ic_.knownCapacity && (ic_.knownShares || !budget.total);
        std::string amount = "—";
        if (measurable) amount = production_ic_detail::Amount(budget.amounts[slot]);
        else if (ic_.knownShares) amount = production_ic_detail::Amount(budget.shares[slot] * 100000 / Budget::scale) + "%";
        data.Set("economy.ic_amount", amount);
        data.Set("economy.ic_need", slot == 0 ? ProjectName(frontend, "DISTRIBUTE") : ProjectName(frontend, "SLIDER_NEED")
            + (need ? production_ic_detail::Amount(*need) : "—"));
        data.Set("economy.ic_can_move", ic_.editable && budget.total > 0 && !budget.Locked(slot));
        data.Set("economy.ic_can_pin", ic_.editable && budget.total > 0 && need.has_value() && slot != 0);
        data.Set("economy.ic_show_limit", slot == 0 && budget.aidLimit > 0);
        auto context = frontend.Context(data);
        context.rootClientRect = panel.rect;
        context.windowOffsetX += first->x + row * step->x;
        context.windowOffsetY += first->y + row * step->y;
        auto widgets = gui.ResolveWindowLayout("domesticpanel_slider", context);
        const auto find = [&](const std::string& name) -> Widget* {
            for (auto& widget : widgets) if (widget.definition && widget.definition->name == name) return &widget;
            return nullptr;
        };
        auto* bar = find("actual_slider");
        if (!bar) continue;
        auto* thumb = find(bar->definition->sliderName);
        auto* track = find(bar->definition->trackName);
        auto* less = find("ds_upButton");
        auto* more = find("ds_downButton");
        if (!thumb || !track || !less || !more) continue;
        const auto bounds = bar->rect;
        less->rect.x = bounds.x;
        more->rect.x = bounds.x + bounds.width - more->rect.width;
        less->rect.y = more->rect.y = thumb->rect.y = bounds.y;
        track->rect = {bounds.x + less->rect.width, bounds.y, std::max(0, bounds.width - less->rect.width - more->rect.width), bounds.height};
        const int travel = std::max(0, track->rect.width - thumb->rect.width);
        const double fraction = budget.total > 0 ? static_cast<double>(budget.amounts[slot]) / budget.total
            : static_cast<double>(budget.shares[slot]) / Budget::scale;
        thumb->rect.x = track->rect.x + static_cast<int>(std::lround(travel * fraction));
        icGeometry_[slot] = {bounds, track->rect, thumb->rect, clip};
        if (auto* marker = find("limit"); marker && marker->visible && budget.total)
        {
            marker->rect.x = track->rect.x + thumb->rect.width / 2 - marker->rect.width / 2
                + static_cast<int>(std::lround(travel * static_cast<double>(budget.aidLimit) / budget.total));
            marker->rect.y = bounds.y + (bounds.height - marker->rect.height) / 2;
        }
        const auto begin = frontend.extraWidgets.size();
        for (auto& widget : widgets)
        {
            if (!widget.visible || !widget.definition || widget.definition->name == "domesticpanel_slider") continue;
            if (&widget == thumb && !ic_.knownShares) continue;
            widget.listName = "production_ic";
            widget.listIndex = row;
            widget.listItemId = static_cast<std::uint64_t>(slot + 1);
            widget.zOrder = baseZ_ + panel.zOrder + (&widget == thumb ? 5 : widget.definition->name == "limit" ? 4
                : &widget == bar ? 1 : 2);
            widget.clipRect = clip;
            widget.hasClipRect = true;
            widget.order = frontend.extraWidgets.size();
            frontend.extraWidgets.push_back(std::move(widget));
        }
        std::stable_sort(frontend.extraWidgets.begin() + begin, frontend.extraWidgets.end(),
            [](const Widget& firstWidget, const Widget& secondWidget) { return firstWidget.zOrder < secondWidget.zOrder; });
        for (auto index = begin; index < frontend.extraWidgets.size(); ++index) frontend.extraWidgets[index].order = index;
        for (auto label : gui.BuildTextCommands("domesticpanel_slider", context))
        {
            label.listName = "production_ic";
            label.listIndex = row;
            label.listItemId = static_cast<std::uint64_t>(slot + 1);
            label.zOrder = baseZ_ + panel.zOrder + 6;
            label.clipRect = clip;
            label.hasClipRect = true;
            if (label.definition && label.definition->name == "value" && need && measurable
                && *need / 10 > (budget.amounts[slot] + 5) / 10)
            { label.color[0] = 1.0f; label.color[1] = label.color[2] = 0.25f; }
            frontend.extraText.push_back(std::move(label));
        }
    }
}

inline void EconomyPanels::StoreProductionIc(PlayerFrontend& frontend, Session& session, const ProductionIcBudget& preview, int pin)
{
    using Budget = ProductionIcBudget;
    const auto shares = preview.Encode();
    if (!Budget::Valid(shares)) { error_ = "Invalid IC allocation"; return; }
    for (int slot = 0; slot < Budget::count; ++slot)
        if (slot != pin && ic_.budget.Locked(slot) && shares[slot] != ic_.budget.shares[slot])
        { error_ = "A locked IC allocation cannot change"; return; }
    const int pinCode = pin >= 0 ? Budget::ScreenRow(pin) + 1 : 0;
    if (shares == ic_.budget.shares && (!pinCode || ic_.budget.Locked(pin))) return;
    const auto lower = Budget::Pack(shares, 0, pinCode), upper = Budget::Pack(shares, 3, pinCode);
    if (pin >= 0 && ic_.budget.Locked(pin) && ic_.budget.shares[pin] != shares[pin])
    {
        const auto* unlock = session.FindNativeEffectCommand("game.production.ic_budget", "set_locks");
        const auto* distribute = session.FindNativeEffectCommand("game.production.ic_budget", "set_distribution");
        if (!unlock || !distribute || !unlock->context || unlock->context != distribute->context || !unlock->effect || !distribute->effect)
        { error_ = "Pinning IC requires one authoritative command context"; return; }
        kernel::AlgorithmSemanticEffectBlock sequence;
        sequence.scope.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
        sequence.sourceSpan = sequence.scope.sourceSpan = distribute->effect->body.sourceSpan;
        const auto append = [&](const authoring::NativeEffectCommand& command, std::int64_t first, std::int64_t second) {
            sequence.sequence.push_back({kernel::AlgorithmSemanticEffectBlock::StepKind::Block, sequence.blocks.size()});
            auto& call = sequence.blocks.emplace_back();
            call.scope.root = kernel::AlgorithmSemanticScopeRootKind::Current;
            call.sourceSpan = call.scope.sourceSpan = command.effect->body.sourceSpan;
            call.templateCall = std::make_shared<kernel::AlgorithmSemanticTemplateCall>();
            call.templateCall->definition = command.effect;
            for (const auto argument : {first, second})
            {
                auto& expression = call.templateCall->arguments.emplace_back();
                expression.root = 0;
                auto& literal = expression.nodes.emplace_back();
                literal.constant = Value(argument);
                literal.sourceSpan = call.sourceSpan;
            }
        };
        append(*unlock, ic_.budget.locks, ic_.budget.locks ^ (1 << Budget::ScreenRow(pin)));
        append(*distribute, lower, upper);
        Transaction transaction;
        kernel::AlgorithmSemanticBuildReport report;
        if (!kernel::ResolveContextSemanticTransaction(distribute->context->precondition, sequence, distribute->context->subject,
                session.Catalog(), transaction, report))
        { error_ = report.issues.empty() ? "Invalid IC pin transaction" : report.issues.front().message; return; }
        Record(session.Runtime().ApplySemanticTransaction(transaction, Arguments(player_, transaction.effects.subject.roles.size()),
            session.World().Tick(), Policy()));
    }
    else Invoke(session, "game.production.ic_budget", "set_distribution", std::to_string(lower), std::to_string(upper));
    if (committed_) { publication_.reset(); Refresh(frontend, session); }
}

inline bool EconomyPanels::HandleProductionIc(const Event& event, PlayerFrontend& frontend, Session& session, Country player)
{
    using Phase = presentation::gui::GuiActionPhase;
    using Budget = ProductionIcBudget;
    if (!builder_.empty() || event.sourceListName != "production_ic" || !event.hasItemId || event.sourceListIndex < 0
        || event.sourceListIndex >= Budget::count) return false;
    const int slot = Budget::ScreenRow(event.sourceListIndex);
    if (event.itemId != static_cast<std::uint64_t>(slot + 1)) return false;
    const auto& widget = event.sourceWidgetName;
    const bool thumb = widget == "ds_SliderButton", track = widget == "ds_TrackButton";
    const bool less = widget == "ds_upButton", more = widget == "ds_downButton";
    if (event.action == "economy.ic_drag" && event.phase == Phase::Click && !icDrag_) return true;
    committed_ = false;
    error_.clear();
    const auto done = [&] { PublishOutcome(frontend); return true; };
    if (!SameWorld(session) || &session != session_ || player != player_ || WorldRestarted(session.Runtime().AcquireQuerySnapshot()))
    { icDrag_.reset(); error_ = "IC controls belong to a different world or player"; return done(); }
    Refresh(frontend, session);
    const auto& current = ic_.budget;
    if (!ic_.editable)
    {
        icDrag_.reset();
        error_ = !ic_.knownCapacity || !ic_.budget.total ? "No positive authoritative industrial capacity"
            : ic_.knownShares ? "IC commands are unavailable for this country" : "No complete authoritative IC allocation";
        return done();
    }
    if (event.action == "economy.ic_lock" && event.phase == Phase::Click && (thumb || track || less || more || widget == "actual_slider"))
    {
        icDrag_.reset();
        Invoke(session, "game.production.ic_budget", "set_locks", std::to_string(current.locks),
            std::to_string(current.locks ^ (1 << event.sourceListIndex)));
        if (committed_) { publication_.reset(); Refresh(frontend, session); }
        return done();
    }
    if (!ic_.knownCapacity || !current.total) { icDrag_.reset(); return done(); }
    if (event.action == "economy.ic_need" && event.phase == Phase::Click && widget == "ic_need_button")
    {
        icDrag_.reset();
        if (slot != 0 && ic_.needs[slot])
        {
            auto change = current;
            change.locks &= ~(1 << event.sourceListIndex);
            change.Move(slot, *ic_.needs[slot]);
            StoreProductionIc(frontend, session, change, slot);
        }
        return done();
    }
    if (current.Locked(slot)) { icDrag_.reset(); return done(); }
    if (event.phase == Phase::Click && ((less && event.action == "economy.ic_less") || (more && event.action == "economy.ic_more")))
    {
        icDrag_.reset();
        auto change = current;
        if (change.Move(slot, change.amounts[slot] + (more ? 10 : -10))) StoreProductionIc(frontend, session, change);
        return done();
    }
    if (event.action != "economy.ic_drag" || (!thumb && !track)
        || (event.phase != Phase::DragStart && event.phase != Phase::Drag && event.phase != Phase::DragEnd && event.phase != Phase::Click)) return false;
    if (!icDrag_)
    {
        if (event.phase != Phase::DragStart && event.phase != Phase::Drag) return done();
        icDrag_ = IcDrag{current, current, slot, widget};
    }
    if (icDrag_->slot != slot || icDrag_->widget != widget || !production_ic_detail::Same(icDrag_->before, current))
    { icDrag_.reset(); return done(); }
    const auto parameter = [&](const char* name) -> std::optional<double> {
        const auto found = event.parameters.find(name);
        if (found == event.parameters.end()) return {};
        const auto& input = found->second;
        double result{};
        const auto parsed = std::from_chars(input.data(), input.data() + input.size(), result);
        if (parsed.ec != std::errc{} || parsed.ptr != input.data() + input.size() || !std::isfinite(result)) return {};
        return result;
    };
    auto fraction = parameter("normalizedX");
    if (!fraction) fraction = parameter("normalized");
    if (track)
    {
        const auto& geometry = icGeometry_[slot];
        const auto pointer = parameter("dragx");
        const int travel = geometry.track.width - geometry.thumb.width;
        if (pointer && travel > 0) fraction = (*pointer - geometry.track.x - geometry.thumb.width / 2.0) / travel;
    }
    if (fraction)
    {
        icDrag_->preview = current;
        const auto distance = parameter("deltax");
        if (!thumb || !distance || *distance != 0)
            icDrag_->preview.Move(slot, std::llround(std::clamp(*fraction, 0.0, 1.0) * current.total));
    }
    if (event.phase == Phase::DragEnd || event.phase == Phase::Click)
    {
        const auto preview = icDrag_->preview;
        icDrag_.reset();
        if (preview.amounts != current.amounts) StoreProductionIc(frontend, session, preview);
    }
    return done();
}

}
