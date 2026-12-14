#include "native_interaction_panel.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <functional>
#include <limits>
#include <set>
#include <utility>

namespace dillen::adapter {
namespace {

std::string Lower(std::string text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    return text;
}

bool ReserveItemIds(std::size_t count, std::uint64_t& first)
{
    static std::atomic<std::uint64_t> next{1};
    auto candidate = next.load(std::memory_order_relaxed);
    do
    {
        if (count > std::numeric_limits<std::uint64_t>::max() - candidate) return false;
        first = candidate;
    }
    while (!next.compare_exchange_weak(candidate, candidate + count, std::memory_order_relaxed));
    return true;
}

template<class Setter>
void ProjectData(const std::vector<parser::NativeInteractionField>& fields, bool caseInsensitive, Setter set)
{
    for (const auto& field : fields)
    {
        const auto* entry = field.entry;
        if (field.role != parser::NativeInteractionFieldRole::Data || !entry
            || !entry->key || !entry->relation
            || *entry->relation != syntax::RelationOperator::Assign
            || !entry->value || entry->value->kind != syntax::NodeKind::Scalar) continue;
        const auto& scalar = entry->value->scalar;
        const auto name = caseInsensitive ? Lower(std::string(entry->key->text)) : std::string(entry->key->text);
        set(name, scalar.kind == syntax::TokenKind::QuotedString
            ? syntax::DecodeQuotedString(scalar.text) : std::string(scalar.text));
    }
}

}

bool NativeInteractionPanel::Open(
    std::shared_ptr<const parser::NativeSourceDocument> document,
    std::size_t interactionIndex,
    NativeInteractionPanelSpec spec,
    runtime::SemanticEffectArguments arguments,
    std::string& message
)
{
    Close();
    document_.reset();
    data_.Clear();
    itemIds_.clear();
    program_ = {};
    message.clear();
    message_ = "interaction is not executable until refreshed";
    if (!document || !document->structured || interactionIndex >= document->interactions.size()
        || spec.dataPrefix.empty() || spec.windowName.empty() || spec.choiceListName.empty()
        || spec.choiceListSource.empty() || spec.choiceAction.empty())
    {
        message = message_ = "panel requires a structured interaction and explicit GUI bindings";
        return false;
    }
    const auto& interaction = document->interactions[interactionIndex];
    if ((spec.submitWithoutChoice && !interaction.choices.empty())
        || (!spec.directSubmitWidget.empty() && !spec.submitWithoutChoice))
    {
        message = message_ = "direct submission cannot replace declared choices";
        return false;
    }
    std::uint64_t firstItemId = 0;
    const auto itemCount = spec.submitWithoutChoice ? std::size_t{1} : interaction.choices.size();
    if (!ReserveItemIds(itemCount, firstItemId))
    {
        message = message_ = "panel item identity space exhausted";
        return false;
    }
    document_ = std::move(document);
    interactionIndex_ = interactionIndex;
    spec_ = std::move(spec);
    arguments_ = std::move(arguments);
    open_ = true;
    visible_ = spec_.visibilityPredicate.empty();
    for (std::size_t index = 0; index < itemCount; ++index)
        itemIds_.push_back(firstItemId + index);
    ProjectData(interaction.fields, interaction.layout.caseInsensitive, [&](std::string name, std::string value) {
        data_.Set(spec_.dataPrefix + ".fields." + name, std::move(value));
    });
    data_.Set(spec_.dataPrefix + ".open", true);
    data_.Set(spec_.dataPrefix + ".identity", interaction.identity);
    if (!spec_.title.empty()) data_.Set(spec_.dataPrefix + ".title", std::move(spec_.title));
    if (!spec_.description.empty()) data_.Set(spec_.dataPrefix + ".description", std::move(spec_.description));
    PublishChoices(false);
    return true;
}

bool NativeInteractionPanel::ValidateProgram(const kernel::FrozenRuntimeCatalog& catalog)
{
    program_ = {};
    const auto* interaction = Interaction();
    if (!open_ || !interaction || !interaction->entry)
    {
        message_ = "panel is closed";
        return false;
    }
    if (interaction->layout.identityNamespace.empty() || interaction->identity.empty()
        || interaction->layout.identityNamespace.find("::") != std::string::npos
        || interaction->identity.find("::") != std::string::npos)
    {
        message_ = "interaction has no executable identity declaration";
        return false;
    }
    const auto program = kernel::StableContextProgramId(
        interaction->layout.identityNamespace + "::" + interaction->identity);
    const auto* compiled = catalog.FindContextProgram(program);
    if (!compiled)
    {
        message_ = "interaction semantics are not registered in the frozen catalog";
        return false;
    }
    const auto* source = catalog.SourceProvenance().FindDocument(compiled->sourceSpan.begin.source);
    if (!source || !document_->source || !dillen::source::SameStableSource(*source, document_->source->Identity())
        || compiled->sourceSpan.begin.offset != interaction->entry->span.begin.offset
        || compiled->sourceSpan.end.offset != interaction->entry->span.end.offset)
    {
        message_ = "displayed interaction does not match the registered source";
        return false;
    }
    std::set<kernel::ContextEntryId> entries;
    if (spec_.submitWithoutChoice)
    {
        if (!interaction->choices.empty() || compiled->entries.size() != 1 || compiled->entries.front().id)
        {
            message_ = "direct submission requires exactly one registered unnamed entry";
            return false;
        }
        program_ = program;
        return true;
    }
    if (interaction->choices.empty() || compiled->entries.size() != interaction->choices.size())
    {
        message_ = "panel requires registered explicit choices";
        return false;
    }
    for (const auto& choice : interaction->choices)
    {
        const auto entry = kernel::StableContextEntryId(program, choice.identity);
        if (!choice.identityValid || choice.identity.find("::") != std::string::npos
            || !entries.insert(entry).second
            || std::none_of(compiled->entries.begin(), compiled->entries.end(),
                [&](const auto& candidate) { return candidate.id == entry; }))
        {
            message_ = "choice identity is missing, ambiguous or not registered";
            return false;
        }
    }
    program_ = program;
    return true;
}

bool NativeInteractionPanel::Refresh(
    const runtime::KernelRuntime& runtime,
    const kernel::AlgorithmExecutionPolicy& policy
)
{
    bool enabled = ValidateProgram(runtime.Catalog());
    eligibility_ = {};
    visible_ = spec_.visibilityPredicate.empty();
    if (enabled && spec_.contextCallSequence)
    {
        runtime::PendingContextCall call;
        if (!runtime.FindContextCall(spec_.contextCallSequence, call) || call.program != program_
            || call.dueTick > runtime.Query().Tick())
        {
            enabled = false;
            message_ = "pending context call is missing, mismatched or not due";
        }
        else arguments_ = std::move(call.arguments);
    }
    if (enabled && !spec_.visibilityPredicate.empty())
    {
        const auto visibility = runtime.QueryContextPredicate(program_,
            kernel::StableContextPredicateId(program_, spec_.visibilityPredicate), arguments_, policy);
        visible_ = visibility.outcome == kernel::AlgorithmSemanticPredicateOutcome::Match;
        if (!visible_)
        {
            eligibility_ = visibility;
            message_ = visibility.message.empty() ? "interaction visibility check rejected the invocation" : visibility.message;
            enabled = false;
        }
    }
    if (enabled)
    {
        eligibility_ = runtime.CheckContextProgram(program_, arguments_, policy);
        enabled = eligibility_.outcome == kernel::AlgorithmSemanticPredicateOutcome::Match;
        message_ = enabled ? std::string{} : eligibility_.message.empty()
            ? "interaction eligibility check rejected the invocation" : eligibility_.message;
    }
    PublishChoices(enabled);
    return enabled;
}

void NativeInteractionPanel::PublishChoices(bool enabled)
{
    const bool interactive = open_ && visible_ && (enabled || (spec_.allowPreviewInteraction && !program_));
    presentation::gui::GuiListModel model;
    if (const auto* interaction = Interaction())
    {
        if (spec_.submitWithoutChoice)
        {
            presentation::gui::GuiListItem item;
            item.id = itemIds_.front();
            item.fields["enabled"] = interactive;
            item.fields["visible"] = open_ && visible_;
            item.fields["identity"] = interaction->identity;
            ProjectData(interaction->fields, interaction->layout.caseInsensitive, [&](std::string name, std::string value) {
                item.fields["fields." + name] = std::move(value);
            });
            model.items.push_back(std::move(item));
        }
        for (std::size_t index = 0; index < interaction->choices.size(); ++index)
        {
            presentation::gui::GuiListItem item;
            item.id = itemIds_[index];
            item.fields["enabled"] = interactive;
            ProjectData(interaction->choices[index].fields, interaction->layout.caseInsensitive, [&](std::string name, std::string value) {
                item.fields["fields." + name] = std::move(value);
            });
            model.items.push_back(std::move(item));
        }
    }
    if (!spec_.dataPrefix.empty())
    {
        data_.Set(spec_.dataPrefix + ".ready", enabled && open_);
        data_.Set(spec_.dataPrefix + ".eligible", enabled && open_ && visible_);
        data_.Set(spec_.dataPrefix + ".visible", visible_ && open_);
        data_.Set(spec_.dataPrefix + ".interactive", interactive);
        data_.Set(spec_.dataPrefix + ".reason", message_);
        data_.SetList(spec_.choiceListSource, std::move(model));
    }
}

runtime::SemanticTransactionResult NativeInteractionPanel::Submit(
    const presentation::gui::GuiActionContext& action,
    runtime::KernelRuntime& runtime,
    std::uint64_t currentTick,
    const kernel::AlgorithmExecutionPolicy& policy
)
{
    runtime::SemanticTransactionResult result;
    result.precondition.message = "action does not identify an open panel choice";
    if (!open_ || action.action != spec_.choiceAction || action.phase != "click"
        || action.windowName != spec_.windowName || action.listName != spec_.choiceListName
        || (!spec_.directSubmitWidget.empty() && action.widgetName != spec_.directSubmitWidget)
        || !action.hasListItemId) return result;
    const auto selected = std::find(itemIds_.begin(), itemIds_.end(), action.listItemId);
    if (selected == itemIds_.end()) return result;
    const auto index = static_cast<std::size_t>(selected - itemIds_.begin());
    if (!Refresh(runtime, policy))
    {
        if (program_)
        {
            result.status = runtime::SemanticTransactionStatus::PreconditionRejected;
            result.precondition = eligibility_;
        }
        result.precondition.message = message_;
        return result;
    }
    const auto entry = spec_.submitWithoutChoice ? std::optional<kernel::ContextEntryId>{}
        : std::optional<kernel::ContextEntryId>{kernel::StableContextEntryId(program_, Interaction()->choices[index].identity)};
    if (spec_.contextCallSequence && currentTick != runtime.Query().Tick())
    {
        result.status = runtime::SemanticTransactionStatus::TickRegression;
        result.precondition.message = "pending context call requires the current authoritative tick";
        return result;
    }
    result = spec_.contextCallSequence ? runtime.ApplyContextCall(spec_.contextCallSequence, entry, policy)
        : runtime.ApplyContextProgram(program_, entry, arguments_, currentTick, policy);
    if (result) Close();
    else
    {
        Refresh(runtime, policy);
        message_ = !result.effects.message.empty() ? result.effects.message
            : !result.precondition.message.empty() ? result.precondition.message
            : "interaction transaction was rejected";
        data_.Set(spec_.dataPrefix + ".reason", message_);
    }
    return result;
}

std::vector<presentation::gui::GuiResolvedWidget> NativeInteractionPanel::ResolveWidgets(
    const presentation::gui::GuiWindowRuntime& window,
    const presentation::gui::GuiLayoutContext& context,
    const presentation::gui::GuiListRuntimeState& listState,
    const presentation::gui::GuiRuntimeInputState& inputState
) const
{
    if (!open_ || !window.IsBound() || window.Name() != spec_.windowName) return {};
    auto widgets = window.ResolveLayout(context);
    if (!spec_.directSubmitWidget.empty())
    {
        const auto count = std::count_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
            return widget.definition && widget.definition->name == spec_.directSubmitWidget
                && widget.definition->type == presentation::gui::WidgetType::Button;
        });
        for (auto& widget : widgets)
        {
            widget.visible = widget.visible && visible_;
            if (!widget.definition || widget.definition->name != spec_.directSubmitWidget) continue;
            widget.enabled = widget.enabled && count == 1 && data_.ResolveBool(spec_.dataPrefix + ".interactive");
            widget.listName = spec_.choiceListName;
            widget.listIndex = 0;
            widget.listItemId = itemIds_.front();
        }
        return widgets;
    }
    presentation::gui::GuiListBinding binding;
    const auto* model = data_.FindList(spec_.choiceListSource);
    if (!model || !window.ResolveListBinding(spec_.choiceListName, binding, context)) return widgets;
    const auto templateWidget = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
        return widget.definition && widget.definition->name == binding.templateName;
    });
    if (templateWidget == widgets.end()) return widgets;
    const auto prototype = *templateWidget;
    std::size_t nextOrder = 0;
    for (const auto& widget : widgets) nextOrder = std::max(nextOrder, widget.order + 1);
    std::set<const presentation::gui::WidgetDefinition*> templates;
    std::function<void(const presentation::gui::WidgetDefinition&)> collect = [&](const auto& definition) {
        templates.insert(&definition);
        for (const auto& child : definition.children) collect(child);
    };
    collect(*prototype.definition);
    widgets.erase(std::remove_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
        return templates.count(widget.definition) != 0;
    }), widgets.end());
    const auto layout = window.BuildListRuntimeLayout(spec_.choiceListName, *model, listState, inputState, context);
    for (const auto& item : layout.items)
    {
        auto widget = prototype;
        widget.definition = item.definition;
        widget.rect = item.rect;
        widget.rect.y -= layout.scrollOffset;
        widget.visible = item.visible && widget.rect.y < layout.viewport.y + layout.viewport.height
            && widget.rect.y + widget.rect.height > layout.viewport.y;
        widget.enabled = item.enabled;
        widget.zOrder = item.zOrder;
        widget.order = nextOrder++;
        widget.listName = spec_.choiceListName;
        widget.listIndex = static_cast<int>(item.itemIndex);
        widget.listItemId = item.itemId;
        widget.spriteName = item.normalSpriteName;
        widget.clipRect = layout.viewport;
        widget.hasClipRect = true;
        widgets.push_back(std::move(widget));
    }
    std::stable_sort(widgets.begin(), widgets.end(), [](const auto& first, const auto& second) {
        return first.zOrder < second.zOrder
            || (first.zOrder == second.zOrder && first.order < second.order);
    });
    return widgets;
}

