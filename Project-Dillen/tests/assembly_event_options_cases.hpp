#pragma once

#include <algorithm>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>
#include "assembly_interaction_assertions.hpp"
#include "gui_query_publisher.hpp"
#include "runtime_persistence.hpp"
#include "../lib/desktop/desktop_gui_layout.hpp"

namespace dillen::tests::assembly_interaction {

namespace event_options {

namespace layout = dillen::desktop::detail;

struct Selection
{
    gui::GuiActionContext click;
    std::string tooltip;
};

struct Scenario : EventBranches
{
    const Check& view;
    const Binding& events;
    const Binding& provinces;
    const Binding& decisions;
    adapter::GuiTextPublisher captions;
    gui::GuiDataRegistry data;
    adapter::NativeInteractionPanel panel;
    std::map<std::string, std::pair<int, int>> dimensions;

    Scenario(const Check& check, const std::map<std::string, Binding>& bindings, runtime::KernelRuntime& sandbox,
        const kernel::AlgorithmExecutionPolicy& commandPolicy)
        : EventBranches{sandbox, commandPolicy, {check.subjects.at("world").id}, Country("sov")},
          view(check), events(bindings.at(Events)), provinces(bindings.at("dillen.assembly.interactions.province_events")),
          decisions(bindings.at(Decisions)), captions(check.captions)
    {
        data.SetConditions(check.data.Conditions());
    }

    runtime::SemanticScopeSubject Subject(Entity entity) const
    {
        return {kernel::AlgorithmSemanticScopeSubjectKind::Entity, Reference(entity).type, entity.value, {}};
    }

    void Clear()
    {
        if (panel.Interaction()) panel.Project(data, true);
        panel.Close();
    }

    void Direct(const std::string& identity, Entity actor, Entity sender, Entity site = {},
        const Binding::Localize& resolver = {})
    {
        Clear();
        data.Set("session.player_tag", Field<std::string>(actor, "dillen.country.identity", "source_tag"));
        Binding::Subjects subjects{{"subject", Subject(actor)}, {"world", Subject(world)}, {"action_source", Subject(sender)}};
        if (site.value) subjects.emplace("action_province", Subject(site));
        std::string message;
        const bool opened = events.Open(events.FindIdentity(identity), events.SelectSubjects(subjects), panel, message, 0,
            resolver ? resolver : view.localize);
        Require(opened, identity + " direct open: " + message);
    }

    void Pending(const runtime::PendingContextCall& call)
    {
        Clear();
        const auto player = Field<Ref>(world, "dillen.ai.session", "player");
        data.Set("session.player_tag", Field<std::string>({player.value}, "dillen.country.identity", "source_tag"));
        std::string message;
        const bool opened = provinces.OpenPending(call, engine, panel, view.localize, message);
        Require(opened && panel.Spec().contextCallSequence == call.sequence, "addressed province open: " + message);
    }

    std::string Local(const std::string& key) const
    {
        const auto label = view.localize(key);
        Require(!label.empty() && label != key && label != "[" + key + "]", "missing event translation: " + key);
        return label;
    }

    void PublishCaptions()
    {
        captions.Publish(data, [&](std::string_view key) -> std::optional<std::string> {
            const auto translated = view.localize(key);
            if (translated == key) return std::nullopt;
            return translated;
        });
    }

