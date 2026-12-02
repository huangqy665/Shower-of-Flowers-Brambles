#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "../native_world_inspector.hpp"
#include "dds_image.hpp"
#include "fixed_point.hpp"
#include "frontend.hpp"
#include "research_readings.hpp"

namespace dillen::apps {

class ResearchPanelCheck
{
    using Value = kernel::MechanismValue;
    using Widget = presentation::gui::GuiResolvedWidget;
    using Icons = std::multiset<std::pair<std::uint64_t, std::string>>;
    static void Require(bool ok, const std::string& why)
    { if (!ok) throw std::runtime_error("research panel: " + why); }
    template<class Type> static const Type* As(const Value* value)
    { return value ? std::get_if<Type>(&value->data) : nullptr; }
    static const Widget* WidgetAt(const PlayerFrontend& front, const std::string& name, const std::string& list = {}, std::uint64_t id = 0)
    {
        const auto found = std::find_if(front.extraWidgets.begin(), front.extraWidgets.end(), [&](const auto& item) {
            return item.visible && item.definition && item.definition->name == name && item.listName == list && item.listItemId == id;
        });
        return found == front.extraWidgets.end() ? nullptr : &*found;
    }
    static std::string TextAt(const PlayerFrontend& front, const std::string& name, const std::string& list = {}, std::uint64_t id = 0)
    {
        const auto found = std::find_if(front.extraText.begin(), front.extraText.end(), [&](const auto& text) {
            return text.definition && text.definition->name == name && text.listName == list && text.listItemId == id;
        });
        return found == front.extraText.end() ? std::string{} : found->text;
    }
    static std::string Visible(const PlayerFrontend& front, const std::string& name, const std::string& list = {}, std::uint64_t id = 0)
    { return presentation::gui::GuiTextGlyphRepertoire(TextAt(front, name, list, id), front.Interpreter()); }

public:
    static void Frame(const PlayerFrontend& front, const host::StandaloneSession& session, kernel::EntityId player,
        const std::string& folder, const std::string& selection = {})
    {
        static const std::map<std::string, int> totals{
            {"infantry_folder",30}, {"armour_folder",32}, {"smallship_folder",22}, {"submarine_and_anti_submarine_folder",16},
            {"capitalship_folder",26}, {"bomber_folder",23}, {"fighter_folder",16}, {"industry_folder",32},
            {"sophisticated_equipment_folder",14}, {"secretweapon_folder",17}, {"theory_folder",17},
            {"land_doctrine_folder",24}, {"naval_doctrine_folder",24}, {"air_doctrine_folder",29}};
        const auto& gui = front.Interpreter();
        const auto widget = [&](const std::string& name, const std::string& list = "", std::uint64_t id = 0) -> const Widget* {
            const auto found = std::find_if(front.extraWidgets.begin(), front.extraWidgets.end(), [&](const Widget& item) {
                return item.visible && item.definition && item.definition->name == name && item.listName == list && item.listItemId == id;
            });
            return found == front.extraWidgets.end() ? nullptr : &*found;
        };
        const auto* tree = widget("tech_tree");
        const auto* footer = widget("tech_categories");
        Require(tree && totals.count(folder), "not a native research folder: " + folder);
        Require((footer != nullptr) == selection.empty() && (widget("tech_details") != nullptr) == !selection.empty(), "footer/detail switch");
        for (const auto& [key, count] : totals)
        {
            const auto* tab = widget("techtree_" + key);
            Require(tab && tab->sourcedFrame == (key == folder ? 2 : 1), "folder frame: " + key);
        }
        const auto technology = kernel::StableStaticDefinitionTypeId("dillen.technology.definition");
        const auto groups = kernel::StableStaticDefinitionTypeId("dillen.technology.category_group");
        std::set<std::string> categories;
        for (const auto& def : session.StaticDefinitions().All())
        {
            if (def.type != groups) continue;
            const auto& group = std::get<std::string>(def.fields.at("source_key").data);
            if (group != "practical" && group != "theoretical") continue;
            const auto& members = std::get<Value::List>(def.fields.at("members").data);
            Require(members.size() == (group == "practical" ? 23u : 25u), group + " count");
            for (const auto& member : members) categories.insert(std::get<std::string>(member.data));
        }
        Require(categories.size() == 48, "knowledge definitions");
        Icons expected, actual;
        std::size_t cards = 0, definitions = 0, placed = 0;
        const kernel::StaticDefinition* selectedDefinition = nullptr;
        for (const auto& def : session.StaticDefinitions().All())
        {
            if (def.type != technology) continue;
            ++definitions;
            const auto& key = std::get<std::string>(def.fields.at("source_key").data);
            const auto* pos = gui.FindPosition(key + "_position");
            if (pos) ++placed;
            const bool card = pos && std::get<std::string>(def.fields.at("folder").data) == folder;
            const bool selected = key == selection;
            if (selected) selectedDefinition = &def;
            if (!card && !selected) continue;
            const auto id = def.id.value;
            if (card)
            {
                ++cards;
                const auto* row = widget("tech_entry", "tech_tree", id);
                Require(row && row->rect.x == tree->rect.x + pos->x && row->rect.y == tree->rect.y + pos->y, "native card position: " + key);
            }
            const auto icons = [&](bool small) {
                const auto suffix = small ? "_small" : "";
                const auto& finish = std::get<std::string>(def.fields.at("on_completion").data);
                const auto* icon = widget("icon_finish_type", small ? "tech_tree" : "", small ? id : 0);
                Require(icon && icon->rect.width > 0 && icon->rect.height > 0 && icon->spriteName == "icon_" + finish + suffix,
                    "completion icon: " + key);
                const auto found = def.fields.find("research_bonus_from");
                if (found == def.fields.end()) return;
                for (const auto& group : std::get<Value::List>(found->second.data))
                    for (const auto& [name, weight] : std::get<Value::Object>(group.data))
                        if (categories.count(name)) expected.emplace(id, "icon_" + name + suffix);
            };
            if (card) icons(true);
            if (selected) icons(false);
        }
        Require(definitions == 329 && placed == 322 && cards == static_cast<std::size_t>(totals.at(folder)), "catalog/placed/folder totals");
        const auto* rules = session.StaticDefinitions().Find(kernel::StableStaticDefinitionTypeId("dillen.technology.rules"), "dillen.technology.rules.native");
        Require(rules && std::get<std::int64_t>(rules->fields.at("catalog_technology_count").data) == static_cast<std::int64_t>(definitions),
            "the daily research rules and the loaded technology catalog have different sizes");
        Require(selection.empty() || selectedDefinition, "unknown selected key: " + selection);
        NativeWorldInspector inspector(session);
        const auto* knowledge = inspector.Field(player, "dillen.country.projects", "knowledge");
        std::set<std::string> seen;
        int rows = 0;
        for (const auto& item : front.extraWidgets)
        {
            if (!item.visible || !item.definition) continue;
            const auto& name = item.definition->name;
            if (name == "tech_entry" && item.listName == "tech_tree") ++rows;
            if (name == "tech_icon" && item.listName == "input_box")
            {
                Require(item.rect.width > 0 && item.rect.height > 0, "empty input texture: " + item.spriteName);
                actual.emplace(item.listItemId, item.spriteName);
            }
            if (name != "tech_cat_icon" || item.listName != "tech_categories") continue;
            Require(footer && item.spriteName.compare(0, 5, "icon_") == 0, "unexpected knowledge icon");
            const auto key = item.spriteName.substr(5);
            const auto* pos = gui.FindPosition(key + "_position");
            Require(categories.count(key) && seen.insert(key).second && pos && item.rect.width > 0 && item.rect.height > 0
                && item.rect.x == footer->rect.x + pos->x + item.definition->rect.x
                && item.rect.y == footer->rect.y + pos->y + item.definition->rect.y, "knowledge identity/position: " + key);
            const auto* member = inspector.Member(knowledge, key);
            const auto* decimal = As<double>(member);
            const auto* integer = As<std::int64_t>(member);
            const auto amount = decimal ? *decimal : integer ? static_cast<double>(*integer) : -1.0;
            const bool known = std::isfinite(amount) && amount >= 0;
            const auto* bar = widget("tech_skill_indicator", "tech_categories", item.listItemId);
            Require(known == (bar != nullptr), "unknown versus zero: " + key);
            if (bar) Require(bar->sourcedFrame == (amount == 0 ? 1 : 1 + static_cast<int>(std::clamp(amount, 1.0, 20.0))), "skill frame: " + key);
            const auto label = std::find_if(front.extraText.begin(), front.extraText.end(), [&](const auto& text) {
                return text.definition && text.definition->name == "skill" && text.listName == "tech_categories" && text.listItemId == item.listItemId;
            });
            Require(known == (label != front.extraText.end()), "skill text presence: " + key);
            if (known)
            {
                std::ostringstream expectedText;
                if (amount < 0.1) expectedText << '-';
                else expectedText << std::fixed << std::setprecision(1) << std::floor(amount * 10.0) / 10.0;
                Require(label->text == expectedText.str(), "country skill value: " + key);
            }
        }
        Require(rows == totals.at(folder) && expected == actual, "card rows or input sprites: " + folder);
        Require(seen.size() == (footer ? 48u : 0u), "knowledge rows");
        const auto photo = std::filesystem::path("Dillen-Game/presentation/gfx/pictures/tech") / (selection + ".tga");
        const bool hasPhoto = !selection.empty() && std::filesystem::is_regular_file(photo);
        Require(hasPhoto == (widget("photo") != nullptr) && hasPhoto == (widget("tech_photo_overlay") != nullptr), "photo/overlay visibility");
        std::size_t photos = 0;
        for (const auto& image : front.images)
            if (image.source.parent_path() == photo.parent_path())
            {
                Require(image.widget.visible && image.widget.definition && image.widget.definition->name == "photo" && image.source == photo,
                    "not the selected technology photograph");
                ++photos;
            }
        Require(photos == (hasPhoto ? 1u : 0u), "real photo bindings");
        if (footer)
            for (const auto* name : {"label_land","label_naval","label_air","label_doctrines","label_industry","label_secret"})
            {
                const auto* label = widget(name);
                Require(label && !TextAt(front, name).empty() && TextAt(front, name) != label->definition->text
                    && TextAt(front, name) == front.localize(label->definition->text),
                    std::string("native knowledge footer label: ") + name);
            }
        if (!selection.empty())
        {
            const auto* list = widget("effects");
            Require(list && list->rect.width > 0 && list->rect.height > 0, "missing native effect list");
            const auto* initialized = As<bool>(inspector.Field(player, "dillen.country.projects", "technology_initialized"));
            const auto* levels = inspector.Field(player, "dillen.country.projects", "levels");
            Require(initialized && *initialized && As<Value::Object>(levels), "detail has no initialized level table");
            const auto* entry = inspector.Member(levels, selection);
            const auto* stored = As<std::int64_t>(entry);
            Require(!entry || (stored && *stored >= 0), "invalid frozen level: " + selection);
            const double level = stored ? static_cast<double>(*stored) : 0.0;
            if (!entry)
            {
                const auto* queue = As<Value::List>(inspector.Field(player, "dillen.country.projects", "research"));
                const auto* start = widget("start");
                Require(queue && start, "missing queue or detail start control");
                const bool queued = std::any_of(queue->begin(), queue->end(), [&](const Value& project) {
                    const auto* key = As<std::string>(inspector.Member(&project, "key"));
                    return key && *key == selection;
                });
                Require(start->enabled == queued, "display-only level changed research admission: " + selection);
            }
            std::vector<std::string> rendered;
            for (const auto& label : front.extraText)
                if (label.listName == "effects")
                {
                    Require(label.definition && label.definition->name == "text" && label.definition->textSource == "research.effect"
                        && label.listItemId > 0 && widget("detail_entry", "effects", label.listItemId) && label.hasClipRect
                        && label.clipRect.width <= list->rect.width && label.clipRect.height <= list->rect.height, "effect row escaped native list");
                    if (std::max(label.rect.x, label.clipRect.x) < std::min(label.rect.x + label.rect.width, label.clipRect.x + label.clipRect.width)
                        && std::max(label.rect.y, label.clipRect.y) < std::min(label.rect.y + label.rect.height, label.clipRect.y + label.clipRect.height))
                        rendered.push_back(presentation::gui::GuiTextGlyphRepertoire(label.text, gui));
                }
            const auto trim = [](std::string_view value) -> std::string_view {
                const auto first = value.find_first_not_of(" \t\r\n");
                return first == value.npos ? std::string_view{} : value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
            };
            const auto localized = [&](const char* key) {
                const auto text = presentation::gui::GuiTextGlyphRepertoire(front.localize(key), gui);
                Require(!trim(text).empty() && trim(text) != key, std::string("missing effect localisation: ") + key);
                return text;
            };
            const auto hasEffect = [&](const char* labelKey, const std::string& value, bool wholeValue = false) {
                const auto text = localized(labelKey);
                const auto label = trim(text);
                return std::any_of(rendered.begin(), rendered.end(), [&](const std::string& row) {
                    const auto at = row.find(label);
                    if (at == row.npos) return false;
                    const auto rest = trim(std::string_view(row).substr(at + label.size()));
                    return wholeValue ? rest == trim(value) : rest.find(value) != rest.npos;
                });
            };
            if (selection == "gun_base")
            {
                const auto* units = As<Value::List>(research::Get(selectedDefinition->fields, "activate_unit"));
                Require(units && std::any_of(units->begin(), units->end(), [](const Value& item) {
                    const auto* key = As<std::string>(&item);
                    return key && *key == "artillery_brigade";
                }), "gun_base does not declare artillery_brigade");
                Require(hasEffect("ENABLE_UNIT_TECH", localized("artillery_brigade"), true), "missing frozen gun_base artillery unlock row");
            }
            if (selection == "militia_support" || selection == "infantry_research")
            {
                std::ostringstream amount;
                if (selection == "militia_support")
                    amount << '+' << std::fixed << std::setprecision(2) << 0.5 * (level + 1);
                else
                    amount << std::fixed << std::setprecision(1) << -10.0 * (level + 1) << '%';
                Require(hasEffect(selection == "militia_support" ? "DEFENSIVENESS" : "DECAY", amount.str()), "missing localised level-scaled effect row: " + selection);
            }
            const auto desc = front.localize(selection + "_desc"), name = front.localize(selection);
            Require(TextAt(front, "desc") == (desc == selection + "_desc" ? "" : desc)
                && (name == selection ? TextAt(front, "name").empty() : TextAt(front, "name").find(name) == 0)
                && (name == selection || !TextAt(front, "name_expl").empty()), "description or model name not bound to the selected level");
        }
    }