std::vector<presentation::gui::GuiTextCommand> NativeInteractionPanel::BuildTextCommands(
    const presentation::gui::GuiWindowRuntime& window,
    const presentation::gui::GuiLayoutContext& context,
    const presentation::gui::GuiListRuntimeState& listState
) const
{
    if (!open_ || !window.IsBound() || window.Name() != spec_.windowName) return {};
    auto commands = window.BuildTextCommands(context);
    if (!spec_.directSubmitWidget.empty()) return visible_ ? commands : std::vector<presentation::gui::GuiTextCommand>{};
    presentation::gui::GuiListBinding binding;
    const auto* model = data_.FindList(spec_.choiceListSource);
    if (!model || !window.ResolveListBinding(spec_.choiceListName, binding, context)) return commands;
    const auto widgets = window.ResolveLayout(context);
    const auto prototype = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
        return widget.definition && widget.definition->name == binding.templateName;
    });
    if (prototype == widgets.end()) return commands;
    std::set<const presentation::gui::WidgetDefinition*> templates;
    std::function<void(const presentation::gui::WidgetDefinition&)> collect = [&](const auto& definition) {
        templates.insert(&definition);
        for (const auto& child : definition.children) collect(child);
    };
    collect(*prototype->definition);
    commands.erase(std::remove_if(commands.begin(), commands.end(), [&](const auto& command) {
        return templates.count(command.definition) != 0;
    }), commands.end());
    const auto layout = window.BuildListRuntimeLayout(spec_.choiceListName, *model, listState, {}, context);
    for (auto command : window.BuildListTextCommands(spec_.choiceListName, context))
    {
        command.rect.y -= layout.scrollOffset;
        const auto row = std::find_if(layout.items.begin(), layout.items.end(), [&](const auto& item) {
            return item.itemId == command.listItemId && static_cast<int>(item.itemIndex) == command.listIndex;
        });
        if (row == layout.items.end() || !row->visible
            || command.rect.y >= layout.viewport.y + layout.viewport.height
            || command.rect.y + command.rect.height <= layout.viewport.y) continue;
        command.clipRect = layout.viewport;
        command.hasClipRect = true;
        commands.push_back(std::move(command));
    }
    std::stable_sort(commands.begin(), commands.end(), [](const auto& first, const auto& second) {
        return first.zOrder < second.zOrder;
    });
    return commands;
}

