#pragma once

#include "../native_world_inspector.hpp"
#include "diplomacy_details.hpp"
#include "diplomacy_victory.hpp"
#include "gui_runtime.hpp"
#include <tuple>

namespace dillen::apps {

class DiplomacyList
{
    using Widget = presentation::gui::GuiResolvedWidget;
    using Text = presentation::gui::GuiTextCommand;
public:
    struct Row
    {
        std::uint64_t id;
        presentation::gui::GuiDataRegistry data;
        std::string keySpace{};
    };

    void Bind(const presentation::gui::GuiInterpreter& gui, const std::string& list, const std::string& prototype)
    {
        if (!row_.Bind(gui, prototype) || row_.Definition()->rect.height <= 0)
            throw std::runtime_error("Missing native diplomatic list row: " + prototype);
        list_ = list;
        offset_ = 0;
    }

    void ResetScroll() { offset_ = 0; }
    bool Scroll(int horizontal, int vertical, int steps)
    {
        if (!enabled_ || horizontal < clip_.x || horizontal >= clip_.x + clip_.width || vertical < clip_.y || vertical >= clip_.y + clip_.height) return false;
        offset_ = static_cast<int>(std::clamp<std::int64_t>(offset_ - static_cast<std::int64_t>(steps) * step_, 0, maximum_));
        return true;
    }

    template<class Factory>
    void Append(std::vector<Widget>& widgets, std::vector<Text>& text, const std::vector<Row>& rows, const Factory& contextFactory)
    {
        clip_ = {};
        const auto found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
            return widget.visible && widget.opacity > 0.0f && widget.definition && widget.definition->name == list_;
        });
        if (found == widgets.end()) return;
        const auto slot = *found;
        enabled_ = slot.enabled;
        if (rows.empty()) { maximum_ = offset_ = 0; return; }
        const auto& list = *slot.definition;
        const auto root = row_.Definition()->rect;
        const bool flow = list_ == "diplostatus_list";
        const int fixedStep = root.height + list.spacing;
        step_ = fixedStep;
        if (fixedStep <= 0 || rows.size() > static_cast<std::size_t>(std::numeric_limits<int>::max() / fixedStep))
            throw std::runtime_error("Invalid native list extent: " + list_);
        const auto viewport = contextFactory(rows.front().data).rootClientRect;
        const auto parent = slot.hasClipRect ? Intersect(slot.clipRect, viewport) : viewport;
        auto bounds = slot.rect;
        if (flow) { bounds.y += list.textBorderY; bounds.height -= 2 * list.textBorderY; }
        clip_ = Intersect(bounds, parent);
        const auto rowContext = [&](std::size_t index, int delta) {
            auto context = contextFactory(rows[index].data);
            context.rootClientRect = slot.rect;
            context.windowOffsetX += list.textBorderX;
            context.windowOffsetY += delta;
            return context;
        };
        struct FlowRow { int top, height; std::vector<Text> labels; };
        std::vector<FlowRow> layout;
        std::int64_t content = 0;
        if (flow)
        {
            layout.reserve(rows.size());
            for (std::size_t index = 0; index < rows.size(); ++index)
            {
                const auto context = rowContext(index, 0);
                FlowRow row{static_cast<int>(content), root.height, row_.BuildTextCommands(context)};
                for (auto& label : row.labels)
                {
                    label.wrap = true;
                    const int right = std::min({slot.rect.x + slot.rect.width - list.textBorderX,
                        label.rect.x + label.rect.width, parent.x + parent.width});
                    label.rect.x = std::max(label.rect.x, parent.x);
                    label.rect.width = std::max(0, right - label.rect.x);
                    if (!label.rect.width) continue;
                    if (!context.measureText) throw std::runtime_error("Native list requires font metrics: " + list_);
                    const auto measured = context.measureText(label);
                    if (measured.lineAdvance <= 0) throw std::runtime_error("Unresolved diplomatic status font: " + label.font);
                    label.rect.height = measured.height;
                    row.height = std::max(row.height, label.rect.y - slot.rect.y - root.y + label.rect.height);
                    step_ = measured.lineAdvance;
                }
                content += static_cast<std::int64_t>(row.height) + list.spacing;
                if (content > std::numeric_limits<int>::max()) throw std::runtime_error("Native list too tall: " + list_);
                layout.push_back(std::move(row));
            }
        }
        else content = static_cast<std::int64_t>(rows.size()) * fixedStep;
        const auto overflow = content - list.spacing + root.y + 2LL * list.textBorderY - slot.rect.height;
        if (overflow > std::numeric_limits<int>::max()) throw std::runtime_error("Native list too tall: " + list_);
        maximum_ = static_cast<int>(std::max<std::int64_t>(0, overflow));
        offset_ = std::clamp(offset_, 0, maximum_);
        for (std::size_t index = 0; index < rows.size(); ++index)
        {
            const int top = flow ? layout[index].top : static_cast<int>(index) * fixedStep;
            const int delta = list.textBorderY + top - offset_;
            if (flow)
            {
                const int rowTop = slot.rect.y + root.y + delta;
                if (rowTop >= clip_.y + clip_.height || rowTop + layout[index].height <= clip_.y) continue;
            }
            else if (delta < -2 * fixedStep || delta >= slot.rect.height + fixedStep) continue;
            auto context = rowContext(index, delta);
            auto rowWidgets = row_.ResolveLayout(context);
            auto labels = flow ? std::move(layout[index].labels) : row_.BuildTextCommands(context);
            if (flow)
            {
                for (auto& label : labels)
                {
                    label.rect.y += delta;
                    if (label.hasClipRect) label.clipRect.y += delta;
                    for (auto& widget : rowWidgets)
                        if (widget.definition == label.definition) widget.rect = label.rect;
                }
                for (auto& widget : rowWidgets)
                    if (widget.definition == row_.Definition()) widget.rect.height = layout[index].height;
            }
            int left = clip_.x, right = clip_.x + clip_.width;
            for (const auto& widget : rowWidgets)
                if (widget.visible && widget.definition && widget.definition->type != presentation::gui::WidgetType::Window)
                {
                    left = std::min(left, widget.rect.x);
                    right = std::max(right, widget.rect.x + widget.rect.width);
                }
            clip_.x = std::max(left, parent.x);
            clip_.width = std::max(0, std::min(right, parent.x + parent.width) - clip_.x);
            const auto place = [&](auto& item) {
                item.listName = rows[index].keySpace.empty() ? list_ : rows[index].keySpace;
                item.listIndex = static_cast<int>(index);
                item.listItemId = rows[index].id;
                item.zOrder += slot.zOrder + 1;
                item.clipRect = item.hasClipRect ? Intersect(item.clipRect, clip_) : clip_;
                item.hasClipRect = true;
            };
            for (auto& widget : rowWidgets)
            {
                widget.enabled = widget.enabled && slot.enabled;
                widget.opacity *= slot.opacity;
                widget.depth += slot.depth + 1;
                place(widget);
                widget.order = widgets.size();
                if (widget.visible && widget.definition && widget.definition->type == presentation::gui::WidgetType::Button
                    && !widget.definition->textSource.empty())
                {
                    Text label;
                    label.definition = widget.definition;
                    label.rect = widget.rect;
                    label.text = rows[index].data.ResolveText(widget.definition->textSource);
                    label.font = widget.definition->font;
                    label.fontSize = widget.definition->fontSize;
                    label.alignment = presentation::gui::GuiTextAlignment::Center;
                    std::copy_n(widget.definition->textColor, 3, label.color);
                    label.zOrder = widget.zOrder - slot.zOrder - 1;
                    label.opacity = widget.opacity;
                    label.clipRect = widget.clipRect;
                    label.hasClipRect = widget.hasClipRect;
                    place(label);
                    text.push_back(std::move(label));
                }
                widgets.push_back(std::move(widget));
            }
            for (auto& label : labels) { label.opacity *= slot.opacity; place(label); text.push_back(std::move(label)); }
        }
    }
