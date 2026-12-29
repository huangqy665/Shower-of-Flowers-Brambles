#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <exception>
#include <cstdint>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>
#include "assembly_annex_cleanup_cases.hpp"
#include "assembly_interaction_assertions.hpp"
#include "assembly_scripted_war_cases.hpp"
#include "fixed_calendar.hpp"

namespace dillen::tests::assembly_conquest {

using assembly_annex_cleanup::Related;
using assembly_diplomacy::Countries;
using assembly_diplomacy::Entity;
using assembly_diplomacy::Require;
using assembly_diplomacy::Scenario;
using assembly_diplomacy::Value;
using assembly_interaction::Binding;
using Bindings = std::map<std::string, Binding>;
using Programs = std::set<kernel::ContextProgramId>;
using Call = runtime::PendingContextCall;

inline constexpr auto Completion = "dillen.diplomacy.completion::conquer";
inline constexpr auto Titles = "dillen.country.owns_region";
inline constexpr auto Controls = "dillen.country.controls_region";
inline constexpr auto Cores = "dillen.country.core_on_region";
inline constexpr auto Forces = "dillen.country.force_node";
inline constexpr auto Territory = "dillen.map.strategic";
inline constexpr auto Occupation = "dillen.country.occupation_policy";
inline constexpr auto Lifecycle = "dillen.country.lifecycle";

inline kernel::ContextProgramId Event(const std::string& identity)
{
    return kernel::StableContextProgramId("dillen.events::" + identity);
}

struct Target
{
    std::string identity;
    bool province;
};

inline std::vector<Target> Calls(const syntax::Entry& source)
{
    std::vector<Target> result;
    std::vector<const syntax::Entry*> pending{&source};
    while (!pending.empty())
    {
        const auto* entry = pending.back();
        pending.pop_back();
        Require(entry->key && entry->value, "incomplete conquer event syntax");
        const auto key = entry->key->text;
        if (key == "country_event" || key == "province_event")
        {
            Require(entry->value->kind == syntax::NodeKind::Scalar, "expected scalar conquer event id");
            result.push_back({std::string(entry->value->scalar.text), key == "province_event"});
        }
        else
        {
            const auto& children = entry->value->entries;
            for (auto child = children.rbegin(); child != children.rend(); ++child) pending.push_back(&*child);
        }
    }
    return result;
}

inline bool CheckCalls(const kernel::CompiledContextEntry& entry, const std::vector<Target>& expected,
    const std::string& label, bool completion = false)
{
    const auto& transaction = entry.transaction;
    Require(transaction.resolved && transaction.effects.resolved, label + " unresolved response");
    std::size_t next = 0;
    bool executable = false;
    using Block = kernel::AlgorithmSemanticEffectBlock;
    using Kind = kernel::AlgorithmSemanticEffectKind;
    using Frame = std::pair<const Block*, const kernel::AlgorithmSemanticTemplateCall*>;
    std::vector<Frame> pending{{&transaction.effects.block, nullptr}};
    while (!pending.empty())
    {
        const auto [current, caller] = pending.back();
        const auto& block = *current;
        pending.pop_back();
        if (block.templateCall)
        {
            Require(block.templateCall->program != nullptr, label + " missing bound effect template");
            pending.emplace_back(&block.templateCall->program->body, block.templateCall.get());
        }
        for (auto child = block.blocks.rbegin(); child != block.blocks.rend(); ++child) pending.emplace_back(&*child, caller);
        if (!block.effects.empty()) executable = true;
        for (const auto& effect : block.effects)
        {
            if (effect.kind == Kind::CallContext && effect.contextNamespace == "dillen.events")
            {
                Require(next < expected.size() && !expected[next].province && effect.callIfEligible
                    && !effect.dueTickOffset && effect.contextProgram == Event(expected[next].identity)
                    && effect.callRoles.at("action_source") == (completion ? "victor" : "@subject")
                    && effect.callRoles.at("action_recipient") == "@target" && effect.callRoles.at("world") == "world",
                    label + " missing, reordered or misaddressed country call #" + std::to_string(next));
                ++next;
            }
            if (effect.kind == Kind::InvokeContext && effect.contextNamespace == "dillen.events.actions"
                && effect.operand && effect.operand->nodes.at(effect.operand->root).constant == Value("deliver_province"))
            {
                const auto& inputs = effect.invocationArguments;
                const auto id = std::find_if(inputs.begin(), inputs.end(), [](const auto& input) { return input.name == "event_id"; });
                Require(id != inputs.end(), label + " province delivery omitted event_id");
                const auto* key = &id->expression.nodes.at(id->expression.root);
                if (caller && key->kind == kernel::AlgorithmSemanticExpressionKind::TemplateParameter)
                {
                    const auto& argument = caller->arguments.at(key->templateParameter);
                    key = &argument.nodes.at(argument.root);
                }
                Require(next < expected.size() && expected[next].province && key->constant == Value(expected[next].identity)
                    && effect.invocationRoles.count("source") && effect.invocationRoles.count("source_province")
                    && effect.invocationRoles.count("world"),
                    label + " missing or misaddressed province delivery #" + std::to_string(next));
                ++next;
            }
        }
    }
    Require(next == expected.size(), label + " lost a scripted event call");
    return executable;
}

inline void CheckAmbiguousCalls(const host::StandaloneSession& session)
{
    const auto& catalog = session.Catalog();
    const auto verify = [&](const char* parent, const std::string& child, bool province = false) {
        const auto* from = catalog.FindContextProgram(kernel::StableContextProgramId(parent));
        const auto* to = catalog.FindContextProgram(Event(child));
        const auto type = kernel::StableEntityTypeId(province ? "dillen.map.region" : "dillen.country");
        Require(from && from->entries.size() == 1 && to && to->admitOnSchedule && to->subject.referenceType == type.value,
            std::string(parent) + " missing bound call target " + child);
        CheckCalls(from->entries.front(), {{child, province}}, parent);
    };
    verify("dillen.decisions::introduction_prc", "10000042");
    verify("dillen.decisions::introduction_chcw", "10000052");
    verify("dillen.decisions::introduction_chiw", "10000062");
    verify("dillen.decisions::JAP_HZamry", "300111");
    verify("dillen.decisions::JAP_CHERamry", "3001112");
    verify("dillen.events::1000013", "1900312", true);
    verify("dillen.events::390029", "3900302");
    std::cout << "ASSEMBLY_EVENT_DISAMBIGUATION introductions=3 armies=2 province=226 xian=followup" << std::endl;
}

inline Programs CheckClosure(const host::StandaloneSession& session, const Bindings& bindings)
{
    const parser::NativeInteraction* completion = nullptr;
    std::map<std::string, const parser::NativeInteraction*> events;
    for (const auto& document : session.NativeSources())
    {
        if (!document) continue;
        for (const auto& item : document->interactions)
        {
            const auto& space = item.layout.identityNamespace;
            if (space == "dillen.events") events.emplace(item.identity, &item);
            if (space == "dillen.diplomacy.completion" && item.identity == "conquer")
            {
                Require(!completion, "duplicate conquer completion");
                completion = &item;
            }
        }
    }
    const auto& catalog = session.Catalog();
    const auto* delivery = catalog.FindContextProgram(kernel::StableContextProgramId("dillen.events.actions::deliver_province"));
    Require(delivery && delivery->subject.referenceType == kernel::StableEntityTypeId("dillen.map.region").value
        && delivery->entries.size() == 1 && delivery->entries.front().transaction.effects.resolved,
        "missing province delivery for conquer successors");
    const auto* program = catalog.FindContextProgram(kernel::StableContextProgramId(Completion));
    Require(completion && completion->entry && completion->entry->value && completion->unavailableReason.empty()
        && program && program->entries.size() == 1 && !program->entries.front().id, "conquer completion not mounted");
    const auto& fields = completion->entry->value->entries;
    const auto effect = std::find_if(fields.begin(), fields.end(), [](const auto& field) {
        return field.key && field.key->text == "on_completion";
    });
    Require(effect != fields.end(), "missing conquer.on_completion");
    auto queue = Calls(*effect);
    CheckCalls(program->entries.front(), queue, Completion, true);
    const auto roots = queue.size();
    Programs direct;
    for (const auto& target : queue)
        Require(!target.province && direct.insert(Event(target.identity)).second, "unexpected or repeated conquer root " + target.identity);
    Programs reachable;
    std::size_t provinces = 0, options = 0, scripted = 0;
    for (std::size_t index = 0; index < queue.size(); ++index)
    {
        const auto target = queue[index];
        const auto id = Event(target.identity);
        const auto* bound = catalog.FindContextProgram(id);
        const auto item = events.find(target.identity);
        const auto type = target.province ? "dillen.map.region" : "dillen.country";
        const auto& binding = bindings.at(target.province ? "dillen.assembly.interactions.province_events" : assembly_interaction::Events);
        Require(item != events.end(), target.identity + " missing event source");
        const auto& native = *item->second;
        Require(native.unavailableReason.empty() && bound && bound->admitOnSchedule && bound->Precondition().resolved
            && bound->subject.referenceType == kernel::StableEntityTypeId(type).value && binding.FindIdentity(target.identity) == id.value,
            target.identity + " missing frozen event or matching panel: " + native.unavailableReason);
        if (!reachable.insert(id).second) continue;
        if (target.province) ++provinces;
        const auto& metadata = std::get<Value::Object>(bound->metadata.data);
        const auto& records = std::get<Value::List>(metadata.at("options").data);
        Require(native.entry && !native.choices.empty()
            && native.entry->span.begin.offset == bound->sourceSpan.begin.offset && metadata.at("auto") == Value(false)
            && metadata.at("province") == Value(target.province)
            && bound->entries.size() == native.choices.size() && records.size() == native.choices.size(),
            target.identity + " original and frozen event diverged");
        for (std::size_t slot = 0; slot < native.choices.size(); ++slot)
        {
            const auto& choice = native.choices[slot];
            const auto& compiled = bound->entries[slot];
            const auto& span = compiled.transaction.effects.block.sourceSpan;
            const auto label = target.identity + "/" + choice.identity;
            Require(choice.entry && choice.identityValid && compiled.id == kernel::StableContextEntryId(id, choice.identity)
                && std::get<Value::Object>(records[slot].data).at("entry") == Value(choice.identity)
                && span.begin.source == bound->sourceSpan.begin.source && span.begin.offset == choice.entry->span.begin.offset
                && span.end.offset == choice.entry->span.end.offset, label + " choice source, order or AI identity");
            const auto children = Calls(*choice.entry);
            const bool authored = std::any_of(choice.fields.begin(), choice.fields.end(), [](const auto& field) {
                return field.role == parser::NativeInteractionFieldRole::Effect;
            });
            Require(CheckCalls(compiled, children, label) == authored, label + " scripted response and frozen effects differ");
            if (authored) ++scripted;
            queue.insert(queue.end(), children.begin(), children.end());
            ++options;
        }
    }
    std::cout << "ASSEMBLY_CONQUEST_CLOSURE roots=" << roots << " events=" << reachable.size()
        << " provinces=" << provinces << " choices=" << options << " scripted=" << scripted
        << " calls=" << queue.size() - roots << std::endl;
    Require(roots == 46 && reachable.size() == 76 && provinces == 2 && options == 77 && scripted == 62 && queue.size() - roots == 49,
        "conquer original event closure changed");
    return reachable;
}

struct Cases
{
    Scenario state;
    const Binding& events;
    const Binding::Localize& localize;
    const Programs& closure;
    Entity player;

