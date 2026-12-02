#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <iterator>
#include <limits>
#include <locale>
#include <map>
#include <memory>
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

#include "../native_world_session.hpp"
#include "frontend.hpp"

namespace dillen::apps {
namespace war_statistics {

using Id = kernel::EntityId;
using Value = kernel::MechanismValue;
using Snapshot = runtime::WorldQuerySnapshot;

template<class Type>
const Type* As(const Value* value) { return value ? std::get_if<Type>(&value->data) : nullptr; }

inline const Value* Field(const kernel::StaticDefinition* definition, const char* name)
{
    if (!definition) return nullptr;
    const auto found = definition->fields.find(name);
    return found == definition->fields.end() ? nullptr : &found->second;
}

inline const Value* Member(const Value::Object* object, const char* name)
{
    if (!object) return nullptr;
    const auto found = object->find(name);
    return found == object->end() ? nullptr : &found->second;
}

struct Reading
{
    const host::StandaloneSession& session;
    const Snapshot& world;

    const Value* Get(Id id, const char* component, const char* field) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, field);
        return slot ? world.Components().FindField(id, type, *slot) : nullptr;
    }
    bool Is(Id id, kernel::EntityTypeId type) const
    {
        const auto* entity = world.Entities().Find(id);
        return entity && entity->type == type;
    }
    Id Endpoint(const Value* value, kernel::EntityTypeId type) const
    {
        const auto* ref = As<kernel::MechanismReference>(value);
        if (!ref || ref->kind != kernel::MechanismReferenceKind::Entity || ref->type != type.value) return {};
        const Id id{ref->value};
        return Is(id, type) ? id : Id{};
    }
};

struct Clock
{
    kernel::FixedCalendar calendar;
    std::optional<std::int64_t> origin;
    std::optional<std::uint64_t> now;
    bool atOrigin = false;

    explicit Clock(const Reading& source)
    {
        const auto binding = NativeWorldClockBinding();
        const auto get = [&](const std::string& field) { return source.Get(binding.entity, "dillen.world.clock", field.c_str()); };
        const auto* initialized = As<bool>(get(binding.initializedField));
        const auto* units = As<std::int64_t>(get(binding.originUnitsField));
        const auto* tick = As<std::int64_t>(get(binding.originTickField));
        if (!initialized || !*initialized || !units || *units < 0 || !tick || *tick < 0) return;
        origin = *units;
        atOrigin = source.world.Tick() == static_cast<std::uint64_t>(*tick);
        const auto* ref = As<kernel::MechanismReference>(get(binding.calendarField));
        const auto* definition = ref ? source.session.StaticDefinitions().Resolve(*ref) : nullptr;
        const auto* perDay = As<std::int64_t>(Field(definition, binding.unitsPerDayField.c_str()));
        const auto* perTick = As<std::int64_t>(Field(definition, binding.unitsPerTickField.c_str()));
        const auto* months = As<Value::List>(Field(definition, binding.monthLengthsField.c_str()));
        if (!perDay || *perDay <= 0 || !perTick || *perTick <= 0 || !months) return;
        kernel::FixedCalendar parsed;
        parsed.unitsPerDay = *perDay;
        parsed.unitsPerTick = *perTick;
        for (const auto& month : *months)
        {
            const auto* length = As<std::int64_t>(&month);
            if (!length || *length <= 0) return;
            parsed.monthLengths.push_back(*length);
        }
        calendar = std::move(parsed);
        kernel::CalendarDate date;
        std::uint64_t current = 0;
        std::string message;
        if (calendar.AtTick(*units, *tick, source.world.Tick(), current, date, message)) now = current;
    }
    std::string Date(std::optional<std::int64_t> units) const
    {
        kernel::CalendarDate date;
        std::string message;
        if (!units || *units < 0 || !calendar.Decode(static_cast<std::uint64_t>(*units), date, message)) return {};
        return std::to_string(date.year) + "." + std::to_string(date.month) + "." + std::to_string(date.day);
    }
};

struct Row
{
    Id enemy{};
    bool present = false;
    std::string tag, begin, end;
    std::optional<std::int64_t> lastPeace;
    std::optional<int> colour;
    std::int64_t order = std::numeric_limits<std::int64_t>::max();
};