void NativeInteractionPanel::Close()
{
    open_ = false;
    message_ = "panel is closed";
    if (!spec_.dataPrefix.empty()) data_.Set(spec_.dataPrefix + ".open", false);
    PublishChoices(false);
}

const parser::NativeInteraction* NativeInteractionPanel::Interaction() const noexcept
{
    return document_ ? &document_->interactions[interactionIndex_] : nullptr;
}

const presentation::gui::GuiDataRegistry& NativeInteractionPanel::Data() const noexcept
{
    return data_;
}

void NativeInteractionPanel::Project(presentation::gui::GuiDataRegistry& destination, bool remove) const
{
    const auto* interaction = Interaction();
    if (!interaction) return;
    const auto scalar = [&](const std::string& suffix) {
        const auto key = spec_.dataPrefix + "." + suffix;
        const auto* value = data_.Find(key);
        if (value && !remove) destination.Set(key, *value);
        else destination.Remove(key);
    };
    for (const auto* suffix : {"open", "identity", "title", "description", "ready", "eligible", "visible", "interactive", "reason"})
        scalar(suffix);
    ProjectData(interaction->fields, interaction->layout.caseInsensitive, [&](const auto& name, const auto&) {
        scalar("fields." + name);
    });
    const auto* choices = data_.FindList(spec_.choiceListSource);
    if (choices && !remove)
    {
        const auto* previous = destination.FindList(spec_.choiceListSource);
        if (!previous || *previous != *choices)
        {
            auto next = *choices;
            next.revision = previous ? previous->revision + 1 : 1;
            destination.SetList(spec_.choiceListSource, std::move(next));
        }
    }
    else destination.RemoveList(spec_.choiceListSource);
}