private:
    static presentation::gui::GuiRect Intersect(const presentation::gui::GuiRect& first, const presentation::gui::GuiRect& second)
    {
        const auto left = std::max(first.x, second.x), top = std::max(first.y, second.y);
        return {left, top, std::max(0, std::min(first.x + first.width, second.x + second.width) - left),
            std::max(0, std::min(first.y + first.height, second.y + second.height) - top)};
    }
    std::string list_;
    presentation::gui::GuiWindowRuntime row_;
    presentation::gui::GuiRect clip_;
    int offset_ = 0, step_ = 1, maximum_ = 0;
    bool enabled_ = false;
};

class PlayerDiplomacyView
{
    struct Country { kernel::EntityId entity; std::string tag, name, faction; std::set<std::string> continents; std::optional<std::pair<int,int>> alignment; };
    enum class Filter { All, Self, Unaligned, Neighbours, Faction, Continent, Major };
    enum class Tab { Information, Relations, Goals };
public:
    void Bind(const presentation::gui::GuiInterpreter& gui, const host::StandaloneSession& session,
        const presentation_contract::PresentationAsset& panel, kernel::EntityId player)
    {
        *this = {};
        player_ = selected_ = player;
        countryType_ = kernel::StableEntityTypeId(panel.properties.at("player_type"));
        victoryMember_ = panel.properties.at("victory_weight_member");
        victoryTooltip_ = panel.properties.at("faction_victory_tooltip");
        countries_.Bind(gui, "country_listbox", "diplomatic_country_entry");
        actions_.Bind(gui, "diploaction_list", "diploactionentry");
        status_.Bind(gui, "diplostatus_list", "diplo_status_entry");
        relations_.Bind(gui, "domestictext_relationlist", "domesticpanel_relation_entry");
        std::string error;
        if (!details_.Bind(session, error)) throw std::runtime_error(error);
        if (!goal_.Bind(gui, "goal_overview_entry")) throw std::runtime_error("Missing native war goal row");
        const auto* start = gui.FindPosition("diplomacy_sort_faction_start");
        const auto* offset = gui.FindPosition("diplomacy_sort_faction_offset");
        if (!start || !offset || !factionButton_.Bind(gui, "diplomacy_faction_sort_window"))
            throw std::runtime_error("Missing native faction filter template or placement");
        factionStart_ = *start;
        factionOffset_ = *offset;
        const auto position = [&](const char* name) {
            const auto* found = gui.FindPosition(name);
            if (!found) throw std::runtime_error(std::string("Missing diplomacy position: ") + name);
            return *found;
        };
        continentOrigin_ = position("continent_offset");
        continentStep_ = position("continent_start");
        continentEnd_ = position("continent_end");
        groupOrigin_ = position("faction_start");
        groupStep_ = position("faction_offset");
        alignmentOrigin_ = position("alignment_origo");
        const auto* aligner = gui.FindTemplate("alignment_button");
        if (!aligner || !(alignmentSprite_ = gui.FindSprite(aligner->spriteName)))
            throw std::runtime_error("Missing native diplomatic alignment marker");
        aligner_ = *aligner;
        aligner_.actions.onClick = "diplomacy.aligner";
        const auto* continentButton = gui.FindTemplate("continent_button");
        if (!continentButton || !(continentSprite_ = gui.FindSprite(continentButton->spriteName))
            || !group_.Bind(gui, "faction_box_window") || !member_.Bind(gui, "faction_member_entry"))
            throw std::runtime_error("Missing native diplomatic continent or faction controls");
        continentButton_ = *continentButton;
        continentButton_.actions.onClick = "diplomacy.continent";
        std::istringstream continents(panel.properties.at("continent_filters"));
        for (std::string key; continents >> key;) continentKeys_.push_back(std::move(key));
        const auto definitionType = kernel::StableStaticDefinitionTypeId(panel.properties.at("country_definition_type"));
        const auto& catalog = session.Catalog();
        const auto factionType = kernel::StableStaticDefinitionTypeId(panel.properties.at("faction_definition_type"));
        const auto goalType = kernel::StableStaticDefinitionTypeId(panel.properties.at("war_goal_definition_type"));
        for (const auto type : {definitionType, factionType, goalType})
        for (const auto index : catalog.StaticDefinitionIndexesOfType(type))
        {
            const auto& definition = catalog.StaticDefinitions()[index];
            if (definition.type == goalType)
            {
                const auto spriteSlot = catalog.ResolveStaticDefinitionFieldSlot(definition.id, panel.properties.at("war_goal_frame"));
                const auto identifier = catalog.ResolveStaticDefinitionFieldSlot(definition.id, panel.properties.at("war_goal_identifier"));
                const auto* frame = spriteSlot ? catalog.FindStaticDefinitionValue(definition.id, *spriteSlot) : nullptr;
                const auto* key = identifier ? catalog.FindStaticDefinitionValue(definition.id, *identifier) : nullptr;
                if (frame && key && std::get_if<std::int64_t>(&frame->data))
                    goalFrames_.emplace(std::get<std::string>(key->data), static_cast<int>(std::get<std::int64_t>(frame->data)));
            }
            if (definition.type == factionType)
            {
                const auto slot = catalog.ResolveStaticDefinitionFieldSlot(definition.id, panel.properties.at("faction_group_field"));
                const auto* value = slot ? catalog.FindStaticDefinitionValue(definition.id, *slot) : nullptr;
                const auto* group = value ? std::get_if<kernel::MechanismValue::Object>(&value->data) : nullptr;
                if (!group) continue;
                const auto tag = group->find(panel.properties.at("faction_tag_key"));
                const auto icon = group->find(panel.properties.at("faction_icon_key"));
                if (tag != group->end() && icon != group->end())
                    factionFrames_.emplace(std::get<std::string>(tag->second.data), static_cast<int>(std::get<std::int64_t>(icon->second.data)));
            }
            if (definition.type != definitionType) continue;
            const auto major = catalog.ResolveStaticDefinitionFieldSlot(definition.id, panel.properties.at("country_definition_major"));
            const auto tag = catalog.ResolveStaticDefinitionFieldSlot(definition.id, panel.properties.at("country_definition_tag"));
            const auto* flag = major ? catalog.FindStaticDefinitionValue(definition.id, *major) : nullptr;
            const auto* name = tag ? catalog.FindStaticDefinitionValue(definition.id, *tag) : nullptr;
            if (flag && std::get_if<bool>(&flag->data) && std::get<bool>(flag->data) && name)
                majorTags_.insert(std::get<std::string>(name->data));
        }
        factionSpritePrefix_ = panel.properties.at("faction_sprite_prefix");
        std::istringstream factions(panel.properties.at("faction_filters"));
        for (std::string key; factions >> key; )
        {
            if (!gui.FindSprite(factionSpritePrefix_ + key)) throw std::runtime_error("Missing faction filter sprite: " + key);
            factionKeys_.push_back(key);
        }
        for (const auto& asset : session.PresentationAssets())
            if (asset.canonicalName == panel.properties.at("diplomacy_query_asset"))
                for (const auto& query : asset.queries)
                {
                    if (!kernel::CompileQueryBinding(query.binding, session.Catalog(), queries_[query.name], error))
                        throw std::runtime_error(query.name + ": " + error);
                }
    }