    struct Allocation
    {
        std::uint64_t publication = 0;
        std::int64_t revision = 0;
        ResearchLeadershipDrag::Shares shares{}, efficiencies{};
        std::optional<std::int64_t> grossMilli, netMilli, projectedResearch;
        std::optional<double> dailyBudget;
        int locks = 0;
        std::string source, status;
    };
    static Allocation ReadAllocation(const host::StandaloneSession& session, kernel::EntityId player)
    {
        NativeWorldInspector inspector(session);
        const auto field = [&](const char* key) { return inspector.Field(player, "dillen.country.political_leadership", key); };
        const auto integer = [](const Value* value) {
            const auto* result = As<std::int64_t>(value);
            Require(result != nullptr, "missing allocation integer");
            return *result;
        };
        Allocation result;
        research::Clock clock;
        clock.ReadFrom(session, session.Runtime().Query().Tick(), [&](kernel::EntityId owner, const char* key) {
            return inspector.Field(owner, "dillen.world.clock", key);
        });
        const auto* receipt = field("leadership");
        result.grossMilli = clock.Gross(receipt);
        const auto* state = As<std::string>(inspector.Member(receipt, "status"));
        const auto* net = As<std::int64_t>(inspector.Member(receipt, "net_milli"));
        if (result.grossMilli && state && *state == "complete" && net) result.netMilli = *net;
        const auto* researchSlot = inspector.Member(field("projection"), "research");
        if (const auto* points = As<std::int64_t>(inspector.Member(researchSlot, "allocated_q15"))) result.projectedResearch = *points;
        result.dailyBudget = research::Number(inspector.Field(player, "dillen.country.projects", "research_allocation"));
        if (const auto* mask = As<std::int64_t>(inspector.Member(inspector.Field(player, "dillen.country.supply", "allocation"), "ic_slider_locks")))
            result.locks = static_cast<int>(*mask & 15);
        result.publication = session.Runtime().Query().Stamp().publication;
        const auto* allocation = field("allocation");
        result.revision = integer(inspector.Member(allocation, "revision"));
        result.status = inspector.Text(field("allocation_status"));
        result.source = inspector.Text(inspector.Member(allocation, "source"));
        const auto* slots = inspector.Member(allocation, "slots");
        for (std::size_t index = 0; index < result.shares.size(); ++index)
        {
            const auto* row = inspector.Member(slots, ResearchLeadershipDrag::screenKeys[index]);
            result.shares[index] = integer(inspector.Member(row, "share_q15"));
            result.efficiencies[index] = integer(inspector.Member(row, "efficiency_q15"));
        }
        return result;
    }
    static void PointRules()
    {
        using Budget = ResearchLeadershipDrag;
        research::Clock clock;
        clock.now = 24;
        clock.calendar.unitsPerDay = 24;
        Value::Object fields{{"day",Value(std::int64_t{1})},{"gross_status",Value("complete")},
            {"net_milli",Value(std::int64_t{1362})},{"declared_gross_milli",Value(std::int64_t{2362})}};
        const auto gross = [&] { const Value receipt(fields); return clock.Gross(&receipt); };
        Require(!gross(), "net or partial declared gross used as authority");
        fields["gross_milli"] = Value(std::int64_t{2362});
        Require(gross() == 2362, "gross confused with net leadership");
        fields["gross_status"] = Value("partial");
        Require(!gross(), "partial gross used as a real budget");
        fields["gross_status"] = Value("complete");
        clock.now = 48;
        Require(!gross(), "previous-day gross accepted");
        clock.now = 24;
        fields["gross_milli"] = Value(std::int64_t{0});
        Require(gross() == 0, "known zero gross confused with missing gross");
        for (int row = 0; row < 4; ++row)
        {
            Budget edit;
            edit.row = row;
            edit.original.fill(Budget::scale / 4);
            const auto locked = (row + 1) % 4;
            edit.locks = 1 << locked;
            for (const auto total : {2362,23184})
            {
                edit.grossMilli = total;
                const auto target = Budget::Cents(total, edit.original[row]) + 1;
                edit.MoveToCents(target);
                Require(Budget::Cents(total, edit.preview[row]) == target && edit.preview[locked] == edit.original[locked]
                    && std::accumulate(edit.preview.begin(), edit.preview.end(), std::int64_t{}) == Budget::scale, "point step or locked redistribution");
                Require(edit.NativePair(0) % 65536 == edit.preview[3] && edit.NativePair(0) / 65536 == edit.preview[2]
                    && edit.NativePair(2) % 65536 == edit.preview[1] && edit.NativePair(2) / 65536 == edit.preview[0], "native slot packing");
            }
        }
    }
    static void LeadershipControls(const PlayerFrontend& front, const host::StandaloneSession& session, kernel::EntityId player)
    {
        PointRules();
        Require(session.FindNativeEffectCommand("game.technology.algorithms", "set_research_leadership") != nullptr, "leadership command not registered");
        const auto allocation = ReadAllocation(session, player);
        const auto& gui = front.Interpreter();
        const auto* background = WidgetAt(front, "bg_technology");
        Require(background != nullptr, "missing technology backdrop");
        const auto image = presentation::LoadDds(gui.ResolveTexture("GFX_bg_technology", "Dillen-Game/presentation").string());
        Require(image && image.width == 1024 && image.height == 768, "native DDS backdrop");
        Require(ResearchLeadershipDrag::Points(ResearchLeadershipDrag::Cents(2362, 8192)) == "0.59"
            && ResearchLeadershipDrag::Points(ResearchLeadershipDrag::Cents(23184, 8192)) == "5.80", "four-slot gross scale");
        NativeWorldInspector inspector(session);
        const auto* locks = As<std::int64_t>(inspector.Member(inspector.Field(player, "dillen.country.supply", "allocation"), "ic_slider_locks"));
        for (int row = 0; row < 4; ++row)
        {
            const Widget* thumb = nullptr;
            const Widget* track = nullptr;
            for (const auto& item : front.extraWidgets)
            {
                if (!item.visible || !item.definition || item.listName != "country_leadership_sliders" || item.listIndex != row) continue;
                Require(item.listItemId == static_cast<std::uint64_t>(row + 1), "leadership row ID");
                if (item.definition->name == "ds_SliderButton") thumb = &item;
                if (item.definition->name == "ds_TrackButton") track = &item;
            }
            const bool hasRange = allocation.grossMilli && *allocation.grossMilli > 0;
            Require(track && (thumb != nullptr) == hasRange, "missing/zero gross slider range");
            if (thumb) Require(thumb->definition->draggable && thumb->definition->dragAxis == "x"
                && thumb->definition->dragTrackName == track->definition->name && thumb->zOrder > track->zOrder
                && thumb->definition->actions.onDragStart == "economy.leadership_drag" && thumb->definition->actions.onDrag == "economy.leadership_drag"
                && thumb->definition->actions.onDragEnd == "economy.leadership_drag", "native thumb/track action");
            const auto id = static_cast<std::uint64_t>(row + 1);
            const auto* left = WidgetAt(front, "ds_upButton", "country_leadership_sliders", id);
            const auto* right = WidgetAt(front, "ds_downButton", "country_leadership_sliders", id);
            Require(left && right && left->rect.width == 16 && right->rect.width == 16
                && left->definition->actions.onClick == "economy.leadership_less" && right->definition->actions.onClick == "economy.leadership_more"
                && left->rect.x + 16 == track->rect.x && right->rect.x == track->rect.x + track->rect.width, "native end buttons/track");
            for (const auto* end : {left, right})
            {
                const auto key = end == left ? "techslider_leftbutton" : "techslider_rightbutton";
                const auto* sprite = gui.FindSprite(key);
                const auto button = presentation::LoadDds(gui.ResolveTexture(key, "Dillen-Game/presentation").string());
                Require(end->definition->spriteName == key && sprite && sprite->frameCount == 1 && button && button.width == 16 && button.height == 16
                    && button.rgba[(8 * 16 + 8) * 4 + 3] == 255, "original end-button DDS/frame");
                const int horizontal = end->rect.x + 8 - background->rect.x, vertical = end->rect.y + 8 - background->rect.y;
                Require(horizontal == (end == left ? 64 : 228) && vertical == 174 + 45 * row, "end button not over its DDS socket");
                const auto pixel = (vertical * image.width + horizontal) * 4;
                Require(image.rgba[pixel] == 0 && image.rgba[pixel+1] == 0 && image.rgba[pixel+2] == 0 && image.rgba[pixel+3] == 255,
                    "background socket is not the original opaque black texel");
            }
            const auto points = Visible(front, "value", "country_leadership_sliders", id);
            Require(points == (allocation.grossMilli ? ResearchLeadershipDrag::Points(ResearchLeadershipDrag::Cents(*allocation.grossMilli, allocation.shares[row]))
                : std::string{}), "row does not display its authoritative gross allocation in points");
            if (thumb) Require(thumb->enabled == ((!locks || !(*locks & (std::int64_t{1} << row)))
                && (allocation.locks | (1 << row)) != 15) && track->rect.width > thumb->rect.width
                && thumb->rect.x == track->rect.x + std::lround((track->rect.width - thumb->rect.width) * allocation.shares[row] / 32768.0),
                "leadership row geometry/lock");
        }
        if (allocation.grossMilli)
        {
            const auto gross = ResearchLeadershipDrag::Points(ResearchLeadershipDrag::Cents(*allocation.grossMilli, ResearchLeadershipDrag::scale));
            Require(Visible(front, "leader_ship_label") == front.localize("DISPOSAL_OF_LEADERSHIP") + ": " + gross, "gross leadership heading");
            const auto text = Visible(front, "current_research_label");
            Require(!text.empty() && text.find('$') == std::string::npos && text.find(ResearchLeadershipDrag::Points(
                ResearchLeadershipDrag::Cents(*allocation.grossMilli, allocation.shares[0]))) != std::string::npos, "unfilled native projects caption");
        }
    }
    static void SameAllocation(const Allocation& before, const Allocation& after, const std::string& stage)
    {
        Require(before.revision == after.revision && before.shares == after.shares && before.efficiencies == after.efficiencies
            && before.source == after.source && before.status == after.status && before.grossMilli == after.grossMilli
            && before.dailyBudget == after.dailyBudget && before.projectedResearch == after.projectedResearch, stage + ": leadership fields or allocation revision changed");
    }
    static void AllocationAfter(const Allocation& before, const Allocation& after, int row, std::optional<double> committedNormalized)
    {
        if (!committedNormalized)
        {
            SameAllocation(before, after, "read-only interaction");
            Require(before.publication == after.publication, "preview or cancellation published world state");
            return;
        }
        Require(row >= 0 && row < 4 && before.grossMilli && after.grossMilli == before.grossMilli, "edit without a current gross");
        ResearchLeadershipDrag expected;
        expected.row = row;
        expected.grossMilli = *before.grossMilli;
        expected.original = before.shares;
        expected.locks = before.locks;
        expected.initialNormalized = -1;
        expected.Move(*committedNormalized);
        Require(after.publication == before.publication + 1 && after.revision == before.revision + 1 && after.efficiencies == before.efficiencies
            && after.shares == expected.preview
            && std::accumulate(after.shares.begin(), after.shares.end(), std::int64_t{}) == 32768
            && after.status == "applied_command" && after.source == "player_research_slider", "release did not commit one native allocation");
        if (after.netMilli)
        {
            const auto netQ15 = *after.netMilli * 32768 / 1000;
            const auto funded = (netQ15 * after.shares[0] / 32768) * after.efficiencies[0] / 32768;
            const auto numerator = kernel::IntegerToInternal(funded);
            const auto denominator = kernel::IntegerToInternal(ResearchLeadershipDrag::scale);
            Require(numerator && denominator, "research budget exceeds the decimal range");
            const auto quotient = kernel::FixedDivide(numerator.scaled, denominator.scaled);
            double stored = 0;
            Require(quotient && kernel::InternalToStorage(quotient.scaled, stored), "research allocation conversion failed");
            Require(after.projectedResearch == funded && after.dailyBudget == stored,
                "research budget after edit: expected Q15=" + std::to_string(funded) + " stored=" + std::to_string(stored)
                + "; observed Q15=" + (after.projectedResearch ? std::to_string(*after.projectedResearch) : "missing")
                + " stored=" + (after.dailyBudget ? std::to_string(*after.dailyBudget) : "missing"));
        }
    }
    template<class Click>
    static void PointSteps(const PlayerFrontend& front, const host::StandaloneSession& session, kernel::EntityId player, Click click)
    {
        using Budget = ResearchLeadershipDrag;
        const std::string list = "country_leadership_sliders";
        for (int row = 0; row < 4; ++row)
        {
            auto before = ReadAllocation(session, player);
            const auto id = static_cast<std::uint64_t>(row + 1);
            const auto* plus = WidgetAt(front, "ds_downButton", list, id);
            const auto* minus = WidgetAt(front, "ds_upButton", list, id);
            Require(plus && minus, "missing leadership step buttons");
            if (!before.grossMilli) { Require(!plus->enabled && !minus->enabled, "step allowed without a budget"); continue; }
            Budget edit;
            edit.row = row; edit.grossMilli = *before.grossMilli; edit.locks = before.locks; edit.original = before.shares;
            Require(edit.Step(1) == plus->enabled && edit.Step(-1) == minus->enabled, "step button availability disagrees with its limits");
            if (!plus->enabled && !minus->enabled) continue;
            const int firstStep = plus->enabled ? 1 : -1;
            for (int press = 0; press < 2; ++press)
            {
                edit.original = before.shares;
                const auto current = Budget::Cents(edit.grossMilli, before.shares[row]);
                const auto direction = press == 0 ? firstStep : -firstStep;
                Require(edit.Step(direction), "could not return one point step");
                click(direction > 0 ? "ds_downButton" : "ds_upButton", id, list);
                const auto after = ReadAllocation(session, player);
                const auto actual = Budget::Cents(edit.grossMilli, after.shares[row]);
                Require(after.revision == before.revision + 1 && after.publication == before.publication + 1
                    && after.efficiencies == before.efficiencies && after.shares == edit.preview
                    && Visible(front, "value", list, id) == Budget::Points(actual), "end button did not commit its point step");
                Require(actual == current + direction, "end button is not a one-cent step on row " + std::to_string(row));
                before = after;
            }
        }
    }