    Selection Present(const std::string& identity, bool regional, std::initializer_list<const char*> names,
        std::string_view variant = {})
    {
        const auto window = regional ? "Event_Province_Window" : "EventWindow";
        const auto button = regional ? "EventPOptionButton" : "EventOptionButton";
        const auto list = regional ? "event_province_options" : "event_options";
        const auto source = regional ? "event.province_options" : "event.options";
        const bool ready = panel.Refresh(engine, policy);
        Require(ready && panel.Eligibility().outcome == Outcome::Match, identity + " eligibility: " + panel.Message());
        panel.Project(data);
        PublishCaptions();
        const auto* rows = data.FindList(source);
        Require(data.ResolveBool("event.open") && data.ResolveBool("event.interactive") && data.ResolveBool("event.eligible")
            && data.ResolveText("event.identity") == identity && data.ResolveText("event.window") == window
            && data.ResolveBool("event.context.province_id.available") == regional
            && !data.FindList(regional ? "event.options" : "event.province_options")
            && rows && !rows->empty() && rows->size() == names.size(), identity + " wrong window, scope or choice count");

        auto context = data.MakeLayoutContext();
        context.localizationResolver = view.localize;
        context.conditionEvaluator = [&](std::string_view expression) {
            for (const auto& condition : view.conditions)
                if (const auto match = condition.Evaluate(expression, data)) return *match;
            return data.EvaluateCondition(expression);
        };
        context.textureSize = [&](std::string_view sprite, int& width, int& height) {
            const auto [entry, inserted] = dimensions.try_emplace(std::string(sprite));
            if (inserted)
            {
                const auto path = view.interpreter.ResolveTexture(entry->first, "Dillen-Game/presentation");
                const auto image = presentation::LoadDds(path.string());
                if (image) entry->second = {static_cast<int>(image.width), static_cast<int>(image.height)};
            }
            width = entry->second.first;
            height = entry->second.second;
            return width > 0 && height > 0;
        };
        context.hasRootClientRect = true;
        context.rootClientRect = {0, 0, 1600, 900};
        const layout::Viewport viewport(1280, 800, context);
        const auto* active = view.interpreter.FindWindow(window, context);
        const auto* other = view.interpreter.FindWindow(regional ? "EventWindow" : "Event_Province_Window", context);
        Require(active && other && context.conditionEvaluator(active->visibleWhen) && !context.conditionEvaluator(other->visibleWhen),
            identity + " event windows not mutually exclusive");
        Require(variant.empty() || active->layoutVariant == variant, identity + " wrong template: " + active->layoutVariant);
        const auto* step = view.interpreter.FindPosition(regional ? "event_province_option_offset"
            : active->layoutVariant + "::event_option_offset");
        layout::WindowState state;
        Require(step && state.runtime.Bind(view.interpreter, window), identity + " missing option offset or window");
        layout::WindowFrame frame;
        frame.state = &state;
        frame.LayoutWindow(context, viewport);
        const auto root = view.interpreter.ResolveRootRect(window, context);
        Selection selected;
        for (std::size_t index = 0; index < names.size(); ++index)
        {
            const auto& row = rows->items[index];
            const std::string key = names.begin()[index];
            const auto* label = std::get_if<std::string>(row.Find("fields.name"));
            const auto* eligible = std::get_if<bool>(row.Find("eligible"));
            const auto found = std::find_if(frame.pixels.begin(), frame.pixels.end(), [&](const auto& widget) {
                return widget.definition->name == button && widget.listName == list && widget.listIndex == static_cast<int>(index);
            });
            Require(label && *label == key && eligible && *eligible && row.id && found != frame.pixels.end()
                && found->enabled && found->listItemId == row.id && found->definition->actions.onClick == "event.choose",
                key + " wrong source order, eligibility or row identity");
            const auto& caption = frame.captions.at(found->order);
            const auto* tip = std::get_if<std::string>(row.Find("effect_tip"));
            Require(caption.text.text == Local(key) && tip && !tip->empty() && caption.tooltip == *tip
                && tip->find('$') == std::string::npos, key + " missing or unresolved label/tooltip");
            const auto& rect = found->rect;
            const int top = root.y + root.height - static_cast<int>(names.size() + 1 - index) * step->y;
            const int mouseX = rect.x + rect.width / 2;
            const int mouseY = rect.y + rect.height / 2;
            Require(rect.x == viewport.Pixel(root.x + step->x) && rect.y == viewport.Pixel(top)
                && layout::FrontControl(frame, mouseX, mouseY) == &*found && frame.TooltipAt(mouseX, mouseY) == &*found,
                key + " wrong bottom anchor or hover/click target");
            if (index + 1 != names.size()) continue;
            const int bottom = rect.y + rect.height - 1;
            gui::GuiEventRouter router;
            router.ProcessPress(frame.pixels, frame.input, mouseX, bottom);
            const auto released = router.ProcessRelease(frame.pixels, frame.input, mouseX, bottom);
            gui::GuiLuaActionBridge bridge;
            bridge.SetFallbackInvoker([&](const auto& action) {
                if (action.phase != "click") return false;
                selected.click = action;
                return true;
            });
            const auto& click = selected.click;
            Require(bridge.DispatchEvents(window, released, mouseX, bottom) == 1 && click.action == "event.choose"
                && click.widgetName == button && click.listName == list && click.listIndex == static_cast<int>(index)
                && click.hasListItemId && click.listItemId == row.id, key + " last pixel did not select the last option");
            selected.tooltip = caption.tooltip;
        }
        return selected;
    }