    kernel::EntityId Selected() const { return selected_; }
    std::size_t CountryCount() const { return countriesData_.size(); }
    const DiplomacyVictoryPoints& VictoryPoints() const { return victory_; }
    std::optional<std::string> FactionTip(std::uint64_t row) const
    {
        if (!row || row > factionKeys_.size()) return {};
        const auto found = factionTips_.find(factionKeys_[row - 1]);
        return found == factionTips_.end() ? std::nullopt : std::optional<std::string>(found->second);
    }
    const DiplomacyDetails::Goal* GoalRow(std::string_view list, std::uint64_t id) const
    {
        if (list != "goals_by_us" && list != "goals_at_us") return nullptr;
        const auto& rows = list == "goals_by_us" ? detailReading_.goalsByUs : detailReading_.goalsAtUs;
        for (const auto& row : rows) if (row.war.value == id) return &row;
        return nullptr;
    }
    std::string Tag(std::uint64_t id) const
    {
        for (const auto& country : countriesData_) if (country.entity.value == id) return country.tag;
        return {};
    }
    bool Handle(const presentation::gui::GuiActionEvent& event)
    {
        if (event.phase != presentation::gui::GuiActionPhase::Click) return false;
        if (event.action == "diplomacy.country")
        {
            if (event.sourceListName != "country_listbox" || !event.hasItemId
                || std::none_of(countryRows_.begin(), countryRows_.end(), [&](const auto& row){ return row.id == event.itemId; })) return false;
            selected_ = kernel::EntityId{event.itemId};
        }
        else if (event.action == "diplomacy.self") filter_ = Filter::Self;
        else if (event.action == "diplomacy.all") filter_ = Filter::All;
        else if (event.action == "diplomacy.unaligned") filter_ = Filter::Unaligned;
        else if (event.action == "diplomacy.neighbours") filter_ = Filter::Neighbours;
        else if (event.action == "diplomacy.majors") filter_ = Filter::Major;
        else if (event.action == "diplomacy.info") tab_ = Tab::Information;
        else if (event.action == "diplomacy.relations")
        {
            tab_ = Tab::Relations;
            relationSubject_ = selected_;
            relationByName_ = false;
            relations_.ResetScroll();
        }
        else if (event.action == "diplomacy.goals") tab_ = Tab::Goals;
        else if (event.action == "diplomacy.sort_relation_name" || event.action == "diplomacy.sort_relation_value")
        {
            if (tab_ != Tab::Relations || selected_ != relationSubject_) return false;
            relationByName_ = event.action == "diplomacy.sort_relation_name";
            auto& descending = relationByName_ ? relationNameDescending_ : relationValueDescending_;
            descending = !descending;
            relations_.ResetScroll();
        }
        else if (event.action == "diplomacy.relation_country")
        {
            if (tab_ != Tab::Relations || selected_ != relationSubject_ || event.sourceListName != "domestictext_relationlist"
                || !event.hasItemId || std::none_of(relationRows_.begin(), relationRows_.end(), [&](const auto& row) {
                    return row.id == event.itemId && row.data.ResolveBool("dip.relation_selectable");
                })) return false;
            relationChoice_ = selected_ = kernel::EntityId{event.itemId};
            tab_ = Tab::Information;
            relations_.ResetScroll();
            dirty_ = true;
            return true;
        }
        else if (event.action == "diplomacy.aligner" && event.sourceListName == "diplomacy.alignment" && event.hasItemId)
        {
            const auto found = std::find_if(countriesData_.begin(), countriesData_.end(), [&](const auto& country) {
                return country.entity.value == event.itemId && country.alignment.has_value();
            });
            if (found == countriesData_.end()) return false;
            selected_ = found->entity;
            filter_ = Filter::All;
        }
        else if (event.action == "diplomacy.continent" && event.sourceListName == "diplomacy.continents"
            && event.hasItemId && event.itemId && event.itemId <= continentKeys_.size())
        {
            filter_ = Filter::Continent;
            continentFilter_ = continentKeys_[event.itemId - 1];
        }
        else if (event.action == "diplomacy.member" && event.sourceListName == "diplomacy.members" && event.hasItemId)
        {
            const auto member = std::find_if(countriesData_.begin(), countriesData_.end(), [&](const auto& country) {
                return country.entity.value == event.itemId && !country.faction.empty();
            });
            if (member == countriesData_.end()) return false;
            selected_ = member->entity;
            filter_ = Filter::Faction;
            factionFilter_ = member->faction;
        }
        else if (event.action == "diplomacy.faction" && event.sourceListName == "diplomacy.factions" && event.hasItemId
            && event.itemId && event.itemId <= factionKeys_.size())
        {
            filter_ = Filter::Faction;
            factionFilter_ = factionKeys_[event.itemId - 1];
        }
        else if (event.action == "diplomacy.sort_name") descending_ = !descending_;
        else return false;
        if (event.action != "diplomacy.country" && event.action != "diplomacy.info" && event.action != "diplomacy.relations"
            && event.action != "diplomacy.goals" && event.action != "diplomacy.sort_relation_name"
            && event.action != "diplomacy.sort_relation_value")
        {
            countries_.ResetScroll();
            if (event.action != "diplomacy.sort_name") relationChoice_ = {};
        }
        dirty_ = true;
        return true;
    }

