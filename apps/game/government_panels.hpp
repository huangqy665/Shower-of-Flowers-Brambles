#pragma once

#include "frontend.hpp"
#include "diplomacy_view.hpp"
#include "government_graphics.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <initializer_list>
#include <limits>
#include <locale>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace dillen::apps {

class GovernmentPanels
{
    using Entity = kernel::EntityId;
    using Definition = kernel::StaticDefinitionId;
    using Catalog = kernel::FrozenRuntimeCatalog;
    using Value = kernel::MechanismValue;
    using Data = presentation::gui::GuiDataRegistry;
    using Event = presentation::gui::GuiActionEvent;
    using Widget = presentation::gui::GuiResolvedWidget;
    using Rect = presentation::gui::GuiRect;
    using Row = DiplomacyList::Row;
    enum class Page { Closed, Politics, Intelligence };
    enum class Popup { None, Cabinet, Law, Policy };
    enum class Filter { All, Major, Neighbour, Unaligned, Faction, Continent };
    static constexpr int PanelLayer = 4600;
    struct List {
        DiplomacyList layout;
        std::vector<Row> rows;
    };
    struct Country {
        Entity id;
        std::string tag, name, faction;
        std::set<std::string> continents;
        bool major;
        std::optional<std::int64_t> threatMilli;
    };
    struct Option {
        Definition id;
        std::string name, detail;
        std::int64_t order;
    };
    struct Choice {
        std::string title;
        std::vector<Row> rows;
    };

public:
    static void AppendGraphics(PlayerFrontend& front) { GovernmentGraphics::AppendGraphics(front); }

    static std::vector<host::StandaloneSourceLayerConfig> SourceLayers()
    {
        return {{"player_government", "Dillen-Game/presentation/interface", 296, {}, "",
            {"government_politics_layout.dasset", "government_espionage_layout.dasset",
             "government_panels.dasset", "packages/government_panels.dpackage"}}};
    }

    bool Open(const std::string& action, PlayerFrontend& front, host::StandaloneSession& session, Entity player)
    {
        const auto next = action == "panel.politics" ? Page::Politics
            : action == "panel.intelligence" ? Page::Intelligence : Page::Closed;
        if (next == Page::Closed || !player) return false;
        Close();
        const auto& interpreter = front.Interpreter();
        if (!window_.Bind(interpreter, next == Page::Politics ? "country_politics" : "country_espionage"))
            throw std::runtime_error("Missing native government panel window: " + action);
        graphics_.Bind(interpreter, next == Page::Politics ? "GFX_political_popularity_chart" : "GFX_political_popularity_chart_small");
        const auto list = [&](const char* name, const char* row) { lists_[name].layout.Bind(interpreter, name, row); };
        if (next == Page::Politics)
        {
            list("minister_list1", "minister_entry"); list("minister_list2", "minister_entry");
            list("political_legend", "political_legend_item"); list("laws_listbox", "current_law_entry");
            list("policies_listbox", "current_policy_entry"); list("minister_list_select_new", "minister_select_entry");
            list("law_list", "possible_law_entry"); list("policy_list", "possible_policy_entry");
        }
        else
        {
            list("country_listbox", "espionage_country_entry");
            list("our_spy_missions", "spy_mission_entry"); list("spy_missions", "spy_mission_entry");
            list("minister_list1", "foreign_minister_entry"); list("minister_list2", "foreign_minister_entry");
            BindFilters(interpreter, session);
        }
        page_ = next;
        session_ = &session;
        player_ = player;
        Refresh(front, session);
        return IsOpen();
    }

    void Close()
    {
        page_ = Page::Closed; session_ = nullptr; player_ = {}; selected_ = {};
        popup_ = Popup::None; choiceId_ = previewId_ = 0; filter_ = Filter::All; reverse_ = sortThreat_ = ministers_ = false;
        publication_.reset(); neighbours_.reset(); dirty_ = true;
        lists_.clear(); choices_.clear(); countries_.clear(); flags_.clear(); portraits_.clear(); data_.Clear();
        colours_.clear(); rulingColour_.reset(); skin_.clear(); factions_.clear(); continents_.clear(); filterKey_.clear();
    }
    bool IsOpen() const { return page_ != Page::Closed; }

    std::optional<std::string> Tooltip(const presentation::gui::GuiResolvedWidget& widget) const
    {
        if (!IsOpen() || !widget.definition || widget.definition->tooltipSource.rfind("gov.", 0) != 0) return {};
        const auto list = lists_.find(widget.listName);
        if (list == lists_.end()) return data_.ResolveText(widget.definition->tooltipSource);
        const auto& rows = list->second.rows;
        const auto found = std::find_if(rows.begin(), rows.end(), [&](const auto& row){return row.id == widget.listItemId;});
        return found == rows.end() ? std::nullopt : std::optional<std::string>{found->data.ResolveText(widget.definition->tooltipSource)};
    }