    void Commit(const Selection& selection)
    {
        const auto result = panel.Submit(selection.click, engine, engine.Query().Tick(), policy);
        Require(static_cast<bool>(result), "event submit: " + result.precondition.message + " " + result.effects.message);
        const auto revision = engine.Query().Revision();
        Require(!panel.Data().ResolveBool("event.open") && !panel.Submit(selection.click, engine, engine.Query().Tick(), policy)
            && engine.Query().Revision() == revision, "closed event accepted another answer");
    }

    void SwitchScopes()
    {
        const auto site = Province(1982);
        const auto compare = [&](const char* identity, const char* label, Entity actor, Entity sender,
            const char* variant, const char* expected) {
            Direct(identity, actor, sender);
            const auto country = Present(identity, false, {label}, variant);
            Direct(identity, actor, sender, site);
            const auto regional = Present(identity, true, {label});
            const auto origin = Field<std::string>(sender, "dillen.country.identity", "source_tag");
            Require(data.ResolveText("event.context.province_id") == "1982" && data.ResolveText("event.context.from") == origin
                && country.tooltip == regional.tooltip && regional.tooltip.find(Local(expected)) != std::string::npos,
                std::string(identity) + " lost effect scope when using the province window");
        };
        compare("2007", "EVTOPTA2007", Country("spr"), Country("fra"), "temp_normal", "TRIGGER_CAPITAL");
        const auto sender = Country("cxb");
        compare("1000158", "Event1000158option", Country("chc"), sender, "temp_chc", "CXB");
        const auto* inherited = data.FindList("event.province_options");
        const auto* inheritedTip = inherited && !inherited->empty()
            ? std::get_if<std::string>(inherited->items.front().Find("effect_tip")) : nullptr;
        const auto recipient = Local(data.ResolveText("event.context.from"));
        const auto answerer = Local(data.ResolveText("event.context.answering"));
        Require(inheritedTip && recipient != answerer
            && inheritedTip->find(recipient + Filled("INHERIT", {{"$WHO$", answerer}})) != std::string::npos,
            "FROM and THIS must identify distinct countries");
        Direct("1000164", Country("chi"), Country("jap"));
        const auto china = Present("1000164", false, {"Event1000164option1", "Event1000164option2"}, "temp_chi");
        Require(china.tooltip.find(Local("CHI")) != std::string::npos, "1000164 wrong last war target");
        Direct("2703", Country("jap"), Country("sia"));
        const auto japan = Present("2703", false, {"EVTOPTA2703", "EVTOPTB2703"}, "temp_jap");
        Require(japan.tooltip.find(Local("SIA")) != std::string::npos, "2703 wrong last relation target");
        SourceTips(sender, site);
        OfficerTips(sender);
    }

    std::string Filled(const std::string& key,
        std::initializer_list<std::pair<std::string, std::string>> values) const
    {
        auto text = Local(key);
        for (const auto& [token, value] : values)
        {
            const auto offset = text.find(token);
            Require(offset != std::string::npos, key + " missing token " + token);
            text.replace(offset, token.size(), value);
        }
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
        return text;
    }

    static std::string Scalar(const syntax::Entry& entry)
    {
        if (!entry.value || entry.value->kind != syntax::NodeKind::Scalar) return {};
        const auto& scalar = entry.value->scalar;
        return scalar.kind == syntax::TokenKind::QuotedString ? syntax::DecodeQuotedString(scalar.text) : std::string(scalar.text);
    }