const std::string& NativeInteractionPanel::Message() const noexcept
{
    return message_;
}

bool NativeInteractionBinding::Bind(const presentation_contract::PresentationAsset& asset,
    const std::vector<std::shared_ptr<const parser::NativeSourceDocument>>& documents,
    std::string& message)
{
    message.clear();
    if (asset.kind != "gui_interaction_binding")
    { message = "interaction binding requires an explicit declaration"; return false; }
    NativeInteractionBinding candidate;
    const auto property = [&](const char* key) {
        const auto found = asset.properties.find(key);
        return found == asset.properties.end() ? std::string{} : found->second;
    };
    const std::set<std::string> allowed{
        "content_type", "namespace", "list", "subject_role", "data_prefix", "window",
        "choice_list", "choice_source", "choice_action", "visibility_predicate",
        "direct_submit_widget", "submit_without_choice", "title_field", "description_field",
        "title_suffix", "description_suffix", "inspect_disabled"};
    for (const auto& entry : asset.properties)
    {
        if (entry.first.rfind("role.", 0) == 0 && entry.first.size() > 5 && !entry.second.empty())
            candidate.roles_.emplace(entry.first.substr(5), entry.second);
        else if (!allowed.count(entry.first))
        { message = "unknown interaction binding property: " + entry.first; return false; }
    }
    candidate.listName_ = property("list");
    candidate.subject_ = property("subject_role");
    const auto titleField = property("title_field"), descriptionField = property("description_field");
    const auto titleSuffix = property("title_suffix"), descriptionSuffix = property("description_suffix");
    candidate.spec_.dataPrefix = property("data_prefix");
    candidate.spec_.windowName = property("window");
    candidate.spec_.choiceListName = property("choice_list");
    candidate.spec_.choiceListSource = property("choice_source");
    candidate.spec_.choiceAction = property("choice_action");
    candidate.spec_.visibilityPredicate = property("visibility_predicate");
    candidate.spec_.directSubmitWidget = property("direct_submit_widget");
    const auto direct = property("submit_without_choice");
    if (!direct.empty() && direct != "yes" && direct != "no")
    { message = "submit_without_choice must be yes or no"; return false; }
    candidate.spec_.submitWithoutChoice = direct == "yes";
    const auto inspect = property("inspect_disabled");
    if (!inspect.empty() && inspect != "yes" && inspect != "no")
    { message = "inspect_disabled must be yes or no"; return false; }
    candidate.inspectDisabled_ = inspect == "yes";
    const auto contentType = property("content_type"), identityNamespace = property("namespace");
    if (contentType.empty() || identityNamespace.empty() || candidate.listName_.empty()
        || candidate.subject_.empty() || candidate.spec_.dataPrefix.empty() || candidate.spec_.windowName.empty()
        || candidate.spec_.choiceListName.empty() || candidate.spec_.choiceListSource.empty()
        || candidate.spec_.choiceAction.empty())
    { message = "interaction binding is missing required selectors"; return false; }
    std::set<std::uint64_t> identities;
    for (const auto& document : documents)
    {
        if (!document || document->contentType != contentType || !document->structured) continue;
        for (std::size_t index = 0; index < document->interactions.size(); ++index)
        {
            const auto& interaction = document->interactions[index];
            if (interaction.layout.identityNamespace != identityNamespace) continue;
            const auto id = kernel::StableContextProgramId(identityNamespace + "::" + interaction.identity).value;
            if (!interaction.unavailableReason.empty() && (interaction.identity.empty() || identities.count(id))) continue;
            if (interaction.identity.empty() || !id || !identities.insert(id).second)
            { message = "duplicate or invalid interaction identity: " + interaction.identity; return false; }
            Row row{document, index, id, {}, {}};
            if (titleField.empty()) row.titleKey = interaction.identity + titleSuffix;
            if (descriptionField.empty()) row.descriptionKey = interaction.identity + descriptionSuffix;
            if (!titleField.empty() || !descriptionField.empty())
                ProjectData(interaction.fields, interaction.layout.caseInsensitive, [&](const std::string& name, const std::string& value) {
                    if (name == titleField) row.titleKey = value;
                    if (name == descriptionField) row.descriptionKey = value;
                });
            candidate.rows_.push_back(std::move(row));
        }
    }
    std::sort(candidate.rows_.begin(), candidate.rows_.end(), [](const Row& first, const Row& second) {
        return first.document->interactions[first.index].identity < second.document->interactions[second.index].identity;
    });
    for (std::size_t index = 0; index < candidate.rows_.size(); ++index)
        candidate.rowIndex_.emplace(candidate.rows_[index].id, index);
    *this = std::move(candidate);
    return true;
}