    template<class Localize>
    void Refresh(const host::StandaloneSession& session, const Localize& localize,
        const presentation::LocalisationCsvCatalog& localisation, presentation::gui::GuiDataRegistry& data)
    {
        const auto& snapshot = session.Runtime().Query();
        const auto evaluate = [&](runtime::QuerySubject subject, const char* name) {
            kernel::AlgorithmExecutionPolicy policy;
            policy.instructionBudget = subject.kind == kernel::QuerySubjectKind::World ? 524288 : 131072;
            runtime::AlgorithmExecutionBudget budget(policy);
            auto result = runtime::EvaluateQueryBinding(queries_.at(name), snapshot, session.Catalog(), subject, budget);
            if (!result && (result.status == runtime::QueryEvaluationStatus::Fault || result.status == runtime::QueryEvaluationStatus::BudgetExceeded))
                throw std::runtime_error(std::string(name) + ": " + result.message);
            return result;
        };
        const auto read = [&](kernel::EntityId entity, const char* name) {
            return evaluate({kernel::QuerySubjectKind::Entity, entity.value}, name);
        };
        if (publication_ != snapshot.Stamp().publication)
        {
            victory_.Refresh(evaluate({kernel::QuerySubjectKind::World, 0}, "diplomacy.victory.provinces"), victoryMember_, read);
            factionTips_.clear();
            if (const auto* tooltip = localisation.Find(victoryTooltip_); tooltip && tooltip->valid)
                for (const auto& key : factionKeys_)
                {
                    const auto points = victory_.factions.find(key);
                    factionTips_[key] = DiplomacyVictoryPoints::FactionTip(presentation::ExpandLocalisationNewlines(tooltip->text),
                        localize(key), points == victory_.factions.end() ? 0.0 : points->second, victory_.world);
                }
            countriesData_.clear();
            for (const auto entity : snapshot.Entities().FindByType(countryType_))
            {
                const auto tag = read(entity, "diplomacy.active_tag");
                if (tag.items.empty()) continue;
                const auto& key = std::get<std::string>(tag.items.front().value.data);
                const auto faction = read(entity, "diplomacy.faction");
                countriesData_.push_back({entity, key, localize(key), faction.items.empty() ? std::string{} : std::get<std::string>(faction.items.front().value.data), {}, {}});
                const auto alignment = read(entity, "diplomacy.alignment");
                if (!alignment.items.empty())
                {
                    const auto& coordinates = std::get<kernel::MechanismValue::Object>(alignment.items.front().value.data);
                    const auto coordinate = [&](const char* axis) -> std::optional<int> {
                        const auto found = coordinates.find(axis);
                        if (found == coordinates.end()) return {};
                        double value;
                        if (auto* decimal = std::get_if<double>(&found->second.data)) value = *decimal;
                        else if (auto* integer = std::get_if<std::int64_t>(&found->second.data)) value = static_cast<double>(*integer);
                        else return {};
                        if (!std::isfinite(value) || value < std::numeric_limits<short>::min() || value > std::numeric_limits<short>::max()) return {};
                        return static_cast<int>(value);
                    };
                    const auto horizontal = coordinate("x"), vertical = coordinate("y");
                    if (horizontal && vertical) countriesData_.back().alignment = std::make_pair(*horizontal, *vertical);
                }
                for (const auto& item : read(entity, "diplomacy.capital_continents").items)
                    countriesData_.back().continents.insert(std::get<std::string>(item.value.data));
            }
            publication_ = snapshot.Stamp().publication;
            neighbours_.reset();
            dirty_ = true;
        }
        if (!dirty_) return;
        dirty_ = false;
        std::sort(countriesData_.begin(), countriesData_.end(), [&](const auto& first, const auto& second) {
            const auto left = std::tie(first.name, first.tag), right = std::tie(second.name, second.tag);
            return descending_ ? right < left : left < right;
        });
        countryRows_.clear();
        if (filter_ == Filter::Neighbours && !neighbours_)
        {
            std::set<std::uint64_t> controlled, perimeter;
            for (const auto& item : read(player_, "diplomacy.controlled_land").items) controlled.insert(item.subject.id);
            for (const auto province : controlled)
                for (const auto& item : read(kernel::EntityId{province}, "diplomacy.adjacent_land").items)
                    if (!controlled.count(item.subject.id)) perimeter.insert(item.subject.id);
            neighbours_.emplace();
            for (const auto province : perimeter)
                for (const auto& item : read(kernel::EntityId{province}, "diplomacy.controller").items)
                    if (item.subject.id != player_.value) neighbours_->insert(item.subject.id);
        }
        for (const auto& country : countriesData_)
        {
            if ((filter_ == Filter::Self && country.entity != player_) || (filter_ == Filter::Unaligned && !country.faction.empty())
                || (filter_ == Filter::Faction && country.faction != factionFilter_)) continue;
            if (filter_ == Filter::Neighbours && !neighbours_->count(country.entity.value)) continue;
            if (filter_ == Filter::Major && !majorTags_.count(country.tag)) continue;
            if (filter_ == Filter::Continent && !country.continents.count(continentFilter_)) continue;
            countryRows_.push_back({country.entity.value, {}});
            countryRows_.back().data.Set("dip.country_name", country.name);
        }
        if (relationChoice_ != selected_ || (relationChoice_ && Tag(relationChoice_.value).empty())) relationChoice_ = {};
        if (!relationChoice_ && std::none_of(countryRows_.begin(), countryRows_.end(), [&](const auto& row){ return row.id == selected_.value; }))
            selected_ = countryRows_.empty() ? kernel::EntityId{} : kernel::EntityId{countryRows_.front().id};
        const auto numeric = [&](kernel::EntityId entity) {
            if (!entity) return std::string{};
            const auto result = read(entity, "diplomacy.neutrality");
            return result.items.empty() ? std::string{} : NativeWorldInspector::Text(&result.items.front().value);
        };
        data.Set("dip.target", static_cast<bool>(selected_));
        data.Set("dip.name", localize(Tag(selected_.value)));
        data.Set("dip.neutrality", numeric(selected_));
        data.Set("dip.our_neutrality", numeric(player_));
        if (tab_ == Tab::Relations && relationSubject_ != selected_)
        {
            tab_ = Tab::Information;
            relations_.ResetScroll();
        }
        data.Set("dip.info_tab", selected_ && tab_ == Tab::Information);
        data.Set("dip.relations_tab", selected_ && tab_ == Tab::Relations);
        data.Set("dip.goals_tab", selected_ && tab_ == Tab::Goals);
        statusRows_.clear();
        relationRows_.clear();
        bool hasRelationValues = false;
        detailReading_ = {};
        data.Set("dip.has_owned_vp", false);
        data.Set("dip.has_faction", false);
        data.Set("dip.has_ruling_party", false);
        if (selected_)
        {
            std::string error;
            kernel::AlgorithmExecutionPolicy policy;
            policy.instructionBudget = 131072;
            if (!details_.Read(session, selected_, policy, detailReading_, error, tab_ == Tab::Relations)) throw std::runtime_error(error);
            const auto party = detailReading_.RulingPartyName(localisation);
            data.Set("dip.has_ruling_party", party.has_value());
            data.Set("dip.ruling_party", party.value_or(std::string{}));
            const auto territory = victory_.territories.find(selected_);
            const auto share = territory == victory_.territories.end() ? std::nullopt : territory->second.HeldShare();
            data.Set("dip.has_owned_vp", share.has_value());
            if (share) data.Set("dip.retained_vp_share", *share);
            const auto selectedCountry = std::find_if(countriesData_.begin(), countriesData_.end(),
                [&](const auto& country){ return country.entity == selected_; });
            const auto faction = factionFrames_.find(selectedCountry->faction);
            data.Set("dip.has_faction", faction != factionFrames_.end());
            if (faction != factionFrames_.end()) data.Set("dip.target_faction_frame", faction->second);
            std::map<std::string, std::vector<std::string>> relationships;
            for (const auto& entry : detailReading_.relations)
            {
                const auto name = localize(entry.tag);
                for (const auto& fact : entry.factKeys) relationships[fact].push_back(name);
            }
            if (tab_ == Tab::Relations)
            {
                std::set<kernel::EntityId> selectable;
                for (const auto& country : countriesData_) selectable.insert(country.entity);
                for (const auto& [other, tag] : detailReading_.relationCountries)
                {
                    const auto value = detailReading_.standings.WholeTowards(other);
                    relationRows_.push_back({other.value, {}});
                    auto& row = relationRows_.back().data;
                    row.Set("dip.relation_name", localize(tag));
                    row.Set("dip.relation_selectable", selectable.count(other) != 0);
                    row.Set("dip.has_relation_value", value.has_value());
                    if (value) { row.Set("dip.relation_value", *value); hasRelationValues = true; }
                }
                std::stable_sort(relationRows_.begin(), relationRows_.end(), [&](const auto& left, const auto& right) {
                    if (relationByName_)
                    {
                        const auto first = left.data.ResolveText("dip.relation_name"), second = right.data.ResolveText("dip.relation_name");
                        return relationNameDescending_ ? first > second : first < second;
                    }
                    const auto first = detailReading_.standings.WholeTowards(kernel::EntityId{left.id});
                    const auto second = detailReading_.standings.WholeTowards(kernel::EntityId{right.id});
                    if (first.has_value() != second.has_value()) return first.has_value();
                    return first && (relationValueDescending_ ? *first > *second : *first < *second);
                });
            }
            for (auto& [key, members] : relationships)
            {
                std::sort(members.begin(), members.end());
                std::string names;
                for (const auto& name : members) { if (!names.empty()) names += ", "; names += name; }
                auto value = localize(key);
                const auto token = value.find("$LIST$");
                if (token == std::string::npos) continue;
                value.replace(token, 6, names);
                statusRows_.push_back({statusRows_.size() + 1, {}});
                statusRows_.back().data.Set("dip.status", std::move(value));
            }
        }
        const auto current = detailReading_.standings.WholeTowards(player_);
        data.Set("dip.has_current_relation", current.has_value());
        if (current) data.Set("dip.current_relation", *current);
        else data.Remove("dip.current_relation");
        data.Set("dip.has_relation_values", hasRelationValues);
    }