    void SourceTips(Entity sender, Entity site)
    {
        const Binding::Localize desktop = [&](std::string_view key) {
            const auto translated = view.localize(key);
            return translated == key ? std::string{} : translated;
        };
        const auto tag = Field<std::string>(sender, "dillen.country.identity", "source_tag");
        const auto* catalog = view.data.FindList(events.ListName());
        Require(catalog, "missing event catalog for source checks");
        bool gain = false, loss = false, oob = false;
        adapter::NativeInteractionPanel candidate;
        for (const auto& event : catalog->items)
        {
            if (gain && loss && oob) break;
            std::string message;
            if (!events.Open(event.id, view.subjects, candidate, message)) continue;
            const auto* native = candidate.Interaction();
            if (!native || native->choices.size() != 1) continue;
            const auto& identity = native->identity;
            const auto* options = candidate.Data().FindList(events.Spec().choiceListSource);
            Require(options && options->size() == 1, identity + " missing bound option");
            const auto& row = options->items.front();
            if (!oob)
                for (const auto& field : native->choices.front().fields)
                {
                    if (!field.entry || !field.entry->key || field.entry->key->text != "load_oob") continue;
                    const auto path = Scalar(*field.entry);
                    if (path.empty() || !desktop(path).empty()) continue;
                    Direct(identity, soviet, sender, {}, desktop);
                    const auto& projections = panel.Spec().choiceText.at(0);
                    const auto effects = projections.find("projected.effects");
                    Require(effects != projections.end() && effects->second.find(path) != std::string::npos,
                        identity + " dropped the untranslated OOB path");
                    oob = true;
                    break;
                }
            const auto* target = std::get_if<std::string>(row.Find("projected.relation_target"));
            const auto* delta = std::get_if<std::string>(row.Find("projected.relation_delta"));
            const auto* label = std::get_if<std::string>(row.Find("fields.name"));
            if (!target || *target != "FROM" || !delta || delta->empty() || !label) continue;
            const auto line = Filled("RELATION_CHANGE_SHORT", {{"$PASSIVE$", Local(tag)}, {"$MUCH$", *delta}});
            Direct(identity, soviet, sender, {}, desktop);
            const auto country = Present(identity, false, {label->c_str()});
            Direct(identity, soviet, sender, site);
            const auto regional = Present(identity, true, {label->c_str()});
            const auto offset = country.tooltip.find(line);
            Require(offset != std::string::npos && country.tooltip.find(line, offset + line.size()) == std::string::npos
                && regional.tooltip == country.tooltip && data.ResolveText("event.context.from") == tag
                && country.tooltip.find("FROM") == std::string::npos, identity + " wrong relation source");
            if (delta->front() == '-') loss = true;
            else gain = true;
        }
        Require(gain && loss && oob, "missing source relation or untranslated OOB coverage");
    }

    void OfficerTips(Entity country)
    {
        Clear();
        if (!Field<bool>(country, "dillen.country.lifecycle", "active"))
            Set(country, "dillen.country.lifecycle", "active", Value(true));
        const auto tag = Field<std::string>(country, "dillen.country.identity", "source_tag");
        const auto actor = Subject(country);
        const Binding::Subjects subjects{{"player", actor}, {"subject", actor}, {"world", Subject(world)}};
        data.Set("session.player_tag", tag);
        std::string message;
        const bool published = decisions.Publish(engine, subjects, data, view.policy, view.localize, message);
        Require(published, tag + " decision directory: " + message);
        PublishCaptions();
        const auto* rows = data.FindList(decisions.ListName());
        Require(rows, "missing decision directory");
        for (const auto& row : rows->items)
        {
            if (!decisions.Open(row.id, subjects, panel, message)) continue;
            for (const auto& field : panel.Interaction()->fields)
            {
                if (!field.entry || !field.entry->key || field.entry->key->text != "effect" || !field.entry->value) continue;
                for (const auto& entry : field.entry->value->entries)
                {
                    if (!entry.key || entry.key->text != "officers") continue;
                    const auto amount = Scalar(entry);
                    const auto key = !amount.empty() && amount.front() == '-' ? "REMOVE_OFFICERS_EFFECT" : "ADD_OFFICERS_EFFECT";
                    const auto* effects = std::get_if<std::string>(row.Find("effect_tip"));
                    Require(effects && effects->find(Filled(key, {{"$COUNTRY$", Local(tag)}, {"$VALUE$", amount}}))
                        != std::string::npos, "missing scripted officer pool effect");
                    return;
                }
            }
        }
        Require(false, "missing officer pool source case");
    }

