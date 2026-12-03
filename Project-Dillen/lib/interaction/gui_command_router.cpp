#include "gui_command_router.hpp"

#include <algorithm>
#include <set>

#include "gui_binding_value.hpp"

namespace dillen::adapter {
namespace {

using Node = presentation_contract::PresentationAssetNode;

std::string Property(const Node& node, const std::string& key)
{
    for (const auto& child : node.children) if (child.key == key) return child.value;
    return {};
}

bool Shape(const Node& node, std::initializer_list<std::string_view> scalar,
    std::initializer_list<std::string_view> repeated, std::string& message)
{
    std::set<std::string> names;
    if (!node.block) { message = "binding must be a block"; return false; }
    for (const auto& child : node.children)
    {
        const bool repeat = std::find(repeated.begin(), repeated.end(), child.key) != repeated.end();
        if (repeat && child.block) continue;
        if (child.block || std::find(scalar.begin(), scalar.end(), child.key) == scalar.end()
            || !names.insert(child.key).second || child.value.empty())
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
    std::map<std::string, Binding> candidate;
    for (const auto& asset : assets)
    {
        if (asset.kind != "gui_action_binding") continue;
        for (const auto& node : asset.content)
        {
            if (node.key != "action" || !Shape(node,
                {"name", "phase", "subject", "subject_query", "subject_field", "subject_row", "program", "entry", "predicate", "host", "local", "list"},
                {"role", "input", "parameter"}, message)) return false;
            const auto name = Property(node, "name");
            Binding binding;
            binding.phase = Property(node, "phase");
            binding.subject = Property(node, "subject");
            binding.subjectQuery = Property(node, "subject_query");
            binding.subjectField = Property(node, "subject_field");
            binding.subjectRow = Property(node, "subject_row") == "item";
            binding.predicate = Property(node, "predicate");
            binding.list = Property(node, "list");
            const auto program = Property(node, "program"), host = Property(node, "host"), local = Property(node, "local");
            if (name.empty() || (binding.phase != "click" && binding.phase != "drag_end"
                && binding.phase != "drag" && binding.phase != "drag_start" && binding.phase != "press"
                && binding.phase != "release" && binding.phase != "hover_enter" && binding.phase != "hover_leave")
                || static_cast<int>(!program.empty()) + !host.empty() + !local.empty() != 1)
            { message = "action requires a name, phase and exactly one program/host/local target"; return false; }
            binding.local = !local.empty();
            binding.operation = binding.local ? local : host;
            const auto* compiled = program.empty() ? nullptr : catalog.FindContextProgram(kernel::StableContextProgramId(program));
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
                if (!binding.predicate.empty() && !compiled->predicates.count(kernel::StableContextPredicateId(compiled->id, binding.predicate)))
                { message = "action predicate is not registered: " + name; return false; }
            }
            for (const auto& child : node.children)
            {
                if (child.key == "role")
                {
                    if (!Shape(child, {"name", "source", "query", "field", "row"}, {}, message)) return false;
                    const auto key = Property(child, "name");
                    Binding::Role role{Property(child, "source"), Property(child, "query"), Property(child, "field"), Property(child, "row") == "item"};
                    if (key.empty() || role.source.empty() == role.query.empty()
                        || (!Property(child, "row").empty() && !role.row)
                        || (role.query.empty() && (!role.field.empty() || role.row))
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
                    if (!Shape(child, {"name", "value"}, {}, message)) return false;
                    const auto key = Property(child, "name"), value = Property(child, "value");
                    if (key.empty() || value.empty() || !binding.parameters.emplace(key, value).second)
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
                || !binding.predicate.empty() || !Property(node, "entry").empty())
            { message = "non-program action cannot declare world bindings"; return false; }
            if (!candidate.emplace(name, std::move(binding)).second)
            { message = "duplicate action binding: " + name; return false; }
        }
    }
    bindings_ = std::move(candidate);
    fingerprint_ = catalog.Fingerprint();
    message.clear();
    return true;
}

GuiCommandResult GuiCommandRouter::Dispatch(const presentation::gui::GuiActionContext& action,
    const Subjects& subjects, presentation::gui::GuiDeclarativeDataStore& local,
    const GuiQueryPublisher& queries, runtime::KernelRuntime* runtime,
    const kernel::AlgorithmExecutionPolicy& policy, const HostOperation& host) const
{
    GuiCommandResult output;
    const auto found = bindings_.find(action.action);
    if (found == bindings_.end() || action.phase != found->second.phase) return output;
    output.handled = true;
    const auto& binding = found->second;
    if (!binding.list.empty() && (!action.hasListItemId || action.listName != binding.list))
    { output.message = "action has no matching list identity"; return output; }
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
        const auto subject = subjects.find(binding.subject);
        if (subject == subjects.end()) { output.message = "action subject is missing: " + binding.subject; return output; }
        arguments.subject = subject->second;
    }
    for (const auto& role : compiled->subject.roles)
    {
        const auto& source = binding.roles.at(role.schema.name);
        if (!source.query.empty())
        {
            const auto* value = queryValue(source.query, source.field, source.row);
            if (!value) return output;
            const auto* reference = std::get_if<kernel::MechanismReference>(&value->data);
            if (!reference) { output.message = "action role Query must return a typed reference"; return output; }
            arguments.roles.push_back(std::vector<kernel::MechanismReference>{*reference});
        }
        else
        {
            const auto value = subjects.find(source.source);
            if (value == subjects.end()) arguments.roles.push_back(std::nullopt);
            else arguments.roles.push_back(std::vector<kernel::MechanismReference>{Reference(value->second)});
        }
    }
    runtime::AlgorithmExecutionBudget inputBudget(policy);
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
    if (!binding.predicate.empty())
    {
        const auto eligible = runtime->QueryContextPredicate(binding.program,
            kernel::StableContextPredicateId(binding.program, binding.predicate), arguments, policy);
        if (eligible.outcome != kernel::AlgorithmSemanticPredicateOutcome::Match)
        { output.message = eligible.message.empty() ? "action predicate rejected" : eligible.message; return output; }
    }
    output.transaction = runtime->ApplyContextProgram(binding.program, binding.entry, arguments, runtime->Query().Tick(), policy);
    output.succeeded = static_cast<bool>(*output.transaction);
    if (!output.succeeded)
        output.message = output.transaction->precondition.message.empty()
            ? output.transaction->effects.message : output.transaction->precondition.message;
    return output;
}

}