    bool Handle(const Event& event, PlayerFrontend& front, host::StandaloneSession& session, Entity player)
    {
        if (!Current(session, player) || event.phase != presentation::gui::GuiActionPhase::Click ||
            event.action.rfind("government.", 0) != 0) return false;
        Refresh(front, session);
        if (!IsOpen()) return false;
        const auto& action = event.action;
        if (action == "government.close") { Close(); return true; }
        if (page_ == Page::Politics)
        {
            if (action == "government.back") { if (popup_ == Popup::None) return false; popup_ = Popup::None; previewId_ = 0; }
            else if (action == "government.inspect_option")
            {
                if ((popup_ != Popup::Law && popup_ != Popup::Policy) || event.sourceListName != PopupList() ||
                    !event.hasItemId || !Contains(event.sourceListName, event.itemId)) return false;
                previewId_ = event.itemId;
            }
            else
            {
                if (popup_ != Popup::None || !event.hasItemId || !Contains(event.sourceListName, event.itemId)) return false;
                if (action == "government.law" && event.sourceListName == "laws_listbox") popup_ = Popup::Law;
                else if (action == "government.policy" && event.sourceListName == "policies_listbox") popup_ = Popup::Policy;
                else if (action == "government.cabinet" && (event.sourceListName == "minister_list1" || event.sourceListName == "minister_list2")) popup_ = Popup::Cabinet;
                else return false;
                choiceId_ = event.itemId;
                previewId_ = 0;
                lists_.at(PopupList()).layout.ResetScroll();
            }
        }
        else if (action == "government.home_priority")
        {
            if (event.sourceWidgetName != "own_priority" || !event.sourceListName.empty() || event.hasItemId ||
                !session.Catalog().FindContextProgram(HomePriorityProgram())) return false;
            const auto result = session.Runtime().ApplyContextProgram(HomePriorityProgram(), std::nullopt,
                HomePriorityArguments(), session.Runtime().Query().Tick(), {});
            Refresh(front, session);
            return result && result.commit && result.commit->Changed();
        }
        else if (action == "government.country")
        {
            if (!event.hasItemId || event.sourceListName != "country_listbox" || !Contains("country_listbox", event.itemId)) return false;
            selected_ = Entity{event.itemId};
            ministers_ = false;
            lists_.at("spy_missions").layout.ResetScroll();
            lists_.at("minister_list1").layout.ResetScroll(); lists_.at("minister_list2").layout.ResetScroll();
        }
        else if (action == "government.production" || action == "government.ministers")
        {
            if (!selected_) return false;
            ministers_ = action == "government.ministers";
        }
        else
        {
            if (action == "government.all") filter_ = Filter::All;
            else if (action == "government.majors") filter_ = Filter::Major;
            else if (action == "government.neighbours") filter_ = Filter::Neighbour;
            else if (action == "government.unaligned") filter_ = Filter::Unaligned;
            else if (action == "government.faction" || action == "government.continent")
            {
                const bool faction = action == "government.faction";
                const auto& keys = faction ? factions_ : continents_;
                if (event.sourceListName != (faction ? "government.factions" : "government.continents") ||
                    !event.hasItemId || !event.itemId || event.itemId > keys.size()) return false;
                filter_ = faction ? Filter::Faction : Filter::Continent;
                filterKey_ = keys[event.itemId - 1];
            }
            else if (action == "government.sort" || action == "government.sort_threat")
            {
                const bool threat = action == "government.sort_threat";
                if (threat && !data_.ResolveBool("gov.has_threat")) return false;
                reverse_ = sortThreat_ == threat ? !reverse_ : threat;
                sortThreat_ = threat;
            }
            else return false;
            lists_.at("country_listbox").layout.ResetScroll();
        }
        dirty_ = true; Refresh(front, session);
        return true;
    }

    void Append(PlayerFrontend& front, host::StandaloneSession& session, Entity player)
    {
        if (!Current(session, player)) { if (IsOpen()) Close(); return; }
        Refresh(front, session);
        if (!IsOpen()) return;
        for (const auto* key : {"gov.own_name", "gov.target_name", "gov.target_tag", "gov.party", "gov.faction",
            "gov.convoys_tip", "gov.allies_tip", "gov.bombs_tip"})
            if (const auto* value = data_.Find(key)) front.data.Set(key, *value);
        const auto context = front.Context(data_);
        auto widgets = window_.ResolveLayout(context);
        auto labels = window_.BuildTextCommands(context);
        if (page_ == Page::Politics) ClipLegend(widgets);
        for (auto& item : lists_)
            item.second.layout.Append(widgets, labels, item.second.rows, [&](const Data& data){ return front.Context(data); });
        if (page_ == Page::Intelligence) AppendFilters(front, widgets, labels);
        for (auto& widget : widgets)
        {
            if (widget.definition && widget.spriteName.empty()) widget.spriteName = widget.definition->spriteName;
            widget.zOrder += PanelLayer; widget.order = front.extraWidgets.size();
            if (widget.visible && widget.definition)
            {
                std::uint64_t flag = 0;
                const auto& name = widget.definition->name;
                if (name == "country_icon" && (widget.listName == "country_listbox" || widget.listName == "policies_listbox")) flag = widget.listItemId;
                if (widget.definition->name == "country_flag")
                    flag = widget.definition->tooltipSource == "gov.own_name" ? player.value : selected_.value;
                const auto found = flags_.find(flag);
                if (found != flags_.end()) front.maskedSprites.push_back({widget, found->second});
                if (name == "bg_countryskin" && !skin_.empty())
                    front.images.push_back({widget, skin_, "stretch"});
                if (name == "photo")
                {
                    const auto photo = portraits_.find(widget.listItemId);
                    if (photo != portraits_.end()) front.images.push_back({widget, photo->second, "stretch"});
                }
                if (widget.spriteName == "GFX_legend_icon")
                {
                    const auto foundColour = colours_.find(widget.listItemId);
                    if (name == "ruling_ideology_icon" && rulingColour_) graphics_.BindLegend(widget, *rulingColour_);
                    else if (foundColour != colours_.end()) graphics_.BindLegend(widget, foundColour->second);
                    else widget.visible = false;
                }
                if (name == "political_popularity_chart" || widget.spriteName == "org_bar")
                {
                    graphics_.PaintChart(front, widget);
                    continue;
                }
            }
            widget.order = front.extraWidgets.size();
            front.extraWidgets.push_back(std::move(widget));
        }
        for (auto& label : labels) { label.zOrder += PanelLayer; front.extraText.push_back(std::move(label)); }
    }