inline std::vector<Row> ReadRows(const Reading& source, Id player, const Clock& clock)
{
    const auto countryType = kernel::StableEntityTypeId("dillen.country");
    const auto warType = kernel::StableEntityTypeId("dillen.war");
    if (!source.Is(player, countryType)) return {};
    const auto attacker = kernel::StableRelationTypeId("dillen.war.attacker");
    const auto defender = kernel::StableRelationTypeId("dillen.war.defender");
    const auto& relations = source.world.Relations();
    std::set<Id> present;
    for (const auto side : {attacker, defender})
        for (const auto link : relations.Incoming(side, player))
        {
            const auto* membership = relations.Find(link);
            if (!membership || !source.Is(membership->source, warType)) continue;
            const auto war = membership->source;
            const auto members = [&](auto type) {
                std::set<Id> countries;
                for (const auto edgeId : relations.Outgoing(type, war))
                    if (const auto* edge = relations.Find(edgeId); edge && source.Is(edge->target, countryType))
                        countries.insert(edge->target);
                return countries;
            };
            const auto others = members(side == attacker ? defender : attacker);
            if (others.count(player)) continue;
            const auto own = members(side);
            for (const auto enemy : others) if (!own.count(enemy)) present.insert(enemy);
        }

    constexpr auto peace = "dillen.diplomacy.white_peace_state";
    std::map<Id, std::optional<std::int64_t>> ended;
    for (const auto offer : source.world.Components().FindOwners(kernel::StableComponentTypeId(peace)))
    {
        const auto* status = As<std::string>(source.Get(offer, peace, "status"));
        if (!status || *status != "accepted" || !source.Endpoint(source.Get(offer, peace, "war"), warType)) continue;
        const auto sender = source.Endpoint(source.Get(offer, peace, "sender"), countryType);
        const auto receiver = source.Endpoint(source.Get(offer, peace, "receiver"), countryType);
        if (!sender || !receiver || sender == receiver || (sender != player && receiver != player)) continue;
        const auto* answered = As<std::int64_t>(source.Get(offer, peace, "answered_units"));
        if (answered && *answered >= 0 && clock.now && static_cast<std::uint64_t>(*answered) > *clock.now) continue;
        auto& latest = ended[sender == player ? receiver : sender];
        if (answered && *answered >= 0 && (!latest || *answered > *latest)) latest = *answered;
    }

    constexpr auto baseline = "dillen.diplomacy.opening_country";
    const auto* captured = As<bool>(source.Get(player, baseline, "captured"));
    const auto* origin = As<std::int64_t>(source.Get(player, baseline, "origin_units"));
    const auto* opening = captured && *captured && origin && clock.origin && *origin == *clock.origin
        ? As<Value::Object>(source.Get(player, baseline, "opponents")) : nullptr;
    std::vector<Row> rows;
    const auto& definitions = source.session.StaticDefinitions();
    for (const auto enemy : source.world.Entities().FindByType(countryType))
    {
        if (enemy == player) continue;
        const auto* tag = As<std::string>(source.Get(enemy, "dillen.country.identity", "source_tag"));
        const auto wasOpponent = [&] {
            if (!opening || !tag) return false;
            const auto found = opening->find(*tag);
            const auto* flag = found != opening->end() ? As<bool>(&found->second) : nullptr;
            return flag && *flag;
        }();
        const auto receipt = ended.find(enemy);
        const bool active = present.count(enemy) != 0;
        if (!active && !wasOpponent && receipt == ended.end()) continue;
        Row row;
        row.enemy = enemy;
        row.present = active;
        if (wasOpponent && clock.atOrigin && active && receipt == ended.end()) row.begin = clock.Date(clock.origin);
        if (receipt != ended.end()) row.lastPeace = receipt->second;
        if (!active) row.end = clock.Date(row.lastPeace);
        if (tag && *tag != "---")
        {
            row.tag = *tag;
            const auto* position = definitions.Find(kernel::StableStaticDefinitionTypeId("dillen.country.registry_position"),
                "dillen.country.registry_position." + *tag);
            if (const auto* order = As<std::int64_t>(Field(position, "position")); order && *order >= 0) row.order = *order;
            const auto* profile = definitions.Find(kernel::StableStaticDefinitionTypeId("dillen.country.definition"), "dillen.country." + *tag);
            const auto* rgb = As<Value::List>(Field(profile, "color"));
            if (rgb && rgb->size() == 3)
            {
                int packed = 0;
                for (const auto& channel : *rgb)
                {
                    const auto* byte = As<std::int64_t>(&channel);
                    if (!byte || *byte < 0 || *byte > 255) { packed = -1; break; }
                    packed = (packed << 8) | static_cast<int>(*byte);
                }
                if (packed >= 0) row.colour = packed;
            }
        }
        rows.push_back(std::move(row));
    }
    std::sort(rows.begin(), rows.end(), [](const Row& first, const Row& second) {
        if (first.present != second.present) return first.present;
        return std::tie(first.order, first.tag, first.enemy) < std::tie(second.order, second.tag, second.enemy);
    });
    return rows;
}

inline std::string Local(const PlayerFrontend& ui, const std::string& key)
{
    auto text = ui.localize ? ui.localize(key) : key;
    return text.empty() ? key : text;
}

inline std::string Filled(const PlayerFrontend& ui, const std::string& key, const char* token, const std::string& value)
{
    auto text = Local(ui, key);
    const auto at = text.find(token);
    if (at == std::string::npos) return value;
    return text.replace(at, std::char_traits<char>::length(token), value);
}

enum class Branch { Naval, Air, Land };
enum class Duration { LastMonth, LastYear, Conflict };
using Ring = std::vector<std::array<std::optional<double>, 8>>;
using RingReader = std::function<std::optional<Ring>(const Reading&, Id, Id, Branch, Duration)>;

inline std::string Number(double value, int places = -1)
{
    std::ostringstream text;
    text.imbue(std::locale::classic());
    if (places >= 0) text << std::fixed << std::setprecision(places);
    else text << std::setprecision(8);
    text << value;
    return text.str();
}

struct Column
{
    std::optional<double> total, peak;
    std::vector<std::pair<int, std::vector<double>>> lines;
};

inline std::array<Column, 8> Columns(const Reading& source, Id player, const std::vector<Row>& rows,
    const std::set<Id>& selected, Branch branch, Duration duration, const RingReader& read)
{
    std::array<Column, 8> result{};
    if (!read || selected.empty()) return result;
    std::size_t countries = 0, slots = 0;
    for (auto& column : result) { column.total = 0; column.peak = 0; }
    for (const auto& row : rows)
    {
        if (!selected.count(row.enemy)) continue;
        const auto ring = read(source, player, row.enemy, branch, duration);
        if (!ring || ring->empty() || (slots && ring->size() != slots) || (duration == Duration::LastMonth && ring->size() != 30) ||
            (duration == Duration::LastYear && ring->size() != 12)) return {};
        slots = ring->size();
        ++countries;
        for (std::size_t index = 0; index < result.size(); ++index)
        {
            auto& column = result[index];
            if (!column.total) continue;
            std::vector<double> points;
            for (const auto& slot : *ring)
            {
                const auto value = slot[index];
                if (!value || !std::isfinite(*value) || *value < 0 || !std::isfinite(*column.total + *value))
                { column = {}; break; }
                *column.total += *value;
                *column.peak = std::max(*column.peak, *value);
                points.push_back(*value);
            }
            if (column.total) column.lines.emplace_back(row.colour.value_or(0x808080), std::move(points));
        }
    }
    if (countries != selected.size()) return {};
    return result;
}

struct Receipt
{
    Branch branch;
    Id source;
    std::int64_t units, sequence;
    std::set<Id> peers;
    std::map<std::string, std::string> fields;
    std::optional<double> transportDelta;
};

inline std::optional<double> RecordedRaidImpact(const Reading& source, Id victim, std::int64_t sequence, std::int64_t units)
{
    constexpr auto component = "dillen.country.strategic";
    const auto* initialized = As<bool>(source.Get(victim, component, "events_initialized"));
    const auto* last = As<std::int64_t>(source.Get(victim, component, "last_sequence"));
    if (!initialized || !*initialized || !last || *last <= 0) return {};
    const auto match = [&](const Value* value) -> std::optional<double> {
        const auto* event = As<Value::Object>(value);
        const auto* id = As<std::int64_t>(Member(event, "sequence"));
        const auto* raid = As<std::int64_t>(Member(event, "source_sequence"));
        const auto* time = As<std::int64_t>(Member(event, "units"));
        const auto* channel = As<std::string>(Member(event, "channel"));
        const auto* kind = As<std::string>(Member(event, "source"));
        const auto* amount = As<double>(Member(event, "amount"));
        if (!id || *id <= 0 || *id > *last || !raid || *raid != sequence || !time || *time != units ||
            !channel || *channel != "convoy" || !kind || *kind != "convoy_selected_encounter" || !amount || !std::isfinite(*amount)) return {};
        return *amount;
    };
    if (const auto amount = match(source.Get(victim, component, "last_event"))) return amount;
    if (const auto* events = As<Value::List>(source.Get(victim, component, "events")))
        for (auto item = events->rbegin(); item != events->rend(); ++item)
            if (const auto amount = match(&*item)) return amount;
    return {};
}

