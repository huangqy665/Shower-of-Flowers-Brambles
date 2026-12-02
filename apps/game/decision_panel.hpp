#pragma once

#include <algorithm>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "gui_runtime.hpp"
#include "localisation_csv.hpp"
#include "native_interaction_panel.hpp"
#include "standalone_session.hpp"

namespace dillen::apps {

inline std::vector<host::StandaloneSourceLayerConfig> PlayerDecisionSourceLayers()
{
    return {
        {"player_decision_interface", "Dillen-Game/presentation/interface", 236, {}, "",
            {"country_diplomacy.dasset", "country_diplomacy_sprites.dasset", "wardialog_sprites.dasset", "native_politics_sprites.dasset",
             "native_technology_sprites.dasset", "native_domesticpanel_sprites.dasset", "native_espionage_sprites.dasset",
             "diplomacy_extra_*.dasset", "packages/native_decisions.dpackage"}},
        {"player_decision_binding", "Dillen-Game/presentation/decisions", 245, {}, "", {}},
        {"player_decision_panel", "Dillen-Game/presentation/player_decisions", 270, {}, "", {}}
    };
}

class PlayerDecisionPanel
{
public:
    using RoleBindings = std::map<std::string, std::vector<kernel::MechanismReference>>;
    using ContextFactory = std::function<presentation::gui::GuiLayoutContext(const presentation::gui::GuiDataRegistry&)>;

    struct Entry
    {
        std::uint64_t id = 0;
        std::string identity;
        std::string title;
        std::string description;
        std::string source;
        std::string reason;
        std::string localisationIssue;
        runtime::SemanticPredicateResult potential;
        runtime::SemanticPredicateResult allow;
        bool hasLocalizedTitle = false;
        bool registered = false;
        bool visible = false;
        bool enabled = false;
        bool diagnostic = true;
    };

    struct NotificationReading
    {
        std::int64_t count = 0;
        std::string titles;
        bool titlesAvailable = false;
        std::string diagnostic;
    };

