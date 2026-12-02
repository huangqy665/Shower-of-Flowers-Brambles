#pragma once

#include <charconv>
#include <cmath>
#include <filesystem>
#include <limits>
#include <map>
#include <set>
#include <string_view>

#include "../native_world_inspector.hpp"
#include "economy_panels.hpp"

namespace dillen::apps::builder_check {

inline bool LockedBranch(const host::StandaloneSession& session, kernel::EntityId country, const std::string& tag, std::string_view branch)
{
    using Value = kernel::MechanismValue;
    NativeWorldInspector world(session);
    const auto field = [&](const char* component, const char* name) { return world.Field(country,component,name); };
    const auto* active = field("dillen.country.technology","active_units");
    const auto* ready = field("dillen.country.technology","catalog_ready");
    const auto* source = field("dillen.country.technology","source_levels");
    const auto* levels = field("dillen.country.projects","levels");
    if (!country || !levels || !std::holds_alternative<Value::Object>(levels->data)) return false;
    const bool complete = ready && *ready == Value(true) && active && std::holds_alternative<Value::Object>(active->data) && source && *source == *levels;
    std::set<std::string> locked;
    for (const auto& def : session.StaticDefinitions().All())
    {
        if (def.type != kernel::StableStaticDefinitionTypeId("dillen.unit.definition")) continue;
        const auto get = [&](const char* key) -> const Value* {
            const auto found = def.fields.find(key); return found == def.fields.end() ? nullptr : &found->second;
        };
        const auto* domain = get("type"), *key = get("source_key");
        if (!domain || *domain != Value(std::string(branch))) continue;
        if (const auto* buildable = get("buildable"); buildable && *buildable == Value(false)) continue;
        if (const auto* usable = get("usable_by"))
        {
            const auto* countries = std::get_if<Value::List>(&usable->data);
            if (!countries) return false;
            if (!countries->empty() && std::find(countries->begin(),countries->end(),Value(tag)) == countries->end()) continue;
        }
        const auto* unit = key ? std::get_if<std::string>(&key->data) : nullptr;
        if (!unit || !get("active") || *get("active") != Value(false)) return false;
        if (complete)
            if (const auto* flag = world.Member(active,*unit); flag && *flag != Value(false)) return false;
        locked.insert(*unit);
    }
    if (locked.empty()) return false;
    if (complete) return true;
    for (const auto& def : session.StaticDefinitions().All())
    {
        if (def.type != kernel::StableStaticDefinitionTypeId("dillen.technology.definition")) continue;
        const auto found = def.fields.find("activate_unit");
        if (found == def.fields.end()) continue;
        const auto* list = std::get_if<Value::List>(&found->second.data);
        if (!list) return false;
        for (const auto& value : *list)
            if (const auto* unit = std::get_if<std::string>(&value.data); unit && locked.count(*unit))
            {
                const auto key = def.fields.find("source_key");
                const auto* name = key == def.fields.end() ? nullptr : std::get_if<std::string>(&key->second.data);
                const auto* level = name ? world.Member(levels,*name) : nullptr;
                if (!level || *level != Value(std::int64_t{0})) return false;
            }
    }
    return true;
}

inline std::filesystem::path NativePhoto(const PlayerFrontend& ui, const host::StandaloneSession& session, kernel::EntityId country,
    const std::string& tag, const std::string& unit)
{
    using Value = kernel::MechanismValue;
    const auto member = [](const auto& fields, const std::string& key) -> const Value* {
        const auto found = fields.find(key); return found == fields.end() ? nullptr : &found->second;
    };
    NativeWorldInspector world(session);
    const auto* levels = world.Field(country,"dillen.country.projects","levels");
    struct Part { std::string key; std::int64_t level; bool fixedZero; };
    std::vector<Part> parts;
    std::map<int,std::map<std::string,std::int64_t>> models;
    bool known = levels && std::holds_alternative<Value::Object>(levels->data);
    int count = 0, nearest = -1;
    for (const auto& asset : session.PresentationAssets())
        if (asset.canonicalName == "dillen.presentation.economy_panels.builder_bindings")
            if (const auto it = asset.properties.find("historical_model_max"); it != asset.properties.end())
            {
                const auto& str = it->second;
                const auto parsed = std::from_chars(str.data(),str.data()+str.size(),count);
                if (parsed.ec != std::errc{} || parsed.ptr != str.data()+str.size() || count < 0) known = false;
            }
    for (const auto& def : session.StaticDefinitions().All())
    {
        const auto get = [&](const char* key) { return member(def.fields,key); };
        if (def.type == kernel::StableStaticDefinitionTypeId("dillen.technology.definition"))
        {
            const auto* changes = member(def.fields,unit);
            if (!changes || !std::holds_alternative<Value::List>(changes->data)) continue;
            const auto* key = get("source_key");
            const auto* name = key ? std::get_if<std::string>(&key->data) : nullptr;
            const auto* stored = name ? world.Member(levels,*name) : nullptr;
            const auto* level = stored ? std::get_if<std::int64_t>(&stored->data) : nullptr;
            if (!level || *level < 0) { known = false; continue; }
            if (const auto* change = get("change"); change && *change == Value(false)) continue;
            const auto* offset = get("additional_offset"), *allow = get("allow");
            const auto* clauses = allow ? std::get_if<Value::List>(&allow->data) : nullptr;
            const bool fixed = offset && (*offset == Value(std::int64_t{0}) || *offset == Value(0.0)) && clauses
                && std::any_of(clauses->begin(),clauses->end(),[](const Value& value) {
                    const auto* obj = std::get_if<Value::Object>(&value.data); return obj && !obj->empty();
                });
            parts.push_back({*name,*level,fixed});
        }
        else if (def.type == kernel::StableStaticDefinitionTypeId("dillen.technology.unit_model"))
        {
            const auto* owner = get("country_tag"), *key = get("unit_key"), *index = get("model"), *fields = get("components");
            if (!owner || *owner != Value(tag) || !key || *key != Value(unit) || !index || !fields) continue;
            const auto* number = std::get_if<std::int64_t>(&index->data);
            const auto* components = std::get_if<Value::List>(&fields->data);
            if (!number || *number < 0 || *number >= std::numeric_limits<int>::max() || !components) continue;
            auto& model = models[static_cast<int>(*number)];
            count = std::max(count,static_cast<int>(*number)+1);
            for (const auto& component : *components)
            {
                const auto* tech = world.Member(&component,"technology"), *value = world.Member(&component,"level");
                if (tech && value && std::holds_alternative<std::string>(tech->data) && std::holds_alternative<std::int64_t>(value->data))
                    model.emplace(std::get<std::string>(tech->data),std::get<std::int64_t>(value->data));
            }
        }
    }
    long double best = std::numeric_limits<long double>::infinity();
    for (int number = 0; known && number < count; ++number)
    {
        long double distance = 0;
        const auto model = models.find(number);
        for (const auto& part : parts)
        {
            std::int64_t wanted = part.fixedZero ? 0 : number;
            if (model != models.end())
            {
                const auto found = model->second.find(part.key);
                if (found == model->second.end()) continue;
                wanted = found->second;
            }
            distance += std::abs(static_cast<long double>(wanted) - part.level);
        }
        if (distance < best) { best = distance; nearest = number; }
    }
    const auto file = [&](const std::string& stem) {
        return ui.Interpreter().ResolveAssetPath(std::filesystem::path("gfx/models") / (stem + ".tga"), "Dillen-Game/presentation");
    };
    std::error_code issue;
    if (nearest >= 0)
    {
        const auto model = unit + "_" + std::to_string(nearest);
        for (const auto& candidate : {file(tag + "_" + model),file(model)})
            if (std::filesystem::is_regular_file(candidate,issue)) return candidate;
    }
    const auto fallback = file(unit + "_0");
    return std::filesystem::is_regular_file(fallback,issue) ? fallback : std::filesystem::path{};
}

class CountryView
{
public:
    CountryView(PlayerFrontend& ui, host::StandaloneSession& session)
        : ui_(ui), session_(session), data_(ui.data), action_(ui.action), widgets_(ui.extraWidgets), text_(ui.extraText),
          images_(ui.images), masks_(ui.maskedSprites) {}
    CountryView(const CountryView&) = delete;
    ~CountryView()
    {
        ui_.action = std::move(action_); ui_.data = std::move(data_); ui_.extraWidgets = std::move(widgets_);
        ui_.extraText = std::move(text_); ui_.images = std::move(images_); ui_.maskedSprites = std::move(masks_);
    }
    void Open(kernel::EntityId country)
    {
        player_ = country;
        ui_.action = [this](const auto& event) {
            if (event.phase != presentation::gui::GuiActionPhase::Click) return;
            const auto& action = event.action;
            if (action != "economy.builder.air" && action != "economy.builder.naval" && action != "economy.builder.land"
                && action != "economy.unit_select" && action != "economy.builder_sort" && action != "economy.serial_add"
                && action != "economy.serial_sub" && action != "economy.reserve" && action != "economy.builder_close")
                throw std::runtime_error("production builder: unexpected action in read-only country view: " + action);
            if (!panels_.Handle(event,ui_,session_,player_)) throw std::runtime_error("production builder: native control did not handle " + action);
            Paint();
        };
        if (!panels_.Open("panel.prod",ui_,session_,player_)) throw std::runtime_error("production builder: native country view unavailable");
        Paint();
    }
private:
    void Paint()
    {
        ui_.extraWidgets.clear(); ui_.extraText.clear(); ui_.images.clear(); ui_.maskedSprites.clear();
        panels_.Append(ui_,session_,player_); ui_.PreparePanelText(0); ui_.Layout();
    }
    PlayerFrontend& ui_;
    host::StandaloneSession& session_;
    kernel::EntityId player_{};
    EconomyPanels panels_;
    decltype(PlayerFrontend::data) data_;
    decltype(PlayerFrontend::action) action_;
    decltype(PlayerFrontend::extraWidgets) widgets_;
    decltype(PlayerFrontend::extraText) text_;
    decltype(PlayerFrontend::images) images_;
    decltype(PlayerFrontend::maskedSprites) masks_;
};

}