    static void Queue(const PlayerFrontend& front, const host::StandaloneSession& session, kernel::EntityId player, std::uint64_t required = 0)
    {
        NativeWorldInspector inspector(session);
        const auto* rows = As<Value::List>(inspector.Field(player, "dillen.country.projects", "research"));
        const auto* levels = inspector.Field(player, "dillen.country.projects", "levels");
        const std::string list = "current_research";
        Require(rows && WidgetAt(front, list), "native research queue missing");
        const auto& gui = front.Interpreter();
        const auto* bar = gui.FindProgressBar("tech_progress_current");
        Require(bar && bar->width == 188 && bar->height == 16 && bar->HasTexturePair(), "native queue progress GFX");
        const auto allocation = ReadAllocation(session, player);
        const auto dailyLeadership = research::Number(inspector.Field(player, "dillen.country.daily", "leadership"));
        bool found = required == 0;
        std::size_t index = 0;
        for (const auto& row : *rows)
        {
            const auto* id = As<std::int64_t>(inspector.Member(&row, "id"));
            const auto* key = As<std::string>(inspector.Member(&row, "key"));
            Require(id && *id > 0 && key, "invalid frozen project identity");
            const auto* entry = WidgetAt(front, "current_research_entry", list, *id);
            const auto order = index++;
            if (!entry) continue;
            found |= required == static_cast<std::uint64_t>(*id);
            Require(entry->listIndex == static_cast<int>(order) && entry->hasClipRect, "displayed queue order/clip");
            const auto part = [&](const std::string& name) { return WidgetAt(front, name, list, *id); };
            int backgrounds = 0;
            for (const auto* colour : {"green","orange","red"})
                if (const auto* background = part(std::string("bg_current_") + colour))
                {
                    ++backgrounds;
                    Require(background->definition->spriteName == std::string("GFX_tech_current_") + colour
                        && background->rect.width == 224 && background->rect.height == 36
                        && background->definition->actions.onClick == "economy.research_select", "queue background DDS/selection");
                }
            const bool admitted = required == static_cast<std::uint64_t>(*id);
            Require(backgrounds <= 1 && (!admitted || !allocation.netMilli || backgrounds == 1), "missing or stacked native queue backgrounds");
            if (admitted && !order && allocation.dailyBudget && allocation.netMilli && dailyLeadership)
            {
                const double funded = std::min(*allocation.dailyBudget, *dailyLeadership);
                const char* colour = funded >= 0.99 ? "green" : funded > 0 ? "orange" : "red";
                Require(part(std::string("bg_current_") + colour), "first admitted project has the wrong native funding graphic");
            }
            auto progress = research::Number(inspector.Member(&row, "progress"));
            if (progress && (*progress < 0 || *progress > 100)) progress.reset();
            const auto* fill = part("progress");
            Require((fill != nullptr) == progress.has_value() && (!fill || (fill->definition->spriteName == "tech_progress_current"
                && fill->progressValue && std::abs(*fill->progressValue - *progress / 100) < 1e-9)), "real progress fraction");
            const auto localized = front.localize(*key);
            const auto name = TextAt(front, "name", list, *id);
            Require(localized == *key ? name.empty() : name.find(localized) == 0, "raw or wrong queue name");
            if (const auto level = research::Number(inspector.Member(levels, *key)))
                Require(TextAt(front, "level", list, *id) == research::QueueLevel(static_cast<int>(*level) + 1), "queue target level");
            const auto date = TextAt(front, "data", list, *id);
            Require(date.find('%') == std::string::npos && (!part("bg_current_red") || date == "?")
                && ((!part("bg_current_green") && !part("bg_current_orange")) || (date != "?" && (!admitted || !date.empty()))), "queue completion date");
            for (const auto* keyName : {"tech_prio_maxup","tech_prio_up","tech_prio_down","tech_prio_maxdown","cancel"})
            {
                const auto* button = part(keyName);
                Require(button && !button->definition->tooltipLocalizationKey.empty()
                    && front.localize(button->definition->tooltipLocalizationKey) != button->definition->tooltipLocalizationKey, "native queue control localisation");
                const std::string control = keyName;
                const bool enabled = control == "cancel" || ((control == "tech_prio_up" || control == "tech_prio_maxup")
                    ? order > 0 : order + 1 < rows->size());
                Require(button->enabled == enabled, "priority action at wrong queue boundary: " + control);
            }
        }
        Require(found, "newly admitted row did not render");
    }