    bool Open(
        const presentation::gui::GuiInterpreter& interpreter,
        const presentation_contract::PresentationAsset& declaration,
        const std::vector<std::shared_ptr<const parser::NativeSourceDocument>>& documents,
        const presentation::LocalisationCsvCatalog& localisation,
        const runtime::KernelRuntime& runtime,
        kernel::EntityId player,
        const RoleBindings& roles,
        const kernel::AlgorithmExecutionPolicy& policy,
        std::string& message)
    {
        Close();
        message.clear();
        const auto property = [&](const std::string& name) {
            const auto found = declaration.properties.find(name);
            return found == declaration.properties.end() ? std::string{} : found->second;
        };
        contentType_ = property("decision_content_type");
        namespace_ = property("decision_namespace");
        potentialName_ = property("potential_predicate");
        allowName_ = property("allow_predicate");
        const auto countryType = property("player_type");
        const auto titleSuffix = property("title_suffix");
        const auto descriptionSuffix = property("description_suffix");
        const auto windowName = property("entry_window");
        const auto rowWindowName = property("row_window");
        listName_ = property("list_widget");
        if (declaration.canonicalName != "dillen.presentation.player_decisions.panel"
            || declaration.kind != "gui_source" || contentType_.empty() || namespace_.empty()
            || potentialName_.empty() || allowName_.empty() || countryType.empty()
            || titleSuffix.empty() || descriptionSuffix.empty() || windowName.empty()
            || rowWindowName.empty() || listName_.empty())
        { message = "Decision panel requires its explicit presentation declaration"; return false; }
        const auto* subject = runtime.Query().Entities().Find(player);
        if (!subject || subject->type != kernel::StableEntityTypeId(countryType))
        { message = "Decision panel requires the current player's declared country entity"; return false; }
        if (!nativeWindow_.Bind(interpreter, windowName) || !rowWindow_.Bind(interpreter, rowWindowName))
        { message = "Native Decision window or row layout is not mounted"; return false; }
        const auto* nativeDefinition = nativeWindow_.Definition();
        const auto list = std::find_if(nativeDefinition->children.begin(), nativeDefinition->children.end(),
            [&](const auto& widget) { return widget.name == listName_ && widget.type == presentation::gui::WidgetType::ListBox; });
        if (list == nativeDefinition->children.end() || list->rect.width <= 0 || list->rect.height <= 0
            || rowWindow_.Definition()->rect.height <= 0 || list->spacing < 0)
        { message = "Native Decision list requires its original viewport and row geometry"; return false; }
        interpreter_ = &interpreter;
        runtime_ = &runtime;
        player_ = player;
        playerType_ = subject->type;
        diagnostics_.clear();
        std::map<std::string, std::size_t> identities;
        bool hasDecisionSource = false;
        for (const auto& document : documents)
        {
            if (!document || document->contentType != contentType_) continue;
            hasDecisionSource = true;
            if (!document->structured)
            {
                diagnostics_.push_back(std::string(document->source.VirtualPath()) + ": damaged Decision document; not executable");
                for (const auto& issue : document->structuralIssues)
                    diagnostics_.push_back(std::string(document->source.VirtualPath()) + ":"
                        + std::to_string(issue.span.begin.line) + ": " + issue.message);
                continue;
            }
            for (std::size_t index = 0; index < document->interactions.size(); ++index)
            {
                const auto& interaction = document->interactions[index];
                auto row = std::make_unique<Row>();
                row->document = document;
                row->index = index;
                row->entry.identity = interaction.identity;
                row->entry.source = std::string(document->source.VirtualPath()) + ":"
                    + std::to_string(interaction.entry ? interaction.entry->span.begin.line : 0);
                row->entry.title = Localized(localisation, interaction.identity + titleSuffix, row->entry.localisationIssue);
                row->entry.hasLocalizedTitle = row->entry.localisationIssue.empty() && !row->entry.title.empty();
                row->entry.description = Localized(localisation, interaction.identity + descriptionSuffix, row->entry.localisationIssue);
                row->arguments.subject = runtime::SemanticScopeSubject{
                    kernel::AlgorithmSemanticScopeSubjectKind::Entity, playerType_.value, player_.value, {}};
                for (const auto& role : interaction.layout.contextRoles)
                {
                    const auto found = roles.find(role.name);
                    if (found == roles.end()) row->arguments.roles.push_back(std::nullopt);
                    else row->arguments.roles.push_back(found->second);
                }
                if (!Reopen(*row, message)) { Close(); return false; }
                ++identities[interaction.layout.identityNamespace + "::" + interaction.identity];
                rows_.push_back(std::move(row));
            }
        }
        if (!hasDecisionSource)
        { Close(); message = "No parsed native Decision source is mounted for " + contentType_; return false; }
        for (auto& row : rows_)
        {
            const auto& interaction = Interaction(*row);
            if (identities.at(interaction.layout.identityNamespace + "::" + interaction.identity) != 1)
                row->bindingError = "ambiguous Decision identity: " + interaction.identity;
        }
        std::sort(rows_.begin(), rows_.end(), [](const auto& first, const auto& second) {
            return std::make_pair(first->entry.identity, first->entry.source)
                < std::make_pair(second->entry.identity, second->entry.source);
        });
        open_ = true;
        refreshedPublication_.reset();
        return Refresh(runtime, policy, message);
    }