    bool Scroll(int horizontal, int vertical, int delta)
    {
        for (auto& list : lists_)
            if (!list.second.rows.empty() && list.second.layout.Scroll(horizontal, vertical, delta)) return true;
        return false;
    }

private:
    static Rect Intersect(const Rect& left, const Rect& right)
    {
        const int x = std::max(left.x, right.x), y = std::max(left.y, right.y);
        return {x, y, std::max(0, std::min(left.x + left.width, right.x + right.width) - x),
            std::max(0, std::min(left.y + left.height, right.y + right.height) - y)};
    }
    static void ClipLegend(std::vector<Widget>& widgets)
    {
        const auto find = [&](const char* name) {
            return std::find_if(widgets.begin(), widgets.end(), [&](const auto& item) {
                return item.visible && item.definition && item.definition->name == name;
            });
        };
        const auto sheet = find("bg_politics"), legend = find("political_legend");
        if (sheet == widgets.end() || legend == widgets.end()) return;
        const auto& art = sheet->rect;
        legend->rect = Intersect(legend->rect, {art.x + 806 * art.width / 1024, art.y + 306 * art.height / 768,
            208 * art.width / 1024, 200 * art.height / 768});
        legend->clipRect = legend->hasClipRect ? Intersect(legend->clipRect, legend->rect) : legend->rect;
        legend->hasClipRect = true;
    }
    static kernel::ContextProgramId HomePriorityProgram()
    {
        return kernel::StableContextProgramId("dillen.government.espionage::cycle_home_priority");
    }
    runtime::SemanticEffectArguments HomePriorityArguments() const
    {
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, player_.value, {}};
        return arguments;
    }
    static std::string Local(const PlayerFrontend& front, const std::string& key)
    {
        return key.empty() ? std::string{} : front.localize ? front.localize(key) : key;
    }
    static std::string Specific(const PlayerFrontend& front, const std::string& key, const std::string& suffix)
    {
        if (key.empty()) return {};
        const auto full = key + "_" + suffix;
        const auto text = Local(front, full);
        return text != full ? text : Local(front, key);
    }
    static const std::string& Unknown() { static const std::string value = "???"; return value; }
    static std::string String(const Value* value)
    {
        const auto* text = value ? std::get_if<std::string>(&value->data) : nullptr;
        return text ? *text : std::string{};
    }
    static std::optional<double> Number(const Value* value)
    {
        if (value)
        {
            if (const auto* decimal = std::get_if<double>(&value->data); decimal && std::isfinite(*decimal)) return *decimal;
            if (const auto* integer = std::get_if<std::int64_t>(&value->data)) return static_cast<double>(*integer);
        }
        return {};
    }
    static bool Yes(const Value* value)
    {
        const auto* flag = value ? std::get_if<bool>(&value->data) : nullptr;
        return flag && *flag;
    }
    static const Value* Property(const Catalog& catalog, Definition id, const std::string& name)
    {
        const auto slot = id ? catalog.ResolveStaticDefinitionFieldSlot(id, name) : std::nullopt;
        return slot ? catalog.FindStaticDefinitionValue(id, *slot) : nullptr;
    }
    static Definition Ref(const Value* value, const std::string& type)
    {
        const auto* ref = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
        return ref && ref->kind == kernel::MechanismReferenceKind::StaticDefinition &&
            ref->type == kernel::StableStaticDefinitionTypeId(type).value ? Definition{ref->value} : Definition{};
    }
    static Definition Profile(const NativeWorldInspector& world, Entity entity, const std::string& type)
    {
        return Ref(world.Field(entity, "dillen.source.static_profile", "definition"), type);
    }
    std::vector<std::size_t> SourceOrder(const Catalog& catalog, const char* type) const
    {
        auto indices = catalog.StaticDefinitionIndexesOfType(kernel::StableStaticDefinitionTypeId(type));
        const auto order = [&](std::size_t index) {
            return session_->StaticDefinitions().Find(catalog.StaticDefinitions()[index].id);
        };
        std::stable_sort(indices.begin(), indices.end(), [&](auto left, auto right){
            const auto* first = order(left); const auto* second = order(right);
            if (!first || !second) return first && !second;
            return std::tie(first->source.virtualPath, first->source.line, first->source.column, first->canonicalName) <
                std::tie(second->source.virtualPath, second->source.line, second->source.column, second->canonicalName);
        });
        return indices;
    }
    static std::optional<GovernmentGraphics::Rgb> Colour(const Catalog& catalog, Definition ideology)
    {
        const auto* value = Property(catalog, ideology, "color");
        const auto* rgb = value ? std::get_if<Value::List>(&value->data) : nullptr;
        if (!rgb || rgb->size() != 3) return {};
        GovernmentGraphics::Rgb result = 0;
        for (const auto& channel : *rgb)
        {
            const auto* byte = std::get_if<std::int64_t>(&channel.data);
            if (!byte || *byte < 0 || *byte > 255) return {};
            result = (result << 8) | static_cast<GovernmentGraphics::Rgb>(*byte);
        }
        return result;
    }
    static std::string Faction(const NativeWorldInspector& world, Entity country)
    {
        const auto factions = world.Related(country, "dillen.country.in_faction");
        return factions.size() == 1 ? String(world.Field(factions.front(), "dillen.faction.identity", "identifier")) : std::string{};
    }
    void SetFaction(const PlayerFrontend& front, const std::string& key)
    {
        const auto match = factionFrames_.find(key);
        data_.Set("gov.has_faction", match != factionFrames_.end());
        if (match != factionFrames_.end()) data_.Set("gov.faction_frame", match->second);
        data_.Set("gov.faction", Local(front, key));
    }
    static std::filesystem::path ImageFile(const PlayerFrontend& front, const std::string& relative)
    {
        const auto path = front.Interpreter().ResolveAssetPath(relative, "Dillen-Game/presentation");
        std::error_code error;
        return std::filesystem::is_regular_file(path, error) ? path : std::filesystem::path{};
    }
    static std::string Modifiers(const PlayerFrontend& front, const Catalog& catalog, Definition id)
    {
        std::string result;
        const auto* definition = catalog.FindStaticDefinition(id);
        const auto* layout = definition ? catalog.FindStaticDefinitionLayout(definition->type, definition->schemaVersion) : nullptr;
        if (layout) for (const auto& field : layout->fields)
        {
            if (field.name == "source_order" || field.name == "cost" || field.name == "source_id") continue;
            const auto* amount = Property(catalog, id, field.name);
            if (!Number(amount)) continue;
            auto title = Local(front, "MODIFIER_" + Upper(field.name));
            if (title == "MODIFIER_" + Upper(field.name)) title = Local(front, field.name);
            if (title == field.name) continue;
            result += (result.empty() ? "" : "\n") + title + "：" + NativeWorldInspector::Text(amount);
        }
        return result;
    }
    static std::string Upper(std::string name)
    {
        for (auto& character : name) if (character >= 'a' && character <= 'z') character -= 'a' - 'A';
        return name;
    }
    static std::string Fixed(double value, int places)
    {
        std::ostringstream output;
        output.imbue(std::locale::classic());
        output << std::fixed << std::setprecision(places) << value;
        return output.str();
    }
    static Row MakeRow(std::uint64_t id)
    {
        Row row{id, {}, {}};
        row.data.Set("gov.unknown", Unknown());
        return row;
    }
    static bool HasCountry(const std::string& tag)
    {
        return tag.size() == 3 && std::all_of(tag.begin(), tag.end(), [](char character){return character >= 'A' && character <= 'Z';});
    }
    bool Flag(const PlayerFrontend& front, Entity entity, const std::string& tag)
    {
        if (!HasCountry(tag)) return false;
        if (flags_.count(entity.value)) return true;
        const auto path = ImageFile(front, "gfx/flags/" + tag + ".tga");
        if (path.empty())
        {
            Missing("gfx/flags/" + tag + ".tga");
            return false;
        }
        flags_.emplace(entity.value, path);
        return true;
    }
    void Missing(const std::string& path)
    {
        if (missingResources_.insert(path).second) std::clog << "GOVERNMENT_ART_UNAVAILABLE " << path << '\n';
    }
    bool Current(const host::StandaloneSession& session, Entity player) const
    { return IsOpen() && session_ == &session && player_ == player; }
    bool Contains(const std::string& list, std::uint64_t id) const
    {
        const auto found = lists_.find(list);
        return found != lists_.end() && std::any_of(found->second.rows.begin(), found->second.rows.end(),
            [&](const auto& row){return row.id == id;});
    }
    const char* PopupList() const
    {
        return popup_ == Popup::Law ? "law_list" : popup_ == Popup::Policy ? "policy_list" : "minister_list_select_new";
    }
    void Refresh(const PlayerFrontend& front, const host::StandaloneSession& session)
    {
        const auto stamp = session.Runtime().Query().Stamp().publication;
        if (!publication_ || *publication_ != stamp)
        {
            NativeWorldInspector world(session);
            if (!Yes(world.Field(player_, "dillen.country.lifecycle", "active"))) { Close(); return; }
            data_.Clear();
            data_.Set("gov.unknown", Unknown());
            tag_ = String(world.Field(player_, "dillen.country.identity", "source_tag"));
            skin_ = HasCountry(tag_) ? ImageFile(front, "gfx/interface/skins/country_bg_" + tag_ + ".dds") : std::filesystem::path{};
            factionFrames_.clear();
            const auto* sheet = front.Interpreter().FindSprite("GFX_icon_factions");
            for (const auto index : session.Catalog().StaticDefinitionIndexesOfType(kernel::StableStaticDefinitionTypeId("dillen.ideology_group.definition")))
            {
                const auto* faction = Property(session.Catalog(), session.Catalog().StaticDefinitions()[index].id, "faction");
                const auto key = String(world.Member(faction, "tag"));
                const auto frame = Number(world.Member(faction, "icon"));
                if (!key.empty() && sheet && frame && std::floor(*frame) == *frame && *frame >= 1 && *frame <= sheet->frameCount)
                    factionFrames_.emplace(key, static_cast<int>(*frame));
            }
            if (page_ == Page::Politics) ReadPolitics(front, session.Catalog(), world);
            else ReadIntelligence(front, session.Catalog(), world);
            publication_ = stamp; dirty_ = true;
        }
        if (!dirty_) return;
        if (page_ == Page::Politics)
        {
            const auto found = choices_.find(choiceId_);
            if (found == choices_.end()) popup_ = Popup::None;
            data_.Set("gov.main", popup_ == Popup::None);
            data_.Set("gov.law_popup", popup_ == Popup::Law); data_.Set("gov.policy_popup", popup_ == Popup::Policy);
            data_.Set("gov.cabinet_popup", popup_ == Popup::Cabinet);
            for (const auto* key : {"law_list", "policy_list", "minister_list_select_new"}) lists_.at(key).rows.clear();
            if (popup_ != Popup::None)
            {
                const auto& rows = found->second.rows;
                const auto preview = std::find_if(rows.begin(), rows.end(), [&](const auto& row){return row.id == previewId_;});
                data_.Set("gov.title", preview != rows.end() ? preview->data.ResolveText("gov.name") : found->second.title);
                lists_.at(PopupList()).rows = found->second.rows;
            }
        }
        else PresentIntelligence(front, session);
        dirty_ = false;
    }

    void ReadPolitics(const PlayerFrontend& front, const Catalog& catalog, const NativeWorldInspector& world);
    void ReadIntelligence(const PlayerFrontend& front, const Catalog& catalog, const NativeWorldInspector& world);
    void PresentIntelligence(const PlayerFrontend& front, const host::StandaloneSession& session);
    void ReadCabinet(const PlayerFrontend&, const Catalog&, const NativeWorldInspector&, Entity, bool);
    void ReadParties(const PlayerFrontend&, const Catalog&, const NativeWorldInspector&, Entity, const std::string&, bool);
    void BindFilters(const presentation::gui::GuiInterpreter&, const host::StandaloneSession&);
    void AppendFilters(PlayerFrontend&, std::vector<Widget>&, std::vector<presentation::gui::GuiTextCommand>&);

    Page page_ = Page::Closed;
    Popup popup_ = Popup::None;
    Filter filter_ = Filter::All;
    host::StandaloneSession* session_ = nullptr;
    Entity player_, selected_;
    std::string tag_;
    std::uint64_t choiceId_ = 0, previewId_ = 0;
    bool reverse_ = false, sortThreat_ = false, ministers_ = false, dirty_ = true;
    std::optional<std::uint64_t> publication_;
    std::optional<std::set<Entity>> neighbours_;
    std::vector<Country> countries_;
    std::map<std::uint64_t, Choice> choices_;
    std::map<std::uint64_t, std::filesystem::path> flags_;
    std::map<std::uint64_t, std::filesystem::path> portraits_;
    std::filesystem::path skin_;
    std::set<std::string> missingResources_;
    std::map<std::filesystem::path, bool> portraitReadable_;
    GovernmentGraphics graphics_;
    std::map<std::uint64_t, GovernmentGraphics::Rgb> colours_;
    std::optional<GovernmentGraphics::Rgb> rulingColour_;
    std::map<std::string, int> factionFrames_;
    std::vector<std::string> factions_, continents_;
    std::string filterKey_;
    std::optional<int> foreignPriority_;
    presentation::gui::GuiWindowRuntime factionButton_;
    presentation::gui::WidgetDefinition continentButton_;
    std::map<std::string, List> lists_;
    Data data_;
    presentation::gui::GuiWindowRuntime window_;
};