NativeInteractionPanelSpec NativeInteractionBinding::SpecFor(const Row& row, const Localize& localize) const
{
    auto spec = spec_;
    spec.title = localize && !row.titleKey.empty() ? localize(row.titleKey) : row.titleKey;
    spec.description = localize && !row.descriptionKey.empty() ? localize(row.descriptionKey) : row.descriptionKey;
    return spec;
}

bool NativeInteractionBinding::Open(std::uint64_t rowId, const Subjects& subjects, NativeInteractionPanel& panel,
    std::string& message, std::uint64_t pendingSequence, const Localize& localize) const
{
    const auto found = rowIndex_.find(rowId);
    if (found == rowIndex_.end()) { message = "interaction row or declared subject is unavailable"; return false; }
    const auto& row = rows_[found->second];
    auto spec = SpecFor(row, localize);
    spec.contextCallSequence = pendingSequence;
    return OpenRow(row, subjects, panel, std::move(spec), message);
}

bool NativeInteractionBinding::OpenRow(const Row& row, const Subjects& subjects, NativeInteractionPanel& panel,
    NativeInteractionPanelSpec spec, std::string& message) const
{
    const auto subject = subjects.find(subject_);
    if (subject == subjects.end())
    { message = "interaction row or declared subject is unavailable"; return false; }
    runtime::SemanticEffectArguments arguments;
    arguments.subject = subject->second;
    const auto& interaction = row.document->interactions[row.index];
    if (!interaction.unavailableReason.empty())
    { message = interaction.unavailableReason; return false; }
    for (const auto& role : interaction.layout.contextRoles)
    {
        const auto binding = roles_.find(role.name);
        const auto value = binding == roles_.end() ? subjects.end() : subjects.find(binding->second);
        if (value == subjects.end()) arguments.roles.push_back(std::nullopt);
        else
        {
            const auto& selected = value->second;
            using Kind = kernel::AlgorithmSemanticScopeSubjectKind;
            const auto kind = selected.kind == Kind::Entity ? kernel::MechanismReferenceKind::Entity
                : selected.kind == Kind::Relation ? kernel::MechanismReferenceKind::Relation
                : selected.kind == Kind::StaticDefinition ? kernel::MechanismReferenceKind::StaticDefinition
                : selected.kind == Kind::MechanismInstance ? kernel::MechanismReferenceKind::MechanismInstance
                : kernel::MechanismReferenceKind::Custom;
            arguments.roles.push_back(std::vector<kernel::MechanismReference>{{kind, selected.type, selected.id}});
        }
    }
    return panel.Open(row.document, row.index, std::move(spec), std::move(arguments), message);
}