    bool Refresh(const runtime::KernelRuntime& runtime, const kernel::AlgorithmExecutionPolicy& policy, std::string& message)
    {
        message.clear();
        if (!open_ || runtime_ != &runtime)
        { message = "Decision panel is closed or belongs to another world; reopen it"; return false; }
        const auto* player = runtime.Query().Entities().Find(player_);
        if (!player || player->type != playerType_)
        { Close(); message = "Decision panel player no longer exists"; return false; }
        // Every predicate below reads the published Query Snapshot, so a
        // publication already evaluated gives the same rows again.
        const auto publication = runtime.Query().Stamp().publication;
        if (refreshedPublication_ && *refreshedPublication_ == publication) return true;
        for (auto& row : rows_)
        {
            auto& entry = row->entry;
            entry.registered = entry.visible = entry.enabled = false;
            entry.diagnostic = true;
            entry.potential = {};
            entry.allow = {};
            entry.reason = FrozenError(*row, runtime);
            if (entry.reason.empty())
            {
                entry.registered = true;
                const auto program = Program(*row);
                entry.potential = runtime.QueryContextPredicate(program,
                    kernel::StableContextPredicateId(program, potentialName_), row->arguments, policy);
                entry.allow = runtime.QueryContextPredicate(program,
                    kernel::StableContextPredicateId(program, allowName_), row->arguments, policy);
                entry.visible = Matches(entry.potential);
                const bool ready = row->panel.Refresh(runtime, policy);
                entry.enabled = entry.visible && Matches(entry.allow) && ready;
                const auto& eligibility = !entry.visible ? entry.potential
                    : !Matches(entry.allow) ? entry.allow : row->panel.Eligibility();
                entry.diagnostic = !entry.enabled && eligibility.outcome != kernel::AlgorithmSemanticPredicateOutcome::NoMatch;
                if (!entry.visible) entry.reason = PredicateReason(potentialName_, entry.potential, runtime);
                else if (!Matches(entry.allow)) entry.reason = PredicateReason(allowName_, entry.allow, runtime);
                else if (!ready) entry.reason = row->panel.Message();
            }
            row->data = row->panel.Data();
            row->data.Set("decision.visible", entry.visible);
            row->data.Set("decision.title", entry.title);
            row->data.Set("decision.description", entry.description);
            row->data.Set("event.interactive", entry.enabled);
        }
        refreshedPublication_ = publication;
        Publish();
        return true;
    }

    bool Handle(const presentation::gui::GuiActionEvent& event)
    {
        if (!open_ || event.phase != presentation::gui::GuiActionPhase::Click) return false;
        if (event.action == "player.decisions.close") { Close(); return true; }
        if (event.action != "player.decisions.inspect" || !event.hasItemId
            || event.sourceListName != "player.decisions.rows") return false;
        auto* row = Find(event.itemId);
        if (!row || !row->entry.visible) return false;
        selected_ = row->entry.id;
        Publish();
        return true;
    }

    runtime::SemanticTransactionResult Submit(const presentation::gui::GuiActionEvent& event,
        runtime::KernelRuntime& runtime, const kernel::AlgorithmExecutionPolicy& policy)
    {
        runtime::SemanticTransactionResult result;
        result.precondition.message = "action does not identify a current player's Decision button";
        if (!open_ || runtime_ != &runtime || event.phase != presentation::gui::GuiActionPhase::Click
            || event.action != "player.decisions.submit" || event.sourceWidgetName != "select_button"
            || event.sourceListName != "player.decisions.rows" || !event.hasItemId) return result;
        auto* row = Find(event.itemId);
        if (!row) return result;
        selected_ = row->entry.id;
        const auto error = FrozenError(*row, runtime);
        if (!error.empty())
        {
            result.precondition.message = error;
        }
        else
        {
            const auto* choices = row->panel.Data().FindList("event.options");
            if (!choices || choices->items.size() != 1) return result;
            presentation::gui::GuiActionContext action;
            action.action = "player.decisions.submit";
            action.phase = "click";
            action.windowName = rowWindow_.Name();
            action.widgetName = "select_button";
            action.listName = "player.decisions.rows";
            action.listItemId = choices->items.front().id;
            action.hasListItemId = true;
            result = row->panel.Submit(action, runtime, runtime.Query().Tick(), policy);
        }
        lastResult_ = result ? "Decision committed: " + row->entry.identity
            : "Decision rejected: " + (!result.effects.message.empty() ? result.effects.message : result.precondition.message);
        if (result)
        {
            std::string errorMessage;
            if (!Reopen(*row, errorMessage)) { Close(); lastResult_ += "; " + errorMessage; return result; }
            selected_ = row->entry.id;
        }
        std::string refreshError;
        if (!Refresh(runtime, policy, refreshError)) lastResult_ += "; " + refreshError;
        return result;
    }