inline void GovernmentPanels::ReadCabinet(const PlayerFrontend& front, const Catalog& catalog, const NativeWorldInspector& world,
    Entity country, bool domestic)
{
    const auto tag = String(world.Field(country, "dillen.country.identity", "source_tag"));
    const auto posts = SourceOrder(catalog, "dillen.government_position.definition");
    for (std::size_t index = 0; index < posts.size(); ++index)
    {
        const auto position = catalog.StaticDefinitions()[posts[index]].id;
        const auto post = String(Property(catalog, position, "source_key"));
        if (post.empty()) continue;
        const auto holders = world.Related(country, "dillen.country." + post);
        const auto person = holders.size() == 1 ? Profile(world, holders.front(), "dillen.person.minister_definition") : Definition{};
        const auto name = String(Property(catalog, person, "name")), trait = String(Property(catalog, person, post));
        const auto picture = String(Property(catalog, person, "picture"));
        if (!picture.empty() && picture != "empty_position" && picture != "empty_minister_position" &&
            std::filesystem::path(picture).filename().string() == picture)
        {
            const auto relative = "gfx/pictures/portraits/" + picture + ".tga";
            const auto file = ImageFile(front, relative);
            if (!file.empty())
            {
                auto [readable, fresh] = portraitReadable_.try_emplace(file, false);
                if (fresh) readable->second = static_cast<bool>(LoadMaskedSpriteImage(file, DecodeSdlSpriteJpeg));
                if (readable->second) portraits_.emplace(position.value, file);
                else Missing(file.generic_string());
            }
            else Missing(relative);
        }
        const auto title = Local(front, post);
        const auto traitId = kernel::StableStaticDefinitionId(kernel::StableStaticDefinitionTypeId("dillen.minister_type.definition"), "dillen.minister_type." + trait);
        const auto detail = Modifiers(front, catalog, traitId);
        auto row = MakeRow(position.value);
        row.data.Set("gov.title", title); row.data.Set("gov.name", name.empty() ? Unknown() : name);
        row.data.Set("gov.trait", trait.empty() ? Unknown() : Local(front, trait)); row.data.Set("gov.ability", detail.substr(0, detail.find('\n')));
        row.data.Set("gov.detail", detail.empty() ? title : title + "\n" + detail);
        row.data.Set("gov.has_photo", portraits_.count(position.value) != 0);
        const auto ideology = Ref(Property(catalog, person, "ideology"), "dillen.ideology.definition");
        const auto colour = Colour(catalog, ideology);
        if (colour) colours_.emplace(row.id, *colour);
        row.data.Set("gov.has_colour", colour.has_value());
        row.data.Set("gov.party_name", Specific(front, String(Property(catalog, ideology, "source_key")), tag));
        if (domestic) choices_.emplace(row.id, Choice{title, person ? std::vector<Row>{row} : std::vector<Row>{}});
        lists_.at(index < posts.size() / 2 ? "minister_list1" : "minister_list2").rows.push_back(std::move(row));
    }
}

