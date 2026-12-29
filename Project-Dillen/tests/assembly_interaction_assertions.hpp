#pragma once

#include <algorithm>
#include <functional>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include "assembly_event_branches.hpp"
#include "dds_image.hpp"
#include "file_catalog.hpp"
#include "gui_condition_binding.hpp"
#include "gui_text_publisher.hpp"
#include "native_interaction_panel.hpp"

namespace dillen::tests::assembly_interaction {

inline constexpr char Events[] = "dillen.assembly.interactions.events";
inline constexpr char Decisions[] = "dillen.assembly.interactions.decisions";
using Binding = adapter::NativeInteractionBinding;
using Object = kernel::MechanismValue::Object;
using ReloadCheck = std::function<bool(const runtime::KernelRuntime&)>;
namespace gui = presentation::gui;

inline bool Fail(std::string& message, std::string detail)
{
    message = std::move(detail);
    return false;
}

inline std::optional<Object> ReadObject(const runtime::KernelRuntime& authority, std::uint64_t owner,
    const char* component, const char* field)
{
    const auto type = kernel::StableComponentTypeId(component);
    const auto slot = authority.Catalog().ResolveComponentFieldSlot(type, 1, field);
    const auto* record = authority.Query().Components().Find(kernel::EntityId{owner}, type);
    if (!slot || !record || slot->value >= record->values.size()) return std::nullopt;
    const auto* object = std::get_if<Object>(&record->values[slot->value].data);
    return object ? std::optional<Object>{*object} : std::nullopt;
}

inline const double* Decimal(const std::optional<Object>& object, const char* key)
{
    const auto* value = object ? object->get(key) : nullptr;
    return value ? std::get_if<double>(&value->data) : nullptr;
}

inline const gui::GuiListItem* FindRow(const gui::GuiDataRegistry& data, const char* list,
    kernel::ContextProgramId program, const std::string& identity)
{
    const auto* model = data.FindList(list);
    if (!model) return nullptr;
    const auto row = std::find_if(model->items.begin(), model->items.end(), [&](const auto& item) {
        const auto* key = std::get_if<std::string>(item.Find("identity"));
        return item.id == program.value && key && *key == identity;
    });
    return row == model->items.end() ? nullptr : &*row;
}

inline bool RowState(const gui::GuiListItem& row, bool visible, bool enabled)
{
    const auto* shown = std::get_if<bool>(row.Find("visible"));
    const auto* ready = std::get_if<bool>(row.Find("enabled"));
    return shown && *shown == visible && ready && *ready == enabled;
}

struct Check
{
    runtime::KernelRuntime& authority;
    const kernel::AlgorithmExecutionPolicy& policy;
    gui::GuiDataRegistry& data;
    const Binding::Subjects& subjects;
    const gui::GuiInterpreter& interpreter;
    const std::vector<adapter::GuiConditionBinding>& conditions;
    const Binding::Localize& localize;
    adapter::GuiTextPublisher& captions;

    bool Captions(const gui::GuiListItem& row, const std::string& titleKey,
        const std::string& descriptionKey, std::string& message) const
    {
        if (!localize) return Fail(message, "missing assembly CSV resolver");
        for (const auto& [field, key] : {std::make_pair("title", titleKey), std::make_pair("description", descriptionKey)})
        {
            const auto translated = localize(key);
            const auto* published = std::get_if<std::string>(row.Find(field));
            if (translated.empty() || translated == key || translated == "[" + key + "]"
                || !published || *published != translated || (field == std::string_view("title") && row.text != translated))
                return Fail(message, key + ": missing CSV translation or wrong published " + field);
        }
        return true;
    }