    std::vector<presentation::gui::GuiResolvedWidget> ResolveWidgets(const ContextFactory& contextFactory)
    {
        widgets_.clear();
        text_.clear();
        if (!open_ || !contextFactory) return {};
        const auto context = contextFactory(data_);
        const auto nativeWidgets = nativeWindow_.ResolveLayout(context);
        const auto slot = std::find_if(nativeWidgets.begin(), nativeWidgets.end(), [&](const auto& widget) {
            return widget.definition && widget.definition->name == listName_;
        });
        if (slot == nativeWidgets.end() || !slot->visible)
        { listRect_ = {}; viewport_ = {}; return {}; }
        listRect_ = slot->rect;
        const auto& list = *slot->definition;
        viewport_ = {listRect_.x + list.textBorderX, listRect_.y + list.textBorderY,
            listRect_.width - 2 * list.textBorderX, listRect_.height - 2 * list.textBorderY};
        const auto rowHeight = rowWindow_.Definition()->rect.height;
        if (viewport_.width <= 0 || viewport_.height <= 0 || list.textBorderX < 0 || list.textBorderY < 0
            || rowHeight > std::numeric_limits<int>::max() - list.spacing)
            throw std::runtime_error("Native Decision list has invalid bounds or row spacing");
        rowStep_ = rowHeight + list.spacing;
        std::string resourceError;
        if (!interpreter_->ValidateWindowSprites(rowWindow_.Name(), context, resourceError))
            throw std::runtime_error(resourceError);
        for (const auto& widget : nativeWidgets)
        {
            if (!widget.visible || !widget.definition) continue;
            const auto& name = widget.spriteName.empty() ? widget.definition->spriteName : widget.spriteName;
            if (name.empty()) continue;
            if (const auto* bar = interpreter_->FindProgressBar(name))
            {
                if (!widget.definition->valueSource.empty() && !bar->HasTexturePair())
                    throw std::runtime_error("Invalid native diplomacy progress resource: " + name);
                continue;
            }
            const auto* sprite = interpreter_->FindSprite(name);
            int width = 0, height = 0;
            if (!sprite || sprite->textureFile.empty() || !context.textureSize
                || !context.textureSize(name, width, height) || width <= 0 || height <= 0)
                throw std::runtime_error("Invalid native diplomacy sprite: " + name);
        }
        const auto displayed = VisibleRows();
        if (displayed.size() > static_cast<std::size_t>(std::numeric_limits<int>::max() / rowStep_))
            throw std::runtime_error("Native Decision list exceeds scroll coordinate range");
        const int contentHeight = displayed.empty() ? 0 : static_cast<int>(displayed.size()) * rowStep_ - list.spacing;
        maximumScroll_ = std::max(0, contentHeight - viewport_.height);
        scrollOffset_ = std::clamp(scrollOffset_, 0, maximumScroll_);
        widgets_ = nativeWidgets;
        text_ = nativeWindow_.BuildTextCommands(context);
        for (auto& command : text_)
            if (command.definition && command.definition->name == "headline_diplo")
                command.wrap = true;
        for (std::size_t index = 0; index < displayed.size(); ++index)
        {
            const auto& row = *displayed[index];
            auto rowContext = contextFactory(row.data);
            const auto origin = interpreter_->ResolveRootRect(rowWindow_.Name(), rowContext);
            rowContext.windowOffsetX += viewport_.x - origin.x;
            rowContext.windowOffsetY += viewport_.y + static_cast<int>(index) * rowStep_ - scrollOffset_ - origin.y;
            auto rowWidgets = rowWindow_.ResolveLayout(rowContext);
            auto commands = rowWindow_.BuildTextCommands(rowContext);
            for (auto& widget : rowWidgets)
            {
                widget.listName = "player.decisions.rows";
                widget.listItemId = row.entry.id;
                widget.listIndex = static_cast<int>(index);
                widget.zOrder += slot->zOrder + 1;
                widget.clipRect = listRect_;
                widget.hasClipRect = true;
                widget.order = widgets_.size();
                widgets_.push_back(std::move(widget));
            }
            for (auto& command : commands)
            {
                command.listName = "player.decisions.rows";
                command.listItemId = row.entry.id;
                command.listIndex = static_cast<int>(index);
                command.zOrder += slot->zOrder + 1;
                command.clipRect = listRect_;
                command.hasClipRect = true;
                text_.push_back(std::move(command));
            }
        }
        return widgets_;
    }