inline void GovernmentPanels::ReadParties(const PlayerFrontend& front, const Catalog& catalog, const NativeWorldInspector& world,
    Entity country, const std::string& tag, bool domestic)
{
    const auto* values = world.Field(country, "dillen.country.political_values", "values");
    const auto* popularity = world.Member(values, "popularity");
    const auto* organization = world.Member(values, "organization");
    if (!popularity) popularity = world.Field(country, "dillen.country.political_values", "history_popularity");
    if (!organization) organization = world.Field(country, "dillen.country.political_values", "history_organization");
    std::vector<GovernmentGraphics::Party> parties;
    for (const auto index : SourceOrder(catalog, "dillen.ideology.definition"))
    {
        const auto id = catalog.StaticDefinitions()[index].id;
        const auto key = String(Property(catalog, id, "source_key"));
        if (key.empty()) continue;
        const auto colour = Colour(catalog, id);
        const auto* pop = world.Member(popularity, key);
        const auto* org = world.Member(organization, key);
        if (colour) parties.push_back({key, *colour, Number(pop), Number(org)});
        if (!domestic) continue;
        auto row = MakeRow(id.value);
        if (colour) colours_.emplace(id.value, *colour);
        row.data.Set("gov.has_colour", colour.has_value());
        row.data.Set("gov.name", Specific(front, key, tag));
        row.data.Set("gov.detail", Local(front, "POLITICAL_POPULARITY") + "：" + (Number(pop) ? world.Text(pop) : Unknown()) +
            "\n" + Local(front, "POLITICAL_ORGANIZATION") + "：" + (Number(org) ? world.Text(org) : Unknown()));
        lists_.at("political_legend").rows.push_back(std::move(row));
    }
    graphics_.SetParties(parties);
    data_.Set("gov.pie", graphics_.HasPie());
    data_.Set("gov.organization", domestic && graphics_.HasOrganization());
}