    void LiveDecisionDirectory()
    {
        const auto player = Country("chi");
        const auto peer = Country("jap");
        const auto actor = Subject(player);
        const Binding::Subjects subjects{{"player", actor}, {"subject", actor}, {"world", Subject(world)}};
        const auto* name = "dillen.decisions::Chinese_Defence";
        const auto program = kernel::StableContextProgramId(name);
        data.Set("session.player_tag", Field<std::string>(player, "dillen.country.identity", "source_tag"));
        const auto check = [&](bool visible, bool allowed) {
            std::string message;
            const auto published = decisions.Publish(engine, subjects, data, view.policy, view.localize, message, true);
            Require(published, "live decision directory: " + message);
            const auto* row = FindRow(data, decisions.ListName().c_str(), program, "Chinese_Defence");
            Require(bool(row) == visible, "decision directory did not follow potential");
            if (row)
            {
                const auto* eligible = std::get_if<bool>(row->Find("eligible"));
                Require(eligible && *eligible == allowed && decisions.CanSubmit(*row) == allowed,
                    "visible decision did not follow allow");
            }
            Expect(name, player, visible, "potential");
            Expect(name, player, allowed, "allow");
            Expect(name, player, visible && allowed);
            if (visible && allowed) return;
            const auto revision = engine.Query().Revision();
            const auto rejected = engine.ApplyContextProgram(program, std::nullopt, Arguments(program, player),
                engine.Query().Tick(), policy);
            Require(!rejected && engine.Query().Revision() == revision, "hidden or locked decision applied effects");
        };
        const auto civilWar = [&](bool visible, bool allowed) {
            const auto* key = "dillen.decisions::China_CivilWar3";
            const auto civilProgram = kernel::StableContextProgramId(key);
            std::string message;
            Require(decisions.Publish(engine, subjects, data, view.policy, view.localize, message, true),
                "civil-war directory: " + message);
            const auto* row = FindRow(data, decisions.ListName().c_str(), civilProgram, "China_CivilWar3");
            Require(bool(row) == visible && (!row || decisions.CanSubmit(*row) == allowed),
                "civil-war directory did not follow potential and allow");
            Expect(key, player, visible, "potential");
            Expect(key, player, allowed, "allow");
            Expect(key, player, visible && allowed);
            if (visible && allowed) return;
            const auto revision = engine.Query().Revision();
            const auto rejected = engine.ApplyContextProgram(civilProgram, std::nullopt, Arguments(civilProgram, player),
                engine.Query().Tick(), policy);
            Require(!rejected && engine.Query().Revision() == revision, "hidden or locked civil-war decision applied effects");
        };
        const auto initialFlags = Field<Object>(world, "dillen.script.flags", "flags");
        civilWar(false, true);
        Flags(world, {"China_CivilWar"});
        civilWar(true, true);
        const auto campaign = Field<Object>(world, "dillen.script.flags", "flags");
        Flags(world, {"China_CivilWar3"});
        civilWar(true, false);
        Set(world, "dillen.script.flags", "flags", Value(campaign));
        const auto origin = Field<std::int64_t>(world, "dillen.world.clock", "origin_units");
        const auto start = Field<std::int64_t>(world, "dillen.world.clock", "origin_tick");
        Set(world, "dillen.world.clock", "origin_tick", Value(static_cast<std::int64_t>(engine.Query().Tick())));
        constexpr std::int64_t january1947 = (1947 - 1) * 365 * 24;
        Set(world, "dillen.world.clock", "origin_units", Value(january1947 - 1));
        civilWar(true, true);
        Set(world, "dillen.world.clock", "origin_units", Value(january1947));
        civilWar(true, false);
        Set(world, "dillen.world.clock", "origin_units", Value(origin));
        Set(world, "dillen.world.clock", "origin_tick", Value(start));
        Set(world, "dillen.script.flags", "flags", Value(initialFlags));
        check(false, false);
        Control(5018, peer);
        Control(4979, peer);
        check(true, false);
        const auto flags = Field<Object>(player, "dillen.script.flags", "flags");
        Flags(player, {"CHI_Passive_defense"});
        check(true, true);
        Set(player, "dillen.script.flags", "flags", Value(flags));
        check(true, false);
        Flags(player, {"CHI_Passive_defense", "Chinese_Defence"});
        check(false, true);
        std::cout << "ASSEMBLY_DECISION_LIVE hidden=2 locked=2 ready=1 rejected=4 civil_war=stage_hidden,ready,adopted_locked,1946_ready,1947_locked\n";
    }