    bool ScrollAt(int horizontal, int vertical, int steps)
    {
        if (!open_ || !Contains(listRect_, horizontal, vertical)) return false;
        const auto offset = static_cast<std::int64_t>(scrollOffset_) - static_cast<std::int64_t>(steps) * rowStep_;
        scrollOffset_ = static_cast<int>(std::clamp(offset, std::int64_t{0}, static_cast<std::int64_t>(maximumScroll_)));
        return true;
    }

    const presentation::gui::GuiRect& ListViewport() const { return viewport_; }
    int ScrollOffset() const { return scrollOffset_; }
    int MaximumScroll() const { return maximumScroll_; }
    void SetScrollOffset(int offset) { scrollOffset_ = std::clamp(offset, 0, maximumScroll_); }

    std::optional<std::string> RowTooltip(const presentation::gui::GuiResolvedWidget& widget) const
    {
        if (!open_ || widget.listName != "player.decisions.rows" || !widget.definition) return std::nullopt;
        const auto* row = Find(widget.listItemId);
        if (!row || !row->entry.visible || !row->data.Find(widget.definition->tooltipSource)) return std::nullopt;
        return row->data.ResolveText(widget.definition->tooltipSource);
    }

    std::vector<presentation::gui::GuiTextCommand> BuildTextCommands() const { return text_; }
    const presentation::gui::GuiDataRegistry& Data() const { return data_; }
    presentation::gui::GuiDataRegistry& ViewData() { return data_; }
    const std::vector<std::string>& Diagnostics() const { return diagnostics_; }
    const std::string& LastResult() const { return lastResult_; }
    bool IsOpen() const { return open_; }
    kernel::EntityId Player() const { return player_; }
    bool BoundTo(const runtime::KernelRuntime& runtime, kernel::EntityId country) const
    { return open_ && runtime_ == &runtime && player_ == country; }

    NotificationReading ReadNotifications() const
    {
        NotificationReading result;
        if (!open_ || !refreshedPublication_)
        { result.diagnostic = "Decision notifications have not been refreshed"; return result; }
        if (!diagnostics_.empty()) result.diagnostic = diagnostics_.front();
        for (const auto& row : rows_)
        {
            const auto& entry = row->entry;
            if (entry.diagnostic && entry.registered && result.diagnostic.empty())
                result.diagnostic = entry.source + ": " + entry.reason;
            if (!entry.registered || !entry.visible || !entry.enabled || entry.diagnostic) continue;
            ++result.count;
            if (!entry.hasLocalizedTitle)
            {
                if (result.diagnostic.empty()) result.diagnostic = entry.source + ": missing Decision title: " + entry.identity;
                continue;
            }
            if (!result.titles.empty()) result.titles += '\n';
            result.titles += entry.title;
        }
        result.titlesAvailable = result.diagnostic.empty();
        if (!result.titlesAvailable) result.titles.clear();
        return result;
    }

    std::vector<Entry> Entries() const
    {
        std::vector<Entry> output;
        for (const auto& row : rows_) output.push_back(row->entry);
        return output;
    }

    std::string TextRepertoire() const
    {
        std::string output = lastResult_;
        for (const auto& row : rows_)
            output += row->entry.title + row->entry.description + row->entry.reason + row->entry.localisationIssue;
        for (const auto& diagnostic : diagnostics_) output += diagnostic;
        return output;
    }

    void Close()
    {
        open_ = false;
        refreshedPublication_.reset();
        rows_.clear();
        widgets_.clear();
        text_.clear();
        data_.Clear();
        diagnostics_.clear();
        interpreter_ = nullptr;
        runtime_ = nullptr;
        player_ = {};
        playerType_ = {};
        selected_ = 0;
        scrollOffset_ = 0;
        maximumScroll_ = 0;
        rowStep_ = 1;
        listRect_ = {};
        viewport_ = {};
        lastResult_.clear();
    }

private:
    struct Row
    {
        Entry entry;
        std::shared_ptr<const parser::NativeSourceDocument> document;
        std::size_t index = 0;
        runtime::SemanticEffectArguments arguments;
        adapter::NativeInteractionPanel panel;
        presentation::gui::GuiDataRegistry data;
        std::string bindingError;
    };

