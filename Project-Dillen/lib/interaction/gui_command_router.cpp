#include "gui_command_router.hpp"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <set>

#include "gui_binding_value.hpp"

namespace dillen::adapter {
namespace {

using Node = presentation_contract::PresentationAssetNode;
constexpr std::size_t kMaximumSequenceSteps = 256;

std::string Property(const Node& node, const std::string& key)
{
    for (const auto& child : node.children) if (child.key == key) return child.value;
    return {};
}

bool Shape(const Node& node, std::initializer_list<std::string_view> scalar,
    std::initializer_list<std::string_view> repeated, std::string& message,
    std::initializer_list<std::string_view> allowEmpty = {})
{
    std::set<std::string> names;
    if (!node.block) { message = "binding must be a block"; return false; }
    for (const auto& child : node.children)
    {
        const bool repeat = std::find(repeated.begin(), repeated.end(), child.key) != repeated.end();
        if (repeat && child.block) continue;
        if (child.block || std::find(scalar.begin(), scalar.end(), child.key) == scalar.end()
            || !names.insert(child.key).second
            || (child.value.empty() && std::find(allowEmpty.begin(), allowEmpty.end(), child.key) == allowEmpty.end()))
        { message = "unknown, duplicate or invalid binding property: " + child.key; return false; }
    }
    return true;
}

kernel::MechanismReference Reference(const runtime::SemanticScopeSubject& subject)
{
    using Kind = kernel::AlgorithmSemanticScopeSubjectKind;
    const auto kind = subject.kind == Kind::Entity ? kernel::MechanismReferenceKind::Entity
        : subject.kind == Kind::Relation ? kernel::MechanismReferenceKind::Relation
        : subject.kind == Kind::StaticDefinition ? kernel::MechanismReferenceKind::StaticDefinition
        : subject.kind == Kind::MechanismInstance ? kernel::MechanismReferenceKind::MechanismInstance
        : kernel::MechanismReferenceKind::Custom;
    return {kind, subject.type, subject.id};
}

}

bool GuiCommandRouter::Bind(const std::vector<presentation_contract::PresentationAsset>& assets,
    const kernel::FrozenRuntimeCatalog& catalog, std::string& message)
{
    std::map<std::tuple<std::string, std::string, std::string>, Binding> candidate;
    std::map<std::string, const presentation_contract::PresentationAsset*> previews;
    std::map<std::string, GuiQueryPublisher> prepared;
    for (const auto& asset : assets)
        if (asset.kind == "gui_preview_queries") previews.emplace(asset.canonicalName, &asset);
    for (const auto& asset : assets)
    {
        if (asset.kind != "gui_action_binding") continue;
        for (const auto& node : asset.content)
        {
            if (node.key != "action" || !Shape(node,
                {"name", "phase", "subject", "subject_query", "subject_field", "subject_row", "program", "entry", "predicate", "host", "local", "list", "preview_asset", "condition", "source_widget", "source_widget_source", "event_source", "requires_current", "context_subject"},
                {"role", "input", "parameter", "sequence", "dispatch"}, message)) return false;
            const auto name = Property(node, "name");
            Binding binding;
            binding.phase = Property(node, "phase");
            binding.subject = Property(node, "subject");
            binding.subjectQuery = Property(node, "subject_query");
            binding.subjectField = Property(node, "subject_field");
            binding.subjectRow = Property(node, "subject_row") == "item";
            const auto predicate = Property(node, "predicate");
            binding.list = Property(node, "list");
            binding.condition = Property(node, "condition");
            binding.sourceWidget = Property(node, "source_widget");
            binding.sourceWidgetSource = Property(node, "source_widget_source");
            binding.eventSource = Property(node, "event_source");
            const auto requiresCurrent = Property(node, "requires_current");
            binding.requiresCurrent = requiresCurrent == "yes";
            binding.contextSubject = Property(node, "context_subject");
            if ((!requiresCurrent.empty() && requiresCurrent != "yes" && requiresCurrent != "no")
                || (!binding.contextSubject.empty() && (!binding.requiresCurrent
                    || binding.contextSubject.find_first_of(" \t\r\n") != std::string::npos)))
            { message = "context_subject requires requires_current=yes and a nonempty alias: " + name; return false; }
            if ((!binding.condition.empty() && binding.condition.find_first_not_of(" \t\r\n") == std::string::npos)
                || (!binding.sourceWidget.empty() && binding.sourceWidget.find_first_not_of(" \t\r\n") == std::string::npos)
                || (!binding.sourceWidgetSource.empty() && (binding.list.empty() || !binding.sourceWidget.empty()
                    || binding.sourceWidgetSource.find_first_not_of(" \t\r\n") == std::string::npos))
                || (!binding.eventSource.empty() && binding.eventSource != "widget" && binding.eventSource != "list")
                || (binding.eventSource == "widget" && !binding.list.empty())
                || (binding.eventSource == "list" && binding.list.empty()))
            { message = "invalid action condition or event source: " + name; return false; }
            for (const auto& child : node.children)
            {
                if (child.key != "sequence" && child.key != "dispatch") continue;
                if (!binding.steps.empty() || child.children.empty() || child.children.size() > kMaximumSequenceSteps)
                { message = "action requires one nonempty sequence of at most 256 steps: " + name; return false; }
                binding.dispatch = child.key == "dispatch";
                for (const auto& step : child.children)
                {
                    if (binding.dispatch && step.key == "case")
                    {
                        if (!Shape(step, {"when", "step", "list", "row_source"}, {}, message)) return false;
                        Binding::Step route{Property(step,"step"),Property(step,"when"),Property(step,"list"),Property(step,"row_source")};
                        if (route.action.empty() || route.condition.find_first_not_of(" \t\r\n") == std::string::npos
                            || route.list.empty() != route.rowSource.empty() || route.list.find_first_of("{}") != std::string::npos)
                        { message = "action case requires when, step and an optional stable list/row_source pair: " + name; return false; }
                        binding.steps.push_back(std::move(route));
                        continue;
                    }
                    if ((binding.dispatch ? step.key != "otherwise" || &step != &child.children.back() : step.key != "step")
                        || step.block || step.value.find_first_not_of(" \t\r\n") == std::string::npos)
                    { message = "invalid action sequence step: " + name; return false; }
                    binding.steps.push_back({step.value, {}, {}, {}});
                }
            }
            const auto program = Property(node, "program"), host = Property(node, "host"), local = Property(node, "local");
            if (name.empty() || (binding.phase != "click" && binding.phase != "drag_end"
                && binding.phase != "drag" && binding.phase != "drag_start" && binding.phase != "press"
                && binding.phase != "release" && binding.phase != "hover_enter" && binding.phase != "hover_leave")
                || static_cast<int>(!program.empty()) + !host.empty() + !local.empty() + !binding.steps.empty() != 1)
            { message = "action requires a name, phase and exactly one program/host/local/sequence/dispatch target"; return false; }
            binding.local = !local.empty();
            binding.operation = binding.local ? local : host;
            const auto* compiled = program.empty() ? nullptr : catalog.FindContextProgram(kernel::StableContextProgramId(program));
            const auto previewAsset = Property(node, "preview_asset");
            if (!previewAsset.empty())
            {
                const auto assetFound = previews.find(previewAsset);
                if (!compiled || assetFound == previews.end())
                { message = "preview requires a frozen program and Query asset: " + name; return false; }
                auto [publisher, inserted] = prepared.try_emplace(previewAsset);
                if (inserted)
                {
                    auto projectionAsset = *assetFound->second;
                    projectionAsset.kind = "gui_query_binding";
                    if (!publisher->second.Bind({projectionAsset}, catalog, message)) return false;
                }
                binding.previewQueries = publisher->second;
            }
            if (!program.empty())
            {
                if (!compiled || binding.subject.empty() == binding.subjectQuery.empty()
                    || (!Property(node, "subject_row").empty() && !binding.subjectRow)
                    || (binding.subjectQuery.empty() && (!binding.subjectField.empty() || binding.subjectRow))
                    || (binding.subjectRow && binding.list.empty()))
                { message = "action requires a frozen program and explicit subject: " + name; return false; }
                binding.program = compiled->id;
                const auto entry = Property(node, "entry");
                if (!entry.empty()) binding.entry = kernel::StableContextEntryId(compiled->id, entry);
                if (std::none_of(compiled->entries.begin(), compiled->entries.end(), [&](const auto& item) {
                    return binding.entry ? item.id == *binding.entry : !item.id; }))
                { message = "action entry is not registered: " + name; return false; }
                if (!predicate.empty()) binding.predicate = kernel::StableContextPredicateId(compiled->id, predicate);
                if (binding.predicate && !compiled->predicates.count(*binding.predicate))
                { message = "action predicate is not registered: " + name; return false; }
            }
            for (const auto& child : node.children)
            {
                if (child.key == "role")
                {
                    if (!Shape(child, {"name", "source", "query", "field", "row", "list"}, {}, message)) return false;
                    const auto key = Property(child, "name");
                    Binding::Role role{Property(child, "source"), Property(child, "query"), Property(child, "field"), Property(child, "row") == "item", Property(child, "list")};
                    if (key.empty() || role.source.empty() == role.query.empty()
                        || (!Property(child, "row").empty() && !role.row)
                        || (role.query.empty() && (!role.field.empty() || role.row || !role.list.empty()))
                        || (role.row && !role.list.empty())
                        || (role.row && binding.list.empty()) || !binding.roles.emplace(key, std::move(role)).second)
                    { message = "invalid or duplicate role binding"; return false; }
                }
                else if (child.key == "input")
                {
                    if (!Shape(child, {"name", "data", "query", "field", "row", "list"}, {}, message)) return false;
                    Input input{Property(child, "name"), Property(child, "data"), Property(child, "query"),
                        Property(child, "field"), Property(child, "list"), Property(child, "row") == "item"};
                    if (input.name.empty() || static_cast<int>(!input.data.empty()) + !input.query.empty() + !input.list.empty() != 1
                        || (!Property(child, "row").empty() && !input.row)
                        || (input.query.empty() && !input.field.empty())
                        || (input.row && (input.query.empty() || binding.list.empty()))
                        || std::any_of(binding.inputs.begin(), binding.inputs.end(), [&](const auto& previous){return previous.name == input.name;}))
                    { message = "invalid or duplicate input binding"; return false; }
                    binding.inputs.push_back(std::move(input));
                }
                else if (child.key == "parameter")
                {
                    if (!Shape(child, {"name", "value"}, {}, message, {"value"})) return false;
                    const auto key = Property(child, "name");
                    const auto value = std::find_if(child.children.begin(), child.children.end(),
                        [](const auto& property) { return property.key == "value"; });
                    if (key.empty() || value == child.children.end() || !binding.parameters.emplace(key, value->value).second)
                    { message = "invalid or duplicate local/host parameter"; return false; }
                }
            }
            if (compiled)
            {
                if (binding.roles.size() != compiled->subject.roles.size() || binding.inputs.size() != compiled->subject.inputs.size())
                { message = "action bindings do not match the program contract: " + name; return false; }
                for (const auto& role : compiled->subject.roles)
                    if (!binding.roles.count(role.schema.name)) { message = "missing declared role: " + role.schema.name; return false; }
                for (const auto& input : compiled->subject.inputs)
                    if (std::none_of(binding.inputs.begin(), binding.inputs.end(), [&](const auto& value){return value.name == input.name;}))
                    { message = "missing declared input: " + input.name; return false; }
            }
            else if (!binding.inputs.empty() || !binding.roles.empty() || !binding.subject.empty()
                || !binding.subjectQuery.empty() || !binding.subjectField.empty() || !Property(node, "subject_row").empty()
                || !predicate.empty() || !Property(node, "entry").empty())
            { message = "non-program action cannot declare world bindings"; return false; }
            if (!binding.steps.empty() && !binding.parameters.empty())
            { message = "action sequence parameters belong to its child actions: " + name; return false; }
            const auto key = std::make_tuple(name, binding.phase, binding.list);
            if (!candidate.emplace(key, std::move(binding)).second)
            { message = "duplicate action binding: " + name; return false; }
        }
    }
    using BindingKey = std::tuple<std::string, std::string, std::string>;
    std::map<BindingKey, unsigned> states;
    std::map<BindingKey, std::size_t> stepCounts;
    std::function<bool(const BindingKey&, std::size_t)> validate = [&](const BindingKey& key, std::size_t depth) {
        if (depth > kMaximumSequenceSteps)
        { message = "action sequence exceeds 256 steps: " + std::get<0>(key); return false; }
        if (states[key] == 1)
        { message = "cyclic action sequence: " + std::get<0>(key); return false; }
        if (states[key] == 2) return true;
        states[key] = 1;
        const auto& binding = candidate.at(key);
        std::size_t total = 0;
        for (const auto& route : binding.steps)
        {
            const auto& step = route.action;
            const auto& childList = route.list.empty() ? binding.list : route.list;
            std::vector<BindingKey> children;
            const auto fallback = candidate.find({step, binding.phase, std::string{}});
            const auto exact = candidate.find({step, binding.phase, childList});
            if (!childList.empty())
            {
                const auto found = exact == candidate.end() ? fallback : exact;
                if (found != candidate.end()) children.push_back(found->first);
            }
            else if (fallback != candidate.end())
            {
                children.push_back(fallback->first);
                if (binding.eventSource != "widget")
                    for (auto found = std::next(fallback); found != candidate.end()
                        && std::get<0>(found->first) == step && std::get<1>(found->first) == binding.phase; ++found)
                        children.push_back(found->first);
            }
            if (children.empty())
            { message = "action sequence has no matching child: " + step; return false; }
            std::size_t maximum = 0;
            for (const auto& child : children)
            {
                if (!validate(child, depth + 1)) return false;
                maximum = std::max(maximum, stepCounts[child]);
            }
            if (maximum >= kMaximumSequenceSteps || (!binding.dispatch && total > kMaximumSequenceSteps - maximum - 1))
            { message = "action sequence exceeds 256 steps: " + std::get<0>(key); return false; }
            total = binding.dispatch ? std::max(total, maximum + 1) : total + maximum + 1;
        }
        states[key] = 2;
        stepCounts[key] = total;
        return true;
    };
    for (const auto& binding : candidate)
        if (!validate(binding.first, 0)) return false;
    bindings_ = std::move(candidate);
    fingerprint_ = catalog.Fingerprint();
    message.clear();
    return true;
}

GuiCommandResult GuiCommandRouter::Dispatch(const presentation::gui::GuiActionContext& action,
    const Subjects& subjects, presentation::gui::GuiDeclarativeDataStore& local,
    const GuiQueryPublisher& queries, runtime::KernelRuntime* runtime,
    const kernel::AlgorithmExecutionPolicy& policy, const HostOperation& host, const CurrentRuntime& current,
    const ConditionEvaluator& evaluate) const
{
    GuiCommandResult output;
    if (current) runtime = current();
    auto found = bindings_.find({action.action, action.phase, action.listName});
    if (found == bindings_.end()) found = bindings_.find({action.action, action.phase, std::string{}});
    if (found == bindings_.end() || action.phase != found->second.phase) return output;
    output.handled = true;
    const auto& binding = found->second;
    const auto data = local.Registry();
    if (binding.requiresCurrent)
    {
        if (!runtime || runtime->Catalog().Fingerprint() != fingerprint_)
        { output.message = "action requires the runtime matching its frozen binding"; return output; }
        if (!queries.IsCurrent(runtime->Query(), runtime->Catalog()))
        { output.message = "action requires a current Query publication; refresh before dispatch"; return output; }
        if (!binding.contextSubject.empty())
        {
            if (!queries.HasSubjectBinding(binding.contextSubject))
            { output.message = "action context subject is not declared: " + binding.contextSubject; return output; }
            const auto published = queries.Subjects().find(binding.contextSubject);
            if (published == queries.Subjects().end())
            { output.message = "action context subject is unavailable: " + binding.contextSubject; return output; }
            const auto external = subjects.find(binding.contextSubject);
            if (external != subjects.end()
                && (external->second.kind != published->second.kind
                    || external->second.type != published->second.type
                    || external->second.id != published->second.id
                    || (published->second.kind == kernel::AlgorithmSemanticScopeSubjectKind::Value
                        && external->second.value != published->second.value)))
            { output.message = "action context subject differs from the published alias: " + binding.contextSubject; return output; }
        }
    }
    if (!binding.list.empty() && (!action.hasListItemId || !action.listItemId || action.listName != binding.list))
    { output.message = "action has no matching list identity"; return output; }
    if ((!binding.sourceWidget.empty() && action.widgetName != binding.sourceWidget)
        || (binding.eventSource == "widget" && (!action.listName.empty() || action.hasListItemId))
        || (binding.eventSource == "list" && (action.listName.empty() || !action.hasListItemId)))
    { output.message = "action event source does not match its declaration"; return output; }
    const presentation::gui::GuiListItem* eventRow = nullptr;
    if (action.HasListData() || !binding.sourceWidgetSource.empty()
        || (!binding.list.empty() && (binding.local || (data && data->FindList(binding.list)))))
    {
        eventRow = data ? action.FindListItem(*data) : nullptr;
        if (!eventRow) { output.message = "action list source is stale or stable row is missing or ambiguous"; return output; }
    }
    if (!binding.sourceWidgetSource.empty())
    {
        const auto* field = eventRow->Find(binding.sourceWidgetSource);
        const auto* widget = field ? std::get_if<std::string>(field) : nullptr;
        if (!widget || widget->empty() || *widget != action.widgetName)
        { output.message = "action source widget row field is missing, invalid or does not match"; return output; }
    }
    if (!binding.condition.empty() && (!data || !(evaluate ? evaluate(binding.condition, *data) : data->EvaluateCondition(binding.condition))))
    { output.message = "action condition did not match: " + binding.condition; return output; }
    if (!binding.steps.empty())
    {
        presentation::gui::GuiDataRegistry row;
        if (data) row.SetConditions(data->Conditions());
        if (binding.dispatch && eventRow)
            for (const auto& field : eventRow->fields) row.Set("item." + field.first,field.second);
        for (const auto& route : binding.steps)
        {
            if (!route.condition.empty() && !row.EvaluateCondition(route.condition, [&](std::string_view leaf) -> std::optional<bool> {
                if (leaf.substr(0,5) == "item.") return eventRow ? std::nullopt : std::optional<bool>{false};
                if (!data) return false;
                return evaluate ? evaluate(leaf,*data) : data->EvaluateCondition(leaf);
            })) continue;
            auto child = action;
            child.action = route.action;
            if (!route.list.empty())
            {
                const auto* raw = data ? data->Find(route.rowSource) : nullptr;
                const auto* number = raw ? std::get_if<std::int64_t>(raw) : nullptr;
                const auto* text = raw ? std::get_if<std::string>(raw) : nullptr;
                std::uint64_t id = 0;
                if (number && *number > 0) id = static_cast<std::uint64_t>(*number);
                else if (text)
                {
                    const auto end = text->data() + text->size();
                    const auto parsed = std::from_chars(text->data(),end,id);
                    if (parsed.ec != std::errc{} || parsed.ptr != end) id = 0;
                }
                if (!id || !data->FindStableListItem(route.list,id))
                { output.message = "action target row is missing, stale or ambiguous: " + route.list; return output; }
                child.listName = child.listDataBinding = child.listDataSource = route.list;
                child.listItemId = id;
                child.hasListItemId = true;
                child.listIndex = -1;
            }
            auto result = Dispatch(child, subjects, local, queries, current ? nullptr : runtime, policy, host, current, evaluate);
            if (binding.dispatch) return result;
            if (result.transaction) output.transaction = std::move(result.transaction);
            if (result.preview) output.preview = std::move(result.preview);
            if (!result.handled || !result.succeeded)
            {
                output.message = "action sequence stopped at " + route.action + ": "
                    + (result.message.empty() ? "child action could not execute" : result.message);
                return output;
            }
        }
        if (binding.dispatch) { output.message = "no matching action case: " + action.action; return output; }
        output.succeeded = true;
        return output;
    }
    if (!binding.program)
    {
        auto configured = action;
        for (const auto& parameter : binding.parameters) configured.parameters[parameter.first] = parameter.second;
        configured.fallbackOperation = binding.operation;
        output.succeeded = binding.local ? local.ApplyAction(configured)
            : host && host(binding.operation, configured, output.message);
        if (!output.succeeded && output.message.empty()) output.message = "declared operation could not execute";
        return output;
    }
    if (!runtime || runtime->Catalog().Fingerprint() != fingerprint_)
    { output.message = "action runtime does not match the frozen binding"; return output; }
    runtime::SemanticEffectArguments arguments;
    const auto* compiled = runtime->Catalog().FindContextProgram(binding.program);
    if (!compiled) { output.message = "action program is no longer available"; return output; }
    const auto subjectValue = [&](const std::string& name) -> const runtime::SemanticScopeSubject* {
        if (queries.HasSubjectBinding(name))
        {
            if (!queries.IsCurrent(runtime->Query(), runtime->Catalog()))
            { output.message = "action subject publication is stale; refresh before submitting: " + name; return nullptr; }
            const auto foundSubject = queries.Subjects().find(name);
            if (foundSubject == queries.Subjects().end())
            { output.message = "declared action subject is unavailable: " + name; return nullptr; }
            return &foundSubject->second;
        }
        const auto foundSubject = subjects.find(name);
        return foundSubject == subjects.end() ? nullptr : &foundSubject->second;
    };
    const auto queryValue = [&](const std::string& query, const std::string& field, bool row) -> const kernel::MechanismValue* {
        if (!queries.IsCurrent(runtime->Query(), runtime->Catalog()))
        { output.message = "action Query publication is stale; refresh before submitting"; return nullptr; }
        const auto* value = queries.FindValue(query,
            row ? std::optional<std::uint64_t>(action.listItemId) : std::nullopt, field);
        if (!value) output.message = "action Query value or stable row is unavailable";
        return value;
    };
    if (!binding.subjectQuery.empty())
    {
        const auto* value = queryValue(binding.subjectQuery, binding.subjectField, binding.subjectRow);
        if (!value) return output;
        if (compiled->subject.kind == kernel::AlgorithmSemanticScopeSubjectKind::Value)
            arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Value, 0, 0, *value};
        else
        {
            const auto* reference = std::get_if<kernel::MechanismReference>(&value->data);
            if (!reference || reference->kind != compiled->subject.referenceKind)
            { output.message = "action subject Query must return the declared reference kind"; return output; }
            arguments.subject = runtime::SemanticScopeSubject{compiled->subject.kind, reference->type, reference->value, {}};
        }
    }
    else
    {
        const auto* subject = subjectValue(binding.subject);
        if (!subject)
        {
            if (output.message.empty()) output.message = "action subject is missing: " + binding.subject;
            return output;
        }
        arguments.subject = *subject;
    }
    runtime::AlgorithmExecutionBudget inputBudget(policy);
    for (const auto& role : compiled->subject.roles)
    {
        const auto& source = binding.roles.at(role.schema.name);
        if (!source.list.empty())
        {
            const auto* rows = data ? data->FindList(source.list) : nullptr;
            if (!rows || !queries.IsCurrent(runtime->Query(), runtime->Catalog()))
            { output.message = "action role list or its published query is unavailable"; return output; }
            std::vector<kernel::MechanismReference> references;
            std::set<std::uint64_t> seen;
            for (const auto& row : rows->items)
            {
                if (!inputBudget.Consume() || !row.id || !seen.insert(row.id).second)
                { output.message = "invalid or excessive action role list"; return output; }
                const auto* value = queries.FindValue(source.query, row.id, source.field);
                const auto* reference = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
                if (!reference) { output.message = "action role list contains a stale or untyped reference"; return output; }
                references.push_back(*reference);
            }
            arguments.roles.emplace_back(std::move(references));
        }
        else if (!source.query.empty())
        {
            const auto* value = queryValue(source.query, source.field, source.row);
            if (!value) return output;
            const auto* reference = std::get_if<kernel::MechanismReference>(&value->data);
            if (!reference) { output.message = "action role Query must return a typed reference"; return output; }
            arguments.roles.push_back(std::vector<kernel::MechanismReference>{*reference});
        }
        else
        {
            const auto* value = subjectValue(source.source);
            if (!value && queries.HasSubjectBinding(source.source)) return output;
            if (!value) arguments.roles.push_back(std::nullopt);
            else arguments.roles.push_back(std::vector<kernel::MechanismReference>{Reference(*value)});
        }
    }
    for (const auto& input : binding.inputs)
    {
        kernel::MechanismValue value;
        if (!input.data.empty() || !input.list.empty())
        {
            if (queries.PublishesKey(input.data.empty() ? input.list : input.data)
                && !queries.IsCurrent(runtime->Query(), runtime->Catalog()))
            { output.message = "action Query publication is stale; refresh before submitting"; return output; }
            if (!ReadGuiBindingValue(*local.Registry(), input.data, input.list, inputBudget, value, output.message)) return output;
        }
        else if (!input.query.empty())
        {
            if (!queries.IsCurrent(runtime->Query(), runtime->Catalog()))
            { output.message = "action Query publication is stale; refresh before submitting"; return output; }
            if (input.row && !action.hasListItemId)
            { output.message = "action requires an explicit stable row identity"; return output; }
            const auto* source = queries.FindValue(input.query,
                input.row ? std::optional<std::uint64_t>(action.listItemId) : std::nullopt, input.field);
            if (!source) { output.message = "action Query value or stable row is unavailable"; return output; }
            value = *source;
        }
        arguments.inputs.emplace(input.name, std::move(value));
    }
    if (binding.predicate)
    {
        const auto eligible = runtime->QueryContextPredicate(binding.program,
            *binding.predicate, arguments, policy);
        if (eligible.outcome != kernel::AlgorithmSemanticPredicateOutcome::Match)
        { output.message = eligible.message.empty() ? "action predicate rejected" : eligible.message; return output; }
    }
    if (binding.previewQueries)
    {
        if ((!queries.Subjects().empty() || !queries.SubjectResults().empty())
            && !queries.IsCurrent(runtime->Query(), runtime->Catalog()))
        { output.message = "preview subject publication is stale; refresh before submitting"; return output; }
        output.transaction = runtime->PreviewContextProgram(binding.program, binding.entry, arguments, policy, output.preview);
        if (output.preview)
        {
            auto publication = *binding.previewQueries;
            std::map<std::string, runtime::QuerySubject> aliases;
            Subjects previewSubjects;
            for (const auto& subject : subjects)
                if (!queries.HasSubjectBinding(subject.first)) previewSubjects.emplace(subject);
            previewSubjects.insert(queries.Subjects().begin(), queries.Subjects().end());
            for (const auto& subject : previewSubjects)
            {
                if (subject.second.kind == kernel::AlgorithmSemanticScopeSubjectKind::Entity)
                    aliases.emplace(subject.first, runtime::QuerySubject{kernel::QuerySubjectKind::Entity, subject.second.id});
                else if (subject.second.kind == kernel::AlgorithmSemanticScopeSubjectKind::Relation)
                    aliases.emplace(subject.first, runtime::QuerySubject{kernel::QuerySubjectKind::Relation, subject.second.id});
                else if (subject.second.kind == kernel::AlgorithmSemanticScopeSubjectKind::MechanismInstance)
                    aliases.emplace(subject.first, runtime::QuerySubject{kernel::QuerySubjectKind::MechanismInstance, subject.second.id});
                else if (subject.second.kind == kernel::AlgorithmSemanticScopeSubjectKind::StaticDefinition)
                    aliases.emplace(subject.first, runtime::QuerySubject{kernel::QuerySubjectKind::StaticDefinition, subject.second.id});
            }
            publication.Publish(*output.preview, runtime->Catalog(), aliases, *local.Registry(), policy, arguments.inputs);
            for (const auto& result : publication.Results())
                if (result.second.status == runtime::QueryEvaluationStatus::Fault
                    || result.second.status == runtime::QueryEvaluationStatus::BudgetExceeded)
                { output.message = result.second.message; return output; }
        }
    }
    else output.transaction = runtime->ApplyContextProgram(binding.program, binding.entry, arguments, runtime->Query().Tick(), policy);
    output.succeeded = static_cast<bool>(*output.transaction);
    if (!output.succeeded)
        output.message = output.transaction->precondition.message.empty()
            ? output.transaction->effects.message : output.transaction->precondition.message;
    return output;
}

}