    void DecisionTips()
    {
        const auto* rows = view.data.FindList(decisions.ListName());
        Require(rows, "missing decision rows");
        data.SetList(decisions.ListName(), *rows);
        PublishCaptions();
        const auto& prepared = decisions.Spec().contextPlan;
        Require(decisions.Spec().contextQueries && prepared, "decision context was not prepared at bind time");
        auto publisher = *prepared;
        const auto resolve = [&](Entity country, double number) {
            gui::GuiDataRegistry context;
            publisher.Publish(engine.Query(), engine.Catalog(), {{decisions.SubjectName(), {kernel::QuerySubjectKind::Entity, country.value}}},
                context, view.policy, {{"minister_alive", Value(number)}});
            const auto& result = publisher.Results().at("item.context.minister_name");
            Require(result || result.status == runtime::QueryEvaluationStatus::Empty, "minister query: " + result.message);
            return result ? context.ResolveText("item.context.minister_name") : std::string{};
        };
        const auto& entities = engine.Query().Entities();
        std::map<std::string, Entity> countries;
        for (const auto country : entities.FindByType(kernel::StableEntityTypeId("dillen.country")))
            countries.emplace(Field<std::string>(country, "dillen.country.identity", "source_tag"), country);
        const auto& people = entities.FindByType(kernel::StableEntityTypeId("dillen.person"));
        bool collision = false;
        for (const auto person : people)
        {
            const auto profiles = Field<Object>(person, "dillen.person.identity", "profiles");
            if (profiles.size() < 2) continue;
            const auto number = Field<std::int64_t>(person, "dillen.person.identity", "source_id");
            std::string first;
            for (const auto& [tag, value] : profiles)
            {
                const auto country = countries.find(tag);
                if (country == countries.end()) continue;
                const auto& profile = std::get<Object>(value.data);
                const auto& name = std::get<std::string>(profile.at("name").data);
                Require(!name.empty() && resolve(country->second, static_cast<double>(number)) == name,
                    "minister name did not follow the deciding country's profile");
                if (first.empty()) first = name;
                else if (first != name) collision = true;
            }
            if (collision)
            {
                const auto& fallback = std::get<Object>(profiles.at("fallback").data);
                const auto& name = std::get<std::string>(fallback.at("name").data);
                const auto other = std::find_if(countries.begin(), countries.end(), [&](const auto& entry) {
                    return !profiles.get(entry.first);
                });
                Require(other != countries.end() && !name.empty() && resolve(other->second, static_cast<double>(number)) == name,
                    "minister lookup skipped the registered fallback profile");
                break;
            }
        }
        Require(collision, "missing distinct country profiles for the same minister number");
        const Entity player{view.subjects.at("player").id};
        bool found = false;
        for (const auto& row : data.FindList(decisions.ListName())->items)
        {
            const auto* number = std::get_if<double>(row.Find("projected.minister_alive"));
            const auto* requirement = std::get_if<std::string>(row.Find("minister_requirement"));
            if (!number)
            {
                const auto* available = std::get_if<bool>(row.Find("minister_requirement.available"));
                Require(!available || !*available, "unrelated decision gained a minister condition");
                continue;
            }
            const auto name = resolve(player, *number);
            const auto* projected = std::get_if<std::string>(row.Find("item.context.minister_name"));
            const auto* tip = std::get_if<std::string>(row.Find("allow_tip"));
            const auto* details = std::get_if<std::string>(row.Find("allow_details"));
            Require(projected && !name.empty() && *projected == name,
                "decision directory did not publish item.context.minister_name for projected.minister_alive");
            Require(requirement && tip
                && tip->find(Filled("MINISTER_ALIVE_TRIGGER", {{"$NAME$", name}})) != std::string::npos
                && (!details || tip->find(*details) != std::string::npos), "decision lost the minister name or other requirements");
            Require(resolve(player, *number + 0.5).empty(), "fractional input borrowed a minister name");
            found = true;
        }
        Require(found, "missing minister_alive source case");
    }