    static const parser::NativeInteraction& Interaction(const Row& row) { return row.document->interactions[row.index]; }
    static bool Matches(const runtime::SemanticPredicateResult& value)
    { return value.outcome == kernel::AlgorithmSemanticPredicateOutcome::Match; }

    static std::string Localized(const presentation::LocalisationCsvCatalog& catalogue, const std::string& key, std::string& issues)
    {
        const auto* text = catalogue.Find(key);
        if (text && text->valid) return presentation::ExpandLocalisationNewlines(text->text);
        if (!issues.empty()) issues += "\n";
        issues += "Missing or invalid CSV localisation: " + key;
        return "[" + key + "]";
    }

    bool Reopen(Row& row, std::string& message)
    {
        if (nextId_ == std::numeric_limits<std::uint64_t>::max())
        { message = "Decision row identity space exhausted"; return false; }
        row.entry.id = nextId_++;
        std::string reason;
        if (!row.panel.Open(row.document, row.index,
                {"event", rowWindow_.Name(), "player.decisions.rows", "event.options",
                 "player.decisions.submit", false, true, potentialName_, "select_button", 0}, row.arguments, reason))
            row.bindingError = reason;
        return true;
    }

    kernel::ContextProgramId Program(const Row& row) const
    { return kernel::StableContextProgramId(Interaction(row).layout.identityNamespace + "::" + row.entry.identity); }

    std::string FrozenError(const Row& row, const runtime::KernelRuntime& runtime) const
    {
        if (!row.bindingError.empty()) return row.bindingError;
        const auto& interaction = Interaction(row);
        if (interaction.identity.empty() || interaction.layout.identityNamespace != namespace_)
            return "Decision has no matching executable namespace declaration";
        const auto includes = [&](const std::string& field) {
            return std::find(interaction.layout.commitPredicateFields.begin(), interaction.layout.commitPredicateFields.end(), field)
                != interaction.layout.commitPredicateFields.end();
        };
        if (!includes(potentialName_) || !includes(allowName_)) return "Decision layout does not revalidate both potential and allow";
        const auto program = Program(row);
        const auto* compiled = runtime.Catalog().FindContextProgram(program);
        if (!compiled) return "Decision semantics are not registered in the frozen catalog";
        const auto* source = runtime.Catalog().SourceProvenance().FindDocument(compiled->sourceSpan.begin.source);
        if (!interaction.entry || !source || !dillen::source::SameStableSource(*source, row.document->source.Identity())
            || compiled->sourceSpan.begin.offset != interaction.entry->span.begin.offset
            || compiled->sourceSpan.end.offset != interaction.entry->span.end.offset)
            return "Decision source does not match the frozen program";
        if (!compiled->predicates.count(kernel::StableContextPredicateId(program, potentialName_))
            || !compiled->predicates.count(kernel::StableContextPredicateId(program, allowName_)))
            return "Decision frozen program lacks a declared potential or allow predicate";
        return {};
    }

    static std::string PredicateReason(const std::string& field, const runtime::SemanticPredicateResult& result,
        const runtime::KernelRuntime& runtime)
    {
        std::string message = field + ": " + (result.message.empty()
            ? (result.outcome == kernel::AlgorithmSemanticPredicateOutcome::NoMatch ? "condition is false" : "condition could not be evaluated")
            : result.message);
        if (const auto* source = runtime.Catalog().SourceProvenance().FindDocument(result.sourceSpan.begin.source))
            message += " [" + source->canonicalPath + ":" + std::to_string(result.sourceSpan.begin.line)
                + ":" + std::to_string(result.sourceSpan.begin.column) + "]";
        return message;
    }

    static bool Contains(const presentation::gui::GuiRect& rect, int horizontal, int vertical)
    {
        return horizontal >= rect.x && vertical >= rect.y
            && static_cast<std::int64_t>(horizontal) < static_cast<std::int64_t>(rect.x) + rect.width
            && static_cast<std::int64_t>(vertical) < static_cast<std::int64_t>(rect.y) + rect.height;
    }