    bool DecisionDirectory(std::string& message, const gui::GuiDataRegistry* foreground = nullptr) const
    {
        gui::GuiWindowRuntime directory;
        if (!directory.Bind(interpreter, "country_diplomacy")) return Fail(message, "missing native Decision directory");
        const auto& children = directory.Definition()->children;
        const auto slot = std::find_if(children.begin(), children.end(), [](const auto& child) {
            return child.type == gui::WidgetType::ListBox && child.name == "decisions_listbox";
        });
        if (slot == children.end() || slot->dataSource != "player.decisions.rows")
            return Fail(message, "decisions_listbox is not bound to the published Decision catalog");
        const auto* model = data.FindList(slot->dataSource);
        if (!model) return Fail(message, "missing native Decision directory model");

        auto navigation = foreground ? *foreground : gui::GuiDataRegistry{};
        navigation.SetConditions(data.Conditions());
        navigation.Set("app.panel", "diplomacy");
        auto context = navigation.MakeLayoutContext();
        context.listResolver = data.MakeLayoutContext().listResolver;
        context.localizationResolver = localize;
        gui::GuiListBinding viewport;
        if (!directory.ResolveListBinding(slot->name, viewport, context) || !viewport.valid
            || viewport.templateName != "diplomatic_decision_entry" || viewport.viewport.width <= 0 || viewport.viewport.height <= 0)
            return Fail(message, "country_diplomacy.decisions_listbox does not instantiate diplomatic_decision_entry");
        if (!interpreter.FindWindow(viewport.templateName, context)) return Fail(message, "missing native Decision row template");
        const auto layout = directory.BuildListRuntimeLayout(slot->name, *model, {}, {}, context);
        const auto labels = directory.BuildListTextCommands(slot->name, context);
        const auto widgets = directory.InstantiateListWidgets(slot->name, model->size(), 0, context);
        for (std::size_t index = 0; index < model->items.size(); ++index)
        {
            const auto& row = model->items[index];
            const auto* visible = std::get_if<bool>(row.Find("visible"));
            const auto* enabled = std::get_if<bool>(row.Find("enabled"));
            const auto* eligible = std::get_if<bool>(row.Find("eligible"));
            if (!visible || !enabled || !eligible || (*eligible && !*enabled) || (!*visible && *enabled))
                return Fail(message, "Decision directory item lacks consistent visibility/eligibility");
            const auto entry = std::find_if(layout.items.begin(), layout.items.end(), [&](const auto& item) { return item.itemId == row.id; });
            const auto caption = std::find_if(labels.begin(), labels.end(), [&](const auto& label) {
                return label.listItemId == row.id && label.definition && label.definition->name == "name";
            });
            if (!*visible)
            {
                if (entry != layout.items.end() || caption != labels.end()
                    || std::any_of(widgets.begin(), widgets.end(), [&](const auto& widget) { return widget.listItemId == row.id; }))
                    return Fail(message, "hidden Decision still emits a directory row, title or control: " + row.text);
                continue;
            }
            if (entry == layout.items.end() || !entry->visible || entry->itemIndex != index || entry->enabled != *enabled
                || caption == labels.end() || caption->listName != slot->name || caption->text != row.text
                || caption->listIndex != static_cast<int>(index))
                return Fail(message, "Decision directory has a missing, misidentified, wrongly enabled or mistranslated item: " + row.text);
            const auto control = [&](std::string_view name) {
                return std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
                    return widget.listName == slot->name && widget.listIndex == static_cast<int>(index)
                        && widget.listItemId == row.id && widget.visible && widget.definition && widget.definition->name == name;
                });
            };
            const auto button = control("select_button");
            if (button == widgets.end() || button->definition->type != gui::WidgetType::Button || button->enabled != *eligible
                || button->definition->actions.onClick != "player.decisions.submit")
                return Fail(message, "native select_button does not follow its own directory item: " + row.text);
            const auto tooltipMatches = [&](std::string_view name, std::string_view source) {
                const auto widget = control(name);
                return widget != widgets.end() && widget->definition->tooltipSource == source;
            };
            if (!std::get_if<std::string>(row.Find("description")) || !tooltipMatches("name", "item.description")
                || !tooltipMatches("info_icon", "item.allow_tip") || !tooltipMatches("select_button", "item.effect_tip"))
                return Fail(message, "Decision description, requirements or effects tooltip binding is incorrect: " + row.text);
        }
        return true;
    }

    bool Submit(adapter::NativeInteractionPanel& panel, bool event, std::string& display, std::string& message) const
    {
        const auto* native = panel.Interaction();
        const auto* options = panel.Data().FindList(event ? "event.options" : "item.options");
        if (!native || !options || options->size() != 1
            || (event ? native->choices.size() != 1 || native->choices.front().identity != "acknowledge"
                      : !native->choices.empty()))
            return Fail(message, "invalid interaction option: rows=" + std::to_string(options ? options->size() : 0)
                + " choices=" + std::to_string(native ? native->choices.size() : 0)
                + " first=" + (native && !native->choices.empty() ? native->choices.front().identity : "(none)")
                + " window=" + panel.Data().ResolveText(event ? "event.window" : "item.window"));
        const auto& option = options->items.front();
        const auto* identity = std::get_if<std::string>(option.Find(event ? "fields.name" : "identity"));
        const auto* enabled = std::get_if<bool>(option.Find("enabled"));
        if (!option.id || !enabled || !*enabled || !identity || *identity != (event ? "EVTOPTA1001" : "introduction_chi"))
            return Fail(message, "published invocation row does not identify the enabled choice");

        auto presentationData = panel.Data();
        presentationData.SetConditions(data.Conditions());
        if (event) captions.Publish(presentationData, [&](std::string_view key) -> std::optional<std::string> {
            const auto translated = localize(key);
            return translated == key ? std::nullopt : std::optional<std::string>(translated);
        });
        auto context = presentationData.MakeLayoutContext();
        context.localizationResolver = localize;
        context.conditionEvaluator = [&](std::string_view expression) {
            for (const auto& condition : conditions)
                if (const auto match = condition.Evaluate(expression, data)) return *match;
            return presentationData.EvaluateCondition(expression);
        };
        std::map<std::string, std::pair<int, int>> dimensions;
        context.textureSize = [&](std::string_view sprite, int& width, int& height) {
            const auto [entry, inserted] = dimensions.try_emplace(std::string(sprite));
            if (inserted)
            {
                const auto image = presentation::LoadDds(interpreter.ResolveTexture(entry->first, "Dillen-Game/presentation").string());
                if (image) entry->second = {static_cast<int>(image.width), static_cast<int>(image.height)};
            }
            width = entry->second.first;
            height = entry->second.second;
            return width > 0 && height > 0;
        };
        gui::GuiWindowRuntime window;
        if (!window.Bind(interpreter, event ? "EventWindow" : "diplomatic_decision_entry"))
            return Fail(message, "declared native interaction window unavailable");
        const auto widgets = panel.ResolveWidgets(window, context);
        const auto button = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
            return widget.definition && widget.definition->type == gui::WidgetType::Button && widget.listItemId == option.id
                && widget.definition->name == (event ? "EventOptionButton" : "select_button");
        });
        if (button == widgets.end() || !button->visible || !button->enabled)
            return Fail(message, window.Name() + ": eligible row has no visible/enabled native button; window visibleWhen="
                + window.Definition()->visibleWhen);
        auto text = panel.BuildTextCommands(window, context);
        if (event)
        {
            const auto body = window.BuildListTextCommands("event_body", context);
            text.insert(text.end(), body.begin(), body.end());
        }
        const auto shows = [&](const char* widget, const char* key, std::uint64_t itemId = 0) {
            if (!localize) return false;
            const auto expected = localize(key);
            return !expected.empty() && expected != key && expected != "[" + std::string(key) + "]"
                && std::any_of(text.begin(), text.end(), [&](const auto& command) {
                    return command.definition && command.definition->name == widget
                        && command.listItemId == itemId && command.text == expected;
                });
        };
        if (event)
        {
            if (!shows("Title", "EVTNAME1001")) display += " EventWindow title does not match EVTNAME1001;";
            if (!shows("Description", "EVTDESC1001") && !shows("body_text", "EVTDESC1001", option.id))
                display += " EventWindow body does not match EVTDESC1001;";
            if (!shows("EventOptionButton", "EVTOPTA1001", option.id))
                display += " EventWindow choice does not match EVTOPTA1001;";
        }
        else
        {
            const auto tooltip = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
                return widget.visible && widget.definition && widget.definition->name == "name";
            });
            if (!shows("name", "introduction_chi_title") || !localize || tooltip == widgets.end()
                || !panel.Data().Find(tooltip->definition->tooltipSource)
                || context.textResolver(tooltip->definition->tooltipSource) != localize("introduction_chi_desc"))
                display += " standalone Decision has no panel-local CSV title/description;";
        }
        const auto& rect = button->rect;
        const auto& clip = button->hasClipRect ? button->clipRect : rect;
        const int left = std::max(rect.x, clip.x), right = std::min(rect.x + rect.width, clip.x + clip.width);
        const int top = std::max(rect.y, clip.y), bottom = std::min(rect.y + rect.height, clip.y + clip.height);
        if (left >= right || top >= bottom) return Fail(message, window.Name() + ": native button has no hit area");
        const int mouseX = left + (right - left) / 2, mouseY = top + (bottom - top) / 2;
        gui::GuiEventRouter router;
        gui::GuiRuntimeInputState input;
        router.ProcessPress(widgets, input, mouseX, mouseY);
        const auto release = router.ProcessRelease(widgets, input, mouseX, mouseY);
        gui::GuiActionContext click;
        gui::GuiLuaActionBridge bridge;
        bridge.SetFallbackInvoker([&](const auto& action) {
            if (action.phase != "click") return false;
            click = action;
            return true;
        });
        if (bridge.DispatchEvents(window.Name(), release, mouseX, mouseY) != 1
            || click.action != (event ? "event.choose" : "player.decisions.submit")
            || click.listName != (event ? "event_options" : "player.decisions.rows")
            || click.widgetName != button->definition->name || !click.hasListItemId || click.listItemId != option.id)
            return Fail(message, window.Name() + ": native click did not identify the published choice");
        const auto submit = [&](const auto& action) { return panel.Submit(action, authority, authority.Query().Tick(), policy); };
        const auto before = authority.Query().Revision();
        if (!event)
        {
            auto inspect = click;
            inspect.action = "player.decisions.inspect";
            inspect.widgetName = "info_icon";
            if (submit(inspect) || authority.Query().Revision() != before)
                return Fail(message, "a preview click changed authority");
        }
        auto unidentified = click;
        unidentified.hasListItemId = false;
        if (submit(unidentified) || authority.Query().Revision() != before)
            return Fail(message, "click without a list item identity changed authority");
        const auto result = submit(click);
        if (!result) return Fail(message, "submit: " + result.precondition.message + " " + result.effects.message);
        const auto committed = authority.Query().Revision();
        if (panel.Data().ResolveBool(event ? "event.open" : "item.open") || submit(click) || authority.Query().Revision() != committed)
            return Fail(message, "committed invocation stayed open or accepted a repeated click");
        return true;
    }

    bool Event(adapter::NativeInteractionPanel& panel, ReloadCheck& restored, std::string& display, std::string& message) const
    {
        const auto recipient = subjects.at("action_recipient").id, sender = subjects.at("action_source").id;
        if (recipient == sender || recipient != subjects.at("subject").id) return Fail(message, "expected GER -> ENG");
        const auto read = [recipient, sender](const runtime::KernelRuntime& current) {
            return std::make_pair(ReadObject(current, recipient, "dillen.country.political_values", "values"),
                ReadObject(current, sender, "dillen.country.political_values", "values"));
        };
        const auto before = read(authority);
        const auto* neutrality = Decimal(before.first, "neutrality");
        if (!neutrality || !Decimal(before.second, "neutrality")) return Fail(message, "opening neutrality unavailable");
        auto expected = before;
        (*expected.first)["neutrality"] = kernel::MechanismValue(*neutrality - 3.0);
        if (!Submit(panel, true, display, message)) return false;
        if (read(authority) != expected) return Fail(message, "1001 must subtract 3 from ENG neutrality only, not GER");
        restored = [read, before](const auto& current) { return read(current) == before; };
        std::cout << "ASSEMBLY_EVENT 1001 GER->ENG acknowledge neutrality=" << *neutrality << "->" << *neutrality - 3.0 << '\n';
        return true;
    }

    bool Decision(const Binding& binding, adapter::NativeInteractionPanel& panel, ReloadCheck& restored,
        std::string& display, std::string& message) const
    {
        const auto player = subjects.at("player"), world = subjects.at("world");
        const auto read = [owner = player.id](const runtime::KernelRuntime& current) {
            return std::make_pair(ReadObject(current, owner, "dillen.script.flags", "flags"),
                ReadObject(current, owner, "dillen.country.stockpiles", "amounts"));
        };
        const auto before = read(authority);
        const auto* manpower = Decimal(before.second, "manpower");
        const auto* supplies = Decimal(before.second, "supplies");
        if (!before.first || before.first->count("introduction_chi_1936") || !manpower || !supplies)
            return Fail(message, "expected opening CHI stocks and no introduction_chi_1936 flag");
        auto expected = before;
        (*expected.first)["introduction_chi_1936"] = kernel::MechanismValue(true);
        (*expected.second)["manpower"] = kernel::MechanismValue(*manpower + 1500.0);
        (*expected.second)["supplies"] = kernel::MechanismValue(*supplies + 15000.0);
        const auto prior = authority.PendingContextCalls();
        if (!Submit(panel, false, display, message)) return false;
        if (read(authority) != expected) return Fail(message, "direct decision did not commit CHI flag, manpower and supplies together");
        const auto event = kernel::StableContextProgramId("dillen.events::1000002");
        const auto calls = authority.PendingContextCalls();
        const auto call = std::find_if(calls.begin(), calls.end(), [&](const auto& candidate) {
            return candidate.program == event && std::none_of(prior.begin(), prior.end(),
                [&](const auto& old) { return old.sequence == candidate.sequence; });
        });
        const auto* program = authority.Catalog().FindContextProgram(event);
        if (calls.size() != prior.size() + 1 || call == calls.end() || !program || call->dueTick != authority.Query().Tick()
            || !call->arguments.subject || call->arguments.subject->kind != player.kind
            || call->arguments.subject->type != player.type || call->arguments.subject->id != player.id)
            return Fail(message, "expected one newly queued 1000002 for CHI at the current tick");
        const auto& roles = program->subject.roles;
        if (call->arguments.roles.size() != roles.size()) return Fail(message, "1000002 role count mismatch");
        for (const auto* name : {"action_source", "action_recipient", "world"})
        {
            const auto role = std::find_if(roles.begin(), roles.end(), [&](const auto& item) { return item.schema.name == name; });
            if (role == roles.end()) return Fail(message, std::string("1000002 has no role ") + name);
            const auto& values = call->arguments.roles[static_cast<std::size_t>(role - roles.begin())];
            const auto& owner = role->schema.name == "world" ? world : player;
            if (!values || values->size() != 1 || values->front() != kernel::MechanismReference{
                    kernel::MechanismReferenceKind::Entity, owner.type, owner.id})
                return Fail(message, std::string("1000002 incorrect role: ") + name);
        }
        const auto decision = kernel::StableContextProgramId("dillen.decisions::introduction_chi");
        if (!binding.Publish(authority, subjects, data, policy, localize, message, true)) return false;
        const auto* row = FindRow(data, "player.decisions.rows", decision, "introduction_chi");
        if (row) return Fail(message, "spent decision is still published");
        std::string issue;
        adapter::NativeInteractionPanel spent;
        if (!binding.Open(decision.value, subjects, spent, message, 0, localize)) return false;
        if (spent.Refresh(authority, policy) || spent.Data().ResolveBool("item.visible")
            || spent.Eligibility().outcome != kernel::AlgorithmSemanticPredicateOutcome::NoMatch)
            return Fail(message, "spent decision can be reopened or no longer evaluates its potential: " + spent.Message());
        if (!DecisionDirectory(issue)) display += " spent: " + issue + ";";
        restored = [this, &binding, read, before, decision, sequence = call->sequence](const auto& current) {
            runtime::PendingContextCall pending;
            std::string issue;
            if (read(current) != before || current.FindContextCall(sequence, pending)
                || !binding.Publish(current, subjects, data, policy, localize, issue, true)) return false;
            const auto* available = FindRow(data, "player.decisions.rows", decision, "introduction_chi");
            if (!available || !RowState(*available, true, true)) return false;
            if (Captions(*available, "introduction_chi_title", "introduction_chi_desc", issue) && DecisionDirectory(issue)) return true;
            std::cerr << "ASSEMBLY_DECISION_DIRECTORY_RELOAD_FAILED " << issue << '\n';
            return false;
        };
        std::cout << "ASSEMBLY_DECISION CHI introduction_chi manpower=" << *manpower << "->" << *manpower + 1500.0
            << " supplies=" << *supplies << "->" << *supplies + 15000.0 << " queued=1000002 hidden=yes\n";
        return true;
    }

    bool Published(const std::string& name, const Binding& binding, const std::string& tag,
        ReloadCheck& restored, std::string& message) const
    {
        const bool event = name == Events;
        if (!event && name != Decisions) return true;
        const auto list = event ? "event.catalog" : "player.decisions.rows";
        const auto identity = event ? "1001" : "introduction_chi";
        const auto program = kernel::StableContextProgramId(event ? "dillen.events::1001" : "dillen.decisions::introduction_chi");
        const auto* row = FindRow(data, list, program, identity);
        const bool published = event || tag == "CHI";
        if ((row != nullptr) != published || binding.ListName() != list || !authority.Catalog().FindContextProgram(program))
            return Fail(message, std::string("missing frozen/published ") + identity + " in " + list);
        std::string display, issue;
        if (row)
        {
            const auto* source = std::get_if<std::string>(row->Find("source"));
            if (!source || parser::FileCatalog::NormalizeVirtualPath(*source).rfind(
                    event ? "events/reoccupationoftherhineland.txt:" : "decisions/sf_beginning.txt:", 0) != 0)
                return Fail(message, std::string(identity) + " unexpected catalog source: " + (source ? *source : "(missing)"));
            if (!Captions(*row, event ? "EVTNAME1001" : "introduction_chi_title",
                    event ? "EVTDESC1001" : "introduction_chi_desc", issue)) display = issue + ";";
            if (event && tag == "SOV")
            {
                const auto verify = [&](const char* label, auto test) {
                    try
                    {
                        auto copy = authority.Query().ForkWorld(authority.RngSnapshot(), authority.Query().Tick());
                        runtime::KernelRuntime sandbox(copy, authority.Catalog(), runtime::WorldEventRetention::DispatchOnly);
                        const EventBranches branches{sandbox, policy, {subjects.at("world").id}, {subjects.at("subject").id}};
                        (branches.*test)();
                    }
                    catch (const std::exception& error)
                    {
                        display += std::string(" ") + label + ": " + error.what() + ";";
                    }
                };
                verify("Africa_first", &EventBranches::Italy);
                verify("203121", &EventBranches::Ultimatums);
                verify("80017", &EventBranches::Japan);
                verify("SF_Beginning", &EventBranches::OpeningIntroductions);
                verify("290000", &EventBranches::MassProduction);
            }
            if (event && tag != "ENG") return display.empty() || Fail(message, display);
        }
        const bool eligible = event || tag == "CHI";
        if (row && !RowState(*row, eligible, eligible))
        {
            const auto* reason = std::get_if<std::string>(row->Find("reason"));
            return Fail(message, std::string(identity) + " unexpected catalog visibility/eligibility: " + (reason ? *reason : "no reason"));
        }
        if (!event && tag == "CHI")
        {
            const auto* other = FindRow(data, list, kernel::StableContextProgramId("dillen.decisions::new_deal"), "new_deal");
            if (other || !authority.Catalog().FindContextProgram(kernel::StableContextProgramId("dillen.decisions::new_deal")))
                display += " new_deal must be registered but not published to CHI;";
            if (!DecisionDirectory(issue)) display += " opening: " + issue + ";";
        }
        adapter::NativeInteractionPanel panel;
        if (eligible)
        {
            auto missing = subjects;
            missing.erase(event ? "subject" : "player");
            if (binding.Open(row->id, missing, panel, message, 0, localize) && panel.Refresh(authority, policy))
                return Fail(message, std::string(identity) + " silently substituted the missing subject");
        }
        auto invocation = subjects;
        invocation.erase(event ? "player" : "subject");
        if (!binding.Open(program.value, invocation, panel, message, 0, localize)) return false;
        const bool ready = panel.Refresh(authority, policy);
        using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
        const std::string prefix = event ? "event." : "item.";
        if (ready != eligible || panel.Eligibility().outcome != (eligible ? Outcome::Match : Outcome::NoMatch)
            || panel.Data().ResolveBool(prefix + "visible") != eligible || panel.Data().ResolveBool(prefix + "ready") != eligible
            || panel.Data().ResolveBool(prefix + "interactive") != eligible || panel.Data().ResolveText(prefix + "identity") != identity)
            return Fail(message, std::string(identity) + " panel visibility/eligibility: " + panel.Message());
        if (event && !DecisionDirectory(issue, &panel.Data())) display += " directory while ENG Event 1001 is open: " + issue + ";";
        if (eligible && !(event ? Event(panel, restored, display, message) : Decision(binding, panel, restored, display, message))) return false;
        return display.empty() || Fail(message, display);
    }
};

}