std::uint64_t NativeInteractionBinding::FindIdentity(std::string_view identity) const
{
    const auto row = std::lower_bound(rows_.begin(), rows_.end(), identity, [](const Row& entry, std::string_view key) {
        return entry.document->interactions[entry.index].identity < key;
    });
    return row != rows_.end() && row->document->interactions[row->index].identity == identity ? row->id : 0;
}

bool NativeInteractionBinding::Contains(std::uint64_t id) const
{
    return rowIndex_.count(id) != 0;
}

NativeInteractionBinding::Subjects NativeInteractionBinding::SelectSubjects(const Subjects& available,
    const std::string& subjectAlias) const
{
    Subjects selected;
    const auto copy = [&](const std::string& source, const std::string& target) {
        const auto found = available.find(source);
        if (found != available.end()) selected.emplace(target, found->second);
    };
    copy(subjectAlias.empty() ? subject_ : subjectAlias, subject_);
    for (const auto& role : roles_)
        if (role.second != subject_) copy(role.second, role.second);
    return selected;
}

bool NativeInteractionBinding::OpenPending(const runtime::PendingContextCall& call, NativeInteractionPanel& panel,
    const Localize& localize, std::string& message) const
{
    const auto found = rowIndex_.find(call.program.value);
    if (found == rowIndex_.end() || !call.sequence)
    { message = "pending call does not belong to this interaction binding"; return false; }
    const auto& row = rows_[found->second];
    auto spec = SpecFor(row, localize);
    spec.contextCallSequence = call.sequence;
    return panel.Open(row.document, row.index, std::move(spec), call.arguments, message);
}