    bool Scroll(int horizontal, int vertical, int steps)
    { return countries_.Scroll(horizontal, vertical, steps) || actions_.Scroll(horizontal, vertical, steps)
          || relations_.Scroll(horizontal, vertical, steps) || status_.Scroll(horizontal, vertical, steps); }
    template<class Factory>
    void Append(std::vector<presentation::gui::GuiResolvedWidget>& widgets, std::vector<presentation::gui::GuiTextCommand>& text,
        const std::vector<DiplomacyList::Row>& actionRows, const Factory& factory)
    {
        const auto root = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
            return widget.visible && widget.definition && widget.definition->name == "country_diplomacy";
        });
        if (root == widgets.end()) return;
        const auto rect = root->rect;
        auto buttonText = [&](const auto& widget, std::string caption) {
            presentation::gui::GuiTextCommand command;
            command.definition = widget.definition;
            command.rect = widget.rect;
            command.text = std::move(caption);
            command.font = widget.definition->font;
            command.fontSize = widget.definition->fontSize;
            std::copy_n(widget.definition->textColor, 3, command.color);
            command.alignment = presentation::gui::GuiTextAlignment::Center;
            command.zOrder = widget.zOrder;
            text.push_back(std::move(command));
        };
        presentation::gui::GuiDataRegistry empty;
        const auto base = factory(empty);
        int textureWidth = 0, textureHeight = 0;
        if (base.textureSize && base.textureSize(aligner_.spriteName, textureWidth, textureHeight))
        {
            const auto frame = presentation::gui::ResolveSpriteFrameSourceRect(*alignmentSprite_, textureWidth, textureHeight, aligner_.frame);
            const auto appendMarker = [&](const Country& country) {
                if (!country.alignment) return;
                presentation::gui::GuiResolvedWidget widget;
                widget.definition = &aligner_;
                widget.spriteName = aligner_.spriteName;
                widget.rect = {rect.x + alignmentOrigin_.x + country.alignment->first + aligner_.rect.x,
                    rect.y + alignmentOrigin_.y + country.alignment->second + aligner_.rect.y, frame.width, frame.height};
                widget.listName = "diplomacy.alignment";
                widget.listIndex = 0;
                widget.listItemId = country.entity.value;
                widget.zOrder = 1;
                widget.order = widgets.size();
                widgets.push_back(std::move(widget));
            };
            for (const auto& country : countriesData_) if (country.entity != selected_) appendMarker(country);
            for (const auto& country : countriesData_) if (country.entity == selected_) appendMarker(country);
        }
        if (base.textureSize && base.textureSize(continentButton_.spriteName, textureWidth, textureHeight))
        {
            auto frame = presentation::gui::ResolveSpriteFrameSourceRect(*continentSprite_, textureWidth, textureHeight, continentButton_.frame);
            int horizontal = continentOrigin_.x, vertical = continentOrigin_.y;
            for (std::size_t index = 0; index < continentKeys_.size(); ++index)
            {
                presentation::gui::GuiResolvedWidget widget;
                widget.definition = &continentButton_;
                widget.spriteName = continentButton_.spriteName;
                widget.rect = {rect.x + horizontal + continentButton_.rect.x, rect.y + vertical + continentButton_.rect.y,
                    continentButton_.rect.width > 0 ? continentButton_.rect.width : frame.width,
                    continentButton_.rect.height > 0 ? continentButton_.rect.height : frame.height};
                widget.order = widgets.size();
                widget.zOrder = 1;
                widget.listName = "diplomacy.continents";
                widget.listItemId = index + 1;
                widget.listIndex = static_cast<int>(index);
                buttonText(widget, base.localizationResolver(continentKeys_[index]));
                widgets.push_back(std::move(widget));
                horizontal += continentStep_.x;
                vertical += continentStep_.y;
                if (horizontal >= continentEnd_.x) { horizontal = continentOrigin_.x; vertical += continentEnd_.y; }
            }
        }
        for (std::size_t index = 0; index < factionKeys_.size(); ++index)
        {
            const auto& key = factionKeys_[index];
            presentation::gui::GuiDataRegistry data;
            data.Set("dip.filter_sprite", factionSpritePrefix_ + key);
            auto context = factory(data);
            context.rootClientRect = rect;
            context.windowOffsetX += factionStart_.x + static_cast<int>(index) * factionOffset_.x;
            context.windowOffsetY += factionStart_.y + static_cast<int>(index) * factionOffset_.y;
            for (auto& widget : factionButton_.ResolveLayout(context))
            {
                widget.listName = "diplomacy.factions";
                widget.listItemId = index + 1;
                widget.listIndex = static_cast<int>(index);
                widget.order = widgets.size();
                ++widget.zOrder;
                if (widget.definition && widget.definition->type == presentation::gui::WidgetType::Button)
                {
                    buttonText(widget, context.localizationResolver(key));
                }
                widgets.push_back(std::move(widget));
            }
            data.Set("dip.faction_name", context.localizationResolver(key));
            data.Set("dip.has_world_vp", victory_.world > 0);
            if (victory_.world > 0)
            {
                const auto points = victory_.factions.find(key);
                data.Set("dip.faction_vp_share", (points == victory_.factions.end() ? 0.0 : points->second) / victory_.world);
            }
            const auto frame = factionFrames_.find(key);
            data.Set("dip.faction_icon", frame != factionFrames_.end());
            if (frame != factionFrames_.end()) data.Set("dip.faction_frame", frame->second);
            auto groupContext = factory(data);
            groupContext.rootClientRect = rect;
            groupContext.windowOffsetX += groupOrigin_.x + static_cast<int>(index) * groupStep_.x;
            groupContext.windowOffsetY += groupOrigin_.y + static_cast<int>(index) * groupStep_.y;
            presentation::gui::GuiRect box;
            int spacing = 0;
            for (auto& widget : group_.ResolveLayout(groupContext))
            {
                if (widget.definition && widget.definition->name == "faction_box")
                {
                    box = widget.rect;
                    spacing = widget.definition->spacing;
                }
                widget.listName = "diplomacy.factions";
                widget.listItemId = index + 1;
                widget.listIndex = static_cast<int>(index);
                widget.order = widgets.size();
                ++widget.zOrder;
                widgets.push_back(std::move(widget));
            }
            for (auto& label : group_.BuildTextCommands(groupContext)) { ++label.zOrder; text.push_back(std::move(label)); }
            std::vector<const Country*> members;
            for (const auto& country : countriesData_) if (country.faction == key) members.push_back(&country);
            std::sort(members.begin(), members.end(), [](const auto* first, const auto* second) { return first->tag < second->tag; });
            const int width = member_.Definition()->rect.width;
            if (box.width <= 0 || width <= 0) continue;
            const int step = members.size() < 2 ? 0 : std::clamp((box.width - width) / static_cast<int>(members.size() - 1), 0, width + std::max(0, spacing));
            for (std::size_t memberIndex = 0; memberIndex < members.size(); ++memberIndex)
            {
                auto entryContext = factory(empty);
                entryContext.rootClientRect = box;
                entryContext.windowOffsetX += static_cast<int>(memberIndex) * step;
                for (auto& widget : member_.ResolveLayout(entryContext))
                {
                    widget.listName = "diplomacy.members";
                    widget.listIndex = static_cast<int>(memberIndex);
                    widget.listItemId = members[memberIndex]->entity.value;
                    widget.order = widgets.size();
                    widget.zOrder += 2;
                    widget.clipRect = box;
                    widget.hasClipRect = true;
                    widgets.push_back(std::move(widget));
                }
            }
        }
        countries_.Append(widgets, text, countryRows_, factory);
        actions_.Append(widgets, text, actionRows, factory);
        status_.Append(widgets, text, statusRows_, factory);
        relations_.Append(widgets, text, relationRows_, factory);
        const auto showGoals = [&](const char* slot, const auto& goals) {
            const auto box = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget){
                return widget.visible && widget.definition && widget.definition->name == slot;
            });
            if (box == widgets.end() || goals.empty()) return;
            const auto viewport = box->rect;
            const auto width = goal_.Definition()->rect.width;
            const int step = goals.size() < 2 ? 0 : std::clamp((viewport.width - width) / static_cast<int>(goals.size() - 1),
                0, width + std::max(0, box->definition->spacing));
            for (std::size_t index = 0; index < goals.size(); ++index)
            {
                presentation::gui::GuiDataRegistry values;
                const auto frame = goalFrames_.find(goals[index].casusBelli);
                values.Set("dip.goal_has_icon", frame != goalFrames_.end());
                if (frame != goalFrames_.end()) values.Set("dip.goal_frame", frame->second);
                auto context = factory(values);
                context.rootClientRect = viewport;
                context.windowOffsetX += static_cast<int>(index) * step;
                for (auto& widget : goal_.ResolveLayout(context))
                {
                    widget.listName = slot;
                    widget.listItemId = goals[index].war.value;
                    widget.listIndex = static_cast<int>(index);
                    widget.order = widgets.size();
                    widget.zOrder += 2;
                    widgets.push_back(std::move(widget));
                }
            }
        };
        showGoals("goals_by_us", detailReading_.goalsByUs);
        showGoals("goals_at_us", detailReading_.goalsAtUs);
    }