    Call Pending(const std::string& identity, Entity recipient, Entity source) const
    {
        const assembly_scripted_war_cases::Scenario war{state.engine, state.commandPolicy, state.world};
        const auto found = war.Pending(("dillen.events::" + identity).c_str(), recipient, source);
        const auto calls = state.engine.PendingContextCalls();
        Require(found && std::count_if(calls.begin(), calls.end(), [&](const Call& call) { return closure.count(call.program); }) == 1
            && state.engine.CheckContextCall(found->sequence, state.policy).outcome == kernel::AlgorithmSemanticPredicateOutcome::Match,
            identity + " missing, extra or ineligible pending conquest");
        Require(events.AcceptsPending(*found, state.engine) == (recipient == player), identity + " wrong player audience");
        return *found;
    }

    runtime::SemanticTransactionResult Choose(const Call& call, Entity recipient, Entity source, const std::string& entry) const
    {
        if (recipient != player)
            return state.engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.events.policy::answer"), std::nullopt,
                state.Arguments(state.world, {}), state.engine.Query().Tick(), state.commandPolicy);
        adapter::NativeInteractionPanel panel;
        std::string message;
        const bool opened = events.OpenPending(call, state.engine, panel, localize, message);
        Require(opened && panel.Spec().contextCallSequence == call.sequence && panel.Refresh(state.engine, state.policy),
            entry + " pending panel: " + message + " " + panel.Message());
        const auto& data = panel.Data();
        const auto* rows = data.FindList("event.options");
        const auto* native = panel.Interaction();
        const auto tag = [&](Entity country) {
            return std::get<std::string>(state.Field(country, "dillen.country.identity", "source_tag").data);
        };
        Require(native && Event(native->identity) == call.program && data.ResolveBool("event.open")
            && data.ResolveBool("event.visible") && data.ResolveBool("event.eligible") && data.ResolveBool("event.interactive")
            && data.ResolveText("event.identity") == native->identity && data.ResolveText("event.window") == "EventWindow"
            && data.ResolveText("event.context.from") == tag(source) && data.ResolveText("event.context.country") == tag(recipient)
            && rows && rows->size() == native->choices.size(), entry + " wrong player event, context or options");
        presentation::gui::GuiActionContext click;
        for (std::size_t index = 0; index < rows->size(); ++index)
        {
            const auto& option = native->choices[index];
            const auto& row = rows->items[index];
            const auto* key = std::get_if<std::string>(row.Find("fields.name"));
            const auto* identity = std::get_if<std::string>(row.Find("fields.option_id"));
            const auto* enabled = std::get_if<bool>(row.Find("enabled"));
            const auto* eligible = std::get_if<bool>(row.Find("eligible"));
            const auto* blocked = std::get_if<bool>(row.Find("blocked"));
            Require(row.id && identity && *identity == option.identity && enabled && *enabled && eligible && *eligible && blocked && !*blocked
                && key && !key->empty() && !localize(*key).empty() && localize(*key) != *key,
                native->identity + "/" + option.identity + " missing localized, selectable option");
            if (option.identity != entry) continue;
            click.windowName = panel.Spec().windowName;
            click.listName = panel.Spec().choiceListName;
            click.listIndex = static_cast<int>(index);
            click.hasListItemId = true;
            click.listItemId = row.id;
            click.widgetName = "EventOptionButton";
            click.phase = "click";
            click.action = panel.Spec().choiceAction;
        }
        Require(click.hasListItemId && click.action == "event.choose" && click.listName == "event_options",
            entry + " absent from the live choice binding");
        return panel.Submit(click, state.engine, state.engine.Query().Tick(), state.commandPolicy);
    }