inline void GovernmentPanels::ReadPolitics(const PlayerFrontend& front, const Catalog& catalog, const NativeWorldInspector& world)
{
    for (auto& list : lists_) list.second.rows.clear();
    choices_.clear(); colours_.clear(); portraits_.clear();
    const auto political = world.Field(player_, "dillen.country.political_values", "values");
    const auto government = String(world.Field(player_, "dillen.country.government", "identifier"));
    const auto state = kernel::StableStaticDefinitionId(kernel::StableStaticDefinitionTypeId("dillen.government.definition"), "dillen.government." + government);
    data_.Set("gov.government", government.empty() ? Unknown() : world.Related(player_, "dillen.diplomacy.overlord").empty()
        ? Local(front, government) : Specific(front, government, "vassal"));
    const auto countryProfile = Profile(world, player_, "dillen.country.definition");
    const auto duration = Number(Property(catalog, state, "duration"));
    std::string term;
    if (duration && *duration == 0) term = Local(front, "TERM_FOR_LIFE");
    else if (duration && *duration > 0)
    {
        const auto overrideTerm = Number(Property(catalog, countryProfile, "duration"));
        const auto months = overrideTerm && *overrideTerm > 0 ? *overrideTerm : *duration;
        term = Local(front, "TERM_DURATION");
        const auto token = term.find("$YEARS$");
        if (token != std::string::npos) term.replace(token, 7, std::to_string(static_cast<int>(months)));
    }
    data_.Set("gov.election", term);
    const auto ideology = Ref(world.Member(political, "ruling_ideology"), "dillen.ideology.definition");
    const auto ruling = String(Property(catalog, ideology, "source_key"));
    data_.Set("gov.party", ruling.empty() ? Unknown() : Specific(front, ruling, tag_));
    rulingColour_ = Colour(catalog, ideology);
    data_.Set("gov.has_ruling_colour", rulingColour_.has_value());
    SetFaction(front, Faction(world, player_));
    const auto* exileValue = world.Field(player_, "dillen.country.lifecycle", "government_in_exile");
    const auto* exile = exileValue ? std::get_if<bool>(&exileValue->data) : nullptr;
    const auto* mobilizedValue = world.Member(political, "mobilized");
    const auto* mobilized = mobilizedValue ? std::get_if<bool>(&mobilizedValue->data) : nullptr;
    data_.Set("gov.revolt", exile && *exile);
    data_.Set("gov.mobilize", exile && !*exile && mobilized && !*mobilized);
    data_.Set("gov.demobilize", exile && !*exile && mobilized && *mobilized);
    const auto impact = [&](const char* key) {
        const auto value = Number(world.Member(political, key));
        if (!value) return std::string{};
        return (*value < 0 ? "§R" : *value > 0 ? "§G+" : "§Y") + Fixed(*value, 2) + "§W";
    };
    data_.Set("gov.convoys", impact("strat_convoy_impact"));
    data_.Set("gov.allies", impact("strat_allies_impact"));
    data_.Set("gov.bombs", impact("strat_bomb_impact"));
    data_.Set("gov.convoys_tip", Local(front, "POL_SW_CON_IRO"));
    data_.Set("gov.allies_tip", Local(front, "POL_SW_ALL_IRO"));
    data_.Set("gov.bombs_tip", Local(front, "POL_SW_BOM_IRO"));
    ReadCabinet(front, catalog, world, player_, true);
    ReadParties(front, catalog, world, player_, tag_, true);

    const auto alternatives = [&](const std::vector<Option>& options, Definition current) {
        std::vector<Row> rows;
        for (const auto& option : options)
        {
            auto row = MakeRow(option.id.value);
            row.data.Set("gov.name", option.name); row.data.Set("gov.detail", option.detail);
            row.data.Set("gov.current", option.id == current);
            rows.push_back(std::move(row));
        }
        return rows;
    };
    const auto options = [&](const char* type, bool law) {
        std::map<std::string, std::vector<Option>> groups;
        for (const auto index : catalog.StaticDefinitionIndexesOfType(kernel::StableStaticDefinitionTypeId(type)))
        {
            const auto id = catalog.StaticDefinitions()[index].id;
            const auto key = String(Property(catalog, id, "source_key"));
            const auto ordinal = Property(catalog, id, "source_order");
            const auto* order = ordinal ? std::get_if<std::int64_t>(&ordinal->data) : nullptr;
            const auto group = law ? String(Property(catalog, id, "group")) : std::string{};
            if (key.empty() || !order || (law && group.empty())) continue;
            groups[group].push_back({id, law ? Specific(front, key, tag_) : Local(front, key), Modifiers(front, catalog, id), *order});
        }
        for (auto& group : groups)
            std::sort(group.second.begin(), group.second.end(), [](const auto& left, const auto& right) {
                return std::tie(left.order, left.id) < std::tie(right.order, right.id);
            });
        return groups;
    };
    const auto* selectedLaws = world.Field(player_, "dillen.country.laws", "selected");
    for (const auto& group : options("dillen.law.definition", true))
    {
        const auto current = Ref(world.Member(selectedLaws, group.first), "dillen.law.definition");
        const auto match = std::find_if(group.second.begin(), group.second.end(), [&](const auto& law){return law.id == current;});
        auto row = MakeRow(group.second.front().id.value);
        const auto title = Local(front, group.first);
        row.data.Set("gov.title", title); row.data.Set("gov.name", match == group.second.end() ? Unknown() : match->name);
        row.data.Set("gov.detail", match == group.second.end() ? Unknown() : match->detail);
        choices_.emplace(row.id, Choice{title, alternatives(group.second, current)});
        lists_.at("laws_listbox").rows.push_back(std::move(row));
    }
    const auto* policies = world.Field(player_, "dillen.country.occupation_policy", "selections");
    const auto* selections = policies ? std::get_if<Value::Object>(&policies->data) : nullptr;
    if (!selections || selections->empty()) return;
    const auto policyGroups = options("dillen.occupation_policy.definition", false);
    const auto all = policyGroups.find("");
    if (all == policyGroups.end()) return;
    for (const auto& selection : *selections)
    {
        const auto occupied = world.Country(selection.first);
        const auto current = Ref(&selection.second, "dillen.occupation_policy.definition");
        if (!occupied || !current) continue;
        const auto title = Local(front, selection.first);
        auto row = MakeRow(occupied.value);
        row.data.Set("gov.has_flag", Flag(front, occupied, selection.first));
        row.data.Set("gov.title", title); row.data.Set("gov.name", Local(front, String(Property(catalog, current, "source_key"))));
        choices_.emplace(row.id, Choice{title, alternatives(all->second, current)});
        lists_.at("policies_listbox").rows.push_back(std::move(row));
    }
}