    template<class Click>
    static void TwoRowOrder(const PlayerFrontend& front, const host::StandaloneSession& session, kernel::EntityId player, Click click)
    {
        NativeWorldInspector inspector(session);
        const auto read = [&] {
            const auto* list = As<Value::List>(inspector.Field(player, "dillen.country.projects", "research"));
            Require(list && list->size() == 2, "two real projects required for reorder check");
            return std::array<Value,2>{(*list)[0], (*list)[1]};
        };
        const auto opening = read();
        auto expected = opening;
        for (const std::string control : {"tech_prio_maxup","tech_prio_down","tech_prio_maxdown","tech_prio_up"})
        {
            const auto allocation = ReadAllocation(session, player);
            const auto& moving = expected[control == "tech_prio_up" || control == "tech_prio_maxup" ? 1 : 0];
            const auto* id = As<std::int64_t>(inspector.Member(&moving, "id"));
            Require(id && *id > 0, "missing moved project ID");
            click(control, static_cast<std::uint64_t>(*id), "current_research");
            std::swap(expected[0], expected[1]);
            const auto after = ReadAllocation(session, player);
            SameAllocation(allocation, after, "queue priority");
            Require(after.publication == allocation.publication + 1 && read() == expected, "move lost row identity/progress or did not publish once");
            Queue(front, session, player);
        }
        Require(read() == opening, "priority exercise did not restore original queue order");
    }
};

}