    void CountryChoices()
    {
        const auto germany = Country("ger");
        Direct("1501", soviet, germany);
        const auto proposal = Present("1501", false, {"EVTOPTA1501", "EVTOPTB1501", "EVTOPTC1501"});
        Require(proposal.tooltip.find(Local("EVTNAME1504")) != std::string::npos, "1501 last tooltip points at the wrong event");
        Direct("2104", soviet, germany);
        Require(!panel.Refresh(engine, policy) && panel.Eligibility().outcome == Outcome::NoMatch
            && !panel.Data().ResolveBool("event.open") && !panel.Data().ResolveBool("event.interactive"),
            "2104 opened before war");
        const auto definition = kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.war"), "dillen.war.runtime");
        const auto sequence = kernel::StableComponentTypeId("dillen.world.instance_sequence");
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(sequence, 1, "next");
        const auto ordinal = Field<std::int64_t>(world, "dillen.world.instance_sequence", "next") + 1;
        const auto war = kernel::StableEntityId(definition, static_cast<std::uint64_t>(ordinal));
        Require(slot && engine.ApplyImmediate(kernel::WorldTransaction{{
            Command::SetComponentField(world, sequence, *slot, Value(ordinal)),
            Command::InstantiateEntity(definition, static_cast<std::uint64_t>(ordinal)),
            Command::AddRelation(kernel::StableRelationTypeId("dillen.war.attacker"), war, germany),
            Command::AddRelation(kernel::StableRelationTypeId("dillen.war.defender"), war, soviet)}}, engine.Query().Tick()),
            "2104 war fixture failed");

        const auto industry = [&] {
            return Field<Value::Object>(Province(8594), "dillen.map.buildings", "levels").at("industry");
        };
        const auto before = std::get<std::int64_t>(industry().data);
        const std::initializer_list<const char*> options{"EVTOPTA2104", "EVTOPTB2104", "EVTOPTC2104", "EVTOPTD2104"};
        const auto choice = Present("2104", false, options);
        Require(choice.tooltip.find(Local("PROV8594")) != std::string::npos, "2104 last tooltip lacks its Novosibirsk effect");
        const auto flags = Field<Value::Object>(soviet, "dillen.script.flags", "flags");
        Flags(soviet, {"Soviet_industry"});
        const auto revision = engine.Query().Revision();
        const auto rejected = panel.Submit(choice.click, engine, engine.Query().Tick(), policy);
        Require(rejected.status == runtime::SemanticTransactionStatus::PreconditionRejected
            && engine.Query().Revision() == revision && !panel.Data().ResolveBool("event.open"), "2104 trusted stale eligibility");
        Set(soviet, "dillen.script.flags", "flags", Value(flags));
        Direct("2104", soviet, germany);
        Commit(Present("2104", false, options));
        Require(industry() == Value(before + 4) && Field<Value::Object>(soviet, "dillen.script.flags", "flags").count("Soviet_industry"),
            "2104 did not apply the fourth option");
    }

    runtime::PendingContextCall Deliver(const char* identity, Entity recipient)
    {
        const auto route = kernel::StableContextProgramId("dillen.events.actions::deliver_province");
        const auto* program = engine.Catalog().FindContextProgram(route);
        Require(program != nullptr, "missing province delivery");
        runtime::SemanticEffectArguments args;
        args.subject = Subject(Province(1982));
        for (const auto& role : program->subject.roles)
        {
            std::vector<Ref> members;
            if (role.schema.name == "world") members.push_back(Reference(world));
            if (role.schema.name == "source") members.push_back(Reference(Country("ger")));
            if (role.schema.name == "recipient" && recipient.value) members.push_back(Reference(recipient));
            args.roles.emplace_back(std::move(members));
        }
        args.inputs.emplace("event_id", Value(identity));
        const auto result = engine.ApplyContextProgram(route, std::nullopt, args, engine.Query().Tick(), policy);
        Require(static_cast<bool>(result), std::string(identity) + " delivery: " + result.precondition.message + result.effects.message);
        const auto id = kernel::StableContextProgramId(std::string("dillen.events::") + identity);
        const auto calls = engine.PendingContextCalls();
        const auto match = [&](const auto& call) { return call.program == id; };
        const auto found = std::find_if(calls.begin(), calls.end(), match);
        Require(found != calls.end() && std::count_if(calls.begin(), calls.end(), match) == 1 && found->admitted
            && provinces.AcceptsPending(*found, engine), std::string(identity) + " not admitted for player");
        return *found;
    }

    void PendingReload()
    {
        const auto player = Country("pol");
        runtime::SemanticEffectArguments start;
        start.subject = Subject(world);
        start.roles.emplace_back(std::vector<Ref>{Reference(player)});
        const auto initialized = engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.ai.session::initialize"),
            std::nullopt, start, engine.Query().Tick(), policy);
        Require(initialized && Field<Ref>(world, "dillen.ai.session", "player") == Reference(player),
            "event player initialization: " + initialized.precondition.message + initialized.effects.message);
        auto losses = Field<Value::Object>(world, "dillen.script.variables", "variables");
        losses["last_battle_winner_losses"] = Value(1001.8);
        losses["last_battle_loser_losses"] = Value(77.9);
        Set(world, "dillen.script.variables", "variables", Value(std::move(losses)));
        const auto won = Deliver("600", player);
        const auto lost = Deliver("700", {});
        Pending(won);
        const auto before = Present("600", true, {"EVTOPTA600", "EVTOPTB600"});
        Require(!Field<Value::Object>(player, "dillen.country.modifiers", "timed").count("battle_won"),
            "600 fixture already has the second reward");
        const auto subtitle = data.ResolveText("event.rendered_subtitle");
        Require(subtitle.find("1001") != std::string::npos && subtitle.find("77") != std::string::npos
            && data.ResolveText("event.context.country") == "POL" && data.ResolveText("event.context.from") == "GER"
            && before.tooltip.find(Local("battle_won")) != std::string::npos, "600 scope, losses or last tooltip");