inline void GovernmentPanels::ReadIntelligence(const PlayerFrontend& front, const Catalog& catalog, const NativeWorldInspector& world)
{
    countries_.clear(); neighbours_.reset();
    data_.Set("gov.own_name", Local(front, tag_)); data_.Set("gov.own_flag", Flag(front, player_, tag_));
    const auto* placement = world.Field(player_, "dillen.country.political_pools", "spy_placement");
    const auto free = Number(world.Member(world.Field(player_, "dillen.country.stockpiles", "amounts"), "spies"));
    const auto home = Number(world.Member(placement, "home_level_milli"));
    const auto whole = [](std::optional<double> count, double divisor) {
        if (!count || *count < 0 || *count / divisor > std::numeric_limits<int>::max()) return Unknown();
        return std::to_string(static_cast<int>(*count / divisor));
    };
    data_.Set("gov.free", whole(free, 1.0)); data_.Set("gov.home", whole(home, 1000.0));
    const auto priority = Number(world.Member(placement, "home_priority"));
    const auto foreign = Number(world.Member(placement, "foreign_priority"));
    foreignPriority_.reset();
    if (String(world.Member(placement, "mode")) == "native_home_priorities" && foreign && *foreign == 0)
        foreignPriority_ = static_cast<int>(*foreign) + 1;
    data_.Set("gov.has_foreign_priority", foreignPriority_.has_value());
    if (foreignPriority_) data_.Set("gov.foreign_frame", *foreignPriority_);
    const bool hasPriority = priority && *priority >= 0 && *priority <= 3 && std::floor(*priority) == *priority;
    data_.Set("gov.has_home_priority", hasPriority);
    data_.Set("gov.can_home_priority", hasPriority && catalog.FindContextProgram(HomePriorityProgram())
        && session_->Runtime().CheckContextProgram(HomePriorityProgram(), HomePriorityArguments(), {}).outcome
            == kernel::AlgorithmSemanticPredicateOutcome::Match);
    if (hasPriority) data_.Set("gov.home_frame", static_cast<int>(*priority) + 1);
    const auto baseNeutrality = Number(world.Member(world.Field(player_, "dillen.country.political_values", "values"), "neutrality"));
    data_.Set("gov.neutrality", baseNeutrality && *baseNeutrality <= 0 ? "0" : Unknown());
    const auto* felt = world.Field(player_, "dillen.diplomacy.economic_threat", "felt_milli");
    const auto owns = kernel::StableRelationTypeId("dillen.country.owns_region");
    const auto& relations = session_->Runtime().Query().Relations();
    for (const auto country : world.Entities("dillen.country"))
    {
        if (country == player_ || relations.Outgoing(owns, country).empty()) continue;
        const auto tag = String(world.Field(country, "dillen.country.identity", "source_tag"));
        if (!HasCountry(tag)) continue;
        const auto profile = Profile(world, country, "dillen.country.definition");
        const auto base = Yes(world.Field(country, "dillen.country.daily", "base_ic_known"))
            ? Number(world.Field(country, "dillen.country.daily", "base_ic")) : std::nullopt;
        std::set<std::string> continents;
        for (const auto capital : world.Related(country, "dillen.country.capital_region"))
            for (const auto area : world.Related(capital, "dillen.supply.continent.member", true))
            {
                const auto key = String(world.Field(area, "dillen.map.area.identity", "source_key"));
                if (!key.empty()) continents.insert(key);
            }
        const auto* threat = world.Member(felt, tag);
        const auto* amount = threat ? std::get_if<std::int64_t>(&threat->data) : nullptr;
        countries_.push_back({country, tag, Local(front, tag), Faction(world, country), std::move(continents),
            Yes(Property(catalog, profile, "major")) || (base && *base > 100),
            amount && *amount >= 0 ? std::optional<std::int64_t>(*amount) : std::nullopt});
        Flag(front, country, tag);
    }
    if (std::none_of(countries_.begin(), countries_.end(), [&](const auto& country){return country.id == selected_;}))
    {
        selected_ = {};
        std::optional<std::int64_t> first, highest;
        for (const auto& country : countries_)
        {
            const auto id = kernel::StableStaticDefinitionId(kernel::StableStaticDefinitionTypeId("dillen.country.registry_position"),
                "dillen.country.registry_position." + country.tag);
            const auto* slot = Property(catalog, id, "position");
            const auto* order = slot ? std::get_if<std::int64_t>(&slot->data) : nullptr;
            if (order && (!first || country.threatMilli > highest || (country.threatMilli == highest && *order < *first)))
            { first = *order; highest = country.threatMilli; selected_ = country.id; }
        }
        ministers_ = false;
    }
    data_.Set("gov.has_threat", std::any_of(countries_.begin(), countries_.end(), [](const auto& country){ return country.threatMilli.has_value(); }));
    const auto missions = [&](const char* list, std::initializer_list<const char*> keys) {
        auto& rows = lists_.at(list).rows;
        rows.clear();
        for (const auto* suffix : keys)
        {
            const auto key = std::string("SPYMISSION_") + suffix;
            auto row = MakeRow(rows.size() + 1);
            row.data.Set("gov.name", Local(front, key + "_TITLE")); row.data.Set("gov.detail", Local(front, key + "_DESC"));
            rows.push_back(std::move(row));
        }
    };
    missions("our_spy_missions", {"COUNTER_ESPIONAGE", "BOOST_RULING_PARTY", "RAISE_NATIONAL_UNITY"});
    missions("spy_missions", {"COUNTER_ESPIONAGE", "MILITARY", "TECH", "BOOST_RULING_PARTY", "BOOST_OUR_PARTY", "LOWER_NATIONAL_UNITY", "INCREASE_THREAT", "COVERT_OPS"});
}