inline std::vector<Receipt> Receipts(const Reading& source, Id player, const Clock& clock)
{
    std::vector<Receipt> result;
    if (!clock.origin || !clock.now) return result;
    const auto dated = [&](const std::int64_t* units) {
        return units && *units >= *clock.origin && static_cast<std::uint64_t>(*units) <= *clock.now;
    };
    const auto countryType = kernel::StableEntityTypeId("dillen.country");
    const auto ownerType = kernel::StableRelationTypeId("dillen.country.force_node");
    const auto& relations = source.world.Relations();
    const auto owner = [&](Id force) -> Id {
        const auto& owners = relations.Incoming(ownerType, force);
        const auto* edge = owners.size() == 1 ? relations.Find(owners.front()) : nullptr;
        return edge && source.Is(edge->source, countryType) ? edge->source : Id{};
    };
    constexpr auto convoys = "dillen.country.convoys";
    for (const auto victim : source.world.Components().FindOwners(kernel::StableComponentTypeId(convoys)))
    {
        const auto* receipt = As<Value::Object>(source.Get(victim, convoys, "last_settlement"));
        if (!receipt || receipt->empty()) continue;
        const auto field = [&](const char* key) { return Member(receipt, key); };
        const auto* state = As<std::string>(field("state"));
        const auto* units = As<std::int64_t>(field("units"));
        const auto* sequence = As<std::int64_t>(field("sequence"));
        const auto* watermark = As<std::int64_t>(source.Get(victim, convoys, "last_settlement_sequence"));
        const auto* ships = As<std::int64_t>(field("ships_lost")), *escorts = As<std::int64_t>(field("escorts_lost"));
        const auto* before = As<std::int64_t>(field("ships_before")), *escorted = As<std::int64_t>(field("escorts_before"));
        if (!state || *state != "committed" || !dated(units) || !sequence || *sequence <= 0 || !watermark || *watermark != *sequence ||
            !ships || *ships < 0 || !before || *before <= 0 || *ships > *before || !escorts || *escorts < 0 ||
            !escorted || *escorts > *escorted || !source.Endpoint(field("sea"), kernel::StableEntityTypeId("dillen.map.region"))) continue;
        const auto raider = owner(source.Endpoint(field("raider"), kernel::StableEntityTypeId("dillen.force.node")));
        if (!raider || victim == raider || (player != victim && player != raider)) continue;
        const auto* tag = As<std::string>(source.Get(victim, "dillen.country.identity", "source_tag"));
        if (!tag || tag->empty()) continue;
        Receipt raid{Branch::Naval, victim, *units, *sequence, {player == victim ? raider : victim},
            {{"$DATE$", clock.Date(*units)}, {"$VICTIM$", *tag}, {"$SHIPS$", std::to_string(*ships)}, {"$ESCORTS$", std::to_string(*escorts)}}, {}};
        if (*ships == 0) raid.transportDelta = 0.0;
        if (const auto impact = RecordedRaidImpact(source, victim, *sequence, *units)) raid.fields["$IMPACT$"] = Number(*impact);
        result.push_back(std::move(raid));
    }
    constexpr auto resolution = "dillen.battle.resolution";
    for (const auto battle : source.world.Components().FindOwners(kernel::StableComponentTypeId(resolution)))
    {
        const auto get = [&](const char* key) { return source.Get(battle, resolution, key); };
        const auto* state = As<std::string>(get("record_state"));
        const auto* status = As<std::string>(source.Get(battle, "dillen.battle.state", "status"));
        const auto* sequence = As<std::int64_t>(get("record_completion_sequence"));
        const auto* units = As<std::int64_t>(get("record_completed_units"));
        if (!state || *state != "complete" || !status || *status != "ended" || !dated(units) || !sequence || *sequence <= 0 ||
            source.world.Components().Find(battle, kernel::StableComponentTypeId("dillen.battle.sea_air"))) continue;
        const auto side = [&](const char* relation) {
            std::set<Id> countries;
            for (const auto link : relations.Outgoing(kernel::StableRelationTypeId(relation), battle))
                if (const auto* edge = relations.Find(link))
                    if (const auto country = owner(edge->target)) countries.insert(country);
            return countries;
        };
        const auto attackers = side("dillen.battle.history_attacker"), defenders = side("dillen.battle.history_defender");
        if (attackers.count(player) == defenders.count(player)) continue;
        const auto* attacking = As<double>(get("attacker_initial_strength")), *defending = As<double>(get("defender_initial_strength"));
        const auto* attackLoss = As<double>(get("attacker_actual_loss")), *defenceLoss = As<double>(get("defender_actual_loss"));
        if (!attacking || !std::isfinite(*attacking) || *attacking <= 0 || !defending || !std::isfinite(*defending) || *defending <= 0 ||
            !attackLoss || !std::isfinite(*attackLoss) || *attackLoss < 0 || !defenceLoss || !std::isfinite(*defenceLoss) || *defenceLoss < 0) continue;
        auto peers = attackers.count(player) ? defenders : attackers;
        for (const auto ally : attackers.count(player) ? attackers : defenders) peers.erase(ally);
        if (!peers.empty())
            result.push_back({Branch::Land, battle, *units, *sequence, std::move(peers),
                {{"$DATE$", clock.Date(*units)}, {"$ATT$", Number(*attackLoss)}, {"$DEF$", Number(*defenceLoss)}}, {}});
    }
    return result;
}

}