    runtime::SemanticTransactionResult Answer(const Call& call, Entity recipient, Entity source, const std::string& entry) const
    {
        const auto before = state.engine.Query().Revision();
        auto result = Choose(call, recipient, source, entry);
        const auto label = std::to_string(call.sequence) + "/" + entry;
        Require(result && result.commit && state.engine.Query().Revision() == before + 1,
            label + " expected one commit: " + result.precondition.message + " " + result.effects.message);
        const auto& changes = result.commit->changes;
        Require(std::count_if(changes.begin(), changes.end(), [&](const auto& change) {
            const auto* removed = std::get_if<kernel::ScheduledEventCancelledChange>(&change);
            return removed && removed->event.sequence == call.sequence;
        }) == 1, label + " did not consume its pending call in the same commit");
        const auto duplicate = state.engine.ApplyContextCall(call.sequence, kernel::StableContextEntryId(call.program, entry),
            state.commandPolicy);
        Require(duplicate.status == runtime::SemanticTransactionStatus::CallMissing && state.engine.Query().Revision() == before + 1,
            label + " answer was reusable");
        return result;
    }

    const Value& StaticField(kernel::StaticDefinitionId definition, const char* field) const
    {
        const auto& catalog = state.engine.Catalog();
        const auto slot = catalog.ResolveStaticDefinitionFieldSlot(definition, field);
        const auto* value = slot ? catalog.FindStaticDefinitionValue(definition, *slot) : nullptr;
        Require(value != nullptr, std::string("missing definition field ") + field);
        return *value;
    }

