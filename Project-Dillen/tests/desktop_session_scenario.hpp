#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "declared_session.hpp"
#include "desktop_gui.hpp"
#include "desktop_mission_cases.hpp"
#include "desktop_model.hpp"
#include "desktop_profile.hpp"
#include "dillen_gui_session.hpp"
#include "execution_profile.hpp"
#include "file_catalog.hpp"
#include "fixed_point.hpp"
#include "gui_data.hpp"
#include "initialization_test_setting.hpp"
#include "native_interaction_panel.hpp"
#include "native_source_layout.hpp"
#include "package_content_digest.hpp"

namespace dillen::tests::desktop_scenario {

namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

inline bool SmokeOption(const char* name)
{
#ifdef _MSC_VER
    std::size_t length = 0;
    return getenv_s(&length, nullptr, 0, name) == 0 && length > 1;
#else
    const auto* value = std::getenv(name);
    return value && *value;
#endif
}

inline bool SecondBookmark()
{
    return SmokeOption("DILLEN_SMOKE_1936");
}

inline void Require(bool condition, const std::string& reason)
{
    if (!condition) throw std::runtime_error(reason);
}

inline fs::path NewSaveRoot(const fs::path& parent)
{
    const auto stamp = std::to_string(Clock::now().time_since_epoch().count());
    for (unsigned attempt = 0; attempt < 100; ++attempt)
    {
        const auto root = parent / ("dillen-desktop-smoke-" + stamp + "-" + std::to_string(attempt));
        if (fs::create_directory(root)) return root;
    }
    throw std::runtime_error("could not reserve a new save directory under " + parent.string());
}

inline void CheckDesktopProfile(const fs::path& sessionFile)
{
    using Asset = presentation_contract::PresentationAsset;
    Asset view;
    const std::map<std::string, std::string> routes{{"secondary_action", "plain"}, {"secondary_group_action", "batch"},
        {"secondary_ctrl_action", "alt"}, {"secondary_shift_action", "extend"}};
    const auto route = [&](bool group, std::uint32_t flags) { return routes.at(map_native::SecondaryActionKey(routes, group, flags)); };
    Require(route(false, 0) == "plain" && route(false, DILLEN_POINTER_SHIFT) == "extend"
        && route(true, DILLEN_POINTER_SHIFT) == "batch" && route(false, DILLEN_POINTER_MODIFIERS) == "alt"
        && route(true, DILLEN_POINTER_CONTROL) == "alt", "secondary map action modifier precedence");
    view.kind = "desktop_view";
    view.canonicalName = "probe.desktop";
    view.properties = {{"title", "Probe"}, {"width", "640"}, {"height", "480"},
                       {"content_root", "."}, {"save_directory", "slots"}};
    view.content = {{"window", {}, true, {{"name", "example", false, {}, {}}}, {}},
                    {"key", {}, true, {{"code", "44", false, {}, {}}, {"action", "example.action", false, {}, {}}}, {}}};
    desktop::DesktopProfile profile;
    std::string message;
    if (!profile.Bind({view}, sessionFile, message)) throw std::runtime_error("valid desktop_view: " + message);
    Require(profile.windows.size() == 1 && profile.windows.front().name == "example" && profile.keys.size() == 1
                && profile.keys.front().code == 44 && profile.width == 640 && profile.height == 480
                && profile.saveRoot == fs::canonical(sessionFile.parent_path()) / "slots",
            "desktop_view did not preserve the declared window, key, dimensions or save root");
    const auto reject = [&](const std::vector<Asset>& assets, const char* reason, const char* diagnostic) {
        message.clear();
        if (profile.Bind(assets, sessionFile, message) || message.find(diagnostic) == std::string::npos)
            throw std::runtime_error(std::string("desktop_view did not diagnose ") + reason + ": " + message);
    };
    auto invalid = view;
    invalid.canonicalName = "probe.second";
    reject({view, invalid}, "duplicate profiles", "desktop_view");
    invalid = view;
    invalid.properties["save_directory"] = "slots/../../outside";
    reject({invalid}, "escaping save directory", "save_directory");
    invalid.properties["save_directory"] = sessionFile.parent_path().generic_string();
    reject({invalid}, "absolute save directory", "save_directory");
    invalid = view;
    invalid.content.back().children.front().value = "44x";
    reject({invalid}, "malformed scancode", "scancode");
    invalid.content.back().children.front().value = "512";
    reject({invalid}, "out-of-range scancode", "scancode");
    invalid = view;
    invalid.content.erase(invalid.content.begin());
    reject({invalid}, "missing window", "window");
    invalid = view;
    invalid.content.front().children.clear();
    reject({invalid}, "unnamed window", "window");
    invalid = view;
    invalid.content.front().key = "windwo";
    reject({invalid}, "misspelled window entry", "windwo");
    invalid = view;
    invalid.properties["refresh_retry_action"] = "probe.retry";
    reject({invalid}, "retry without status target", "refresh_retry_action requires status_target");
    invalid = view;
    invalid.properties["refresh_recovery_action"] = "probe.recover";
    reject({invalid}, "recovery without retry", "refresh_recovery_action requires refresh_retry_action");
    invalid.properties["status_target"] = "probe.status";
    reject({invalid}, "recovery and status target without retry", "refresh_recovery_action requires refresh_retry_action");
    invalid.properties["refresh_retry_action"] = "probe.retry";
    invalid.properties.erase("status_target");
    reject({invalid}, "recovery and retry without status target", "refresh_retry_action requires status_target");
    auto recovery = view;
    recovery.properties["status_target"] = "probe.status";
    recovery.properties["refresh_retry_action"] = "probe.retry";
    if (!profile.Bind({recovery}, sessionFile, message)) throw std::runtime_error("valid desktop retry: " + message);
    Require(profile.statusTarget == "probe.status" && profile.retryAction == "probe.retry" && profile.recoveryAction.empty(),
            "desktop_view did not preserve retry without an optional recovery action");
    recovery.properties["refresh_recovery_action"] = "probe.recover";
    if (!profile.Bind({recovery}, sessionFile, message)) throw std::runtime_error("valid desktop recovery: " + message);
    Require(profile.statusTarget == "probe.status" && profile.retryAction == "probe.retry" && profile.recoveryAction == "probe.recover",
            "desktop_view did not preserve the status, retry and recovery declarations");
    std::cout << "desktop session: desktop_view binding cases passed" << std::endl;
}

inline void OpenSession(host::DeclaredSession& declared, map_native::GuiSession& gui,
                        const fs::path& sessionFile, fs::path& saveRoot)
{
    host::StandaloneSessionReport report;
    const auto fail = [&](const char* operation) {
        std::string message = report.message;
        for (const auto& diagnostic : report.diagnostics) message += "\n" + diagnostic;
        throw std::runtime_error(std::string(operation) + ": " + message);
    };
    if (!declared.Prepare(sessionFile, report)) fail("DeclaredSession::Prepare");
    desktop::DesktopProfile profile;
    std::string message;
    if (!profile.Bind(declared.PresentationAssets(), sessionFile, message))
        throw std::runtime_error("DesktopProfile::Bind: " + message);
    std::optional<parser::NativeStateDate> date;
    if (!profile.initialDate.empty())
    {
        Require(parser::ParseNativeStateDate(profile.initialDate, date.emplace()),
                "invalid declared initial_date: " + profile.initialDate);
    }
    if (!declared.Select(date, report)) fail("DeclaredSession::Select");

    saveRoot = NewSaveRoot(fs::canonical(fs::temp_directory_path()));
    auto assets = declared.PresentationAssets();
    for (auto& asset : assets)
    {
        auto directory = fs::path(asset.source.physicalDirectory);
        const auto payload = fs::u8path(asset.assetPath);
        if (directory.is_relative() && (directory.empty() || fs::is_regular_file(profile.contentRoot / directory / payload)
                                         || !fs::is_regular_file(directory / payload)))
            directory = profile.contentRoot / directory;
        asset.source.physicalDirectory = fs::absolute(directory).lexically_normal().string();
        asset.assetPath = payload.string();
    }
    gui.Open(declared, assets, sessionFile, profile.contentRoot, saveRoot);
    Require(gui.Available(), gui.Status());
    Require(gui.Profile().contentRoot == profile.contentRoot && gui.Profile().saveRoot == saveRoot,
            "native GUI did not preserve the content root and isolated save root");
}

inline void CheckPolicyExports(const kernel::FrozenRuntimeCatalog& catalog)
{
    using Value = kernel::MechanismValue;
    using Kind = kernel::MechanismValueKind;
    const auto* policies = catalog.Scripts();
    Require(policies != nullptr, "native script cache is not prepared");
    const auto integer = [](std::int64_t number) { return Value(number); };
    const auto allow = [](std::size_t) { return true; };
    const auto call = [&](const char* entry, const Value& args, Kind kind) {
        std::string message;
        Value result;
        const auto success = policies->Invoke(entry, args, kind, allow, result, message);
        Require(success, std::string(entry) + ": " + message);
        return result;
    };
    const auto missing = call("lua_missing_modules", Value(Value::Object{}), Kind::List);
    const Value features(Value::Object{
        {"kind", Value("non_aggression")}, {"sender", Value("FRA")}, {"recipient", Value("ITA")},
        {"relation", integer(100)}, {"friendliness", integer(2)}, {"antagonism", integer(0)},
        {"distance", integer(10)}, {"neighbour", integer(1)}, {"sender_owned", integer(100)},
        {"recipient_owned", integer(2)}
    });
    const auto score = call("diplomacy_offer_score", features, Kind::Integer);
    Require(score == integer(40), "unexpected treaty score");
    Value::Object request{{"model", Value("diplomacy_offer_score")}, {"version", integer(1)},
        {"features", features}};
    Require(call("jev_evaluate", Value(request), Kind::Integer) == score, "JEV evaluation changed the policy");
    request.erase("features");
    request.emplace("candidates", Value(Value::List{features, features}));
    const auto winner = call("jev_select", Value(request), Kind::Object);
    Require(winner == Value(Value::Object{{"index", integer(1)}, {"score", score}}), "JEV tie order changed");
    request.at("version") = integer(2);
    Value result;
    std::string message;
    Require(!policies->Invoke("jev_select", Value(request), Kind::Object, allow, result, message)
            && !message.empty(), "JEV accepted an unregistered version");
    const Value ballot(Value::Object{
        {"tag", Value("GER")}, {"player", Value("CHI")}, {"seed", integer(1)},
        {"year", integer(1938)}, {"month", integer(3)}, {"day", integer(9)},
        {"at_war", Value(false)}, {"major", Value(true)}, {"flags", Value(Value::Object{})},
        {"observations", Value(Value::Object{})}, {"factions", Value(Value::List{Value("axis")})},
        {"decisions", Value(Value::List{Value("anschluss_of_austria"), Value("independent_croatia")})}
    });
    const auto decisions = call("ai_evaluate_decisions", ballot, Kind::Object);
    const auto& scores = std::get<Value::Object>(std::get<Value::Object>(decisions.data).at("scores").data);
    Require(scores.at("anschluss_of_austria") == integer(100) && scores.at("independent_croatia") == integer(0),
            "country decision callback or its date filter was skipped");
    Require(call("ai_evaluate_decisions", ballot, Kind::Object) == decisions, "decision replay diverged");
    const Value chance(Value::Object{{"days", integer(60)}, {"modifiers", Value(Value::List{Value(0.5)})}});
    Require(call("event_chance", chance, Kind::Decimal) == Value(0.022840023040771484),
        "event day factor or single-precision half-life changed");
    Require(call("event_threshold", chance, Kind::Integer) == integer(49048576),
        "event chance must be evaluated on the raw 31-bit draw scale");
    const Value options(Value::List{
        Value(Value::Object{{"entry", Value("left")}, {"factor", integer(1)}}),
        Value(Value::Object{{"entry", Value("right")}, {"factor", integer(3)}})
    });
    Value::Object weights{{"roll", integer(25)}, {"options", options}};
    Require(call("event_has_weight", Value(weights), Kind::Boolean) == Value(true)
        && call("event_choose", Value(weights), Kind::String) == Value("left"),
        "event choice must include the last roll of its interval");
    weights.at("roll") = integer(26);
    Require(call("event_choose", Value(weights), Kind::String) == Value("right"),
        "event choice upper interval not reached");
    Value::List lengths;
    for (const int days : {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31})
        lengths.push_back(integer(days));
    Value::Object deadline{{"age", integer(2880)}, {"units", integer(2880)},
        {"units_per_day", integer(24)}, {"units_per_tick", integer(1)}, {"month_lengths", Value(lengths)}};
    Require(call("event_expired", Value(deadline), Kind::Boolean) == Value(false),
        "event must remain open exactly four months after arrival");
    deadline.at("age") = deadline.at("units") = integer(2881);
    Require(call("event_expired", Value(deadline), Kind::Boolean) == Value(true)
        && call("event_default", Value(Value::Object{{"options", Value(Value::List{Value("left"), Value("right")})}}),
            Kind::String) == Value("left"), "expired event failed to choose the first entry");
    CheckMissionPolicies(call, lengths);
    std::cout << "prepared script policies: missing_optional=" << std::get<Value::List>(missing.data).size()
              << " treaty=40 jev_tie=1 version_gate=yes decisions=100,0 events=mtth,choice,expiry replay=ok" << std::endl;
}

inline void CheckInteractionSources(host::DeclaredSession& declared, const desktop::DesktopProfile& profile)
{
    const auto* world = declared.Session();
    Require(world != nullptr, "no selected interaction catalog");
    for (const std::string folder : {"events", "decisions"})
    {
        std::map<std::string, unsigned> expected;
        for (const auto& file : fs::recursive_directory_iterator(profile.contentRoot / folder))
        {
            if (!file.is_regular_file() || file.path().extension() != ".txt") continue;
            expected.emplace(parser::FileCatalog::NormalizeVirtualPath(
                file.path().lexically_relative(profile.contentRoot).generic_string()), 0);
        }
        std::size_t parsed = 0, registered = 0, unavailable = 0;
        for (const auto& source : world->NativeSources())
        {
            if (!source || !source->source) continue;
            const std::string path(source->source->VirtualPath());
            const auto found = expected.find(path);
            if (found == expected.end()) continue;
            ++found->second;
            if (!source->structured)
            {
                Require(!source->structuralIssues.empty(), "missing source diagnostics: " + path);
                const auto& issue = source->structuralIssues.front();
                std::cout << "interaction source unavailable: " << path << ":" << issue.span.begin.line
                          << " " << issue.message << '\n';
                continue;
            }
            ++parsed;
            for (const auto& item : source->interactions)
            {
                const auto name = item.layout.identityNamespace + "::" + item.identity;
                const auto* program = world->Catalog().FindContextProgram(kernel::StableContextProgramId(name));
                if (!item.unavailableReason.empty())
                {
                    Require(!program, "unavailable interaction is executable: " + name);
                    std::cout << "interaction unavailable: " << path << ":" << item.entry->span.begin.line
                              << " " << name << " " << item.unavailableReason << '\n';
                    ++unavailable;
                    continue;
                }
                Require(program != nullptr, "interaction omitted from frozen catalog: " + name);
                ++registered;
            }
        }
        for (const auto& entry : expected)
            Require(entry.second == 1, "expected exactly one interaction source: " + entry.first);
        Require(!expected.empty() && parsed == expected.size() && registered && !unavailable,
            "incomplete interaction catalog: " + folder);
        std::cout << "desktop session: " << folder << " files=" << expected.size() << " structured=" << parsed
                  << " registered=" << registered << " unavailable=" << unavailable << std::endl;
    }
}

inline void CheckMeuseTrigger(runtime::KernelRuntime& engine, const kernel::AlgorithmExecutionPolicy& policy,
    kernel::MechanismReference world, kernel::MechanismReference belgium, kernel::EntityId germany, kernel::EntityId participant)
{
    using Ref = kernel::MechanismReference;
    using Entity = kernel::EntityId;
    using Command = kernel::WorldCommand;
    using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
    const auto id = kernel::StableContextProgramId("dillen.events::3001");
    runtime::SemanticEffectArguments args;
    args.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity, belgium.type, belgium.value};
    args.roles = {std::vector<Ref>{}, std::vector<Ref>{belgium}, std::vector<Ref>{world}, std::vector<Ref>{}};
    const auto check = [&](bool expected, const char* stage) {
        const auto result = engine.QueryContextPredicate(id, kernel::StableContextPredicateId(id, "trigger"), args, policy);
        Require(result.outcome == (expected ? Outcome::Match : Outcome::NoMatch),
            std::string("3001 ") + stage + ": " + result.message + " " + std::to_string(static_cast<int>(result.outcome)));
    };
    const auto apply = [&](const kernel::WorldTransaction& transaction) {
        Require(static_cast<bool>(engine.ApplyImmediate(transaction, engine.Query().Tick())), "3001 fixture transaction");
    };
    const auto attack = kernel::StableRelationTypeId("dillen.war.attacker");
    const auto defend = kernel::StableRelationTypeId("dillen.war.defender");
    const auto owns = kernel::StableRelationTypeId("dillen.country.owns_region");
    const auto position = kernel::StableRelationTypeId("dillen.force.location");
    kernel::WorldTransaction setup, place, undo;
    {
        const auto& relations = engine.Query().Relations();
        const auto& wars = relations.Incoming(attack, participant);
        Require(!wars.empty(), "3001 fixture requires a pre-war bookmark with an active conflict");
        const auto conflict = relations.Find(wars.front())->source;
        const Entity host{belgium.value};
        setup.commands.push_back(Command::AddRelation(attack, conflict, germany));
        setup.commands.push_back(Command::AddRelation(defend, conflict, host));
        undo.commands.push_back(Command::RemoveRelation(kernel::StableRelationId(attack, conflict, germany)));
        undo.commands.push_back(Command::RemoveRelation(kernel::StableRelationId(defend, conflict, host)));
        std::set<std::uint64_t> border;
        for (auto parcel : relations.Outgoing(owns, host))
        {
            const auto region = relations.Find(parcel)->target;
            const auto include = [&](Entity neighbour) {
                if (!relations.Incoming(owns, neighbour).empty()) border.insert(neighbour.value);
            };
            for (auto link : {kernel::StableRelationTypeId("dillen.map.borders"), kernel::StableRelationTypeId("dillen.map.connection")})
            {
                for (auto edge : relations.Outgoing(link, region)) include(relations.Find(edge)->target);
                for (auto edge : relations.Incoming(link, region)) include(relations.Find(edge)->source);
            }
        }
        Require(!border.empty(), "3001 missing adjacent owned provinces");
        const auto node = kernel::StableComponentTypeId("dillen.force.node");
        const auto slot = engine.Catalog().ResolveComponentFieldSlot(node, 1, "kind");
        Require(slot.has_value(), "3001 missing formation kind");
        Entity division{};
        for (auto membership : relations.Outgoing(kernel::StableRelationTypeId("dillen.country.force_node"), germany))
        {
            const auto unit = relations.Find(membership)->target;
            const auto* kind = engine.Query().Components().FindField(unit, node, *slot);
            if (!division.value && kind && *kind == kernel::MechanismValue("division")) division = unit;
            for (auto edge : relations.Outgoing(position, unit))
            {
                const auto region = relations.Find(edge)->target;
                if (division != unit && !border.count(region.value)) continue;
                setup.commands.push_back(Command::RemoveRelation(edge));
                undo.commands.push_back(Command::AddRelation(position, unit, region));
            }
        }
        Require(division.value != 0, "3001 missing German division");
        const Entity destination{*border.begin()};
        place.commands.push_back(Command::AddRelation(position, division, destination));
        undo.commands.insert(undo.commands.begin(), Command::RemoveRelation(kernel::StableRelationId(position, division, destination)));
    }
    check(false, "not at war");
    apply(setup);
    check(false, "at war without a German formation on the border");
    apply(place);
    check(true, "at war with one German division on the border");
    apply(undo);
    check(false, "original state restored");
}

template<class Entity>
inline void CheckProvinceAnswers(const host::StandaloneSession& session, const kernel::AlgorithmExecutionPolicy& policy,
    kernel::MechanismReference world, kernel::MechanismReference player, kernel::MechanismReference site,
    kernel::MechanismReference sender, kernel::MechanismReference other, const runtime::PendingContextCall& battle,
    const Entity& entity)
{
    using Ref = kernel::MechanismReference;
    using Value = kernel::MechanismValue;
    using Command = kernel::WorldCommand;
    const auto& catalog = session.Catalog();
    auto copy = session.World();
    runtime::KernelRuntime sandbox(copy, catalog, runtime::WorldEventRetention::DispatchOnly);
    const auto opened = sandbox.Query().Tick();
    Require(battle.admitted && battle.dueTick == opened, "600 must be admitted at the fixture hour");
    const auto invoke = [&](const char* name, Ref subject, runtime::SemanticEffectArguments args) {
        args.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity, subject.type, subject.value};
        const auto result = sandbox.ApplyContextProgram(kernel::StableContextProgramId(name), std::nullopt,
            args, sandbox.Query().Tick(), policy);
        Require(static_cast<bool>(result), std::string(name) + ": " + result.precondition.message + result.effects.message);
    };
    const auto answer = [&] { invoke("dillen.events.policy::answer", world, {}); };
    const auto owns = kernel::StableRelationTypeId("dillen.country.owns_region");
    const auto transfer = [&](Ref to) {
        const auto& relations = sandbox.Query().Relations();
        const auto& titles = relations.Incoming(owns, {site.value});
        Require(titles.size() == 1, "5725 needs one owner");
        if (relations.Find(titles.front())->source.value == to.value) return;
        kernel::WorldTransaction change;
        change.commands.push_back(Command::RemoveRelation(titles.front()));
        change.commands.push_back(Command::AddRelation(owns, {to.value}, {site.value}));
        Require(static_cast<bool>(sandbox.ApplyImmediate(change, opened)), "5725 transfer rejected");
        const auto& updated = sandbox.Query().Relations();
        const auto& current = updated.Incoming(owns, {site.value});
        Require(current.size() == 1 && updated.Find(current.front())->source.value == to.value, "5725 transfer lost");
    };
    const auto deliver = [&](Ref expected) {
        const auto* name = "dillen.events.actions::deliver_province";
        const auto* route = catalog.FindContextProgram(kernel::StableContextProgramId(name));
        Require(route != nullptr, "missing province delivery");
        runtime::SemanticEffectArguments args;
        for (const auto& role : route->subject.roles)
        {
            if (role.schema.name == "world") args.roles.emplace_back(std::vector<Ref>{world});
            else if (role.schema.name == "source") args.roles.emplace_back(std::vector<Ref>{sender});
            else args.roles.emplace_back(std::vector<Ref>{});
        }
        args.inputs.emplace("event_id", Value("190019"));
        invoke(name, site, std::move(args));
        std::optional<runtime::PendingContextCall> pending;
        for (const auto& call : sandbox.PendingContextCalls())
            if (call.program == kernel::StableContextProgramId("dillen.events::190019"))
            {
                Require(!pending, "duplicate 190019");
                pending = call;
            }
        Require(pending && pending->admitted && pending->arguments.subject && pending->arguments.subject->id == site.value,
            "missing admitted 190019 at 5725");
        const auto& roles = catalog.FindContextProgram(pending->program)->subject.roles;
        const auto& values = pending->arguments.roles;
        Require(values.size() == roles.size(), "incomplete 190019 roles");
        bool addressed = false;
        for (std::size_t index = 0; index < roles.size(); ++index)
        {
            const auto& members = values[index];
            if (roles[index].schema.name == "answering_country")
                addressed = members && members->size() == 1 && members->front() == expected;
            if (roles[index].schema.name == "action_recipient")
                Require(!members || members->empty(), "190019 turned the owner into THIS");
            if (roles[index].schema.name == "action_source")
                Require(members && members->size() == 1 && members->front() == sender, "190019 lost FROM");
        }
        Require(addressed, "190019 did not capture its original owner");
        return *pending;
    };

    const auto& assets = session.PresentationAssets();
    const auto asset = std::find_if(assets.begin(), assets.end(), [](const auto& entry) {
        return entry.canonicalName == "dillen.assembly.interactions.province_events";
    });
    adapter::NativeInteractionBinding binding;
    adapter::NativeInteractionPanel panel;
    std::string message;
    Require(asset != assets.end(), "missing province event binding");
    const bool bound = binding.Bind(*asset, session.NativeSources(), session.Catalog(), message);
    Require(bound, "province event binding: " + message);
    runtime::PendingContextCall current;
    transfer(player);
    const auto human = deliver(player);
    transfer(other);
    answer();
    Require(sandbox.FindContextCall(human.sequence, current) && binding.OpenPending(current, sandbox, panel, {}, message)
        && panel.Refresh(sandbox, policy), "190019 did not remain open for the original player");
    const auto* options = panel.Data().FindList(panel.Spec().choiceListSource);
    Require(options && options->items.size() == 1, "190019 missing its sole option");
    presentation::gui::GuiActionContext click;
    click.phase = "click";
    click.action = panel.Spec().choiceAction;
    click.windowName = panel.Spec().windowName;
    click.listName = panel.Spec().choiceListName;
    click.hasListItemId = true;
    click.listItemId = options->items.front().id;
    Require(static_cast<bool>(panel.Submit(click, sandbox, opened, policy)) && !sandbox.FindContextCall(human.sequence, current),
        "190019 original player's answer was not consumed");
    const auto automated = deliver(other);
    transfer(player);
    Require(!binding.OpenPending(automated, sandbox, panel, {}, message)
        && sandbox.FindContextCall(automated.sequence, current) && current.program == automated.program,
        "new owner inherited or consumed the AI's 190019");
    answer();
    Require(!sandbox.FindContextCall(automated.sequence, current), "original AI did not answer 190019 after transfer");

    const auto clock = kernel::StableComponentTypeId("dillen.world.clock");
    const auto modifiers = kernel::StableComponentTypeId("dillen.country.modifiers");
    const auto units = catalog.ResolveComponentFieldSlot(clock, 1, "origin_units");
    const auto tick = catalog.ResolveComponentFieldSlot(clock, 1, "origin_tick");
    const auto timed = catalog.ResolveComponentFieldSlot(modifiers, 1, "timed");
    Require(units && tick && timed, "missing clock or timed modifier field");
    const auto firstOption = [&] {
        const auto* value = sandbox.Query().Components().FindField({player.value}, modifiers, *timed);
        return value && std::get<Value::Object>(value->data).count("bzura_battle_won") != 0;
    };
    kernel::WorldTransaction january;
    january.commands.push_back(Command::SetComponentField({world.value}, clock, *units, Value(std::int64_t{(1933 - 1) * 365 * 24})));
    january.commands.push_back(Command::SetComponentField({world.value}, clock, *tick, Value(static_cast<std::int64_t>(opened))));
    const auto deadline = opened + 120 * 24;
    Require(static_cast<bool>(sandbox.ApplyImmediate(january, deadline)) && sandbox.Query().Tick() == deadline,
        "could not advance 600 to four months");
    answer();
    Require(sandbox.FindContextCall(battle.sequence, current) && current.program == battle.program && !firstOption(),
        "600 defaulted at or before 120 days");
    Require(static_cast<bool>(sandbox.ApplyImmediate(january, deadline + 1)) && sandbox.Query().Tick() == deadline + 1,
        "could not cross 600 deadline");
    answer();
    Require(!sandbox.FindContextCall(battle.sequence, current) && firstOption(), "600 did not default to its first option at hour 2881");

    const auto usa = entity("dillen.country", "dillen.country.usa");
    const auto japan = entity("dillen.country", "dillen.country.jap");
    const auto vichy = entity("dillen.country", "dillen.country.vic");
    const auto china = entity("dillen.country", "dillen.country.chi");
    const auto pending = [&](const char* name) {
        std::vector<runtime::PendingContextCall> rows;
        for (const auto& call : sandbox.PendingContextCalls())
            if (call.program == kernel::StableContextProgramId(name)) rows.push_back(call);
        return rows;
    };
    const auto queue = [&](const char* name, Ref target, Ref origin) {
        const auto id = kernel::StableContextProgramId(name);
        const auto* program = catalog.FindContextProgram(id);
        Require(program && !program->entries.empty() && pending(name).empty(), std::string("cannot seed ") + name);
        runtime::SemanticEffectArguments args;
        args.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity, target.type, target.value};
        for (const auto& role : program->subject.roles)
        {
            if (role.schema.name == "world") args.roles.emplace_back(std::vector<Ref>{world});
            else if (role.schema.name == "action_source") args.roles.emplace_back(std::vector<Ref>{origin});
            else if (role.schema.name == "action_recipient") args.roles.emplace_back(std::vector<Ref>{target});
            else args.roles.emplace_back(std::vector<Ref>{});
        }
        Command request;
        const auto now = sandbox.Query().Tick();
        Require(sandbox.PrepareContextCall(id, args, now, request)
            && sandbox.ApplyImmediate(kernel::WorldTransaction{{request}}, now), std::string("queue failed: ") + name);
        const auto rows = pending(name);
        Require(rows.size() == 1, std::string("missing queued ") + name);
        return rows.front();
    };
    const auto set = [&](Ref subject, const char* component, const char* field, Value value) {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = catalog.ResolveComponentFieldSlot(type, 1, field);
        Require(slot.has_value(), std::string("missing fixture field: ") + field);
        kernel::WorldTransaction change;
        change.commands.push_back(Command::SetComponentField({subject.value}, type, *slot, std::move(value)));
        Require(static_cast<bool>(sandbox.ApplyImmediate(change, sandbox.Query().Tick())), "event fixture setup rejected");
    };
    set(player, "dillen.country.control", "ai", Value(true));
    set(world, "dillen.ai.session", "player", Value(usa));
    set(usa, "dillen.country.control", "ai", Value(false));
    const auto province = entity("dillen.map.region", "dillen.map.region_7391");
    Require(pending("dillen.events::190021").empty(), "unexpected prior 190021");
    const auto parent = queue("dillen.events::1000025", china, entity("dillen.country", "dillen.country.cdb"));
    answer();
    const auto children = pending("dillen.events::190021");
    Require(!sandbox.FindContextCall(parent.sequence, current) && children.size() == 1 && children.front().admitted
        && children.front().arguments.subject && children.front().arguments.subject->id == province.value,
        "1000025 must leave 7391's 190021 for the next answer batch");
    answer();
    Require(pending("dillen.events::190021").empty(), "next answer batch did not consume 190021");

    set(vichy, "dillen.country.lifecycle", "active", Value(true));
    const auto informed = [&](const runtime::PendingContextCall& call, Ref origin) {
        const auto& roles = catalog.FindContextProgram(call.program)->subject.roles;
        if (!call.arguments.subject || call.arguments.subject->id != usa.value || roles.size() != call.arguments.roles.size()) return false;
        for (std::size_t index = 0; index < roles.size(); ++index)
            if (roles[index].schema.name == "action_source")
            {
                const auto& members = call.arguments.roles[index];
                return members && members->size() == 1 && members->front() == origin;
            }
        return false;
    };
    for (const bool humanUSA : {true, false})
    {
        const auto demand = queue("dillen.events::1801", vichy, japan);
        const auto first = queue("dillen.events::1802", usa, japan);
        const auto refusal = kernel::StableContextEntryId(demand.program, "$index:1");
        Require(sandbox.ApplyContextCall(demand.sequence, refusal, policy) && pending("dillen.events::1804").size() == 1,
            "1801 refusal did not notify Japan");
        const auto notices = pending("dillen.events::1802");
        Require(notices.size() == (humanUSA ? 1u : 2u) && notices.front().sequence == first.sequence
            && informed(notices.front(), japan), "1802 lost the original JAP notice or wrong duplicate count");
        if (!humanUSA)
            Require(notices.back().admitted && notices.back().sequence != first.sequence && informed(notices.back(), vichy),
                "AI must receive a separate 1802 from VIC");
        answer();
        Require(pending("dillen.events::1804").empty() && pending("dillen.events::1802").size() == (humanUSA ? 1u : 0u),
            "1802 answer policy did not respect player control");
        if (humanUSA)
        {
            const auto acknowledge = kernel::StableContextEntryId(first.program, "$index:0");
            Require(static_cast<bool>(sandbox.ApplyContextCall(first.sequence, acknowledge, policy)), "cannot answer original 1802");
            set(usa, "dillen.country.control", "ai", Value(true));
            set(world, "dillen.ai.session", "player", Value(china));
            set(china, "dillen.country.control", "ai", Value(false));
        }
    }
    Require(session.Runtime().Query().Tick() == opened && session.Runtime().FindContextCall(battle.sequence, current),
        "province fixture changed the live clock or pending event");
    std::cout << "desktop session: 190019 owner transfer both ways; 600 pending at 2880, first option at 2881" << std::endl;
}

template<class Choose>
inline void CheckEventActions(host::StandaloneSession& session, Choose&& choose)
{
    using Ref = kernel::MechanismReference;
    using Value = kernel::MechanismValue;
    auto& engine = session.Runtime();
    const auto& catalog = session.Catalog();
    const auto entity = [&](const char* type, const std::string& name) {
        const auto kind = kernel::StableEntityTypeId(type);
        const auto id = kernel::StableEntityId(kernel::StableEntityDefinitionId(kind, name));
        Require(engine.Query().Entities().Find(id) != nullptr, "missing event subject: " + name);
        return Ref{kernel::MechanismReferenceKind::Entity, kind.value, id.value};
    };
    const auto world = entity("dillen.world.state", "dillen.world.initial_state");
    auto province = entity("dillen.map.region", "dillen.map.region_1982");
    const auto recipient = entity("dillen.country", "dillen.country.fra");
    const auto opponent = entity("dillen.country", "dillen.country.ger");
    const auto read = [&](Ref subject, const char* component, const char* field) {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = catalog.ResolveComponentFieldSlot(type, 1, field);
        Require(slot.has_value(), std::string("missing field: ") + field);
        const auto* value = engine.Query().Components().FindField({subject.value}, type, *slot);
        Require(value != nullptr, std::string("missing component: ") + component);
        return *value;
    };
    const auto player = std::get<Ref>(read(world, "dillen.ai.session", "player").data);
    const auto other = player.value == opponent.value ? recipient : opponent;
    const auto tag = [&](Ref subject) {
        return std::get<std::string>(read(subject, "dillen.country.identity", "source_tag").data);
    };
    const auto losses = [&](double amount) {
        const auto type = kernel::StableComponentTypeId("dillen.script.variables");
        const auto slot = catalog.ResolveComponentFieldSlot(type, 1, "variables");
        auto current = read(world, "dillen.script.variables", "variables");
        auto& fields = std::get<Value::Object>(current.data);
        fields["last_battle_winner_losses"] = Value(amount);
        fields["last_battle_loser_losses"] = Value(0.0);
        kernel::WorldTransaction transaction;
        transaction.commands.push_back(kernel::WorldCommand::SetComponentField({world.value}, type, *slot, current));
        Require(static_cast<bool>(engine.ApplyImmediate(transaction, engine.Query().Tick())), "could not set recorded losses");
    };
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 16000000;
    if (SmokeOption("DILLEN_SMOKE_MEUSE"))
        CheckMeuseTrigger(engine, policy, world, entity("dillen.country", "dillen.country.bel"),
            {opponent.value}, {entity("dillen.country", "dillen.country.chi").value});
    const auto send = [&](bool regional, const char* channel, bool provinceOnly = false) {
        const auto target = regional ? province : recipient;
        const auto id = kernel::StableContextProgramId(regional ? "dillen.events.actions::province" : "dillen.events.actions::country");
        runtime::SemanticEffectArguments args;
        args.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity, target.type, target.value};
        const auto* route = catalog.FindContextProgram(id);
        Require(route && !route->entries.empty(), "missing event route");
        for (const auto& role : route->entries.front().transaction.effects.subject.roles)
        {
            const auto& name = role.schema.name;
            Require(name == "world" || name == "source" || name == "recipient", "unexpected event role");
            if (provinceOnly && name != "world")
            {
                args.roles.emplace_back(std::vector<Ref>{});
                continue;
            }
            const auto source = regional ? other : opponent;
            args.roles.emplace_back(std::vector<Ref>{name == "world" ? world : name == "source" ? source : regional ? player : recipient});
        }
        args.inputs.emplace("channel", Value(channel));
        const auto outcome = engine.ApplyContextProgram(id, std::nullopt, args, engine.Query().Tick(), policy);
        Require(static_cast<bool>(outcome), std::string(channel) + ": " + outcome.precondition.message + outcome.effects.message);
    };
    const auto find = [&](const char* name) {
        std::vector<runtime::PendingContextCall> rows;
        for (const auto& call : engine.PendingContextCalls())
            if (call.program == kernel::StableContextProgramId(name)) rows.push_back(call);
        return rows;
    };
    const auto answer = [&](const char* name, Ref subject) {
        const auto rows = find(name);
        Require(rows.size() == 1 && rows.front().arguments.subject && rows.front().arguments.subject->id == subject.value,
            std::string(name) + " pending count or scope mismatch: " + std::to_string(rows.size()));
        const auto& call = rows.front();
        const auto* program = catalog.FindContextProgram(call.program);
        const auto outcome = engine.ApplyContextCall(call.sequence, program->entries.front().id, policy);
        Require(static_cast<bool>(outcome) && find(name).empty(),
            std::string(name) + ": " + outcome.precondition.message + outcome.effects.message);
    };
    const auto rewarded = [&](Ref country, const char* modifier) {
        const auto timed = read(country, "dillen.country.modifiers", "timed");
        return std::get<Value::Object>(timed.data).count(modifier) != 0;
    };
    losses(0);
    send(true, "on_battle_won");
    Require(find("dillen.events::600").empty() && !rewarded(player, "bzura_battle_won"), "unsatisfied battle trigger dispatched");
    losses(1001);
    send(true, "on_battle_won");
    send(true, "on_battle_won");
    const auto battle = find("dillen.events::600");
    Require(battle.size() == 1, "600 must be queued exactly once before testing the deadline");
    const auto communists = entity("dillen.country", "dillen.country.chc");
    CheckProvinceAnswers(session, policy, world, player, entity("dillen.map.region", "dillen.map.region_5725"),
        communists, player == communists ? entity("dillen.country", "dillen.country.chi") : communists, battle.front(), entity);
    send(true, "on_battle_lost");
    for (const auto* identity : {"600", "700"})
    {
        const auto key = std::string("dillen.events::") + identity;
        const auto pending = find(key.c_str());
        Require(pending.size() == 1 && pending.front().arguments.subject && pending.front().arguments.subject->id == province.value,
            key + " pending count or scope mismatch: " + std::to_string(pending.size()));
        choose(identity, tag(player), tag(other), "1982");
        const auto* modifier = key == "dillen.events::600" ? "bzura_battle_won" : "bzura_battle_lost";
        Require(find(key.c_str()).empty() && rewarded(player, modifier) && !rewarded(other, modifier),
            key + " did not award its acting country");
    }
    send(true, "on_battle_won");
    Require(find("dillen.events::600").empty(), "fire_only_once event repeated");
    const auto government = [&](Ref country) { return read(country, "dillen.country.government", "identifier"); };
    Require(government(recipient) != government(opponent), "coup fixture needs two distinct governments");
    send(false, "on_coup_success");
    answer("dillen.events::5057", recipient);
    Require(government(recipient) == government(opponent), "coup effect did not resolve FROM");
    send(true, "on_encirclement", true);
    Require(find("dillen.events::6501").empty() && find("dillen.events::65012").empty(),
        "encirclement outside Warsaw selected a siege or a national settlement");
    province = entity("dillen.map.region", "dillen.map.region_1928");
    const auto owns = kernel::StableRelationTypeId("dillen.country.owns_region");
    const auto transfer = [&](Ref target) {
        const auto& relations = engine.Query().Relations();
        const auto& titles = relations.Incoming(owns, {province.value});
        Require(titles.size() == 1, "Warsaw needs a unique owner");
        const auto owner = relations.Find(titles.front())->source;
        if (owner.value != target.value)
        {
            const kernel::WorldTransaction change{{
                kernel::WorldCommand::RemoveRelation(titles.front()),
                kernel::WorldCommand::AddRelation(owns, {target.value}, {province.value})}};
            Require(static_cast<bool>(engine.ApplyImmediate(change, engine.Query().Tick())), "Warsaw ownership fixture rejected");
        }
        return Ref{kernel::MechanismReferenceKind::Entity, target.type, owner.value};
    };
    const auto owner = transfer(player);
    send(true, "on_encirclement", true);
    const auto open = find("dillen.events::6501");
    Require(open.size() == 1 && open.front().arguments.subject && open.front().arguments.subject->id == province.value
        && find("dillen.events::65012").empty(), "on_encirclement must select the Warsaw province event");
    choose("6501", tag(player), "", "1928");
    Require(find("dillen.events::6501").empty() && !rewarded(player, "warszawa_siege"),
        "province-only event was not consumed or invented an acting country");
    transfer(owner);
    std::cout << "desktop session: actions guard, siege, recipient, fire_once and FROM passed" << std::endl;
}

inline void CheckUnknownWindow()
{
    const auto fixture = NewSaveRoot(fs::canonical(fs::temp_directory_path()));
    const std::string rules = "root_ruleset = { name = probe.root version = 1 required_packages = { "
        "requirement = { name = probe.core minimum_major = 1 minimum_minor = 0 minimum_patch = 0 } } }";
    const std::string gui = "guiTypes = { windowType = { name = example size = { x = 20 y = 20 } } }";
    const std::string source = "presentation_asset = { name = probe.layout kind = gui_source asset = layout.gui "
        "asset_digest = \"" + kernel::ComputeContentDigest(gui)
        + "\" properties = { format = clausewitz_gui_v1 entry_window = example } }";
    const std::string view = "presentation_asset = { name = probe.view kind = desktop_view properties = { "
        "title = Probe width = 640 height = 480 content_root = \".\" save_directory = slots } "
        "content = { window = { name = exampel } } }";
    const auto package = [](const std::string& name, const std::string& role, int priority,
                            std::vector<kernel::PackageContentSource> sources) {
        return "package_manifest = { name = " + name + " role = " + role + " load_priority = " + std::to_string(priority)
            + " version_major = 1 version_minor = 0 version_patch = 0 content_digest = \""
            + kernel::ComputePackageContentDigest(std::move(sources)) + "\" }";
    };
    const std::vector<std::pair<fs::path, std::string>> files{
        {"invalid.dsession", "session = { root = { name = probe.root version = 1 } require_native_binding = no "
            "source = { name = core path = core priority = 0 } source = { name = gui path = gui priority = 1 "
            "include = \"*.dasset\" include = \"packages/*.dpackage\" } }"},
        {"core/rulesets/root.druleset", rules}, {"gui/layout.gui", gui}, {"gui/layout.dasset", source}, {"gui/view.dasset", view},
        {"core/packages/core.dpackage", package("probe.core", "content", 0, {{"rulesets/root.druleset", rules}})},
        {"gui/packages/gui.dpackage", package("probe.gui", "presentation", 1, {{"layout.dasset", source}, {"view.dasset", view}})}
    };
    for (const auto& file : files)
    {
        const auto path = fixture / file.first;
        fs::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary);
        out << file.second;
        out.close();
        Require(out.good(), "could not write profile fixture: " + path.string());
    }
    fs::path root;
    std::string message;
    try
    {
        const InitializationTestSetting fixtureMode{"DILLEN_INITIALIZATION_MODE"};
        Require(fixtureMode.Set("memory"), "cannot isolate invalid desktop fixture");
        host::DeclaredSession declared;
        map_native::GuiSession candidate;
        OpenSession(declared, candidate, fixture / "invalid.dsession", root);
    }
    catch (const std::exception& failure)
    {
        message = failure.what();
    }
    if (message.find("Unknown declared desktop window: exampel") == std::string::npos)
        throw std::runtime_error("expected rejection of undefined desktop window 'exampel', got: " + message);
    Require(root != fixture && root.parent_path() == fs::canonical(fs::temp_directory_path()) && fs::remove(root),
            "could not remove the profile test save directory");
    for (const auto& file : files) fs::remove(fixture / file.first);
    for (auto directory : {"core/packages", "core/rulesets", "gui/packages", "core", "gui"}) fs::remove(fixture / directory);
    fs::remove(fixture);
    std::cout << "desktop session: rejected misspelled window: " << message << std::endl;
}

struct Control
{
    std::string_view window, widget, list{};
    int index = -1;

    std::string Name() const
    {
        auto name = std::string(window) + "/" + std::string(widget);
        if (!list.empty()) name += " " + std::string(list) + "[" + std::to_string(index) + "]";
        return name;
    }
};

class Scenario
{
public:
    Scenario(host::DeclaredSession& declared, map_native::GuiSession& gui)
        : declared_(declared), gui_(gui), width_(gui.Profile().width), height_(gui.Profile().height) {}

    fs::path Run(const fs::path& saveRoot, bool openingCountry);

    void CheckActions()
    {
        if (Flag("app.save_page")) Click({"menu", "cancel"});
        if (Flag("app.menu"))
        {
            const Control resume{"menu", "menu_close_button"};
            Until("resume control", [&] { return !Busy() && !Flag("app.save_page") && Visible(resume); });
            Click(resume);
        }
        Until("resume before province events", [&] { return !Busy() && Flag("app.menu", false) && Flag("app.paused"); });
        const Control option{"Event_Province_Window", "EventPOptionButton", "event_province_options", 0};
        CheckEventActions(*declared_.Session(), [&](const std::string& id, const std::string& player,
            const std::string& other, const std::string& site) {
            stage_ = "open province event " + id;
            gui_.Invalidate();
            Frame();
            Require(!Busy() && Flag("event.open") && Text("event.identity") == id && Visible(option),
                "missing province choice: id=" + Text("event.identity") + " window=" + Text("event.window"));
            Require(Text("event.context.province_id") == site
                    && (other.empty() ? Text("event.context.answering") == player && Flag("event.context.country.available", false)
                                            && Flag("event.context.from.available", false)
                                      : Text("event.context.country") == player && Text("event.context.from") == other)
                    && !Text("event.rendered_title").empty(),
                "wrong province context: " + Text("event.context.province_id") + "/" + Text("event.context.country")
                    + "/" + Text("event.context.from"));
            Click(option);
            Until("commit province event " + id, [&] { return !Busy() && (!Flag("event.open") || Text("event.identity") != id); });
            std::cout << "desktop session: province event=" << id << " recipient=" << player << " from=" << other << std::endl;
        });
        Require(!Flag("event.open") && !Visible(option), "province event left an orphan choice visible");
    }

    void Diagnose() const
    {
        std::cerr << "desktop session: stage=" << stage_ << " available=" << gui_.Available()
                  << " busy=" << Busy() << " tick=" << Text("host.tick");
        for (auto key : {"app.date", "app.speed", "app.tick_interval_ms", "app.screen", "app.world", "app.panel", "app.paused", "host.paused", "app.console",
                         "start.bookmark", "start.date", "start.tag", "start.ready", "start.selected.available", "host.begun", "economy.can_convoy",
                         "province.selected_source_id", "start.map_owner.tag", "host.preview_date", "session.player_tag",
                         "dip.selected_id", "dip.selected_tag", "dip.filter.mode", "diplomacy.country_view",
                         "research.open", "research.folder", "research.committed", "research.error",
                         "province.available", "app.command", "military.selected", "military.unit.available",
                         "military.detail.battles", "military.naval.available", "military.air.available",
                         "military.tactical.open", "military.tactical.primary", "military.tactical.province",
                         "military.tactical.kind", "air.orders.draft.available", "military.service.target.available",
                         "military.attach_open", "military.leader_open", "production.placement.open",
                         "event.open", "event.identity", "event.window", "event.interactive", "event.reason",
                         "input.save", "desktop.status"})
            std::cerr << " " << key << "='" << Text(key) << "'";
        const auto* lines = Data().FindList("console.lines");
        if (lines && !lines->empty()) std::cerr << " console='" << lines->items.back().text << "'";
        std::cerr << '\n';
    }

private:
    const presentation::gui::GuiDataRegistry& Data() const { return gui_.Model().Data(); }
    bool Busy() const { return Flag("host.busy"); }
    std::uint64_t Tick() const
    {
        const auto* world = declared_.Session();
        Require(world != nullptr, "declared session lost its selected world");
        return world->Runtime().Query().Tick();
    }
    std::string Text(std::string_view key) const { return Data().ResolveText(key); }
    bool Flag(std::string_view key, bool expected = true) const
    {
        return Data().Find(key) && Data().ResolveBool(key) == expected;
    }
    bool Visible(const Control& control) const
    {
        int pixelX = 0, pixelY = 0;
        return gui_.Frontend().Locate(control.window, control.widget, control.list, control.index, pixelX, pixelY);
    }
    struct Row
    {
        Control control;
        std::string value, id;
    };
    Row Bookmark(const std::string& date) const
    {
        Control control{"lobby", "bookmark", "bookmarks_list"};
        const auto* rows = Data().FindList(control.list);
        Require(rows != nullptr, "missing GUI list bookmarks_list");
        bool hasDate = false;
        for (std::size_t index = 0; index < rows->items.size(); ++index)
        {
            const auto& item = rows->items[index];
            const auto* value = item.Find("date");
            const auto rowDate = value ? presentation::gui::GuiDataValueToText(*value) : "<absent>";
            if (rowDate != date) continue;
            hasDate = true;
            control.index = static_cast<int>(index);
            if (Visible(control)) return {control, rowDate, std::to_string(item.id)};
        }
        for (std::size_t index = 0; index < rows->items.size(); ++index)
        {
            const auto& item = rows->items[index];
            const auto* value = item.Find("date");
            const auto rowDate = value ? presentation::gui::GuiDataValueToText(*value) : "<absent>";
            control.index = static_cast<int>(index);
            std::cerr << "desktop bookmark row=" << index << " id=" << item.id << " date='" << rowDate
                      << "' button=" << Visible(control) << " rowRoot=" << Visible({"lobby", "bookmark_entry", control.list, control.index})
                      << " dateLabel=" << Visible({"lobby", "date", control.list, control.index}) << " fields:";
            for (const auto& field : item.fields)
                std::cerr << " " << field.first << "='" << presentation::gui::GuiDataValueToText(field.second) << "'";
            std::cerr << '\n';
        }
        throw std::runtime_error(std::string(hasDate ? "date published, but no hittable lobby/bookmark" : "date not published")
            + " for " + date + " among " + std::to_string(rows->size()) + " bookmarks_list rows; listbox="
            + (Visible({"lobby", "bookmarks_list"}) ? "located" : "not located"));
    }
    std::string SnapshotDay() const
    {
        return Text("session.date.year") + "." + Text("session.date.month") + "." + Text("session.date.day");
    }
    std::string ChoosePlayer(const std::string& date, bool openingCountry, bool navalSmoke, bool carrierSmoke)
    {
        const auto select = [&](std::uint32_t sourceId, const char* place, const char* tag) {
            stage_ = std::string("pick lobby province: ") + place;
            std::uint32_t consumed = 0;
            gui_.Pick(sourceId, 0, 0, consumed);
            Require(consumed != 0, "no active lobby pick binding for " + std::to_string(sourceId));
            Until(std::string("map owner ") + tag, [&] {
                return !Busy() && Flag("app.start_page") && Flag("start.ready") && Text("start.date") == date
                    && Text("host.preview_date") == date
                    && gui_.SelectedSource() == sourceId && Text("province.selected_source_id") == std::to_string(sourceId)
                    && Flag("start.map_owner.available") && Text("start.map_owner.tag") == tag && Text("start.tag") == tag
                    && !Text("start.selected_country").empty() && Text("start.selected_country") == Text("start.map_owner.country");
            });
            std::cout << "desktop session: " << place << " province=" << Text("province.selected_source_id")
                      << " selected=" << tag << " preview=" << date << " tick=" << Tick()
                      << " portrait=" << Text("start.head_of_state_picture") << std::endl;
            if (date == "1936.1.1" && std::string_view(tag) == "FRA")
                Require(Text("start.head_of_state_picture") == "M2001" && Flag("desktop.head_of_state_portrait.available")
                    && Visible({"lobby", "photo_head_of_state"}), "France's appointed head of state has no visible portrait");
            if (date == "1936.1.1" && std::string_view(tag) == "ARG")
                Require(Text("start.head_of_state_picture") == "M35001" && Flag("desktop.head_of_state_portrait.available")
                    && Visible({"lobby", "photo_head_of_state"}), "Argentina's appointed head of state has no visible portrait");
            if (Text("start.head_of_state_picture").empty())
                Require(!Visible({"lobby", "photo_head_of_state"}), "an earlier country's portrait remained visible");
        };
        if (carrierSmoke) select(5315, "Tokyo", "JAP");
        else if (navalSmoke && openingCountry) select(1572, "Kiel", "GER");
        else if (openingCountry && date == "1944.6.22") select(5875, "Calcutta", "ENG");
        else if (openingCountry && date == "1941.12.7") select(7523, "Changde", "CHI");
        else if (openingCountry) select(5494, "Nanjing", "CHI");
        else
        {
            select(2613, "Paris", "FRA");
            select(2311, "Bruxelles", "BEL");
            select(7899, "Buenos Aires", "ARG");
            select(2207, "Leipzig", "GER");
        }
        return Text("start.tag");
    }
    void CheckPublishedFrame() const
    {
        const auto* status = std::get_if<std::string>(Data().Find(gui_.Profile().statusTarget));
        if (!status || !status->empty())
            throw std::runtime_error("desktop.status [" + stage_ + "]='" + (status ? *status : "<missing or not a string>") + "'");
        Require(gui_.Available() && !gui_.Model().QuitRequested(), "native GUI is unavailable or requested quit");
        Require(Text("host.tick") == std::to_string(Tick()) && Flag("host.paused", declared_.IsPaused()),
                "published clock is out of sync with the declared session");
        if (productionTick_ && (Tick() != *productionTick_ || !Flag("host.paused") || !Flag("app.paused")))
            throw std::runtime_error("production must stay paused at tick " + std::to_string(*productionTick_));
        if (openingTick_ && (Tick() != *openingTick_ || !Flag("host.paused") || !Flag("app.paused")))
            throw std::runtime_error("opening panels must stay paused at tick " + std::to_string(*openingTick_));
        Require(!beforePlay_ || (!declared_.HasBegun() && !Flag("app.world") && !Flag("host.begun")), "entered the world before clicking Play");
        Require(!Flag("app.overwrite"), "unexpected overwrite prompt; refusing to confirm");
    }
    void Frame(double elapsedSeconds = 0)
    {
        gui_.Update(elapsedSeconds);
        dillen_gui_frame frame{};
        gui_.Draw(width_, height_, frame);
        Require(frame.available && frame.vertices && frame.vertex_count && frame.batches && frame.batch_count,
                "native GUI produced no draw batches for " + stage_);
        CheckPublishedFrame();
    }
    template <class Predicate>
    void Until(std::string stage, Predicate ready)
    {
        stage_ = std::move(stage);
        std::cout << "desktop session: " << stage_ << std::endl;
        const auto start = Clock::now();
        auto lastBusy = start;
        for (;;)
        {
            Frame();
            if (ready()) return;
            const auto now = Clock::now();
            if (Busy()) lastBusy = now;
            if (now - start >= std::chrono::minutes(15) || now - lastBusy >= std::chrono::seconds(20))
                throw std::runtime_error("timed out waiting for " + stage_);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    void Pointer(int pixelX, int pixelY, std::uint32_t flags)
    {
        Require(pixelX >= 0 && pixelY >= 0 && pixelX < width_ && pixelY < height_,
                "pointer outside native GUI viewport: " + stage_);
        std::uint32_t consumed = 0;
        gui_.Pointer(pixelX, pixelY, flags, 0, consumed);
        Require(consumed != 0, "native GUI did not consume " + stage_);
    }
    void Hover(const Control& control)
    {
        stage_ = "hover " + control.Name();
        int pixelX = 0, pixelY = 0;
        Require(gui_.Frontend().Locate(control.window, control.widget, control.list, control.index, pixelX, pixelY),
                "hover control not located: " + control.Name());
        Pointer(pixelX, pixelY, 0);
        Frame();
    }
    void Click(const Control& control, bool singleFrame = false)
    {
        Hover(control);
        int pixelX = 0, pixelY = 0;
        Require(gui_.Frontend().Locate(control.window, control.widget, control.list, control.index, pixelX, pixelY),
                "control not located: " + control.Name());
        stage_ = "press " + control.Name();
        Pointer(pixelX, pixelY, DILLEN_GUI_PRESS);
        if (!singleFrame) Frame();
        stage_ = "release " + control.Name();
        Pointer(pixelX, pixelY, DILLEN_GUI_RELEASE);
        Frame();
    }

    bool DragSlider(const Control& thumb, const Control& track, int offset = 0)
    {
        Until("idle before dragging " + thumb.Name(), [&] { return !Busy(); });
        int startX = 0, startY = 0, trackX = 0, trackY = 0;
        Require(gui_.Frontend().Locate(thumb.window, thumb.widget, thumb.list, thumb.index, startX, startY),
                "slider thumb not located: " + thumb.Name());
        Require(gui_.Frontend().Locate(track.window, track.widget, track.list, track.index, trackX, trackY),
                "slider track not located: " + track.Name());
        int endX = startX + (offset ? offset : (trackX - startX) / 2);
        if (endX == startX) endX = trackX;
        const int endY = offset ? startY : startY + (trackY - startY) / 2;
        Require(endX != startX, "slider has no distinct horizontal drag target: " + thumb.Name());
        Hover(thumb);
        std::cout << "desktop session: drag " << thumb.Name() << " pixel=(" << startX << "," << startY
                  << ")->(" << endX << "," << endY << ")" << std::endl;
        stage_ = "press slider " + thumb.Name();
        Pointer(startX, startY, DILLEN_GUI_PRESS);
        Frame();
        for (int step = 1; step <= 3; ++step)
        {
            stage_ = "drag " + thumb.Name() + " step " + std::to_string(step);
            Pointer(startX + (endX - startX) * step / 3, startY + (endY - startY) * step / 3, DILLEN_GUI_DRAG);
            Frame();
        }
        stage_ = "release slider " + thumb.Name();
        Pointer(endX, endY, DILLEN_GUI_RELEASE);
        Frame();
        return endX > startX;
    }

    void CheckTooltips()
    {
        for (const auto& entry : {std::pair{"energy_number", "topbar.energy.tooltip"},
                                  std::pair{"money_number", "topbar.money.tooltip"}})
        {
            const auto expected = Text(entry.second);
            Require(!expected.empty(), std::string("missing published tooltip: ") + entry.second);
            Hover({"topbar", entry.first});
            Until(std::string("painted tooltip for ") + entry.first, [&] {
                Require(!Busy() && Text("app.panel") == "none" && Flag("app.console", false),
                        "pure hover dispatched an action or opened a panel");
                return gui_.Frontend().TooltipText() == expected;
            });
            int pixelX = 0, pixelY = 0;
            Require(gui_.Frontend().Locate("topbar", entry.first, {}, -1, pixelX, pixelY),
                    "tooltip target lost after first frame");
            for (int step = 0; step < 32; ++step)
            {
                Pointer(pixelX + (step % 4) - 2, pixelY, 0);
                Frame();
                Require(gui_.Frontend().TooltipText() == expected && !Busy() && Text("app.panel") == "none",
                        "moving over the same cached widget disrupted the tooltip or opened a panel");
            }
            std::cout << "desktop session: hover " << entry.first << " painted " << expected.size()
                      << " tooltip bytes, cached motion=32" << std::endl;
        }
        Hover({"topbar", "topbarbutton_prod"});
        Until("tooltip cleared after leaving resource text", [&] {
            Require(!Busy() && Text("app.panel") == "none", "hovering production opened a panel");
            return gui_.Frontend().TooltipText().empty();
        });
    }

    double TickInterval() const
    {
        const double milliseconds = Data().ResolveNumber(gui_.Profile().intervalSource);
        Require(milliseconds >= 1 && milliseconds <= 60000, "invalid or absent published tick interval");
        return milliseconds / 1000.0;
    }

    void CheckOfficerSources(const std::string& phase)
    {
        if (!SmokeOption("DILLEN_SMOKE_OFFICER_SOURCES")) return;
        using Value = kernel::MechanismValue;
        const auto& session = *declared_.Session();
        const auto& query = session.Runtime().Query();
        const auto countryType = kernel::StableEntityTypeId("dillen.country");
        const auto nodeType = kernel::StableEntityTypeId("dillen.force.node");
        const auto component = kernel::StableComponentTypeId("dillen.country.officers");
        const auto parent = kernel::StableRelationTypeId("dillen.force.parent");
        const auto& relations = query.Relations();
        const auto slot = session.Catalog().ResolveComponentFieldSlot(component, 1, "sources");
        Require(slot.has_value(), "officer sources unavailable");
        std::size_t count = 0;
        for (const auto& [country, entity] : query.Entities().All())
        {
            if (entity.type != countryType) continue;
            const auto* sources = query.Components().FindField(country, component, *slot);
            if (!sources) continue;
            std::set<std::uint64_t> counted;
            for (const auto& row : std::get<Value::List>(sources->data))
            {
                ++count;
                const auto& item = std::get<Value::Object>(row.data);
                for (const auto* key : {"part", "formation"})
                {
                    const auto id = std::get<kernel::MechanismReference>(item.at(key).data).value;
                    const auto* current = query.Entities().Find({id});
                    if (!current || current->type != nodeType)
                        throw std::runtime_error("dangling officer source " + phase + " tick=" + std::to_string(Tick())
                            + " owner=" + std::to_string(country.value) + " " + key + "=" + std::to_string(id)
                            + " last=" + officerKeys_[id]);
                    if (!officerKeys_.count(id))
                        officerKeys_.emplace(id, MilitaryState<std::string>(id, "dillen.force.node", "key"));
                }
                const auto part = std::get<kernel::MechanismReference>(item.at("part").data).value;
                const auto formation = std::get<kernel::MechanismReference>(item.at("formation").data).value;
                const auto& parents = relations.Outgoing(parent, {part});
                if (!counted.insert(part).second || parents.size() != 1
                    || relations.Find(parents.front())->target.value != formation)
                    throw std::runtime_error("duplicate or misassigned officer source " + phase
                        + " tick=" + std::to_string(Tick()) + " owner=" + std::to_string(country.value)
                        + " part=" + officerKeys_[part] + " formation=" + officerKeys_[formation]);
            }
        }
        Require(count > 0, "missing officer roster on full world");
        std::cout << "desktop session: officer sources=" << count << " phase=" << phase << " tick=" << Tick() << std::endl;
    }

    void CheckSupplyReceipts() const
    {
        if (!SmokeOption("DILLEN_SMOKE_SUPPLY_RECEIPTS")) return;
        using Object = kernel::MechanismValue::Object;
        const auto& catalog = declared_.Session()->Catalog();
        const auto rules = kernel::StableStaticDefinitionId(kernel::StableStaticDefinitionTypeId("dillen.supply.rules"), "dillen.supply.native");
        const auto slot = catalog.ResolveStaticDefinitionFieldSlot(rules, "minimum_unit_supplies");
        const auto* minimum = slot ? catalog.FindStaticDefinitionValue(rules, *slot) : nullptr;
        Require(minimum && std::get<double>(minimum->data) > 0.0, "missing minimum unit supply rule");
        const auto floor = std::get<double>(minimum->data);
        const auto world = kernel::StableEntityId(kernel::StableEntityDefinitionId(
            kernel::StableEntityTypeId("dillen.world.state"), "dillen.world.initial_state"));
        const auto field = [&](const char* name) {
            return MilitaryState<std::int64_t>(world.value, "dillen.supply.world", name);
        };
        const auto day = field("last_network_day");
        Require(MilitaryState<bool>(world.value, "dillen.supply.world", "warmup_completed")
            && day == field("warmup_day") + static_cast<std::int64_t>(Tick() / 24)
            && !field("unit_gaps") && !field("province_gaps"),
            "incomplete daily supply settlement: units=" + std::to_string(field("unit_gaps"))
                + " provinces=" + std::to_string(field("province_gaps")));
        const auto nodeType = kernel::StableEntityTypeId("dillen.force.node");
        const auto& query = declared_.Session()->Runtime().Query();
        const auto reference = [](const Object& record, const char* key) {
            return std::get<kernel::MechanismReference>(record.at(key).data).value;
        };
        const auto raw = [](const Object& record, const char* key) {
            return std::get<std::int64_t>(record.at(key).data);
        };
        struct Payment
        {
            std::int64_t charged = 0;
            std::int64_t paid = 0;
            std::int64_t received = 0;
        };
        std::map<std::uint64_t, std::map<std::string, Payment>> payments;
        std::size_t carriers = 0, borrowed = 0, rebels = 0, occupied = 0;
        for (const auto& [entity, record] : query.Entities().All())
        {
            if (record.type != nodeType) continue;
            const auto& inputs = MilitaryState<Object>(entity.value, "dillen.supply.unit", "inputs");
            const auto carrier = MilitaryState<bool>(entity.value, "dillen.supply.unit", "carrier");
            if (const auto* base = inputs.get("base_supplies"))
            {
                Require(std::get<double>(base->data) >= floor, "below minimum base supplies: " + std::to_string(entity.value));
                if (MilitaryState<bool>(entity.value, "dillen.supply.unit", "demand_known"))
                {
                    const auto& demand = MilitaryState<Object>(entity.value, "dillen.supply.unit", "demand");
                    Require(std::get<double>(demand.at("supplies").data) >= floor
                        && std::get<double>(demand.at("fuel").data) >= 0.0,
                        "invalid unit supply demand: " + std::to_string(entity.value));
                }
            }
            const auto* receipt = inputs.get("draw_receipt");
            Require(carrier == (receipt != nullptr), "carrier/receipt mismatch: " + std::to_string(entity.value));
            if (!receipt) continue;
            const auto& goods = std::get<Object>(receipt->data);
            const auto& draw = std::get<Object>(inputs.at("draw").data);
            const auto owner = reference(draw, "owner");
            Require(MilitaryState<bool>(entity.value, "dillen.supply.unit", "settled")
                && MilitaryState<std::int64_t>(entity.value, "dillen.supply.unit", "demand_day") == day,
                "unsettled or stale supply receipt: " + std::to_string(entity.value));
            if (inputs.get("figures_rebel"))
            {
                ++rebels;
                Require(!inputs.get("draw_country") && !inputs.get("figures_country")
                    && owner == reference(inputs, "figures_rebel") && !std::get<bool>(draw.at("pays").data),
                    "rebel drew from a national treasury: " + std::to_string(entity.value));
                continue;
            }
            ++carriers;
            const auto figures = reference(inputs, "figures_country");
            const auto commander = reference(draw, "commander");
            Require(owner == figures && owner == reference(inputs, "draw_country"),
                "daily draw did not use the figures owner: " + std::to_string(entity.value));
            const auto& values = MilitaryState<Object>(entity.value, "dillen.force.node", "values");
            if (const auto* tag = values.get("expeditionary_owner"))
                Require(MilitaryState<std::string>(figures, "dillen.country.identity", "source_tag")
                    == std::get<std::string>(tag->data), "expeditionary modifiers taken from the wrong country");
            if (commander != owner) ++borrowed;
            if (!std::get<bool>(draw.at("authorized").data))
            {
                Require(!goods.get("supplies") && !goods.get("fuel"), "unauthorized supply receipt");
                continue;
            }
            const bool pays = std::get<bool>(draw.at("pays").data);
            Require(!draw.get("occupied_stockpile") || !draw.get("stockpile_country"), "ambiguous draw pool");
            bool requested = false;
            for (const char* good : {"supplies", "fuel"})
            {
                const auto& line = std::get<Object>(goods.at(good).data);
                const auto asked = raw(line, "asked_raw");
                const auto charged = raw(line, "charged_raw");
                const auto paid = raw(line, "paid_raw");
                const auto received = raw(line, "traded_for_raw");
                const bool billable = pays && asked > 0;
                requested = requested || billable;
                Require(billable || (!charged && !paid && !received), "nonpaying supply draw posted a trade");
                Require(!draw.get("stockpile_absent") || (!paid && !received), "absent supply pool transferred goods");
                Require(received == (draw.get("depot_holder") ? paid : 0), "unbalanced allied supply payment");
                payments[owner][good].charged += charged;
                payments[owner][good].paid += paid;
                if (billable && draw.get("depot_holder") && !draw.get("stockpile_absent"))
                {
                    const auto recipient = reference(draw, "depot_holder");
                    Require(line.get("demand_holder") && recipient == reference(line, "demand_holder")
                        && raw(line, "unit_demand_raw") == received, "wrong allied supply recipient");
                    payments[recipient][good].received += received;
                }
            }
            if (requested && draw.get("occupied_stockpile")) ++occupied;
        }
        for (const auto& [country, goods] : payments)
        {
            const auto& inputs = MilitaryState<Object>(country, "dillen.country.supply", "inputs");
            const auto& counts = std::get<Object>(inputs.at("daily_counts").data);
            Require(raw(counts, "day") == day, "stale supply payment ledger");
            for (const auto& [good, expected] : goods)
            {
                const auto booked = [&counts, &raw, item = good.c_str()](const char* key) {
                    return raw(std::get<Object>(counts.at(key).data), item);
                };
                Require(booked("paid_raw") == expected.paid
                    && booked("traded_away_raw") - booked("traded_away_sans_allied_supply_raw") == expected.charged
                    && booked("traded_for_raw") - booked("traded_for_sans_allied_supply_raw") == expected.received,
                    "supply payment mismatch: " + std::to_string(country) + "/" + good);
            }
        }
        Require(carriers && (!SmokeOption("DILLEN_SMOKE_MANUAL_RISE") || borrowed), "no supply receipt sample");
        std::cout << "desktop session: supply day=" << day << " carriers=" << carriers
                  << " borrowed=" << borrowed << " rebels=" << rebels << " occupied=" << occupied << std::endl;
    }

    void ResolveScheduledChoices()
    {
        const auto tick = Tick();
        const bool paused = Flag("host.paused");
        for (unsigned count = 0; Flag("event.open"); ++count)
        {
            const auto identity = Text("event.identity");
            const auto province = Text("event.window") == "Event_Province_Window";
            const Control option = province
                ? Control{"Event_Province_Window", "EventPOptionButton", "event_province_options", 0}
                : Control{"EventWindow", "EventOptionButton", "event_options", 0};
            Require(count < 256 && Flag("event.interactive") && Visible(option),
                "no usable option for scheduled " + identity + ": " + Text("event.reason"));
            const auto revision = declared_.Session()->Runtime().Query().Revision();
            Click(option);
            Until("commit scheduled " + identity, [&] {
                return !Busy() && (!Flag("event.open") || Text("event.identity") != identity
                    || declared_.Session()->Runtime().Query().Revision() > revision);
            });
            Require(Tick() == tick && Flag("host.paused") == paused, "event changed the clock state");
            CheckOfficerSources("event:" + identity);
            std::cout << "desktop session: chose scheduled " << identity << " tick=" << tick << std::endl;
        }
    }

    void CheckPaintedTip(const std::string& source, const std::string& key)
    {
        const auto expected = gui_.Model().Localize(key);
        Require(!expected.empty() && expected != key && Text(source) == expected, "wrong tooltip source " + source + ": " + key);
        Until("painted tooltip " + key, [&] { return gui_.Frontend().TooltipText() == expected; });
    }

    bool CheckWeatherReading(std::uint32_t province) const
    {
        const auto* source = gui_.Model().PublishedValue("province.weather", "source_id");
        const auto* night = gui_.Model().PublishedValue("province.weather", "night");
        const auto where = " province=" + std::to_string(province) + " tick=" + std::to_string(Tick());
        Require(Flag("province.open") && Flag("province.weather.available") && source && night
            && std::get<std::int64_t>(source->data) == province && Text("province.view.source_id") == std::to_string(province)
            && Text("province.weather.day_night") == (std::get<bool>(night->data) ? "2" : "1"), "B15 stale weather" + where);
        const auto temperature = static_cast<int>(Data().ResolveNumber("province.weather.temperature"));
        const auto tenths = temperature / 100;
        const auto expected = std::string("\xc2\xa7") + (temperature > 0 ? "G+" : temperature < 0 ? "R" : "Y")
            + (tenths < 0 ? "-" : "") + std::to_string(std::abs(tenths) / 10) + "." + std::to_string(std::abs(tenths) % 10) + "C";
        const auto percent = Data().ResolveNumber("province.weather.wind_status");
        Require(Data().Find("province.weather.temperature") && Text("province.weather.temperature_text") == expected
            && Data().Find("province.weather.wind_status") && percent >= 0 && percent <= 100
            && Flag("province.weather.wind_fraction.available")
            && std::abs(Data().ResolveNumber("province.weather.wind_fraction") * 100 - percent) < 0.0001,
            "B15 temperature or wind mismatch" + where + " displayed=" + Text("province.weather.temperature_text")
                + " wind=" + Text("province.weather.wind_fraction"));
        return std::get<bool>(night->data);
    }

    void WeatherMode(bool weather)
    {
        Click({"menubar", weather ? "mapmode_3" : "mapmode_2"});
        Require(gui_.Mode() == (weather ? "weather" : "political")
            && Text("map.mode_frame.weather") == (weather ? "2" : "1")
            && Text("map.mode_frame.political") == (weather ? "1" : "2"), "B15 wrong map mode or pressed button");
    }

    void CheckWeatherDistance(std::uint32_t selected)
    {
        const auto& hover = MapOrderBindings().at("hover_source");
        std::uint32_t consumed = 0;
        gui_.Pointer(width_ / 2, height_ / 2, 0, 0, consumed);
        Require(!consumed && Text("military.selected") == "0", "B15 weather surface obscured or unit still selected");
        gui_.Model().Data().Set(hover, std::int64_t{7523});
        gui_.Invalidate();
        const auto route = std::to_string(selected) + " -> 7523";
        Until("B15 weather surface " + route, [&] {
            const auto* target = gui_.Model().PublishedValue("map.weather.reading", "source_id");
            return !Busy() && target && std::get<std::int64_t>(target->data) == 7523
                && !Text("map.weather.tooltip").empty() && gui_.Frontend().TooltipText() == Text("map.weather.tooltip");
        });
        CheckWeatherReading(selected);
        std::string expected;
        for (const auto* field : {"temperature_line", "pressure_line", "wind_line", "humidity_line", "cloud_line",
                                 "precipitation_line", "mud_line", "frozen_line", "condition"})
        {
            const auto line = Text(std::string("map.weather.") + field);
            Require(!line.empty(), std::string("B15 missing weather field ") + field);
            if (!expected.empty()) expected += '\n';
            expected += line;
        }
        std::string tail;
        if (selected == 7508)
        {
            const auto origin = Text("province.view.name");
            tail = gui_.Model().Localize("PROV_DISTANCE_FROM");
            Require(!origin.empty() && tail.find("$FROM$") != std::string::npos && tail.find("$DIST$") != std::string::npos
                && Text("map.weather.distance") == "175", "B15 missing province distance or template " + route);
            tail.replace(tail.find("$DIST$"), 6, "175");
            tail.replace(tail.find("$FROM$"), 6, origin);
            expected += "\n" + tail;
        }
        Require(Text("map.weather.distance_line") == tail && gui_.Frontend().TooltipText() == expected,
            "B15 wrong weather tail " + route + ": " + gui_.Frontend().TooltipText());
        gui_.Model().Data().Set(hover, std::int64_t{0});
        gui_.Invalidate();
        Until("clear weather surface " + route, [&] { return gui_.Frontend().TooltipText().empty(); });
    }

    void CheckWeatherStrip()
    {
        Hover({"menubar", "mapmode_3"});
        CheckPaintedTip("map.mode_tip.weather", "MAPMODE_3");
        WeatherMode(true);
        for (const auto province : {7508u, 7523u})
        {
            std::uint32_t consumed = 0;
            gui_.Pick(province, 0, 0, consumed);
            Require(consumed != 0, "B15 province pick ignored");
            Until("weather strip " + std::to_string(province), [&] {
                return !Busy() && Visible({"province_view", "close_button"}) && Text("province.selected_source_id") == std::to_string(province);
            });
            CheckWeatherReading(province);
            Require(Visible({"province_view", "day_night"}), "B15 missing day/night indicator");
            Hover({"province_view", "weather_icon"});
            CheckPaintedTip("province.weather.condition_tip", Text("province.weather.weather_key"));
            Hover({"province_view", "temperature_txt"});
            CheckPaintedTip("province.weather.temperature_tip", "WEATHER_TEMPERATURE");
            auto wind = gui_.Model().Localize("WEATHER_WIND");
            const auto token = wind.find("$SPEED$");
            Require(token != std::string::npos && !Text("province.weather.wind_speed").empty(), "B15 missing wind speed");
            wind.replace(token, 7, Text("province.weather.wind_speed"));
            for (auto widget : {"wind_icon", "wind_status"})
            {
                Hover({"province_view", widget});
                Until(std::string("wind tooltip ") + widget, [&] { return gui_.Frontend().TooltipText() == wind; });
            }
            Hover({"province_view", "ground_status_icon"});
            CheckPaintedTip("province.weather.ground_tip", Text("province.weather.ground_key"));
            CheckWeatherDistance(province);
        }
        WeatherMode(false);
        CheckWeatherReading(7523);
        WeatherMode(true);
    }

    struct UndergroundOrders;
    std::uint64_t AdvanceAndPause(const Control& pause, bool watchWeather = false, UndergroundOrders* resistance = nullptr)
    {
        const auto initial = Tick();
        const bool initialNight = watchWeather && CheckWeatherReading(7523);
        bool daylightChanged = false;
        const auto day = SnapshotDay();
        const auto speed = Data().ResolveNumber("app.speed");
        const auto previousInterval = TickInterval();
        Require(Flag("app.paused") && Flag("host.paused"), "expected a paused session before advancing");
        Click({"topbar", "button_speedup"});
        const auto interval = TickInterval();
        Require(Data().ResolveNumber("app.speed") == speed + 1 && interval < previousInterval
                    && Flag("host.paused") && Flag("app.paused") && Tick() == initial,
                "speed-up did not shorten the interval while paused");
        Click(pause);
        Until("clock unpaused", [&] { return Flag("host.paused", false) && Flag("app.paused", false); });
        stage_ = "advance the declared clock from " + day;
        CheckOfficerSources("before-clock");
        Frame(interval / 2);
        Require(Tick() == initial, "clock advanced before the first full interval");
        for (unsigned hour = 1; hour <= 24; ++hour)
        {
            std::map<std::string, runtime::ExecutionProfileRecord> totals;
            std::map<std::string, runtime::ExecutionProfileRecord> phases, scans;
            const bool traceContexts = SmokeOption("DILLEN_CONTEXT_PROFILE");
            std::optional<runtime::ExecutionProfileSession> execution;
            if (SmokeOption("DILLEN_CLOCK_PROFILE"))
                execution.emplace([&](const runtime::ExecutionProfileRecord& record) {
                    if (record.begin) return;
                    if (traceContexts && std::string_view(record.stage) == "invoke_context" && record.elapsedMicroseconds >= 1000)
                        std::cout << "DESKTOP_CALL hour=" << hour << " name="
                                  << declared_.Session()->Catalog().Describe(kernel::ContextProgramId{record.subject})
                                  << " elapsed_us=" << record.elapsedMicroseconds << '\n';
                    const bool scan = std::string_view(record.stage) == "scope_scan";
                    if (scan || std::string_view(record.stage) == "effect_phase")
                    {
                        const auto key = std::to_string(record.location.source) + ":"
                            + std::to_string(record.location.line) + ":" + std::to_string(record.location.column);
                        auto& phase = scan ? scans[key] : phases[key];
                        if (scan) phase.subject += record.subject;
                        else phase.subject = record.subject;
                        ++phase.sequence;
                        phase.elapsedMicroseconds += record.elapsedMicroseconds;
                        phase.instructions += record.instructions;
                        phase.matches += record.matches;
                        phase.replays += record.replays;
                        phase.conflicts += record.conflicts;
                        phase.commands += record.commands;
                        return;
                    }
                    auto& sum = totals[record.stage];
                    ++sum.sequence;
                    sum.elapsedMicroseconds += record.elapsedMicroseconds;
                    if (std::string_view(record.stage).find("parallel_") == 0) sum.subject += record.subject;
                    sum.commands += record.commands;
                });
            const auto start = Clock::now();
            Frame(hour == 1 ? interval / 2 : interval);
            const auto& report = declared_.Session()->Runtime().LastTickAlgorithms();
            if (execution)
            {
                const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start);
                execution.reset();
                std::cout << "DESKTOP_HOUR hour=" << hour << " elapsed_us=" << elapsed.count() << '\n';
                for (const auto& [name, sum] : totals)
                    std::cout << "DESKTOP_SPAN hour=" << hour << " stage=" << name << " count=" << sum.sequence
                              << " inclusive_us=" << sum.elapsedMicroseconds << " commands=" << sum.commands
                              << " items=" << sum.subject << '\n';
                for (const auto& [location, scan] : scans)
                    if (scan.elapsedMicroseconds >= 5000 || scan.subject >= 50000)
                        std::cout << "DESKTOP_SCAN hour=" << hour << " origin=" << location
                                  << " candidates=" << scan.subject << " count=" << scan.sequence
                                  << " inclusive_us=" << scan.elapsedMicroseconds << " instructions=" << scan.instructions
                                  << " matches=" << scan.matches << '\n';
                for (const auto& [location, phase] : phases)
                    if (hour == 24 || phase.elapsedMicroseconds >= 10000)
                        std::cout << "DESKTOP_PHASE hour=" << hour << " origin=" << location
                                  << " depth=" << phase.subject << " count=" << phase.sequence
                                  << " inclusive_us=" << phase.elapsedMicroseconds << " commands=" << phase.commands
                                  << " instructions=" << phase.instructions << " matches=" << phase.matches
                                  << " accepted=" << phase.replays << " conflicts=" << phase.conflicts << '\n';
                for (const auto& invocation : report.invocations)
                    if (!invocation || invocation.budget.elapsedMicroseconds >= 10000)
                        std::cout << "DESKTOP_ALGORITHM hour=" << hour << " id=" << invocation.algorithm.value
                                  << " elapsed_us=" << invocation.budget.elapsedMicroseconds
                                  << " instructions=" << invocation.budget.instructionsConsumed
                                  << " fault=" << static_cast<int>(invocation.faultCode)
                                  << " source=" << invocation.sourceSpan.begin.source
                                  << " line=" << invocation.sourceSpan.begin.line << ' ' << invocation.message << std::endl;
            }
            Require(Tick() == initial + hour && Flag("app.paused", false) && Flag("host.paused", false),
                    "expected one tick per published interval at hour " + std::to_string(hour));
            for (const auto& invocation : report.invocations)
                if (!invocation)
                    throw std::runtime_error("algorithm " + std::to_string(invocation.algorithm.value)
                        + " failed at tick " + std::to_string(Tick()) + " source "
                        + std::to_string(invocation.sourceSpan.begin.source) + ":"
                        + std::to_string(invocation.sourceSpan.begin.line) + " " + invocation.message);
            Require((SnapshotDay() == day) == (hour < 24), "unexpected day boundary at hour " + std::to_string(hour));
            if (resistance)
            {
                resistance->CheckHour(hour);
                if (hour == 24)
                {
                    resistance->ChangeHuman(resistance->player.actor);
                    Frame();
                }
            }
            CheckOfficerSources("hour");
            if (hour == 24)
            {
                const auto daily = kernel::StableAlgorithmId("dillen.world.daily_update");
                const auto result = std::find_if(report.invocations.begin(), report.invocations.end(),
                    [&](const auto& entry) { return entry.algorithm == daily; });
                Require(result != report.invocations.end(), "calendar advanced without a daily update");
                Require(static_cast<bool>(*result), "daily update failed: " + result->message);
                CheckSupplyReceipts();
            }
            if ((!battleWatches_.empty() || airEncounter_ || seaEncounter_ || landing_) && hour == 24 && Flag("event.open"))
            {
                Click(pause);
                Until("manual pause with pending events", [&] { return !Busy() && Flag("host.paused") && Flag("app.paused"); });
                ResolveScheduledChoices();
            }
            if (!battleWatches_.empty()) CheckBattleFrame();
            if (airEncounter_ && !airEncounter_->withdrawn) airEncounter_->Observe();
            if (seaEncounter_ && !seaEncounter_->verified) seaEncounter_->Inspect();
            if (drop_ && (!drop_->landed || (drop_->opposed && !drop_->modifiers))) drop_->Observe();
            if (landing_ && !landing_->ashore) ObserveLanding();
            if (Tick() == 48 && SmokeOption("DILLEN_SMOKE_XINJIANG")) CheckXinjiangAssembly(true);
            if (watchWeather)
            {
                if (CheckWeatherReading(7523) != initialNight) daylightChanged = true;
                Require(Flag("event.open") || Visible({"province_view", "day_night"}),
                    "B15 lost day/night indicator at hour " + std::to_string(hour));
            }
        }
        Require(!watchWeather || daylightChanged, "B15 Changde day/night strip never changed in 24 hours");
        if (!Flag("host.paused")) Click(pause);
        Until("pause takes effect", [&] { return !Busy() && Flag("host.paused") && Flag("app.paused"); });
        ResolveScheduledChoices();
        const auto frozen = Tick();
        const auto frozenDate = Text("app.date");
        Frame(interval + 0.1);
        Require(frozen == initial + 24 && Tick() == frozen && Text("app.date") == frozenDate
                    && Flag("host.paused") && Flag("app.paused"), "clock changed while pausing or paused");
        std::cout << "desktop session: " << day << " -> " << frozenDate << " tick=" << frozen
                  << " interval=" << interval << "s" << std::endl;
        return frozen;
    }
    fs::path UnusedSlot(const fs::path& root) const
    {
        const auto leaf = fs::u8path(Text("input.save"));
        Require(!leaf.empty() && !leaf.has_parent_path() && !leaf.has_root_path() && leaf != "." && leaf != ".."
                    && leaf.string().find_first_of("/\\:") == std::string::npos, "unsafe or empty published save slot");
        const auto slot = root / leaf;
        Require(fs::symlink_status(slot).type() == fs::file_type::not_found && fs::is_empty(root),
                "refusing to overwrite a slot or use a nonempty save root: " + slot.string());
        return slot;
    }

    template <class Action>
    void InPanel(std::string_view panel, std::string_view button, std::string_view windowName, Action action)
    {
        const Control open{"topbar", button}, close{windowName, "close_button"};
        stage_ = "open " + std::string(panel);
        CheckPublishedFrame();
        Require(!Busy() && Flag("app.console", false) && Text("app.panel") == "none" && !Visible(close),
                std::string(panel) + " was not closed before the topbar click");
        Click(open);
        Until(std::string(panel) + " panel", [&] {
            return !Busy() && Text("app.panel") == panel && Visible(close);
        });
        action();
        Require(Text("app.panel") == panel && Visible(close), std::string(panel) + " closed during its interactions");
        Click(close);
        Until(std::string(panel) + " panel closed", [&] {
            return !Busy() && Text("app.panel") == "none" && !Visible(close) && Visible(open);
        });
        std::cout << "desktop session: " << panel << " opened and closed; status='' tick=" << Tick() << std::endl;
    }

    void CheckTerritoryBars()
    {
        const auto owners = kernel::StableRelationTypeId("dillen.country.owns_region");
        const auto controllers = kernel::StableRelationTypeId("dillen.country.controls_region");
        const auto& relations = declared_.Session()->Runtime().Query().Relations();
        const auto view = Text("diplomacy.country_view");
        std::size_t verified = 0;
        std::size_t fallback = 0;
        for (int index = 0; index < 12 && (verified < 7 || !fallback); ++index)
        {
            const auto* rows = Data().FindList(view);
            if (!rows || static_cast<std::size_t>(index) >= rows->size()) break;
            const auto& row = rows->items[index];
            const auto tag = std::get<std::string>(*row.Find("dip.country_tag"));
            const kernel::EntityId country{row.id};
            const auto& owned = relations.Outgoing(owners, country);
            const Control button{"country_diplomacy", "country_button", "country_listbox", index};
            if (owned.empty() || !Visible(button)) continue;
            if (Text("dip.selected_tag") != tag) Click(button);
            Until("territory bar " + tag, [&] { return !Busy() && Text("dip.selected_tag") == tag; });
            Require(Flag("dip.retained_vp_share.available"), "missing territory bar for " + tag);
            const double points = Data().ResolveNumber("dip.victory.owned");
            double expected = 0;
            if (points > 0) expected = Data().ResolveNumber("dip.victory.held") / points;
            else
            {
                std::size_t held = 0;
                for (const auto edge : owned)
                {
                    const auto* province = relations.Find(edge);
                    Require(province != nullptr, "missing owner edge for " + tag);
                    for (const auto control : relations.Incoming(controllers, province->target))
                        if (relations.Find(control)->source == country) ++held;
                }
                expected = static_cast<double>(held) / owned.size();
                ++fallback;
            }
            const auto retained = Data().ResolveNumber("dip.retained_vp_share");
            Require(std::abs(retained - expected) < 0.00011, "wrong retained share for " + tag);
            std::cout << "desktop session: territory " << tag << " points=" << points << " retained=" << retained << std::endl;
            ++verified;
        }
        Require(verified >= 7 && fallback && fallback < verified, "did not cover both territory bar rules");
    }

    void CheckDiplomacy()
    {
        const auto* decisions = Data().FindList("player.decisions.rows");
        Require(decisions && !decisions->empty(), "opening diplomacy has no decision");
        const auto findDecision = [](const auto& rows, std::string_view identity) {
            return std::find_if(rows.items.begin(), rows.items.end(), [&](const auto& item) {
                const auto* key = std::get_if<std::string>(item.Find("identity"));
                return key && *key == identity;
            });
        };
        for (const auto& item : decisions->items)
        {
            const auto* potential = item.Find("visible");
            Require(potential && presentation::gui::GuiDataValueToBool(*potential),
                "diplomacy published a row outside its potential");
        }
        const auto early = findDecision(*decisions, "NanChang_war_JiangXi_Commist");
        Require(findDecision(*decisions, "China_CivilWar3") == decisions->items.end(),
            "civil-war stage offered before its global flag");
        if (SecondBookmark())
            Require(early == decisions->items.end(), "expired pre-1935 decision still shown");
        else
            Require(early != decisions->items.end() && early->Find("eligible")
                && !presentation::gui::GuiDataValueToBool(*early->Find("eligible")),
                "expected visible decision with unmet allow: NanChang_war_JiangXi_Commist");
        const auto visible = std::find_if(decisions->items.begin(), decisions->items.end(), [](const auto& row) {
            const auto* value = row.Find("visible");
            return value && presentation::gui::GuiDataValueToBool(*value);
        });
        Require(visible != decisions->items.end(), "no visible decision at the opening bookmark");
        const auto* identity = std::get_if<std::string>(visible->Find("identity"));
        Require(identity && !identity->empty(), "decision has no stable identity");
        const auto decision = *identity;
        const auto rowIndex = static_cast<int>(visible - decisions->items.begin());
        const auto title = visible->text;
        const auto beforeManpower = Text("player.manpower");
        const Control dismiss{"DecisionPreview", "EventOptionButton", "decision_preview_controls", 0};
        for (const auto* widget : {"name", "info_icon"})
        {
            std::cout << "desktop session: inspecting decision=" << decision << " control=" << widget
                      << " row=" << rowIndex << std::endl;
            Click({"country_diplomacy", widget, "decisions_listbox", rowIndex});
            Until("inspect decision " + decision, [&] {
                return !Busy() && Flag("decisions.preview.open") && Text("decisions.preview.title") == title
                    && Visible(dismiss);
            });
            Require(!Flag("event.open") && !Flag("dip.offer.open") && Text("player.manpower") == beforeManpower
                    && !Visible({"DefaultDiplomacyDialog", "AgreeButton"}), "inspection submitted a decision or opened diplomacy");
            Click(dismiss);
            Until("dismiss decision preview", [&] { return !Busy() && Flag("decisions.preview.open", false) && !Visible(dismiss); });
        }
        std::cout << "desktop session: decision preview=" << decision << std::endl;
        const auto countryView = Text("diplomacy.country_view");
        const auto* rows = Data().FindList(countryView);
        Require(rows && !rows->empty(), "diplomacy did not publish country rows: " + countryView
                    + " rows=" + (rows ? std::to_string(rows->size()) : "missing"));
        const auto allCount = rows->size();
        const bool checkMail = SecondBookmark() && SmokeOption("DILLEN_SMOKE_MAIL");
        activeCountries_.clear();
        for (const auto& candidate : rows->items)
        {
            const auto* tag = std::get_if<std::string>(candidate.Find("dip.country_tag"));
            Require(tag && !tag->empty(), "active country has no tag");
            activeCountries_.push_back(*tag);
            if (checkMail && *tag == "NEP") mailSender_ = candidate.id;
        }
        if (checkMail) Require(mailSender_ != 0, "missing source for incoming proposal");
        const auto* flag = std::get_if<std::string>(rows->items.front().Find("dip.flag"));
        Require(flag && !flag->empty() && Visible({"country_diplomacy", "country_icon", "country_listbox", 0}),
            "first country flag is missing before selecting a target");
        std::optional<Row> target;
        for (std::size_t index = 0; index < rows->items.size(); ++index)
        {
            const auto& item = rows->items[index];
            const auto* tag = std::get_if<std::string>(item.Find("dip.country_tag"));
            Control control{"country_diplomacy", "country_button", "country_listbox", static_cast<int>(index)};
            if (!tag || tag->empty() || *tag == "CHI" || std::to_string(item.id) == Text("dip.selected_id") || !Visible(control)) continue;
            target = Row{control, *tag, std::to_string(item.id)};
            break;
        }
        Require(target.has_value(), "no hittable foreign diplomacy country row in " + countryView);
        Click(target->control);
        Until("diplomacy target " + target->value, [&] {
            return !Busy() && Text("dip.selected_id") == target->id && Text("dip.selected_tag") == target->value
                && Visible({"country_diplomacy", "country_info"});
        });
        Require(Flag("selected.available") && !Text("dip.name").empty()
                && Visible({"country_diplomacy", "label_nation"}),
                "selected country did not publish its localized identity");
        Require(Flag("dip.current_relation.available") && Flag("dip.threat_us.available") && Flag("dip.threat_them.available")
                && !Text("dip.threat_us_text").empty() && !Text("dip.threat_them_text").empty()
                && Flag("dip.highest.available") && !Text("dip.highest.tag").empty() && !Text("dip.highest_text").empty(),
                "selected country did not publish standing or directional threat");
        const auto inspectActions = [&] {
            const auto* choices = Data().FindList("diploaction_list");
            Require(choices && !choices->empty(), "selected country has no diplomacy action list");
            std::optional<Control> inspect;
            std::optional<Control> licence;
            std::optional<Control> trade;
            std::string kind;
            std::cout << "desktop session: actions " << Text("dip.selected_tag");
            for (std::size_t index = 0; index < choices->items.size(); ++index)
            {
                const auto& item = choices->items[index];
                const auto* identity = std::get_if<std::string>(item.Find("dip.kind"));
                const auto* enabled = std::get_if<bool>(item.Find("dip.enabled"));
                Require(identity && enabled, "diplomacy row has no kind or permission");
                std::cout << " " << *identity << "=" << *enabled;
                if (*enabled && *identity == "buy_licence")
                    licence = Control{"country_diplomacy", "button_diploaction", "diploaction_list", static_cast<int>(index)};
                if (*enabled && *identity == "trade")
                    trade = Control{"country_diplomacy", "button_diploaction", "diploaction_list", static_cast<int>(index)};
                if (*enabled && (*identity == "non_aggression" || *identity == "request_access" || *identity == "guarantee"))
                {
                    inspect = Control{"country_diplomacy", "button_diploaction", "diploaction_list", static_cast<int>(index)};
                    kind = *identity;
                    if (kind == "non_aggression") break;
                }
            }
            std::cout << std::endl;
            if (!inspect) return false;
            if (SecondBookmark() && trade)
            {
                const auto before = Text("player.diplomacy");
                Click(*trade);
                Until("trade draft", [&] {
                    return !Busy() && Flag("dip.trade.open") && Flag("diplomacy.trade.draft.trade.can_edit")
                        && Visible({"TradeDiplomacyDialog", "DeclineButton"});
                });
                const auto places = [&] {
                    std::vector<std::string> values;
                    for (const auto* key : {"crude_oil", "fuel", "supplies", "metal", "energy", "rare_materials"})
                        values.push_back(Text(std::string("diplomacy.trade.draft.trade.") + key + ".place"));
                    return values;
                };
                const auto original = places();
                Click({"TradeDiplomacyDialog", "landslider_downButton"});
                Until("trade quantity", [&] { return !Busy() && Flag("dip.trade.open") && places() != original; });
                Click({"TradeDiplomacyDialog", "DeclineButton"});
                Until("discard trade draft", [&] {
                    return !Busy() && Flag("dip.trade.open", false) && !Flag("diplomacy.trade.draft.available")
                        && !Visible({"TradeDiplomacyDialog", "DeclineButton"});
                });
                Require(before == Text("player.diplomacy"), "trade draft charged the player");
            }
            if (SecondBookmark() && licence)
            {
                const auto before = Text("player.diplomacy");
                Click(*licence);
                Until("licence catalogue", [&] {
                    return !Busy() && Flag("dip.licence.open") && Visible({"LicenceDialog", "DeclineButton"});
                });
                Click({"LicenceDialog", "serial_plus"});
                Until("licence series", [&] { return !Busy() && Text("licence.draft.serial") == "2"; });
                Click({"LicenceDialog", "paralell_plus"});
                Until("licence parallel count", [&] { return !Busy() && Text("licence.draft.parallel") == "2"; });
                Click({"LicenceDialog", "DeclineButton"});
                Until("dismiss licence draft", [&] {
                    return !Busy() && Flag("dip.licence.open", false) && !Visible({"LicenceDialog", "DeclineButton"});
                });
                Require(before == Text("player.diplomacy"), "licence preview charged the player");
            }
            Click(*inspect);
            Until("diplomacy preview " + kind, [&] {
                return !Busy() && Flag("dip.offer.open") && Text("dip.offer.kind") == kind
                    && Flag("diplomacy.dialog.offer_next.accept") && Visible({"DefaultDiplomacyDialog", "AgreeButton"});
            });
            if (SnapshotDay() == "1936.1.1")
            {
                const auto before = Text("player.diplomacy");
                Click({"DefaultDiplomacyDialog", "AgreeButton"});
                Until("sent treaty proposal", [&] {
                    return !Busy() && Flag("dip.offer.open", false) && !Text("player.diplomacy").empty()
                        && Text("player.diplomacy") != before;
                });
                std::cout << "desktop session: submitted " << kind << " diplomacy=" << before << "->" << Text("player.diplomacy") << std::endl;
            }
            else
            {
                Click({"DefaultDiplomacyDialog", "DeclineButton"});
                Until("dismiss treaty proposal", [&] { return !Busy() && Flag("dip.offer.open", false); });
            }
            return true;
        };
        if (!inspectActions())
        {
            Click({"country_diplomacy", "country_button", "country_listbox", 6});
            Until("alternate diplomatic target", [&] { return !Busy() && Text("dip.selected_id") != target->id; });
            Require(inspectActions(), "no inspectable bilateral action on either target");
            Click(target->control);
            Until("restore diplomatic target", [&] { return !Busy() && Text("dip.selected_id") == target->id; });
        }
        Click({"country_diplomacy", "toggle_diploview_button_relation"});
        Until("diplomacy relations tab", [&] {
            return !Busy() && Flag("dip.relations_tab") && Flag("dip.info_tab", false)
                && Visible({"country_diplomacy", "relation_list_window"});
        });
        const auto* relations = Data().FindList(Text("desktop.relation_view"));
        Require(relations && !relations->empty(), "relations tab has no published rows");
        Click({"country_diplomacy", "toggle_diploview_button_country"});
        Until("diplomacy country tab", [&] {
            return !Busy() && Flag("dip.info_tab") && Flag("dip.relations_tab", false);
        });
        Click({"country_diplomacy", "faction_symbol_big_button", "diplomacy.factions", 1});
        Until("diplomacy faction filter", [&] {
            const auto* filtered = Data().FindList(Text("diplomacy.country_view"));
            return !Busy() && Text("dip.filter.mode") == "faction" && Text("dip.filter.faction") == "allies"
                && filtered && !filtered->empty() && filtered->size() < allCount;
        });
        Click({"country_diplomacy", "continent_button", "diplomacy.continents", 3});
        Until("diplomacy second row continent filter", [&] {
            const auto* filtered = Data().FindList(Text("diplomacy.country_view"));
            return !Busy() && Text("dip.filter.mode") == "continent" && Text("dip.filter.continent") == "north_america"
                && filtered && !filtered->empty() && filtered->size() < allCount;
        });
        Click({"country_diplomacy", "self_button"});
        Until("diplomacy self filter", [&] {
            if (Busy() || Text("dip.filter.mode") != "self") return false;
            const auto* filtered = Data().FindList(Text("diplomacy.country_view"));
            if (!filtered || filtered->size() != 1) return false;
            const auto* tag = std::get_if<std::string>(filtered->items.front().Find("dip.country_tag"));
            return tag && *tag == "CHI" && Visible({"country_diplomacy", "country_button", "country_listbox", 0});
        });
        Click({"country_diplomacy", "all_button"});
        Until("diplomacy all countries restored", [&] {
            const auto* restored = Data().FindList(Text("diplomacy.country_view"));
            return !Busy() && Text("dip.filter.mode") == "all" && Text("diplomacy.country_view") == countryView
                && restored && restored->size() == allCount;
        });
        const auto selectFlag = [&](std::string_view source, std::string_view list, std::string_view widget) {
            const auto* choices = Data().FindList(source);
            Require(choices && !choices->empty(), "no published flag rows for " + std::string(source));
            std::optional<Row> choice;
            for (std::size_t index = 0; index < choices->items.size(); ++index)
            {
                const auto& item = choices->items[index];
                const auto* tag = std::get_if<std::string>(item.Find("dip.country_tag"));
                const auto* sprite = std::get_if<std::string>(item.Find("dip.flag"));
                Control control{"country_diplomacy", widget, list, static_cast<int>(index)};
                if (!tag || tag->empty() || *tag == "CHI" || !sprite || sprite->empty()
                    || *tag == Text("dip.selected_tag") || !Visible(control)) continue;
                choice = Row{control, *tag, std::to_string(item.id)};
                break;
            }
            Require(choice.has_value(), "no hittable flag in " + std::string(source));
            Click(choice->control);
            Until("diplomacy " + std::string(widget) + " selected " + choice->value, [&] {
                return !Busy() && Text("dip.selected_id") == choice->id && Text("dip.selected_tag") == choice->value
                    && Flag("selected.available") && !Text("dip.name").empty();
            });
        };
        if (SmokeOption("DILLEN_SMOKE_TERRITORY")) CheckTerritoryBars();
        selectFlag("diplomacy.members.sorted", "faction_box", "faction_button");
        selectFlag("diplomacy.assembly.alignment", "diplomacy.assembly.alignment", "alignment_button");
        std::cout << "desktop session: diplomacy selected=" << target->value << " id=" << target->id
                  << " countries=" << allCount << "->1->" << allCount << std::endl;
        const std::string introduction = SecondBookmark() ? "introduction_chi" : "introduction_chif";
        const std::string eventId = SecondBookmark() ? "1000002" : "1001118";
        const std::string picture = SecondBookmark() ? "1936begin_CHI" : "1933begin_CHI";
        const auto* current = Data().FindList("player.decisions.rows");
        Require(current != nullptr, "opening decision directory lost after selecting a diplomatic target");
        const auto intro = std::find_if(current->items.begin(), current->items.end(), [&](const auto& item) {
            const auto* key = std::get_if<std::string>(item.Find("identity"));
            const auto* allowed = item.Find("eligible");
            return key && *key == introduction && allowed && presentation::gui::GuiDataValueToBool(*allowed);
        });
        Require(intro != current->items.end(), "missing eligible opening decision " + introduction);
        Click({"country_diplomacy", "select_button", "decisions_listbox", static_cast<int>(intro - current->items.begin())});
        const Control acknowledge{"EventWindow", "EventOptionButton", "event_options", 0};
        Until("direct decision event " + eventId, [&] {
            return !Busy() && Flag("event.open") && Text("event.identity") == eventId && Visible(acknowledge);
        });
        Require(!Flag("dip.offer.open") && !Flag("decisions.preview.open") && Text("player.manpower") == "1500"
                && Text("event.fields.picture") == picture && Text("event.fields.desc") == introduction
                && Text("event.fields.subtitle") == "introduction_chi_subtitle",
            "opening decision did not publish its actual event fields and effects");
        Click(acknowledge);
        Until("acknowledge decision event", [&] { return !Busy() && !Flag("event.open") && !Visible(acknowledge); });
        const auto* refreshed = Data().FindList("player.decisions.rows");
        Require(refreshed && findDecision(*refreshed, introduction) == refreshed->items.end(),
            "spent introduction remained visible in the open decision directory");
        std::cout << "desktop session: decision " << introduction << " event=" << eventId << " picture=" << picture
                  << " manpower=" << Text("player.manpower") << std::endl;
    }

    void CheckAllocationSlider(std::string_view windowName, std::string_view listName, std::string_view source,
                               std::string_view liveSource, std::string_view fractionKey,
                               std::string_view canMoreKey, std::string_view canLessKey, double scale,
                               std::string_view capacityKey = {})
    {
        const auto value = [&](std::uint64_t id) {
            const auto* live = Data().FindList(liveSource);
            Require(live != nullptr, "missing live allocation list: " + std::string(liveSource));
            for (const auto& row : live->items)
            {
                if (row.id != id) continue;
                const auto* field = row.Find(fractionKey);
                Require(field && (std::get_if<double>(field) || std::get_if<std::int64_t>(field)),
                        "missing numeric allocation for " + std::string(liveSource) + " row=" + std::to_string(id));
                const auto* capacity = capacityKey.empty() ? nullptr : row.Find(capacityKey);
                Require(capacityKey.empty() || capacity, "allocation row is missing its capacity");
                const auto denominator = capacity ? presentation::gui::GuiDataValueToNumber(*capacity) : scale;
                Require(std::isfinite(denominator) && denominator > 0, "invalid allocation scale");
                const auto number = presentation::gui::GuiDataValueToNumber(*field) / denominator;
                Require(std::isfinite(number) && number >= 0 && number <= 1, "invalid allocation fraction");
                return number;
            }
            throw std::runtime_error("missing live allocation row=" + std::to_string(id) + " in " + std::string(liveSource));
        };
        const auto* rows = Data().FindList(source);
        Require(rows && !rows->empty(), "missing allocation slider rows: " + std::string(source));
        Control first{windowName, "", listName}, reverse{windowName, "", listName};
        std::uint64_t selectedId = 0;
        double before = 0;
        bool increase = false;
        for (std::size_t index = 0; index < rows->items.size(); ++index)
        {
            const auto& row = rows->items[index];
            if (!row.id) continue;
            const auto* more = row.Find(canMoreKey), *less = row.Find(canLessKey);
            const auto current = value(row.id);
            const bool canMore = more && presentation::gui::GuiDataValueToBool(*more) && current < 1;
            const bool canLess = less && presentation::gui::GuiDataValueToBool(*less) && current > 0;
            if (!canMore && !canLess) continue;
            first.widget = canMore ? "ds_downButton" : "ds_upButton";
            reverse.widget = canMore ? "ds_upButton" : "ds_downButton";
            first.index = reverse.index = static_cast<int>(index);
            if (!Visible(first) || !Visible(reverse)) continue;
            selectedId = row.id;
            before = current;
            increase = canMore;
            break;
        }
        Require(selectedId != 0, "no hittable, editable allocation slider in " + std::string(windowName)
                    + "/" + std::string(listName) + " from " + std::string(source));
        const auto trace = [&](const char* phase) {
            const auto* current = Data().FindList(liveSource);
            if (!current) return;
            for (const auto& row : current->items)
            {
                if (row.id != selectedId) continue;
                std::cout << "desktop session: allocation " << phase << " row=" << row.id;
                for (const auto* key : {"slot", "title", "amount", "more", "less", "share", "encoded", "locked",
                                        "baseline_capacity", "baseline_locks", "limit_fraction", "economy.ic_show_limit"})
                    if (const auto* item = row.Find(key))
                        std::cout << ' ' << key << '=' << presentation::gui::GuiDataValueToText(*item);
                std::cout << std::endl;
            }
        };
        trace("before");
        Click(first);
        trace("after");
        std::cout << "desktop session: step " << first.Name() << " id=" << selectedId << " before=" << before
                  << " after=" << value(selectedId) << std::endl;
        Until("committed allocation change " + first.Name(), [&] {
            if (Busy()) return false;
            return increase ? value(selectedId) > before : value(selectedId) < before;
        });
        const auto changed = value(selectedId);
        rows = Data().FindList(source);
        Require(rows && static_cast<std::size_t>(reverse.index) < rows->size()
                    && rows->items[reverse.index].id == selectedId, "allocation slider row changed after the first click");
        const auto* enabled = rows->items[reverse.index].Find(increase ? canLessKey : canMoreKey);
        Require(enabled && presentation::gui::GuiDataValueToBool(*enabled), "reverse allocation adjustment is disabled");
        Click(reverse);
        Until("reverse allocation change " + reverse.Name(), [&] {
            if (Busy()) return false;
            return increase ? value(selectedId) < changed : value(selectedId) > changed;
        });
        const auto reversed = value(selectedId);
        rows = Data().FindList(source);
        Require(rows && static_cast<std::size_t>(first.index) < rows->size() && rows->items[first.index].id == selectedId,
                "allocation slider row changed before dragging");
        const Control thumb{windowName, "ds_SliderButton", listName, first.index};
        const Control track{windowName, "ds_TrackButton", listName, first.index};
        const bool dragIncreases = DragSlider(thumb, track);
        Until("committed dragged allocation " + thumb.Name(), [&] {
            if (Busy()) return false;
            return dragIncreases ? value(selectedId) > reversed : value(selectedId) < reversed;
        });
        std::cout << "desktop session: allocation " << windowName << " row=" << selectedId << " fraction="
                  << before << "->" << changed << "->" << reversed << " drag->" << value(selectedId) << std::endl;
    }

    void CheckResearchTabs()
    {
        Require(Flag("research.open") && Text("research.folder") == "infantry_folder", "research did not open on infantry");
        const auto* cards = Data().FindList("tech_tree");
        const auto* knowledge = Data().FindList("research.knowledge_sorted");
        Require(cards && cards->size() > 1 && knowledge && knowledge->size() > 1,
                "technology and knowledge rows must not collapse to the country");
        std::cout << "desktop session: research cards=" << cards->size() << " knowledge=" << knowledge->size() << std::endl;
        Require(Visible({"country_technology", "name", "research.tree_cards", 1}), "second technology card is missing");
        for (const auto& tab : {std::pair{"techtree_armour_folder", "armour_folder"},
                                std::pair{"techtree_industry_folder", "industry_folder"},
                                std::pair{"techtree_infantry_folder", "infantry_folder"}})
        {
            Require(Text("research.folder") != tab.second, "research tab was already selected before its click");
            Click({"country_technology", tab.first});
            Until(std::string("research tab ") + tab.second, [&] {
                return !Busy() && Flag("research.open") && Text("research.folder") == tab.second;
            });
        }
        const auto* military = Data().FindList("tech_tree");
        Require(military && !military->empty(), "infantry cards missing after tab switch");
        std::optional<Row> candidate;
        for (std::size_t index = 0; index < military->size(); ++index)
        {
            const auto& item = military->items[index];
            const auto* available = item.Find("economy.can_start");
            const auto* key = std::get_if<std::string>(item.Find("research.key"));
            if (!key || !available || !presentation::gui::GuiDataValueToBool(*available)) continue;
            const Control card{"country_technology", "name", "research.tree_cards", static_cast<int>(index)};
            if (!Visible(card)) continue;
            candidate = Row{card, *key, std::to_string(item.id)};
            break;
        }
        Require(candidate.has_value(), "no startable infantry card in opening scenario");
        Click(candidate->control);
        Until("open research detail " + candidate->value, [&] {
            return !Busy() && Text("research.selected_key") == candidate->value && Flag("research.detail.available")
                && Visible({"country_technology", "start"});
        });
        const auto effectText = Text("research.effects");
        const auto effectHint = Text("research.effects_tooltip");
        Require(effectText.find("\\n") == std::string::npos && effectHint.find("\\n") == std::string::npos,
                "technology effects contain undecoded newlines");
        std::cout << "desktop session: effect bytes=" << effectText.size() << " hint bytes=" << effectHint.size() << std::endl;
        Click({"country_technology", "start"});
        Until("enqueue " + candidate->value, [&] {
            const auto* queue = Data().FindList("research.queue");
            if (Busy() || !queue || queue->empty()) return false;
            const auto* key = std::get_if<std::string>(queue->items.front().Find("research.key"));
            return key && *key == candidate->value && Visible({"country_technology", "cancel", "current_research", 0});
        });
        Click({"country_technology", "cancel", "current_research", 0});
        Until("remove " + candidate->value, [&] {
            const auto* queue = Data().FindList("research.queue");
            return !Busy() && (!queue || queue->empty());
        });
    }

    void CheckConsoleFailure()
    {
        const Control edit{"console_wnd", "console_edit"}, agree{"DefaultInfoDialog", "AgreeButton"};
        Require(Text("desktop.status").empty() && Text("app.panel") == "none" && !Visible(agree),
                "console failure case must start without a panel or error dialog");
        const auto day = SnapshotDay(), player = Text("session.player_tag");
        Key(DILLEN_GUI_KEY_UNKNOWN, 53);
        Until("console for the unknown command", [&] { return !Busy() && Flag("app.console") && Visible(edit); });
        Click(edit);
        const std::string command = "desktop_scenario_unknown_command";
        const std::string diagnostic = "unknown declared console command: " + command;
        TypeConsole(command);
        Until("typed unknown command in the visible console", [&] { return Text("console.input") == command; });
        Key(DILLEN_GUI_KEY_ENTER, 40);
        Until("unknown command diagnostic in the console", [&] {
            const auto* lines = Data().FindList("console.lines");
            return !Busy() && Text("console.input").empty() && lines && lines->size() >= 2
                && lines->items[lines->size() - 2].text == command && lines->items.back().text == diagnostic;
        });
        Require(Flag("app.console") && Visible(edit) && !Visible(agree), "unknown command escaped the console");
        std::cout << "desktop session: expected console diagnostic='" << diagnostic << "'" << std::endl;
        Key(DILLEN_GUI_KEY_UNKNOWN, 53);
        Until("world controls after the rejected console command", [&] {
            return !Busy() && Flag("app.world") && Flag("app.console", false) && Text("app.panel") == "none"
                && !Visible(edit) && Visible({"topbar", "topbarbutton_politics"});
        });
        Require(SnapshotDay() == day && Text("session.player_tag") == player, "unknown command changed the world date or player");
    }

    void CheckBuilders()
    {
        const auto inspect = [&](std::string_view button, std::string_view window, bool design = false) {
            const Control back{window, "cancel"};
            const Control main{"country_production", "close_button"};
            Click({"country_production", button});
            Until("open " + std::string(window), [&] { return !Busy() && Visible(back) && !Visible(main); });
            const auto* entries = Data().FindList(design ? "division.sorted" : "production.sorted");
            Require(entries != nullptr, "missing candidate list in " + std::string(window));
            const auto count = entries->size();
            std::cout << "desktop session: " << window << " candidates=" << count
                      << " selected=" << Text("production.selection.key") << " ic=" << Text("builder.cost_ic")
                      << " price=" << Text("builder.selected_price.ic") << " status=" << Text("builder.selected_price.status") << std::endl;
            if (count)
            {
                const Control entry{design ? "brigade_picker" : window, "select", "queue", 0};
                Require(Visible(entry), "first candidate not rendered in " + std::string(window));
                if (!design)
                {
                    Require(!Text("production.selection.key").empty(), "missing highlighted model in " + std::string(window));
                    const auto* key = std::get_if<std::string>(entries->items.front().Find("key"));
                    Require(key && !key->empty(), "empty model key");
                    const auto expected = *key;
                    Click(entry);
                    Until("select " + expected, [&] { return !Busy() && Text("production.selection.key") == expected; });
                    Require(Text("builder.selected_price.status") == "ok" && !Text("builder.cost_ic").empty(),
                            "selected model has no industrial quote: " + expected);
                }
            }
            if (design)
            {
                if (SmokeOption("DILLEN_SMOKE_REPEAT_BRIGADE"))
                {
                    for (const std::string column : {"off", "ic", "mp", "time", "prio"})
                    {
                        const auto buttonName = "sort_" + column;
                        bool firstDirection = false;
                        for (int pass = 0; pass < 2; ++pass)
                        {
                            Click({"brigade_picker", buttonName});
                            Until("sort brigades by " + column, [&] {
                                const auto* rows = Data().FindList("division.sorted");
                                return !Busy() && Visible(back) && Text("division.sort.column") == column
                                    && rows && rows->size() == count
                                    && (pass == 0 || Flag("division.sort.ascending") != firstDirection);
                            });
                            firstDirection = Flag("division.sort.ascending");
                            std::optional<std::int64_t> previous;
                            for (const auto& candidate : Data().FindList("division.sorted")->items)
                            {
                                const auto* known = candidate.Find("sort_known");
                                const auto* value = candidate.Find("sort_value");
                                Require(known && value && std::holds_alternative<std::int64_t>(*value),
                                        "missing brigade sort key: " + column);
                                if (const auto* available = std::get_if<bool>(known); available && !*available) continue;
                                const auto current = std::get<std::int64_t>(*value);
                                Require(!previous || *previous <= current, "unordered brigade column: " + column);
                                previous = current;
                            }
                        }
                    }
                    std::cout << "desktop session: brigade officer, IC, manpower, time and priority sorting passed" << std::endl;
                }
                const auto before = BuildQueue();
                for (int index = 0; index < 2; ++index)
                {
                    Click({"brigade_picker", "select", "queue", index});
                    Until("add brigade " + std::to_string(index), [&] {
                        const auto* parts = Data().FindList("division.parts");
                        return !Busy() && parts && parts->size() == static_cast<std::size_t>(index + 1)
                            && Text("division.state.size") == std::to_string(index + 1);
                    });
                }
                Require(Visible(back) && !Visible(main) && Flag("division.open"), "adding a second brigade closed the designer");
                if (Data().ResolveNumber("division.maximum") >= 3 && SmokeOption("DILLEN_SMOKE_REPEAT_BRIGADE"))
                {
                    Click({"brigade_picker", "select", "queue", 0});
                    Until("add repeated brigade", [&] {
                        const auto* parts = Data().FindList("division.parts");
                        return !Busy() && parts && parts->size() == 3 && Visible(back);
                    });
                    Click({"division_designer", "cancel", "brigade_queue", 0});
                    Until("remove one brigade", [&] {
                        const auto* parts = Data().FindList("division.parts");
                        return !Busy() && parts && parts->size() == 2 && Visible(back);
                    });
                }
                Require(Flag("division.state.fits") && Flag("division.cost.available") && !Text("division.cost_ic").empty(),
                        "division design has no valid quote: " + Text("division.cost.status"));
                std::cout << "desktop session: designed two brigades IC=" << Text("division.cost_ic")
                          << " MP=" << Text("division.cost_mp") << " time=" << Text("division.cost_time")
                          << " available=" << Text("division.cost.available_mp") << std::endl;
                const bool enough = Data().EvaluateCondition("division.cost.available_mp >= division.cost.total_mp");
                Click({"division_designer", "accept"});
                if (!enough)
                {
                    Require(!SecondBookmark() && Visible(back) && !Busy() && BuildQueue() == before,
                            "insufficient funds must block an order; second bookmark must support a live order");
                    Click(back);
                    Until("return after blocked order", [&] { return !Busy() && Visible(main) && !Visible(back); });
                    return;
                }
                Until("enqueue designed division", [&] { return !Busy() && Visible(main) && !Visible(back); });
                auto orders = BuildQueue();
                for (const auto& prior : before) Require(orders.erase(prior.first) == 1, "division order replaced prior order");
                Require(orders.size() == 1, "division order did not create exactly one queue row");
                if (SecondBookmark() && SmokeOption("DILLEN_SMOKE_DEPLOY"))
                {
                    deliveryOrder_ = orders.begin()->first;
                    const auto* rows = Data().FindList("build_queue");
                    const auto pending = std::find_if(rows->items.begin(), rows->items.end(),
                        [&](const auto& row) { return row.id == deliveryOrder_; });
                    Require(pending != rows->items.end(), "new division not in the published queue");
                    if (pending != rows->items.begin())
                        Click({"country_production", "max_prio", "build_queue", static_cast<int>(pending - rows->items.begin())});
                    Until("prioritize designed division", [&] {
                        const auto* queue = Data().FindList("build_queue");
                        return !Busy() && queue && !queue->empty() && queue->items.front().id == deliveryOrder_;
                    });
                }
                std::cout << "desktop session: division order=" << orders.begin()->first << " kind=" << orders.begin()->second << std::endl;
            }
            else if (count && SecondBookmark())
            {
                const auto before = BuildQueue();
                const auto selected = Text("production.selection.key");
                Click({window, "accept"});
                Until("enqueue " + selected, [&] { return !Busy() && Visible(main) && !Visible(back); });
                auto orders = BuildQueue();
                for (const auto& prior : before) Require(orders.erase(prior.first) == 1, "unit order replaced an existing order");
                Require(orders.size() == 1 && orders.begin()->second == "military", "missing military queue entry for " + selected);
                std::cout << "desktop session: " << selected << " order=" << orders.begin()->first << std::endl;
            }
            else
            {
                Click(back);
                Until("return from " + std::string(window), [&] { return !Busy() && Visible(main) && !Visible(back); });
            }
        };
        inspect("build_air_button", "air_builder_window");
        inspect("build_ship_button", "ship_builder_window");
        inspect("brig_attach", "brigade_builder_window");
        inspect("build_division_button", "division_designer", true);
    }

    void CheckProvinceNeighbors()
    {
        stage_ = "open ten-row province adjacency";
        std::uint32_t consumed = 0;
        gui_.Pick(833, 0, 0, consumed);
        Require(consumed != 0, "province 833 pick not consumed");
        const auto selected = [&](std::string_view source) {
            return !Busy() && Flag("province.open") && Flag("province.view.source_id.available")
                && Text("province.selected_source_id") == source && Text("province.source_id") == source
                && Text("province.view.source_id") == source && Visible({"province_view", "close_button"});
        };
        Until("province 833 adjacency", [&] { return selected("833"); });
        const auto airBase = gui_.Model().Localize("air_base");
        Require(Flag("province.intel.available") && Data().ResolveNumber("province.intel") < 6
                && !airBase.empty() && airBase != "air_base", "expected low-intel foreign air base in 833");
        Hover({"province_view", "building_icon", "buildings_left", 0});
        Until("low-intel building name only", [&] { return gui_.Frontend().TooltipText() == airBase; });

        const auto checkRows = [&](int first) {
            const auto* rows = Data().FindList("province.view.adjacent");
            Require(selected("833") && rows && rows->size() == 10, "province 833 must have ten neighbors");
            for (int index = 0; index < 10; ++index)
            {
                const bool expected = index >= first && index < first + 8;
                for (const auto* widget : {"adj_text", "adj_icon"})
                {
                    const Control row{"province_view", widget, "adj", index};
                    Require(Visible(row) == expected, "wrong whole-row visibility: " + row.Name()
                        + " first=" + std::to_string(first));
                }
            }
        };
        const auto scroll = [&](int wheel, int first) {
            int pixelX = 0, pixelY = 0;
            Require(gui_.Frontend().Locate("province_view", "adj_text", "adj", 4, pixelX, pixelY),
                    "missing province adjacency wheel target");
            gui_.Pointer(pixelX, pixelY, 0, wheel, consumed);
            Frame();
            Require(consumed != 0, "province adjacency did not consume wheel");
            checkRows(first);
        };
        checkRows(0);
        scroll(-1, 1);
        scroll(-1, 2);
        scroll(1, 1);
        scroll(1, 0);
        scroll(-2, 2);

        const auto checkTarget = [&](std::size_t count, std::size_t index, std::int64_t target) {
            const auto* rows = Data().FindList("province.view.adjacent");
            Require(rows && rows->size() == count && index < count, "wrong neighbor list after province selection");
            const auto& row = rows->items[index];
            const auto* source = std::get_if<std::int64_t>(row.Find("source_id"));
            const auto* sprite = std::get_if<std::string>(row.Find("sprite"));
            Require(source && *source == target && sprite && *sprite == "GFX_provinceview_passable",
                    "wrong adjacent destination or sprite for " + std::to_string(target));
        };
        checkTarget(10, 9, 1037);
        const Control icon{"province_view", "adj_icon", "adj", 9};
        const Control name{"province_view", "adj_text", "adj", 9};
        const auto title = gui_.Model().Localize("PV_PASSABLE");
        const auto description = gui_.Model().Localize("PV_PASSABLE_DESC");
        Require(!title.empty() && title != "PV_PASSABLE" && !description.empty() && description != "PV_PASSABLE_DESC",
                "missing native passage localization");
        const auto tooltip = title + "\n" + description;
        Hover(icon);
        Until("last passage icon tooltip", [&] { return gui_.Frontend().TooltipText() == tooltip; });
        Click(icon);
        checkRows(2);
        Hover(name);
        Until("last passage name tooltip", [&] { return gui_.Frontend().TooltipText() == tooltip; });
        Click(name);
        Until("adjacent name 833 -> 1037", [&] { return selected("1037"); });
        checkTarget(7, 0, 833);
        Require(!Visible(name) && !Visible(icon), "stale last neighbor remained after selecting 1037");
        Click({"province_view", "adj_text", "adj", 0});
        Until("adjacent name 1037 -> 833", [&] { return selected("833"); });
        checkTarget(10, 9, 1037);
        std::cout << "desktop session: province adjacency=833->1037->833 rows=8/10 icon=inert tips=exact" << std::endl;
    }

    void CheckProvinceOrder()
    {
        CheckProvinceNeighbors();
        stage_ = "open province for an on-site order";
        std::uint32_t consumed = 0;
        gui_.Pick(5494, 0, 0, consumed);
        Require(consumed != 0, "province map selection not consumed");
        const Control close{"province_view", "close_button"};
        Until("Nanjing province", [&] {
            return !Busy() && Flag("province.open") && Text("province.view.source_id") == "5494" && Visible(close);
        });
        const auto* neighbors = Data().FindList("province.view.adjacent");
        Require(neighbors && !neighbors->empty(), "Nanjing has no adjacent province rows");
        for (const auto& neighbor : neighbors->items)
        {
            const auto* ready = neighbor.Find("adjacent_sprite.available");
            const auto* sprite = std::get_if<std::string>(neighbor.Find("sprite"));
            Require(ready && presentation::gui::GuiDataValueToBool(*ready) && sprite && !sprite->empty(),
                    "unresolved adjacent province sprite: " + std::to_string(neighbor.id) + " " + (sprite ? *sprite : ""));
        }
        const auto count = neighbors->size();
        const auto* way = std::get_if<std::string>(neighbors->items.front().Find("type_text"));
        Require(way && !way->empty(), "missing adjacent passage description");
        const auto tooltip = *way;
        Hover({"province_view", "adj_icon", "adj", 0});
        Until("passage tooltip", [&] { return gui_.Frontend().TooltipText() == tooltip; });
        const auto queued = [&]() {
            const auto* buildings = Data().FindList("province.view.buildings");
            std::int64_t total = 0;
            Require(buildings && buildings->size() == 10, "province buildings did not publish");
            for (const auto& row : buildings->items)
            {
                const auto* layers = std::get_if<std::int64_t>(row.Find("queued"));
                Require(layers != nullptr, "building has no queue depth");
                total += *layers;
            }
            return total;
        };
        const auto before = queued();
        const auto choose = [&]() -> Control {
            for (const auto* column : {"buildings_right", "buildings_left"})
            {
                const auto* rows = Data().FindList(column);
                Require(rows && rows->size() == 5, "invalid province building column");
                for (std::size_t index = 0; index < rows->size(); ++index)
                {
                    const auto* enabled = rows->items[index].Find("enabled");
                    if (enabled && presentation::gui::GuiDataValueToBool(*enabled))
                        return {"province_view", "building_icon", column, static_cast<int>(index)};
                }
            }
            throw std::runtime_error("all ten Nanjing construction controls are disabled");
        };
        const auto button = choose();
        const auto buildingId = Data().FindList(button.list)->items.at(static_cast<std::size_t>(button.index)).id;
        const auto selectedQueue = [&]() {
            const auto* row = Data().FindStableListItem("province.view.buildings", buildingId);
            const auto* layers = row ? std::get_if<std::int64_t>(row->Find("queued")) : nullptr;
            Require(layers != nullptr, "missing selected province building queue: " + button.Name());
            return *layers;
        };
        const auto selectedBefore = selectedQueue();
        Click(button);
        Until("one new building layer", [&] { return !Busy() && queued() == before + 1; });
        Require(selectedQueue() == selectedBefore + 1, "order changed a different building: " + button.Name());
        std::cout << "desktop session: adjacent_icons=" << count << " tooltip=exact building=" << button.Name()
                  << " queue=" << before << "->" << queued() << std::endl;
        Click(close);
        Until("close province", [&] { return !Busy() && !Visible(close); });
    }

    void PrepareDelivery()
    {
        stage_ = "advance designed division to its final production day";
        using Value = kernel::MechanismValue;
        auto& world = *declared_.Session();
        const auto* player = gui_.Model().PublishedValue("session.player");
        Require(player != nullptr, "missing player for delivery");
        const kernel::EntityId actor{std::get<kernel::MechanismReference>(player->data).value};
        const auto projects = kernel::StableComponentTypeId("dillen.country.projects");
        const auto slot = world.Catalog().ResolveComponentFieldSlot(projects, 1, "production");
        Require(slot.has_value(), "no production slot");
        auto& runtime = world.Runtime();
        const auto* lines = runtime.Query().Components().FindField(actor, projects, *slot);
        Require(lines != nullptr, "no production queue");
        auto ordered = std::get<Value::List>(lines->data);
        Require(!ordered.empty(), "division order vanished");
        auto& fields = std::get<Value::Object>(ordered.front().data);
        Require(std::get<std::int64_t>(fields.at("id").data) == static_cast<std::int64_t>(deliveryOrder_),
                "production did not preserve the prioritized division");
        Require(std::get<Value::List>(fields.at("parts").data).size() == 2, "wrong division design");
        const auto duration = std::get<double>(fields.at("duration").data);
        const auto progress = std::get<double>(fields.at("progress").data);
        std::cout << "desktop session: funded division=" << deliveryOrder_ << " tick=" << Tick()
                  << " progress=" << progress << " duration=" << duration << std::endl;
        Require(duration > progress && progress > 0.0, "division received no industrial investment");
        if (progress >= duration - 0.001) return;
        fields["progress"] = Value(duration - 0.001);
        kernel::WorldTransaction nearCompletion;
        nearCompletion.commands.push_back(kernel::WorldCommand::SetComponentField(actor, projects, *slot, Value(std::move(ordered))));
        Require(static_cast<bool>(runtime.ApplyImmediate(nearCompletion, Tick())), "could not prepare near-completion case");
        gui_.Invalidate();
        Frame();
    }

    void CheckDelivery()
    {
        stage_ = "place completed division from the desktop queue";
        using Value = kernel::MechanismValue;
        const auto* player = gui_.Model().PublishedValue("session.player");
        Require(player != nullptr, "missing deployment country");
        const auto actor = std::get<kernel::MechanismReference>(player->data).value;
        const auto& completed = MilitaryState<Value::List>(actor, "dillen.country.projects", "completed");
        const auto project = Value(static_cast<std::int64_t>(deliveryOrder_));
        const auto ready = std::find_if(completed.begin(), completed.end(), [&](const Value& entry) {
            const auto& fields = std::get<Value::Object>(entry.data);
            return fields.count("project_id") && fields.at("project_id") == project;
        });
        Require(ready != completed.end(), "production did not finish the funded division");
        const auto& row = std::get<Value::Object>(ready->data);
        Require(row.at("kind") == Value("military") && row.at("state") == Value("ready_military")
                && row.at("id") != project, "completed order is not a new deployable unit");
        const auto* placements = Data().FindList("production.placement.entries");
        Require(placements && placements->size() == 1 && Data().ResolveNumber("production.placement.count") == 1
                && Value(static_cast<std::int64_t>(placements->items.front().id)) == row.at("id"),
                "deployment list did not publish the completed division");
        const auto* roster = Data().FindList("military.roster");
        Require(roster != nullptr, "missing roster before deployment");
        const auto before = roster->size();
        Click({"building_deploy_alert", "button_viewdeploy"});
        Click({"sidebar_deploy", "select", "deployment_queue", 0});
        const auto* sites = Data().FindList("production.placement.sites");
        Require(sites && !sites->empty(), "completed division has no deployment sites");
        const auto choices = sites->size();
        Click({"production_unit_deploy", "select", "sites", 0});
        const auto* after = Data().FindList("military.roster");
        Require(after && after->size() == before + 1 && Data().ResolveNumber("production.placement.count") == 0,
            "placement must create one division and consume one finished order");
        std::cout << "desktop session: deployed division=" << deliveryOrder_ << " sites=" << choices
                  << " formations=" << before << "->" << after->size() << std::endl;
    }

    void CheckCommandLayout(int sidebarLeft)
    {
        std::vector<presentation::gui::GuiRect> controls;
        std::vector<presentation::gui::GuiRect> scrollAreas;
        gui_.Frontend().VisitCovers([&](auto rect, bool wheelOnly) {
            (wheelOnly ? scrollAreas : controls).push_back(rect);
        });
        const auto covers = [](const auto& rectangles, int left, int top, int width, int height) {
            for (const auto& rect : rectangles)
                if (rect.x == left && rect.y == top && rect.width == width && rect.height == height) return true;
            return false;
        };
        const auto* parents = Data().FindList("military.parents");
        const int rows = parents ? static_cast<int>(parents->size()) : 0;
        const int panelLeft = sidebarLeft + 20;
        Require(covers(controls, sidebarLeft, 108, 20, 412), "OOB sidebar moved from the panel origin");
        for (int row = 0; row < rows; ++row)
            Require(covers(controls, panelLeft - 5, 108 + 18 * row - 3, 332, 24), "OOB parent lost its native button margins");
        Require(covers(controls, panelLeft, 108 + 18 * rows, 322, 127), "OOB body not directly below its parents");
        const auto* children = Data().FindList("military.direct");
        if (children && children->size() > 5)
        {
            int visibleRows = 0;
            for (const auto& bar : scrollAreas)
            {
                if (bar.x != panelLeft + 307 || bar.height != 192 || bar.width != 16) continue;
                for (int row = 0; row < 5; ++row)
                    if (covers(controls, panelLeft, bar.y + row * 38, 322, 40)) ++visibleRows;
            }
            Require(visibleRows == 5, "OOB scrollbar not aligned with five full subordinate rows");
        }
        std::cout << "desktop session: OOB sidebar=" << sidebarLeft << " parents=" << rows
                  << " body=" << panelLeft << "," << 108 + 18 * rows << std::endl;
    }

    const presentation::gui::GuiListModel& MilitaryRows(std::string_view name) const
    {
        const auto* rows = Data().FindList(name);
        Require(rows != nullptr, "missing military list " + std::string(name));
        return *rows;
    }

    static std::string MilitaryField(const presentation::gui::GuiListItem& row, std::string_view key)
    {
        const auto* value = row.Find(key);
        Require(value != nullptr, "missing " + std::string(key) + " on military row " + std::to_string(row.id));
        return presentation::gui::GuiDataValueToText(*value);
    }

    void CheckPathStyle(const std::string& formation, std::string_view expected) const
    {
        std::size_t steps = 0;
        for (const auto& row : MilitaryRows("military.paths").items)
        {
            if (MilitaryField(row, "unit_id") != formation) continue;
            const auto style = MilitaryField(row, "style");
            Require(style == expected, "path style " + style + " instead of " + std::string(expected) + " for " + formation);
            ++steps;
        }
        Require(steps > 0, "missing path for moving formation " + formation);
        std::cout << "desktop session: path style=" << expected << " steps=" << steps << std::endl;
    }

    void ChooseOrder(std::string_view window, const std::string& kind)
    {
        stage_ = "choose tactical row " + kind;
        const auto& rows = MilitaryRows("military.tactical.rows").items;
        const auto selected = std::find_if(rows.begin(), rows.end(), [&](const auto& row) {
            return MilitaryField(row, "kind") == kind && MilitaryField(row, "enabled") == "1";
        });
        Require(selected != rows.end(), "no enabled " + kind + " at " + Text("military.tactical.province"));
        const Control checkbox{window, "checkbox", "orders_list", static_cast<int>(selected - rows.begin())};
        const auto count = rows.size();
        for (std::size_t step = 0; !Visible(checkbox) && step < count; ++step)
        {
            int pixelX = 0, pixelY = 0;
            int visible = 0;
            while (visible < static_cast<int>(count)
                && !gui_.Frontend().Locate(window, "checkbox", "orders_list", visible, pixelX, pixelY)) ++visible;
            Require(visible < static_cast<int>(count), "cannot scroll " + kind);
            std::uint32_t consumed = 0;
            gui_.Pointer(pixelX, pixelY, 0, checkbox.index < visible ? 1 : -1, consumed);
            Require(consumed != 0, "mission list ignored wheel for " + kind);
            Frame();
        }
        Click(checkbox);
        Require(Text("military.tactical.kind") == kind, "mission selection did not change to " + kind);
        unsigned checked = 0;
        for (const auto& row : MilitaryRows("military.tactical.rows").items)
        {
            if (MilitaryField(row, "checked") != "1") continue;
            ++checked;
            Require(MilitaryField(row, "kind") == kind && MilitaryField(row, "check_frame") == "2",
                    "wrong selected mission or checkbox frame after choosing " + kind);
        }
        Require(checked == 1, "expected exactly one checked order: " + kind);
    }

    void MoveAndCancelOrderWindow(std::string_view window)
    {
        stage_ = "move " + std::string(window);
        const auto originalWidth = width_, originalHeight = height_;
        const auto province = Text("military.tactical.province");
        const auto selected = Text("military.selected");
        const auto locate = [&](std::string_view widget) {
            std::pair<int, int> position;
            Require(gui_.Frontend().Locate(window, widget, {}, -1, position.first, position.second),
                "missing " + std::string(window) + "/" + std::string(widget));
            return position;
        };
        for (const int direction : {1, -1})
        {
            if (direction < 0)
            {
                width_ = 1024;
                height_ = 768;
                Frame();
            }
            const auto [pixelX, pixelY] = locate("title");
            const auto before = locate("accept");
            const auto endX = pixelX + 32 * direction, endY = pixelY - 16 * direction;
            Pointer(pixelX, pixelY, DILLEN_GUI_PRESS);
            Frame();
            Pointer(endX, endY, DILLEN_GUI_DRAG);
            Frame();
            Pointer(endX, endY, DILLEN_GUI_RELEASE);
            Frame();
            const auto after = locate("accept");
            Require((after.first - before.first) * direction > 0 && (after.second - before.second) * direction < 0
                && Visible({window, "cancel"}) && Flag("military.tactical.open") && Text("app.panel") == "none"
                && Text("military.tactical.province") == province && Text("military.selected") == selected,
                "orders did not move intact at " + std::to_string(width_) + "x" + std::to_string(height_));
        }
        Click({window, "cancel"});
        Require(Flag("military.tactical.open", false) && !Visible({window, "accept"})
            && Text("military.selected") == selected && Text("app.panel") == "none", "compact cancel hit the wrong control");
        width_ = originalWidth;
        height_ = originalHeight;
        Frame();
    }

    void CheckLandSchedule(std::uint64_t division)
    {
        const auto open = [&] {
            stage_ = "CHI land orders 5494 -> 5539";
            gui_.SetSelectedSource(5539);
            gui_.Action("military.tactical.open");
            Frame();
            Require(Flag("military.tactical.open") && Flag("military.tactical.date.available")
                && Text("military.tactical.primary") == std::to_string(division)
                && Text("military.tactical.province") == "5539" && Text("military.location") == "5494"
                && Text("military.tactical.date.shown") == Text("military.land.now")
                && Flag("military.tactical.sync", false), "land window retained an old target, date or sync");
        };
        open();
        const auto now = Data().ResolveNumber("military.land.now");
        const auto date = [&] { return Data().ResolveNumber("military.tactical.date.shown"); };
        Require(MilitaryRows("military.tactical.rows").size() == 3
            && MilitaryField(MilitaryRows("military.tactical.rows").items.back(), "kind") == "strategic_redeployment",
            "expected strategic redeployment in the last of three land rows");
        ChooseOrder("land_unit_order", "strategic_redeployment");
        Require(!Visible({"land_unit_order", "sync_checkbox"}) && date() == now, "redeployment exposed sync or edited the date");
        ChooseOrder("land_unit_order", "tactical_move");
        for (const std::string part : {"year", "month", "day", "hour"})
        {
            const auto label = "military.tactical." + part + "_text";
            const auto original = Text(label);
            const auto next = Data().ResolveNumber("military.tactical.date." + part + "_up");
            Click({"land_unit_order", part + "_up"});
            Require(date() == next && next > now && !original.empty() && !Text(label).empty() && Text(label) != original
                && Text("military.tactical.kind") == "tactical_move" && Flag("military.tactical.sync", false),
                "land " + part + " up intercepted or stale");
            Click({"land_unit_order", part + "_down"});
            Require(date() == now && Text(label) == original && Text("military.tactical.start") == Text("military.land.now"),
                "land " + part + " down did not restore opening date");
        }
        const auto sync = [&] {
            Click({"land_unit_order", "sync_checkbox"});
            Require(Flag("military.tactical.sync") && Text("military.tactical.sync_frame") == "2"
                && date() > now && date() == Data().ResolveNumber("military.tactical.options.arrival"),
                "synchronisation did not display the estimated arrival");
        };
        sync();
        const auto arrival = date();
        Click({"land_unit_order", "sync_checkbox"});
        Require(Flag("military.tactical.sync", false) && Text("military.tactical.sync_frame") == "1"
            && date() == arrival && Data().ResolveNumber("military.tactical.start") == arrival,
            "turning off sync lost the displayed date");
        MoveAndCancelOrderWindow("land_unit_order");
        Require(!Flag("military.tactical.open") && Text("military.detail.order") == "idle"
            && MilitaryState<kernel::MechanismValue::List>(division, "dillen.force.movement", "route").empty(),
            "land cancel submitted a move");
        for (const bool synchronised : {false, true})
        {
            open();
            ChooseOrder("land_unit_order", "tactical_move");
            if (synchronised) sync();
            else Click({"land_unit_order", "hour_up"});
            Click({"land_unit_order", "accept"});
            Require(!Flag("military.tactical.open") && Text("military.detail.order") == (synchronised ? "moving" : "waiting")
                && Text("military.destination") == "5539", "land schedule did not commit to 5539");
            using Value = kernel::MechanismValue;
            const auto& values = MilitaryState<Value::Object>(division, "dillen.force.node", "values");
            const auto& order = std::get<Value::Object>(values.at("land_order").data);
            const auto start = std::get<std::int64_t>(order.at("not_before").data);
            const auto deadline = std::get<std::int64_t>(order.at("not_arriving_before").data);
            const auto& route = MilitaryState<Value::List>(division, "dillen.force.movement", "route");
            const auto speed = MilitaryState<double>(division, "dillen.force.movement", "speed");
            double length = 0;
            for (const auto& leg : route) length += std::get<double>(std::get<Value::Object>(leg.data).at("length").data);
            Require(length > 0 && speed > 0 && std::isfinite(length / speed), "invalid scheduled march");
            const auto current = static_cast<std::int64_t>(now);
            const auto ready = values.count("attack_ready_at") ? std::get<std::int64_t>(values.at("attack_ready_at").data) : current;
            const auto due = std::max(current, ready) + static_cast<std::int64_t>(std::ceil(length / speed));
            Require(std::get<std::string>(order.at("kind").data) == "tactical_move"
                && (synchronised ? start == 0 && deadline == due : start == current + 1 && deadline == 0),
                "wrong land start/arrival " + std::to_string(start) + "/" + std::to_string(deadline));
            Click({"single_unitpanel", "cancel_order_button"});
            Require(Text("military.detail.order") == "idle", "land order did not stop");
        }
        std::cout << "desktop session: land calendar, waiting order and synchronised arrival passed" << std::endl;
    }

    void CheckAirSliders()
    {
        const auto start = Text("air.orders.draft.start"), stop = Text("air.orders.draft.stop");
        const auto kind = Text("military.tactical.kind");
        const auto check = [&](const std::string& shape, const std::string& name, bool enabled) {
            const auto key = "air.orders." + name;
            const auto taken = "air.orders.draft.taken_" + name;
            const auto thumbName = name + "_SliderButton", trackName = name + "_TrackButton";
            const Control thumb{"air_unit_order", thumbName}, track{"air_unit_order", trackName};
            const auto values = [&] {
                std::map<std::string, std::string> result;
                for (const std::string axis : {"range", "angle", "width"})
                {
                    if (enabled && axis == name) continue;
                    result[axis] = Text("air.orders." + axis);
                    result[axis + "_taken"] = Text("air.orders.draft.taken_" + axis);
                }
                return result;
            };
            const auto others = values();
            const auto verify = [&](const std::string& step) {
                Require(values() == others && Text("air.orders.draft.shape") == shape && Text("military.tactical.kind") == kind
                    && Text("air.orders.draft.start") == start && Text("air.orders.draft.stop") == stop
                    && Text("military.tactical.province") == "5494" && MilitaryRows("air.orders.picks").empty(),
                    shape + " " + name + " changed an unrelated control at " + step);
            };
            const auto button = [&](bool increase) {
                Click({"air_unit_order", name + (increase ? "_downButton" : "_upButton")});
                verify(increase ? "right arrow" : "left arrow");
            };
            if (!enabled)
            {
                button(true);
                button(false);
                Click(track);
                DragSlider(thumb, track, 210);
                verify("disabled drag");
                return;
            }
            const auto endpoint = [&](bool high) {
                const auto expected = high ? "1000" : "0";
                DragSlider(thumb, track, high ? 210 : -210);
                verify("end stop");
                Require(Text(key) == expected && Text(taken) == expected,
                    shape + " " + name + " missed " + expected + ": " + Text(key) + "/" + Text(taken));
                const auto effective = Data().ResolveNumber(name == "range" ? "air.orders.draft.radius" : "air.orders.draft." + name);
                Require(high ? (name == "range" ? effective > 0 : effective == 360) : effective == 0,
                    "wrong effective " + name + " at " + expected);
                button(high);
                Require(Text(key) == expected, name + " arrow crossed " + expected);
            };
            endpoint(false);
            button(true);
            Require(Text(key) == (name == "range" ? "1" : "10"), name + " wrong right-arrow step");
            button(false);
            Require(Text(key) == "0", name + " wrong left-arrow step");
            Click(track);
            verify("track midpoint");
            const auto middle = Data().ResolveNumber(key);
            Require(middle >= 480 && middle <= 520 && Text(key) == Text(taken),
                name + " track press did not centre its slider: " + Text(key));
            endpoint(false);
            DragSlider(track, track, 28);
            verify("track drag");
            Require(Data().ResolveNumber(key) > middle && Data().ResolveNumber(key) < 1000
                && Text(key) == Text(taken), name + " track did not drag from its pressed value");
            endpoint(true);
            endpoint(false);
            if (name != "range") DragSlider(thumb, track);
            verify("release");
        };
        for (const std::string shape : {"cone", "circle", "point"})
        {
            if (shape != "cone") Click({"air_unit_order", shape + "_target_button"});
            for (const std::string name : {"range", "angle", "width"})
                check(shape, name, shape == "cone" || (shape == "circle" && name == "range"));
            Require(Visible({"air_unit_order", "from_label"}) && Visible({"air_unit_order", "to_label"})
                && Visible({"air_unit_order", "hour_up", "air_order_dates", 0})
                && Visible({"air_unit_order", "hour_up", "air_order_dates", 1}), "air dates obscured in " + shape);
        }
        std::cout << "desktop session: air slider arrows, tracks, drag limits and disabled shapes passed" << std::endl;
    }

    void CheckAirArea(const std::string& kind, const std::string& alternate)
    {
        const auto initialTick = Tick();
        const auto start = Data().ResolveNumber("air.orders.draft.start");
        const auto stop = Data().ResolveNumber("air.orders.draft.stop");
        Require(start == Data().ResolveNumber("air.orders.clock.now") && stop == Data().ResolveNumber("air.orders.clock.next_month")
            && Text("air.orders.draft.end") == Text("air.orders.clock.last"), "air dates were not reset after cancellation");
        const auto checkPicks = [&](std::size_t count) {
            Require(MilitaryRows("air.orders.picks").size() == count
                && Text("air.orders.draft.pick_count") == std::to_string(count), "air brush and draft selection disagree");
            const auto* request = gui_.Model().PublishedValue("air.orders.draft", "request");
            Require(request != nullptr, "missing current air mission request");
            const auto& payload = std::get<kernel::MechanismValue::Object>(request->data);
            const auto& targets = std::get<kernel::MechanismValue::List>(payload.at("targets").data);
            Require(targets.size() == count && std::get<std::string>(payload.at("kind").data) == Text("military.tactical.kind")
                && std::get<std::string>(payload.at("shape").data) == Text("air.orders.shape"), "stale air request");
            for (std::size_t index = 0; index < count; ++index)
                Require(std::get<std::int64_t>(targets[index].data) == (index == 0 ? 5494 : 5539),
                        "wrong province or order in air request");
        };
        const auto brushInput = [&] {
            const auto& assets = declared_.PresentationAssets();
            const auto brush = std::find_if(assets.begin(), assets.end(), [](const auto& asset) {
                return asset.kind == "desktop_map_brush" && asset.properties.count("selection_list")
                    && asset.properties.at("selection_list") == "air.orders.picks";
            });
            Require(brush != assets.end(), "missing air map brush");
            const auto enabled = [&](const char* key) { return gui_.Model().Evaluate(brush->properties.at(key), Data()); };
            const bool cone = Text("air.orders.shape") == "cone";
            Require(enabled("when") && enabled("edit_when") && enabled("shift_primary_when") && enabled("shift_secondary_when")
                && enabled("toggle_when") == cone && enabled("group_when") == !cone && gui_.SelectedSource() == 5494,
                "wrong air brush gates for " + Text("air.orders.shape"));
            const auto& list = brush->properties.at("selection_list");
            const auto publish = [&](std::initializer_list<std::uint32_t> sources) {
                presentation::gui::GuiListModel selection;
                selection.revision = MilitaryRows(list).revision + 1;
                for (const auto source : sources)
                    selection.items.push_back({source, {}, {{"id", static_cast<std::int64_t>(source)}}});
                gui_.Model().Data().SetList(list, std::move(selection));
                gui_.Invalidate();
                Frame();
                checkPicks(sources.size());
            };
            publish({5494, 5539});
            if (cone)
            {
                publish({5494});
                publish({5494, 5539});
            }
        };
        checkPicks(0);
        for (const std::string shape : {"point", "region", "cone"})
        {
            const auto button = shape + "_target_button";
            Click({"air_unit_order", button});
            Require(Text("air.orders.draft.shape") == shape && Text("air.orders.draft.province") == "5494"
                && Text("air.orders.draft.kind") == kind, "wrong target or mission on shape change: " + shape);
            checkPicks(0);
            if (shape != "point") brushInput();
        }
        const auto width = Text("air.orders.draft.width");
        Click({"air_unit_order", "width_downButton"});
        Require(Text("air.orders.width") == "260" && Text("air.orders.draft.taken_width") == "250"
            && Text("air.orders.draft.width") == width, "small width step changed effective arc");
        checkPicks(2);
        DragSlider({"air_unit_order", "width_SliderButton"}, {"air_unit_order", "width_TrackButton"});
        Require(Text("air.orders.draft.width") != width && Text("air.orders.draft.taken_width") != "250",
                "cone width drag did not update the arc");
        checkPicks(0);
        const auto angle = Text("air.orders.draft.angle");
        DragSlider({"air_unit_order", "angle_SliderButton"}, {"air_unit_order", "angle_TrackButton"});
        Require(Text("air.orders.draft.angle") != angle
            && Text("air.orders.draft.angle") == Text("air.orders.draft.slider_angle"), "cone bearing did not follow slider");
        Click({"air_unit_order", "day_checkbox"});
        Require(Text("air.orders.draft.period") == "0" && Text("air.orders.day_frame") == "2"
            && Text("air.orders.both_frame") == "1", "day selection left stale period controls");
        Click({"air_unit_order", "both_checkbox"});
        Require(Text("air.orders.draft.period") == "2" && Text("air.orders.both_frame") == "2"
            && Text("air.orders.day_frame") == "1", "both-hours selection did not reset day-only mode");
        Click({"air_unit_order", "continous_checkbox"});
        Click({"air_unit_order", "day_up", "air_order_dates", 0});
        Click({"air_unit_order", "hour_up", "air_order_dates", 1});
        const auto checkDates = [&] {
            Require(!Flag("air.orders.continuous") && Data().ResolveNumber("air.orders.draft.start") == start + 24
                && Data().ResolveNumber("air.orders.draft.stop") == stop + 1
                && Data().ResolveNumber("air.orders.draft.end") == stop + 1, "air start/stop edits crossed or were reset");
            const auto& dates = MilitaryRows("air.orders.dates").items;
            Require(dates.size() == 2 && MilitaryField(dates[0], "shown") == Text("air.orders.draft.start")
                && MilitaryField(dates[1], "shown") == Text("air.orders.draft.stop"), "date widget rows lag behind the draft");
        };
        checkDates();
        brushInput();
        ChooseOrder("air_unit_order", alternate);
        checkPicks(0);
        checkDates();
        ChooseOrder("air_unit_order", kind);
        checkDates();
        Click({"air_unit_order", "hour_down", "air_order_dates", 1});
        Click({"air_unit_order", "day_down", "air_order_dates", 0});
        Click({"air_unit_order", "continous_checkbox"});
        Require(Tick() == initialTick && Flag("air.orders.continuous") && Data().ResolveNumber("air.orders.draft.start") == start
            && Data().ResolveNumber("air.orders.draft.stop") == stop && Text("air.orders.draft.end") == Text("air.orders.clock.last"),
            "restoring continuous air schedule lost the original dates");
        std::cout << "desktop session: B08 brush input, arc, period and dates passed; switched " << kind
                  << " -> " << alternate << " -> " << kind << std::endl;
    }

    struct BattleWatch
    {
        std::uint64_t unit;
        std::uint32_t target;
        bool bombing;
        std::uint64_t active = 0;
        std::uint64_t province = 0;
        std::int64_t hours = -1;
        bool inspected = false;
        bool refreshed = false;
    };
    std::vector<BattleWatch> battleWatches_;
    std::int64_t industryBeforeRepair_ = -1;
    std::int64_t outputBeforeRepair_ = -1;
    std::uint64_t marchCheckHours_ = 0;
    std::uint64_t supportDivision_ = 0;
    std::uint64_t supportOrigin_ = 0;
    bool supportRestored_ = false;
    bool supportJoined_ = false;
    std::string landOrderFailure_;
    std::uint64_t brokenAt_ = 0;
    std::uint64_t shatterOwner_ = 0;
    std::uint64_t shatterCapital_ = 0;
    std::vector<std::uint64_t> shatterBrigades_;
    double priorOfficerPool_ = 0;
    bool shatterVerified_ = false;

    template<typename Type>
    const Type& MilitaryState(std::uint64_t entity, const char* component, const char* field) const
    {
        const auto& session = *declared_.Session();
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, field);
        const auto* value = slot ? session.Runtime().Query().Components().FindField({entity}, type, *slot) : nullptr;
        const auto* result = value ? std::get_if<Type>(&value->data) : nullptr;
        Require(result != nullptr, std::string(component) + "." + field + " missing on " + std::to_string(entity));
        return *result;
    }

    std::uint64_t FormationAt(std::string_view kind, std::uint32_t source) const
    {
        for (const auto& row : MilitaryRows("military.counters").items)
        {
            if (MilitaryField(row, "kind") != kind || MilitaryField(row, "source_id") != std::to_string(source)) continue;
            if (kind == "air" && MilitaryField(row, "unit_type") != "tactical_bomber") continue;
            return row.id;
        }
        return 0;
    }

    void PrepareLandShatter(const BattleWatch& watch)
    {
        using Value = kernel::MechanismValue;
        auto& world = *declared_.Session();
        auto& runtime = world.Runtime();
        const auto& relations = runtime.Query().Relations();
        const auto& owners = relations.Incoming(kernel::StableRelationTypeId("dillen.country.force_node"), {watch.unit});
        const auto& positions = relations.Outgoing(kernel::StableRelationTypeId("dillen.force.location"), {watch.unit});
        Require(owners.size() == 1 && positions.size() == 1, "B02 shatter fixture ownership and location");
        shatterOwner_ = relations.Find(*owners.begin())->source.value;
        brokenAt_ = relations.Find(*positions.begin())->target.value;
        priorOfficerPool_ = MilitaryState<double>(shatterOwner_, "dillen.country.officers", "pool");
        const auto military = kernel::StableComponentTypeId("dillen.force.military");
        const auto peak = world.Catalog().ResolveComponentFieldSlot(military, 1, "highest_strength");
        const auto strength = world.Catalog().ResolveComponentFieldSlot(military, 1, "strength");
        Require(peak && strength, "B02 missing brigade strength fields");
        kernel::WorldTransaction attrition;
        for (auto link : relations.Incoming(kernel::StableRelationTypeId("dillen.force.parent"), {watch.unit}))
        {
            const auto brigade = relations.Find(link)->source;
            if (MilitaryState<std::string>(brigade.value, "dillen.force.node", "kind") != "regiment") continue;
            shatterBrigades_.push_back(brigade.value);
            const auto present = MilitaryState<double>(brigade.value, "dillen.force.military", "strength");
            attrition.commands.push_back(kernel::WorldCommand::SetComponentField(brigade, military, *peak, Value(present)));
            attrition.commands.push_back(kernel::WorldCommand::SetComponentField(brigade, military, *strength,
                Value(ReformedStrength(present))));
        }
        if (SmokeOption("DILLEN_SMOKE_NO_HOME"))
        {
            for (auto link : relations.Outgoing(kernel::StableRelationTypeId("dillen.force.parent"), {watch.unit}))
                attrition.commands.push_back(kernel::WorldCommand::RemoveRelation(link));
            const auto capital = kernel::StableRelationTypeId("dillen.country.acting_capital");
            const auto& home = relations.Outgoing(capital, {shatterOwner_});
            Require(home.size() == 1, "B02 missing acting capital");
            shatterCapital_ = relations.Find(*home.begin())->target.value;
            attrition.commands.push_back(kernel::WorldCommand::RemoveRelation(*home.begin()));
            attrition.commands.push_back(kernel::WorldCommand::AddRelation(capital, {shatterOwner_}, {brokenAt_}));
        }
        Require(!shatterBrigades_.empty() && static_cast<bool>(runtime.ApplyImmediate(attrition, Tick())),
                "B02 could not prepare brigade attrition");
        if (shatterCapital_)
        {
            const auto& changed = runtime.Query().Relations();
            const auto& home = changed.Outgoing(kernel::StableRelationTypeId("dillen.country.acting_capital"), {shatterOwner_});
            Require(home.size() == 1 && changed.Find(*home.begin())->target.value == brokenAt_
                && changed.Outgoing(kernel::StableRelationTypeId("dillen.force.parent"), {watch.unit}).empty(),
                "B02 no-home fixture retained an alternative headquarters or capital");
        }
        gui_.Invalidate();
        std::cout << "desktop session: B02 prepared depleted brigades at tick=" << Tick() << std::endl;
    }

    static double ReformedStrength(double strength)
    {
        const auto initial = kernel::DecimalToInternal(strength);
        const auto tenths = initial.scaled / (kernel::kDecimalInternalScale / 1000) / 10;
        double result = 0;
        Require(initial && kernel::InternalToStorage(tenths * (kernel::kDecimalInternalScale / 1000), result),
                "B02 invalid strength scale");
        return result;
    }

    void CheckLandShatter(const BattleWatch& watch)
    {
        const auto& query = declared_.Session()->Runtime().Query();
        const auto& relations = query.Relations();
        Require(relations.Incoming(kernel::StableRelationTypeId("dillen.battle.member"), {watch.unit}).empty(),
                "B02 shattered division still fighting");
        const auto stock = MilitaryState<double>(shatterOwner_, "dillen.country.officers", "pool");
        Require(stock < priorOfficerPool_, "B02 combat did not consume officers");
        if (shatterCapital_)
        {
            Require(!query.Entities().Find({watch.unit}), "B02 unit without an alternative home survived");
            for (auto brigade : shatterBrigades_)
                Require(!query.Entities().Find({brigade}), "B02 removed division left orphaned brigades");
            const auto capital = kernel::StableRelationTypeId("dillen.country.acting_capital");
            const auto& home = relations.Outgoing(capital, {shatterOwner_});
            Require(home.size() == 1, "B02 missing capital after combat");
            const auto current = relations.Find(*home.begin())->target.value;
            if (current == brokenAt_)
            {
                kernel::WorldTransaction restore;
                restore.commands.push_back(kernel::WorldCommand::RemoveRelation(*home.begin()));
                restore.commands.push_back(kernel::WorldCommand::AddRelation(capital, {shatterOwner_}, {shatterCapital_}));
                Require(static_cast<bool>(declared_.Session()->Runtime().ApplyImmediate(restore, Tick())),
                        "B02 could not restore acting capital");
                gui_.Invalidate();
            }
            else
            {
                const auto seat = MilitaryState<std::int64_t>(current, "dillen.map.geography", "source_id");
                Require(MilitaryState<std::int64_t>(shatterOwner_, "dillen.diplomacy.threat_origin", "seat") == seat,
                        "B02 capital relocation did not update diplomacy");
                std::cout << "desktop session: B02 hourly seat relocated to " << seat << std::endl;
            }
        }
        else
        {
            Require(query.Entities().Find({watch.unit}) != nullptr, "B02 destroyed a division with a valid home");
            Require(relations.Incoming(kernel::StableRelationTypeId("dillen.force.parent"), {watch.unit}).size() >= shatterBrigades_.size(),
                    "B02 reformed division lost brigades");
            const auto& positions = relations.Outgoing(kernel::StableRelationTypeId("dillen.force.location"), {watch.unit});
            Require(positions.size() == 1 && relations.Find(*positions.begin())->target.value != brokenAt_
                && MilitaryState<std::string>(watch.unit, "dillen.force.movement", "status") == "idle"
                && MilitaryState<kernel::MechanismValue::List>(watch.unit, "dillen.force.movement", "route").empty(),
                "B02 shattered division kept its location or order");
            for (const auto brigade : shatterBrigades_)
            {
                const auto& sites = relations.Outgoing(kernel::StableRelationTypeId("dillen.force.location"), {brigade});
                const auto& parents = relations.Outgoing(kernel::StableRelationTypeId("dillen.force.parent"), {brigade});
                Require(sites.size() == 1 && relations.Find(*sites.begin())->target == relations.Find(*positions.begin())->target
                    && parents.size() == 1 && relations.Find(*parents.begin())->target.value == watch.unit,
                    "B02 brigade broke formation during shatter");
                const auto peak = MilitaryState<double>(brigade, "dillen.force.military", "highest_strength");
                const auto actual = MilitaryState<double>(brigade, "dillen.force.military", "strength");
                Require(actual >= 0 && actual <= ReformedStrength(ReformedStrength(peak)),
                        "B02 reform did not reduce brigade " + std::to_string(brigade)
                        + " to one tenth, strength " + std::to_string(actual) + " vs peak " + std::to_string(peak));
            }
        }
        shatterVerified_ = true;
        std::cout << "desktop session: B02 shatter verified " << (shatterCapital_ ? "removed" : "reformed")
                  << ", officers " << priorOfficerPool_ << " -> " << stock << std::endl;
    }

    void TraceLandOrder(const BattleWatch& watch) const
    {
        std::cout << "desktop session: B02 unit=" << watch.unit << " target=" << watch.target;
        for (const auto* key : {"military.unit.available", "military.detail.id", "military.detail.kind", "military.location",
                "military.unit_strength_meter", "military.unit_org_meter", "military.detail.battles",
                "military.detail.order", "military.detail.mission", "military.detail.withdrawing",
                "military.land.available", "military.land.move", "province.selected_source_id", "military.tactical.province",
                "military.tactical.primary", "military.tactical.kind", "military.tactical.options.available",
                "military.tactical.count", "military.tactical.options.count", "military.tactical.options.tactical_move",
                "military.tactical.options.support_attack", "military.tactical.options.strategic_redeployment"})
            std::cout << ' ' << key << '=' << (Data().Find(key) ? Text(key) : "<missing>");
        if (const auto* bar = Data().FindStableListItem("military.panel_bars", watch.unit))
            if (const auto* men = bar->Find("child_men")) std::cout << " men=" << presentation::gui::GuiDataValueToText(*men);
        if (const auto* members = Data().FindList("military.tactical.members"))
            for (const auto& member : members->items)
                std::cout << " member=" << member.id << ':' << MilitaryField(member, "tactical_move");
        if (const auto* rows = Data().FindList("military.tactical.rows"))
            for (const auto& row : rows->items)
                std::cout << ' ' << MilitaryField(row, "kind") << ':' << MilitaryField(row, "enabled");
        std::cout << std::endl;
    }

    void OpenBattleOrder(const BattleWatch& watch, bool interceptors = false)
    {
        Require(watch.unit != 0, "missing attacker for province " + std::to_string(watch.target));
        gui_.Model().Data().Set("military.selected", std::to_string(watch.unit));
        gui_.Invalidate();
        gui_.Action("map.select_unit");
        Frame();
        const bool available = Flag("military.unit.available") && Text("military.detail.battles") == "0";
        if (!available && !watch.bombing && !interceptors) TraceLandOrder(watch);
        Require(available,
                "missing or already engaged attacker " + std::to_string(watch.unit));
        if (interceptors)
        {
            const auto& wings = MilitaryRows("military.subunits").items;
            Require(wings.size() == 2 && std::all_of(wings.begin(), wings.end(), [](const auto& row) {
                return MilitaryField(row, "unit_type") == "interceptor";
            }), "B05 expected the two CHI interceptors");
        }
        else if (watch.bombing)
        {
            const auto& wings = MilitaryRows("military.subunits").items;
            Require(wings.size() == 4 && std::all_of(wings.begin(), wings.end(), [](const auto& row) {
                return MilitaryField(row, "unit_type") == "tactical_bomber";
            }), "B06 expected the four tactical bombers, not the interceptors");
        }
        gui_.SetSelectedSource(watch.target);
        gui_.Action("military.tactical.open");
        Frame();
        if (!watch.bombing && !interceptors) TraceLandOrder(watch);
        Require(Flag(watch.bombing || interceptors ? "military.air.available" : "military.land.available"),
                "wrong service for attacker " + std::to_string(watch.unit) + " at target " + std::to_string(watch.target));
        Require(Flag("military.tactical.open") && Text("military.tactical.province") == std::to_string(watch.target),
            "tactical panel did not open for " + std::to_string(watch.target));
    }

    void PrepareBattleOutliner(bool naval = false)
    {
        Require(SnapshotDay() == "1941.12.7" && Text("session.player_tag") == (naval ? "JAP" : "CHI") && Flag("app.paused"),
                "battle smoke requires its paused 1941.12.7 actor");
        for (const std::string filter : {"landunits", "navalunits", "airunits", "provinces", "landcombat", "aircombat", "navalcombat"})
        {
            const auto key = "outliner." + filter + "_frame";
            const auto button = "outliner_view_" + filter;
            const auto expected = (naval ? filter == "navalcombat" : filter == "landcombat" || filter == "aircombat") ? "2" : "1";
            if (Text(key) != expected) Click({"outliner", button});
            Require(Text(key) == expected, "outliner filter did not switch: " + filter);
        }
    }

    void PrepareLandCooldown(std::uint64_t unit, std::int64_t ready)
    {
        using Value = kernel::MechanismValue;
        auto& world = *declared_.Session();
        const auto node = kernel::StableComponentTypeId("dillen.force.node");
        const auto slot = world.Catalog().ResolveComponentFieldSlot(node, 1, "values");
        auto values = MilitaryState<Value::Object>(unit, "dillen.force.node", "values");
        values.insert_or_assign("attack_ready_at", Value(ready));
        kernel::WorldTransaction transaction;
        Require(slot.has_value(), "B02 missing formation fields");
        transaction.commands.push_back(kernel::WorldCommand::SetComponentField({unit}, node, *slot, Value(std::move(values))));
        Require(static_cast<bool>(world.Runtime().ApplyImmediate(transaction, Tick())), "B02 cooldown fixture failed");
        gui_.Invalidate();
    }

    void CheckLandCooldown(std::uint64_t unit, std::uint64_t tick)
    {
        if (tick == 0 || tick > 4) return;
        const auto progress = MilitaryState<double>(unit, "dillen.force.movement", "progress");
        const auto& route = MilitaryState<kernel::MechanismValue::List>(unit, "dillen.force.movement", "route");
        Require(MilitaryState<std::string>(unit, "dillen.force.movement", "status") == "moving" && !route.empty(),
                "B02 waiting for cooldown discarded the movement order");
        Require(tick < 3 ? progress == 0 : progress > 0,
                "B02 unexpected cooldown progress at tick=" + std::to_string(tick) + ": " + std::to_string(progress));
        std::cout << "desktop session: B02 cooldown tick=" << tick << " progress=" << progress << std::endl;
    }

    void SetSupportSupplies(double fraction)
    {
        using Value = kernel::MechanismValue;
        auto& world = *declared_.Session();
        const auto supply = kernel::StableComponentTypeId("dillen.supply.unit");
        const auto field = world.Catalog().ResolveComponentFieldSlot(supply, 1, "satisfaction");
        Require(field.has_value(), "B02 missing supply satisfaction");
        auto receipt = MilitaryState<Value::Object>(supportDivision_, "dillen.supply.unit", "satisfaction");
        receipt.insert_or_assign("supplies", Value(fraction));
        kernel::WorldTransaction transaction;
        transaction.commands.push_back(kernel::WorldCommand::SetComponentField({supportDivision_}, supply, *field,
            Value(std::move(receipt))));
        const auto write = [&](const char* name, Value value) {
            const auto slot = world.Catalog().ResolveComponentFieldSlot(supply, 1, name);
            Require(slot.has_value(), std::string("B02 missing supply field ") + name);
            transaction.commands.push_back(kernel::WorldCommand::SetComponentField({supportDivision_}, supply, *slot,
                std::move(value)));
        };
        write("demand_known", Value(true));
        write("demand", Value(Value::Object{{"supplies", Value(1.0)}, {"fuel", Value(0.0)}}));
        write("settled", Value(true));
        Require(static_cast<bool>(world.Runtime().ApplyImmediate(transaction, Tick())), "B02 support supply fixture failed");
        gui_.Invalidate();
    }

    void IssueSupportOrder(const BattleWatch& land, std::uint32_t source)
    {
        const auto headquarters = FormationAt("corps", source);
        for (const auto& row : MilitaryRows("military.counters").items)
            if (MilitaryField(row, "kind") == "division" && MilitaryField(row, "source_id") == std::to_string(source)
                && row.id != land.unit)
            {
                supportDivision_ = row.id;
                break;
            }
        Require(headquarters && supportDivision_, "B02 missing support and command formations");
        const auto& relations = declared_.Session()->Runtime().Query().Relations();
        const auto& positions = relations.Outgoing(kernel::StableRelationTypeId("dillen.force.location"), {supportDivision_});
        Require(positions.size() == 1, "B02 missing support position");
        supportOrigin_ = relations.Find(*positions.begin())->target.value;
        for (bool mixed : {false, true})
        {
            std::vector<std::uint64_t> units{headquarters};
            if (mixed) units.push_back(supportDivision_);
            SelectOrderMarkers(units);
            Require(FleetRightClick(land.target, true, mixed) && Flag("military.tactical.open"),
                    "B02 missing HQ land order panel");
            const auto& rows = MilitaryRows("military.tactical.rows").items;
            Require(!rows.empty() && std::none_of(rows.begin(), rows.end(), [](const auto& row) {
                return MilitaryField(row, "kind") == "support_attack" && MilitaryField(row, "enabled") == "1";
            }), "B02 support exposed for selection containing a headquarters");
            Click({"land_unit_order", "cancel"});
        }
        SelectOrderMarkers({supportDivision_});
        Require(FleetRightClick(land.target, true) && Flag("military.tactical.open"),
                "B02 support tactical panel did not open");
        ChooseOrder("land_unit_order", "support_attack");
        Click({"land_unit_order", "accept"});
        Require(!Flag("military.tactical.open") &&
            MilitaryState<std::string>(supportDivision_, "dillen.force.transport", "mission") == "support_attack",
            "B02 support order before contact was not accepted");
        std::cout << "desktop session: B02 support accepted, headquarters and mixed groups excluded" << std::endl;
        Click({"single_unitpanel", "remove_unit_from_selection_button"});
        SetSupportSupplies(0.0);
    }

    void CheckSupportEntry(const BattleWatch& watch, std::uint64_t active, bool restored)
    {
        BattleFixture probe(*this);
        const kernel::EntityId unit{supportDivision_};
        const auto owners = probe.Links(unit, "dillen.country.force_node", true);
        Require(owners.size() == 1, "B02 detached support actor");
        const auto movement = probe.Arguments(unit, {owners.front(), {watch.province}});
        const auto battle = probe.Arguments(unit, {owners.front(), {active}});
        const bool orders = probe.Allows("dillen.force.movement::support_attack", movement);
        const bool step = probe.Allows("dillen.force.movement::support_attack", movement, "entry");
        const bool join = probe.Allows("dillen.combat.join::attacker", battle);
        const auto& values = MilitaryState<kernel::MechanismValue::Object>(supportDivision_, "dillen.force.node", "values");
        const auto& order = std::get<kernel::MechanismValue::Object>(values.at("land_order").data);
        std::cout << "desktop session: B02 supplies=" << restored << " order=" << orders << " entry=" << step
                  << " join=" << join << " move=" << probe.Allows("dillen.force.movement::move", movement)
                  << " border=" << probe.Allows("dillen.force.movement::move", movement, "entry")
                  << " support=" << supportDivision_ << " location=" << supportOrigin_ << " province=" << watch.province
                  << " actor=" << owners.front().value << " movement_actor="
                  << MilitaryState<kernel::MechanismReference>(supportDivision_, "dillen.force.movement", "actor").value
                  << " kind=" << std::get<std::string>(order.at("kind").data)
                  << " start=" << std::get<std::int64_t>(order.at("not_before").data)
                  << " status=" << MilitaryState<std::string>(supportDivision_, "dillen.force.movement", "status")
                  << " settled=" << MilitaryState<bool>(supportDivision_, "dillen.supply.unit", "settled") << std::endl;
        Require(step == restored && join == restored, "B02 support predicates do not follow supply");
    }

    void CheckSupportOrder(const BattleWatch& watch, std::uint64_t active)
    {
        if (supportJoined_) return;
        const auto& relations = declared_.Session()->Runtime().Query().Relations();
        const auto& positions = relations.Outgoing(kernel::StableRelationTypeId("dillen.force.location"), {supportDivision_});
        Require(positions.size() == 1 && relations.Find(*positions.begin())->target.value == supportOrigin_,
                "B02 support unit advanced into target");
        const auto& joins = relations.Incoming(kernel::StableRelationTypeId("dillen.battle.attacker"), {supportDivision_});
        if (!supportRestored_)
        {
            Require(joins.empty(), "B02 support joined prematurely or without supply");
            if (active)
            {
                Require(MilitaryState<std::string>(supportDivision_, "dillen.force.transport", "mission") == "support_attack",
                        "B02 waiting support order was lost");
                CheckSupportEntry(watch, active, false);
                SetSupportSupplies(1);
                CheckSupportEntry(watch, active, true);
                supportRestored_ = true;
            }
            return;
        }
        if (!joins.empty())
        {
            Require(active && joins.size() == 1 && relations.Find(*joins.begin())->source.value == active,
                    "B02 support joined a different battle");
            supportJoined_ = true;
            std::cout << "desktop session: B02 support joined after supply restored; own location retained" << std::endl;
        }
    }

    void IssueBorderOrder()
    {
        for (const auto& [source, target] : {std::pair{5653u, 5623u}, std::pair{5622u, 5640u},
            std::pair{7514u, 7511u}, std::pair{7493u, 5661u}, std::pair{7517u, 5681u}})
        {
            if (SmokeOption("DILLEN_SMOKE_SUPPORT") && source != 5622) continue;
            BattleWatch land{FormationAt("division", source), target, false};
            if (!land.unit)
            {
                std::cout << "desktop session: B02 no division at " << source << " -> " << target << std::endl;
                continue;
            }
            OpenBattleOrder(land);
            const auto* rows = Data().FindList("military.tactical.rows");
            if (!Flag("military.tactical.options.available") || Text("military.tactical.count") != "1"
                || Data().ResolveNumber("military.tactical.options.tactical_move") != 1 || !rows
                || std::none_of(rows->items.begin(), rows->items.end(), [](const auto& row) {
                    return MilitaryField(row, "kind") == "tactical_move" && MilitaryField(row, "enabled") == "1";
                }))
            {
                Click({"land_unit_order", "cancel"});
                Click({"single_unitpanel", "remove_unit_from_selection_button"});
                continue;
            }
            const auto now = static_cast<std::int64_t>(Data().ResolveNumber("military.land.now"));
            ChooseOrder("land_unit_order", "tactical_move");
            if (SmokeOption("DILLEN_SMOKE_WAIT_SYNC")) Click({"land_unit_order", "sync_checkbox"});
            Click({"land_unit_order", "accept"});
            Require(!Flag("military.tactical.open") && Text("military.detail.order") == "moving",
                "B02 move not committed: " + Text("military.detail.order"));
            if (SmokeOption("DILLEN_SMOKE_WAIT")) PrepareLandCooldown(land.unit, now + 3);
            const auto& route = MilitaryState<kernel::MechanismValue::List>(land.unit, "dillen.force.movement", "route");
            Require(route.size() == 1, "B02 expected a direct border crossing");
        CheckPathStyle(std::to_string(land.unit), "1");
            const auto& leg = std::get<kernel::MechanismValue::Object>(route.front().data);
            const auto destination = std::get<kernel::MechanismReference>(leg.at("province").data).value;
            const auto distance = std::get<double>(leg.at("length").data);
            const auto speed = MilitaryState<double>(land.unit, "dillen.force.movement", "speed");
            Require(MilitaryState<std::int64_t>(destination, "dillen.map.geography", "source_id") == target
                && speed > 0 && distance > 0 && std::isfinite(distance / speed) && distance / speed <= 168,
                "B02 unexpected march destination or leg exceeds seven-day smoke budget");
            marchCheckHours_ = static_cast<std::uint64_t>(std::ceil(distance / speed)) + 2;
            std::cout << "desktop session: B02 " << source << " -> " << target << " unit=" << land.unit
                      << " length=" << distance << " speed=" << speed << std::endl;
            Click({"single_unitpanel", "remove_unit_from_selection_button"});
            if (SmokeOption("DILLEN_SMOKE_SUPPORT")) IssueSupportOrder(land, source);
            battleWatches_.push_back(land);
            return;
        }
        throw std::runtime_error("B02 no historical border pair has an enabled tactical move");
    }

    void CheckBattleOrders(bool bombingOnly)
    {
        stage_ = "B02/B06 CHI orders";
        const auto opening = Tick();
        PrepareBattleOutliner();
        if (!bombingOnly)
        {
            try
            {
                IssueBorderOrder();
            }
            catch (const std::runtime_error& failure)
            {
                landOrderFailure_ = failure.what();
                std::cerr << "desktop session: B02 " << landOrderFailure_ << "; continuing B06" << std::endl;
                if (Visible({"land_unit_order", "cancel"})) Click({"land_unit_order", "cancel"});
                if (Visible({"single_unitpanel", "remove_unit_from_selection_button"}))
                    Click({"single_unitpanel", "remove_unit_from_selection_button"});
            }
        }
        stage_ = "B06 CHI strategic bombing";
        BattleWatch raid{FormationAt("air", 7523), 7508, true};
        OpenBattleOrder(raid);
        ChooseOrder("air_unit_order", "strategic_bombing");
        Click({"air_unit_order", "point_target_button"});
        const bool daylight = SmokeOption("DILLEN_SMOKE_DAY_RAID");
        if (daylight) Click({"air_unit_order", "day_checkbox"});
        Require(Text("air.orders.draft.province") == "7508" && Text("air.orders.draft.shape") == "point"
            && Text("air.orders.draft.kind") == "strategic_bombing" && Text("air.orders.draft.stance") == "0"
            && Text("air.orders.draft.period") == (daylight ? "0" : "2") && Flag("air.orders.continuous")
            && Text("air.orders.draft.start") == Text("air.orders.clock.now")
            && Text("air.orders.draft.supported") == "1" && Text("military.service.ready") == "1",
            "B06 strategic bombing draft not ready at Wuhan");
        Click({"air_unit_order", "accept"});
        Require(!Flag("military.tactical.open") && Text("air.orders.execution.kind") == "strategic_bombing"
            && Text("air.orders.execution.targets") == "1" && Text("air.orders.execution.period") == (daylight ? "0" : "2"),
            "B06 schedule not committed: " + Text("air.orders.execution.reason"));
        battleWatches_.push_back(raid);
        std::cout << "desktop session: B06 7523 -> 7508 unit=" << raid.unit
                  << " state=" << Text("air.orders.execution.state") << std::endl;
        Click({"single_unitpanel", "remove_unit_from_selection_button"});
        Require(Tick() == opening && Flag("host.paused") && Text("military.selected") == "0",
                "battle orders advanced time or left a formation selected");
        CheckBattleFrame();
    }

    struct BattleFixture
    {
        using Entity = kernel::EntityId;
        using Ref = kernel::MechanismReference;
        using Value = kernel::MechanismValue;
        using Args = runtime::SemanticEffectArguments;
        static constexpr auto mission = "dillen.force.sea_air_mission";
        static constexpr auto movement = "dillen.force.movement";
        static constexpr auto superiority = "dillen.force.missions::air_superiority";
        static constexpr auto schedule = "dillen.force.missions::air_order";
        static constexpr auto retreat = "dillen.assembly.battle::retreat";

        struct Flight
        {
            Entity actor, unit, home;
            std::vector<Entity> wings;
        };

        Scenario& scene;
        runtime::KernelRuntime& engine;
        kernel::AlgorithmExecutionPolicy queryPolicy, commandPolicy;
        Flight player{}, opponent{};
        Entity target{}, outsider{};
        std::uint32_t source = 0;
        bool withdrawn = false;

        explicit BattleFixture(Scenario& owner) : scene(owner), engine(owner.declared_.Session()->Runtime())
        {
            for (const auto& asset : scene.declared_.PresentationAssets())
                if (asset.kind == "desktop_view")
                {
                    queryPolicy.instructionBudget = static_cast<std::uint32_t>(std::stoul(asset.properties.at("query_budget")));
                    commandPolicy.instructionBudget = static_cast<std::uint32_t>(std::stoul(asset.properties.at("command_budget")));
                    return;
                }
            throw std::runtime_error("missing desktop command policy");
        }

        template<typename Type>
        const Type& State(Entity entity, const char* component, const char* field) const
        {
            return scene.MilitaryState<Type>(entity.value, component, field);
        }

        Entity Named(const char* type, const std::string& name) const
        {
            const auto entity = kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId(type), name));
            Require(engine.Query().Entities().Find(entity) != nullptr, "B05 missing " + name);
            return entity;
        }

        Entity Province(std::uint32_t number) const
        {
            const auto province = Named("dillen.map.region", "dillen.map.region_" + std::to_string(number));
            Require(State<std::int64_t>(province, "dillen.map.geography", "source_id") == number, "B05 wrong region ID");
            return province;
        }

        std::vector<Entity> Links(Entity subject, const char* name, bool incoming = false) const
        {
            const auto type = kernel::StableRelationTypeId(name);
            const auto& relations = engine.Query().Relations();
            const auto& edges = incoming ? relations.Incoming(type, subject) : relations.Outgoing(type, subject);
            std::vector<Entity> result;
            for (const auto link : edges)
            {
                const auto* edge = relations.Find(link);
                Require(edge != nullptr, std::string("B05 missing edge ") + name);
                result.push_back(incoming ? edge->source : edge->target);
            }
            return result;
        }

        Ref Reference(Entity subject) const
        {
            const auto* record = engine.Query().Entities().Find(subject);
            Require(record != nullptr, "B05 missing entity " + std::to_string(subject.value));
            return {kernel::MechanismReferenceKind::Entity, record->type.value, subject.value};
        }

        Args Arguments(Entity subject, std::initializer_list<Entity> roles) const
        {
            Args args;
            args.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                Reference(subject).type, subject.value, {}};
            for (const auto role : roles) args.roles.emplace_back(std::vector<Ref>{Reference(role)});
            return args;
        }

        bool Allows(const char* name, const Args& args, const char* predicate = "trigger") const
        {
            const auto program = kernel::StableContextProgramId(name);
            const auto result = engine.QueryContextPredicate(program, kernel::StableContextPredicateId(program, predicate),
                args, queryPolicy);
            using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
            Require(result.outcome == Outcome::Match || result.outcome == Outcome::NoMatch,
                std::string("B05 ") + name + " " + predicate + " outcome="
                + std::to_string(static_cast<int>(result.outcome)) + ": " + result.message);
            return result.outcome == Outcome::Match;
        }

        std::string ModelKey(Entity wing) const
        {
            const auto& values = State<Value::Object>(wing, "dillen.force.node", "values");
            const kernel::StaticDefinitionId definition{std::get<Ref>(values.at("type").data).value};
            const auto& catalog = scene.declared_.Session()->Catalog();
            const auto slot = catalog.ResolveStaticDefinitionFieldSlot(definition, "source_key");
            const auto* key = slot ? catalog.FindStaticDefinitionValue(definition, *slot) : nullptr;
            Require(key != nullptr, "B05 wing has no unit definition");
            return std::get<std::string>(key->data);
        }

        bool FindFlight(Flight& flight, Entity actor, std::uint32_t base) const
        {
            const auto home = Province(base);
            const auto controller = Links(home, "dillen.country.controls_region", true);
            Require(controller.size() == 1, "B05 ambiguous airfield control");
            const auto station = Allows("dillen.force.movement::air_station", Arguments(home, {actor}));
            std::cout << "desktop session: B05 base=" << base << " controller="
                      << State<std::string>(controller.front(), "dillen.country.identity", "source_tag")
                      << " actor=" << State<std::string>(actor, "dillen.country.identity", "source_tag")
                      << " air_station=" << station << std::endl;
            for (const auto unit : Links(home, "dillen.force.location", true))
            {
                if (State<std::string>(unit, "dillen.force.node", "kind") != "air"
                    || Links(unit, "dillen.country.force_node", true) != std::vector<Entity>{actor}
                    || Links(unit, "dillen.force.base") != std::vector<Entity>{home}
                    || !Links(unit, "dillen.battle.member", true).empty()) continue;
                auto wings = Links(unit, "dillen.force.parent", true);
                std::size_t fighters = 0;
                std::optional<double> reach;
                bool supplied = true;
                for (const auto wing : wings)
                {
                    Require(State<std::string>(wing, "dillen.force.node", "kind") == "wing", "B05 unexpected air child");
                    if (ModelKey(wing) == "interceptor") ++fighters;
                    const auto* range = State<Value::Object>(wing, "dillen.force.transport", "actual").get("range");
                    const auto radius = range ? std::get<double>(range->data) : 0.0;
                    reach = std::min(reach.value_or(radius), radius);
                    const auto* fuel = State<Value::Object>(wing, "dillen.supply.unit", "satisfaction").get("fuel");
                    if (State<bool>(wing, "dillen.supply.unit", "fuel_active") && fuel && std::get<double>(fuel->data) <= 0)
                        supplied = false;
                }
                if (!fighters || (base != 5834 && (fighters != 2 || wings.size() != 2))) continue;
                const bool ready = Allows("dillen.force.movement::air_ready", Arguments(unit, {actor}));
                std::cout << "desktop session: B05 unit=" << unit.value << " interceptors=" << fighters
                          << " wings=" << wings.size() << " range=" << reach.value_or(0.0)
                          << " fuel_ok=" << supplied << " ready=" << ready << std::endl;
                if (!station || !ready || !supplied) continue;
                flight = {actor, unit, home, std::move(wings)};
                return true;
            }
            return false;
        }

        void SelectFlights()
        {
            const auto world = Named("dillen.world.state", "dillen.world.initial_state");
            const auto china = Named("dillen.country", "dillen.country.chi");
            const auto japan = Named("dillen.country", "dillen.country.jap");
            outsider = Named("dillen.country", "dillen.country.wjw");
            const auto* published = scene.gui_.Model().PublishedValue("session.player");
            Require(published && std::get<Ref>(published->data) == Reference(china)
                && State<Ref>(world, "dillen.ai.session", "player") == Reference(china)
                && State<std::string>(japan, "dillen.country.identity", "source_tag") == "JAP",
                "B05 player or opposing actor mismatch");
            Require(FindFlight(player, china, 7523), "B05 no eligible CHI interceptor pair at 7523");
            for (const auto base : {7508u, 5834u})
            {
                if (!FindFlight(opponent, japan, base)) continue;
                Require(Allows("dillen.force.sea_air_combat::air", Arguments(player.unit, {china, opponent.unit, world}), "hostility")
                    && Allows("dillen.force.sea_air_combat::air", Arguments(opponent.unit, {japan, player.unit, world}), "hostility"),
                    "B05 selected formations are not hostile");
                for (const auto number : {14172u, 5754u, 7530u, 7544u, 5791u})
                {
                    const auto goal = Province(number);
                    if (goal == player.home || goal == opponent.home) continue;
                    const auto own = Allows(superiority, Arguments(player.unit, {china, goal}));
                    const auto enemy = Allows(superiority, Arguments(opponent.unit, {japan, goal}));
                    std::cout << "desktop session: B05 target=" << number << " CHI=" << own << " JAP=" << enemy << std::endl;
                    if (!own || !enemy) continue;
                    Require(!Allows(superiority, Arguments(player.unit, {japan, goal}))
                        && !Allows(superiority, Arguments(opponent.unit, {china, goal})), "B05 foreign actor allowed");
                    target = goal;
                    source = number;
                    return;
                }
            }
            throw std::runtime_error("B05 no common legal air_superiority target for the historical candidates");
        }

        void CheckRoute(const Flight& flight, bool returning) const
        {
            const auto destination = returning ? flight.home : target;
            const auto& route = State<Value::List>(flight.unit, movement, "route");
            Require(State<std::string>(flight.unit, movement, "status") == "moving"
                && State<Ref>(flight.unit, movement, "actor") == Reference(flight.actor)
                && State<bool>(flight.unit, movement, "withdrawing") == returning && !route.empty()
                && State<Ref>(flight.unit, "dillen.force.transport", "destination") == Reference(destination),
                "B05 missing or misdirected flight " + std::to_string(flight.unit.value));
            auto previous = returning ? target : flight.home;
            for (const auto& step : route)
            {
                const auto& leg = std::get<Value::Object>(step.data);
                const Entity next{std::get<Ref>(leg.at("province").data).value};
                Require(Allows("dillen.force.movement::air_leg", Arguments(next, {flight.actor, previous}))
                    && (returning || Allows("dillen.force.movement::air_leg", Arguments(previous, {flight.actor, next}))),
                    "B05 no legal return leg for unit " + std::to_string(flight.unit.value));
                previous = next;
            }
            Require(previous == destination, "B05 flight route has wrong endpoint");
        }

        void CheckPlan(const Flight& flight, const Value::Object& request) const
        {
            const auto& plan = State<Value::Object>(flight.unit, mission, "air_plan");
            Require(State<bool>(flight.unit, mission, "enabled") && State<std::string>(flight.unit, mission, "mode") == "air_superiority"
                && State<std::string>(flight.unit, mission, "phase") == "patrol"
                && State<Ref>(flight.unit, mission, "issuer") == Reference(flight.actor)
                && State<Ref>(flight.unit, mission, "outbound") == Reference(target)
                && Links(flight.unit, "dillen.battle.member", true).empty() && plan.get("kind"),
                "B05 sortie not assigned to its issuing country: " + State<std::string>(flight.unit, mission, "reason"));
            const auto& targets = std::get<Value::List>(plan.at("targets").data);
            Require(std::get<Ref>(plan.at("issuer").data) == Reference(flight.actor)
                && std::get<std::string>(plan.at("kind").data) == "air_superiority"
                && std::get<std::string>(plan.at("shape").data) == "point"
                && targets.size() == 1 && std::get<Ref>(targets.front().data) == Reference(target),
                "B05 wrong plan issuer or target");
            for (const auto* key : {"province", "start", "end", "period", "stance"})
                Require(std::get<std::int64_t>(plan.at(key).data) == std::get<std::int64_t>(request.at(key).data),
                        std::string("B05 plan changed ") + key);
            CheckRoute(flight, false);
        }

        void Order()
        {
            scene.stage_ = "B05 CHI/JAP air superiority";
            const auto opening = scene.Tick();
            scene.PrepareBattleOutliner();
            SelectFlights();
            scene.OpenBattleOrder({player.unit.value, source, false}, true);
            scene.ChooseOrder("air_unit_order", "air_superiority");
            scene.Click({"air_unit_order", "point_target_button"});
            if (scene.Text("air.orders.draft.stance") == "0") scene.Click({"air_unit_order", "increase_stance_button"});
            Require(scene.Text("air.orders.draft.kind") == "air_superiority"
                && scene.Text("air.orders.draft.province") == std::to_string(source)
                && scene.Text("air.orders.draft.shape") == "point" && scene.Text("air.orders.draft.period") == "2"
                && scene.Flag("air.orders.continuous") && scene.Text("air.orders.draft.quick") == "0"
                && scene.Text("air.orders.draft.start") == scene.Text("air.orders.clock.now")
                && scene.Text("air.orders.draft.supported") == "1" && scene.Text("military.service.ready") == "1",
                "B05 no enabled immediate point patrol schedule");
            const auto* draft = scene.gui_.Model().PublishedValue("air.orders.draft", "request");
            Require(draft != nullptr, "B05 missing point order request");
            auto orders = Arguments(opponent.unit, {opponent.actor, target});
            orders.inputs.emplace("request", *draft);
            const auto& request = std::get<Value::Object>(orders.inputs.at("request").data);
            Require(Allows(schedule, orders), "B05 JAP cannot schedule the same patrol at this hour");
            scene.Click({"air_unit_order", "accept"});
            Require(!scene.Flag("military.tactical.open") && scene.Text("air.orders.execution.kind") == "air_superiority"
                && scene.Text("air.orders.execution.targets") == "1", "B05 CHI schedule not committed by UI");
            CheckPlan(player, request);
            scene.Click({"single_unitpanel", "remove_unit_from_selection_button"});
            const auto revision = engine.Query().Revision();
            const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(schedule), std::nullopt,
                orders, engine.Query().Tick(), commandPolicy);
            Require(result && engine.Query().Revision() > revision,
                "B05 JAP order failed: " + result.precondition.message + " " + result.effects.message);
            scene.gui_.Invalidate();
            scene.Frame();
            CheckPlan(opponent, request);
            CheckPlan(player, request);
            Require(scene.Tick() == opening && scene.Flag("host.paused") && scene.Text("military.selected") == "0"
                && scene.Text("session.player_tag") == "CHI", "B05 orders advanced time or changed player");
            std::cout << "desktop session: B05 CHI=" << player.unit.value << " JAP=" << opponent.unit.value
                      << " -> " << source << " patrol start=" << std::get<std::int64_t>(request.at("start").data) << std::endl;
        }

        void Open(Entity battle, bool playerAttacks) const
        {
            const auto id = std::to_string(battle.value);
            const auto& rows = scene.MilitaryRows("outliner_list").items;
            int index = -1;
            for (std::size_t row = 0; row < rows.size(); ++row)
            {
                if (rows[row].id != battle.value) continue;
                Require(index == -1 && MilitaryField(rows[row], "row_type") == "battle"
                    && MilitaryField(rows[row], "section") == "3" && MilitaryField(rows[row], "source_id") == std::to_string(source),
                    "B05 duplicate or misclassified air encounter");
                index = static_cast<int>(row);
            }
            Require(index >= 0 && scene.Data().FindStableListItem("military.battles", battle.value),
                    "B05 live engagement absent from outliner or battles");
            scene.Click({"outliner", "outliner_standard", "outliner_list", index});
            Require(scene.Text("military.battle.selected") == id && scene.Flag("military.fight.available")
                && scene.Flag("military.battle.view.available") && scene.Text("military.battle.view.id") == id
                && scene.Text("military.battle.view.source_id") == std::to_string(source)
                && scene.Text("military.battle.view.domain") == "air" && scene.Flag("military.battle.view.bombing", false)
                && scene.Text("military.battle.view.attacker_tag") == (playerAttacks ? "CHI" : "JAP")
                && scene.Text("military.battle.view.defender_tag") == (playerAttacks ? "JAP" : "CHI")
                && scene.Visible({"combat", "closebutton"}) && scene.Visible({"combat", "retreat_button"}),
                "B05 wrong combat panel, participants or controls for " + id);
            const auto& parts = scene.MilitaryRows("military.battle.air_rows").items;
            Require(parts.size() == player.wings.size() + opponent.wings.size(), "B05 wrong wing row count");
            for (const auto* flight : {&player, &opponent})
            {
                const auto side = (flight == &player) == playerAttacks ? "attacker" : "defender";
                for (const auto wing : flight->wings)
                {
                    const auto* part = scene.Data().FindStableListItem("military.battle.air_rows", wing.value);
                    Require(Links(wing, "dillen.battle.member", true) == std::vector<Entity>{battle}
                        && part && MilitaryField(*part, "row_kind") == "part" && MilitaryField(*part, "side") == side,
                        "B05 missing or misplaced wing " + std::to_string(wing.value));
                }
            }
        }

        void Observe()
        {
            const auto tick = scene.Tick();
            scene.stage_ = "B05 air contact tick=" + std::to_string(tick);
            const auto battles = Links(player.unit, "dillen.battle.member", true);
            if (battles.empty())
            {
                std::cout << "desktop session: B05 tick=" << tick;
                for (const auto* flight : {&player, &opponent})
                {
                    const auto location = Links(flight->unit, "dillen.force.location");
                    Require(location.size() == 1, "B05 flight lost its location");
                    std::cout << " unit=" << flight->unit.value << '@'
                              << State<std::int64_t>(location.front(), "dillen.map.geography", "source_id")
                              << ':' << State<std::string>(flight->unit, mission, "phase")
                              << ':' << State<std::string>(flight->unit, mission, "reason");
                }
                std::cout << std::endl;
                return;
            }
            Require(battles.size() == 1 && Links(opponent.unit, "dillen.battle.member", true) == battles,
                    "B05 the ordered formations did not meet in the same battle");
            const auto battle = battles.front();
            const auto active = [&] {
                return State<std::string>(battle, "dillen.battle.state", "status") == "sea_air_active"
                    && State<std::string>(battle, "dillen.battle.sea_air", "domain") == "air"
                    && State<std::string>(battle, "dillen.battle.sea_air", "phase") == "engaged";
            };
            const auto attackers = Links(battle, "dillen.battle.attacker");
            const auto defenders = Links(battle, "dillen.battle.defender");
            const bool playerAttacks = attackers == std::vector<Entity>{player.unit};
            Require(active() && Links(battle, "dillen.battle.field") == std::vector<Entity>{target}
                && Links(player.unit, "dillen.force.location") == std::vector<Entity>{target}
                && Links(opponent.unit, "dillen.force.location") == std::vector<Entity>{target}
                && (playerAttacks || attackers == std::vector<Entity>{opponent.unit})
                && defenders == std::vector<Entity>{playerAttacks ? opponent.unit : player.unit},
                "B05 not a live CHI/JAP air engagement over the ordered province");
            const auto revision = engine.Query().Revision();
            Open(battle, playerAttacks);
            scene.Click({"combat", "closebutton"});
            Require(scene.Text("military.battle.selected") == "0" && !scene.Visible({"combat", "closebutton"})
                && active() && engine.Query().Revision() == revision && scene.Tick() == tick,
                "B05 close changed the engagement or failed to deselect");
            Open(battle, playerAttacks);
            const auto command = Arguments(battle, {player.actor});
            const bool allowed = Allows(retreat, command);
            Require(!Allows(retreat, Arguments(battle, {outsider})) && scene.Flag("military.battle.view.can_retreat", allowed),
                    "B05 foreign retreat allowed or panel disagrees with player permission");
            Require(allowed, "B05 live encounter has no legal player retreat");
            Require(State<Value::Object>(player.unit, mission, "air_plan").get("kind")
                && State<Value::Object>(opponent.unit, mission, "air_plan").get("kind"),
                "B05 patrol schedule missing before retreat");
            scene.Click({"combat", "retreat_button"});
            Require(scene.Tick() == tick && engine.Query().Revision() > revision
                && State<Value::Object>(player.unit, mission, "air_plan").empty()
                && State<Value::Object>(opponent.unit, mission, "air_plan").get("kind")
                && State<std::string>(battle, "dillen.battle.state", "status") == "sea_air_complete"
                && State<std::string>(battle, "dillen.battle.sea_air", "phase") == "completed",
                "B05 retreat did not finish this battle and clear only the player plan");
            CheckRoute(player, true);
            Require(!Allows(retreat, command) && !scene.Data().FindStableListItem("military.battles", battle.value)
                && !scene.Data().FindStableListItem("outliner_list", battle.value)
                && !scene.Flag("military.battle.view.available") && !scene.Visible({"combat", "closebutton"})
                && !scene.Visible({"combat", "retreat_button"}), "B05 retired battle still actionable");
            withdrawn = true;
            std::cout << "desktop session: B05 battle=" << battle.value << " target=" << source
                      << " CHI retreat tick=" << tick << " unit=" << player.unit.value << std::endl;
        }
    };

    std::optional<BattleFixture> airEncounter_;

    struct UndergroundOrders : BattleFixture
    {
        using BattleFixture::BattleFixture;
        static constexpr auto network = "dillen.map.underground";
        static constexpr auto buildings = "dillen.map.buildings";
        static constexpr auto spread = "dillen.underground::spawn_underground";
        std::int64_t initialDay = -1;

        const Value::Object& Record() const { return State<Value::Object>(target, network, "record"); }

        static constexpr auto politicalPools = "dillen.country.political_pools";
        static constexpr auto objectives = "dillen.country.allied_objectives";

        void SetDistrictPoints(std::int64_t amount)
        {
            auto placement = State<Value::Object>(player.actor, politicalPools, "spy_placement");
            placement.try_emplace("foreign_by_tag", Value::Object{});
            auto& abroad = std::get<Value::Object>(placement["foreign_by_tag"].data);
            abroad.try_emplace("JAP", Value::Object{});
            auto& site = std::get<Value::Object>(abroad["JAP"].data);
            site["covert_ops_milli"] = Value(amount);
            const auto component = kernel::StableComponentTypeId(politicalPools);
            const auto slot = scene.declared_.Session()->Catalog().ResolveComponentFieldSlot(component, 1, "spy_placement");
            Require(slot.has_value(), "missing covert placement");
            kernel::WorldTransaction transaction;
            transaction.commands.push_back(kernel::WorldCommand::SetComponentField(player.actor, component, *slot, Value(std::move(placement))));
            Require(static_cast<bool>(engine.ApplyImmediate(transaction, scene.Tick())), "covert points setup failed");
        }

        void PrepareDistrict()
        {
            const auto scout = kernel::StableContextProgramId("dillen.covert::scout_area");
            SetDistrictPoints(14999);
            const auto denied = engine.ApplyContextProgram(scout, std::nullopt, Arguments(target, {player.actor}), scene.Tick(), commandPolicy);
            Require(!denied && !Allows("dillen.covert::scout_area", Arguments(target, {player.actor})), "fractional covert point spent");
            SetDistrictPoints(30000);
            Require(Allows("dillen.covert::scout_area", Arguments(target, {player.actor})), "funded scout command unavailable");
        }

        void CheckDistrict()
        {
            const Control request{"province_view", "set_cooperation"};
            const Control covert{"province_view", "open_cov_ops"};
            scene.Click(covert);
            scene.Until("covert list", [&] { return !scene.Busy() && scene.Flag("province.covert_open"); });
            scene.Click(request);
            scene.Until("ally objective list", [&] {
                return !scene.Busy() && scene.Flag("province.covert_open", false)
                    && scene.Text("province.cooperation.source_id") == "5623";
            });
            const auto& candidates = scene.MilitaryRows("province.cooperation.choices").items;
            Require(!candidates.empty(), "no eligible allied objectives");
            const auto ally = Entity{candidates.front().id};
            const std::string partnerTag = scene.MilitaryField(candidates.front(), "tag");
            Require(State<std::string>(ally, "dillen.country.identity", "source_tag") == partnerTag,
                "ally objective was keyed by position instead of country");
            const Control objective{"province_view", "objective", "cooperation_list", 0};
            const auto mirrors = [&](bool active) {
                const auto& sent = State<Value::List>(player.actor, objectives, "asking");
                const auto& received = State<Value::List>(ally, objectives, "asked");
                if (!active) return sent.empty() && received.empty();
                if (sent.size() != 1 || received.size() != 1) return false;
                const auto& requestRow = std::get<Value::Object>(sent.front().data);
                const auto& responseRow = std::get<Value::Object>(received.front().data);
                return std::get<Ref>(requestRow.at("province").data).value == target.value
                    && std::get<Ref>(responseRow.at("province").data).value == target.value
                    && std::get<Ref>(requestRow.at("country").data).value == ally.value
                    && std::get<Ref>(responseRow.at("requester").data).value == player.actor.value;
            };
            for (const bool active : {true, false, true})
            {
                scene.Click(objective);
                scene.Until(active ? "request allied help" : "withdraw allied help", [&] {
                    return !scene.Busy() && mirrors(active)
                        && scene.MilitaryRows("province.cooperation.flags").size() == (active ? 1u : 0u);
                });
            }
            const auto cleared = engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.allied_objectives::clear"),
                std::nullopt, Arguments(ally, {}), scene.Tick(), commandPolicy);
            Require(static_cast<bool>(cleared) && mirrors(false), "coalition departure left a stale objective");
            std::cout << "desktop session: 5623 allied objective " << partnerTag << " set/unset/set and two-way departure" << std::endl;
            scene.Click(covert);
            scene.Until("close alliance and show covert missions", [&] {
                return !scene.Busy() && scene.Flag("province.covert_open") && scene.Text("province.cooperation.source_id") == "0";
            });
            const auto& rows = scene.MilitaryRows("cov_ops_list").items;
            for (const auto& row : rows)
                std::cout << "desktop session: covert " << scene.MilitaryField(row, "key")
                    << " enabled=" << scene.MilitaryField(row, "enabled") << std::endl;
            const auto scout = std::find_if(rows.begin(), rows.end(), [&](const auto& row) {
                const auto* enabled = row.Find("enabled");
                return scene.MilitaryField(row, "key") == "scout_area" && enabled && presentation::gui::GuiDataValueToBool(*enabled);
            });
            Require(scout != rows.end(), "scout missing from selectable missions");
            scene.Click({"province_view", "selectbutton", "cov_ops_list", static_cast<int>(scout - rows.begin())});
            scene.Until("30 day local scouting modifier", [&] {
                return !scene.Busy() && State<Value::Object>(target, "dillen.supply.province", "static_sources").count("covertopsmod_scout");
            });
            const auto& placement = State<Value::Object>(player.actor, politicalPools, "spy_placement");
            const auto& abroad = std::get<Value::Object>(placement.at("foreign_by_tag").data);
            const auto& site = std::get<Value::Object>(abroad.at("JAP").data);
            Require(std::get<std::int64_t>(site.at("covert_ops_milli").data) == 15000
                && !Allows("dillen.covert::scout_area", Arguments(target, {player.actor})),
                "wrong covert debit or active scouting mission could be repeated");
            std::cout << "desktop session: 5623 covert scout cost=15000 remaining=15000 repeat blocked" << std::endl;
            if (SmokeOption("DILLEN_SMOKE_OPERATIONS")) CheckOperations();
        }

        void CheckOperations()
        {
            const auto click = [&](const char* key) {
                const auto& choices = scene.MilitaryRows("cov_ops_list").items;
                const auto selected = std::find_if(choices.begin(), choices.end(), [&](const auto& row) {
                    const auto* enabled = row.Find("enabled");
                    return scene.MilitaryField(row, "key") == key && enabled
                        && presentation::gui::GuiDataValueToBool(*enabled);
                });
                Require(selected != choices.end(), std::string("missing district operation: ") + key);
                scene.Click({"province_view", "selectbutton", "cov_ops_list", static_cast<int>(selected - choices.begin())});
            };
            const auto points = [&] {
                const auto& placement = State<Value::Object>(player.actor, politicalPools, "spy_placement");
                const auto& abroad = std::get<Value::Object>(placement.at("foreign_by_tag").data);
                const auto& site = std::get<Value::Object>(abroad.at("JAP").data);
                return std::get<std::int64_t>(site.at("covert_ops_milli").data);
            };
            click("sabotage_area");
            scene.Until("exact-cost covert sabotage", [&] {
                return !scene.Busy() && points() == 0
                    && State<Value::Object>(target, "dillen.supply.province", "static_sources").count("covertopsmod_sabotage");
            });
            Require(!Allows("dillen.covert::steal_battle_plans", Arguments(target, {player.actor})),
                "exhausted network could still steal plans");
            SetDistrictPoints(10000);
            const auto stolen = engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.covert::steal_battle_plans"),
                std::nullopt, Arguments(target, {player.actor}), scene.Tick(), commandPolicy);
            Require(static_cast<bool>(stolen) && points() == 0, "battle plans not received: "
                + stolen.precondition.message + stolen.effects.message);
            std::size_t confirmed = 0;
            for (const auto unit : Links(target, "dillen.force.location", true))
            {
                const auto& knowledge = State<Value::Object>(unit, "dillen.force.intelligence", "observations");
                const auto& sighting = std::get<Value::Object>(knowledge.at("CHI").data);
                Require(std::get<std::int64_t>(sighting.at("level").data) == 8
                    && std::get<std::int64_t>(sighting.at("expires_day").data) == initialDay + 15
                    && std::get<Ref>(sighting.at("observer").data).value == player.actor.value,
                    "battle plans missing level, observer or expiration");
                ++confirmed;
            }
            Require(confirmed > 0, "no unit observations tested");
            std::cout << "desktop session: sabotage=15000 battle plans=10000 stationed=" << confirmed
                << " observed=8 duration=15" << std::endl;
        }

        void VerifyObjectives() const
        {
            const auto actor = Named("dillen.country", "dillen.country.jap");
            const auto first = Named("dillen.country", "dillen.country.man");
            const auto second = Named("dillen.country", "dillen.country.meb");
            const auto world = Named("dillen.world.state", "dillen.world.initial_state");
            const auto post = [&](const char* command, const Args& arguments) {
                const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(command),
                    std::nullopt, arguments, scene.Tick(), commandPolicy);
                Require(static_cast<bool>(result), std::string(command) + ": "
                    + result.precondition.message + result.effects.message);
            };
            const auto update = [&] { post("dillen.ai.lua.agents::objectives", Arguments(actor, {world})); };
            const auto goals = [&](Entity head) {
                const auto& values = State<Value::Object>(head, "dillen.force.node", "values");
                std::map<std::uint64_t, std::int64_t> priorities;
                if (!values.count("plan")) return priorities;
                const auto& plan = std::get<Value::Object>(values.at("plan").data);
                if (!plan.count("objectives")) return priorities;
                for (const auto& entry : std::get<Value::List>(plan.at("objectives").data))
                {
                    const auto& goal = std::get<Value::Object>(entry.data);
                    const auto province = std::get<Ref>(goal.at("province").data).value;
                    const auto priority = std::get<std::int64_t>(goal.at("priority").data);
                    Require(priority > 0 && priorities.emplace(province, priority).second,
                        "duplicate or zero priority theatre objective");
                }
                return priorities;
            };
            for (const auto head : Links(actor, "dillen.country.force_node"))
            {
                if (State<std::string>(head, "dillen.force.node", "kind") != "theatre" || goals(head).empty()) continue;
                update();
                const auto baseline = goals(head);
                if (baseline.empty()) continue;
                const Entity province{baseline.begin()->first};
                auto boosted = baseline;
                boosted.at(province.value) += 100;
                const auto ask = [&](Entity sender, bool active) {
                    post(active ? "dillen.allied_objectives::set" : "dillen.allied_objectives::unset",
                        Arguments(sender, {actor, province}));
                    update();
                };
                ask(player.actor, true);
                Require(goals(head) == baseline, "foreign faction changed priority");
                ask(player.actor, false);
                ask(first, true);
                Require(goals(head) == boosted, "ally did not raise priority by 100");
                ask(second, true);
                Require(goals(head) == boosted, "two requests for the same province stacked");
                ask(first, false);
                Require(goals(head) == boosted, "one withdrawal removed another partner's request");
                ask(second, false);
                Require(goals(head) == baseline, "withdrawn allied objective stayed active");
                std::cout << "desktop session: JAP scheduled objectives=" << baseline.size()
                    << " province=" << State<std::int64_t>(province, "dillen.map.geography", "source_id")
                    << " priority=" << baseline.begin()->second << " MAN/MEB bonus=100 CHI=0 reset=yes" << std::endl;
                return;
            }
            throw std::runtime_error("scheduled agent did not record an active frontline");
        }

        void Change(const char* type, const char* field, Value::Object value)
        {
            const auto component = kernel::StableComponentTypeId(type);
            const auto slot = scene.declared_.Session()->Catalog().ResolveComponentFieldSlot(component, 1, field);
            Require(slot.has_value(), std::string("missing underground fixture field: ") + field);
            kernel::WorldTransaction transaction;
            transaction.commands.push_back(kernel::WorldCommand::SetComponentField(target, component, *slot, Value(std::move(value))));
            Require(static_cast<bool>(engine.ApplyImmediate(transaction, scene.Tick())), "underground fixture update failed");
        }

        void SetStrength(double amount)
        {
            auto record = Record();
            record["strength"] = Value(amount);
            Change(network, "record", std::move(record));
        }

        Entity RaisedArmy() const
        {
            const auto& receipt = State<Value::Object>(target, network, "last_rising");
            return Entity{std::get<Ref>(receipt.at("army").data).value};
        }

        void CheckReports(std::size_t count) const
        {
            const auto& lines = scene.MilitaryRows("map.resistance").items;
            const auto& journal = scene.MilitaryRows("map.log_entries").items;
            Require(lines.size() == count, "incorrect partisan notification count: " + std::to_string(lines.size()));
            const auto& report = lines.back();
            const auto message = scene.MilitaryField(report, "message");
            const auto place = scene.MilitaryField(report, "place");
            std::cout << "desktop session: rising reports=" << count << " message=" << message << std::endl;
            Require(scene.MilitaryField(report, "template") == "PARTISANS_LOG" && !place.empty()
                && message.size() > place.size() && message.find(place) != std::string::npos
                && message.find('$') == std::string::npos, "nonlocalized partisan report");
            for (const auto& entry : lines)
            {
                const auto text = scene.MilitaryField(entry, "message");
                const auto province = scene.MilitaryField(entry, "province");
                const auto published = std::count_if(journal.begin(), journal.end(), [&](const auto& line) {
                    return scene.MilitaryField(line, "text").find(text) != std::string::npos
                        && scene.MilitaryField(line, "target") == province;
                });
                const auto expected = std::count_if(lines.begin(), lines.end(), [&](const auto& line) {
                    return scene.MilitaryField(line, "message") == text && scene.MilitaryField(line, "province") == province;
                });
                Require(published == expected, "repeated or dropped journal report");
            }
            const auto holder = Named("dillen.country", "dillen.country.jap");
            const auto& box = State<Value::Object>(holder, "dillen.country.occupation_policy", "resistance_reports");
            const auto& receipts = std::get<Value::List>(box.at("rows").data);
            Require(receipts.size() == count, "wrong number of controller messages");
            const auto& warning = std::get<Value::Object>(receipts.back().data);
            Require(std::get<std::string>(warning.at("template").data) == "REVOLT_LOG"
                && !std::get<std::string>(warning.at("family").data).empty()
                && std::get<std::string>(warning.at("sponsor").data) == "CHI", "wrong controller message");
        }

        void CheckHour(unsigned hour) const
        {
            const auto sites = Links(player.actor, "dillen.country.underground_network");
            Require(sites.size() == 2, "unexpected AI site count at hour " + std::to_string(hour));
            const auto& task = std::get<std::string>(Record().at("mission").data);
            for (auto site : sites)
            {
                const auto& active = State<Value::Object>(site, network, "record");
                const auto& mission = std::get<std::string>(active.at("mission").data);
                const auto day = std::get<std::int64_t>(active.at("last_checked_day").data);
                std::cout << "desktop session: resistance hour=" << hour << " site="
                          << State<std::int64_t>(site, "dillen.map.geography", "source_id")
                          << " mission=" << mission << " day=" << day << std::endl;
                Require(mission == task && day == initialDay + (hour == 24 ? 1 : 0), "AI site task or last daily pass mismatch");
            }
            Require(hour != 1 || task == "build_up", "AI did not replace both initial revolt orders");
        }

        void ChangeHuman(Entity country) const
        {
            const auto world = Named("dillen.world.state", "dillen.world.initial_state");
            const auto component = kernel::StableComponentTypeId("dillen.ai.session");
            const auto slot = scene.declared_.Session()->Catalog().ResolveComponentFieldSlot(component, 1, "player");
            Require(slot.has_value(), "no session player slot");
            kernel::WorldTransaction transaction;
            transaction.commands.push_back(kernel::WorldCommand::SetComponentField(world, component, *slot, Value(Reference(country))));
            Require(static_cast<bool>(engine.ApplyImmediate(transaction, scene.Tick())), "resistance AI test control");
        }

        void CheckResistanceOrders(Entity destination)
        {
            const auto world = Named("dillen.world.state", "dillen.world.initial_state");
            const auto foreign = Named("dillen.country", "dillen.country.jap");
            const auto sites = Links(player.actor, "dillen.country.underground_network");
            Require(sites.size() == 2 && std::find(sites.begin(), sites.end(), target) != sites.end()
                && std::find(sites.begin(), sites.end(), destination) != sites.end(), "network sponsor index after expansion");
            const auto post = [&](const char* command, const Args& arguments) {
                const auto result = engine.ApplyContextProgram(kernel::StableContextProgramId(command),
                    std::nullopt, arguments, scene.Tick(), commandPolicy);
                Require(static_cast<bool>(result), std::string(command) + " " + result.precondition.message + result.effects.message);
            };
            const auto mission = [&](Entity site) {
                return std::get<std::string>(State<Value::Object>(site, network, "record").at("mission").data);
            };
            const auto decide = [&] { post("dillen.ai.lua.agents::resistance", Arguments(player.actor, {world})); };
            Require(State<Ref>(world, "dillen.ai.session", "player") == Reference(player.actor), "expected human CHI");
            post("dillen.underground::set_revolt", Arguments(destination, {player.actor}));
            decide();
            Require(mission(target) == "build_up" && mission(destination) == "revolt", "AI reassigned human resistance");
            ChangeHuman(foreign);
            if (SmokeOption("DILLEN_SMOKE_NETWORK_HOURS"))
            {
                post("dillen.underground::set_revolt", Arguments(target, {player.actor}));
                return;
            }
            decide();
            const auto issued = mission(target);
            std::cout << "desktop session: area networks controlled by AI " << issued << "/" << mission(destination) << std::endl;
            Require(issued == mission(destination) && (issued == "spread" || issued == "build_up" || issued == "revolt"),
                "resistance AI did not apply one area order");
            decide();
            Require(mission(target) == issued && mission(destination) == issued, "unchanged resistance plan reversed");
            ChangeHuman(player.actor);
            post("dillen.underground::set_build_up", Arguments(target, {player.actor}));
            post("dillen.underground::set_build_up", Arguments(destination, {player.actor}));
        }

        void RaiseAtLimit()
        {
            const auto* command = "dillen.underground::spawn_partisan";
            const auto args = Arguments(target, {player.actor});
            const auto foreign = Named("dillen.country", "dillen.country.jap");
            SetStrength(0.499);
            Require(!Allows(command, args) && !engine.ApplyContextProgram(kernel::StableContextProgramId(command),
                std::nullopt, args, scene.Tick(), commandPolicy), "understrength network could raise a unit");
            SetStrength(0.5);
            Require(Allows(command, args) && !Allows(command, Arguments(target, {foreign})), "incorrect sponsor or rising threshold");
            const Control button{"province_view", "spawn_partisan"};
            scene.Until("local partisan button", [&] {
                return !scene.Busy() && scene.Visible(button) && scene.Flag("province.network_orders.can_raise")
                    && scene.Flag("province.network_orders.can_spawn", false);
            });
            const auto help = scene.Text("province.network.raise_help");
            const auto insufficient = scene.Text("province.network.spread_help");
            const auto status = scene.Text("province.network.status_tip");
            std::cout << "desktop session: rising help=" << help << "/" << insufficient << "/" << status << std::endl;
            Require(help.find(scene.gui_.Model().Localize("MOBILIZE_PARTISANS")) != std::string::npos
                && help.find(scene.gui_.Model().Localize("SPAWN_PARTISAN")) != std::string::npos
                && insufficient.find("0.5") != std::string::npos && insufficient.find("1.0") != std::string::npos
                && status.find("0.5") != std::string::npos && (help + insufficient + status).find('$') == std::string::npos,
                "underground strength tooltip or threshold was not localized");
            scene.Hover(button);
            scene.Until("local partisan tooltip", [&] { return scene.gui_.Frontend().TooltipText() == help; });
            scene.Click(button);
            scene.Until("local rising receipt", [&] {
                return !scene.Busy() && !Allows(command, args) && scene.Flag("province.network_orders.can_raise", false);
            });
            Require(std::get<double>(Record().at("strength").data) == 0.0
                && std::get<std::string>(Record().at("mission").data) == "build_up"
                && Links(RaisedArmy(), "dillen.country.force_node", true) == std::vector<Entity>{player.actor},
                "manual raising overwrote the standing mission or charged the wrong amount");
            CheckReports(1);
            std::cout << "desktop session: local rising 0.499 blocked, 0.5 -> 0, build_up kept" << std::endl;
        }

        void RaiseFromExile()
        {
            const auto* command = "dillen.underground::full_revolt";
            const auto initial = RaisedArmy();
            const auto component = kernel::StableComponentTypeId("dillen.country.lifecycle");
            const auto slot = scene.declared_.Session()->Catalog().ResolveComponentFieldSlot(component, 1, "government_in_exile");
            const auto args = Arguments(player.actor, {});
            Require(slot && !Allows(command, args), "full rising available without exile");
            const auto exile = [&](bool active) {
                kernel::WorldTransaction transaction;
                transaction.commands.push_back(kernel::WorldCommand::SetComponentField(player.actor, component, *slot, Value(active)));
                Require(static_cast<bool>(engine.ApplyImmediate(transaction, scene.Tick())), "exile fixture update failed");
            };
            exile(true);
            SetStrength(0.5);
            Require(Allows(command, args) && engine.ApplyContextProgram(kernel::StableContextProgramId(command),
                std::nullopt, args, scene.Tick(), commandPolicy)
                && RaisedArmy() == initial && std::get<double>(Record().at("strength").data) == 0.5,
                "national rising must skip a network exactly at the local threshold");
            const Control nationwide{"country_politics", "revolt"};
            const auto checkRising = [&](bool prepared) {
                const auto ready = scene.Text("gov.rising_ready");
                const auto total = scene.Text("gov.rising_total");
                const auto tip = scene.Text("gov.rising_tip");
                std::cout << "desktop session: rising readiness " << ready << "/" << total << " " << tip << std::endl;
                Require(scene.Flag("gov.revolt") && ready == (prepared ? "1" : "0") && !total.empty()
                    && scene.Text("gov.rising_key") == (prepared ? "UNDERGROUNDS_READY_TO_RISE" : "UNDERGROUNDS_NOT_PREPARED")
                    && tip.find(total) != std::string::npos && tip.find('$') == std::string::npos, "incorrect rising readiness");
                if (prepared)
                {
                    scene.Hover(nationwide);
                    scene.Until("full rising tooltip", [&] { return scene.gui_.Frontend().TooltipText() == tip; });
                }
            };
            scene.InPanel("politics", "topbarbutton_politics", "country_politics", [&] { checkRising(false); });
            SetStrength(0.501);
            scene.InPanel("politics", "topbarbutton_politics", "country_politics", [&] {
                checkRising(true);
                Require(scene.Flag("gov.revolt") && scene.Visible(nationwide), "missing government-in-exile rising");
                scene.Click(nationwide);
                scene.Until("nationwide rising receipt", [&] { return !scene.Busy() && RaisedArmy() != initial; });
            });
            exile(false);
            const auto current = RaisedArmy();
            CheckReports(2);
            const auto prior = Links(initial, "dillen.rebel.faction_force", true);
            const auto factions = Links(current, "dillen.rebel.faction_force", true);
            Require(prior.size() == 1 && factions.size() == 1, "national rising missing faction");
            const auto priorType = State<Ref>(prior.front(), "dillen.rebel.faction", "type");
            const auto currentType = State<Ref>(factions.front(), "dillen.rebel.faction", "type");
            const auto remaining = std::get<double>(Record().at("strength").data);
            std::cout << "desktop session: rising types=" << priorType.value << "/" << currentType.value
                      << " factions=" << prior.front().value << "/" << factions.front().value << " left=" << remaining << std::endl;
            Require((priorType == currentType) == (prior == factions), "national rising duplicated or conflated a faction");
            Require(Links(current, "dillen.country.force_node", true) == std::vector<Entity>{player.actor},
                "national rising unit not under sponsor");
            Require(std::abs(remaining - 0.001) < 0.000001, "national rising debit incorrect");
            std::cout << "desktop session: full revolt exile only, 0.5 skipped, 0.501 -> 0.001, faction reused="
                      << (prior == factions) << std::endl;
            scene.gui_.Model().Data().Set("military.selected", std::to_string(current.value));
            scene.gui_.Invalidate();
            scene.gui_.Action("map.select_unit");
            scene.Frame();
            const auto title = scene.Text("military.detail.formation_name");
            const auto& units = scene.MilitaryRows("military.brigades").items;
            Require(scene.Flag("military.unit.available") && units.size() == 1, "raised formation could not be selected");
            const auto part = scene.MilitaryField(units.front(), "formation_name");
            const auto& names = std::get<Value::Object>(State<Value::Object>(current, "dillen.force.node", "values").at("rising_name").data);
            const auto number = std::get<std::int64_t>(names.at("number").data);
            const auto shortName = scene.gui_.Model().Localize(scene.MilitaryField(units.front(), "unit_type") + "_short");
            std::cout << "desktop session: rising names=" << title << "/" << part << " ordinal=" << number << std::endl;
            Require(number == (prior == factions ? 2 : 1) && title.find(std::to_string(number)) != std::string::npos
                && title.find(scene.gui_.Model().Localize("CHI_ADJ")) != std::string::npos
                && title.find('$') == std::string::npos && title.find("_army") == std::string::npos
                && !shortName.empty() && part.find(shortName) != std::string::npos && part.find('$') == std::string::npos,
                "raised division or brigade did not use native localisation");
            scene.gui_.Action("military.deselect");
            scene.Frame();
        }

        void Prepare()
        {
            scene.stage_ = "open occupied Ningbo resistance network";
            source = 5623;
            target = Province(source);
            player.actor = Named("dillen.country", "dillen.country.chi");
            const auto foreign = Named("dillen.country", "dillen.country.jap");
            Require(Links(target, "dillen.country.owns_region", true) == std::vector<Entity>{player.actor}
                && Links(target, "dillen.country.controls_region", true) == std::vector<Entity>{foreign}
                && Record().empty(), "expected occupied Ningbo without an active network");
            auto levels = State<Value::Object>(target, buildings, "levels");
            levels["underground"] = Value(std::int64_t{1});
            Change(buildings, "levels", std::move(levels));
            const auto args = Arguments(target, {player.actor});
            const auto initialized = engine.ApplyContextProgram(kernel::StableContextProgramId("dillen.underground::initialize_build_up"),
                std::nullopt, args, scene.Tick(), commandPolicy);
            Require(static_cast<bool>(initialized), "Ningbo underground: " + initialized.precondition.message + initialized.effects.message);
            auto record = Record();
            initialDay = std::get<std::int64_t>(record.at("last_checked_day").data);
            Require(std::get<std::string>(record.at("mission").data) == "build_up"
                && !Allows("dillen.underground::set_revolt", Arguments(target, {foreign})), "network sponsor or initial mission wrong");
            record["strength"] = Value(0.999);
            Change(network, "record", record);
            Require(!Allows(spread, args), "understrength network could spread");
            record["strength"] = Value(1.0);
            Change(network, "record", std::move(record));
            Require(Allows(spread, args), "full network may not spread");
            if (SmokeOption("DILLEN_SMOKE_DISTRICT")) PrepareDistrict();
            std::uint32_t consumed = 0;
            scene.gui_.Pick(source, 0, 0, consumed);
            Require(consumed != 0, "could not pick occupied Ningbo");
            const Control missionButton{"province_view", "underground_mission"};
            const Control create{"province_view", "spawn_underground"};
            scene.Until("sponsored network controls", [&] {
                return !scene.Busy() && scene.Flag("province.network.available")
                    && scene.Text("province.network.mission") == "build_up" && scene.Visible(missionButton) && scene.Visible(create);
            });
            Require(scene.Flag("province.network_orders.can_build_up") && scene.Flag("province.network_orders.can_spawn"),
                "missing underground eligibility projection");
            const auto select = [&](const char* next, bool reverse) {
                if (!reverse) scene.Click(missionButton);
                else
                {
                    scene.Hover(missionButton);
                    int pixelX = 0, pixelY = 0;
                    Require(scene.gui_.Frontend().Locate(missionButton.window, missionButton.widget, missionButton.list, missionButton.index, pixelX, pixelY),
                        "network selector no longer visible");
                    scene.Pointer(pixelX, pixelY, DILLEN_GUI_SECONDARY_PRESS);
                    scene.Frame();
                    scene.Pointer(pixelX, pixelY, DILLEN_GUI_SECONDARY_RELEASE);
                    scene.Frame();
                }
                scene.Until(std::string(reverse ? "previous mission: " : "next mission: ") + next, [&] {
                    return !scene.Busy() && scene.Text("province.network.mission") == next;
                });
                Require(std::get<std::string>(Record().at("mission").data) == next, "network mission did not commit");
            };
            for (const auto* next : {"revolt", "spread", "build_up"}) select(next, false);
            for (const auto* next : {"spread", "revolt", "build_up"}) select(next, true);
            for (int attempt = 1; attempt <= 12; ++attempt)
            {
                const auto before = engine.Query().Revision();
                scene.Click(create);
                scene.Until("manual underground expansion", [&] { return !scene.Busy() && engine.Query().Revision() > before; });
                const auto& receipt = State<Value::Object>(target, network, "last_spread");
                const auto strength = std::get<double>(Record().at("strength").data);
                if (receipt.empty())
                {
                    Require(strength == 1.0 && Allows(spread, args), "unsuccessful network expansion consumed strength");
                    continue;
                }
                const Entity destination{std::get<Ref>(receipt.at("destination").data).value};
                const auto& child = State<Value::Object>(destination, network, "record");
                Require(std::get<bool>(receipt.at("committed").data) && strength == 0.0 && !Allows(spread, args)
                    && std::get<Ref>(child.at("sponsor").data).value == player.actor.value
                    && std::abs(std::get<double>(child.at("strength").data) - 0.2) < 0.000001,
                    "underground expansion charged or initialized incorrectly");
                scene.Until("updated spread eligibility", [&] { return !scene.Busy() && scene.Flag("province.network_orders.can_spawn", false); });
                std::cout << "desktop session: 5623 underground both mission cycles, attempt=" << attempt
                          << " destination=" << State<std::int64_t>(destination, "dillen.map.geography", "source_id") << std::endl;
                if (SmokeOption("DILLEN_SMOKE_NETWORK_AI")) CheckResistanceOrders(destination);
                if (SmokeOption("DILLEN_SMOKE_DISTRICT")) CheckDistrict();
                if (SmokeOption("DILLEN_SMOKE_RISING"))
                {
                    auto active = Record();
                    active["strength"] = Value(1.0);
                    Change(network, "record", std::move(active));
                    select("revolt", false);
                }
                if (SmokeOption("DILLEN_SMOKE_MANUAL_RISE")) RaiseAtLimit();
                scene.Click({"province_view", "close_button"});
                scene.Until("close underground", [&] { return !scene.Busy() && scene.Flag("province.open", false)
                    && scene.Flag("province.covert_open", false) && scene.Text("province.cooperation.source_id") == "0"; });
                if (SmokeOption("DILLEN_SMOKE_MANUAL_RISE"))
                {
                    const auto& reports = scene.MilitaryRows("map.resistance").items;
                    Require(!reports.empty(), "no report to locate");
                    const auto province = scene.MilitaryField(reports.back(), "province");
                    const auto& journal = scene.MilitaryRows("map.log_entries").items;
                    const auto line = std::find_if(journal.begin(), journal.end(), [&](const auto& row) {
                        return row.Find("target") && scene.MilitaryField(row, "target") == province;
                    });
                    Require(line != journal.end() && scene.Text("map.focus_source_id") != province, "missing or already focused report");
                    const auto revision = engine.Query().Revision();
                    scene.Click({"menubar", "messagelogbutton", "messagelog", static_cast<int>(line - journal.begin())});
                    scene.Until("journal report map position", [&] {
                        return !scene.Busy() && scene.Text("map.focus_source_id") == province;
                    });
                    Require(engine.Query().Revision() == revision, "journal navigation changed the world");
                    std::cout << "desktop session: report map target=" << province << " unchanged=yes" << std::endl;
                    RaiseFromExile();
                }
                return;
            }
            throw std::runtime_error("unexercised network expansion after 12 manual clicks");
        }

        void VerifyRising() const
        {
            const auto& receipt = State<Value::Object>(target, network, "last_rising");
            const auto& status = State<std::string>(target, network, "status");
            Require(status == "underground_raised" && receipt.count("army"), "underground assembly missing: " + status);
            const auto& record = Record();
            const auto& result = std::get<Value::Object>(receipt.at("result").data);
            const Entity site{std::get<Ref>(receipt.at("target").data).value};
            const Entity army{std::get<Ref>(receipt.at("army").data).value};
            Require(std::get<Ref>(receipt.at("sponsor").data).value == player.actor.value
                && std::get<std::int64_t>(receipt.at("day").data) == initialDay + 1
                && std::get<double>(receipt.at("cost").data) == 0.5
                && std::abs(std::get<double>(record.at("strength").data) - 0.5) < 0.000001
                && Links(player.actor, "dillen.country.underground_rising").empty(),
                "network charge, date or pending assembly incorrect");
            const auto factions = Links(army, "dillen.rebel.faction_force", true);
            const auto members = Links(army, "dillen.force.parent", true);
            Require(members.size() == 1 && factions.size() == 1
                && State<std::string>(army, "dillen.force.node", "kind") == "division"
                && State<std::string>(members.front(), "dillen.force.node", "kind") == "regiment",
                "incorrect underground division structure");
            const auto faction = factions.front();
            const auto brigade = members.front();
            const auto& sponsorship = State<Value::Object>(faction, "dillen.rebel.faction", "sponsorship");
            const auto& values = State<Value::Object>(brigade, "dillen.force.node", "values");
            const auto enemy = Links(site, "dillen.country.controls_region", true);
            Require(std::get<Ref>(sponsorship.at("country").data).value == player.actor.value
                && enemy.size() == 1 && Links(faction, "dillen.rebel.faction_enemy") == enemy
                && std::get<Ref>(values.at("equipment_source").data).value == enemy.front().value
                && Links(site, "dillen.country.owns_region", true) == std::vector<Entity>{player.actor},
                "underground sponsor, equipment source, owner or faction target incorrect");
            for (const auto unit : {army, brigade})
                Require(Links(unit, "dillen.country.force_node", true) == std::vector<Entity>{player.actor}
                    && Links(unit, "dillen.force.location") == std::vector<Entity>{site}
                    && Links(unit, "dillen.rebel.force_node", true).empty()
                    && Links(unit, "dillen.rebel.faction_force", true) == factions,
                    "underground units not owned by their sponsor at the chosen province");
            const auto military = "dillen.force.military";
            const auto strength = State<double>(brigade, military, "strength");
            const auto organisation = State<double>(brigade, military, "organisation");
            const auto& base = State<Value::Object>(brigade, military, "paid_attributes");
            const auto& effective = State<Value::Object>(brigade, military, "paid_effective_attributes");
            const auto& initial = std::get<Value::List>(receipt.at("initial").data);
            Require(initial.size() == 1, "underground assembly receipt has duplicate units");
            const auto& spawned = std::get<Value::Object>(initial.front().data);
            const auto full = std::get<double>(spawned.at("strength").data);
            const auto ceiling = std::get<double>(spawned.at("organisation").data);
            Require(std::get<Ref>(spawned.at("brigade").data).value == brigade.value
                && State<bool>(brigade, military, "initialized") && State<bool>(brigade, military, "paid_effective_ready")
                && full == std::get<double>(base.at("max_strength").data)
                && State<double>(brigade, military, "highest_strength") == full
                && ceiling == std::max(0.0, std::get<double>(effective.at("max_organisation").data))
                && strength > 0.0 && strength <= full && organisation >= 0.0 && organisation <= ceiling,
                "underground formation did not start at effective strength and organisation");
            const auto battles = Links(army, "dillen.battle.member", true);
            if (site == Province(5640))
                Require(std::get<std::string>(result.at("kind").data) == "organized_partisans"
                    && battles.size() == 1 && Links(battles.front(), "dillen.battle.field") == std::vector<Entity>{site}
                    && organisation < ceiling, "sponsored unit did not engage the occupying garrison");
            std::cout << "desktop session: rising day=" << initialDay + 1
                      << " draw=" << std::get<std::int64_t>(receipt.at("drawn").data)
                      << " target=" << State<std::int64_t>(site, "dillen.map.geography", "source_id")
                      << " type=" << std::get<std::string>(result.at("kind").data)
                      << " battles=" << battles.size() << " full=" << full << "/" << ceiling
                      << " sponsor=CHI strength=" << strength << " organisation=" << organisation
                      << " charge=0.5" << std::endl;
        }

        void Verify() const
        {
            const auto rising = SmokeOption("DILLEN_SMOKE_RISING");
            const bool autonomous = SmokeOption("DILLEN_SMOKE_NETWORK_HOURS");
            if (autonomous)
            {
                const auto world = Named("dillen.world.state", "dillen.world.initial_state");
                Require(State<Ref>(world, "dillen.ai.session", "player") == Reference(player.actor), "resistance player not restored");
                std::cout << "desktop session: 24h autonomous resistance orders, 2 sites, player restored" << std::endl;
            }
            const auto& record = Record();
            const auto& mission = std::get<std::string>(record.at("mission").data);
            Require((autonomous ? (mission == "revolt" || mission == "build_up" || mission == "spread") : mission == (rising ? "revolt" : "build_up"))
                && std::get<std::int64_t>(record.at("last_checked_day").data) == initialDay + 1,
                "network did not survive the daily pass");
            if (SmokeOption("DILLEN_SMOKE_MANUAL_RISE"))
            {
                const auto& daily = State<Value::Object>(target, network, "daily");
                const auto support = std::get<double>(daily.at("local_partisan_support").data);
                const auto factor = static_cast<std::int64_t>(support * 10);
                const auto gain = (1000 + factor) * 10 / 1000;
                const auto strength = std::get<double>(record.at("strength").data);
                Require(std::get<std::int64_t>(daily.at("growth_factor_fixed").data) == factor
                    && std::get<std::int64_t>(daily.at("growth_fixed").data) == gain
                    && std::abs(strength - (1 + gain) / 1000.0) < 0.000001,
                    "daily network growth lost the fractional balance");
                std::cout << "desktop session: rising carry 0.001 + milli=" << gain << " -> " << strength << std::endl;
            }
            if (rising) VerifyRising();
            else std::cout << "desktop session: underground " << mission << " next day=" << initialDay + 1 << std::endl;
            if (SmokeOption("DILLEN_SMOKE_OBJECTIVES")) VerifyObjectives();
        }
    };

    struct NavalEncounter : BattleFixture
    {
        using BattleFixture::BattleFixture;
        using Entities = std::vector<Entity>;
        static constexpr auto site = "dillen.force.location";
        static constexpr auto member = "dillen.battle.member";
        static constexpr auto engage = "dillen.force.sea_air_combat::naval";
        bool verified = false;
        bool leaving = false;
        bool comparedStances = false;
        bool patrolLocated = false;
        Entities embarked;
        std::uint64_t earliestExit = 0;
        std::int64_t firstHour = -1;
        Entity observed{};

        Entity Fleet(Entity side, Entity province) const
        {
            for (const auto formation : Links(province, site, true))
                if (State<std::string>(formation, "dillen.force.node", "kind") == "navy"
                    && Links(formation, "dillen.country.force_node", true) == Entities{side})
                    return formation;
            throw std::runtime_error("B04 missing historical fleet at " + std::to_string(province.value));
        }

        void Prepare()
        {
            scene.stage_ = "B04 naval encounter";
            scene.PrepareBattleOutliner(true);
            const auto world = Named("dillen.world.state", "dillen.world.initial_state");
            player.actor = Named("dillen.country", "dillen.country.jap");
            opponent.actor = Named("dillen.country", "dillen.country.sov");
            player.home = Province(5425);
            const auto sea = Links(player.home, "dillen.map.port_sea");
            Require(sea.size() == 1, "B04 ambiguous departure port");
            target = sea.front();
            source = static_cast<std::uint32_t>(State<std::int64_t>(target, "dillen.map.geography", "source_id"));
            const bool atSea = SmokeOption("DILLEN_SMOKE_DECK_BATTLE");
            player.unit = Fleet(player.actor, atSea ? Province(11179) : player.home);
            opponent.unit = Fleet(opponent.actor, Province(782));
            const auto args = Arguments(player.unit, {player.actor, opponent.unit, world});
            kernel::WorldTransaction encounter;
            if (!Allows(engage, args, "hostility"))
            {
                const auto wars = Links(player.actor, "dillen.war.attacker", true);
                Require(!wars.empty(), "B04 no opening war for fixture");
                encounter.commands.push_back(kernel::WorldCommand::AddRelation(
                    kernel::StableRelationTypeId("dillen.war.defender"), wars.front(), opponent.actor));
            }
            auto vessels = Links(opponent.unit, "dillen.force.parent", true);
            vessels.push_back(opponent.unit);
            const auto position = kernel::StableRelationTypeId(site);
            if (atSea)
            {
                const auto base = kernel::StableRelationTypeId("dillen.force.base");
                Entities taskForce{player.unit};
                for (std::size_t next = 0; next < taskForce.size(); ++next)
                {
                    const auto memberId = taskForce[next];
                    for (const auto part : Links(memberId, "dillen.force.parent", true))
                    {
                        taskForce.push_back(part);
                        if (State<std::string>(part, "dillen.force.node", "kind") == "air"
                            && !Links(part, "dillen.force.carried_by").empty()) embarked.push_back(part);
                    }
                    for (const auto relation : {position, base})
                    {
                        for (const auto link : engine.Query().Relations().Outgoing(relation, memberId))
                            encounter.commands.push_back(kernel::WorldCommand::RemoveRelation(link));
                        encounter.commands.push_back(kernel::WorldCommand::AddRelation(relation, memberId, player.home));
                    }
                }
                Require(embarked.size() == 2, "B04 expected the two historical carrier air groups from 11179");
            }
            constexpr auto intelligence = "dillen.force.intelligence";
            const auto reports = kernel::StableComponentTypeId(intelligence);
            const auto observations = scene.declared_.Session()->Catalog().ResolveComponentFieldSlot(reports, 1, "observations");
            Require(observations.has_value(), "B04 missing intelligence reports");
            auto sightings = State<Value::Object>(opponent.unit, intelligence, "observations");
            const auto observer = State<std::string>(player.actor, "dillen.country.identity", "source_tag");
            const auto today = State<std::int64_t>(world, "dillen.world.clock", "origin_units") / 24;
            const bool partial = SmokeOption("DILLEN_SMOKE_SEA_SEARCH");
            sightings.insert_or_assign(observer, Value(Value::Object{{"observer", Value(Reference(player.actor))},
                {"level", Value(std::int64_t{partial ? 8 : 9})}, {"expires_day", Value(today + 2)}}));
            encounter.commands.push_back(kernel::WorldCommand::SetComponentField(opponent.unit, reports, *observations,
                Value(std::move(sightings))));
            for (const auto unit : vessels)
            {
                for (auto link : engine.Query().Relations().Outgoing(position, unit))
                    encounter.commands.push_back(kernel::WorldCommand::RemoveRelation(link));
                encounter.commands.push_back(kernel::WorldCommand::AddRelation(position, unit, target));
            }
            Require(static_cast<bool>(engine.ApplyImmediate(encounter, scene.Tick())) && Allows(engage, args, "hostility")
                    && !Allows(engage, args), "B04 fixtures are not opposing fleets or engaged while still in port");
            Require(Allows("dillen.intelligence.sea::full_observation", Arguments(target, {player.actor})) != partial,
                    "B04 opposing fleet observation does not match the scenario");
            scene.gui_.Invalidate();
            scene.Frame();
            scene.openingTick_ = scene.Tick();
            scene.SelectOrderMarkers({player.unit.value});
            Require(scene.FleetRightClick(source, true), "B04 patrol menu unavailable");
            scene.ChooseOrder("naval_unit_order", "naval_patrol");
            const auto patrolStance = SmokeOption("DILLEN_SMOKE_DEFENSIVE_PATROL") ? 1 : 0;
            if (patrolStance) scene.Click({"naval_unit_order", "increase_stance_button"});
            scene.CheckNavalDraft(player.unit.value, source, "naval_patrol", patrolStance, 0);
            scene.Click({"naval_unit_order", "accept"});
            Require(State<std::string>(player.unit, mission, "mode") == "naval_patrol"
                && State<std::int64_t>(player.unit, mission, "stance") == patrolStance, "B04 patrol submission failed");
            scene.Click({"single_unitpanel", "remove_unit_from_selection_button"});
            scene.openingTick_.reset();
            std::cout << "desktop session: B04 fleet=" << player.unit.value << " opponent=" << opponent.unit.value
                      << " patrol sea=" << source << std::endl;
        }

        void LocatePatrol()
        {
            const auto* track = scene.Data().FindStableListItem("map.patrol_tracks", player.unit.value);
            if (!track) return;
            const auto enemy = Reference(opponent.unit);
            const auto key = std::to_string(static_cast<unsigned>(enemy.kind)) + ":"
                + std::to_string(enemy.type) + ":" + std::to_string(enemy.value);
            const auto province = std::to_string(source);
            const auto message = MilitaryField(*track, "patrol_message");
            Require(source && MilitaryField(*track, "province") == province
                && MilitaryField(*track, "recipient") == scene.Text("session.player_tag")
                && MilitaryField(*track, "target_key") == key, "B04 wrong patrol contact");
            for (const auto field : {"our_fleet", "other_fleet", "patrol_place"})
            {
                const auto token = MilitaryField(*track, field);
                Require(!token.empty() && message.find(token) != std::string::npos
                    && message.find('$') == std::string::npos, "B04 incomplete patrol message: " + message);
            }
            const auto& journal = scene.MilitaryRows("map.log_entries").items;
            int index = -1;
            for (std::size_t row = 0; row < journal.size(); ++row)
            {
                const auto& line = journal[row];
                if (!line.Find("target") || MilitaryField(line, "target") != province
                    || MilitaryField(line, "text").find(message) == std::string::npos) continue;
                Require(index < 0, "B04 duplicate patrol log entry");
                index = static_cast<int>(row);
            }
            Require(index >= 0 && scene.Text("map.focus_source_id") != province, "B04 missing or already focused patrol log");
            const auto revision = engine.Query().Revision();
            scene.Click({"menubar", "messagelogbutton", "messagelog", index});
            scene.Until("B04 patrol log map position", [&] {
                return !scene.Busy() && scene.Text("map.focus_source_id") == province;
            });
            Require(engine.Query().Revision() == revision, "B04 patrol navigation changed the world");
            patrolLocated = true;
            std::cout << "desktop session: B04 patrol log tick=" << scene.Tick() << " row=" << index
                      << " target=" << province << " unchanged=yes" << std::endl;
        }

        void Inspect()
        {
            scene.stage_ = "B04 contact tick=" + std::to_string(scene.Tick());
            if (SmokeOption("DILLEN_SMOKE_PATROL_LOG") && !patrolLocated) LocatePatrol();
            const auto battles = Links(player.unit, member, true);
            if (leaving)
            {
                if (battles == Entities{observed}) return;
                Require(scene.Tick() >= earliestExit && battles.empty()
                    && State<std::string>(player.unit, movement, "status") == "moving"
                    && !State<Value::List>(player.unit, movement, "route").empty(), "B04 early or stationary breakaway");
                std::cout << "desktop session: B04 fleet disengaged tick=" << scene.Tick()
                          << " earliest=" << earliestExit << std::endl;
                verified = true;
                return;
            }
            if (battles.empty())
            {
                const auto positions = Links(player.unit, site);
                if (SmokeOption("DILLEN_SMOKE_DEFENSIVE_PATROL") && !comparedStances
                    && positions == Entities{target} && Links(opponent.unit, site) == positions)
                {
                    const auto& work = State<Value::Object>(player.unit, "dillen.force.sea_air_combat", "work");
                    if (const auto sighted = work.find("sighted_key"); sighted != work.end()
                        && std::get<std::string>(sighted->second.data) == State<std::string>(opponent.unit, "dillen.force.node", "key"))
                    {
                        const auto args = Arguments(player.unit,
                            {player.actor, opponent.unit, Named("dillen.world.state", "dillen.world.initial_state")});
                        const auto component = kernel::StableComponentTypeId(mission);
                        const auto stance = scene.declared_.Session()->Catalog().ResolveComponentFieldSlot(component, 1, "stance");
                        Require(stance && State<std::int64_t>(player.unit, mission, "stance") == 1
                            && !Allows(engage, args), "B04 defensive patrol did not decline the stronger contact");
                        kernel::WorldTransaction aggressive;
                        aggressive.commands.push_back(kernel::WorldCommand::SetComponentField(player.unit, component,
                            *stance, Value(std::int64_t{0})));
                        Require(static_cast<bool>(engine.ApplyImmediate(aggressive, scene.Tick())) && Allows(engage, args),
                            "B04 changing stance alone did not open the same sighted contact");
                        const auto joined = engine.ApplyContextProgram(kernel::StableContextProgramId(engage),
                            std::nullopt, args, scene.Tick(), commandPolicy);
                        Require(static_cast<bool>(joined) && !Links(player.unit, member, true).empty(),
                            "B04 sighted contact was not accepted: " + joined.precondition.message + joined.effects.message);
                        comparedStances = true;
                        scene.gui_.Invalidate();
                        std::cout << "desktop session: B04 defensive declined, aggressive eligible at tick=" << scene.Tick() << std::endl;
                    }
                }
                std::cout << "desktop session: B04 searching tick=" << scene.Tick() << " position="
                          << (positions.empty() ? 0 : State<std::int64_t>(positions.front(), "dillen.map.geography", "source_id"))
                          << " opponent=" << (Links(opponent.unit, site) == Entities{target})
                          << " phase=" << State<std::string>(player.unit, mission, "phase") << std::endl;
                return;
            }
            const auto battle = battles.front();
            Require(!SmokeOption("DILLEN_SMOKE_DEFENSIVE_PATROL") || comparedStances,
                "B04 defensive patrol started combat without comparing strength");
            Require(battles.size() == 1 && Links(opponent.unit, member, true) == battles
                && Links(battle, "dillen.battle.field") == Entities{target}
                && State<std::string>(battle, "dillen.battle.state", "status") == "sea_air_active"
                && State<std::string>(battle, "dillen.battle.sea_air", "domain") == "naval", "B04 wrong sea contact");
            const auto hours = State<std::int64_t>(battle, "dillen.battle.state", "hours");
            if (observed != battle)
            {
                firstHour = hours;
                observed = battle;
                const auto& rows = scene.MilitaryRows("outliner_list").items;
                int index = -1;
                for (std::size_t row = 0; row < rows.size(); ++row)
                    if (rows[row].id == battle.value && MilitaryField(rows[row], "row_type") == "battle")
                        index = static_cast<int>(row);
                Require(index >= 0 && scene.Data().FindStableListItem("military.battles", battle.value),
                        "B04 live battle not in outliner or markers");
                scene.Click({"outliner", "outliner_standard", "outliner_list", index});
            }
            const auto& ships = scene.MilitaryRows("military.battle.parts").items;
            Require(scene.Text("military.battle.view.domain") == "naval" && scene.Text("military.battle.view.id") == std::to_string(battle.value)
                && scene.Text("military.battle.view.source_id") == std::to_string(source)
                && scene.Text("military.battle.view.hours") == std::to_string(hours)
                && scene.Visible({"combat", "closebutton"}) && !ships.empty(), "B04 missing naval panel, ships, location or time");
            std::cout << "desktop session: B04 live naval battle " << battle.value << " hours=" << hours
                      << " ships=" << ships.size() << " score=" << scene.Text("military.battle.view.score") << std::endl;
            if (SmokeOption("DILLEN_SMOKE_DISENGAGE"))
            {
                const auto retreatArgs = Arguments(battle, {player.actor});
                const bool allowed = Allows(retreat, retreatArgs);
                Require(allowed == (hours > 3) && scene.Flag("military.battle.view.can_retreat", allowed),
                    "B04 naval retreat availability");
                if (!allowed) return;
                const auto& work = State<Value::Object>(player.unit, "dillen.force.sea_air_combat", "work");
                const auto& modifiers = std::get<Value::Object>(work.at("command").data);
                const auto delay = std::get<std::int64_t>(modifiers.at("leave").data);
                const auto before = engine.Query().Revision();
                earliestExit = scene.Tick() + static_cast<std::uint64_t>(std::max<std::int64_t>(1, delay - 1));
                scene.Click({"combat", "retreat_button"});
                Require(engine.Query().Revision() > before && Links(player.unit, member, true) == battles
                    && !Allows(retreat, retreatArgs), "B04 naval disengage dropped the fleet or accepted a duplicate");
                std::cout << "desktop session: B04 withdrawal tick=" << scene.Tick() << " counter=" << delay << std::endl;
                leaving = true;
                return;
            }
            verified = hours > firstHour;
            if (verified && !embarked.empty())
            {
                for (const auto flight : embarked)
                    Require(Links(flight, site) == Entities{target}
                        && State<std::string>(flight, mission, "mode") == "carrier_protection"
                        && State<bool>(flight, mission, "enabled"), "B04 fleet left a carrier flight behind or disabled");
                std::cout << "desktop session: B04 protection over sea with " << embarked.size()
                          << " embarked flights, phase=" << State<std::string>(embarked.front(), mission, "phase") << std::endl;
            }
            if (verified) scene.Click({"combat", "closebutton"});
        }
    };

    std::optional<NavalEncounter> seaEncounter_;

    struct ConvoyIntercept : BattleFixture
    {
        using BattleFixture::BattleFixture;
        static constexpr auto convoys = "dillen.country.convoys";
        static constexpr auto position = "dillen.force.location";
        std::int64_t assigned = 0;
        std::int64_t routeId = 0;

        void Prepare()
        {
            scene.stage_ = "JAP submarine interdiction of a SOV convoy";
            player.actor = Named("dillen.country", "dillen.country.jap");
            opponent.actor = Named("dillen.country", "dillen.country.sov");
            player.home = Province(5425);
            for (const auto fleet : Links(Province(13824), position, true))
            {
                if (State<std::string>(fleet, "dillen.force.node", "kind") != "navy"
                    || Links(fleet, "dillen.country.force_node", true) != std::vector<Entity>{player.actor}) continue;
                auto parts = Links(fleet, "dillen.force.parent", true);
                if (parts.size() != 4 || !std::all_of(parts.begin(), parts.end(),
                    [&](Entity ship) { return ModelKey(ship) == "submarine"; })) continue;
                player.unit = fleet;
                break;
            }
            Require(player.unit.value != 0, "missing 1941 submarine flotilla");
            const auto orders = Arguments(opponent.actor, {Province(4390), Province(8254)});
            for (const auto* name : {"dillen.country.convoys::create", "dillen.country.convoys::allocate"})
            {
                Require(Allows(name, orders), std::string(name) + " not eligible");
                const auto applied = engine.ApplyContextProgram(kernel::StableContextProgramId(name),
                    std::nullopt, orders, scene.Tick(), commandPolicy);
                Require(static_cast<bool>(applied), std::string(name) + ": " + applied.precondition.message + applied.effects.message);
            }
            const auto& routes = State<Value::List>(opponent.actor, convoys, "routes");
            Require(!routes.empty(), "missing created convoy");
            const auto& route = std::get<Value::Object>(routes.back().data);
            const auto& path = std::get<Value::List>(route.at("sea_path").data);
            assigned = std::get<std::int64_t>(route.at("ships").data);
            routeId = std::get<std::int64_t>(route.at("id").data);
            Require(path.size() >= 2 && assigned > 0, "route is empty or has no transports");
            const Entity sea{std::get<Ref>(path.front().data).value};
            target = Entity{std::get<Ref>(path.at(1).data).value};
            source = static_cast<std::uint32_t>(State<std::int64_t>(target, "dillen.map.geography", "source_id"));
            kernel::WorldTransaction setup;
            const auto enemy = "dillen.force.movement::sea_air_enemy";
            const auto actors = Arguments(opponent.actor, {player.actor});
            if (!Allows(enemy, actors))
            {
                const auto wars = Links(player.actor, "dillen.war.attacker", true);
                Require(!wars.empty(), "missing 1941 war");
                setup.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId("dillen.war.defender"),
                    wars.front(), opponent.actor));
            }
            auto units = Links(player.unit, "dillen.force.parent", true);
            units.push_back(player.unit);
            for (const auto unit : units)
                for (const auto* name : {position, "dillen.force.base"})
                {
                    const auto relation = kernel::StableRelationTypeId(name);
                    for (const auto link : engine.Query().Relations().Outgoing(relation, unit))
                        setup.commands.push_back(kernel::WorldCommand::RemoveRelation(link));
                    setup.commands.push_back(kernel::WorldCommand::AddRelation(relation, unit,
                        std::string_view(name) == position ? sea : player.home));
                }
            Require(static_cast<bool>(engine.ApplyImmediate(setup, scene.Tick())) && Allows(enemy, actors),
                "convoy and raider not opposed");
            scene.gui_.Invalidate();
            scene.Frame();
            scene.SelectOrderMarkers({player.unit.value});
            Require(scene.FleetRightClick(source, true), "raid mission menu missing");
            scene.ChooseOrder("naval_unit_order", "convoy_raid");
            scene.CheckNavalDraft(player.unit.value, source, "convoy_raid", 0, 0);
            scene.Click({"naval_unit_order", "accept"});
            Require(State<std::string>(player.unit, mission, "mode") == "convoy_raid"
                && State<bool>(player.unit, mission, "enabled"), "raid order not committed");
            scene.Click({"single_unitpanel", "remove_unit_from_selection_button"});
            std::cout << "desktop session: B04 interdiction sea=" << source << " ships=" << assigned << std::endl;
        }

        void Verify() const
        {
            const auto& routes = State<Value::List>(opponent.actor, convoys, "routes");
            const auto& station = State<Value::Object>(player.unit, mission, "station");
            Require(station.count("raid_after"), "raid did not schedule its next search");
            for (const auto& record : routes)
            {
                const auto& route = std::get<Value::Object>(record.data);
                if (std::get<std::int64_t>(route.at("id").data) != routeId) continue;
                const auto after = std::get<std::int64_t>(route.at("ships").data);
                Require(after >= 0 && after <= assigned, "impossible transport count after raid");
                std::cout << "desktop session: B04 naval search ships " << assigned << " -> " << after
                          << " next=" << std::get<std::int64_t>(station.at("raid_after").data) << std::endl;
                return;
            }
            throw std::runtime_error("raid discarded a convoy route");
        }
    };

    std::uint64_t ActiveBattle(BattleWatch& watch) const
    {
        const auto& relations = declared_.Session()->Runtime().Query().Relations();
        std::uint64_t active = 0;
        for (const auto link : relations.Incoming(kernel::StableRelationTypeId("dillen.battle.attacker"), {watch.unit}))
        {
            const auto* edge = relations.Find(link);
            Require(edge != nullptr, "missing battle attacker edge");
            const auto battle = edge->source;
            const auto& status = MilitaryState<std::string>(battle.value, "dillen.battle.state", "status");
            if (status != (watch.bombing ? "sea_air_active" : "active")) continue;
            if (watch.bombing && MilitaryState<std::string>(battle.value, "dillen.battle.sea_air", "phase") != "bombing")
                continue;
            const auto& locations = relations.Outgoing(kernel::StableRelationTypeId("dillen.battle.field"), battle);
            Require(locations.size() == 1, "active battle has no unique province");
            const auto* location = relations.Find(*locations.begin());
            Require(location && MilitaryState<std::int64_t>(location->target.value, "dillen.map.geography", "source_id") == watch.target,
                    "engagement occurred outside the ordered province");
            Require(!active, "attacker entered duplicate active battles");
            watch.province = location->target.value;
            active = battle.value;
        }
        return active;
    }

    void CheckLandView(const BattleWatch& watch) const
    {
        const auto& tactics = MilitaryState<kernel::MechanismValue::Object>(watch.active, "dillen.battle.state", "tactics");
        for (const std::string side : {"attacker", "defender"})
        {
            const presentation::gui::GuiListItem* commander = nullptr;
            std::int64_t bestRank = 0, firstIndex = 0;
            for (const auto& unit : MilitaryRows("military.battle_units").items)
            {
                if (MilitaryField(unit, "battle_id") != std::to_string(watch.active) || MilitaryField(unit, "side") != side)
                    continue;
                const auto rank = std::stoll(MilitaryField(unit, "rank"));
                const auto joined = std::stoll(MilitaryField(unit, "participant_index"));
                if (!commander || rank > bestRank || (rank == bestRank && joined < firstIndex))
                {
                    commander = &unit;
                    bestRank = rank;
                    firstIndex = joined;
                }
            }
            Require(commander && Text("military.battle.view." + side + "_skill") == MilitaryField(*commander, "skill")
                && Text("military.battle.view." + side + "_tag") == MilitaryField(*commander, "tag")
                && Text("military.battle.view." + side + "_leader") == MilitaryField(*commander, "leader"),
                "B02 commander, flag or skill does not match the first highest-ranked " + side);
            const auto key = side + "_tactic";
            const auto tactic = tactics.find(key);
            const auto counter = tactics.find(side + "_countered");
            Require(Text("military.battle.view." + key) == (tactic == tactics.end() ? "" : std::get<std::string>(tactic->second.data))
                && Flag("military.battle.view." + side + "_countered", counter != tactics.end() && std::get<bool>(counter->second.data)),
                "B02 stale tactic or counter for " + side);
        }
        const auto indicator = Flag("military.battle.view.defender_countered") ? "2"
            : Flag("military.battle.view.attacker_countered") ? "3" : "1";
        int centreX = 0, centreY = 0, initiativeX = 0, initiativeY = 0;
        Require(Text("military.battle.indicator") == indicator
            && gui_.Frontend().Locate("combat", "combat_attack_indicator", {}, -1, centreX, centreY),
            "B02 missing or wrong counter indicator");
        const bool initiative = gui_.Frontend().Locate("combat", "initiative_indicator", {}, -1, initiativeX, initiativeY);
        const auto attack = Data().ResolveNumber("military.battle.view.attacker_skill");
        const auto defence = Data().ResolveNumber("military.battle.view.defender_skill");
        Require(initiative == (attack != defence) && (!initiative || (initiativeX < centreX) == (attack > defence)),
                "B02 initiative indicator does not match commander skills");
        bool own = false, enemy = false;
        for (const auto& member : MilitaryRows("military.battle.members").items)
        {
            const auto slot = MilitaryField(member, "slot");
            if (member.id == watch.unit) own = slot == "attacker_committed" || slot == "attacker_reserves";
            if (slot == "defender_committed" || slot == "defender_reserves") enemy = true;
            const auto width = std::stod(MilitaryField(member, "width"));
            const auto expected = std::min(5, 1 + static_cast<int>(std::floor(width / 2)));
            Require(MilitaryField(member, "width_frame") == std::to_string(expected)
                && !MilitaryField(member, "width_tip").empty(), "B02 wrong division width frame or tooltip");
        }
        Require(own && enemy && MilitaryRows("military.battle.air_rows").empty(), "B02 missing side or leaked air rows");
        for (const auto& modifier : MilitaryRows("military.battle.modifiers").items)
            Require(!MilitaryField(modifier, "key").empty() && !MilitaryField(modifier, "modifier_tip").empty(),
                    "B02 empty modifier or tooltip");
    }

    void CheckBombingView(const BattleWatch& watch) const
    {
        using Object = kernel::MechanismValue::Object;
        const auto* service = "dillen.battle.sea_air";
        const auto& frame = MilitaryState<Object>(watch.active, service, "frame");
        const auto owner = MilitaryState<kernel::MechanismReference>(watch.active, service, "defender_owner");
        Require(MilitaryState<std::string>(watch.active, service, "domain") == "ground_bombing"
            && std::get<std::string>(frame.at("order").data) == "strategic_bombing"
            && MilitaryState<std::string>(owner.value, "dillen.country.identity", "source_tag") == "WJW",
            "B06 wrong mission, domain or victim at Wuhan");
        const auto province = watch.province;
        const auto& amounts = MilitaryState<Object>(province, "dillen.map.base_values", "amounts");
        const auto& inputs = MilitaryState<Object>(province, "dillen.supply.province", "inputs");
        const auto production = inputs.find("air_production_raw");
        const Object empty;
        const auto& output = production == inputs.end() ? empty : std::get<Object>(production->second.data);
        const auto& levels = MilitaryState<Object>(province, "dillen.map.buildings", "levels");
        const auto& damage = MilitaryState<Object>(province, "dillen.map.damage", "effective_raw");
        const auto built = std::get<std::int64_t>(levels.at("industry").data);
        const auto effective = damage.find("industry");
        const auto working = effective == damage.end() ? built * 1000 : std::get<std::int64_t>(effective->second.data);
        std::map<std::string, int> goods{{"metal", 5}, {"energy", 6}, {"rare_materials", 7}};
        unsigned wings = 0, industry = 0;
        for (const auto& row : MilitaryRows("military.battle.air_rows").items)
        {
            const auto kind = MilitaryField(row, "row_kind");
            const auto side = MilitaryField(row, "side");
            const auto key = MilitaryField(row, "identity");
            if (kind == "part")
            {
                if (side == "attacker" && key == "tactical_bomber") ++wings;
                continue;
            }
            Require(side == "defender" && !MilitaryField(row, "air_tip").empty(), "B06 missing target tooltip or wrong side");
            if (kind == "building" && key == "industry")
            {
                ++industry;
                Require(MilitaryField(row, "built") == std::to_string(built)
                    && MilitaryField(row, "current_raw") == std::to_string(working), "B06 stale industry damage");
                continue;
            }
            const auto good = goods.find(key);
            Require(kind == "produce" && good != goods.end(), "B06 duplicate or unexpected target: " + key);
            const auto maximum = static_cast<std::int64_t>(std::floor(std::get<double>(amounts.at(key).data) * 1000));
            const auto current = output.find(key);
            const auto amount = current == output.end() ? maximum : std::get<std::int64_t>(current->second.data);
            Require(MilitaryField(row, "goods_frame") == std::to_string(good->second)
                && MilitaryField(row, "maximum_raw") == std::to_string(maximum)
                && MilitaryField(row, "current_raw") == std::to_string(amount), "B06 wrong output frame or amount: " + key);
            goods.erase(good);
        }
        Require(goods.empty() && industry == 1 && wings == 4 && MilitaryRows("military.battle.members").empty()
            && !Visible({"combat", "combat_attack_indicator"}), "B06 missing raid rows or stale land layout");
    }

    void CheckRaidRepair(const BattleWatch& raid)
    {
        using Object = kernel::MechanismValue::Object;
        const auto& relations = declared_.Session()->Runtime().Query().Relations();
        const auto queued = relations.Incoming(kernel::StableRelationTypeId("dillen.world.province_repair"), {raid.province}).size();
        const auto& inputs = MilitaryState<Object>(raid.province, "dillen.supply.province", "inputs");
        const auto& levels = MilitaryState<Object>(raid.province, "dillen.map.buildings", "levels");
        const auto& damage = MilitaryState<Object>(raid.province, "dillen.map.damage", "effective_raw");
        const auto& maximum = MilitaryState<Object>(raid.province, "dillen.map.base_values", "amounts");
        const auto built = std::get<std::int64_t>(levels.at("industry").data) * 1000;
        const auto working = std::get<std::int64_t>(damage.at("industry").data);
        std::int64_t lost = 0;
        if (inputs.count("air_production_raw"))
        {
            for (const auto& good : std::get<Object>(inputs.at("air_production_raw").data))
            {
                const auto base = std::llround(std::get<double>(maximum.at(good.first).data) * 1000);
                const auto amount = std::get<std::int64_t>(good.second.data);
                Require(amount >= 0 && amount < base, "B06 stale or out-of-range production override");
                lost += base - amount;
            }
        }
        std::cout << "desktop session: B06 audit tick=" << Tick() << " industry=" << working << "/" << built
                  << " lost=" << lost << " queued=" << queued << " marked=" << inputs.count("air_repair_day") << std::endl;
        if (Tick() == 23)
        {
            Require(queued == 1 && (working < built || lost > 0) && !inputs.count("air_repair_day"),
                "B06 actual raid did not queue a single repair");
            industryBeforeRepair_ = working;
            outputBeforeRepair_ = lost;
        }
        else
        {
            Require(inputs.count("air_repair_day") && working <= built
                && (industryBeforeRepair_ == built || working > industryBeforeRepair_)
                && (!outputBeforeRepair_ || lost < outputBeforeRepair_),
                "B06 missing or incorrect daily repair");
            Require(queued == (working < built || lost > 0 ? 1u : 0u), "B06 repair queue lifetime");
        }
    }

    void CheckBattleFrame()
    {
        const auto tick = Tick();
        for (auto& watch : battleWatches_)
        {
            const auto active = ActiveBattle(watch);
            if (watch.bombing && (tick == 23 || tick == 24) && SmokeOption("DILLEN_SMOKE_REPAIR"))
                CheckRaidRepair(watch);
            if (!watch.bombing && supportDivision_) CheckSupportOrder(watch, active);
            if (!watch.bombing && SmokeOption("DILLEN_SMOKE_WAIT")) CheckLandCooldown(watch.unit, tick);
            const std::string label = watch.bombing ? "B06" : "B02";
            stage_ = label + " battle=" + std::to_string(active) + " tick=" + std::to_string(tick);
            if (watch.active && watch.active != active)
            {
                Require(!Data().FindStableListItem("military.battles", watch.active)
                    && !Data().FindStableListItem("outliner_list", watch.active), label + " completed battle row survived");
                if (Text("military.battle.selected") == std::to_string(watch.active))
                    Require(!Flag("military.battle.view.available") && !Visible({"combat", "closebutton"}),
                            label + " expired selection still shows combat controls");
                if (watch.bombing) watch.refreshed = true;
                else if (brokenAt_) CheckLandShatter(watch);
                std::cout << "desktop session: " << label << " retired=" << watch.active << " tick=" << tick << std::endl;
                watch.hours = -1;
            }
            watch.active = active;
            if (!active) continue;
            const auto id = std::to_string(active);
            const auto source = std::to_string(watch.target);
            const auto hours = MilitaryState<std::int64_t>(active, "dillen.battle.state", "hours");
            const auto* battle = Data().FindStableListItem("military.battles", active);
            Require(battle && MilitaryField(*battle, "source_id") == source && MilitaryField(*battle, "hours") == std::to_string(hours)
                && MilitaryField(*battle, "attacker_tag") == "CHI", label + " missing or stale player battle " + id);
            const auto score = std::stod(MilitaryField(*battle, "score"));
            const auto share = std::stod(MilitaryField(*battle, "attacker_share_milli"));
            Require(score >= 0 && score <= 100 && score == std::floor(share / 10), label + " invalid battle score");
            const auto& outliner = MilitaryRows("outliner_list").items;
            int index = -1;
            for (std::size_t row = 0; row < outliner.size(); ++row)
            {
                if (outliner[row].id != active) continue;
                Require(index == -1 && MilitaryField(outliner[row], "row_type") == "battle"
                    && MilitaryField(outliner[row], "source_id") == source
                    && MilitaryField(outliner[row], "section") == (watch.bombing ? "8" : "1"),
                    label + " duplicate or misclassified outliner battle " + id);
                index = static_cast<int>(row);
            }
            Require(index >= 0, label + " no outliner row for actual battle " + id);
            if (Text("military.battle.selected") != id) Click({"outliner", "outliner_standard", "outliner_list", index});
            Require(Tick() == tick && Text("military.battle.selected") == id && Flag("military.fight.available")
                && Flag("military.battle.view.available") && Text("military.battle.view.id") == id
                && Text("military.battle.view.source_id") == source && Text("military.battle.view.hours") == std::to_string(hours)
                && std::abs(Data().ResolveNumber("military.battle.view.progress") - score / 100) < 0.000001
                && Text("military.battle.view.domain") == (watch.bombing ? "air" : "land")
                && Flag("military.battle.view.bombing", watch.bombing) && Visible({"combat", "closebutton"})
                && Visible({"combat", "label_battlename"}) && !Text("military.battle.title").empty(),
                label + " combat window did not follow live battle " + id);
            if (watch.bombing) CheckBombingView(watch);
            else CheckLandView(watch);
            if (watch.hours >= 0)
            {
                Require(hours == watch.hours + 1, label + " active battle clock skipped or repeated an hour");
                watch.refreshed = true;
            }
            watch.hours = hours;
            watch.inspected = true;
            if (!watch.bombing && watch.refreshed && !brokenAt_ && SmokeOption("DILLEN_SMOKE_SHATTER"))
                PrepareLandShatter(watch);
            std::cout << "desktop session: " << label << " tick=" << tick << " battle=" << id << " hours=" << hours
                      << " score=" << Text("military.battle.view.score") << " title=" << Text("military.battle.title") << std::endl;
        }
    }

    void FinishBattleChecks(bool bombingOnly)
    {
        const auto* land = battleWatches_.front().bombing ? nullptr : &battleWatches_.front();
        const auto& raid = battleWatches_.back();
        const bool landPassed = bombingOnly || (land && land->refreshed);
        if (!landPassed || !raid.refreshed)
        {
            std::cerr << "desktop session: B02 inspected=" << (land && land->inspected) << " refreshed=" << (land && land->refreshed)
                      << " move=" << (land ? MilitaryState<std::string>(land->unit, "dillen.force.movement", "status")
                                           : bombingOnly ? "skipped" : "not issued")
                      << " B06 inspected=" << raid.inspected << " refreshed=" << raid.refreshed
                      << " state=" << MilitaryState<std::string>(raid.unit, "dillen.force.sea_air_mission", "air_state")
                      << " reason=" << MilitaryState<std::string>(raid.unit, "dillen.force.sea_air_mission", "reason") << std::endl;
        }
        std::string failures;
        if (!landPassed) failures = landOrderFailure_.empty() ? "B02 needs consecutive live hours" : landOrderFailure_;
        if (!raid.refreshed)
        {
            if (!failures.empty()) failures += "; ";
            failures += "B06 needs a live raid followed by update or retirement";
        }
        Require(landPassed && raid.refreshed, failures);
        Require(!SmokeOption("DILLEN_SMOKE_SHATTER") || shatterVerified_, "B02 shatter not observed");
        Require(!SmokeOption("DILLEN_SMOKE_SUPPORT") || supportJoined_, "B02 support never joined after resupply");
        if (Visible({"combat", "closebutton"}))
        {
            Click({"combat", "closebutton"});
            Require(Text("military.battle.selected") == "0" && !Visible({"combat", "closebutton"}),
                    "battle window did not clear its selection");
        }
    }

    void CheckAirCommit(std::uint64_t unit, const kernel::MechanismValue::Object& request) const
    {
        using Value = kernel::MechanismValue;
        const auto& plan = MilitaryState<Value::Object>(unit, "dillen.force.sea_air_mission", "air_plan");
        for (const auto* key : {"kind", "province", "shape", "radius", "angle", "width", "start", "end", "period", "stance"})
            Require(plan.at(key) == request.at(key), std::string("B08 committed air plan differs from draft: ") + key);
        const auto& targets = std::get<Value::List>(plan.at("targets").data);
        const auto& walk = std::get<Value::List>(plan.at("walk").data);
        Require(targets.size() > 1 && Text("air.orders.execution.targets") == std::to_string(targets.size())
            && !walk.empty(), "B08 missing area route or incorrect published target count");
        std::vector<std::int64_t> provinces;
        for (const auto& target : targets)
        {
            const auto reference = std::get<kernel::MechanismReference>(target.data);
            const auto source = MilitaryState<std::int64_t>(reference.value, "dillen.map.geography", "source_id");
            Require(source > 0 && std::find(provinces.begin(), provinces.end(), source) == provinces.end(),
                    "B08 invalid or duplicate area province " + std::to_string(source));
            provinces.push_back(source);
        }
        std::vector<bool> visited(targets.size());
        const auto cursor = std::get<std::int64_t>(plan.at("cursor").data);
        auto expected = cursor;
        for (const auto& stop : walk)
        {
            const auto& step = std::get<Value::Object>(stop.data);
            const auto slot = std::get<std::int64_t>(step.at("slot").data);
            Require(slot == expected && slot >= 0 && static_cast<std::size_t>(slot) < targets.size()
                && !visited[slot], "B08 broken or repeated patrol slot");
            visited[slot] = true;
            expected = std::get<std::int64_t>(step.at("after").data);
        }
        Require(expected == cursor && provinces[cursor] == std::get<std::int64_t>(request.at("province").data)
            && Text("air.orders.execution.cursor") == std::to_string(cursor), "B08 circle did not start and return at its centre");
        std::cout << "desktop session: B08 centre=" << provinces[cursor] << " targets=" << targets.size()
                  << " walk=" << walk.size() << " cursor=" << cursor << std::endl;
    }

    void CheckNavalDraft(std::uint64_t fleet, std::uint32_t sea, const std::string& kind, int stance, int priority) const
    {
        const auto target = std::to_string(sea);
        Require(Flag("military.tactical.open") && Flag("military.naval.available") && Flag("military.service.target.available")
            && Visible({"naval_unit_order", "accept"}) && Visible({"naval_unit_order", "cancel"})
            && Text("military.tactical.primary") == std::to_string(fleet) && gui_.SelectedSource() == sea
            && Text("military.tactical.province") == target && Text("province.selected_source_id") == target
            && !Text("military.tactical.title").empty() && Text("military.tactical.title") == Text("province.view.name"),
            "wrong naval window, fleet or target at " + target);
        Require(Text("military.tactical.kind") == kind && Data().ResolveNumber("military.service.ready") == 1,
            "expected one enabled " + kind + " at " + target + ", got " + Text("military.tactical.kind")
                + " ready=" + Text("military.service.ready"));
        Require(Text("military.detail.order") == "idle" && Flag("military.detail.mission_active", false)
            && MilitaryState<kernel::MechanismValue::List>(fleet, "dillen.force.movement", "route").empty(),
            "naval draft issued an order before acceptance");
        const auto key = stance == 0 ? "STAN_AGRESSIVE" : stance == 1 ? "STAN_DEFENSIVE" : "STAN_PASSIVE";
        const auto label = gui_.Model().Localize(key);
        Require(!label.empty() && label != key && Text("naval.orders.stance_text") == label
            && Text("naval.orders.priority_text") == std::to_string(priority),
            "wrong naval stance/priority display: " + Text("naval.orders.stance_text") + "/" + Text("naval.orders.priority_text"));
        const auto* draft = gui_.Model().PublishedValue("naval.orders.draft");
        Require(draft != nullptr, "missing naval request");
        const auto& request = std::get<kernel::MechanismValue::Object>(draft->data);
        Require(std::get<std::string>(request.at("kind").data) == kind
            && std::get<std::int64_t>(request.at("province").data) == sea
            && std::get<std::int64_t>(request.at("stance").data) == stance
            && std::get<std::int64_t>(request.at("priority").data) == priority
            && std::get<std::int64_t>(request.at("convoy").data) == 0, "stale " + kind + " request at " + target);
        Require(!request.count("period") && !request.count("start") && !request.count("end")
            && !Visible({"naval_unit_order", "day_checkbox"}) && !Visible({"naval_unit_order", "night_checkbox"})
            && !Visible({"naval_unit_order", "hour_up"}), "non-naval schedule leaked into naval orders");
    }

    void CheckNavalMove(std::uint64_t fleet, std::uint32_t sea, std::uint64_t actor,
        std::optional<std::uint32_t> patrolCentre = std::nullopt) const
    {
        const auto target = std::to_string(sea);
        const bool patrol = patrolCentre.has_value();
        Require(!Flag("military.tactical.open") && !Visible({"naval_unit_order", "accept"})
            && Text("military.selected") == std::to_string(fleet) && Text("military.detail.order") == "moving"
            && Text("military.detail.mission") == "naval_move" && Text("military.destination") == target
            && Flag("military.detail.mission_active", patrol),
            "expected immediate naval move to " + target + ", got " + Text("military.detail.order")
                + "/" + Text("military.detail.mission") + " to " + Text("military.destination"));
        const auto& route = MilitaryState<kernel::MechanismValue::List>(fleet, "dillen.force.movement", "route");
        Require(!route.empty(), "empty naval route to " + target);
        const auto& leg = std::get<kernel::MechanismValue::Object>(route.back().data);
        const auto destination = std::get<kernel::MechanismReference>(leg.at("province").data).value;
        Require(MilitaryState<std::int64_t>(destination, "dillen.map.geography", "source_id") == sea
            && MilitaryState<std::int64_t>(destination, "dillen.map.geography", "is_sea") == 1
            && std::get<double>(leg.at("length").data) > 0 && MilitaryState<double>(fleet, "dillen.force.movement", "speed") > 0
            && MilitaryState<kernel::MechanismReference>(fleet, "dillen.force.movement", "actor").value == actor
            && MilitaryState<std::string>(fleet, "dillen.force.movement", "status") == "moving"
            && MilitaryState<kernel::MechanismReference>(fleet, "dillen.force.transport", "destination").value == destination
            && MilitaryState<std::string>(fleet, "dillen.force.transport", "mission") == "naval_move",
            "invalid player route or destination at " + target);
        constexpr auto mission = "dillen.force.sea_air_mission";
        Require(MilitaryState<bool>(fleet, mission, "enabled") == patrol, "wrong naval mission state at " + target);
        if (patrol)
        {
            const auto centre = MilitaryState<kernel::MechanismReference>(fleet, mission, "outbound").value;
            Require(Text("military.detail.mission_mode") == "naval_patrol"
                && MilitaryState<std::string>(fleet, mission, "mode") == "naval_patrol"
                && MilitaryState<std::string>(fleet, mission, "phase") == "cruise"
                && MilitaryState<kernel::MechanismReference>(fleet, mission, "issuer").value == actor
                && MilitaryState<std::int64_t>(centre, "dillen.map.geography", "source_id") == *patrolCentre
                && MilitaryState<std::int64_t>(fleet, mission, "stance") == 2
                && MilitaryState<std::int64_t>(fleet, mission, "priority") == 1,
                "patrol lost its issuer, target, stance or priority at " + target);
            if (*patrolCentre == sea) Require(centre == destination, "patrol did not approach its ordered centre");
            else
            {
                const auto& station = MilitaryState<kernel::MechanismValue::Object>(fleet, mission, "station");
                const auto& relations = declared_.Session()->Runtime().Query().Relations();
                const auto adjacent = [&](const char* key) {
                    const auto type = kernel::StableRelationTypeId(key);
                    return relations.Find(kernel::StableRelationId(type, {centre}, {destination}))
                        || relations.Find(kernel::StableRelationId(type, {destination}, {centre}));
                };
                Require(station.at("cursor") == kernel::MechanismValue(std::int64_t{1})
                    && (adjacent("dillen.map.borders") || adjacent("dillen.map.connection")),
                    "nearby patrol did not enter the first sector of its ordered round");
            }
        }
        std::cout << "desktop session: " << Text("session.player_tag") << " fleet=" << fleet << (patrol ? " patrol" : " direct move")
                  << " sea=" << sea << " legs=" << route.size() << " tick=" << Tick() << std::endl;
    }

    const std::map<std::string, std::string>& MapOrderBindings() const
    {
        const auto& assets = declared_.PresentationAssets();
        const auto profile = std::find_if(assets.begin(), assets.end(), [](const auto& asset) {
            return asset.kind == "desktop_map";
        });
        Require(profile != assets.end(), "missing desktop_map bindings");
        return profile->properties;
    }

    void SelectOrderMarkers(const std::vector<std::uint64_t>& units)
    {
        const auto& bindings = MapOrderBindings();
        const bool group = units.size() > 1;
        auto& data = gui_.Model().Data();
        const auto& list = bindings.at("marker_selection_list");
        presentation::gui::GuiListModel selection;
        const auto* previous = data.FindList(list);
        selection.revision = previous ? previous->revision + 1 : 1;
        for (const auto unit : units)
        {
            Require(data.FindStableListItem(bindings.at("marker_list"), unit) != nullptr,
                "unit not selectable on the map: " + std::to_string(unit));
            if (group) selection.items.push_back({unit, {}, {}});
        }
        if (group || (previous && !previous->empty())) data.SetList(list, std::move(selection));
        data.Set(bindings.at("marker_selection"), std::to_string(units.at(0)));
        data.Set(bindings.at("marker_selection_many"), group);
        data.Set(bindings.at("marker_selection_count"), static_cast<std::int64_t>(units.size()));
        data.Set(bindings.at("marker_selection_remove"), std::string("0"));
        gui_.Invalidate();
        gui_.Action(bindings.at("marker_select"));
        Frame();
        Require(Flag("military.unit.available") && Flag("military.multi", group)
            && Text("military.selected") == std::to_string(units.front())
            && (!group || MilitaryRows("military.selection").size() == units.size()), "map selection lost a formation");
    }

    bool FleetRightClick(std::uint32_t sea, bool control, bool group = false)
    {
        stage_ = std::string(control ? "Ctrl+right click " : "right click ") + std::to_string(sea);
        const auto& bindings = MapOrderBindings();
        const auto enabled = [&](const char* key) { return gui_.Model().Evaluate(bindings.at(key), Data()); };
        Require(enabled("overlay_when") && Flag("military.multi", group), "wrong fleet selection or inactive map");
        if (!enabled("secondary_when")) return false;
        Require(!enabled("secondary_retarget_when"), "fleet routed to air retarget action");
        gui_.SetSelectedSource(sea);
        gui_.Action(bindings.at(map_native::SecondaryActionKey(bindings, group, control ? DILLEN_POINTER_CONTROL : 0u)));
        Frame();
        Require(gui_.SelectedSource() == sea && Text("province.selected_source_id") == std::to_string(sea),
                "wrong selected sea " + Text("province.selected_source_id"));
        return true;
    }

    void CheckNavalOrders()
    {
        stage_ = "1936 GER naval orders";
        openingTick_ = Tick();
        const auto* player = gui_.Model().PublishedValue("session.player");
        Require(player && SnapshotDay() == "1936.1.1" && Text("session.player_tag") == "GER" && Flag("app.paused"),
                "naval smoke requires paused 1936.1.1 GER");
        const auto actor = std::get<kernel::MechanismReference>(player->data).value;
        const auto selectFleet = [&](std::uint32_t port, const std::map<std::string, int>& expected) {
            stage_ = "select GER fleet at " + std::to_string(port);
            const auto fleet = FormationAt("navy", port);
            Require(fleet != 0, "missing GER fleet at " + std::to_string(port));
            SelectOrderMarkers({fleet});
            Require(Flag("military.unit.available") && Text("military.detail.kind") == "navy"
                && Text("military.location") == std::to_string(port) && Text("military.detail.battles") == "0"
                && Text("military.detail.order") == "idle" && !Flag("military.tactical.open"),
                "wrong or occupied GER fleet at " + std::to_string(port));
            std::map<std::string, int> ships;
            for (const auto& row : MilitaryRows("military.subunits").items) ++ships[MilitaryField(row, "unit_type")];
            Require(ships == expected, "wrong GER ship composition at " + std::to_string(port));
            return fleet;
        };
        const auto submarines = selectFleet(1572, {{"submarine", 2}});
        CheckSubunitDetails(std::to_string(submarines));
        if (SmokeOption("DILLEN_SMOKE_WEATHER_FLEET"))
        {
            WeatherMode(true);
            const auto& hover = MapOrderBindings().at("hover_source");
            std::uint32_t consumed = 0;
            gui_.Pointer(width_ / 2, height_ / 2, 0, 0, consumed);
            Require(!consumed, "B15 fleet weather surface obscured");
            gui_.Model().Data().Set(hover, std::int64_t{10515});
            gui_.Invalidate();
            Until("B15 Kiel weather hover", [&] {
                const auto* reading = gui_.Model().PublishedValue("map.weather.reading", "source_id");
                return !Busy() && reading && std::get<std::int64_t>(reading->data) == 10515
                    && !Text("map.weather.tooltip").empty() && gui_.Frontend().TooltipText() == Text("map.weather.tooltip");
            });
            const auto tail = Text("map.weather.unit_line");
            const auto& tooltip = gui_.Frontend().TooltipText();
            Require(tail.rfind("341km (", 0) == 0 && tail.size() >= 11 && tail.compare(tail.size() - 3, 3, "km)") == 0
                && tail != "341km (0km)" && Text("map.weather.distance_line").empty()
                && tooltip.size() > tail.size() && tooltip.rfind("\n" + tail) == tooltip.size() - tail.size() - 1,
                "B15 missing sea distance or fleet range: " + gui_.Frontend().TooltipText());
            std::cout << "desktop session: B15 Kiel -> 10515 " << tail << std::endl;
            gui_.Model().Data().Set(hover, std::int64_t{0});
            gui_.Invalidate();
            Until("clear fleet weather", [&] { return gui_.Frontend().TooltipText().empty(); });
            WeatherMode(false);
        }
        Require(FleetRightClick(10518, false), "Kiel direct move blocked");
        CheckNavalMove(submarines, 10518, actor);
        Require(FleetRightClick(1527, false), "friendly port click blocked");
        const auto& transfer = MilitaryState<kernel::MechanismValue::List>(submarines, "dillen.force.movement", "route");
        Require(!Flag("military.tactical.open") && !Visible({"naval_unit_order", "accept"})
            && MilitaryState<std::string>(submarines, "dillen.force.transport", "mission") == "naval_rebase"
            && MilitaryState<std::string>(submarines, "dillen.force.movement", "status") == "moving"
            && !transfer.empty(), "port click did not replace sea move with rebase: " + Text("military.detail.mission"));
        const auto& last = std::get<kernel::MechanismValue::Object>(transfer.back().data);
        const auto destination = std::get<kernel::MechanismReference>(last.at("province").data);
        Require(MilitaryState<std::int64_t>(destination.value, "dillen.map.geography", "source_id") == 1527
            && MilitaryState<kernel::MechanismReference>(submarines, "dillen.force.transport", "destination") == destination,
            "fleet was sent to an outlet instead of the selected port");
        std::cout << "desktop session: GER 1572 -> sea -> port 1527 direct naval_rebase legs=" << transfer.size() << std::endl;
        Click({"single_unitpanel", "remove_unit_from_selection_button"});

        const auto baltic = selectFleet(1527, {{"battlecruiser", 2}, {"destroyer", 3}});
        Require(FleetRightClick(10515, true), "Baltic orders blocked");
        CheckNavalDraft(baltic, 10515, "naval_move", 0, 0);
        ChooseOrder("naval_unit_order", "naval_patrol");
        Click({"naval_unit_order", "decrease_stance_button"});
        Click({"naval_unit_order", "decrease_priority_button"});
        CheckNavalDraft(baltic, 10515, "naval_patrol", 2, 4);
        Click({"naval_unit_order", "increase_stance_button"});
        Click({"naval_unit_order", "increase_priority_button"});
        CheckNavalDraft(baltic, 10515, "naval_patrol", 0, 0);
        Click({"naval_unit_order", "increase_stance_button"});
        Click({"naval_unit_order", "decrease_priority_button"});
        Require(!FleetRightClick(10514, false), "open naval orders accepted a map retarget");
        CheckNavalDraft(baltic, 10515, "naval_patrol", 1, 4);
        MoveAndCancelOrderWindow("naval_unit_order");
        Require(Flag("military.tactical.open", false) && !Visible({"naval_unit_order", "accept"})
            && Text("military.detail.order") == "idle" && MilitaryState<std::string>(baltic, "dillen.force.movement", "status") == "idle"
            && MilitaryState<kernel::MechanismValue::List>(baltic, "dillen.force.movement", "route").empty()
            && MilitaryState<std::string>(baltic, "dillen.force.transport", "mission") == "none"
            && !MilitaryState<bool>(baltic, "dillen.force.sea_air_mission", "enabled"), "cancel issued a naval order");
        Require(FleetRightClick(10514, true), "could not reopen naval orders");
        CheckNavalDraft(baltic, 10514, "naval_move", 0, 0);
        Click({"naval_unit_order", "increase_stance_button"});
        Click({"naval_unit_order", "increase_stance_button"});
        Click({"naval_unit_order", "increase_priority_button"});
        CheckNavalDraft(baltic, 10514, "naval_move", 2, 1);
        ChooseOrder("naval_unit_order", "naval_patrol");
        CheckNavalDraft(baltic, 10514, "naval_patrol", 2, 1);
        Click({"naval_unit_order", "accept"});
        CheckNavalMove(baltic, 10513, actor, 10514);
        Click({"single_unitpanel", "remove_unit_from_selection_button"});
        openingTick_.reset();
    }

    void CheckXinjiangAssembly(bool delivered)
    {
        BattleFixture probe(*this);
        const auto country = probe.Named("dillen.country", "dillen.country.sik");
        const auto site = probe.Province(9006);
        const auto partners = probe.Links(country, "dillen.diplomacy.alliance");
        Require(std::find(partners.begin(), partners.end(), country) == partners.end(), "7185 created a self alliance");
        unsigned matched = 0;
        for (const auto division : probe.Links(country, "dillen.country.force_node"))
        {
            if (probe.State<std::string>(division, "dillen.force.node", "kind") != "division") continue;
            const auto& fields = probe.State<kernel::MechanismValue::Object>(division, "dillen.force.node", "values");
            const auto name = fields.find("name");
            if (name == fields.end() || std::get<std::string>(name->second.data) != "\u5f52\u5316\u519b") continue;
            Require(probe.Links(division, "dillen.force.location") == std::vector<kernel::EntityId>{site}
                && probe.Links(division, "dillen.force.parent", true).size() == 1, "7185 incorrect reinforcement OOB");
            ++matched;
        }
        std::cout << "desktop session: 7185 tick=" << Tick() << " reinforcements=" << matched << std::endl;
        Require(matched == (delivered ? 1u : 0u), "7185 unexpected SIK reinforcement count");
    }

    struct Landing
    {
        kernel::EntityId transport;
        std::vector<kernel::EntityId> troops;
        std::int64_t lastProgress{};
        bool ashore{};
    };
    std::optional<Landing> landing_;

    void ObserveLanding()
    {
        using Value = kernel::MechanismValue;
        using Entities = std::vector<kernel::EntityId>;
        constexpr auto movement = "dillen.force.movement";
        constexpr auto mission = "dillen.force.sea_air_mission";
        constexpr auto carried = "dillen.force.carried_by";
        constexpr auto site = "dillen.force.location";
        BattleFixture probe(*this);
        auto& landing = *landing_;
        const auto fleet = landing.transport;
        const auto formation = landing.troops.front();
        const auto occupied = probe.State<std::int64_t>(fleet, "dillen.force.transport", "used");
        const auto phase = probe.State<std::string>(formation, mission, "phase");
        const auto where = probe.Links(fleet, site);
        stage_ = "1936 landing tick=" + std::to_string(Tick()) + " phase=" + phase;
        if (Tick() % 6 == 0)
            std::cout << "desktop session: " << stage_ << " fleet=" << probe.State<std::string>(fleet, mission, "reason")
                      << " used=" << occupied << " progress=" << landing.lastProgress << std::endl;
        if (!probe.Links(formation, carried).empty())
        {
            Require(occupied > 0 && where.size() == 1, "transport lost cargo tonnage or location");
            for (const auto cargo : landing.troops)
                Require(probe.Links(cargo, carried) == Entities{fleet} && probe.Links(cargo, site) == where,
                        "passenger not moving with its fleet");
            if (phase != "landing_contact") return;
            const auto& station = probe.State<Value::Object>(formation, mission, "station");
            const auto& state = std::get<Value::Object>(station.at("landing").data);
            const auto progress = std::get<std::int64_t>(state.at("progress").data);
            Require(progress == landing.lastProgress + 200, "wrong hourly landing speed for standard transport");
            landing.lastProgress = progress;
            return;
        }
        const Entities beach{probe.Province(5346)};
        Require(landing.lastProgress + 200 == 64000 && occupied == 0, "missing landing interval or fleet capacity still occupied");
        for (const auto cargo : landing.troops)
        {
            Require(probe.Links(cargo, carried).empty() && probe.Links(cargo, site) == beach
                    && probe.State<std::string>(cargo, mission, "reason") == "ashore", "cargo missing at Nagoya");
            const auto& goods = probe.State<Value::Object>(cargo, "dillen.supply.unit", "carried");
            Require(!probe.State<bool>(cargo, "dillen.force.transport", "arrival_pending")
                    && probe.Links(cargo, "dillen.force.arrival_carrier").empty()
                    && probe.State<std::string>(cargo, "dillen.supply.unit", "arrival_status") == "settled_port_delivery"
                    && goods.get("discharged") && goods.get("supplies") && goods.get("fuel"),
                    "landing did not settle both supply transfers: " + std::to_string(cargo.value)
                        + " status=" + probe.State<std::string>(cargo, "dillen.supply.unit", "arrival_status")
                        + " demand=" + std::to_string(probe.State<bool>(cargo, "dillen.supply.unit", "demand_known"))
                        + " pending=" + std::to_string(probe.State<bool>(cargo, "dillen.force.transport", "arrival_pending"))
                        + " discharge=" + std::to_string(goods.get("discharged") != nullptr));
            const auto& discharged = std::get<Value::Object>(goods.at("discharged").data);
            for (const auto* resource : {"supplies", "fuel"})
                Require(std::get<double>(discharged.at(resource).data) >= 0.0 && std::get<double>(goods.at(resource).data) >= 0.0,
                    "negative transfer at landing: " + std::to_string(cargo.value) + " " + resource);
            for (const auto part : probe.Links(cargo, "dillen.force.parent", true))
                if (probe.State<std::string>(part, "dillen.force.node", "kind") == "regiment")
                    Require(probe.State<std::string>(part, movement, "status") != "embarked"
                        && (probe.Links(part, site).empty() || probe.Links(part, site) == beach), "regiment stranded at sea");
        }
        landing.ashore = true;
        std::cout << "desktop session: Nagoya landing completed at " << Tick() << " cargo=" << landing.troops.size() << std::endl;
    }

    void CheckTokyoEmbarkation(kernel::EntityId actor)
    {
        using Entity = kernel::EntityId;
        using Entities = std::vector<Entity>;
        constexpr auto transport = "dillen.force.transport";
        constexpr auto carried = "dillen.force.carried_by";
        constexpr auto parent = "dillen.force.parent";
        constexpr auto movement = "dillen.force.movement";
        BattleFixture probe(*this);
        stage_ = "1936 JAP embarkation in Tokyo";
        const auto port = probe.Province(5315);
        const auto kind = [&](Entity unit) { return probe.State<std::string>(unit, "dillen.force.node", "kind"); };
        const auto status = [&](Entity unit) { return probe.State<std::string>(unit, movement, "status"); };
        const auto read = [&](Entity unit, const char* field) { return probe.State<std::int64_t>(unit, transport, field); };
        const auto load = [&](Entity unit) {
            double total = 0;
            for (const auto piece : probe.Links(unit, parent, true))
                if (kind(piece) == "regiment")
                    total += probe.State<double>(piece, transport, "effective_weight");
            return static_cast<std::int64_t>(std::floor(total));
        };
        const Entity headquarters{FormationAt("theatre", 5315)};
        Require(headquarters.value && load(headquarters) > 0, "missing Tokyo headquarters or own troop weight");
        Entities children, divisions, vessels;
        for (const auto subordinate : probe.Links(headquarters, parent, true))
            if (kind(subordinate) != "regiment") children.push_back(subordinate);
        for (const auto unit : probe.Links(port, "dillen.force.location", true))
        {
            if (probe.Links(unit, "dillen.country.force_node", true) != Entities{actor}) continue;
            if (kind(unit) == "division" && load(unit) > 0 && divisions.size() < 2) divisions.push_back(unit);
            if (kind(unit) == "navy" && probe.Allows("dillen.force.transport::embark", probe.Arguments(headquarters, {actor, unit})))
                vessels.push_back(unit);
        }
        std::cout << "desktop session: Tokyo land=" << divisions.size() << " eligible=" << vessels.size()
                  << " HQ weight=" << load(headquarters) << " parent ready="
                  << probe.State<bool>(headquarters, transport, "weight_ready") << std::endl;
        Require(!children.empty() && divisions.size() == 2 && !vessels.empty(), "no escort or transport for Tokyo garrison");
        const auto checkAboard = [&](Entity unit) {
            const auto aboard = probe.Links(unit, carried);
            Require(aboard.size() == 1 && std::find(vessels.begin(), vessels.end(), aboard.front()) != vessels.end()
                && status(unit) == "embarked" && read(unit, "weight") == load(unit)
                && probe.Links(unit, "dillen.force.location") == Entities{port}, "boarding failed for " + kind(unit)
                    + " " + std::to_string(unit.value) + " aboard=" + std::to_string(aboard.size())
                    + " status=" + status(unit) + " expected/actual weight=" + std::to_string(load(unit))
                    + "/" + std::to_string(read(unit, "weight")));
            for (const auto piece : probe.Links(unit, parent, true))
                if (kind(piece) == "regiment") Require(status(piece) == "embarked", "own troop not aboard");
            const auto fleet = aboard.front();
            Require(!probe.Allows("dillen.force.transport::embark", probe.Arguments(unit, {actor, fleet}))
                && probe.Allows("dillen.force.transport::disembark", probe.Arguments(unit, {actor, fleet})),
                "boarding can be repeated or unload unavailable in port");
            std::int64_t used = 0;
            for (const auto cargo : probe.Links(fleet, carried, true)) used += load(cargo);
            Require(read(fleet, "used") == used && used <= read(fleet, "capacity"), "transport capacity ledger drift");
            return fleet;
        };
        const auto checkAshore = [&](Entity unit, Entity fleet) {
            Require(status(unit) == "idle" && probe.Links(unit, carried).empty()
                && probe.Links(unit, "dillen.force.location") == Entities{port}
                && !probe.State<bool>(unit, transport, "arrival_pending")
                && probe.Links(unit, "dillen.force.arrival_carrier").empty()
                && !probe.Allows("dillen.force.transport::disembark", probe.Arguments(unit, {actor, fleet}))
                && read(fleet, "used") == 0, "unload left a passenger or capacity debt: unit=" + std::to_string(unit.value)
                + " " + status(unit) + " aboard=" + std::to_string(probe.Links(unit, carried).size())
                + " used=" + std::to_string(read(fleet, "used")) + " selection=" + Text("military.selection_count")
                + " group=" + Text("military.carry_group.aboard") + " status=" + Text("military.carry_group.status"));
        };
        if (!SmokeOption("DILLEN_SMOKE_LANDING"))
        {
            SelectOrderMarkers({headquarters.value});
            Require(Visible({"single_unitpanel", "load_button"}) && !Visible({"single_unitpanel", "unload_button"})
                    && Flag("military.fleet.available"), "missing single-unit load control for eligible HQ");
            Click({"single_unitpanel", "load_button"});
            const auto fleet = checkAboard(headquarters);
            for (const auto child : children)
                Require(status(child) != "embarked" && probe.Links(child, carried).empty()
                    && probe.Links(child, parent) == Entities{headquarters}, "HQ carried or detached a subordinate");
            Require(!Visible({"single_unitpanel", "load_button"}) && Visible({"single_unitpanel", "unload_button"}),
                    "load control did not switch to unload");
            Click({"single_unitpanel", "unload_button"});
            checkAshore(headquarters, fleet);
            SelectOrderMarkers({divisions.front().value, divisions.back().value});
            Click({"multi_unitpanel", "load_multiunit"});
            const auto first = checkAboard(divisions.front());
            const auto second = checkAboard(divisions.back());
            Require(first == second, "group embarkation split the load between fleets");
            SelectOrderMarkers({first.value});
            const auto& passengers = MilitaryRows("military.loaded").items;
            Require(Text("military.hold.land_count") == "2" && passengers.size() >= 2
                && Text("military.hold.capacity") == std::to_string(read(first, "capacity"))
                && Text("military.hold.free") == std::to_string(read(first, "capacity") - read(first, "used"))
                && MilitaryField(passengers[0], "air_group") == "0" && MilitaryField(passengers[1], "air_group") == "0"
                && read({passengers[0].id}, "boarding_order") < read({passengers[1].id}, "boarding_order"),
                "fleet list lost passenger order or capacity: " + Text("military.hold_label"));
            const std::vector<std::uint64_t> order{passengers[0].id, passengers[1].id};
            Click({"single_unitpanel", "select_land"});
            const auto& selected = MilitaryRows("military.selection").items;
            Require(Flag("military.multi") && selected.size() == order.size() && selected[0].id == order[0]
                && selected[1].id == order[1], "fleet did not select its two passengers in boarding order");
            Require(Text("military.carry_group.aboard") == "2" && Text("military.selection_count") == "2",
                "fleet selection stale: aboard=" + Text("military.carry_group.aboard") + " count=" + Text("military.selection_count")
                + " status=" + Text("military.carry_group.status") + " row0=" + MilitaryField(selected.front(), "carry_aboard")
                + " row1=" + MilitaryField(selected.back(), "carry_aboard"));
            Click({"multi_unitpanel", "unmount_multiunit"});
            checkAshore(divisions.front(), first);
            checkAshore(divisions.back(), second);
            Require(Tick() == openingTick_, "loading advanced the simulation clock");
            std::cout << "desktop session: Tokyo HQ and group loaded and unloaded; descendants retained" << std::endl;
            return;
        }
        const Entities troops{headquarters, divisions.front()};
        SelectOrderMarkers({troops.front().value, troops.back().value});
        std::cout << "desktop session: landing group=" << Text("military.selection_count")
                  << " mask=" << Text("military.carry_group.ready") << " available=" << Text("military.fleet.available")
                  << " fleet=" << Text("military.fleet_pick.id") << " weight=" << Text("military.carry_group.weight")
                  << " expected=" << load(troops.front()) + load(troops.back()) << std::endl;
        Require(Flag("military.fleet.available"), "no shipping for mixed landing");
        Click({"multi_unitpanel", "load_multiunit"});
        const auto convoy = checkAboard(troops.front());
        Require(checkAboard(troops.back()) == convoy, "cannot test a mixed landing from separate fleets");
        SelectOrderMarkers({convoy.value});
        Require(FleetRightClick(5346, true), "Nagoya landing menu blocked");
        ChooseOrder("naval_unit_order", "invasion");
        CheckNavalDraft(convoy.value, 5346, "invasion", 0, 0);
        Click({"naval_unit_order", "accept"});
        Require(probe.State<std::string>(convoy, "dillen.force.sea_air_mission", "mode") == "invasion", "landing not ordered");
        Click({"single_unitpanel", "remove_unit_from_selection_button"});
        landing_.emplace(Landing{convoy, troops});
    }

    void CheckTokyoFleetGroup()
    {
        stage_ = "Tokyo multi-fleet orders";
        const auto* player = gui_.Model().PublishedValue("session.player");
        Require(player != nullptr, "missing JAP order issuer");
        const auto actor = std::get<kernel::MechanismReference>(player->data).value;
        std::vector<std::uint64_t> fleets;
        for (const auto& row : MilitaryRows("military.counters").items)
        {
            if (MilitaryField(row, "kind") == "navy" && MilitaryField(row, "source_id") == "5315"
                && MilitaryField(row, "unit_type") == "light_cruiser" && MilitaryField(row, "subunits") == "1")
                fleets.push_back(row.id);
        }
        Require(fleets.size() == 3, "expected the three Tokyo single light cruisers");
        for (const bool patrol : {false, true})
        {
            SelectOrderMarkers(fleets);
            Require(FleetRightClick(11773, patrol, true), "Tokyo group order blocked");
            if (patrol)
            {
                Require(Text("military.tactical.count") == "3" && MilitaryRows("military.tactical.batch").size() == 3,
                    "incomplete fleet snapshot");
                CheckNavalDraft(fleets.front(), 11773, "naval_move", 0, 0);
                ChooseOrder("naval_unit_order", "naval_patrol");
                Click({"naval_unit_order", "decrease_stance_button"});
                Click({"naval_unit_order", "increase_priority_button"});
                CheckNavalDraft(fleets.front(), 11773, "naval_patrol", 2, 1);
                Click({"naval_unit_order", "accept"});
            }
            Require(!Flag("military.tactical.open") && !Visible({"naval_unit_order", "accept"}), "unexpected group order window");
            Click({"multi_unitpanel", "close_multiunit"});
            for (const auto fleet : fleets)
            {
                SelectOrderMarkers({fleet});
                if (patrol) CheckNavalMove(fleet, 11728, actor, 11773);
                else CheckNavalMove(fleet, 11773, actor);
                if (!patrol)
                {
                    Click({"single_unitpanel", "cancel_order_button"});
                    Require(Text("military.detail.order") == "idle", "group member did not stop in port");
                }
                Click({"single_unitpanel", "remove_unit_from_selection_button"});
            }
        }
    }

    struct ReserveExchange : BattleFixture
    {
        using BattleFixture::BattleFixture;
        static constexpr auto parent = "dillen.force.parent";
        static constexpr auto military = "dillen.force.military";
        Entity reserve{}, patrol{};
        std::vector<Entity> available;
        std::vector<Entity> worn;

        void Prepare()
        {
            scene.stage_ = "1936 JAP reserve exchange";
            for (const auto& row : scene.MilitaryRows("outliner.units").items)
            {
                if (MilitaryField(row, "unit_kind") != "navy" || MilitaryField(row, "oob_province") != "5315"
                    || MilitaryField(row, "branches") != "0") continue;
                const auto boats = Links(Entity{row.id}, parent, true);
                if (!std::all_of(boats.begin(), boats.end(), [&](Entity boat) { return ModelKey(boat) == "submarine"; }))
                    continue;
                if (boats.size() == 6) reserve = Entity{row.id};
                if (boats.size() == 8) patrol = Entity{row.id};
            }
            Require(reserve.value && patrol.value, "missing Tokyo submarine groups");
            available = Links(reserve, parent, true);
            worn = Links(patrol, parent, true);
            Require(available.size() == 6 && worn.size() == 8, "wrong historical submarine count");
            worn.resize(2);
            const auto group = kernel::StableComponentTypeId(military);
            const auto strength = scene.declared_.Session()->Catalog().ResolveComponentFieldSlot(group, 1, "strength");
            Require(strength.has_value(), "reserve fixture needs strength");
            kernel::WorldTransaction damage;
            for (const auto boat : worn)
                damage.commands.push_back(kernel::WorldCommand::SetComponentField(boat, group, *strength, Value(15.0)));
            Require(static_cast<bool>(engine.ApplyImmediate(damage, scene.Tick())), "could not prepare worn submarines");
            scene.gui_.Invalidate();
            scene.Frame();
            scene.SelectOrderMarkers({reserve.value});
            for (const auto& ship : scene.MilitaryRows("military.subunits").items)
                Require(MilitaryField(ship, "unit_type") == "submarine", "expected submarines as replacements");
            Require(scene.FleetRightClick(5315, true), "reserve station order menu missing");
            scene.ChooseOrder("naval_unit_order", "naval_reserve");
            scene.CheckNavalDraft(reserve.value, 5315, "naval_reserve", 0, 0);
            scene.Click({"naval_unit_order", "accept"});
            Require(State<std::string>(reserve, mission, "mode") == "naval_reserve"
                && State<bool>(reserve, mission, "enabled"), "reserve order not committed");
            scene.Click({"single_unitpanel", "remove_unit_from_selection_button"});
        }

        void Verify() const
        {
            const auto& station = State<Value::Object>(reserve, mission, "station");
            std::cout << "desktop session: B04 exchange reserve=" << Links(reserve, parent, true).size()
                      << " patrol=" << Links(patrol, parent, true).size()
                      << " swaps=" << (station.count("exchanged") ? std::get<std::int64_t>(station.at("exchanged").data) : -1)
                      << " reason=" << State<std::string>(reserve, mission, "reason") << std::endl;
            Require(station.count("exchanged") && std::get<std::int64_t>(station.at("exchanged").data) == 2
                && Links(reserve, parent, true).size() == 6 && Links(patrol, parent, true).size() == 8,
                "reserve exchange did not retain both fleet sizes");
            for (const auto boat : worn)
                Require(Links(boat, parent) == std::vector<Entity>{reserve}, "worn ship did not enter reserve");
            unsigned replacements = 0;
            for (const auto boat : available)
                if (Links(boat, parent) == std::vector<Entity>{patrol}) ++replacements;
            Require(replacements == worn.size(), "reserve did not transfer both sound submarines");
            for (const auto formation : {reserve, patrol})
                for (const auto boat : Links(formation, parent, true))
                {
                    const auto& sources = State<Value::Object>(boat, military, "paid_effective_sources");
                    if (sources.count("parent"))
                        Require(std::get<Ref>(sources.at("parent").data).value == formation.value,
                            "reserve exchange left a stale paid attribute source");
                }
            std::cout << "desktop session: B04 reserve exchange confirmed " << replacements << " pairs" << std::endl;
        }
    };

    struct Airborne : BattleFixture
    {
        using BattleFixture::BattleFixture;
        using Entities = std::vector<Entity>;
        static constexpr auto site = "dillen.force.location";
        static constexpr auto passenger = "dillen.force.carried_by";
        static constexpr auto parent = "dillen.force.parent";
        static constexpr auto embark = "dillen.force.missions::air_embark";
        Entity division{0x9CDBAC3E60905948ULL};
        std::uint64_t earliest = 0;
        bool opposed = false;
        bool landed = false;
        bool modifiers = false;

        void SetOpposition(kernel::WorldTransaction& assembly)
        {
            opponent.actor = Named("dillen.country", "dillen.country.jap");
            Require(Links(target, "dillen.country.controls_region", true) == Entities{opponent.actor},
                "expected occupied British destination");
            if (!Allows("dillen.force.movement::sea_air_enemy", Arguments(opponent.actor, {player.actor})))
            {
                const auto wars = Links(opponent.actor, "dillen.war.attacker", true);
                Require(!wars.empty(), "missing opposing war for drop");
                assembly.commands.push_back(kernel::WorldCommand::AddRelation(
                    kernel::StableRelationTypeId("dillen.war.defender"), wars.front(), player.actor));
            }
            for (const auto candidate : Links(opponent.actor, "dillen.country.force_node"))
            {
                if (State<std::string>(candidate, "dillen.force.node", "kind") != "division"
                    || !Links(candidate, passenger).empty() || !Links(candidate, "dillen.battle.member", true).empty()
                    || State<std::string>(candidate, movement, "status") != "idle") continue;
                auto members = Links(candidate, parent, true);
                if (members.size() < 3 || !std::all_of(members.begin(), members.end(), [&](Entity unit) {
                    return State<bool>(unit, "dillen.force.military", "initialized")
                        && State<double>(unit, "dillen.force.military", "organisation") > 5.0;
                })) continue;
                members.push_back(candidate);
                const auto location = kernel::StableRelationTypeId(site);
                for (const auto unit : members)
                {
                    for (const auto link : engine.Query().Relations().Outgoing(location, unit))
                        assembly.commands.push_back(kernel::WorldCommand::RemoveRelation(link));
                    assembly.commands.push_back(kernel::WorldCommand::AddRelation(location, unit, target));
                }
                opponent.unit = candidate;
                return;
            }
            throw std::runtime_error("missing Japanese garrison for drop");
        }

        void Prepare()
        {
            scene.stage_ = "ENG airlift at Imphal";
            player.actor = Named("dillen.country", "dillen.country.eng");
            player.unit = Entity{0x02274E2FE049D42EULL};
            player.home = Province(9545);
            player.wings = Links(player.unit, parent, true);
            opposed = SmokeOption("DILLEN_SMOKE_OPPOSED_DROP");
            source = opposed ? 9525 : 9441;
            target = Province(source);
            const auto orders = Arguments(division, {player.actor, player.unit});
            Require(player.wings.size() == 2 && Links(division, parent, true).size() == 2
                && Links(division, site) == Entities{Province(9441)} && Links(player.unit, site) == Entities{Province(5875)}
                && !Allows(embark, orders), "unexpected opening airlift or remote passenger");
            kernel::WorldTransaction assembly;
            if (opposed) SetOpposition(assembly);
            for (const auto formation : {division, player.unit})
            {
                auto parts = Links(formation, parent, true);
                parts.push_back(formation);
                for (const auto part : parts)
                {
                    for (const auto* key : {site, "dillen.force.base"})
                    {
                        if (formation == division && std::string_view(key) != site) continue;
                        const auto relation = kernel::StableRelationTypeId(key);
                        for (const auto link : engine.Query().Relations().Outgoing(relation, part))
                            assembly.commands.push_back(kernel::WorldCommand::RemoveRelation(link));
                        assembly.commands.push_back(kernel::WorldCommand::AddRelation(relation, part, player.home));
                    }
                }
            }
            Require(static_cast<bool>(engine.ApplyImmediate(assembly, scene.Tick())) && Allows(embark, orders),
                "Imphal embarkation not eligible");
            scene.gui_.Invalidate();
            scene.Frame();
            scene.SelectOrderMarkers({division.value});
            Require(scene.Visible({"single_unitpanel", "load_plane_button"}) && scene.Flag("military.plane.available"),
                "missing air embark control");
            scene.Click({"single_unitpanel", "load_plane_button"});
            Require(Links(division, passenger) == Entities{player.unit}
                && Allows("dillen.force.missions::airlift_ready", Arguments(player.unit, {player.actor})),
                "air embark did not load Gurkhas onto the transport");
            scene.SelectOrderMarkers({player.unit.value});
            scene.OpenFlightOrders(source, 1);
            scene.ChooseOrder("air_unit_order", "paradrop");
            Require(scene.Text("air.orders.draft.kind") == "paradrop" && scene.Text("military.service.ready") == "1",
                "airborne mission not ready for issue");
            const auto start = std::stoll(scene.Text("air.orders.clock.now"));
            scene.Click({"air_unit_order", "accept"});
            const auto& plan = State<Value::Object>(player.unit, mission, "air_plan");
            Require(!scene.Flag("military.tactical.open") && plan.count("start")
                && std::get<std::int64_t>(plan.at("start").data) == start + 24
                && std::get<std::string>(plan.at("kind").data) == "paradrop", "missing paradrop takeoff delay");
            earliest = scene.Tick() + 24;
            scene.Click({"single_unitpanel", "remove_unit_from_selection_button"});
            std::cout << "desktop session: 9545 -> " << source << " paradrop earliest=" << earliest << std::endl;
        }

        void Observe()
        {
            if (landed)
            {
                CheckModifiers();
                return;
            }
            const auto riders = Links(division, passenger);
            if (scene.Tick() < earliest)
                Require(Links(player.unit, site) == Entities{player.home} && !riders.empty(),
                    "paradrop started before its earliest hour");
            if (!riders.empty())
            {
                Require(riders == Entities{player.unit} && Links(player.unit, site) == Links(division, site),
                    "airborne passenger did not follow its carrier");
                return;
            }
            Require(Links(division, site) == Entities{target} && Links(player.unit, passenger, true).empty()
                && State<std::int64_t>(player.unit, "dillen.force.transport", "used") == 0
                && (State<std::string>(division, mission, "phase") == "landed") == opposed,
                "drop failed to release passengers or applied wrong hostility");
            for (const auto wing : player.wings)
                Require(State<double>(wing, "dillen.force.military", "organisation") <= 1.0,
                    "transport organisation was not spent");
            landed = true;
            std::cout << "desktop session: Gurkhas released at " << source << " tick=" << scene.Tick()
                      << " provision=" << State<std::string>(division, "dillen.supply.unit", "arrival_status") << std::endl;
            if (opposed) CheckModifiers();
        }

        void CheckModifiers()
        {
            const auto battles = Links(division, "dillen.battle.member", true);
            Require(battles.size() == 1 && Links(battles.front(), "dillen.battle.field") == Entities{target},
                "opposed drop failed to enter land combat");
            const auto& station = State<Value::Object>(division, mission, "station");
            if (!station.count("modifiers")) return;
            const auto& values = std::get<Value::Object>(station.at("modifiers").data);
            const auto penalty = std::get<std::int64_t>(values.at("penalty").data);
            const auto efficiency = std::get<std::int64_t>(values.at("efficiency").data);
            Require(penalty >= -500 && penalty < 0 && efficiency > 0 && efficiency <= 1000 + penalty,
                "missing or excessive airborne combat penalty");
            const auto& combat = State<Value::Object>(division, "dillen.force.military", "combat_values");
            const auto& traits = std::get<Value::Object>(combat.at("land_traits").data);
            Require(std::get<std::int64_t>(traits.at("landing").data) == penalty
                && traits.at("fort") == values.at("fort") && std::get<std::int64_t>(traits.at("supply").data) == 0
                && combat.count("attack_efficiency_milli"), "paradrop modifiers missing from the actual land combat inputs");
            modifiers = true;
            std::cout << "desktop session: opposed drop penalty=" << penalty << " efficiency=" << efficiency << std::endl;
        }
    };

    std::optional<Airborne> drop_;

    struct CarrierOrders
    {
        std::uint64_t fleet = 0, deck = 0;
        std::vector<std::uint64_t> flights;
    };

    void OpenFlightOrders(std::uint32_t target, std::size_t count)
    {
        stage_ = "open flight orders at " + std::to_string(target);
        const auto& bindings = MapOrderBindings();
        Require(Flag("military.multi", count > 1) && gui_.Model().Evaluate(bindings.at("overlay_when"), Data())
            && gui_.Model().Evaluate(bindings.at("secondary_when"), Data())
            && !gui_.Model().Evaluate(bindings.at("secondary_retarget_when"), Data()), "flight order input blocked");
        gui_.SetSelectedSource(target);
        gui_.Action(bindings.at(count > 1 ? "secondary_ctrl_group_action" : "secondary_ctrl_action"));
        Frame();
        Require(Flag("military.tactical.open") && Flag("military.air.available") && Flag("military.service.target.available")
            && Text("military.tactical.count") == std::to_string(count) && Text("military.tactical.province") == std::to_string(target)
            && Text("air.orders.draft.province") == std::to_string(target) && Text("air.orders.draft.shape") == "point"
            && Text("military.tactical.title") == Text("province.view.name") && !Text("military.tactical.title").empty()
            && Visible({"air_unit_order", "accept"}) && Visible({"air_unit_order", "cancel"}),
            "wrong air order target, title or selection at " + std::to_string(target));
    }

    enum class FlightOption { Absent, Disabled, Enabled };

    void CheckFlightOption(const std::string& kind, FlightOption expected)
    {
        const auto& rows = MilitaryRows("military.tactical.rows").items;
        const auto row = std::find_if(rows.begin(), rows.end(), [&](const auto& entry) { return MilitaryField(entry, "kind") == kind; });
        if (expected == FlightOption::Absent)
        {
            Require(Text("military.tactical.kind") != kind && row == rows.end(),
                "ineligible " + kind + " offered at " + Text("military.tactical.province"));
            return;
        }
        const bool enabled = expected == FlightOption::Enabled;
        Require(row != rows.end() && MilitaryField(*row, "enabled") == (enabled ? "1" : "0"),
            "wrong eligibility for " + kind + " at " + Text("military.tactical.province") + " for " + Text("military.selected"));
        const std::string key = kind == "carrier_protection" ? "CAG_DUTY"
            : kind == "rebase_carrier" ? "REBASE_TO_CAG_MISSION" : "ORDER_AIR_REBASE";
        const auto label = MilitaryField(*row, "label"), tip = MilitaryField(*row, "air_order_tip");
        Require(!label.empty() && label != key && label == gui_.Model().Localize(key)
            && !tip.empty() && tip != key + "_DESC" && tip == gui_.Model().Localize(key + "_DESC"),
            "wrong air order caption or tooltip: " + kind);
        if (!enabled)
        {
            const auto before = Text("military.tactical.kind");
            Require(before != kind && MilitaryField(*row, "check_frame") == "4", "wrong disabled frame for " + kind);
            Click({"air_unit_order", "checkbox", "orders_list", static_cast<int>(row - rows.begin())});
            Require(Flag("military.tactical.open") && Text("military.tactical.kind") == before,
                "disabled row accepted a click: " + kind);
        }
    }

    void ScheduleFlight(const std::vector<std::uint64_t>& flights, const std::string& kind, std::uint32_t target)
    {
        using Value = kernel::MechanismValue;
        CheckFlightOption(kind, FlightOption::Enabled);
        ChooseOrder("air_unit_order", kind);
        Click({"air_unit_order", "day_checkbox"});
        Click({"air_unit_order", "continous_checkbox"});
        Click({"air_unit_order", "hour_up", "air_order_dates", 0});
        const auto* draft = gui_.Model().PublishedValue("air.orders.draft", "request");
        const auto* player = gui_.Model().PublishedValue("session.player");
        Require(draft && player && Flag("air.orders.continuous", false) && Text("air.orders.draft.quick") == "0"
            && Text("air.orders.draft.supported") == "1" && Text("air.orders.draft.end") == Text("air.orders.draft.stop")
            && Text("military.service.ready") == "1" && Text("air.orders.priority") == "1" && Text("air.orders.stance") == "1"
            && Data().ResolveNumber("air.orders.draft.start") == Data().ResolveNumber("air.orders.clock.now") + 1,
            "air schedule not ready: " + kind);
        const auto request = std::get<Value::Object>(draft->data);
        const auto actor = std::get<kernel::MechanismReference>(player->data).value;
        Require(std::get<std::string>(request.at("kind").data) == kind && std::get<std::int64_t>(request.at("province").data) == target
            && std::get<std::int64_t>(request.at("period").data) == 0 && std::get<std::int64_t>(request.at("stance").data) == 1
            && !request.count("priority"), "air window sent the wrong request or forwarded display-only priority");
        Click({"air_unit_order", "accept"});
        Require(!Flag("military.tactical.open") && Text("air.orders.execution.kind") == kind
            && Text("air.orders.execution.state") == "before_start", "air order did not enter before_start: " + kind);
        for (const auto flight : flights)
        {
            const auto& plan = MilitaryState<Value::Object>(flight, "dillen.force.sea_air_mission", "air_plan");
            for (const auto* key : {"kind", "province", "shape", "radius", "angle", "width", "start", "end", "period", "stance"})
                Require(plan.at(key) == request.at(key), kind + " changed " + key + " on flight " + std::to_string(flight));
            const auto& targets = std::get<Value::List>(plan.at("targets").data);
            Require(targets.size() == 1 && MilitaryState<std::int64_t>(std::get<kernel::MechanismReference>(targets.front().data).value,
                "dillen.map.geography", "source_id") == target && std::get<kernel::MechanismReference>(plan.at("issuer").data).value == actor
                && std::get<std::int64_t>(plan.at("priority").data) == 0
                && MilitaryState<std::string>(flight, "dillen.force.sea_air_mission", "air_state") == "before_start",
                "wrong issuer, area or schedule on flight " + std::to_string(flight));
        }
        std::cout << "desktop session: JAP " << kind << " -> " << target << " flights=" << flights.size() << std::endl;
        if (flights.size() > 1) Click({"multi_unitpanel", "close_multiunit"});
        else Click({"single_unitpanel", "remove_unit_from_selection_button"});
    }

    CarrierOrders CheckCarrierDeparture()
    {
        stage_ = "1936 JAP carrier air groups";
        openingTick_ = Tick();
        const auto* player = gui_.Model().PublishedValue("session.player");
        Require(player && SnapshotDay() == "1936.1.1" && Text("session.player_tag") == "JAP" && Flag("app.paused"),
            "carrier smoke requires paused 1936.1.1 JAP");
        const auto actor = std::get<kernel::MechanismReference>(player->data).value;
        if (SmokeOption("DILLEN_SMOKE_EMBARK")) CheckTokyoEmbarkation({actor});
        CarrierOrders result;
        std::uint64_t dutyFleet = 0;
        for (const auto& row : MilitaryRows("outliner.units").items)
        {
            if (MilitaryField(row, "unit_kind") != "navy" || MilitaryField(row, "oob_province") != "5315"
                || MilitaryField(row, "branches") != "3") continue;
            if (MilitaryField(row, "pieces") == "1") result.fleet = row.id;
            if (MilitaryField(row, "pieces") == "2") dutyFleet = row.id;
        }
        Require(result.fleet && dutyFleet, "missing Tokyo single-carrier groups with three embarked flights");
        const auto selectFlight = [&](std::uint64_t fleet, std::size_t remaining) {
            SelectOrderMarkers({fleet});
            const auto& children = MilitaryRows("military.loaded").items;
            Require(children.size() == remaining && Text("military.hold.air_count") == std::to_string(remaining)
                && Text("military.hold.land_count") == "0", "wrong embarked flight count on " + std::to_string(fleet)
                + ": " + std::to_string(children.size()) + "/" + Text("military.hold.air_count"));
            const auto flight = children.front().id;
            std::vector<std::uint64_t> aircraft;
            for (const auto& child : children)
            {
                Require(MilitaryField(child, "air_group") == "1" && !MilitaryField(child, "unit_type").empty()
                    && child.Find("strength_share") && child.Find("org_share"), "missing passenger data for embarked air group");
                aircraft.push_back(child.id);
            }
            if (fleet == result.fleet)
            {
                const auto& ships = MilitaryRows("military.subunits").items;
                Require(ships.size() == 1 && MilitaryField(ships.front(), "unit_type") == "carrier", "expected one Tokyo carrier");
                result.deck = ships.front().id;
            }
            Click({"single_unitpanel", "select_air"});
            Require(Text("military.selected") == std::to_string(flight) && Flag("military.multi") == (remaining > 1),
                "fleet did not select embarked aircraft");
            if (remaining > 1)
            {
                const auto& selected = MilitaryRows("military.selection").items;
                Require(selected.size() == remaining, "aircraft selection size mismatch");
                for (std::size_t index = 0; index < remaining; ++index)
                    Require(selected[index].id == aircraft[index] && MilitaryField(selected[index], "kind") == "air"
                        && MilitaryField(selected[index], "draw") == "0", "aircraft selection lost deck order or exposed a marker: "
                        + std::to_string(selected[index].id) + "/" + std::to_string(aircraft[index])
                        + " " + MilitaryField(selected[index], "kind") + " draw=" + MilitaryField(selected[index], "draw"));
            }
            SelectOrderMarkers({fleet});
            Click({"single_unitpanel", "select", "military.loaded", 0});
            Require(Text("map.focus_source_id") == "5315" && Text("military.selected") == std::to_string(flight) && Text("military.detail.kind") == "air"
                && Text("military.location") == "5315" && MilitaryRows("military.subunits").size() == 1
                && !Data().FindStableListItem("military.counters", flight), "expected an embarked air group, not a map counter");
            OpenFlightOrders(5315, 1);
            CheckFlightOption("carrier_protection", FlightOption::Enabled);
            return flight;
        };
        for (std::size_t remaining = 3; remaining > 0; --remaining)
        {
            const auto flight = selectFlight(result.fleet, remaining);
            if (remaining == 3) CheckFlightOption("rebase_carrier", FlightOption::Disabled);
            const auto title = Text("military.tactical.title");
            const auto& bindings = MapOrderBindings();
            Require(gui_.Model().Evaluate(bindings.at("secondary_when"), Data())
                && gui_.Model().Evaluate(bindings.at("secondary_retarget_when"), Data())
                && !gui_.Model().Evaluate(bindings.at("secondary_relative_when"), Data()), "point retarget blocked");
            gui_.SetSelectedSource(5346);
            gui_.Action(bindings.at("secondary_retarget_action"));
            Frame();
            Require(Text("military.tactical.title") == title && Text("military.tactical.province") == "5346"
                && Text("air.orders.draft.province") == "5346", "Nagoya retarget changed the opening title or kept Tokyo");
            CheckFlightOption("carrier_protection", FlightOption::Absent);
            CheckFlightOption("rebase_carrier", FlightOption::Absent);
            CheckFlightOption("rebase", FlightOption::Enabled);
            ChooseOrder("air_unit_order", "rebase");
            Require(Text("air.orders.draft.quick") == "1", "opening rebase should use the direct command");
            Click({"air_unit_order", "accept"});
            Require(!Flag("military.tactical.open") && Text("military.detail.order") == "moving"
                && Text("military.detail.mission") == "air_rebase" && Text("military.destination") == "5346"
                && Data().FindStableListItem("military.counters", flight)
                && MilitaryState<kernel::MechanismReference>(flight, "dillen.force.movement", "actor").value == actor
                && MilitaryState<std::string>(flight, "dillen.force.transport", "mission") == "air_rebase",
                "carrier flight did not leave its deck for Nagoya: " + std::to_string(flight));
            result.flights.push_back(flight);
            Click({"single_unitpanel", "remove_unit_from_selection_button"});
        }
        const auto duty = selectFlight(dutyFleet, 3);
        const auto original = MilitaryState<kernel::MechanismValue::Object>(duty, "dillen.force.sea_air_mission", "air_plan");
        ChooseOrder("air_unit_order", "carrier_protection");
        Click({"air_unit_order", "increase_stance_button"});
        Click({"air_unit_order", "increase_priority_button"});
        Click({"air_unit_order", "night_checkbox"});
        Require(Text("air.orders.draft.period") == "1", "carrier duty ignored night selection");
        Click({"air_unit_order", "cancel"});
        Require(!Flag("military.tactical.open")
            && MilitaryState<kernel::MechanismValue::Object>(duty, "dillen.force.sea_air_mission", "air_plan") == original,
            "cancel issued carrier duty");
        OpenFlightOrders(5315, 1);
        ScheduleFlight({duty}, "carrier_protection", 5315);
        std::vector<std::uint64_t> bombers;
        for (const auto& row : MilitaryRows("military.counters").items)
            if (MilitaryField(row, "kind") == "air" && MilitaryField(row, "source_id") == "5315"
                && MilitaryField(row, "unit_type") == "tactical_bomber") bombers.push_back(row.id);
        Require(bombers.size() == 2, "expected both Tokyo tactical bomber groups");
        SelectOrderMarkers(bombers);
        OpenFlightOrders(5315, bombers.size());
        CheckFlightOption("carrier_protection", FlightOption::Absent);
        CheckFlightOption("rebase_carrier", FlightOption::Disabled);
        Click({"air_unit_order", "cancel"});
        OpenFlightOrders(5346, bombers.size());
        ScheduleFlight(bombers, "rebase", 5346);
        CheckTokyoFleetGroup();
        openingTick_.reset();
        return result;
    }

    void CheckCarrierReturn(const CarrierOrders& carrier)
    {
        stage_ = "return Nagoya flights to the evacuated Tokyo carrier";
        openingTick_ = Tick();
        for (const auto flight : carrier.flights)
        {
            const auto* row = Data().FindStableListItem("military.counters", flight);
            Require(row && MilitaryField(*row, "source_id") == "5346", "flight did not reach Nagoya: " + std::to_string(flight));
        }
        for (const auto& group : {std::vector<std::uint64_t>{carrier.flights.at(0)},
                                 std::vector<std::uint64_t>{carrier.flights.at(1), carrier.flights.at(2)}})
        {
            SelectOrderMarkers(group);
            OpenFlightOrders(5315, group.size());
            CheckFlightOption("carrier_protection", FlightOption::Absent);
            ScheduleFlight(group, "rebase_carrier", 5315);
            for (const auto flight : group)
            {
                const auto& station = MilitaryState<kernel::MechanismValue::Object>(flight, "dillen.force.sea_air_mission", "station");
                Require(std::get<kernel::MechanismReference>(station.at("fleet").data).value == carrier.fleet
                    && std::get<kernel::MechanismReference>(station.at("deck").data).value == carrier.deck,
                    "carrier rebase did not reserve the evacuated deck for " + std::to_string(flight));
            }
        }
        openingTick_.reset();
    }

    void CheckOrdersPanel(const std::string& division)
    {
        const auto field = [](const auto& row, std::string_view key) {
            const auto* value = row.Find(key);
            return value ? presentation::gui::GuiDataValueToText(*value) : std::string{};
        };
        const auto select = [&](const std::string& unit) {
            gui_.Model().Data().Set("military.selected", unit);
            gui_.Invalidate();
            gui_.Action("map.select_unit");
            Frame();
        };
        stage_ = "check localized outliner and command tree";
        const auto* outliner = Data().FindList("outliner_list");
        int tooltips = 0;
        if (outliner) for (const auto& row : outliner->items)
        {
            if (field(row, "row_type") != "unit") continue;
            const auto tip = field(row, "ol.tip");
            const auto province = field(row, "ol.province");
            const auto commander = field(row, "ol.command");
            Require(!province.empty() && !commander.empty() && tip.find(province) != std::string::npos
                && tip.find(commander) != std::string::npos && tip.find('$') == std::string::npos,
                "outliner missing localized position or commander: " + tip);
            ++tooltips;
        }
        Require(tooltips > 0, "missing outliner units");
        select(division);
        CheckCommandLayout(0);
        Click({"single_unitpanel", "oob_button"});
        Require(Flag("military.oob.open"), "command tree did not open");
        CheckCommandLayout(373);
        Require(Visible({"oobbrowser", "listboxSliderButton"}), "command tree missing native scrollbar");
        int pixelX = 0, pixelY = 0;
        Require(gui_.Frontend().Locate("oobbrowser", "drag_button", "military.oob.tree", 0, pixelX, pixelY),
                "command tree first row not visible");
        std::uint32_t consumed = 0;
        gui_.Pointer(pixelX, pixelY, 0, -4, consumed);
        Frame();
        Require(consumed && !Visible({"oobbrowser", "drag_button", "military.oob.tree", 0}),
                "command tree did not scroll");
        Click({"oobbrowser", "collapse_button"});
        Click({"oobbrowser", "focus_button"});
        const auto* tree = Data().FindList("military.oob.tree");
        int selected = -1;
        if (tree) for (std::size_t index = 0; index < tree->size(); ++index)
            if (std::to_string(tree->items[index].id) == division) selected = static_cast<int>(index);
        Require(selected >= 0 && Visible({"oobbrowser", "drag_button", "military.oob.tree", selected}),
                "command tree did not reveal the selected formation");
        Click({"oobbrowser", "split_button"});
        Click({"oobbrowser", "match_views_button"});
        Require(Flag("military.oob.split") && Visible({"oobbrowser", "drag_button", "military.oob.peer", selected})
                && Visible({"oobbrowser", "drag_button", "military.oob.tree", selected}),
                "split command tree clipped one of the selected formation rows to the other window");
        Click({"oobbrowser", "drag_button", "military.oob.peer", selected});
        Require(Text("military.selected") == division, "split command tree selected a different formation");
        Click({"oobbrowser", "split_button"});
        Click({"single_unitpanel", "oob_button"});
        Click({"single_unitpanel", "leader_photo"});
        const auto* roster = Data().FindList("leaderlist");
        std::string assigned;
        if (roster) for (std::size_t index = 0; index < roster->size(); ++index)
        {
            const auto& row = roster->items[index];
            const auto* available = row.Find("can_assign");
            const auto* active = row.Find("assigned");
            const Control control{"leader_selection_panel", "leader_name", "leaderlist", static_cast<int>(index)};
            if (!available || !presentation::gui::GuiDataValueToBool(*available)
                || (active && presentation::gui::GuiDataValueToBool(*active)) || !Visible(control)) continue;
            assigned = field(row, "name");
            Click(control);
            break;
        }
        Require(!assigned.empty() && Text("military.commander") == assigned, "could not assign visible eligible commander: " + assigned);
        const auto* parents = Data().FindList("military.parents");
        Require(parents && !parents->empty(), "command chain lost after appointment");
        Click({"single_unitpanel", "unit", "military.parents", static_cast<int>(parents->size() - 1)});
        const auto* children = Data().FindList("military.direct");
        bool found = false;
        if (children) for (const auto& row : children->items)
        {
            if (std::to_string(row.id) != division) continue;
            const auto orders = field(row, "child_orders");
            const auto label = field(row, "child_label");
            Require(label.find(assigned) != std::string::npos && !orders.empty() && orders.find(assigned) == std::string::npos,
                    "subordinate commander and order fields: " + label + " / " + orders);
            found = true;
        }
        Require(found, "missing appointed division in parent panel");
        CheckCommandLayout(0);
        if (children->size() >= 6)
        {
            Require(gui_.Frontend().Locate("single_unitpanel", "listboxSliderButton", "", -1, pixelX, pixelY),
                    "subordinates missing native scrollbar");
            gui_.Pointer(pixelX, pixelY, 0, -1, consumed);
            Frame();
            Require(consumed && !Visible({"single_unitpanel", "select", "military.direct", 0})
                    && Visible({"single_unitpanel", "select", "military.direct", 5}), "subordinates did not scroll by a full row");
            gui_.Pointer(pixelX, pixelY, 0, 1, consumed);
            Frame();
            Require(consumed && Visible({"single_unitpanel", "select", "military.direct", 0}), "subordinate scrollbar did not return");
        }
        Click({"single_unitpanel", "select_all_childunits"});
        Require(Text("military.select_branch") == Text("military.selected"), "child ribbon selected the wrong command");
        gui_.Model().Data().Set("military.select_branch", std::string("0"));
        std::cout << "desktop session: command tree row=" << selected << " localized tooltips=" << tooltips
                  << " subordinate commander=" << assigned << std::endl;
        Click({"single_unitpanel", "remove_unit_from_selection_button"});
        stage_ = "air panel inputs";
        std::string air;
        const auto* formations = Data().FindList("outliner.units");
        if (formations) for (const auto& row : formations->items)
        {
            if (field(row, "unit_kind") != "air") continue;
            air = std::to_string(row.id);
            break;
        }
        Require(!air.empty(), "missing opening air unit");
        select(air);
        CheckSubunitDetails(air);
        const bool commitAir = SmokeOption("DILLEN_SMOKE_AIR_COMMIT");
        const auto initialPlan = commitAir
            ? MilitaryState<kernel::MechanismValue::Object>(std::stoull(air), "dillen.force.sea_air_mission", "air_plan")
            : kernel::MechanismValue::Object{};
        gui_.SetSelectedSource(5494);
        gui_.Action("military.tactical.open");
        Frame();
        Require(Flag("military.tactical.open") && Flag("air.orders.draft.available"), "air order did not open");
        gui_.SetSelectedSource(5539);
        gui_.Action("air.orders.retarget");
        Frame();
        Require(Text("military.tactical.province") == "5539" && Flag("military.tactical.open"),
                "point target did not move to the second click");
        Click({"air_unit_order", "cone_target_button"});
        Click({"air_unit_order", "increase_priority_button"});
        Require(Text("air.orders.shape") == "cone", "wrong air area");
        gui_.Model().Data().Set("air.orders.cursor_distance", std::int64_t{4000});
        gui_.Model().Data().Set("air.orders.cursor_bearing", std::int64_t{90000});
        gui_.Invalidate();
        Frame();
        Require(Data().ResolveNumber("air.orders.draft.radius") == 16 && Data().ResolveNumber("air.orders.draft.angle") == 90
            && Data().ResolveNumber("air.orders.draft.slider_radius") == 0, "relative target changed the slider or was ignored");
        const auto radius = Text("air.orders.range");
        DragSlider({"air_unit_order", "range_SliderButton"}, {"air_unit_order", "range_TrackButton"});
        Require(radius != Text("air.orders.range"), "air range did not change");
        Click({"air_unit_order", "increase_stance_button"});
        Click({"air_unit_order", "night_checkbox"});
        Click({"air_unit_order", "night_checkbox"});
        Require(!Flag("air.orders.period_checked") && Text("air.orders.period") == "1", "clearing a tick changed mission hours");
        Click({"air_unit_order", "night_checkbox"});
        Click({"air_unit_order", "continous_checkbox"});
        Require(Text("air.orders.period") == "1" && Text("air.orders.stance") == "1"
            && !Flag("air.orders.continuous"), "air schedule controls did not change");
        const auto start = Data().ResolveNumber("air.orders.draft.start");
        Click({"air_unit_order", "hour_up", "air_order_dates", 0});
        Require(Data().ResolveNumber("air.orders.draft.start") == start + 1, "air schedule did not advance");
        if (commitAir) MoveAndCancelOrderWindow("air_unit_order");
        else Click({"air_unit_order", "cancel"});
        Require(!Flag("military.tactical.open"), "air cancel left the order open");
        if (commitAir)
        {
            const auto unit = std::stoull(air);
            Require(Flag("air.orders.execution.available") && MilitaryRows("air.orders.picks").empty()
                && MilitaryState<kernel::MechanismValue::Object>(unit, "dillen.force.sea_air_mission", "air_plan") == initialPlan,
                "B08 cancel submitted a mission or left an active brush");
            gui_.SetSelectedSource(5494);
            gui_.Action("military.tactical.open");
            Frame();
            Require(Text("air.orders.shape") == "cone" && Text("air.orders.stance") == "1"
                && Text("air.orders.priority") == "1" && Flag("air.orders.continuous") && Text("air.orders.period") == "2",
                "air window did not preserve session settings or reset the schedule");
            const auto* missions = Data().FindList("military.tactical.rows");
            Require(missions && !missions->empty(), "air mission list is empty");
            std::string kind, alternate;
            for (std::size_t index = 0; index < missions->size(); ++index)
            {
                const auto& row = missions->items[index];
                std::cout << "desktop session: air option=" << field(row, "kind") << " enabled=" << field(row, "enabled") << std::endl;
                if (field(row, "enabled") != "1") continue;
                const auto candidate = field(row, "kind");
                if (candidate == "air_intercept" || candidate == "air_superiority")
                {
                    if (kind.empty()) kind = candidate;
                    else if (candidate != kind) alternate = candidate;
                }
                else if (alternate.empty() && candidate != "paradrop") alternate = candidate;
            }
            Require(!kind.empty() && !alternate.empty(), "need an enabled area mission and a second mission for switching");
            ChooseOrder("air_unit_order", kind);
            CheckAirArea(kind, alternate);
            CheckAirSliders();
            Click({"air_unit_order", "circle_target_button"});
            DragSlider({"air_unit_order", "range_SliderButton"}, {"air_unit_order", "range_TrackButton"});
            Require(Text("air.orders.draft.shape") == "circle" && Data().ResolveNumber("air.orders.draft.radius") > 0
                && Text("air.orders.draft.radius") == Text("air.orders.draft.slider_radius"), "circle radius ignored range slider");
            Click({"air_unit_order", "night_checkbox"});
            Click({"air_unit_order", "increase_stance_button"});
            Click({"air_unit_order", "continous_checkbox"});
            Click({"air_unit_order", "hour_up", "air_order_dates", 0});
            Require(Data().ResolveNumber("air.orders.draft.supported") == 1
                && Data().ResolveNumber("military.service.ready") == 1, "legal air schedule not ready");
            const auto scheduled = Text("air.orders.draft.start");
            const auto end = Text("air.orders.draft.end");
            const auto* draft = gui_.Model().PublishedValue("air.orders.draft", "request");
            Require(draft != nullptr, "B08 no current request before accept");
            const auto request = std::get<kernel::MechanismValue::Object>(draft->data);
            Click({"air_unit_order", "accept"});
            std::cout << "desktop session: air schedule state=" << Text("air.orders.execution.state")
                      << " targets=" << Text("air.orders.execution.targets") << " kind=" << Text("air.orders.execution.kind") << std::endl;
            Require(!Flag("military.tactical.open") && Text("air.orders.execution.state") == "before_start"
                && Text("air.orders.execution.kind") == kind && Text("air.orders.execution.period") == "1"
                && Text("air.orders.execution.stance") == "2" && Text("air.orders.execution.start") == scheduled
                && Text("air.orders.execution.end") == end && Data().ResolveNumber("air.orders.execution.targets") > 1,
                "accepted schedule not persisted");
            CheckAirCommit(unit, request);
        }
        Click({"single_unitpanel", "remove_unit_from_selection_button"});
        std::cout << "desktop session: air controls and cancel passed" << std::endl;
    }

    void CheckSubunitDetails(const std::string& formation)
    {
        const auto count = MilitaryRows("military.brigades").size();
        Require(count > 0, "missing native subunit rows");
        for (std::size_t index = 0; index < std::min<std::size_t>(count, 2); ++index)
        {
            const auto& item = MilitaryRows("military.brigades").items.at(index);
            const auto selected = std::to_string(item.id);
            const auto tip = MilitaryField(item, "readiness_text");
            const auto kit = MilitaryField(item, "equipment");
            const auto title = MilitaryField(item, "card_title");
            const auto level = MilitaryField(item, "model_level");
            const auto kind = MilitaryField(item, "kind");
            Require(!level.empty() && level.find_first_not_of("IVXLCDM") == std::string::npos
                && Visible({"single_unitpanel", "subunit_level", "military.brigades", static_cast<int>(index)})
                && Visible({"single_unitpanel", "counter_size", "military.brigades", static_cast<int>(index)}),
                "subunit level or echelon graphic missing for " + kind + " " + selected);
            Require(!title.empty() && !kit.empty() && tip.find(kit) != std::string::npos
                && MilitaryField(item, "echelon") != "0", "subunit identity or equipment missing for " + selected);
            for (const auto* key : {"strength_line", "org_line", "exp_line"})
            {
                const auto line = MilitaryField(item, key);
                Require(!line.empty() && tip.find(line) != std::string::npos, "incomplete readiness: " + std::string(key));
            }
            const Control row{"single_unitpanel", "select", "military.brigades", static_cast<int>(index)};
            Hover(row);
            Until("subunit equipment tooltip", [&] { return gui_.Frontend().TooltipText() == tip; });
            Click(row);
            Until("brigade view and statistics", [&] {
                return !Busy() && Text("military.card.selected") == selected && Visible({"brigade_view", "close"});
            });
            const auto& details = MilitaryRows("military.card.rows").items;
            Require(Text("military.selected") == formation && Text("military.card.name") == title
                && Text("military.card.tip") == tip && !Text("military.card.label").empty() && !details.empty(),
                "native subunit popup mismatched the inspected row");
            Require(Visible({"brigade_view", "label", "military.card.rows", 0}),
                "new subunit card inherited an old scroll position");
            std::size_t statistics = 0, models = 0;
            for (const auto& detail : details)
            {
                Require(MilitaryField(detail, "unit") == selected, "subunit detail leaked from another row");
                if (detail.Find("technology")) ++models;
                else if (detail.Find("reading")) ++statistics;
            }
            Require(statistics > 0 && models > 0, "subunit card missing statistics or technology");
            std::cout << "desktop session: brigade_view kind=" << kind << " level=" << level << " unit=" << selected << " statistics=" << statistics
                      << " equipment=" << models << " tooltip=" << tip.size() << std::endl;
            if (index == 0 && details.size() > 25)
            {
                int pixelX = 0, pixelY = 0;
                Require(gui_.Frontend().Locate("brigade_view", "label", "military.card.rows", 1, pixelX, pixelY),
                    "no visible brigade statistics");
                Require(Visible({"brigade_view", "listboxSliderButton"}), "missing native subunit scrollbar");
                std::uint32_t consumed = 0;
                gui_.Pointer(pixelX, pixelY, 0, -4, consumed);
                Frame();
                Require(consumed && !Visible({"brigade_view", "label", "military.card.rows", 0}),
                    "subunit details did not scroll: consumed=" + std::to_string(consumed)
                    + " at " + std::to_string(pixelX) + "," + std::to_string(pixelY));
            }
            Click({"brigade_view", "close"});
            Require(!Visible({"brigade_view", "close"}) && Visible(row) && Text("military.selected") == formation
                && Text("military.card.selected") == "0", "subunit close lost selection");
        }
    }

    void CheckFormationOrders()
    {
        stage_ = "open formation and verify command chain";
        const auto* counters = Data().FindList("military.counters");
        Require(counters && !counters->empty(), "no map counters in the selected country");
        const auto* contacts = Data().FindList("military.contacts");
        const auto* roster = Data().FindList("military.roster");
        Require(contacts && roster, "military intelligence projection is missing");
        for (const auto& contact : contacts->items)
        {
            const auto* tag = std::get_if<std::string>(contact.Find("tag"));
            Require(tag && std::find(activeCountries_.begin(), activeCountries_.end(), *tag) != activeCountries_.end(),
                "foreign intelligence exposed an inactive country");
            Require(!contact.Find("name") && !contact.Find("subunits") && !contact.Find("status")
                && std::none_of(roster->items.begin(), roster->items.end(), [&](const auto& row) { return row.id == contact.id; }),
                "foreign intelligence exposed private orders or command access");
        }
        const auto* markers = Data().FindList("military.counter_markers");
        const auto* foreignMarkers = Data().FindList("military.contact_markers");
        Require(markers && markers->size() == counters->size()
            && foreignMarkers && foreignMarkers->size() == contacts->size(), "incomplete map counter projections");
        std::size_t scored = 0;
        for (const auto& marker : markers->items)
        {
            const auto* attack = std::get_if<std::int64_t>(marker.Find("attack"));
            const auto* defence = std::get_if<std::int64_t>(marker.Find("defence"));
            if (!attack && !defence) continue;
            Require(attack && defence && *attack >= 0 && *attack <= 9 && *defence >= 0 && *defence <= 9,
                "incomplete or out of range combat figures");
            ++scored;
        }
        Require(scored > 0, "missing combat figures on every own map counter");
        for (const auto& marker : foreignMarkers->items)
        {
            const auto* intel = std::get_if<std::int64_t>(marker.Find("intel"));
            Require(intel && *intel >= 2, "foreign marker lacks a visible intelligence contact");
            Require(*intel >= 5 || !marker.Find("commander_name"), "foreign marker disclosed the commander");
            Require(*intel >= 7 || (!marker.Find("attack") && !marker.Find("defence")),
                "foreign marker disclosed combat figures");
        }
        std::cout << "desktop session: read-only contacts=" << contacts->size() << " scored=" << scored << std::endl;
        std::string division;
        const auto count = counters->size();
        for (const auto& row : counters->items)
        {
            const auto* kind = row.Find("kind");
            const auto* location = row.Find("source_id");
            if (kind && location && presentation::gui::GuiDataValueToText(*kind) == "division"
                && presentation::gui::GuiDataValueToText(*location) == "5494")
            {
                division = std::to_string(row.id);
                break;
            }
        }
        Require(!division.empty(), "missing opening division at Nanjing");
        gui_.Model().Data().Set("military.selected", division);
        gui_.Invalidate();
        gui_.Action("map.select_unit");
        Frame();
        const auto* brigades = Data().FindList("military.subunits");
        const auto* parents = Data().FindList("military.parents");
        const auto* measures = Data().FindList("military.panel_measures");
        std::cout << "desktop session: counters=" << count << " division=" << division
                  << " position=" << Text("military.location") << " parents=" << (parents ? parents->size() : 0)
                  << " strength=" << Text("military.unit_strength_meter") << " organisation=" << Text("military.unit_org_meter")
                  << " measures=" << (measures ? measures->size() : 0)
                  << " brigades=" << (brigades ? brigades->size() : 0) << std::endl;
        Require(Flag("military.unit.available") && Text("military.location") == "5494" && brigades && !brigades->empty()
                && parents && !parents->empty(), "command chain and location were not projected for the selected division");
        Require(!Text("military.unit_strength_meter").empty() && !Text("military.unit_org_meter").empty()
            && measures && measures->size() == brigades->size(), "missing selected division or subunit meters");
        if (SmokeOption("DILLEN_SMOKE_ORDERS"))
        {
            const auto headquarters = std::to_string(parents->items.front().id);
            CheckCommandAggression(headquarters, division);
            CheckLandSchedule(std::stoull(division));
        }
        CheckSubunitDetails(division);
        stage_ = "move selected formation and stop";
        gui_.SetSelectedSource(5539);
        gui_.Action("military.move");
        Frame();
        const auto* route = Data().FindList("military.route");
        std::cout << "desktop session: order=" << Text("military.detail.order") << " waypoints="
                  << (route ? route->size() : 0) << " speed=" << Text("military.detail.speed") << std::endl;
        Require(Text("military.detail.order") == "moving" && route && !route->empty(), "formation order did not produce a route");
        CheckPathStyle(division, "0");
        Click({"single_unitpanel", "cancel_order_button"});
        Require(Text("military.detail.order") != "moving", "stop did not clear the movement order");
        Click({"single_unitpanel", "remove_unit_from_selection_button"});
        Require(Text("military.selected") == "0" && !Flag("military.unit.available"), "stale formation after deselection");
        if (SmokeOption("DILLEN_SMOKE_ORDERS") || SmokeOption("DILLEN_SMOKE_AIR_COMMIT")) CheckOrdersPanel(division);
    }

    void CheckCommandAggression(const std::string& headquarters, const std::string& division)
    {
        stage_ = "assign tactical aggression to a command headquarters";
        const Control toggle{"single_unitpanel", "aggression_checkbox"};
        const Control thumb{"single_unitpanel", "aggro_SliderButton"};
        const Control track{"single_unitpanel", "aggro_TrackButton"};
        const auto selectUnit = [&](const std::string& id) {
            gui_.Model().Data().Set("military.selected", id);
            gui_.Invalidate();
            gui_.Action("map.select_unit");
            Frame();
        };
        Require(!Flag("military.aggression.available") && !Visible(toggle), "division exposed a headquarters order");
        selectUnit(headquarters);
        Require(Flag("military.aggression.available") && Visible(toggle), "command headquarters did not expose tactical aggression");
        if (!Flag("military.aggression.own")) Click(toggle);
        Require(Flag("military.aggression.own"), "headquarters did not take ownership of tactical aggression");
        const auto level = [&] { return Data().ResolveNumber("military.aggression.level"); };
        const auto initial = level();
        const bool increase = initial <= 0;
        Click({"single_unitpanel", increase ? "ds_downButton" : "ds_upButton"});
        const auto adjusted = level();
        Require(adjusted == initial + (increase ? 10 : -10), "aggression step did not update the headquarters");
        const bool right = DragSlider(thumb, track, adjusted > 0 ? -24 : 24);
        const auto dragged = level();
        Require(right ? dragged > adjusted : dragged < adjusted, "aggression slider did not commit its drag");
        selectUnit(division);
        selectUnit(headquarters);
        Require(Flag("military.aggression.own") && level() == dragged, "headquarters lost its committed aggression");
        Click(toggle);
        Require(Flag("military.aggression.own", false), "headquarters failed to resume inherited aggression");
        selectUnit(division);
        Require(!Flag("military.aggression.available") && !Visible(toggle), "headquarters controls leaked to division");
        std::cout << "desktop session: command aggression level=" << initial << " step=" << adjusted
                  << " drag=" << dragged << " inherited after toggle" << std::endl;
    }

    void CheckIncomingMail()
    {
        stage_ = "open and answer an incoming diplomatic proposal";
        const auto* player = gui_.Model().PublishedValue("session.player");
        Require(player && Data().ResolveNumber("notices.bar.count") == 0, "unexpected opening diplomatic inbox");
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, mailSender_, {}};
        arguments.roles.emplace_back(std::vector<kernel::MechanismReference>{
            std::get<kernel::MechanismReference>(player->data)});
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 5000000;
        const auto result = declared_.Session()->Runtime().ApplyContextProgram(
            kernel::StableContextProgramId("dillen.diplomacy.offer::request_access"), std::nullopt, arguments, Tick(), policy);
        Require(static_cast<bool>(result), "incoming access proposal was not committed");
        gui_.Invalidate();
        Frame();
        Require(Data().ResolveNumber("notices.bar.count") == 1, "incoming proposal not in the notification bar");
        Click({"diplomessageicons_window", "diplomessageicon_button", "notices.bar", 0});
        Until("open diplomatic receipt", [&] {
            return !Busy() && Flag("notices.current.available") && Visible({"DefaultDialog", "DeclineButton"});
        });
        Require(!Text("notice.dialog.title").empty() && !Text("notice.dialog.body").empty(),
            "diplomatic receipt has no localised title or body");
        Click({"DefaultDialog", "DeclineButton"});
        Until("consume diplomatic receipt", [&] {
            return !Busy() && Flag("notices.current.available", false) && Data().ResolveNumber("notices.bar.count") == 0;
        });
        std::cout << "desktop session: incoming request_access notices=0->1->0 rejected" << std::endl;
    }

    void CheckTheatreBalance()
    {
        stage_ = "verify force comparison and theatre status frames";
        using Value = kernel::MechanismValue;
        auto& world = *declared_.Session();
        auto& runtime = world.Runtime();
        const auto* player = gui_.Model().PublishedValue("session.player");
        const auto* selected = gui_.Model().PublishedValue("theatre.default_reference");
        Require(player && selected, "theatre balance needs a player and selected HQ");
        const auto country = std::get<kernel::MechanismReference>(player->data);
        const auto headquarters = std::get<kernel::MechanismReference>(selected->data);
        const kernel::EntityId actor{headquarters.value};
        const auto schema = kernel::StableComponentTypeId("dillen.force.node");
        const auto slot = world.Catalog().ResolveComponentFieldSlot(schema, 1, "values");
        Require(slot.has_value(), "no theatre state slot");
        const auto* state = runtime.Query().Components().FindField(actor, schema, *slot);
        Require(state != nullptr, "no selected HQ state");
        kernel::WorldTransaction restore;
        restore.commands.push_back(kernel::WorldCommand::SetComponentField(actor, schema, *slot, *state));
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 5000000;
        const auto check = [&](std::int64_t ours, std::int64_t theirs, int frame) {
            runtime::SemanticEffectArguments arguments;
            arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                kernel::StableEntityTypeId("dillen.country").value, country.value, {}};
            arguments.inputs = {{"request", Value(Value::Object{
                {"headquarters", Value(headquarters)}, {"our_power", Value(ours)}, {"their_power", Value(theirs)}
            })}};
            const auto outcome = runtime.ApplyContextProgram(kernel::StableContextProgramId("dillen.assembly.theatre::set_plan"),
                std::nullopt, arguments, Tick(), policy);
            Require(static_cast<bool>(outcome), "theatre rejected a valid force comparison");
            gui_.Invalidate();
            Frame();
            Require(Data().ResolveNumber("theatre.odds.frame") == frame, "incorrect theatre odds at " + std::to_string(ours));
            Require(!Text("theatre.power_text").empty() && !Text("theatre.odds_description").empty(),
                "missing localised theatre strength or tooltip");
        };
        check(500, 1000, 3);
        check(501, 1000, 2);
        check(750, 1000, 2);
        check(751, 1000, 1);
        Require(static_cast<bool>(runtime.ApplyImmediate(restore, Tick())), "could not restore the bookmark HQ state");
        gui_.Invalidate();
        Frame();
        std::cout << "desktop session: theatre balance frames=3,2,2,1 tooltip=present" << std::endl;
    }

    void CheckDelegation(std::string_view window, const char* field, int maximum)
    {
        if (!SmokeOption("DILLEN_SMOKE_DELEGATION")) return;
        const auto& session = *declared_.Session();
        const auto kind = kernel::StableEntityTypeId("dillen.country");
        const auto country = kernel::StableEntityId(kernel::StableEntityDefinitionId(kind, "dillen.country.chi"));
        const auto schema = kernel::StableComponentTypeId("dillen.country.ai");
        const auto read = [&](const char* name) {
            const auto slot = session.Catalog().ResolveComponentFieldSlot(schema, 1, name);
            Require(slot.has_value(), std::string("missing automation field: ") + name);
            const auto* value = session.Runtime().Query().Components().FindField(country, schema, *slot);
            Require(value != nullptr, std::string("missing automation component: ") + name);
            return *value;
        };
        const auto selected = [&](const char* name) { return std::get<std::int64_t>(read(name).data); };
        const auto toggle = [&](std::string_view widget, const char* name, int expected) {
            stage_ = std::string("delegation ") + name + "=" + std::to_string(expected);
            Click({window, widget});
            Until(stage_, [&] { return !Busy() && selected(name) == expected; });
        };
        const std::string_view area(field);
        Require(selected(field) == 0, "unexpected opening automation");
        if (area == "diplomacy")
        {
            const auto reviews = read("first_review");
            for (const bool enabled : {true, false})
            {
                Click({window, "trade_automate_checkbox"});
                Until("independent automatic trade", [&] {
                    return !Busy() && std::get<bool>(read("automate_trade").data) == enabled
                        && Data().ResolveNumber("dip.trade_automation.frame") == (enabled ? 2 : 1);
                });
                Require(selected(field) == 0 && read("first_review") == reviews,
                    "trade automation handed over diplomacy or rescheduled the foreign minister");
            }
        }
        if (area == "production")
        {
            toggle("auto_deployment_checkbox", "deployment", 1);
            toggle("auto_deployment_checkbox", "deployment", 0);
            toggle("slider_arrow_left", "sliders", 1);
            toggle("slider_arrow_right", "sliders", 0);
            toggle("slider_arrow_right", "sliders", 3);
            Require(std::get<bool>(read("sliders_requested").data), "slider review was not requested");
        }
        toggle("mode_arrow_left", field, 1);
        const auto reviews = read("first_review");
        const auto& timers = std::get<kernel::MechanismValue::Object>(reviews.data);
        const auto timer = area == "diplomacy" ? "foreign" : area == "technology" ? "research" : field;
        Require(timers.contains(timer), std::string("missing initial review: ") + timer);
        if (area == "production")
            Require(selected("sliders") == 0 && !std::get<bool>(read("sliders_requested").data), "AI takeover kept player sliders");
        for (int level = 2; level <= maximum; ++level)
        {
            toggle("mode_arrow_left", field, level);
            Require(read("first_review") == reviews, "a partial delegation change re-created a minister");
        }
        for (int level = maximum - 1; level >= 0; --level) toggle("mode_arrow_right", field, level);
        std::cout << "desktop session: delegated area=" << field << " states=" << maximum + 1 << " restored=0" << std::endl;
    }

    void TraceWarSelection(std::string_view filter) const
    {
        const auto* selection = gui_.Model().PublishedValue("swm.selection");
        const auto* refs = selection ? std::get_if<kernel::MechanismValue::List>(&selection->data) : nullptr;
        std::cerr << "B16 filter=" << filter << " revision=" << gui_.DataRevision() << " busy=" << Busy()
                  << " refs=" << (refs ? std::to_string(refs->size()) : "absent")
                  << " opponents='" << Text("swm.text_counts.opponents") << "' selected='" << Text("swm.text_counts.selected") << "'\n";
        for (const std::string name : {"listbox_countries", "swm.selected", "swm.capture_marker", "swm.choices.current",
                                       "swm.selection", "swm.text_counts", "swm.countries"})
        {
            const auto* rows = Data().FindList(name);
            std::cerr << "B16 " << name << " available=" << Text(name + ".available") << " status=" << Text(name + ".status")
                      << " rows=" << (rows ? std::to_string(rows->size()) : "absent") << " message=" << Text(name + ".message") << '\n';
        }
    }

    int CheckWarSelection(std::string_view filter, const std::set<std::uint64_t>& enemies)
    {
        const auto ready = [&] {
            if (Busy()) return false;
            const auto* countries = Data().FindList("swm.countries");
            const auto* selection = gui_.Model().PublishedValue("swm.selection");
            const auto* refs = selection ? std::get_if<kernel::MechanismValue::List>(&selection->data) : nullptr;
            if (!countries || !refs) return false;
            const auto expected = filter == "all" ? countries->size() : filter == "present" ? enemies.size()
                : filter == "none" ? 0u : 1u;
            return refs->size() == expected && Text("swm.text_counts.opponents") == std::to_string(countries->size())
                && Text("swm.text_counts.selected") == std::to_string(expected);
        };
        if (!ready())
        {
            TraceWarSelection(filter);
            try { Until("B16 published selection and counts: " + std::string(filter), ready); }
            catch (...) { TraceWarSelection(filter); throw; }
        }
        const auto& rows = MilitaryRows("swm.countries").items;
        const auto* published = gui_.Model().PublishedValue("swm.selection");
        const auto* selected = published ? std::get_if<kernel::MechanismValue::List>(&published->data) : nullptr;
        Require(selected && Text("swm.text_counts.opponents") == std::to_string(rows.size())
            && Text("swm.text_counts.selected") == std::to_string(selected->size()), "B16 stale counts: filter=" + std::string(filter)
                + " rows=" + std::to_string(rows.size()) + " selected=" + Text("swm.text_counts.selected"));
        int japan = -1;
        std::size_t count = 0, current = 0;
        for (const auto& row : rows)
        {
            const auto tag = MilitaryField(row, "swm.tag");
            const bool present = enemies.count(row.id) != 0;
            if (present) ++current;
            const bool chosen = filter == "all" || (filter == "present" && present) || filter == tag;
            const auto matches = std::count_if(selected->begin(), selected->end(), [&](const auto& value) {
                return std::get<kernel::MechanismReference>(value.data).value == row.id;
            });
            Require(tag != "CHI" && tag == MilitaryState<std::string>(row.id, "dillen.country.identity", "source_tag")
                && !MilitaryField(row, "swm.country").empty() && MilitaryField(row, "swm.country") == gui_.Model().Localize(tag)
                && (MilitaryField(row, "swm.present") != "0") == present
                && MilitaryField(row, "swm.selected_frame") == (chosen ? "2" : "1")
                && MilitaryField(row, "swm.selected") == (chosen ? "1" : "0") && matches == (chosen ? 1 : 0),
                "B16 wrong enemy or selection for " + tag + " filter=" + std::string(filter));
            if (chosen) ++count;
            if (tag == "JAP" && present) japan = static_cast<int>(&row - rows.data());
        }
        Require(japan >= 0 && current == enemies.size() && count == selected->size(), "B16 current opponents="
            + std::to_string(current) + "/" + std::to_string(enemies.size()) + " JAP row=" + std::to_string(japan)
            + " selection=" + std::to_string(selected->size()) + "/" + std::to_string(count));
        Require(MilitaryRows("swm.land_period").empty() && MilitaryRows("swm.convoy_period").empty()
            && !Flag("swm.latest_land.available") && !Flag("swm.latest_convoy.available"),
            "B16 unexpected opening records for " + std::string(filter));
        return japan;
    }

    void CheckWarPage(int tab, int duration) const
    {
        Require(Flag("swm.open") && Text("swm.tab_index") == std::to_string(tab)
            && Text("swm.duration_index") == std::to_string(duration), "B16 wrong tab or period");
        int index = 0;
        for (const std::string name : {"naval", "air", "land"})
        {
            const auto period = "duration_" + std::to_string(index + 1);
            Require(Visible({"swm_window", "sub_" + name}) == (tab == index)
                && Text("swm." + name + "_frame") == (tab == index ? "2" : "1")
                && Text("swm." + period + "_frame") == (duration == index ? "1" : "2"),
                "B16 stale page or button frame: " + name + "/" + period);
            ++index;
        }
        for (auto icon : {"comparator_our", "comparator_their", "comparator_ic", "comparator_man"})
            Require(!Visible({"swm_window", icon}), std::string("B16 comparison without a series: ") + icon);
        Require(Text("swm.value.max_top") == "\xe2\x80\x94" && Text("swm.value.max_bottom") == "\xe2\x80\x94"
            && !Flag("swm.cmp_top_known") && !Flag("swm.cmp_bottom_known"), "B16 empty chart invented a value");
    }

    void CheckWarCharts(std::initializer_list<const char*> keys)
    {
        std::vector<std::pair<int, int>> centers;
        gui_.Frontend().VisitCovers([&](auto rect, bool wheelOnly) {
            if (!wheelOnly && rect.width == 154 && rect.height == 88)
                centers.emplace_back(rect.y + rect.height / 2, rect.x + rect.width / 2);
        });
        Require(centers.size() == keys.size(), "B16 unexpected number of native chart targets: " + std::to_string(centers.size()));
        std::sort(centers.begin(), centers.end());
        auto key = keys.begin();
        for (const auto& center : centers)
        {
            const auto source = std::string("SWM_TOOLTIP_") + *key++;
            stage_ = "hover chart " + source;
            Pointer(center.second, center.first, 0);
            CheckPaintedTip(source, source);
        }
    }

    void CheckWarStatistics()
    {
        Hover({"topbar", "swm_open"});
        CheckPaintedTip("SWM_BUTTON_SHOW", "SWM_BUTTON_SHOW");
        if (!Data().FindList("swm.selected") || Flag("swm.selected.available", false)) TraceWarSelection("before open");
        const auto* player = gui_.Model().PublishedValue("session.player");
        Require(player != nullptr, "B16 no current player");
        const kernel::EntityId country{std::get<kernel::MechanismReference>(player->data).value};
        const auto& relations = declared_.Session()->Runtime().Query().Relations();
        const auto attacker = kernel::StableRelationTypeId("dillen.war.attacker");
        const auto defender = kernel::StableRelationTypeId("dillen.war.defender");
        std::set<std::uint64_t> opponents;
        for (auto side : {attacker, defender})
            for (auto membership : relations.Incoming(side, country))
            {
                const auto* war = relations.Find(membership);
                Require(war != nullptr, "B16 missing war membership");
                for (auto enemy : relations.Outgoing(side == attacker ? defender : attacker, war->source))
                {
                    const auto* participant = relations.Find(enemy);
                    Require(participant != nullptr, "B16 missing war participant");
                    opponents.insert(participant->target.value);
                }
            }
        InPanel("war_statistics", "swm_open", "swm_window", [&] {
            CheckWarPage(0, 0);
            CheckWarSelection("present", opponents);
            Click({"swm_window", "select_none"});
            const Control japan{"swm_window", "background_button_present", "listbox_countries", CheckWarSelection("none", opponents)};
            Click(japan);
            CheckWarSelection("JAP", opponents);
            Click(japan);
            CheckWarSelection("none", opponents);
            for (const std::string filter : {"all", "none", "present"})
            {
                Click({"swm_window", "select_" + filter});
                CheckWarSelection(filter, opponents);
            }
            int duration = 0;
            const auto page = [&](int index, const char* button, const char* key) {
                const Control control{"swm_window", button};
                Hover(control);
                CheckPaintedTip(key, key);
                Click(control);
                CheckWarPage(index, duration);
                Click({"swm_window", "duration_" + std::to_string(index + 1)});
                duration = index;
                CheckWarPage(index, duration);
                CheckWarSelection("present", opponents);
            };
            page(1, "tab_air", "SWM_TOOLTIP_TAB_AIR");
            CheckWarCharts({"AIR_OUR_PROVINCE", "AIR_OUR_BOMBERS", "AIR_THEIR_BOMBERS", "AIR_THEIR_PROVINCE"});
            page(2, "tab_land", "SWM_TOOLTIP_TAB_LAND");
            CheckWarCharts({"LAND_IC_US", "LAND_IC_THEM", "LAND_MAN_US", "LAND_MAN_THEM"});
            page(0, "tab_naval", "SWM_TOOLTIP_TAB_NAVAL");
            CheckWarCharts({"NAVAL_OUR_CONVOYS", "NAVAL_OUR_ATTACKERS", "NAVAL_OUR_CARGO",
                            "NAVAL_THEIR_ATTACKERS", "NAVAL_THEIR_CONVOYS", "NAVAL_THEIR_CARGO"});
            Click({"swm_window", "select_none"});
            Click({"swm_window", "tab_land"});
            Click({"swm_window", "duration_3"});
            CheckWarSelection("none", opponents);
        });
        Require(Flag("swm.open", false), "B16 close left statistics open");
        InPanel("war_statistics", "swm_open", "swm_window", [&] {
            CheckWarPage(2, 2);
            CheckWarSelection("none", opponents);
        });
        Require(Flag("swm.open", false), "B16 reopened statistics did not close");
        std::cout << "desktop session: B16 current enemies=" << opponents.size()
                  << " filters, periods, 14 empty chart tooltips and reopen verified" << std::endl;
    }

    void CheckProductionNeeds()
    {
        const auto* player = gui_.Model().PublishedValue("session.player");
        Require(player != nullptr, "no player for IC demand");
        const auto country = std::get<kernel::MechanismReference>(player->data).value;
        using Object = kernel::MechanismValue::Object;
        const auto& journal = MilitaryState<Object>(country, "dillen.country.daily", "production_spending");
        Require(journal.count("upkeep"), "opening production spending has no maintenance journal");
        const auto& book = std::get<Object>(journal.at("upkeep").data);
        const auto& rows = MilitaryRows("production.ic.sorted").items;
        Require(rows.size() == 6, "incomplete production IC allocation list");
        const std::string categories[]{"upgrade", "reinforcement", "supply"};
        for (std::size_t index = 0; index < 3; ++index)
        {
            const auto key = categories[index] + "_need_raw";
            Require(book.count(key), "opening IC quote missing: " + key);
            const auto amount = std::get<std::int64_t>(book.at(key).data);
            const auto& row = rows[index];
            const auto label = MilitaryField(row, "production.ic.need_text");
            Require(amount >= 0 && MilitaryField(row, "slot") == std::to_string(5 - index)
                && MilitaryField(row, "need") == std::to_string(amount)
                && !label.empty() && MilitaryField(row, "economy.ic_need").find(label) != std::string::npos,
                "production IC row does not match opening journal: " + key);
            std::cout << "desktop session: IC " << categories[index] << " raw=" << amount << " label=" << label << std::endl;
        }
        Require(MilitaryField(rows.back(), "need_label_key") == "DISTRIBUTE"
            && !rows.back().Find("need") && !MilitaryField(rows.back(), "economy.ic_need").empty(),
            "industrial aid row must be a distribution control, not a domestic IC need");
    }

    void CheckProductionLocks()
    {
        constexpr auto window = "country_production";
        constexpr auto list = "production_ic";
        const auto* player = gui_.Model().PublishedValue("session.player");
        Require(player, "IC slider test has no player");
        const auto country = std::get<kernel::MechanismReference>(player->data).value;
        const auto mask = [&]() -> std::int64_t {
            const auto& allocation = MilitaryState<kernel::MechanismValue::Object>(country, "dillen.country.supply", "allocation");
            const auto locks = allocation.find("ic_slider_locks");
            return locks == allocation.end() ? 0 : std::get<std::int64_t>(locks->second.data);
        };
        const auto shares = [&] {
            const auto& rows = MilitaryRows("production.ic.sorted").items;
            Require(rows.size() == 6, "IC gesture lost allocation rows");
            std::vector<std::string> values;
            for (const auto& row : rows) values.push_back(MilitaryField(row, "share"));
            return values;
        };
        const auto awaitMask = [&](std::int64_t expected) {
            Until("IC slider mask " + std::to_string(expected), [&] {
                if (Busy() || mask() != expected || Text("production.ic.moving") != "-1") return false;
                const auto& rows = MilitaryRows("production.ic.sorted").items;
                Require(rows.size() == 6, "locking filtered the allocation list");
                for (std::size_t index = 0; index < rows.size(); ++index)
                {
                    if (MilitaryField(rows[index], "baseline_locks") != std::to_string(expected)) return false;
                    const auto* unlock = rows[index].Find("economy.ic_can_unlock");
                    if (!unlock || presentation::gui::GuiDataValueToBool(*unlock) != bool(expected & (std::int64_t{1} << index))) return false;
                }
                return true;
            });
        };
        const auto toggle = [&](int row, const char* widget) {
            const auto before = shares();
            const auto prior = MilitaryRows("production.ic.sorted").items;
            const auto expected = mask() ^ (std::int64_t{1} << row);
            const Control control{window, widget, list, row};
            Hover(control);
            int pixelX = 0, pixelY = 0;
            Require(gui_.Frontend().Locate(window, widget, list, row, pixelX, pixelY), "IC lock target not found");
            Pointer(pixelX, pixelY, DILLEN_GUI_SECONDARY_PRESS);
            Frame();
            Pointer(pixelX, pixelY, DILLEN_GUI_SECONDARY_RELEASE);
            Frame();
            awaitMask(expected);
            Require(shares() == before, "right-click changed the IC split");
            const auto& current = MilitaryRows("production.ic.sorted").items;
            for (std::size_t index = 0; index < current.size(); ++index)
            {
                for (const auto* key : {"amount", "amount_display", "fraction", "encoded"})
                    Require(MilitaryField(prior[index], key) == MilitaryField(current[index], key),
                        "IC lock change moved row " + std::to_string(index) + " field " + key);
            }
        };
        const Control thumb{window, "ds_SliderButton", list, 0}, track{window, "ds_TrackButton", list, 0};
        Require(mask() == 0, "expected manual sliders at the opening");
        Click({window, "ic_need_button", list, 0});
        awaitMask(1);
        const auto pinned = shares();
        const auto* fraction = MilitaryRows("production.ic.sorted").items.front().Find("fraction");
        Require(fraction, "pinned IC allocation has no slider position");
        const int offset = presentation::gui::GuiDataValueToNumber(*fraction) > 0.5 ? -40 : 40;
        DragSlider(thumb, track, offset);
        awaitMask(1);
        Require(shares() == pinned, "a locked IC allocation accepted a drag");
        toggle(0, "ds_SliderButton");
        DragSlider(thumb, track, offset);
        Until("drag after unlocking demand", [&] { return !Busy() && shares() != pinned; });
        Click({window, "ic_need_button", list, 1});
        awaitMask(2);
        toggle(1, "ds_TrackButton");
        for (int row = 0; row != 6; ++row) toggle(row, "ds_SliderButton");
        Require(mask() == 63, "six IC sliders did not lock independently");
        for (int row = 5; row >= 0; --row) toggle(row, "ds_SliderButton");
        Require(mask() == 0, "full IC lock could not be reversed");
        std::cout << "desktop session: IC demand pin, thumb/track unlock, drag and six-row release passed" << std::endl;
    }

    void CheckAidDistribution()
    {
        BattleFixture fixture(*this);
        const auto donor = fixture.Named("dillen.country", "dillen.country.jap");
        const auto post = [&](const char* command, const BattleFixture::Args& arguments, bool accept) {
            const auto program = kernel::StableContextProgramId(command);
            std::optional<kernel::ContextEntryId> choice;
            if (accept) choice = kernel::StableContextEntryId(program, "accept");
            const auto result = fixture.engine.ApplyContextProgram(program, choice, arguments, Tick(), fixture.commandPolicy);
            Require(static_cast<bool>(result), std::string(command) + ": " + result.precondition.message + result.effects.message);
        };
        std::map<std::string, kernel::EntityId> agreements;
        for (const auto* tag : {"man", "meb"})
        {
            const auto recipient = fixture.Named("dillen.country", std::string("dillen.country.") + tag);
            post("dillen.diplomacy.lend_lease::offer_lend_lease", fixture.Arguments(donor, {recipient}), false);
            for (const auto offer : fixture.Links(donor, "dillen.diplomacy.offer_sender", true))
            {
                if (fixture.Links(offer, "dillen.diplomacy.offer_recipient") != std::vector<kernel::EntityId>{recipient}
                    || fixture.State<std::string>(offer, "dillen.diplomacy.offer_state", "kind") != "offer_lend_lease"
                    || fixture.State<std::string>(offer, "dillen.diplomacy.offer_state", "status") != "pending") continue;
                const auto key = fixture.State<std::string>(recipient, "dillen.country.identity", "source_tag");
                Require(agreements.emplace(key, offer).second, "ambiguous industrial aid offer");
                post("dillen.diplomacy.lend_lease::respond", fixture.Arguments(recipient, {offer}), true);
                break;
            }
        }
        Require(agreements.size() == 2, "missing bilateral industrial aid agreements");
        gui_.Invalidate();
        Frame();
        InPanel("production", "topbarbutton_prod", "country_production", [&] {
            CheckProductionNeeds();
            constexpr auto window = "lendlease_distribution_window";
            const Control close{window, "close"};
            Click({"country_production", "ic_need_button", "production_ic", 5});
            Until("industrial aid distribution", [&] { return !Busy() && Visible(close); });
            const auto& rows = MilitaryRows("production.aid.sorted").items;
            Require(rows.size() == agreements.size(), "distribution list does not match signed agreements");
            const auto first = agreements.at(MilitaryField(rows.front(), "tag"));
            const auto second = agreements.at(MilitaryField(rows.back(), "tag"));
            const auto weight = [&](kernel::EntityId gift) {
                return fixture.State<std::int64_t>(gift, "dillen.diplomacy.lend_lease_terms", "weight");
            };
            Require(first != second && weight(first) == weight(second), "expected two equally weighted beneficiaries");
            Click({window, "ds_downButton", "country_list", 0});
            Until("beneficiary weight increase", [&] { return !Busy() && weight(first) > weight(second); });
            const auto increased = weight(first);
            Require(increased == 50010 && weight(second) == 49990, "industrial aid increase changed the wrong shares");
            Click({window, "ds_upButton", "country_list", 0});
            Until("beneficiary weight decrease", [&] { return !Busy() && weight(first) == 50000 && weight(second) == 50000; });
            DragSlider({window, "ds_SliderButton", "country_list", 0}, {window, "ds_TrackButton", "country_list", 0}, -24);
            Until("beneficiary weight drag", [&] { return !Busy() && weight(first) < weight(second); });
            Require(weight(first) + weight(second) == 100000, "industrial aid drag lost distribution shares");
            const auto dragged = weight(first);
            for (const bool expected : {false, true})
            {
                int pixelX = 0, pixelY = 0;
                Require(gui_.Frontend().Locate(window, "ds_TrackButton", "country_list", 0, pixelX, pixelY),
                    "beneficiary track not found");
                stage_ = expected ? "unlock beneficiary" : "lock beneficiary";
                Pointer(pixelX, pixelY, DILLEN_GUI_SECONDARY_PRESS);
                Frame();
                Pointer(pixelX, pixelY, DILLEN_GUI_SECONDARY_RELEASE);
                Frame();
                Until(expected ? "beneficiary unlocked" : "beneficiary locked", [&] {
                    if (Busy()) return false;
                    const auto& current = MilitaryRows("production.aid.sorted").items;
                    const auto editable = [](const auto& entry) {
                        const auto* value = entry.Find("editable");
                        Require(value, "missing beneficiary editability");
                        return presentation::gui::GuiDataValueToBool(*value);
                    };
                    return current.size() == 2 && editable(current.front()) == expected && editable(current.back());
                });
                Require(weight(first) == dragged && weight(second) == 100000 - dragged, "lock changed aid proportions");
            }
            Click({window, "cancel", "country_list", 0});
            Until("stop first beneficiary only", [&] {
                if (Busy()) return false;
                const auto& remaining = MilitaryRows("production.aid.sorted").items;
                return remaining.size() == 1 && agreements.at(MilitaryField(remaining.front(), "tag")) == second
                    && !fixture.State<bool>(first, "dillen.diplomacy.lend_lease_terms", "active")
                    && fixture.State<bool>(second, "dillen.diplomacy.lend_lease_terms", "active");
            });
            Click(close);
            Until("close industrial aid", [&] { return !Busy() && !Visible(close); });
            std::cout << "desktop session: industrial aid two agreements increase=" << increased
                << " drag=" << dragged << "+" << 100000 - dragged << " lock=ok stop=ok" << std::endl;
        });
    }

    void CheckOpeningPanels()
    {
        openingTick_ = Tick();
        Require(Flag("app.world") && Text("session.player_tag") == "CHI"
                    && SnapshotDay() == (SecondBookmark() ? "1936.1.1" : "1933.1.1"),
                "opening panel acceptance requires the selected CHI world");
        Require(Text("dip.selected_id") == "0" && Text("dip.selected_tag").empty(),
                "opening diplomacy must start without a preselected target");
        CheckTooltips();
        if (SecondBookmark()) CheckProvinceOrder();
        InPanel("diplomacy", "topbarbutton_diplo", "country_diplomacy", [&] {
            CheckDelegation("country_diplomacy", "diplomacy", 1);
            CheckDiplomacy();
        });
        if (mailSender_) CheckIncomingMail();
        InPanel("production", "topbarbutton_prod", "country_production", [&] {
            CheckProductionNeeds();
            CheckDelegation("country_production", "production", 1);
            BuildQueue();
            CheckBuilders();
            CheckAllocationSlider("country_production", "production_ic", "production.ic.sorted", "production.ic.sorted",
                                  "amount", "economy.ic_can_move", "economy.ic_can_move", 1.0, "baseline_capacity");
            Require(Text("production.ic.moving") == "-1", "production slider did not finish its press/release adjustment");
            CheckProductionLocks();
        });
        InPanel("research", "topbarbutton_tech", "country_technology", [&] {
            CheckDelegation("country_technology", "technology", 3);
            CheckResearchTabs();
            CheckAllocationSlider("country_technology", "research.leadership_live", "research.leadership_live",
                                  "research.leadership_live", "research.share", "research.can_more", "research.can_less", 32768);
            Require(Flag("research.committed") && Flag("research.dragging", false) && Flag("research.drag_finalizing", false)
                        && Text("research.error").empty(), "leadership slider did not commit cleanly");
        });
        Require(Flag("research.open", false), "research remained open after its close button");
        CheckConsoleFailure();
        InPanel("politics", "topbarbutton_politics", "country_politics", [&] {
            CheckDelegation("country_politics", "politics", 1);
            Require(Text("gov.page") == "politics", "politics page did not load");
            for (const auto* key : {"gov.convoys_raw", "gov.allies_raw", "gov.bombs_raw"})
                Require(!Text(key).empty(), std::string("missing strategic reading: ") + key);
            const auto* pie = Data().FindList("gov.popularity_chart");
            const auto* bars = Data().FindList("gov.organization_chart");
            Require(pie && pie->size() > 1 && bars && bars->size() > 1, "political charts have no series");
            const auto inspect = [&](const Control& entry, std::string_view popup) {
                Click(entry);
                Until("open " + std::string(popup), [&] {
                    return !Busy() && Text("gov.popup") == popup && Visible({"country_politics", "cancel"});
                });
                if (popup == "law")
                {
                    const auto* choices = Data().FindList("gov.law_candidates.ordered");
                    Require(choices && !choices->empty(), "law selector has no candidates");
                    int currentCount = 0;
                    int availableIndex = -1;
                    const auto lawFlag = [](const auto& choice, std::string_view field) {
                        const auto* value = std::get_if<std::int64_t>(choice.Find(field));
                        Require(value && (*value == 0 || *value == 1), "missing law predicate " + std::string(field));
                        return *value == 1;
                    };
                    for (std::size_t index = 0; index < choices->items.size(); ++index)
                    {
                        const auto& choice = choices->items[index];
                        const bool current = lawFlag(choice, "gov.current");
                        const bool allowed = lawFlag(choice, "gov.may_adopt");
                        currentCount += current ? 1 : 0;
                        Require(!current || !allowed, "current law allows a second purchase");
                        if (allowed && availableIndex < 0) availableIndex = static_cast<int>(index);
                    }
                    Require(currentCount == 1, "law selector has no unique current choice");
                    std::cout << "desktop session: law choices=" << choices->items.size()
                              << " first eligible=" << availableIndex << std::endl;
                    if (SecondBookmark() && availableIndex >= 0)
                    {
                        const auto identity = choices->items[availableIndex].id;
                        Click({"country_politics", "select_button", "law_list", availableIndex});
                        Until("authoritative law replacement", [&] {
                            if (Busy()) return false;
                            const auto* updated = Data().FindList("gov.law_candidates.ordered");
                            if (!updated) return false;
                            for (const auto& choice : updated->items)
                                if (choice.id == identity)
                                    return lawFlag(choice, "gov.current") && !lawFlag(choice, "gov.may_adopt");
                            return false;
                        });
                    }
                }
                Click({"country_politics", "cancel"});
                Until("return from " + std::string(popup), [&] {
                    return !Busy() && Text("gov.popup") == "none" && Visible(entry);
                });
            };
            inspect({"country_politics", "replace_minister", "minister_list1", 0}, "cabinet");
            inspect({"country_politics", "which", "laws_listbox", 0}, "law");
            std::cout << "desktop session: release candidates=" << Text("gov.release_count")
                      << " liberation candidates=" << Text("gov.liberate_count")
                      << " mobilize=" << Text("gov.callup.mobilize") << std::endl;
            if (SecondBookmark() && Flag("gov.callup.mobilize"))
            {
                Click({"country_politics", "mobilize"});
                Until("call up reserves", [&] { return !Busy() && Flag("gov.callup.demobilize"); });
                Click({"country_politics", "demobilize"});
                Until("release reserves", [&] { return !Busy() && Flag("gov.callup.mobilize"); });
            }
        });
        InPanel("espionage", "topbarbutton_intelligence", "country_espionage", [&] {
            CheckDelegation("country_espionage", "intelligence", 1);
            Require(Flag("gov.intel_abroad.available"), "missing foreign spy count");
            std::cout << "desktop session: espionage target=" << Text("gov.effective_target.tag") << " abroad=" << Text("gov.intel_abroad") << " captured=" << Text("gov.intel_caught")
                      << " partisans=" << Text("gov.intel_partisan") << std::endl;
            Require(Text("gov.page") == "intelligence", "espionage page did not load");
            const auto countCountries = [&] {
                const auto* rows = Data().FindList(Text("gov.country_view"));
                return rows ? rows->size() : 0U;
            };
            const auto unfiltered = countCountries();
            const auto* factions = Data().FindList("government.factions");
            const auto* continents = Data().FindList("government.continents");
            Require(factions && factions->size() == 3 && continents && continents->size() == 6,
                    "espionage tab projections do not match the scenario");
            Click({"country_espionage", "faction_symbol_button", "government.factions", 1});
            Until("espionage faction filter", [&] {
                return !Busy() && Text("gov.filter") == "faction" && Text("gov.filter_key") == "allies"
                    && countCountries() > 0 && countCountries() < unfiltered;
            });
            Click({"country_espionage", "continent_button", "government.continents", 3});
            Until("espionage continent filter", [&] {
                return !Busy() && Text("gov.filter") == "continent" && Text("gov.filter_key") == "north_america"
                    && countCountries() > 0 && countCountries() < unfiltered;
            });
            Click({"country_espionage", "all_button"});
            Until("espionage all countries", [&] { return !Busy() && countCountries() == unfiltered; });
            const auto sortCountries = [&](std::string_view button, std::string_view order) {
                Click({"country_espionage", button});
                Until("espionage sort " + std::string(order), [&] {
                    return !Busy() && Text("gov.country_view") == "gov.countries." + std::string(order)
                        && countCountries() == unfiltered;
                });
            };
            sortCountries("sortby_spy_level_button", "level_descending");
            sortCountries("sortby_covert_button", "covert_ascending");
            sortCountries("sortby_spy_priority_button", "priority_descending");
            sortCountries("sortby_name_button", "name_ascending");
            const auto* countries = Data().FindList(Text("gov.country_view"));
            Require(countries && !countries->empty(), "espionage country list missing");
            const auto& row = countries->items.front();
            const auto* tag = std::get_if<std::string>(row.Find("gov.tag"));
            Require(tag && !tag->empty(), "espionage target has no tag");
            const auto expected = *tag;
            Click({"country_espionage", "country_button", "country_listbox", 0});
            Until("spy target " + expected, [&] {
                return !Busy() && Text("gov.selected_tag") == expected && Text("gov.effective_target.tag") == expected;
            });
            if (SecondBookmark())
            {
                Require(Flag("gov.intel_estimate.available") && !Text("gov.intel_estimate.manpower").empty()
                        && !Text("gov.intel_estimate.energy").empty(), "missing estimates for a target with deployed agents");
                std::cout << "desktop session: estimates target=" << expected << " energy=" << Text("gov.intel_estimate.energy")
                          << " manpower=" << Text("gov.intel_estimate.manpower") << std::endl;

                const auto spyFrame = [](const auto* value, const std::string& source) {
                    const auto* frame = std::get_if<std::int64_t>(value);
                    Require(frame && *frame >= 1 && *frame <= 4, "invalid espionage frame: " + source);
                    return *frame;
                };
                const auto spyState = [&] {
                    Require(Text("gov.selected_tag") == expected && Text("gov.effective_target.tag") == expected,
                            "spy order changed the selected country");
                    const auto* current = Data().FindList(Text("gov.country_view"));
                    Require(current && !current->empty(), "spy order lost the country list");
                    const auto& first = current->items.front();
                    const auto* currentTag = std::get_if<std::string>(first.Find("gov.tag"));
                    Require(currentTag && *currentTag == expected, "spy priority row no longer matches " + expected);
                    std::map<std::string, std::int64_t> frames;
                    frames["home"] = spyFrame(Data().Find("gov.home_frame"), "home priority");
                    frames["target"] = spyFrame(Data().Find("gov.intel.foreign_frame"), "target priority");
                    Require(spyFrame(first.Find("gov.foreign_frame"), "country row") == frames.at("target"),
                            "country row and target priority disagree for " + expected);
                    for (const auto* list : {"our_spy_missions", "spy_missions"})
                    {
                        const auto* missions = Data().FindList(list);
                        Require(missions && !missions->empty(), std::string("missing mission list: ") + list);
                        const auto& mission = missions->items.front();
                        const auto* slot = std::get_if<std::int64_t>(mission.Find("gov.mission_slot"));
                        const auto* target = std::get_if<std::string>(mission.Find("gov.target_tag"));
                        const auto recipient = std::string_view(list) == "our_spy_missions" ? Text("session.player_tag") : expected;
                        Require(slot && *slot == 0 && target && *target == recipient,
                                std::string("wrong counter-espionage row or recipient: ") + list);
                        frames[list] = spyFrame(mission.Find("gov.weight_frame"), list);
                    }
                    return frames;
                };
                const auto original = spyState();
                const auto roundTrip = [&](const Control& control, const std::string& key) {
                    auto changed = original;
                    changed.at(key) = original.at(key) % 4 + 1;
                    Click(control);
                    Until("commit spy order " + control.Name(), [&] { return !Busy() && spyState() == changed; });
                    Hover(control);
                    int pixelX = 0, pixelY = 0;
                    Require(gui_.Frontend().Locate(control.window, control.widget, control.list, control.index, pixelX, pixelY),
                            "cannot reverse spy order: " + control.Name());
                    stage_ = "right-click " + control.Name();
                    Pointer(pixelX, pixelY, DILLEN_GUI_SECONDARY_PRESS);
                    Frame();
                    Pointer(pixelX, pixelY, DILLEN_GUI_SECONDARY_RELEASE);
                    Frame();
                    Until("restore spy order " + control.Name(), [&] { return !Busy() && spyState() == original; });
                };
                roundTrip({"country_espionage", "own_priority"}, "home");
                roundTrip({"country_espionage", "target_priority"}, "target");
                roundTrip({"country_espionage", "priority", "country_listbox", 0}, "target");
                for (const auto* list : {"our_spy_missions", "spy_missions"})
                    roundTrip({"country_espionage", "priority", list, 0}, list);
            }
            Click({"country_espionage", "button_viewministers"});
            Until("public minister list", [&] {
                return !Busy() && Flag("gov.ministers_requested") && Visible({"country_espionage", "name", "minister_list1", 0});
            });
        });
        InPanel("theatre", "topbarbutton_theatre", "country_theatres", [&] {
            Require(Text("statistics.panel") == "theatre", "theatre page did not load");
            const auto* formations = Data().FindList("theatre.oob");
            const auto* demands = Data().FindList("theatre.requirements");
            const auto* needs = Data().FindList("theatre.needs");
            Require(formations && !formations->empty(), "selected theatre has no projected command chain");
            Require(demands && needs, "theatre demand query did not publish its results");
            if (!demands->empty())
                Require(Data().ResolveNumber("theatre.need_count") == static_cast<double>(needs->size()),
                    "theatre shortage count disagrees with the projected rows");
            std::cout << "desktop session: theatre formations=" << formations->size() << " demands=" << demands->size()
                      << " shortages=" << needs->size() << std::endl;
            const auto* fronts = Data().FindList("theatre.fronts");
            Require(fronts && Visible({"country_theatres", "goto_button"}) && Visible({"country_theatres", "build"}),
                    "theatre operations controls or front list missing");
            std::cout << "desktop session: fronts=" << fronts->size() << " build=" << Flag("theatre.build_request.available")
                      << " objective=" << Text("theatre.objective_line") << " operation=" << Text("theatre.operation_line") << std::endl;
            if (SmokeOption("DILLEN_SMOKE_THEATRE_BUILD"))
            {
                const auto* player = gui_.Model().PublishedValue("session.player");
                Require(player && Flag("theatre.build_request.available"), "no theatre build request");
                const kernel::EntityId actor{std::get<kernel::MechanismReference>(player->data).value};
                auto& world = *declared_.Session();
                const auto projects = kernel::StableComponentTypeId("dillen.country.projects");
                const auto slot = world.Catalog().ResolveComponentFieldSlot(projects, 1, "production");
                Require(slot.has_value(), "no production slot");
                const auto projectsCount = [&]() {
                    const auto* lines = world.Runtime().Query().Components().FindField(actor, projects, *slot);
                    Require(lines != nullptr, "no production queue");
                    return std::get<kernel::MechanismValue::List>(lines->data).size();
                };
                const auto before = projectsCount();
                Click({"country_theatres", "build"});
                Require(projectsCount() > before, "theatre action did not enqueue a project");
                std::cout << "desktop session: theatre queued=" << projectsCount() - before << std::endl;
            }
            if (SmokeOption("DILLEN_SMOKE_THEATRE")) CheckTheatreBalance();
        });
        InPanel("statistics", "topbarbutton_statistics", "ledger", [&] {
            Require(Text("statistics.panel") == "ledger", "statistics ledger did not load");
        });
        InPanel("war_statistics", "swm_open", "swm_window", [&] {
            Require(Flag("swm.open"), "war statistics did not open");
        });
        Require(Flag("swm.open", false), "war statistics remained open after its close button");
        CheckFormationOrders();
        CheckPublishedFrame();
        openingTick_.reset();
    }

    template <class Action>
    void InProduction(std::uint64_t pausedTick, Action action)
    {
        const Control close{"country_production", "close_button"};
        stage_ = "open production at paused tick " + std::to_string(pausedTick);
        productionTick_ = pausedTick;
        CheckPublishedFrame();
        Require(!Busy() && Flag("app.console", false) && Text("app.panel") == "none" && !Visible(close),
                "production was not closed before the topbar click");
        Click({"topbar", "topbarbutton_prod"});
        Until("production panel", [&] { return !Busy() && Text("app.panel") == "production" && Visible(close); });
        action();
        Click(close);
        Until("production panel closed", [&] { return !Busy() && Text("app.panel") == "none" && !Visible(close); });
        productionTick_.reset();
    }

    std::map<std::uint64_t, std::string> BuildQueue() const
    {
        const auto* rows = Data().FindList("build_queue");
        Require(rows != nullptr, "production did not publish build_queue");
        std::map<std::uint64_t, std::string> orders;
        for (const auto& row : rows->items)
        {
            const auto* id = std::get_if<std::int64_t>(row.Find("id"));
            const auto* kind = std::get_if<std::string>(row.Find("economy.kind"));
            Require(id && *id > 0 && static_cast<std::uint64_t>(*id) == row.id && kind,
                    "invalid build_queue id or economy.kind for row " + std::to_string(row.id));
            Require(orders.emplace(row.id, *kind).second, "duplicate build_queue id " + std::to_string(row.id));
        }
        return orders;
    }

    void CheckBuildingSeries()
    {
        const auto before = BuildQueue();
        const Control buy{"country_production", "industry"};
        const Control accept{"confirm_build", "accept"};
        Require(Flag("economy.buildable.industry"), "GER cannot order industry at the 1936 bookmark");
        const auto preview = [&]() {
            Click(buy);
            Until("industry quote", [&] {
                return !Busy() && Visible(accept) && Flag("production.build.quote.available")
                    && Text("production.build.key") == "industry" && !Text("production.build.quote.ic").empty();
            });
        };
        preview();
        Click({"confirm_build", "cancel"});
        Until("cancel industry quote", [&] { return !Busy() && Visible(buy); });
        Require(BuildQueue() == before, "preview or cancellation submitted a building order");
        preview();
        Click({"confirm_build", "serial_plus"});
        Until("serial length", [&] { return !Busy() && Text("production.build.serial") == "2"; });
        Click({"confirm_build", "parallell_plus"});
        Until("parallel lines", [&] { return !Busy() && Text("production.build.parallel") == "2"; });
        Click(accept);
        Until("submit industry", [&] { return !Busy() && Visible(buy); });
        const auto after = BuildQueue();
        Require(after.size() == before.size() + 2, "wrong parallel building order count");
        for (const auto& row : Data().FindList("build_queue")->items)
        {
            if (before.count(row.id)) continue;
            const auto* remaining = std::get_if<std::int64_t>(row.Find("economy.remaining"));
            Require(after.at(row.id) == "building" && remaining && *remaining == 2, "wrong serial building order");
        }
        std::cout << "desktop session: industry cancel=unchanged parallel=2 serial=2" << std::endl;
    }

    std::uint64_t OrderConvoy()
    {
        stage_ = "order a GER convoy";
        Require(Flag("economy.can_convoy"), "GER cannot order a convoy in the opened production panel");
        const auto before = BuildQueue();
        std::cout << "desktop session: before convoy click build_queue=" << before.size() << " tick=" << Tick() << std::endl;
        Click({"country_production", "convoy"});
        Until("publish convoy click", [&] { return !Busy(); });
        auto added = BuildQueue();
        const auto count = added.size();
        Require(count == before.size() + 1, "convoy click must add exactly one build_queue row; before="
                + std::to_string(before.size()) + " after=" + std::to_string(count));
        for (const auto& prior : before)
            Require(added.erase(prior.first) == 1, "convoy click removed existing order " + std::to_string(prior.first));
        const auto& order = *added.begin();
        Require(order.second == "convoy", "new build_queue order " + std::to_string(order.first) + " has kind '" + order.second + "'");
        std::cout << "desktop session: convoy order id=" << order.first << " build_queue=" << before.size() << "->" << count
                  << " pausedTick=" << Tick() << std::endl;
        return order.first;
    }

    void Key(std::uint32_t key, std::uint32_t scancode)
    {
        std::uint32_t consumed = 0;
        gui_.Key(key, 0, scancode, consumed);
        Require(consumed != 0, "unhandled native GUI key: " + std::to_string(scancode));
        Frame();
    }
    void TypeConsole(const std::string& line)
    {
        Require(gui_.Frontend().WantsTextInput() && Text("console.input").empty(), "console edit not ready for text");
        std::uint32_t consumed = 0;
        gui_.Text(line, false, 0, 0, consumed);
        Require(consumed != 0, "native GUI did not consume console text");
    }
    void ClickLoad(const fs::path& slot)
    {
        const Control edit{"console_wnd", "console_edit"};
        stage_ = "open the desktop console for load";
        Key(DILLEN_GUI_KEY_UNKNOWN, 53);
        Until("visible console edit", [&] { return !Busy() && Flag("app.console") && Visible(edit); });
        Click(edit);
        const auto leaf = Text("input.save");
        Require(fs::u8path(leaf) == slot.filename() && leaf.find_first_of("\"\r\n") == std::string::npos, "unsafe console slot name");
        const std::string line = "load \"" + leaf + "\"";
        TypeConsole(line);
        Until("typed load request in the visible console", [&] { return Text("console.input") == line; });
        Key(DILLEN_GUI_KEY_ENTER, 40);
    }

    std::uint64_t mailSender_ = 0;
    std::vector<std::string> activeCountries_;
    std::uint64_t deliveryOrder_ = 0;
    std::map<std::uint64_t, std::string> officerKeys_;
    host::DeclaredSession& declared_;
    map_native::GuiSession& gui_;
    int width_, height_;
    std::string stage_ = "initial frame from Open";
    std::optional<std::uint64_t> productionTick_;
    std::optional<std::uint64_t> openingTick_;
    bool beforePlay_ = true;
};

inline fs::path Scenario::Run(const fs::path& saveRoot, bool openingCountry)
{
    CheckPublishedFrame();
    const Control singlePlayer{"country_selection_panel", "single_player_button"}, play{"lobby", "play_button"};
    const Control production{"topbar", "topbarbutton_prod"};
    const Control pause{"topbar", "speed_indicator"}, menu{"topbar", "topbar_menubutton"};
    const Control savePage{"menu", "menu_save_button"}, save{"menu", "save"}, resume{"menu", "menu_close_button"};
    Until("initial menu", [&] {
        return !Busy() && Text("app.screen") == "menu" && Flag("app.menu") && Flag("app.world", false)
            && Visible(singlePlayer) && !Visible(play) && !Visible(menu);
    });
    const auto& initialDate = gui_.Profile().initialDate;
    Require(initialDate == "1933.1.1" && Text("start.date") == initialDate && Text("host.preview_date") == initialDate,
            "initial preview does not match the declared 1933.1.1 desktop date");
    if (openingCountry)
    {
        width_ = 1280;
        height_ = 800;
        Frame();
    }
    Click(singlePlayer, openingCountry);
    Until("bookmark and country selection", [&] {
        return !Busy() && Flag("app.start_page") && Flag("start.display.preview_ready")
            && Text("start.date") == initialDate && Text("host.preview_date") == initialDate && !Visible(singlePlayer) && !Visible(menu);
    });
    const auto* bookmarks = Data().FindList("bookmarks_list");
    Require(bookmarks != nullptr, "missing GUI list bookmarks_list in the lobby");
    Require(bookmarks->size() == 6, "expected six lobby bookmarks, got " + std::to_string(bookmarks->size()));
    const auto initialBookmark = Bookmark(initialDate);
    std::cout << "desktop session: bookmarks=" << bookmarks->size() << " visible initial " << initialBookmark.value
              << " row=" << initialBookmark.control.index << " id=" << initialBookmark.id << std::endl;
    if (SmokeOption("DILLEN_SMOKE_BOOKMARK_SWEEP"))
    {
        const auto* catalog = &declared_.Session()->Catalog();
        const auto revision = declared_.Session()->Runtime().Query().Revision();
        const auto previewTick = Tick();
        for (const auto* date : {"1936.1.1", "1941.12.7", "1944.6.22", "1946.5.1", "1949.10.1", "1933.1.1"})
        {
            const auto target = Bookmark(date);
            Click(target.control);
            Until("activate " + target.value, [&] {
                return !Busy() && Text("start.bookmark") == target.id && Text("start.date") == target.value
                    && Text("host.preview_date") == target.value && Flag("start.display.preview_ready");
            });
            const auto* active = declared_.Session();
            Require(active && &active->Catalog() == catalog && !active->HasDeferredInitialization()
                && Tick() == previewTick && !Flag("host.begun"), "bookmark rebuilt content or left pending work: " + target.value);
            std::cout << "desktop session: opening activated " << target.value << " without deferred work" << std::endl;
        }
        Require(declared_.Session()->Runtime().Query().Revision() == revision, "repeated bookmark changed opening revision");
    }
    const bool combinedBattle = openingCountry && SmokeOption("DILLEN_SMOKE_BATTLE");
    const bool bombingOnly = openingCountry && !combinedBattle && SmokeOption("DILLEN_SMOKE_B06");
    const bool battleSmoke = combinedBattle || bombingOnly;
    const bool encounterSmoke = openingCountry && SmokeOption("DILLEN_SMOKE_B05");
    Require(!(encounterSmoke && battleSmoke), "run DILLEN_SMOKE_B05 separately from BATTLE/B06");
    const bool weatherWar = SmokeOption("DILLEN_SMOKE_WEATHER_WAR");
    Require(!weatherWar || (openingCountry && !battleSmoke && !encounterSmoke && !SmokeOption("DILLEN_SMOKE_ORDERS")
        && !SmokeOption("DILLEN_SMOKE_AIR_COMMIT")), "run DILLEN_SMOKE_WEATHER_WAR alone with --opening-country");
    const bool seaEncounter = openingCountry && SmokeOption("DILLEN_SMOKE_NAVAL_BATTLE");
    Require(!SmokeOption("DILLEN_SMOKE_PATROL_LOG") || seaEncounter,
        "run PATROL_LOG with DILLEN_SMOKE_NAVAL_BATTLE and --opening-country");
    const bool raid = openingCountry && SmokeOption("DILLEN_SMOKE_RAID");
    Require(!raid || !(battleSmoke || encounterSmoke || weatherWar || seaEncounter), "run RAID separately");
    Require(!seaEncounter || !(battleSmoke || encounterSmoke || weatherWar), "run naval encounter alone");
    const bool networkSmoke = openingCountry && SmokeOption("DILLEN_SMOKE_NETWORK");
    Require(!networkSmoke || !(battleSmoke || encounterSmoke || weatherWar || seaEncounter || raid), "run NETWORK separately");
    const bool combatBookmark = battleSmoke || encounterSmoke || seaEncounter || weatherWar || raid || networkSmoke;
    const bool navalSmoke = SmokeOption("DILLEN_SMOKE_NAVAL");
    const bool carrierSmoke = SmokeOption("DILLEN_SMOKE_CARRIER");
    Require(!carrierSmoke || (openingCountry && !navalSmoke), "run DILLEN_SMOKE_CARRIER alone with --opening-country");
    Require(!(navalSmoke || carrierSmoke) || !(combatBookmark || SmokeOption("DILLEN_SMOKE_ORDERS") || SmokeOption("DILLEN_SMOKE_AIR_COMMIT")),
            "run NAVAL or CARRIER separately from the other military scenarios");
    const bool airborne = openingCountry && SmokeOption("DILLEN_SMOKE_AIRBORNE");
    Require(!airborne || !(navalSmoke || carrierSmoke || combatBookmark), "run AIRBORNE separately");
    const bool aidSmoke = openingCountry && SmokeOption("DILLEN_SMOKE_AID");
    Require(!aidSmoke || !(airborne || navalSmoke || carrierSmoke || combatBookmark), "run AID separately");
    const bool changeBookmark = aidSmoke || airborne || navalSmoke || carrierSmoke || combatBookmark || !openingCountry || SecondBookmark();
    const auto bookmark = changeBookmark ? Bookmark(airborne ? "1944.6.22" : (combatBookmark || aidSmoke) ? "1941.12.7" : "1936.1.1") : initialBookmark;
    if (changeBookmark)
    {
        Require(initialBookmark.id != bookmark.id, "1933 and " + bookmark.value + " bookmarks share an ID: " + bookmark.id);
        std::cout << "desktop session: clicking bookmark " << bookmark.value << " row=" << bookmark.control.index
                  << " id=" << bookmark.id << std::endl;
        Click(bookmark.control);
        Until("bookmark " + bookmark.value, [&] {
            return !Busy() && Text("start.bookmark") == bookmark.id && Text("start.date") == bookmark.value
                && Text("host.preview_date") == bookmark.value && Flag("start.display.preview_ready");
        });
    }
    std::cout << "desktop session: host.preview_date " << initialDate << " -> " << Text("host.preview_date") << std::endl;
    const auto previewTick = Tick();
    const bool japanese = aidSmoke || carrierSmoke || seaEncounter || raid;
    const auto player = ChoosePlayer(bookmark.value, openingCountry, navalSmoke, japanese);
    Require(player == (airborne ? "ENG" : japanese ? "JAP" : openingCountry && !navalSmoke ? "CHI" : "GER"), "unexpected map selection: " + player);
    Require(Flag("app.start_page") && !Visible(menu) && Visible(play) && Tick() == previewTick,
            "country selection left the lobby, advanced the clock, or did not enable Play");
    beforePlay_ = false;
    Click(play, openingCountry);
    Until("selected player and world topbar", [&] {
        return !Busy() && Flag("host.begun") && Flag("app.world") && Flag("app.paused") && Flag("session.player.available")
            && Text("session.player_tag") == player && Visible(production) && Visible(pause) && !Visible(play);
    });
    Require(SnapshotDay() == bookmark.value, "world starts on " + SnapshotDay() + ", selected " + bookmark.value);
    const auto begun = Tick();
    std::cout << "desktop session: world date=" << SnapshotDay() << " player=" << player
              << " initialTick=" << begun << std::endl;
    std::uint64_t convoyId = 0;
    std::optional<CarrierOrders> carrier;
    std::optional<ReserveExchange> exchange;
    std::optional<ConvoyIntercept> interdiction;
    std::optional<UndergroundOrders> network;
    if (carrierSmoke && SmokeOption("DILLEN_SMOKE_RESERVE")) exchange.emplace(*this).Prepare();
    if (SmokeOption("DILLEN_SMOKE_XINJIANG")) CheckXinjiangAssembly(false);
    if (navalSmoke) CheckNavalOrders();
    if (carrierSmoke && SmokeOption("DILLEN_SMOKE_LANDING"))
    {
        openingTick_ = Tick();
        CheckTokyoEmbarkation(BattleFixture(*this).Named("dillen.country", "dillen.country.jap"));
        openingTick_.reset();
    }
    else if (carrierSmoke) carrier = CheckCarrierDeparture();
    else if (airborne) drop_.emplace(*this).Prepare();
    else if (raid) interdiction.emplace(*this).Prepare();
    else if (networkSmoke) network.emplace(*this).Prepare();
    else if (seaEncounter) seaEncounter_.emplace(*this).Prepare();
    else if (battleSmoke) CheckBattleOrders(bombingOnly);
    else if (encounterSmoke) airEncounter_.emplace(*this).Order();
    else if (weatherWar)
    {
        openingTick_ = begun;
        CheckWarStatistics();
        CheckWeatherStrip();
        openingTick_.reset();
    }
    else if (!openingCountry) InProduction(begun, [&] { convoyId = OrderConvoy(); CheckBuildingSeries(); });
    else if (aidSmoke) CheckAidDistribution();
    else if (!navalSmoke) CheckOpeningPanels();

    auto saved = AdvanceAndPause(pause, weatherWar, network && SmokeOption("DILLEN_SMOKE_NETWORK_HOURS") ? &*network : nullptr);
    if (weatherWar)
    {
        CheckWeatherReading(7523);
        Hover({"province_view", "weather_icon"});
        CheckPaintedTip("province.weather.condition_tip", Text("province.weather.weather_key"));
        Click({"province_view", "close_button"});
        Require(Flag("province.open", false) && !Visible({"province_view", "weather_icon"}), "B15 weather strip survived close");
        WeatherMode(false);
        std::cout << "desktop session: B15 weather strip 7508 -> 7523, 175 km and no self tail, modes and 24 hourly readings verified" << std::endl;
    }
    if (exchange) exchange->Verify();
    if (interdiction) interdiction->Verify();
    if (network)
    {
        network->Verify();
        ResolveScheduledChoices();
    }
    if (drop_)
    {
        while (!drop_->landed && saved - begun < 72)
        {
            Click({"topbar", "button_speeddown"});
            saved = AdvanceAndPause(pause);
        }
        Require(drop_->landed && (!drop_->opposed || drop_->modifiers)
            && drop_->Links(drop_->player.unit, Airborne::site) == Airborne::Entities{drop_->player.home},
            "air drop did not complete and return to Imphal");
    }
    if (carrier) CheckCarrierReturn(*carrier);
    if (landing_)
    {
        while (!landing_->ashore && saved - begun < 14 * 24)
        {
            Click({"topbar", "button_speeddown"});
            saved = AdvanceAndPause(pause);
        }
        Require(landing_->ashore, "standard transport did not complete its landing within fourteen days");
    }
    if (seaEncounter) Require(seaEncounter_->verified, "B04 naval encounter did not advance");
    if (SmokeOption("DILLEN_SMOKE_PATROL_LOG"))
        Require(seaEncounter_->patrolLocated, "B04 no patrol log located during the encounter");
    if (encounterSmoke) Require(airEncounter_->withdrawn, "B05 no live CHI/JAP encounter and retreat within 24 hours");
    if (battleSmoke)
    {
        while (!battleWatches_.front().bombing && saved - begun < marchCheckHours_ && !battleWatches_.front().refreshed)
        {
            Click({"topbar", "button_speeddown"});
            saved = AdvanceAndPause(pause);
        }
        FinishBattleChecks(bombingOnly);
    }
    if (deliveryOrder_)
    {
        PrepareDelivery();
        Click({"topbar", "button_speeddown"});
        saved = AdvanceAndPause(pause);
        CheckDelivery();
    }
    const std::string savedDate = Text("app.date");
    Require(saved > begun && !savedDate.empty(), "no later, dated snapshot to save");
    Click(menu);
    Until("in-game menu", [&] { return !Busy() && Flag("app.menu") && Visible(savePage); });
    Click(savePage);
    Until("save page", [&] { return !Busy() && Flag("app.save_page") && Visible(save); });
    const auto slot = UnusedSlot(saveRoot);
    std::cout << "desktop session: saving tick=" << saved << " to " << slot << std::endl;
    Click(save);
    Until("nonempty save file " + slot.string(), [&] {
        Require(Tick() == saved && Flag("app.paused"), "clock changed while saving");
        return !Busy() && fs::is_regular_file(fs::symlink_status(slot)) && fs::file_size(slot) != 0;
    });
    const auto bytes = fs::file_size(slot);
    if (openingCountry)
    {
        Require(bytes <= 512ULL * 1024 * 1024, "unexpected size for the opening save fixture");
        std::ifstream input(slot, std::ios::binary);
        std::string contents(static_cast<std::size_t>(bytes), '\0');
        Require(static_cast<bool>(input.read(contents.data(), static_cast<std::streamsize>(bytes))), "could not read the opening save");
        std::cout << "desktop session: opening save tick=" << saved << " bytes=" << bytes
                  << " sha256=" << kernel::ComputeContentDigest(contents) << std::endl;
        if (!network || !SmokeOption("DILLEN_SMOKE_RISING")) return slot;
    }
    if (Flag("app.save_page")) Click({"menu", "cancel"});
    if (Flag("app.menu"))
    {
        Until("resume control", [&] { return !Busy() && !Flag("app.save_page") && Visible(resume); });
        Click(resume);
    }
    Until("back at world", [&] { return !Busy() && Flag("app.menu", false) && Visible(pause); });
    const auto advanced = AdvanceAndPause(pause);
    Require(advanced > saved, "live tick never diverged from saved tick");
    ClickLoad(slot);
    Until("restore tick " + std::to_string(saved) + " from " + std::to_string(advanced), [&] {
        return !Busy() && Flag("app.paused") && Flag("host.paused") && Flag("app.world") && Tick() == saved
            && Text("app.date") == savedDate && Text("session.player_tag") == player;
    });
    if (Flag("app.console"))
    {
        stage_ = "close the desktop console after load";
        Require(Visible({"console_wnd", "console_edit"}), "loaded console is open but its edit is not visible");
        Key(DILLEN_GUI_KEY_UNKNOWN, 53);
        Until("loaded console closed", [&] {
            return !Busy() && Flag("app.console", false) && !Visible({"console_wnd", "console_edit"});
        });
    }
    if (network && SmokeOption("DILLEN_SMOKE_RISING"))
    {
        UndergroundOrders restored(*this);
        restored.target = network->target;
        restored.initialDay = network->initialDay;
        restored.player.actor = network->player.actor;
        restored.VerifyRising();
        return slot;
    }
    InProduction(saved, [&] {
        stage_ = "check restored convoy " + std::to_string(convoyId);
        const auto queue = BuildQueue();
        const auto restored = queue.find(convoyId);
        Require(restored != queue.end() && restored->second == "convoy",
                "reopened production did not restore convoy id=" + std::to_string(convoyId) + " among "
                + std::to_string(queue.size()) + " build_queue rows");
        std::cout << "desktop session: restored convoy id=" << convoyId << " build_queue=" << queue.size()
                  << " pausedTick=" << Tick() << std::endl;
    });
    std::cout << "desktop session: slot=" << slot.filename() << " bytes=" << bytes << " savedTick=" << saved
              << " advancedTick=" << advanced << " loadedTick=" << Tick() << " date=" << savedDate << std::endl;
    return slot;
}

inline int RunDesktopSession(const fs::path& sessionFile, bool openingCountry = false)
{
    fs::path root;
    try
    {
        Require(fs::is_regular_file(sessionFile), "session file not found: " + sessionFile.string());
        const auto path = fs::absolute(sessionFile);
        std::cout << "desktop session (native CPU GUI): file=" << path << std::endl;
        CheckDesktopProfile(path);
        CheckUnknownWindow();
        fs::path slot;
        {
            host::DeclaredSession declared;
            map_native::GuiSession gui;
            OpenSession(declared, gui, path, root);
            if (SmokeOption("DILLEN_SMOKE_SCRIPT"))
            {
                std::cerr << "DILLEN_SCRIPT_CASES begin\n";
                CheckPolicyExports(declared.Session()->Catalog());
                std::cerr << "DILLEN_SCRIPT_CASES end\n";
            }
            CheckInteractionSources(declared, gui.Profile());
            std::cout << "desktop session: contentRoot=" << gui.Profile().contentRoot << " saveRoot=" << root << std::endl;
            Scenario scenario(declared, gui);
            try
            {
                slot = scenario.Run(root, openingCountry);
                if (SmokeOption("DILLEN_SMOKE_ACTIONS")) scenario.CheckActions();
            }
            catch (...) { scenario.Diagnose(); throw; }
        }
        Require(slot.parent_path() == root && fs::remove(slot), "could not remove the test save");
        Require(fs::remove(root), "test save directory is not empty");
        std::cout << "desktop session: passed" << std::endl;
        return 0;
    }
    catch (const std::exception& failure)
    {
        std::cerr << "desktop session FAILED: " << failure.what();
        if (!root.empty())
        {
            std::error_code issue;
            if (!fs::is_empty(root, issue) || issue || !fs::remove(root, issue))
                std::cerr << "; retained saveRoot=" << root;
        }
        std::cerr << '\n';
        return 1;
    }
}

}