class WarStatisticsPanel
{
    using Id = kernel::EntityId;
    using Row = war_statistics::Row;
    using Data = presentation::gui::GuiDataRegistry;
    using Definition = presentation::gui::WidgetDefinition;
    using Rect = presentation::gui::GuiRect;
    using Widget = presentation::gui::GuiResolvedWidget;
    using Text = presentation::gui::GuiTextCommand;
    using Window = presentation::gui::GuiWindowRuntime;
    static constexpr int layer = 3200;
    static constexpr std::array<const char*, 3> tabs = {"naval", "air", "land"};
    static constexpr auto listName = "listbox_countries";

public:
    static constexpr auto Action = "panel.war_statistics";
    void SetRingReader(war_statistics::RingReader reader) { readRing_ = std::move(reader); metricsDirty_ = true; }
    bool IsOpen() const { return open_; }
    bool Open(const std::string& action, PlayerFrontend& ui, host::StandaloneSession& session, Id player)
    {
        if (action != Action) return false;
        if ((!window_.IsBound() || &window_.Interpreter() != &ui.Interpreter()) && !window_.Bind(ui.Interpreter(), "swm_window"))
            throw std::runtime_error("Missing native strategic warfare window");
        if (!entry_.Bind(ui.Interpreter(), "swm_list_entry") || !(chartNote_ = ui.Interpreter().FindTemplate("swm_chart_note"))
            || !(receiptNote_ = ui.Interpreter().FindTemplate("swm_receipt_note")))
            throw std::runtime_error("Missing native strategic warfare window, country row or chart text style");
        const auto& assets = session.PresentationAssets();
        const auto controls = std::find_if(assets.begin(), assets.end(), [](const auto& asset) {
            return asset.canonicalName == "dillen.presentation.war_statistics.controls";
        });
        if (controls == assets.end()) throw std::runtime_error("Missing strategic warfare display bindings");
        words_ = controls->properties;
        const auto bindTips = [&](const auto& self, const Definition& widget) -> void {
            if (!widget.tooltipSource.empty()) ui.data.Set(widget.tooltipSource, war_statistics::Local(ui, widget.tooltipSource));
            for (const auto& child : widget.children) self(self, child);
        };
        bindTips(bindTips, *window_.Definition());
        Sync(session, player);
        open_ = true;
        return true;
    }
    void Close()
    {
        EndMove();
        open_ = false;
        viewport_ = {};
    }
    bool Handle(const presentation::gui::GuiActionEvent& event, PlayerFrontend&, host::StandaloneSession& session, Id player)
    {
        if (!open_ || event.phase != presentation::gui::GuiActionPhase::Click) return false;
        const auto& action = event.action;
        if (action == "swm.close") { Close(); return true; }
        for (std::size_t index = 0; index < tabs.size(); ++index)
        {
            if (action == std::string("swm.tab_") + tabs[index]) { tab_ = index; metricsDirty_ = true; return true; }
            if (action == "swm.duration_" + std::to_string(index + 1)) { duration_ = index; metricsDirty_ = true; return true; }
        }
        if (action != "swm.toggle_enemy" && action != "swm.select_none" && action != "swm.select_present"
            && action != "swm.select_all") return false;
        const bool samePlayer = session_ == &session && player_ == player;
        Sync(session, player);
        metricsDirty_ = true;
        if (action == "swm.toggle_enemy")
        {
            const Id clicked{event.itemId};
            if (samePlayer && event.hasItemId && event.sourceListName == listName &&
                std::any_of(rows_.begin(), rows_.end(), [&](const Row& row) {
                    return row.enemy == clicked && event.sourceWidgetName == (row.present ? "background_button_present" : "background_button_past");
                }))
                if (!selected_.erase(clicked)) selected_.insert(clicked);
        }
        else
        {
            selected_.clear();
            for (const auto& row : rows_)
                if (action == "swm.select_all" || (action == "swm.select_present" && row.present)) selected_.insert(row.enemy);
        }
        return true;
    }
    bool Scroll(int horizontal, int vertical, int delta)
    {
        if (!open_ || !(Inside(viewport_, horizontal, vertical) || Inside(scrollBar_, horizontal, vertical))) return false;
        offset_ = static_cast<int>(std::clamp<std::int64_t>(offset_ - static_cast<std::int64_t>(delta) * step_, 0, maximum_));
        return true;
    }
    void Append(PlayerFrontend& ui, host::StandaloneSession& session, Id player)
    {
        if (!open_) return;
        Sync(session, player);
        Data data;
        for (std::size_t index = 0; index < tabs.size(); ++index)
        {
            const auto key = std::string("swm.") + tabs[index];
            data.Set(key, index == tab_);
            data.Set(key + "_frame", index == tab_ ? 2 : 1);
            data.Set("swm.duration_" + std::to_string(index + 1) + "_frame", index == duration_ ? 1 : 2);
        }
        BindMetrics(ui, session, data);

        const auto context = ui.Context(data);
        const auto& note = words_.at(!ready_ ? "no_world" : rows_.empty() ? "no_opponents"
            : selected_.empty() ? "no_selection" : "no_series");
        const auto* receipt = LatestReceipt();
        viewport_ = scrollBar_ = {};
        Widget slot;
        for (auto widget : window_.ResolveLayout(context))
        {
            if (!widget.visible || !widget.definition) continue;
            const auto& definition = *widget.definition;
            if (definition.name == listName) slot = widget;
            if (definition.spriteName == "GFX_swm_linechart")
            {
                auto hit = chartHits_.try_emplace(definition.name, definition).first;
                hit->second.type = presentation::gui::WidgetType::Window;
                hit->second.spriteName.clear();
                widget.definition = &hit->second;
                widget.spriteName.clear();
                widget.rect.width = chartNote_->rect.width;
                widget.rect.height = chartNote_->rect.height;
                if (!Chart(ui, widget.rect, definition.name))
                {
                    const bool ic = definition.name == "linechart_our_convoy_ic", tons = definition.name == "linechart_our_convoy_cargo";
                    if ((ic || tons) && receipt && receipt->source == player && receipt->transportDelta)
                    {
                        auto sample = words_.at(ic ? "raid_ic_sample" : "raid_tons_sample");
                        if (const auto at = sample.find("$VALUE$"); at != std::string::npos)
                            sample.replace(at, 7, war_statistics::Number(*receipt->transportDelta));
                        Note(ui, widget.rect, definition.name, sample);
                    }
                    else Note(ui, widget.rect, definition.name, note);
                }
            }
            Add(ui, std::move(widget), layer);
        }
        for (auto label : window_.BuildTextCommands(context))
        {
            label.zOrder += layer;
            ui.extraText.push_back(std::move(label));
        }
        if (slot.definition)
        {
            if (receipt) AppendReceipt(ui, slot, *receipt);
            AppendRows(ui, slot, context.rootClientRect);
        }
    }