    std::int64_t OpeningUnits() const
    {
        const auto clock = [&](const char* name) -> const Value& {
            return state.Field(state.world, "dillen.world.clock", name);
        };
        const kernel::StaticDefinitionId definition{std::get<kernel::MechanismReference>(clock("calendar").data).value};
        kernel::FixedCalendar calendar;
        calendar.unitsPerDay = std::get<std::int64_t>(StaticField(definition, "units_per_day").data);
        calendar.unitsPerTick = std::get<std::int64_t>(StaticField(definition, "units_per_tick").data);
        for (const auto& month : std::get<Value::List>(StaticField(definition, "month_lengths").data))
            calendar.monthLengths.push_back(std::get<std::int64_t>(month.data));
        std::uint64_t units = 0;
        kernel::CalendarDate date;
        std::string message;
        const bool valid = calendar.AtTick(std::get<std::int64_t>(clock("origin_units").data),
            std::get<std::int64_t>(clock("origin_tick").data), state.engine.Query().Tick(), units, date, message);
        Require(valid, "opening calendar: " + message);
        const auto period = static_cast<std::int64_t>(date.year * calendar.monthLengths.size() + date.month);
        Require(state.Field(state.world, "dillen.world.province_effects", "nationalism_month") == Value(period),
            "opening monthly nationalism pass missing or misdated");
        return static_cast<std::int64_t>(units);
    }