private:
    std::map<std::string,kernel::CompiledQueryBinding> queries_;
    std::optional<std::uint64_t> publication_;
    std::optional<std::set<std::uint64_t>> neighbours_;
    DiplomacyList countries_, actions_, status_;
    DiplomacyList relations_;
    DiplomacyDetails details_;
    DiplomacyDetails::Reading detailReading_;
    presentation::gui::GuiWindowRuntime goal_;
    std::vector<DiplomacyList::Row> relationRows_;
    Tab tab_ = Tab::Information;
    kernel::EntityId relationSubject_, relationChoice_;
    bool relationByName_ = false, relationNameDescending_ = false, relationValueDescending_ = true;
    presentation::gui::GuiWindowRuntime factionButton_;
    presentation::gui::GuiWindowRuntime group_, member_;
    presentation::gui::WidgetDefinition continentButton_;
    presentation::gui::WidgetDefinition aligner_;
    presentation::gui::PositionResource alignmentOrigin_;
    const presentation::gui::SpriteResource* alignmentSprite_ = nullptr;
    const presentation::gui::SpriteResource* continentSprite_ = nullptr;
    presentation::gui::PositionResource continentOrigin_, continentStep_, continentEnd_, groupOrigin_, groupStep_;
    std::vector<std::string> continentKeys_;
    std::set<std::string> majorTags_;
    std::string continentFilter_;
    presentation::gui::PositionResource factionStart_, factionOffset_;
    std::string factionFilter_, factionSpritePrefix_;
    std::vector<std::string> factionKeys_;
    std::map<std::string, int> factionFrames_;
    std::map<std::string, int> goalFrames_;
    std::vector<Country> countriesData_;
    DiplomacyVictoryPoints victory_;
    std::string victoryMember_, victoryTooltip_;
    std::map<std::string, std::string> factionTips_;
    std::vector<DiplomacyList::Row> countryRows_, statusRows_;
    kernel::EntityTypeId countryType_;
    kernel::EntityId player_, selected_;
    Filter filter_ = Filter::All;
    bool descending_ = false, dirty_ = true;
};

}