inline void GovernmentPanels::PresentIntelligence(const PlayerFrontend& front, const host::StandaloneSession& session)
{
    if (filter_ == Filter::Neighbour && !neighbours_)
    {
        const NativeWorldInspector world(session);
        neighbours_.emplace();
        std::set<Entity> visited;
        for (const auto owned : world.Related(player_, "dillen.country.owns_region"))
            for (const bool incoming : {false, true})
            for (const auto neighbour : world.Related(owned, "dillen.map.borders", incoming))
            {
                if (!visited.insert(neighbour).second) continue;
                const auto owners = world.Related(neighbour, "dillen.country.owns_region", true);
                if (owners.size() == 1 && owners.front() != player_ && world.Related(neighbour, "dillen.country.controls_region", true) == owners)
                    neighbours_->insert(owners.front());
            }
    }
    std::sort(countries_.begin(), countries_.end(), [&](const auto& left, const auto& right) {
        if (sortThreat_ && left.threatMilli != right.threatMilli)
        {
            if (!left.threatMilli || !right.threatMilli) return left.threatMilli.has_value();
            return reverse_ ? *right.threatMilli < *left.threatMilli : *left.threatMilli < *right.threatMilli;
        }
        const auto first = std::tie(left.name, left.tag), second = std::tie(right.name, right.tag);
        return reverse_ ? second < first : first < second;
    });
    auto& rows = lists_.at("country_listbox").rows; rows.clear();
    for (const auto& country : countries_)
    {
        if ((filter_ == Filter::Major && !country.major) || (filter_ == Filter::Neighbour && !neighbours_->count(country.id)) ||
            (filter_ == Filter::Unaligned && (!country.faction.empty() || country.id == selected_)) ||
            (filter_ == Filter::Faction && country.faction != filterKey_) ||
            (filter_ == Filter::Continent && !country.continents.count(filterKey_))) continue;
        auto row = MakeRow(country.id.value);
        row.data.Set("gov.name", country.name); row.data.Set("gov.has_flag", flags_.count(country.id.value) != 0);
        row.data.Set("gov.threat", country.threatMilli ? Fixed(*country.threatMilli / 1000.0, 1) : Unknown());
        row.data.Set("gov.has_foreign_priority", foreignPriority_.has_value());
        if (foreignPriority_) row.data.Set("gov.foreign_frame", *foreignPriority_);
        rows.push_back(std::move(row));
    }
    const auto target = std::find_if(countries_.begin(), countries_.end(), [&](const auto& country){return selected_ == country.id;});
    data_.Set("gov.target", target != countries_.end()); data_.Set("gov.has_target_flag", flags_.count(selected_.value) != 0);
    data_.Set("gov.target_name", target == countries_.end() ? std::string{} : target->name);
    data_.Set("gov.target_tag", target == countries_.end() ? std::string{} : target->tag);
    data_.Set("gov.production", !ministers_); data_.Set("gov.ministers", ministers_);
    data_.Set("gov.production_frame", ministers_ ? 1 : 2); data_.Set("gov.ministers_frame", ministers_ ? 2 : 1);
    lists_.at("minister_list1").rows.clear(); lists_.at("minister_list2").rows.clear();
    portraits_.clear(); colours_.clear();
    data_.Set("gov.pie", false);
    if (target == countries_.end()) return;
    NativeWorldInspector world(session);
    SetFaction(front, target->faction);
    ReadParties(front, session.Catalog(), world, target->id, target->tag, false);
    if (ministers_)
    {
        ReadCabinet(front, session.Catalog(), world, target->id, false);
        const auto identifier = String(world.Field(target->id, "dillen.country.government", "identifier"));
        data_.Set("gov.section_name", world.Related(target->id, "dillen.diplomacy.overlord").empty()
            ? Local(front, identifier) : Specific(front, identifier, "vassal"));
    }
    else data_.Set("gov.section_name", Local(front, "SPY_PRODUCTION_LABEL"));
}

inline void GovernmentPanels::BindFilters(const presentation::gui::GuiInterpreter& gui, const host::StandaloneSession& session)
{
    const auto* button = gui.FindTemplate("continent_button");
    if (!button || !factionButton_.Bind(gui, "espionage_faction_box_window"))
        throw std::runtime_error("Missing native espionage filter template");
    continentButton_ = *button;
    continentButton_.actions.onClick = "government.continent";
    for (const auto& asset : session.PresentationAssets())
        if (asset.canonicalName == "dillen.presentation.player_decisions.panel")
        {
            const auto keys = [&](const char* property, std::vector<std::string>& result) {
                std::istringstream input(asset.properties.at(property));
                for (std::string key; input >> key;) result.push_back(std::move(key));
            };
            keys("continent_filters", continents_); keys("faction_filters", factions_);
            break;
        }
}

inline void GovernmentPanels::AppendFilters(PlayerFrontend& front, std::vector<Widget>& widgets,
    std::vector<presentation::gui::GuiTextCommand>& labels)
{
    const auto root = std::find_if(widgets.begin(), widgets.end(), [](const auto& item) {
        return item.visible && item.definition && item.definition->name == "country_espionage";
    });
    if (root == widgets.end()) return;
    const auto bounds = root->rect;
    const auto position = [&](const char* key) {
        const auto* point = front.Interpreter().FindPosition(key);
        if (!point) throw std::runtime_error(std::string("Missing native espionage filter position: ") + key);
        return *point;
    };
    const auto place = [&](Widget widget, const std::string& key, std::size_t index, bool faction) {
        widget.listName = faction ? "government.factions" : "government.continents";
        widget.listItemId = index + 1; widget.listIndex = static_cast<int>(index); ++widget.zOrder;
        presentation::gui::GuiTextCommand label;
        label.definition = widget.definition;
        label.text = Local(front, key);
        label.font = widget.definition->font; label.fontSize = widget.definition->fontSize;
        std::copy_n(widget.definition->textColor, 3, label.color);
        label.rect = widget.rect; label.zOrder = widget.zOrder;
        label.alignment = presentation::gui::GuiTextAlignment::Center;
        labels.push_back(std::move(label)); widgets.push_back(std::move(widget));
    };
    auto point = position("espionage_faction_start");
    const auto step = position("espionage_faction_offset");
    for (std::size_t index = 0; index < factions_.size(); ++index)
    {
        const auto& key = factions_[index];
        if (!factionFrames_.count(key)) continue;
        Data values;
        values.Set("gov.filter_sprite", "GFX_sort_" + key);
        if (!front.Interpreter().FindSprite(values.ResolveText("gov.filter_sprite"))) continue;
        auto context = front.Context(values);
        context.rootClientRect = bounds; context.windowOffsetX += point.x; context.windowOffsetY += point.y;
        for (auto& widget : factionButton_.ResolveLayout(context))
            if (widget.visible && widget.definition && widget.definition->name == "faction_symbol_button")
                place(std::move(widget), key, index, true);
        point.x += step.x; point.y += step.y;
    }
    const auto first = position("espionage_continent_offset"), offset = position("espionage_continent_start"), end = position("espionage_continent_end");
    point = first;
    const auto context = front.Context(data_);
    int width = 0, height = 0;
    if (!context.textureSize(continentButton_.spriteName, width, height)) return;
    const auto* sprite = front.Interpreter().FindSprite(continentButton_.spriteName);
    if (!sprite) return;
    const auto frame = presentation::gui::ResolveSpriteFrameSourceRect(*sprite, width, height, continentButton_.frame);
    for (std::size_t index = 0; index < continents_.size(); ++index)
    {
        Widget widget;
        widget.definition = &continentButton_; widget.spriteName = continentButton_.spriteName;
        widget.rect = {bounds.x + point.x + continentButton_.rect.x, bounds.y + point.y + continentButton_.rect.y, frame.width, frame.height};
        place(std::move(widget), continents_[index], index, false);
        point.x += offset.x; point.y += offset.y;
        if (point.x >= end.x) { point.x = first.x; point.y += end.y; }
    }
}

}