    void Run(Entity victor, bool special) const
    {
        const auto defeated = state.countries.at("CHC");
        state.Apply("dillen.ai.session::initialize", state.world, {player});
        const auto wars = Related(state, victor, "dillen.war.attacker", true);
        const auto war = std::find_if(wars.begin(), wars.end(), [&](Entity conflict) {
            return state.Linked(conflict, "dillen.war.defender", defeated);
        });
        Require(war != wars.end(), "missing opening Sino-Japanese war");
        state.Predicate("dillen.diplomacy.settlement::goal", "conquer", defeated, {victor, *war, victor}, true);
        const auto lands = Related(state, defeated, Titles);
        Require(!lands.empty() && state.Field(defeated, Lifecycle, "active") == Value(true)
            && state.Field(defeated, Lifecycle, "government_in_exile") == Value(false), "missing active defending country");
        const auto units = OpeningUnits();
        const auto rules = kernel::StableStaticDefinitionId(kernel::StableStaticDefinitionTypeId("dillen.supply.rules"),
            "dillen.supply.native");
        const auto full = static_cast<std::int64_t>(std::llround(std::get<double>(StaticField(rules, "years_of_nationalism").data) * 1000.0));
        std::map<Entity, std::int64_t> initial;
        std::map<Entity, Value> sources;
        for (const auto site : lands)
        {
            Require(state.Linked(defeated, Controls, site) && state.Linked(defeated, Cores, site), "missing opening controlled core");
            const auto& source = state.Field(site, "dillen.source.initialization", "history");
            sources.emplace(site, source);
            const auto& fields = std::get<Value::Object>(std::get<Value::Object>(source.data).at("fields").data);
            const auto& owner = std::get<Value::Object>(fields.at("owner").data);
            const auto count = std::get<Value::List>(owner.at("assignments").data).size();
            const auto remaining = count > 1 ? std::max<std::int64_t>(0, full - 83) : 0;
            Require(count && state.Field(site, Territory, "nationalism_milli") == Value(remaining)
                && state.Field(site, Territory, "territory_history") == Value(Value::List{}),
                "owner assignments must seed nationalism once without writing play history: " + std::to_string(site.value));
            initial.emplace(site, remaining);
        }
        const auto inherited = std::count_if(initial.begin(), initial.end(), [](const auto& parcel) { return parcel.second > 0; });
        Require(inherited > 0 && static_cast<std::size_t>(inherited) < lands.size(), "missing both types of opening title");
        const auto defeatedTag = std::get<std::string>(state.Field(defeated, "dillen.country.identity", "source_tag").data);
        const auto victorTag = std::get<std::string>(state.Field(victor, "dillen.country.identity", "source_tag").data);
        const auto policies = std::get<Value::Object>(state.Field(victor, Occupation, "selections").data);
        Require(!policies.count(defeatedTag), "capture already has a policy for " + defeatedTag);
        auto captured = policies;
        const auto policyType = kernel::StableStaticDefinitionTypeId("dillen.occupation_policy.definition");
        const auto policy = kernel::StableStaticDefinitionId(policyType, special
            ? "dillen.occupation_policy.collaboration_government" : "dillen.occupation_policy.civil_war");
        Require(state.engine.Catalog().FindStaticDefinition(policy) != nullptr, "missing capture policy definition");
        captured[defeatedTag] = Value(kernel::MakeStaticDefinitionReference(policyType, policy));
        std::vector<Entity> divisions;
        for (const auto unit : Related(state, defeated, Forces))
        {
            if (state.Field(unit, "dillen.force.node", "kind") != Value("division")) continue;
            const auto location = state.Target(unit, "dillen.force.location");
            const auto& fields = std::get<Value::Object>(state.Field(unit, "dillen.force.node", "values").data);
            if (state.Linked(defeated, Titles, location) && !fields.count("expeditionary_owner")) divisions.push_back(unit);
        }
        Require(!divisions.empty(), "missing home divisions for the exile branch");
        const auto stock = [&] { return std::get<Value::Object>(state.Field(defeated, "dillen.country.stockpiles", "amounts").data); };
        const auto original = stock();
        const auto parentId = special ? "1000138" : "1000141";
        const auto childId = special ? "1000130" : "1000140";
        state.Apply(Completion, defeated, {victor, state.world});
        const auto pending = Pending(parentId, defeated, victor);
        const auto waiting = state.Checkpoint();
        const auto wrong = state.engine.ApplyContextCall(pending.sequence,
            kernel::StableContextEntryId(Event(childId), special ? "confirm" : "acknowledge"), state.commandPolicy);
        Require(wrong.status == runtime::SemanticTransactionStatus::EntryMissing && state.Checkpoint() == waiting,
            "choice from another event consumed or partially committed the surrender");

        const auto branch = [&](const std::string& entry) {
            state.Reload(waiting);
            const auto current = Pending(parentId, defeated, victor);
            Require(current.sequence == pending.sequence && current.arguments.roles == pending.arguments.roles
                && stock() == original && state.Field(victor, Occupation, "selections") == Value(policies),
                entry + " parent reload changed the options' input");
            for (const auto site : lands)
                Require(state.Linked(defeated, Titles, site) && state.Linked(defeated, Controls, site)
                    && state.Linked(defeated, Cores, site), entry + " territory changed before the answer");
            for (const auto unit : divisions)
                Require(state.Linked(defeated, Forces, unit), entry + " division lost before the answer");
            const auto answer = Answer(current, defeated, victor, entry);
            const auto notice = Pending(childId, victor, defeated);
            const bool exile = entry == "exile";
            const auto& changes = answer.commit->changes;
            Require(notice.sequence != current.sequence && std::count_if(changes.begin(), changes.end(), [&](const auto& change) {
                const auto* added = std::get_if<kernel::ScheduledEventAddedChange>(&change);
                return added && added->event.sequence == notice.sequence;
            }) == 1, entry + " successor was not scheduled in the response transaction");
            const auto occupation = kernel::StableComponentTypeId(Occupation);
            const auto slot = state.engine.Catalog().ResolveComponentFieldSlot(occupation, 1, "selections");
            Require(slot && std::count_if(changes.begin(), changes.end(), [&](const auto& change) {
                const auto* write = std::get_if<kernel::ComponentFieldChange>(&change);
                return write && write->owner == victor && write->component == occupation && write->field == *slot;
            }) == 1, entry + " first capture did not set a single policy for the previous controller");
            Value::List history;
            const auto record = [&](const char* key, const std::string& tag) {
                history.push_back(Value(Value::Object{{"units", Value(units)}, {"key", Value(key)}, {"country", Value(tag)}}));
            };
            if (special) record("remove_core", defeatedTag);
            record("controller", victorTag);
            if (!exile) record("owner", victorTag);
            const auto control = kernel::StableRelationTypeId(Controls);
            const auto titles = kernel::StableRelationTypeId(Titles);
            const auto cores = kernel::StableRelationTypeId(Cores);
            for (const auto site : lands)
            {
                const auto gained = [&](kernel::RelationTypeId type) {
                    return std::count_if(changes.begin(), changes.end(), [&](const auto& change) {
                        const auto* added = std::get_if<kernel::RelationAddedChange>(&change);
                        return added && added->type == type && added->source == victor && added->target == site;
                    });
                };
                const auto lostCore = std::count_if(changes.begin(), changes.end(), [&](const auto& change) {
                    const auto* removed = std::get_if<kernel::RelationRemovedChange>(&change);
                    return removed && removed->type == cores && removed->source == defeated && removed->target == site;
                });
                Require(gained(control) == 1 && gained(titles) == (exile ? 0 : 1) && lostCore == (special ? 1 : 0),
                    entry + " transfer or core change outside response");
            }
            const auto outcome = [&] {
                Require(state.Field(defeated, Lifecycle, "active") == Value(exile)
                    && state.Field(defeated, Lifecycle, "government_in_exile") == Value(exile),
                    entry + " incorrect government after loss of control");
                Require(state.Field(victor, Occupation, "selections") == Value(captured), entry + " wrong capture policy for " + victorTag);
                for (const auto site : lands)
                {
                    Require(Related(state, site, Titles, true) == std::vector<Entity>{exile ? defeated : victor}
                        && Related(state, site, Controls, true) == std::vector<Entity>{victor}
                        && state.Linked(defeated, Cores, site) == !special, entry + " wrong title, controller or core");
                    Require(state.Field(site, Territory, "territory_history") == Value(history)
                        && state.Field(site, "dillen.source.initialization", "history") == sources.at(site),
                        entry + " wrong province history or modified opening evidence at " + std::to_string(site.value));
                    Require(state.Field(site, Territory, "nationalism_milli") == Value(exile ? initial.at(site) : full),
                        entry + " wrong nationalism after handover at " + std::to_string(site.value));
                }
                for (const auto unit : divisions)
                    Require((state.engine.Query().Entities().Find(unit) != nullptr) == !exile
                        && state.Linked(defeated, Forces, unit) == !exile, entry + " wrong fate for a home division");
                if (exile)
                {
                    const auto after = stock();
                    const auto manpower = static_cast<std::int64_t>(std::floor(std::get<double>(original.at("manpower").data) * 1000.0));
                    Require(after.at("money") == Value(0.0) && after.at("manpower") == Value(static_cast<double>(manpower / 10) / 1000.0),
                        "exile did not clear money and retain one tenth of manpower");
                }
            };
            outcome();
            const auto response = state.Checkpoint();
            const auto dissent = [&] { return std::get<double>(state.Field(victor, "dillen.country.sentiment", "dissent").data); };
            const auto before = dissent();
            const auto finish = [&](const Call& call) {
                Answer(call, victor, defeated, special ? "confirm" : "acknowledge");
                outcome();
                const auto remaining = state.engine.PendingContextCalls();
                Require(std::none_of(remaining.begin(), remaining.end(), [&](const Call& item) { return closure.count(item.program); })
                    && dissent() == (special ? std::max(0.0, before - 5.0) : before), entry + " successor did not finish its own effects");
            };
            finish(notice);
            state.Reload(response);
            const auto loaded = Pending(childId, victor, defeated);
            Require(loaded.sequence == notice.sequence && loaded.arguments.roles == notice.arguments.roles && dissent() == before,
                entry + " successor reload lost sequence, roles or pre-answer values");
            finish(loaded);
            std::cout << "ASSEMBLY_CONQUEST_CHOICE " << parentId << "/" << entry << " -> " << childId
                << " player=" << std::get<std::string>(state.Field(player, "dillen.country.identity", "source_tag").data)
                << " provinces=" << lands.size() << " roles=ok atomic=ok pending_reload=ok" << std::endl;
        };
        if (special) branch("confirm");
        else
        {
            branch("annex");
            if (player == defeated) branch("exile");
        }
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy,
    const Bindings& bindings, const Binding::Localize& localize)
{
    try
    {
        const auto closure = CheckClosure(session, bindings);
        const auto& authority = session.Runtime();
        const auto run = [&](const char* player, const char* victor, bool special) {
            auto copy = authority.Query().ForkWorld(authority.RngSnapshot(), authority.Query().Tick());
            runtime::KernelRuntime sandbox(copy, authority.Catalog(), runtime::WorldEventRetention::DispatchOnly);
            const Cases cases{{sandbox, policy, countries, Entity{worldId}, commandPolicy},
                bindings.at(assembly_interaction::Events), localize, closure, countries.at(player)};
            cases.Run(countries.at(victor), special);
        };
        run("CHC", "MAN", false);
        run("MAN", "MAN", false);
        run("JAP", "JAP", true);
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_CONQUEST_FAILED " << error.what() << std::endl;
        return false;
    }
}

}