    bool RouteInput(const SDL_Event& event, SDL_Window* shell, PlayerFrontend& ui, bool playable)
    {
        if (playable && ui.localize && !ui.data.Find("SWM_BUTTON_SHOW"))
            ui.data.Set("SWM_BUTTON_SHOW", war_statistics::Local(ui, "SWM_BUTTON_SHOW"));
        const auto windowId = SDL_GetWindowID(shell);
        const bool covered = !playable || !ui.data.ResolveBool("app.world") || ui.WantsText() ||
            ui.data.ResolveBool("app.console") || ui.data.ResolveBool("app.menu") || ui.data.ResolveBool("app.start_page") ||
            ui.data.ResolveBool("app.save_page") || ui.data.ResolveBool("app.overwrite") || ui.data.ResolveBool("app.event_modal") ||
            ui.data.ResolveBool("dip.offer.open");
        if (covered || event.type == SDL_EVENT_QUIT || ((event.type == SDL_EVENT_WINDOW_FOCUS_LOST ||
            event.type == SDL_EVENT_WINDOW_HIDDEN || event.type == SDL_EVENT_WINDOW_MINIMIZED) && event.window.windowID == windowId))
        { EndMove(); return false; }
        if (event.type == SDL_EVENT_KEY_DOWN && (!event.key.windowID || event.key.windowID == windowId))
        {
            if (event.key.key == SDLK_ESCAPE || event.key.scancode == SDL_SCANCODE_GRAVE) { EndMove(); return false; }
            if (event.key.key == SDLK_F8)
            {
                if (event.key.repeat) return true;
                for (const auto& button : ui.Widgets())
                    if (button.visible && button.enabled && button.definition && button.definition->name == "swm_open" &&
                        button.definition->actions.onClick == Action && ui.action)
                    {
                        presentation::gui::GuiActionEvent click;
                        click.widget = &button;
                        click.sourceWidgetName = button.definition->name;
                        click.action = button.definition->actions.onClick;
                        ui.action(click);
                        return true;
                    }
            }
        }
        if (!open_) return false;
        const bool motion = event.type == SDL_EVENT_MOUSE_MOTION;
        const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN, up = event.type == SDL_EVENT_MOUSE_BUTTON_UP;
        if (!motion && !up && !down) return (window_.IsMoving() || scrollHeld_) && event.type == SDL_EVENT_MOUSE_WHEEL;
        const auto source = motion ? event.motion.windowID : event.button.windowID;
        if (source && source != windowId) return false;
        int width = 0, height = 0;
        if (!SDL_GetWindowSize(shell, &width, &height)) return false;
        const auto viewport = PlayerUiViewport::Fit(width, height);
        const int horizontal = viewport.Logical(motion ? event.motion.x : event.button.x);
        const int vertical = viewport.Logical(motion ? event.motion.y : event.button.y);
        const bool left = !motion && event.button.button == SDL_BUTTON_LEFT;
        if (scrollHeld_)
        {
            if (motion || (up && left)) Seek(vertical - scrollGrab_);
            if (up && left) EndMove();
            return true;
        }
        if (window_.IsMoving())
        {
            if (motion || (up && left)) window_.MoveTo(horizontal, vertical);
            if (up && left) EndMove();
            return true;
        }
        if (!down || !left || SDL_GetMouseFocus() != shell) return false;
        if (Inside(scrollBar_, horizontal, vertical))
        {
            if (vertical < track_.y) offset_ = std::max(0, offset_ - step_);
            else if (vertical >= track_.y + track_.height) offset_ = std::min(maximum_, offset_ + step_);
            else
            {
                scrollGrab_ = Inside(thumb_, horizontal, vertical) ? vertical - thumb_.y : thumb_.height / 2;
                Seek(vertical - scrollGrab_);
                scrollHeld_ = SDL_CaptureMouse(true);
            }
            ui.ResetInput();
            return true;
        }
        if (!window_.BeginMove(ui.Widgets(), horizontal, vertical)) return false;
        ui.ResetInput();
        if (!SDL_CaptureMouse(true)) window_.EndMove();
        return true;
    }

private:
    using Amount = std::optional<double>;
    Amount Scale(int first, int second) const
    {
        const auto left = columns_[first].peak, right = columns_[second].peak;
        return left && right ? Amount(std::max({328.0 / 32768.0, *left, *right})) : std::nullopt;
    }
    void BindMetrics(PlayerFrontend& ui, host::StandaloneSession& session, Data& data)
    {
        if (metricsDirty_)
        {
            const auto snapshot = last_.lock();
            columns_ = ready_ && snapshot ? war_statistics::Columns({session, *snapshot}, player_, rows_, selected_,
                static_cast<war_statistics::Branch>(tab_), static_cast<war_statistics::Duration>(duration_), readRing_)
                : std::array<war_statistics::Column, 8>{};
            metricsDirty_ = false;
        }
        const auto metric = [&](const char* field, const std::string& key, const char* token, Amount value, int places = 2) {
            data.Set(field, war_statistics::Filled(ui, key, token, value ? war_statistics::Number(*value, places) : words_.at("missing_value")));
        };
        const auto sum = [&](int column) { return columns_[column].total; };
        const auto compare = [&](const char* field, int first, int second, double tolerance) {
            data.Set(std::string(field) + "_known", sum(first).has_value() && sum(second).has_value());
            if (sum(first) && sum(second))
            {
                const auto difference = *sum(first) - *sum(second);
                data.Set(field, std::abs(difference) <= tolerance ? 3 : (tab_ == 0 ? difference < 0 : difference > 0) ? 2 : 1);
            }
        };
        const auto suffix = std::to_string(duration_ + 1);
        if (tab_ == 1)
        {
            metric("swm.max_top", "SWM_GRAPH_MAX_IC_VAL", "$MAX$", Scale(1, 0));
            metric("swm.max_bottom", "SWM_GRAPH_MAX_IC_VAL", "$MAX$", Scale(4, 5));
            metric("swm.our_province_damage", "SWM_GRAPH_TOTAL_DAMAGE_VAL", "$TOT$", sum(3));
            metric("swm.our_bombers_damage", "SWM_GRAPH_TOTAL_DAMAGE_VAL", "$TOT$", sum(2));
            metric("swm.their_province_damage", "SWM_GRAPH_TOTAL_DAMAGE_VAL", "$TOT$", sum(7));
            metric("swm.their_bombers_damage", "SWM_GRAPH_TOTAL_DAMAGE_VAL", "$TOT$", sum(6));
            metric("swm.our_province", "SWM_OUR_PROV_IC_LOSS_DESC_" + suffix, "$IC$", sum(1), 1);
            metric("swm.their_province", "SWM_THEIR_PROV_IC_LOSS_DESC_" + suffix, "$IC$", sum(5), 1);
            metric("swm.our_bombers", "SWM_OUR_BOMBERS_IC_LOSS_DESC_" + suffix, "$IC$", sum(4), 1);
            metric("swm.their_bombers", "SWM_THEIR_BOMBERS_IC_LOSS_DESC_" + suffix, "$IC$", sum(0), 1);
            return;
        }
        const bool naval = tab_ == 0;
        metric("swm.max_top", "SWM_GRAPH_MAX_IC_VAL", "$MAX$", Scale(0, naval ? 2 : 1));
        metric("swm.max_bottom", naval ? "SWM_GRAPH_MAX_IC_VAL" : "SWM_GRAPH_MAX_MAN_VAL", "$MAX$", naval ? Scale(3, 5) : Scale(2, 3));
        metric("swm.our_defender", "SWM_GRAPH_TOTAL_VAL", "$TOT$", sum(0));
        metric("swm.our_attacker", "SWM_GRAPH_TOTAL_VAL", "$TOT$", sum(2));
        metric("swm.their_defender", "SWM_GRAPH_TOTAL_VAL", "$TOT$", sum(naval ? 3 : 1));
        metric("swm.their_attacker", "SWM_GRAPH_TOTAL_VAL", "$TOT$", sum(naval ? 5 : 3));
        compare("swm.cmp_top", 0, naval ? 2 : 1, 8);
        compare("swm.cmp_bottom", naval ? 3 : 2, naval ? 5 : 3, naval ? 8 : 2);
        if (naval)
        {
            metric("swm.max_our_cargo", "SWM_GRAPH_MAX_TONS_VAL", "$MAX$", Scale(1, 1));
            metric("swm.max_their_cargo", "SWM_GRAPH_MAX_TONS_VAL", "$MAX$", Scale(4, 4));
            metric("swm.cargo_lost", "SWM_CARGO_LOST_DESC_" + suffix, "$NUM$", sum(1));
            metric("swm.cargo_sunk", "SWM_CARGO_SUNK_DESC_" + suffix, "$NUM$", sum(4));
        }
    }
    const Definition* Ink(int colour)
    {
        auto [ink, fresh] = inks_.try_emplace(colour);
        if (fresh)
        {
            ink->second.type = presentation::gui::WidgetType::ColorBox;
            ink->second.name = "swm_colour";
            for (int channel = 0; channel < 3; ++channel)
                ink->second.textColor[channel] = ((colour >> (16 - 8 * channel)) & 255) / 255.0f;
        }
        return &ink->second;
    }
    bool Chart(PlayerFrontend& ui, Rect bounds, const std::string& name)
    {
        struct Axis { const char* name; int column, paired; };
        static constexpr Axis axes[] = {{"linechart_our_convoy_ic",0,2},{"linechart_our_enemy_ic",2,0},{"linechart_our_convoy_cargo",1,1},
            {"linechart_their_convoy_ic",3,5},{"linechart_their_enemy_ic",5,3},{"linechart_their_convoy_cargo",4,4},
            {"linechart_our_province",1,0},{"linechart_our_bombers",0,1},{"linechart_their_province",5,4},{"linechart_their_bombers",4,5},
            {"linechart_ic_loss_to_us",0,1},{"linechart_ic_loss_to_them",1,0},{"linechart_man_loss_to_us",2,3},{"linechart_man_loss_to_them",3,2}};
        const auto axis = std::find_if(std::begin(axes), std::end(axes), [&](const auto& item) { return name == item.name; });
        if (axis == std::end(axes)) throw std::runtime_error("Unmapped native strategic warfare chart: " + name);
        const auto scale = Scale(axis->column, axis->paired);
        const auto& lines = columns_[axis->column].lines;
        if (!scale || lines.empty() || lines.size() != selected_.size() || bounds.width <= 1 || bounds.height <= 1) return false;
        for (const auto& line : lines)
        {
            Widget segment;
            segment.enabled = false; segment.hasClipRect = true; segment.clipRect = bounds;
            const auto* ink = Ink(line.first);
            const auto height = [&](double value) { return static_cast<int>((bounds.height - 1) * std::floor(value / *scale * 100) / 100); };
            int previous = height(line.second.front());
            for (int offset = 0; offset < bounds.width; ++offset)
            {
                const double sample = static_cast<double>(offset) * (line.second.size() - 1) / (bounds.width - 1);
                const auto index = static_cast<std::size_t>(sample);
                const auto next = std::min(index + 1, line.second.size() - 1);
                const int current = static_cast<int>(std::lround(height(line.second[index]) + (sample - index) *
                    (height(line.second[next]) - height(line.second[index]))));
                segment.definition = Ink(0);
                segment.rect = {bounds.x + offset, bounds.y + bounds.height - 3 - std::max(previous, current), 1, 5 + std::abs(previous - current)};
                Add(ui, segment, layer + 1);
                segment.definition = ink; ++segment.rect.y; segment.rect.height -= 2;
                Add(ui, segment, layer + 2);
                previous = current;
            }
        }
        return true;
    }
    static Rect Intersect(Rect first, Rect second)
    {
        const int left = std::max(first.x, second.x), top = std::max(first.y, second.y);
        return {left, top, std::max(0, std::min(first.x + first.width, second.x + second.width) - left),
            std::max(0, std::min(first.y + first.height, second.y + second.height) - top)};
    }
    static bool Inside(Rect rect, int horizontal, int vertical)
    {
        return horizontal >= rect.x && horizontal < rect.x + rect.width && vertical >= rect.y && vertical < rect.y + rect.height;
    }
    void Seek(int top)
    {
        const int travel = track_.height - thumb_.height;
        if (travel > 0) offset_ = static_cast<int>(std::lround(static_cast<double>(std::clamp(top - track_.y, 0, travel)) * maximum_ / travel));
    }
    static void Add(PlayerFrontend& ui, Widget widget, int base)
    {
        widget.zOrder += base;
        widget.order = ui.extraWidgets.size();
        ui.extraWidgets.push_back(std::move(widget));
    }
    void EndMove()
    {
        if (window_.IsMoving() || scrollHeld_) { window_.EndMove(); scrollHeld_ = false; SDL_CaptureMouse(false); }
    }
    void Sync(host::StandaloneSession& session, Id player)
    {
        const auto published = session.IsReady() ? session.Runtime().AcquireQuerySnapshot() : nullptr;
        const auto previous = last_.lock();
        if (published && published == previous && session_ == &session && player_ == player) return;
        const auto* catalog = session.IsReady() ? &session.Catalog() : nullptr;
        const bool restart = session_ != &session || catalog_ != catalog || player_ != player || !published ||
            (published && (published->Publication() <= stamp_.publication || published->Tick() < stamp_.tick));
        if (restart)
        {
            tab_ = duration_ = 0;
            offset_ = 0;
            selected_.clear();
            selectInitial_ = true;
            flags_.clear();
            flagDirectory_.clear();
            flagExtension_.clear();
            if (catalog)
                for (const auto& asset : session.PresentationAssets())
                    if (asset.canonicalName == "dillen.presentation.player_topbar.flag")
                    {
                        const auto directory = asset.properties.find("flag_directory"), extension = asset.properties.find("flag_extension");
                        if (directory != asset.properties.end() && extension != asset.properties.end())
                        { flagDirectory_ = directory->second; flagExtension_ = extension->second; }
                        break;
                    }
        }
        session_ = &session; catalog_ = catalog; player_ = player; last_ = published;
        stamp_ = published ? published->Stamp() : runtime::WorldQueryStamp{};
        ready_ = false;
        metricsDirty_ = true;
        rows_.clear();
        receipts_.clear();
        clock_.reset();
        if (!published || !published->IsPublished()) return;
        const war_statistics::Reading reading{session, *published};
        ready_ = reading.Is(player, kernel::StableEntityTypeId("dillen.country"));
        if (!ready_) return;
        clock_.emplace(reading);
        rows_ = war_statistics::ReadRows(reading, player, *clock_);
        if (!rows_.empty()) receipts_ = war_statistics::Receipts(reading, player, *clock_);
        std::set<Id> keep;
        for (const auto& row : rows_)
            if (selectInitial_ ? row.present : selected_.count(row.enemy) != 0) keep.insert(row.enemy);
        selected_ = std::move(keep);
        selectInitial_ = false;
    }
    const std::filesystem::path& Flag(PlayerFrontend& ui, const std::string& tag)
    {
        auto [found, fresh] = flags_.try_emplace(tag);
        if (fresh && !flagDirectory_.empty() && !flagExtension_.empty() && tag.size() == 3 &&
            tag.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") == std::string::npos)
        {
            auto path = ui.Interpreter().ResolveAssetPath(flagDirectory_ / (tag + flagExtension_), "Dillen-Game/presentation");
            std::error_code error;
            if (std::filesystem::is_regular_file(path, error)) found->second = std::move(path);
        }
        return found->second;
    }
    void Note(PlayerFrontend& ui, Rect bounds, const std::string& name, const std::string& note) const
    {
        Text label;
        label.definition = chartNote_;
        label.font = chartNote_->font;
        label.fontSize = chartNote_->fontSize > 0 ? chartNote_->fontSize : 12;
        label.rect = bounds;
        label.rect.y += std::max(0, (bounds.height - label.fontSize) / 2);
        label.rect.height = label.fontSize + 2;
        label.hasClipRect = true; label.clipRect = bounds;
        label.alignment = presentation::gui::GuiTextAlignment::Center;
        std::copy_n(chartNote_->textColor, 3, label.color);
        label.zOrder = layer + 2; label.listName = name; label.text = note;
        ui.extraText.push_back(std::move(label));
    }
    const war_statistics::Receipt* LatestReceipt() const
    {
        if (!clock_ || !clock_->now || selected_.empty() || tab_ == 1) return nullptr;
        const war_statistics::Receipt* latest = nullptr;
        const auto perDay = clock_->calendar.unitsPerDay;
        for (const auto& receipt : receipts_)
        {
            if (receipt.branch != static_cast<war_statistics::Branch>(tab_) || !perDay) continue;
            const auto inPeriod = [&](const Row& row) {
                if (!selected_.count(row.enemy) || !receipt.peers.count(row.enemy)) return false;
                if (row.present && row.lastPeace && receipt.units <= *row.lastPeace) return false;
                if (!row.present && !row.lastPeace) return duration_ == 2;
                const auto through = row.present ? *clock_->now : static_cast<std::uint64_t>(*row.lastPeace);
                if (static_cast<std::uint64_t>(receipt.units) > through) return false;
                const auto daysAgo = through / perDay - static_cast<std::uint64_t>(receipt.units) / perDay;
                return duration_ == 2 || daysAgo < (duration_ == 0 ? 30u : 360u);
            };
            if (std::none_of(rows_.begin(), rows_.end(), inPeriod)) continue;
            if (!latest || std::tie(receipt.units, receipt.sequence, receipt.source) > std::tie(latest->units, latest->sequence, latest->source))
                latest = &receipt;
        }
        return latest;
    }
    void AppendReceipt(PlayerFrontend& ui, Widget& slot, const war_statistics::Receipt& receipt) const
    {
        Text label;
        label.definition = receiptNote_; label.font = receiptNote_->font; label.wrap = true;
        label.fontSize = receiptNote_->fontSize > 0 ? receiptNote_->fontSize : 12;
        label.text = words_.at(tab_ == 0 ? "convoy_receipt" : "land_receipt");
        if (receipt.transportDelta)
        {
            auto delta = words_.at("convoy_transport_delta");
            if (const auto at = delta.find("$DELTA$"); at != std::string::npos) delta.replace(at, 7, war_statistics::Number(*receipt.transportDelta));
            label.text += delta;
        }
        if (receipt.fields.count("$IMPACT$")) label.text += words_.at("convoy_impact");
        for (const auto& [token, value] : receipt.fields)
            if (const auto at = label.text.find(token); at != std::string::npos)
                label.text.replace(at, token.size(), token == "$VICTIM$" ? war_statistics::Local(ui, value) : value);
        const auto lines = 4 + static_cast<int>(receipt.transportDelta.has_value()) + static_cast<int>(receipt.fields.count("$IMPACT$"));
        const int height = std::min({receiptNote_->rect.height, slot.rect.height, lines * (label.fontSize + 3)});
        slot.rect.height -= height;
        label.rect = {slot.rect.x, slot.rect.y + slot.rect.height, slot.rect.width, height};
        label.hasClipRect = true; label.clipRect = slot.hasClipRect ? Intersect(slot.clipRect, label.rect) : label.rect;
        std::copy_n(receiptNote_->textColor, 3, label.color);
        label.zOrder = layer + 2; label.listName = "swm.receipt"; label.listItemId = receipt.source.value;
        ui.extraText.push_back(std::move(label));
    }
    void AppendRows(PlayerFrontend& ui, const Widget& slot, Rect screen)
    {
        viewport_ = Intersect(slot.rect, slot.hasClipRect ? Intersect(slot.clipRect, screen) : screen);
        if (!viewport_.width || !viewport_.height) return;
        step_ = std::max(1, entry_.Definition()->rect.height + slot.definition->spacing);
        maximum_ = std::max(0, static_cast<int>(rows_.size()) * step_ - slot.definition->spacing - slot.rect.height);
        offset_ = std::clamp(offset_, 0, maximum_);
        if (maximum_ > 0) AppendScrollBar(ui, slot, screen);
        for (int index = offset_ / step_; index < static_cast<int>(rows_.size()); ++index)
        {
            const auto& row = rows_[index];
            const int top = slot.rect.y + index * step_ - offset_;
            if (top >= viewport_.y + viewport_.height) break;
            Data data;
            const auto& flag = Flag(ui, row.tag);
            data.Set("swm.flag", !flag.empty());
            data.Set("swm.colour", row.colour.has_value());
            data.Set("swm.present", row.present);
            data.Set("swm.country", row.tag.empty() ? words_.at("unknown") : war_statistics::Local(ui, row.tag));
            data.Set("swm.begin", war_statistics::Filled(ui, "SWM_RECORDS_BEGIN_DATE", "$DATE$", row.begin.empty() ? words_.at("unknown") : row.begin));
            data.Set("swm.end", war_statistics::Filled(ui, "SWM_RECORDS_END_DATE", "$DATE$",
                row.present ? war_statistics::Local(ui, "SWM_RECORDS_TODAY") : row.end.empty() ? words_.at("unknown") : row.end));
            auto context = ui.Context(data);
            context.rootClientRect = slot.rect;
            context.windowOffsetY = top - slot.rect.y;
            const auto stamp = [&](auto& item) {
                item.listName = listName; item.listItemId = row.enemy.value; item.listIndex = index;
                item.clipRect = item.hasClipRect ? Intersect(item.clipRect, viewport_) : viewport_;
                item.hasClipRect = true;
            };
            for (auto widget : entry_.ResolveLayout(context))
            {
                if (!widget.visible || !widget.definition) continue;
                stamp(widget);
                widget.depth += slot.depth + 1;
                if (widget.definition->type == presentation::gui::WidgetType::Checkbox)
                    widget.sourcedFrame = selected_.count(row.enemy) ? 2 : 1;
                if (widget.definition->name == "country_flag")
                {
                    auto masked = widget;
                    masked.zOrder += layer + 3;
                    ui.maskedSprites.push_back({std::move(masked), flag});
                }
                if (widget.definition->name == "color_icon" && row.colour)
                {
                    auto swatch = widget;
                    swatch.definition = Ink(*row.colour);
                    const int inset = widget.rect.width / 6;
                    swatch.rect = {widget.rect.x + inset, widget.rect.y + inset, widget.rect.width - 2 * inset, widget.rect.height - 2 * inset};
                    Add(ui, std::move(swatch), layer + 4);
                }
                Add(ui, std::move(widget), layer + 3);
            }
            for (auto label : entry_.BuildTextCommands(context))
            {
                stamp(label); label.zOrder += layer + 5;
                ui.extraText.push_back(std::move(label));
            }
        }
    }

    void AppendScrollBar(PlayerFrontend& ui, const Widget& slot, Rect screen)
    {
        const auto* bar = ui.Interpreter().FindTemplate(slot.definition->scrollBarName);
        if (!bar) return;
        const auto context = ui.Context(ui.data);
        const auto piece = [&](const std::string& name) {
            Widget part;
            for (const auto& child : bar->children)
            {
                if (child.name != name) continue;
                const auto* sprite = ui.Interpreter().FindSprite(child.spriteName);
                int width = 0, height = 0;
                if (!sprite || !context.textureSize(child.spriteName, width, height)) break;
                part.definition = &child;
                part.rect = presentation::gui::ResolveSpriteFrameSourceRect(*sprite, width, height, 1);
                part.rect.x = slot.rect.x + slot.rect.width;
                part.hasClipRect = true; part.clipRect = screen;
                break;
            }
            return part;
        };
        auto up = piece("upButton"), down = piece("downButton"), track = piece(bar->trackName), thumb = piece(bar->sliderName);
        if (!up.definition || !down.definition || !track.definition || !thumb.definition) return;
        up.rect.y = slot.rect.y;
        down.rect.y = slot.rect.y + slot.rect.height - down.rect.height;
        track.rect.y = up.rect.y + up.rect.height; track.rect.height = down.rect.y - track.rect.y;
        if (track.rect.height <= thumb.rect.height) return;
        const int width = std::max({up.rect.width, down.rect.width, track.rect.width, thumb.rect.width});
        scrollBar_ = Intersect({up.rect.x, slot.rect.y, width, slot.rect.height}, screen);
        track.rect.width = width; track_ = track.rect;
        thumb.rect.y = track_.y + static_cast<int>(static_cast<std::int64_t>(offset_) * (track_.height - thumb.rect.height) / maximum_);
        thumb_ = thumb.rect;
        for (const auto& part : {track, up, down, thumb}) Add(ui, part, layer + 6);
    }

    bool open_ = false, ready_ = false, selectInitial_ = true, metricsDirty_ = true;
    Window window_, entry_;
    const Definition* chartNote_ = nullptr;
    const Definition* receiptNote_ = nullptr;
    host::StandaloneSession* session_ = nullptr;
    const kernel::FrozenRuntimeCatalog* catalog_ = nullptr;
    Id player_{};
    std::weak_ptr<const war_statistics::Snapshot> last_;
    runtime::WorldQueryStamp stamp_{};
    std::optional<war_statistics::Clock> clock_;
    std::vector<Row> rows_;
    std::set<Id> selected_;
    std::vector<war_statistics::Receipt> receipts_;
    war_statistics::RingReader readRing_;
    std::array<war_statistics::Column, 8> columns_{};
    std::map<std::string, std::string> words_;
    std::size_t tab_ = 0, duration_ = 0;
    int offset_ = 0, maximum_ = 0, step_ = 1;
    Rect viewport_{}, scrollBar_{}, track_{}, thumb_{};
    bool scrollHeld_ = false;
    int scrollGrab_ = 0;
    std::filesystem::path flagDirectory_;
    std::string flagExtension_;
    std::map<std::string, std::filesystem::path> flags_;
    std::map<std::string, Definition> chartHits_;
    std::map<int, Definition> inks_;
};

}