        const persistence::RuntimePersistenceService storage;
        std::vector<std::uint8_t> saved;
        Require(static_cast<bool>(storage.Save(engine, saved)), "600 pending save");
        Commit(before);
        runtime::PendingContextCall current;
        Require(!engine.FindContextCall(won.sequence, current) && engine.FindContextCall(lost.sequence, current),
            "600 consumed the wrong pending call");
        Clear();
        Require(storage.Load(engine, saved) && engine.FindContextCall(won.sequence, current) && current.admitted
            && current.program == won.program && current.dueTick == won.dueTick && current.arguments.roles == won.arguments.roles,
            "600 pending reload lost sequence, admission or roles");
        Pending(current);
        const auto after = Present("600", true, {"EVTOPTA600", "EVTOPTB600"});
        const auto revision = engine.Query().Revision();
        Require(after.tooltip == before.tooltip && data.ResolveText("event.rendered_subtitle") == subtitle
            && after.click.listItemId != before.click.listItemId && !panel.Submit(before.click, engine, engine.Query().Tick(), policy)
            && engine.Query().Revision() == revision && engine.FindContextCall(won.sequence, current), "600 accepted pre-load click");
        auto updated = Field<Value::Object>(world, "dillen.script.variables", "variables");
        updated["last_battle_winner_losses"] = Value(0.0);
        Set(world, "dillen.script.variables", "variables", Value(std::move(updated)));
        Commit(after);
        const auto modifiers = Field<Value::Object>(player, "dillen.country.modifiers", "timed");
        Require(modifiers.count("battle_won") && !modifiers.count("bzura_battle_won")
            && !engine.FindContextCall(won.sequence, current) && engine.FindContextCall(lost.sequence, current),
            "600 did not commit only the second choice after reload");

        const auto owns = kernel::StableRelationTypeId("dillen.country.owns_region");
        const auto site = Province(1982);
        Require(static_cast<bool>(engine.ApplyImmediate(kernel::WorldTransaction{{
            Command::RemoveRelation(kernel::StableRelationId(owns, player, site)),
            Command::AddRelation(owns, Country("ger"), site)}}, engine.Query().Tick())), "700 ownership transfer");
        Pending(current);
        const auto transferred = Present("700", true, {"EVTOPTA700", "EVTOPTB700"});
        Require(data.ResolveText("event.context.owner") == "GER" && data.ResolveText("event.context.answering") == "POL"
            && !data.ResolveBool("event.context.country.available") && transferred.tooltip.find(Local("POL")) != std::string::npos
            && transferred.tooltip.find(Local("GER")) == std::string::npos, "700 replaced the original answerer with the current owner");
        Set(world, "dillen.ai.session", "player", Value(Reference(Country("ger"))));
        const auto changed = engine.Query().Revision();
        Require(!provinces.AcceptsPending(current, engine)
            && !panel.Submit(transferred.click, engine, engine.Query().Tick(), policy)
            && engine.Query().Revision() == changed && engine.FindContextCall(lost.sequence, current)
            && !panel.Data().ResolveBool("event.open"), "700 allowed the new owner to answer");
    }
};

}

inline bool CheckEventOptions(const Check& check, const std::map<std::string, Binding>& bindings,
    const kernel::AlgorithmExecutionPolicy& commandPolicy, std::string& message)
{
    try
    {
        const auto& authority = check.authority;
        using Cases = event_options::Scenario;
        for (const auto run : {&Cases::SwitchScopes, &Cases::LiveDecisionDirectory, &Cases::DecisionTips,
                 &Cases::CountryChoices, &Cases::PendingReload})
        {
            auto copy = authority.Query().ForkWorld(authority.RngSnapshot(), authority.Query().Tick());
            runtime::KernelRuntime sandbox(copy, authority.Catalog(), runtime::WorldEventRetention::DispatchOnly);
            Cases scenario(check, bindings, sandbox, commandPolicy);
            (scenario.*run)();
        }
        return true;
    }
    catch (const std::exception& error)
    {
        return Fail(message, std::string("event options: ") + error.what());
    }
}

}