bool NativeInteractionBinding::Publish(const runtime::KernelRuntime& runtime, const Subjects& subjects,
    presentation::gui::GuiDataRegistry& data, const kernel::AlgorithmExecutionPolicy& policy,
    const Localize& localize, std::string& message) const
{
    presentation::gui::GuiListModel model;
    for (const auto& row : rows_)
    {
        if (model.items.size() >= policy.instructionBudget)
        { data.RemoveList(listName_); message = "interaction publication exceeded its row budget"; return false; }
        NativeInteractionPanel panel;
        std::string issue;
        const auto& interaction = row.document->interactions[row.index];
        auto spec = SpecFor(row, localize);
        presentation::gui::GuiListItem item;
        item.id = row.id;
        item.text = spec.title;
        item.fields["identity"] = interaction.identity;
        item.fields["title"] = item.text;
        item.fields["description"] = spec.description;
        const bool opened = OpenRow(row, subjects, panel, std::move(spec), issue);
        const bool enabled = opened && panel.Refresh(runtime, policy);
        const bool visible = opened && panel.Data().ResolveBool(spec_.dataPrefix + ".visible");
        item.fields["visible"] = visible;
        item.fields["enabled"] = enabled || (inspectDisabled_ && visible);
        if (inspectDisabled_) item.fields["eligible"] = enabled;
        item.fields["reason"] = opened ? panel.Message() : issue;
        item.fields["source"] = std::string(row.document->source->VirtualPath()) + ":"
            + std::to_string(interaction.entry ? interaction.entry->span.begin.line : 0);
        model.items.push_back(std::move(item));
    }
    const auto* previous = data.FindList(listName_);
    model.revision = previous ? previous->revision + (model.items != previous->items ? 1 : 0) : 1;
    data.SetList(listName_, std::move(model));
    message.clear();
    return true;
}

}