    static std::string Describe(const Entry& entry)
    {
        return entry.title + "\n" + entry.description + "\n"
            + (entry.enabled ? "可执行：提交时重新检查 potential / allow。" : "不可执行：" + entry.reason)
            + "\n" + entry.source + (entry.localisationIssue.empty() ? "" : "\n" + entry.localisationIssue);
    }

    Row* Find(std::uint64_t id) const
    {
        for (const auto& row : rows_) if (row->entry.id == id) return row.get();
        return nullptr;
    }

    std::vector<Row*> VisibleRows() const
    {
        std::vector<Row*> output;
        for (const bool enabled : {true, false})
            for (const auto& row : rows_)
                if (row->entry.visible && row->entry.enabled == enabled) output.push_back(row.get());
        return output;
    }

    void Publish()
    {
        const auto visible = VisibleRows();
        if (!Find(selected_) || std::none_of(visible.begin(), visible.end(), [&](const auto* row) { return row->entry.id == selected_; }))
            selected_ = visible.empty() ? 0 : visible.front()->entry.id;
        const auto* selected = Find(selected_);
        const auto diagnosticCount = std::count_if(rows_.begin(), rows_.end(), [](const auto& row) { return row->entry.diagnostic; });
        presentation::gui::GuiListModel model;
        for (const auto* row : visible)
        {
            presentation::gui::GuiListItem item;
            item.id = row->entry.id;
            item.text = row->entry.title;
            item.fields["enabled"] = row->entry.enabled;
            item.fields["description"] = row->entry.description;
            item.fields["reason"] = row->entry.reason;
            item.fields["source"] = row->entry.source;
            item.fields["tooltip"] = Describe(row->entry);
            model.items.push_back(std::move(item));
        }
        data_.SetList("player.decisions.rows", std::move(model));
        data_.Set("decisions.open", open_);
        data_.Set("decisions.count", "条目 " + std::to_string(visible.size()) + " | 未接线／查询失败 "
            + std::to_string(diagnosticCount) + " | 损坏来源 " + std::to_string(diagnostics_.size()));
        data_.Set("decisions.title", selected ? selected->entry.title : "没有条目");
        data_.Set("decisions.description", selected ? selected->entry.description : "");
        data_.Set("decisions.reason", selected ? (selected->entry.enabled ? "可执行：提交时重新检查 potential / allow。"
            : "不可执行：" + selected->entry.reason) + "\n" + selected->entry.localisationIssue : "");
        data_.Set("decisions.source", selected ? selected->entry.source : "");
        data_.Set("decisions.tooltip", selected ? Describe(selected->entry) : "");
        data_.Set("decisions.result", lastResult_);
        std::string damaged;
        for (const auto& diagnostic : diagnostics_) { if (!damaged.empty()) damaged += "\n"; damaged += diagnostic; }
        data_.Set("decisions.damaged", damaged);
        widgets_.clear();
        text_.clear();
    }

    const presentation::gui::GuiInterpreter* interpreter_ = nullptr;
    const runtime::KernelRuntime* runtime_ = nullptr;
    kernel::EntityId player_;
    kernel::EntityTypeId playerType_;
    std::string contentType_;
    std::string namespace_;
    std::string potentialName_;
    std::string allowName_;
    std::string listName_;
    presentation::gui::GuiWindowRuntime nativeWindow_;
    presentation::gui::GuiWindowRuntime rowWindow_;
    presentation::gui::GuiDataRegistry data_;
    std::vector<std::unique_ptr<Row>> rows_;
    std::vector<std::string> diagnostics_;
    std::vector<presentation::gui::GuiResolvedWidget> widgets_;
    std::vector<presentation::gui::GuiTextCommand> text_;
    std::string lastResult_;
    std::uint64_t nextId_ = 1;
    std::uint64_t selected_ = 0;
    presentation::gui::GuiRect listRect_;
    presentation::gui::GuiRect viewport_;
    int scrollOffset_ = 0;
    int maximumScroll_ = 0;
    int rowStep_ = 1;
    bool open_ = false;
    std::optional<std::uint64_t> refreshedPublication_;
};

}
