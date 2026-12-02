#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <functional>
#include <future>
#include <iomanip>
#include <iostream>
#include <tuple>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <sstream>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#include "dds_image.hpp"
#include "gui_button_effect.hpp"
#include "gui_asset_catalog.hpp"
#include "gui_draw_list.hpp"
#include "gui_render_queue.hpp"
#include "gui_renderer.hpp"
#include "gui_text_layout.hpp"
#include "font_backend.hpp"
#include "session_map.hpp"
#include "../native_world_inspector.hpp"
#include "debug_console.hpp"
#include "localisation_csv.hpp"
#include "file_catalog.hpp"
#include "native_interaction_panel.hpp"
#include "standalone_session.hpp"
#include "text_atlas.hpp"
#include "gui_condition_groups.hpp"
#include "tga_image.hpp"
#include "runtime_persistence.hpp"
#include "semantic_algorithm_executor.hpp"
#include "algorithm_semantic_ir.hpp"
#include "fixed_point.hpp"
#include "../native_world_session.hpp"
#include "round9_defection_cycle.hpp"
#include "round9_production_acceptance.hpp"
#include "round9_commander_acceptance.hpp"
#include "round9_strategic_acceptance.hpp"
#include "round9_supply_acceptance.hpp"
#include "round9_occupation_acceptance.hpp"
#include "round9_sea_air_acceptance.hpp"

namespace {

using namespace dillen;
namespace gui = presentation::gui;
namespace fs = std::filesystem;
constexpr int frameWidth = 1600;
constexpr int frameHeight = 900;

void Require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

struct Texture
{
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

class EventTest
{
public:
    EventTest(std::optional<parser::NativeStateDate> worldDate = {}, std::string initialSubject = "CHI", bool unifiedSession = false)
        : worldDate_(worldDate), initialSubject_(std::move(initialSubject)), unifiedSession_(unifiedSession)
    {
        bridge_.SetFallbackInvoker([this](const auto& action) { return Handle(action); });
        console_.Register("event", [this](const auto& arguments) {
            if (arguments.empty() || arguments.size() > 3) return std::string("Usage: event <id> [subject_tag] [player_tag]");
            Open(arguments[0], arguments.size() > 1 ? arguments[1] : "", arguments.size() > 2 ? arguments[2] : "");
            const auto* interaction = panel_.Interaction();
            return "Opened native Event " + selection_ + " | " + currentSource_ + " | "
                + (panel_.Data().ResolveBool("event.ready") ? "executable" : "preview only: " + panel_.Message())
                + " | subject=" + SubjectTag() + " | player=" + PlayerTag()
                + " | options=" + std::to_string(interaction->choices.size());
        });
        console_.Register("help", [](const auto&) { return std::string("~ console; Esc close; Up/Down history. event <id> [subject_tag] [player_tag]; wars; war <key>; forces <tag>; force <id>; subtree <id>; move <force_id> <province_id> <tag> (non-hostile land with passage); halt <force_id> <tag>; access <grantor> <recipient> yes|no; tick <hours>; reparent <child> <parent> <tag>; join_attacker / join_defender / leave <war> <tag>; peace <war>; combat_demo (explicit fixture); engage <division> <enemy> <tag>; battles; battle <id>; retreat <division> <province> <tag>; save / load <path>. Land encounter checkpoint, not complete combat or diplomacy. Event template uses player only."); });
        console_.Register("world", [this](const auto&) { return WorldStatus(); });
        console_.Register("newgame", [this](const auto& arguments) {
            if (!unifiedSession_ || arguments.size() != 2) return std::string("Usage in --session: newgame <year.month.day> <player_tag>");
            NewGame(arguments[0], arguments[1]);
            return std::string("Loading new world in background; current world remains authoritative until Ready.");
        });
        console_.Register("close", [this](const auto&) {
            panel_.Close();
            Rebuild();
            return std::string("Panel closed; authoritative session unchanged");
        });
        console_.Register("gaps", [this](const auto&) { return InitializationGaps(); });
        for (const auto& kind : {std::string("country"), std::string("province")})
            console_.Register(kind, [this, kind](const auto& arguments) {
                Require(unifiedSession_ && arguments.size() == 1, "Usage in --session: " + kind + " <identity>");
                apps::NativeWorldInspector inspector(Session());
                inspected_ = kind == "country" ? inspector.Country(arguments.front()) : inspector.Province(arguments.front());
                Require(static_cast<bool>(inspected_), "No unique declared " + kind + ": " + arguments.front());
                Rebuild();
                return inspector.Describe(inspected_);
            });
        console_.Register("audit", [this](const auto&) { return apps::NativeWorldInspector(Session()).Audit().Summary(); });
        console_.Register("wars", [this](const auto&) {
            apps::NativeWorldInspector inspector(Session());
            std::string output;
            for (const auto war : inspector.Entities("dillen.war")) output += inspector.DescribeWar(war) + '\n';
            return output;
        });
        console_.Register("forces", [this](const auto& arguments) {
            Require(arguments.size() == 1, "Usage: forces <country_tag>");
            apps::NativeWorldInspector inspector(Session());
            const auto country = inspector.Country(arguments.front());
            Require(static_cast<bool>(country), "unknown country");
            const auto forces = inspector.Related(country, "dillen.country.force_node");
            std::string output = "Force nodes=" + std::to_string(forces.size());
            for (const auto force : forces)
                output += "\n" + std::to_string(force.value) + " " + inspector.Text(inspector.Field(force, "dillen.force.node", "kind"))
                    + " " + inspector.Text(inspector.Member(inspector.Field(force, "dillen.force.node", "values"), "name"));
            return output;
        });
        console_.Register("subtree", [this](const auto& arguments) {
            Require(arguments.size() == 1, "Usage: subtree <force_id>");
            apps::NativeWorldInspector inspector(Session());
            const auto root = inspector.MilitaryEntity("dillen.force.node", arguments.front());
            const auto result = ForceTree(root);
            Require(result.status == runtime::SemanticScopeStatus::Ok, "hierarchy query failed: " + result.message);
            std::string output = "Hierarchy nodes=" + std::to_string(result.values.size());
            for (const auto& item : result.values)
                output += "\n" + std::to_string(item.id) + " " + inspector.Name(kernel::EntityId{item.id});
            return output;
        });
        for (const auto& kind : {std::string("war"), std::string("force")})
            console_.Register(kind, [this, kind](const auto& arguments) {
                Require(unifiedSession_ && arguments.size() == 1, "Usage: " + kind + " <key_or_entity_id>");
                apps::NativeWorldInspector inspector(Session());
                inspected_ = inspector.MilitaryEntity(kind == "war" ? "dillen.war" : "dillen.force.node", arguments.front());
                Require(static_cast<bool>(inspected_), "unknown military identity");
                panel_.Close();
                Rebuild();
                return inspector.Describe(inspected_);
            });
        console_.Register("modifiers", [this](const auto& arguments) {
            Require(arguments.size() == 1, "Usage: modifiers <country_tag>");
            apps::NativeWorldInspector inspector(Session());
            const auto country = inspector.Country(arguments.front());
            Require(static_cast<bool>(country), "unknown country");
            return inspector.DeclaredReadings(country, "dillen.country.modifier_readings");
        });
        console_.Register("combat_profile", [this](const auto& arguments) {
            Require(arguments.size() == 1, "Usage: combat_profile <leaf_force_id>");
            apps::NativeWorldInspector inspector(Session());
            const auto unit = inspector.MilitaryEntity("dillen.force.node", arguments.front());
            Require(static_cast<bool>(unit), "unknown force");
            return inspector.DeclaredReadings(unit, "dillen.force.combat_readings");
        });
        console_.Register("battles", [this](const auto&) {
            apps::NativeWorldInspector inspector(Session());
            std::string output = "Land encounters (explicit co-located formations)";
            for (const auto battle : inspector.Entities("dillen.battle"))
                output += "\n" + std::to_string(battle.value) + " " + inspector.Text(inspector.Field(battle, "dillen.battle.state", "status"))
                    + " hours=" + inspector.Text(inspector.Field(battle, "dillen.battle.state", "hours"));
            return output;
        });
        console_.Register("battle", [this](const auto& arguments) {
            Require(arguments.size() == 1, "Usage: battle <id>");
            apps::NativeWorldInspector inspector(Session());
            const auto battle = inspector.MilitaryEntity("dillen.battle", arguments.front());
            Require(static_cast<bool>(battle), "unknown battle");
            std::string output = "Battle " + std::to_string(battle.value);
            for (const auto* field : {"status", "hours", "attacker_lost", "defender_lost", "attacker_departed", "defender_departed", "shot_count", "hit_count", "strength_loss", "organisation_loss"})
                output += "\n" + std::string(field) + "=" + inspector.Text(inspector.Field(battle, "dillen.battle.state", field));
            for (const auto* role : {"attacker", "defender", "field"})
                output += "\n" + std::string(role) + "=" + inspector.Names(inspector.Related(battle, "dillen.battle." + std::string(role)));
            return output;
        });
        console_.Register("engage", [this](const auto& arguments) {
            Require(arguments.size() == 3, "Usage: engage <division_id> <enemy_division_id> <country_tag>");
            apps::NativeWorldInspector inspector(Session());
            const auto unit = inspector.MilitaryEntity("dillen.force.node", arguments[0]);
            const auto enemy = inspector.MilitaryEntity("dillen.force.node", arguments[1]);
            const auto actor = inspector.Country(arguments[2]);
            const auto world = inspector.Entities("dillen.world.state");
            Require(unit && enemy && actor && world.size() == 1, "invalid encounter identities");
            ApplyMilitaryCommand("dillen.combat::land", unit, {actor, enemy, world.front()});
            return resultText_;
        });
        console_.Register("access", [this](const auto& arguments) {
            Require(arguments.size() == 3 && (arguments[2] == "yes" || arguments[2] == "no"), "Usage: access <grantor_tag> <recipient_tag> yes|no");
            apps::NativeWorldInspector inspector(Session());
            const auto grantor = inspector.Country(arguments[0]);
            const auto recipient = inspector.Country(arguments[1]);
            Require(grantor && recipient, "unknown country");
            ApplyMilitaryCommand(arguments[2] == "yes" ? "dillen.diplomacy.passage::grant" : "dillen.diplomacy.passage::revoke", grantor, {recipient});
            return resultText_;
        });
        console_.Register("retreat", [this](const auto& arguments) {
            Require(arguments.size() == 3, "Usage: retreat <division_id> <province_id> <country_tag>");
            apps::NativeWorldInspector inspector(Session());
            const auto unit = inspector.MilitaryEntity("dillen.force.node", arguments[0]);
            const auto destination = inspector.Province(arguments[1]);
            const auto actor = inspector.Country(arguments[2]);
            Require(unit && destination && actor, "invalid withdrawal identities");
            ApplyMilitaryCommand("dillen.combat.retreat::land", unit, {actor, destination});
            return resultText_;
        });
        console_.Register("combat_demo", [this](const auto&) {
            const auto sample = PrepareLandEncounter();
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.combat::land", sample[0], {sample[2], sample[1], sample[3]})), resultText_);
            apps::NativeWorldInspector inspector(Session());
            return std::string("TEST FIXTURE: relocated formations and two exit controllers; not historical replay. CHI=") + std::to_string(sample[0].value)
                + " exit=" + inspector.Name(sample[5]) + " CHC=" + std::to_string(sample[1].value) + " exit=" + inspector.Name(sample[6])
                + ". Use battles, battle <id>, tick 1; defeated side uses retreat <division> <province> <tag>.";
        });
        console_.Register("move", [this](const auto& arguments) {
            Require(arguments.size() == 3, "Usage: move <force_id> <province_id> <country_tag>");
            apps::NativeWorldInspector inspector(Session());
            const auto force = inspector.MilitaryEntity("dillen.force.node", arguments[0]);
            const auto destination = inspector.Province(arguments[1]);
            const auto actor = inspector.Country(arguments[2]);
            Require(force && destination && actor, "unknown force, destination or actor");
            ApplyMilitaryCommand("dillen.force.movement::move", force, {actor, destination});
            return resultText_;
        });
        console_.Register("halt", [this](const auto& arguments) {
            Require(arguments.size() == 2, "Usage: halt <force_id> <country_tag>");
            apps::NativeWorldInspector inspector(Session());
            const auto force = inspector.MilitaryEntity("dillen.force.node", arguments[0]);
            const auto actor = inspector.Country(arguments[1]);
            Require(force && actor, "unknown force or actor");
            ApplyMilitaryCommand("dillen.force.movement::halt", force, {actor});
            return resultText_;
        });
        console_.Register("reparent", [this](const auto& arguments) {
            Require(arguments.size() == 3, "Usage: reparent <force_id> <parent_id> <country_tag>");
            apps::NativeWorldInspector inspector(Session());
            const auto force = inspector.MilitaryEntity("dillen.force.node", arguments[0]);
            const auto parent = inspector.MilitaryEntity("dillen.force.node", arguments[1]);
            const auto actor = inspector.Country(arguments[2]);
            Require(force && parent && actor, "unknown force, parent or actor");
            ApplyMilitaryCommand("dillen.force.commands::reparent", force, {actor, parent});
            return resultText_;
        });
        for (const auto& command : {std::string("join_attacker"), std::string("join_defender"), std::string("leave"), std::string("peace")})
            console_.Register(command, [this, command](const auto& arguments) {
                Require(arguments.size() == (command == "peace" ? 1 : 2), "Usage: " + command + " <war_key> [country_tag]");
                apps::NativeWorldInspector inspector(Session());
                const auto war = inspector.MilitaryEntity("dillen.war", arguments[0]);
                const auto participant = arguments.size() == 2 ? inspector.Country(arguments[1]) : kernel::EntityId{};
                Require(war && (command == "peace" || participant), "unknown war or participant");
                ApplyMilitaryCommand("dillen.war.commands::" + command, war, {participant});
                return resultText_;
            });
        console_.Register("economy", [this](const auto& arguments) {
            Require(unifiedSession_ && arguments.size() <= 1, "Usage: economy [country_tag]");
            apps::NativeWorldInspector inspector(Session());
            inspected_ = inspector.Country(arguments.empty() ? initialSubject_ : arguments.front());
            Require(static_cast<bool>(inspected_), "unknown country");
            panel_.Close();
            Rebuild();
            return inspector.Describe(inspected_);
        });
        console_.Register("invoke", [this](const auto& arguments) {
            Require(unifiedSession_ && arguments.size() >= 2,
                "Usage: invoke <frozen_program_name> <subject_entity_id> [role_entity_ids_in_declaration_order]");
            const auto identity = [this](const std::string& text, bool optional) {
                std::uint64_t number = 0;
                const auto parsed = std::from_chars(text.data(), text.data() + text.size(), number);
                Require(parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size(), "invalid entity identity");
                const kernel::EntityId entity{number};
                Require((optional && number == 0) || Session().World().Entities().Find(entity), "entity identity is not in this world");
                return entity;
            };
            const auto subject = identity(arguments[1], false);
            std::vector<kernel::EntityId> roles;
            for (std::size_t index = 2; index < arguments.size(); ++index) roles.push_back(identity(arguments[index], true));
            ApplyMilitaryCommand(arguments[0], subject, roles);
            return resultText_;
        });
        console_.Register("defection", [this](const auto& arguments) {
            Require(unifiedSession_ && arguments.empty(), "Usage: defection (read-only daily state)");
            return apps::NativeWorldInspector(Session()).DescribeDefection(apps::NativeWorldClockBinding().entity);
        });
        console_.Register("commander", [this](const auto& arguments) {
            Require(unifiedSession_ && arguments.size() == 1, "Usage: commander <entity_id>");
            std::uint64_t number = 0;
            const auto parsed = std::from_chars(arguments[0].data(), arguments[0].data() + arguments[0].size(), number);
            Require(parsed.ec == std::errc{} && parsed.ptr == arguments[0].data() + arguments[0].size(), "invalid commander identity");
            return apps::NativeWorldInspector(Session()).DescribeCommander(kernel::EntityId{number});
        });
        console_.Register("effect", [this](const auto& arguments) {
            Require(unifiedSession_ && arguments.size() >= 2, "Usage: effect <country_tag> <native effect body>");
            std::string body;
            for (std::size_t index = 1; index < arguments.size(); ++index) body += (body.empty() ? "" : " ") + arguments[index];
            const auto result = ApplyCountryEffect(arguments[0], body);
            Require(static_cast<bool>(result), resultText_);
            return apps::NativeWorldInspector(Session()).Audit().Summary();
        });
        console_.Register("call", [this](const auto& arguments) {
            if (!worldDate_ || arguments.empty() || arguments.size() > 2)
                return std::string("Usage in historical world: call <event_id> [subject_tag]");
            Open(arguments[0], arguments.size() > 1 ? arguments[1] : "", {}, false, true);
            return std::string("Queued independently at current tick; use pending / resume <sequence>");
        });
        console_.Register("pending", [this](const auto&) {
            std::string output;
            for (const auto& call : Session().Runtime().PendingContextCalls())
                output += "call=" + std::to_string(call.sequence) + " due=" + std::to_string(call.dueTick)
                    + " program=" + std::to_string(call.program.value) + "\n";
            return output.empty() ? std::string("No pending context calls") : output;
        });
        console_.Register("resume", [this](const auto& arguments) {
            std::uint64_t sequence = 0;
            if (arguments.size() != 1) return std::string("Usage: resume <call_sequence>");
            const auto& text = arguments.front();
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), sequence);
            if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || !sequence)
                return std::string("Invalid call sequence");
            Resume(sequence);
            return std::string("Resumed pending call ") + std::to_string(sequence);
        });
        console_.Register("tick", [this](const auto& arguments) {
            std::uint64_t count = 1, completed = 0;
            if (!worldDate_ || arguments.size() > 1
                || (!arguments.empty() && !apps::ParseNativeTickCount(arguments.front(), count)))
                return std::string("Historical world: tick [count], 1..1000000 explicit logical steps");
            std::string message;
            if (!host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), count, completed, message))
                return message + " | completed_ticks=" + std::to_string(completed);
            if (panel_.Data().ResolveBool("event.open")) panel_.Refresh(Session().Runtime(), Policy());
            Rebuild();
            return WorldStatus();
        });
        console_.Register("decision", [this](const auto& arguments) {
            if (!worldDate_ || arguments.size() != 2) return std::string("Usage in historical world: decision <id> <subject_tag>");
            Open(arguments[0], arguments[1], {}, true);
            return "Native Decision " + selection_ + " | " + currentSource_ + " | "
                + (panel_.Data().ResolveBool("event.ready") ? "executable" : panel_.Message());
        });
        console_.Register("save", [this](const auto& arguments) {
            if (arguments.size() != 1) return std::string("Usage: save <path>");
            persistence::RuntimePersistenceService persistence;
            std::vector<std::uint8_t> bytes;
            const auto result = persistence.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            std::ofstream output(arguments.front(), std::ios::binary | std::ios::trunc);
            output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            Require(static_cast<bool>(output), "cannot write save file");
            return "Saved bytes=" + std::to_string(bytes.size());
        });
        console_.Register("ai", [this](const auto& arguments) {
            if (!worldDate_ || arguments.size() != 1) return std::string("Usage: ai <country_tag>");
            return DescribeAI(arguments.front());
        });
        console_.Register("load", [this](const auto& arguments) {
            if (arguments.size() != 1) return std::string("Usage: load <path>");
            std::ifstream input(arguments.front(), std::ios::binary);
            Require(static_cast<bool>(input), "cannot read save file");
            const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
            persistence::RuntimePersistenceService persistence;
            const auto result = persistence.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            panel_.Close();
            RestoreNativePlayer();
            if (unifiedSession_) sessionMap_.Refresh(Session(), true);
            resultText_ = "Loaded authoritative world; reopen the Event to recheck eligibility.";
            return WorldStatus();
        });
    }

    host::StandaloneSessionConfig SessionConfiguration(const std::optional<parser::NativeStateDate>& date) const
    {
        host::StandaloneSessionConfig config;
        config.sources = {
            {"country_contracts", "Dillen-Game/country/contracts", 0, {}, "", {}},
            {"map_contracts", "Dillen-Game/map/contracts", 0, {}, "", {}},
            {"area_contracts", "Dillen-Game/map/area_contracts", 0, {}, "", {}},
            {"diplomacy_contracts", "Dillen-Game/diplomacy/contracts", 0, {}, "", {}},
            {"flag_decisions", "Dillen-Game/decisions", 0, {}, "decisions",
                {"NewCoreNativeEffectProbe.txt", "global_flags.dsource", "packages/global_flag_decisions.dpackage"}},
            {"fleet", "Dillen-Game/events", 0, {}, "",
                {"PrideOfTheFleet.txt", "pride_of_the_fleet.dsource", "packages/fleet_events.dpackage"}},
            {"script_contracts", "Dillen-Game/common/contracts", 0, {}, "", {}},
            {"calendar_contracts", "Dillen-Game/common/static_contracts", 0, {}, "", {}},
            {"global_flags", "Dillen-Game/events", 0, {}, "",
                {"NewCoreNativeEffectProbe.txt", "global_flags.dsource", "packages/global_flag_events.dpackage"}},
            {"test_state", "Project-Dillen/tests/fixtures/native_event_session", 0, {}, "", {}},
            {"demo", "Project-Dillen/demo/event_test/content", 0, {}, "", {}},
            {"event_gui", "Dillen-Game/presentation/events", 0, {}, "", {}},
            {"native_interface", "Dillen-Game/presentation/interface", 0, {}, "",
                {"core.dasset", "eu3dialog.dasset", "eventwindow.dasset", "packages/native_events.dpackage"}},
            {"fonts", "Dillen-Game/presentation/fonts", 0, {}, "", {}},
            {"test_gui", "Project-Dillen/demo/event_test/presentation", 0, {}, "", {}}
        };
        config.rulesets.root = {kernel::StableRulesetId("dillen.demo.event_test.root"), "dillen.demo.event_test.root", 1};
        if (date)
        {
            auto world = apps::NativeWorldSessionConfig("Dillen-Game", *date, unifiedSession_);
            for (const auto& source : config.sources)
                if (source.name == "event_gui" || source.name == "native_interface"
                    || source.name == "fonts" || source.name == "test_gui")
                    world.sources.push_back(source);
            config = std::move(world);
            // The debug harness re-binds documents and compiles effects
            // against their operator tables after Start.
            config.nativeSourceRetention = host::NativeSourceRetention::All;
            config.sources.push_back({"decision_gui", "Dillen-Game/presentation/decisions", 0, {}, "", {}});
            config.sources.push_back({"native_decision_interface", "Dillen-Game/presentation/interface", 0, {}, "",
                {"country_diplomacy.dasset", "country_diplomacy_sprites.dasset", "packages/native_decisions.dpackage"}});
        }
        return config;
    }

    static std::unique_ptr<host::StandaloneSession> StartSession(const host::StandaloneSessionConfig& config)
    {
        host::StandaloneSessionReport report;
        auto candidate = std::make_unique<host::StandaloneSession>();
        if (!candidate->Start(config, report))
        {
            for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
            throw std::runtime_error(report.message);
        }
        return candidate;
    }

    void Load(std::unique_ptr<host::StandaloneSession> candidate = {})
    {
        const bool reusePresentation = candidate != nullptr;
        if (!candidate) candidate = StartSession(SessionConfiguration(worldDate_));
        if (reusePresentation)
            Require(candidate->PresentationFingerprint() == Session().PresentationFingerprint(),
                "presentation content changed; restart the application to reload its assets");
        const auto initialPlayer = FindSubject(initialSubject_, candidate.get());
        Require(candidate->World().Entities().All().at(initialPlayer).type == kernel::StableEntityTypeId("dillen.country"),
            "initial player must be a declared country");
        if (worldDate_)
        {
            const auto initialized = apps::InitializeNativePlayer(*candidate, initialPlayer);
            Require(static_cast<bool>(initialized), "native player/control initialization failed: " + initialized.effects.message);
        }
        panel_.Close();
        input_ = {};
        list_ = {};
        buttonEffects_.clear();
        budgetFailure_ = false;
        lastAction_ = {};
        lastResult_ = {};
        session_ = std::move(candidate);
        ++sessionGeneration_;
        if (unifiedSession_) sessionMap_.Bind(Session());
        if (!worldDate_) Require(Session().Catalog().ContextProgramCount() == 5, "test must freeze exactly five declared programs");
        subject_ = FindSubject(initialSubject_);
        player_ = subject_;
        inspected_ = unifiedSession_ ? subject_ : kernel::EntityId{};
        CancelInput();
        if (reusePresentation)
        {
            std::set<fs::path> activeSources;
            std::vector<std::shared_ptr<const parser::NativeSourceDocument>> documents(
                Session().NativeSources().begin(), Session().NativeSources().end());
            for (const auto& document : documents) activeSources.insert(fs::weakly_canonical(document->source.PhysicalPath()));
            for (const auto& document : nativeDocuments_)
                if (activeSources.insert(fs::weakly_canonical(document->source.PhysicalPath())).second) documents.push_back(document);
            nativeDocuments_ = std::move(documents);
            Open("1001", initialSubject_);
            console_.Print("New game ready: " + WorldStatus());
            return;
        }
        undefinedDiagnostic_.clear();
        if (!worldDate_) for (const auto& document : Session().NativeSources())
        {
            parser::DiagnosticBag diagnostics;
            std::vector<authoring::BoundNativeInteraction> bound;
            const bool accepted = authoring::BindNativeSourceDocument(*document, bound, diagnostics, &Session().StaticDefinitions());
            if (document->bindingName == "demo.event_test.undefined")
            {
                Require(!accepted && bound.empty(), "undefined business unexpectedly compiled");
                for (const auto& diagnostic : diagnostics.All())
                    if (diagnostic.code == "native_binding.effect_undefined")
                        undefinedDiagnostic_ = parser::FormatDiagnostic(diagnostic, std::string(document->source.VirtualPath()));
            }
            else
            {
                Require(accepted
                    && authoring::ResolveNativeInteractionPredicates(bound, Session().Catalog(), diagnostics)
                    && authoring::ResolveNativeInteractionEffects(bound, Session().Catalog(), diagnostics),
                    "a declared interactive test failed strict semantic binding");
            }
        }
        if (!worldDate_) Require(!undefinedDiagnostic_.empty(), "expected source-linked undefined Effect error is missing");
        std::string message;
        Require(localisation_.Load("Dillen-Game/localisation", "Dillen-Game/localisation/load_order.tsv",
            "Dillen-Game/localisation/excluded_entries.tsv", message), message);
        LoadNativePreviews();
        console_.Print("CSV files=" + std::to_string(localisation_.FileCount()) + " | entries=" + std::to_string(localisation_.Entries().size())
            + " | encoding/CSV diagnostics=" + std::to_string(localisation_.Diagnostics().size()));
        for (const auto& key : {"EVTNAME400", "EVTDESC400", "EVTOPTA400", "EVTNAME401", "EVTDESC401", "EVTOPTA401"})
            Require(localisation_.Find(key) && localisation_.Find(key)->valid, "real fleet localisation is missing");
        Require(assets_.Load(Session().PresentationAssets(), message) == presentation::GuiAssetCatalogStatus::Ok, message);
        Require(templateGroups_.LoadFile("Dillen-Game/common/event_temp.txt", message), message);
        for (const auto& window : assets_.Interpreter().Windows())
            Require(window.defaultLayout || window.layoutVariant.empty() || templateGroups_.Contains(window.layoutVariant),
                "undefined GUI template group: " + window.layoutVariant);
        Require(assets_.Interpreter().FindWindow("dillen_event_panel") == nullptr, "test-only layout leaked into native presentation");
        Require(eventWindow_.Bind(assets_.Interpreter(), "EventWindow"), "native EventWindow is missing");
        Require(controls_.Bind(assets_.Interpreter(), "dillen_event_test_controls"), "test controls are missing");
        Require(background_.Bind(assets_.Interpreter(), "dillen_event_test_background"), "test background is missing");
        Require(sessionControls_.Bind(assets_.Interpreter(), "dillen_world_session_controls"), "session controls are missing");
        Require(consoleWindow_.Bind(assets_.Interpreter(), "dillen_debug_console"), "console layout is missing");
        data_.Clear();
        for (const auto& value : controls_.Definition()->staticValues) data_.Set(value.name, value.value);
        std::set<std::string> styles;
        std::function<void(const gui::WidgetDefinition&)> collectFonts = [&](const auto& definition) {
            if (!definition.font.empty()) styles.insert(definition.font);
            for (const auto& child : definition.children) collectFonts(child);
        };
        for (const auto& window : assets_.Interpreter().Windows())
            if (window.name == "EventWindow" || window.name == "diplomatic_decision_entry") collectFonts(window);
        collectFonts(*controls_.Definition());
        collectFonts(*background_.Definition());
        collectFonts(*consoleWindow_.Definition());
        std::string repertoire;
        for (const auto& document : nativeDocuments_)
            for (const auto& interaction : document->interactions)
            {
                repertoire += Localize(interaction.identity);
                const auto collect = [&](const auto& fields) {
                    for (const auto& field : fields)
                    {
                        if (field.role != parser::NativeInteractionFieldRole::Data || !field.entry || !field.entry->value
                            || field.entry->value->kind != syntax::NodeKind::Scalar) continue;
                        auto value = std::string(field.entry->value->scalar.text);
                        if (field.entry->value->scalar.kind == syntax::TokenKind::QuotedString) value = syntax::DecodeQuotedString(value);
                        repertoire += Localize(value);
                    }
                };
                collect(interaction.fields);
                for (const auto& choice : interaction.choices) collect(choice.fields);
            }
        fonts_.Load(Session().PresentationAssets(), assets_.Interpreter(), styles, repertoire);
        for (const auto& page : fonts_.Pages())
        {
            textures_[page.first] = {page.second.width, page.second.height, page.second.rgba};
            if (renderer_.IsOpen()) Upload(page.first);
        }
        resultText_ = "测试世界已按显式声明初始化；未定义样例未登记为可执行程序。";
        Open(worldDate_ ? "1001" : "400");
        console_.Print(WorldStatus());
        console_.Print("world | save <path> | load <path> | event <id> [subject_tag] [player_tag]");
        if (worldDate_) console_.Print("tick [count]: explicit logical hours; world displays the saved clock anchor plus authoritative tick");
        if (worldDate_) console_.Print("decision new_deal USA: native Decision button; permanent instance only, no economic formulas");
        if (worldDate_) console_.Print("call <event_id> [subject_tag] | pending | resume <sequence>: saved pending choices, no automatic choice");
        if (worldDate_) console_.Print("event 18050 province:630 CHI | call 18050 province:630: explicit province subject, current or explicit player template");
        if (unifiedSession_) console_.Print("country <tag> | province <id> | audit | effect <tag> <body> | newgame <date> <tag> | gaps | close");
        if (unifiedSession_) console_.Print("invoke <frozen_program> <subject_entity_id> [role_entity_ids...]: declared programs only; 0 explicitly omits an optional role");
        if (unifiedSession_) console_.Print("economy [tag] | effect <tag> production_share = 0.5 research_allocation = 1 queue_building = land_fort queue_research = militia_smallarms");
        if (unifiedSession_) console_.Print("effect <tag> queue_building_at = { province = <id> building = land_fort }: on-site one-level construction; requires owned/control, capacity and explicit inventory");
    }

    void NewGame(const std::string& dateText, const std::string& playerTag)
    {
        Require(!Loading(), "a new world is already loading");
        parser::NativeStateDate date;
        Require(unifiedSession_ && apps::ParseNativeWorldDate(dateText, date), "newgame requires a positive year.month.day and explicit player tag");
        const auto selectedPlayer = FindSubject(playerTag);
        Require(Session().World().Entities().All().at(selectedPlayer).type == kernel::StableEntityTypeId("dillen.country"),
            "newgame player must be a declared country");
        Require(assets_.Interpreter().FindWindow("EventWindow", Context(data_, selectedPlayer)) != nullptr,
            "newgame player has no unique declared Event GUI template: " + playerTag);
        host::WorldClockReading clock;
        std::string message;
        const auto binding = apps::NativeWorldClockBinding();
        Require(host::ReadWorldClock(Session().Runtime(), binding, clock, message), message);
        const auto* definition = Session().StaticDefinitions().Find(clock.calendar);
        Require(definition != nullptr, "newgame calendar definition missing");
        kernel::FixedCalendar calendar;
        calendar.unitsPerDay = static_cast<std::uint64_t>(std::get<std::int64_t>(definition->fields.at(binding.unitsPerDayField).data));
        calendar.unitsPerTick = static_cast<std::uint64_t>(std::get<std::int64_t>(definition->fields.at(binding.unitsPerTickField).data));
        for (const auto& length : std::get<kernel::MechanismValue::List>(definition->fields.at(binding.monthLengthsField).data))
            calendar.monthLengths.push_back(static_cast<std::uint64_t>(std::get<std::int64_t>(length.data)));
        std::uint64_t units = 0;
        Require(calendar.Encode({date.year, date.month, date.day, 0}, units, message), message);
        pendingDate_ = date;
        pendingPlayer_ = playerTag;
        auto configuration = SessionConfiguration(date);
        restart_ = std::async(std::launch::async, [configuration = std::move(configuration)] {
            return StartSession(configuration);
        });
        CancelInput();
        resultText_ = "Loading historical world in background. Map navigation remains available; world commands are paused.";
        Rebuild();
    }

    bool Loading() const { return restart_.valid(); }

    void PollRestart()
    {
        if (!Loading() || restart_.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready) return;
        const auto previousDate = worldDate_;
        const auto previousPlayer = initialSubject_;
        try
        {
            auto candidate = restart_.get();
            worldDate_ = pendingDate_;
            initialSubject_ = pendingPlayer_;
            Load(std::move(candidate));
        }
        catch (const std::exception& error)
        {
            worldDate_ = previousDate;
            initialSubject_ = previousPlayer;
            resultText_ = std::string("New game failed; current session retained: ") + error.what();
            console_.Print(resultText_);
            Rebuild();
        }
    }

    void CheckSession()
    {
        Require(unifiedSession_ && worldDate_.has_value(), "session check needs a historical world");
        CheckMapInput();
        persistence::RuntimePersistenceService persistence;
        std::vector<std::uint8_t> baseline, restored;
        const auto initialSave = persistence.Save(Session().Runtime(), baseline);
        Require(static_cast<bool>(initialSave), "cannot save initial session: " + initialSave.message + " " + initialSave.codec.message);
        const auto initial = PoliticalValue("neutrality");
        const auto initialPalette = sessionMap_.Palette();
        Require(sessionMap_.Resolved() > 10000 && sessionMap_.Stamp().revision == Session().World().Revision(),
            "map did not bind the actual historical session");
        Open("1001", "JAP");
        Require(PlayerTag() == initialSubject_ && EntityTag(subject_) == "JAP",
            "opening another subject's event changed the session player");
        Open("1001", initialSubject_);
        ClickOption(0);
        Require(lastResult_ && PoliticalValue("neutrality") == initial - 3.0, "native button did not update this session");
        Rebuild();
        const auto political = kernel::StableComponentTypeId("dillen.country.political_values");
        const auto valuesSlot = Session().Catalog().ResolveComponentFieldSlot(political, 1, "values");
        const auto* mapped = sessionMap_.View().World().Components().Find(subject_, political);
        Require(valuesSlot && mapped && std::get<kernel::MechanismValue::Object>(mapped->values.at(valuesSlot->value).data).at("neutrality")
            == kernel::MechanismValue(initial - 3.0), "map retained a different authoritative world after the GUI effect");
        Open("1001", initialSubject_, {}, false, true);
        std::uint64_t completed = 0;
        std::string message;
        Require(host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), 25, completed, message), message);
        Rebuild();
        Require(Session().Runtime().PendingContextCalls().size() == 1 && sessionMap_.Stamp().tick == 25,
            "map, clock and pending calls do not share one session");
        const auto oldSession = session_.get();
        const auto oldGeneration = sessionGeneration_;
        for (const auto& invalid : {std::pair<std::string, std::string>{"1936.2.30", initialSubject_},
            {"1936.1.1", "UNKNOWN"}})
        {
            bool rejected = false;
            try { NewGame(invalid.first, invalid.second); }
            catch (const std::exception&) { rejected = true; }
            Require(rejected && session_.get() == oldSession && sessionGeneration_ == oldGeneration
                && Session().World().Tick() == 25 && Session().Runtime().PendingContextCalls().size() == 1,
                "invalid startup arguments destroyed the running session");
        }
        const auto fallbackContext = Context(data_, FindSubject("USA"));
        const auto* fallbackWindow = assets_.Interpreter().FindWindow("EventWindow", fallbackContext);
        Require(fallbackWindow && fallbackWindow->defaultLayout
            && assets_.Interpreter().ValidateWindowSprites("EventWindow", fallbackContext, message),
            "registered player without a dedicated layout cannot use the explicit default: " + message);
        host::StandaloneSession failed;
        host::StandaloneSessionReport failure;
        auto invalidConfiguration = apps::NativeWorldSessionConfig("Dillen-Game", *worldDate_, true);
        invalidConfiguration.sources.front().root /= "__missing_session_source__";
        Require(!failed.Start(invalidConfiguration, failure) && !failed.IsReady()
            && failure.status == host::StandaloneSessionStatus::InvalidConfiguration, "failed load published a partial world");
        Require(static_cast<bool>(persistence.Load(Session().Runtime(), baseline)), "cannot restore initial session");
        panel_.Close();
        sessionMap_.Refresh(Session(), true);
        Rebuild();
        Require(sessionMap_.Stamp().tick == 0 && PoliticalValue("neutrality") == initial
            && Session().Runtime().PendingContextCalls().empty(), "save restore left stale map or pending state");
        Open("1001");
        ClickOption(0);
        const auto staleAction = lastAction_;
        Open("1001", initialSubject_, {}, false, true);
        Require(host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), 25, completed, message), message);
        ClickControl("session_restart");
        Require(Loading() && session_.get() == oldSession && Session().World().Tick() == 25,
            "background load replaced the active world before Ready");
        const auto waitingRevision = Session().World().Revision();
        ClickOption(0);
        Require(Session().World().Revision() == waitingRevision, "world command executed while a replacement world was loading");
        bool duplicateRejected = false;
        try { NewGame("1936.1.1", initialSubject_); }
        catch (const std::exception&) { duplicateRejected = true; }
        Require(duplicateRejected, "a second restart was accepted while already loading");
        std::size_t loadingFrames = 0;
        while (Loading())
        {
            PollRestart();
            if (sessionMap_.IsOpen())
            {
                SDL_PumpEvents();
                Draw(frameWidth, frameHeight);
                SDL_GL_SwapWindow(SDL_GL_GetCurrentWindow());
            }
            ++loadingFrames;
            SDL_Delay(10);
        }
        Require(loadingFrames > 1, "background loading never returned to the presentation loop");
        Require(sessionGeneration_ == oldGeneration + 1 && session_.get() != oldSession
            && Session().World().Tick() == 0 && PoliticalValue("neutrality") == initial
            && Session().Runtime().PendingContextCalls().empty() && PlayerTag() == initialSubject_,
            "new game inherited the previous session state");
        const auto revision = Session().World().Revision();
        Require(!panel_.Submit(staleAction, Session().Runtime(), 0, Policy()) && Session().World().Revision() == revision,
            "an old window action executed against the replacement session");
        Require(static_cast<bool>(persistence.Save(Session().Runtime(), restored)) && baseline == restored
            && initialPalette == sessionMap_.Palette(), "repeated historical start changed authority or map projection");
        Require(!InitializationGaps().empty(), "initialization diagnostics are not available");
        std::cout << "ROUND1 PASS: explicit date/player, one world for map/native GUI, map input routing, effect visibility, clock/pending state, invalid start rejection, responsive staged restart, stale action rejection, byte-identical restart.\n"
            << WorldStatus() << '\n' << InitializationGaps() << '\n';
    }

    runtime::SemanticTransactionResult ApplyMilitaryCommand(const std::string& program, kernel::EntityId subject,
        const std::vector<kernel::EntityId>& roles)
    {
        Require(unifiedSession_ && !Loading(), "military commands require a ready historical session");
        const auto* entity = Session().World().Entities().Find(subject);
        Require(entity != nullptr, "unknown command subject");
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            entity->type.value, subject.value, {}};
        for (const auto role : roles)
        {
            const auto* target = Session().World().Entities().Find(role);
            if (target) arguments.roles.push_back(std::vector<kernel::MechanismReference>{{
                kernel::MechanismReferenceKind::Entity, target->type.value, role.value}});
            else arguments.roles.push_back(std::nullopt);
        }
        const auto result = Session().Runtime().ApplyContextProgram(kernel::StableContextProgramId(program), std::nullopt,
            arguments, Session().World().Tick(), Policy());
        resultText_ = result ? "Committed: " + program : "Rejected: " + program + " | "
            + (result.effects.message.empty() ? result.precondition.message : result.effects.message);
        Rebuild();
        return result;
    }

    void CheckSimulation()
    {
        Require(unifiedSession_ && worldDate_.has_value(), "simulation check requires the historical session");
        apps::NativeWorldInspector inspector(Session());
        const auto country = inspector.Country("CHI");
        persistence::RuntimePersistenceService persistence;
        const auto save = [&]() {
            std::vector<std::uint8_t> bytes;
            const auto result = persistence.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            const auto result = persistence.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
        };
        const auto number = [&](const std::string& field) {
            const auto* value = inspector.Field(country, "dillen.country.daily", field);
            Require(value != nullptr, "daily state missing");
            if (const auto* integer = std::get_if<std::int64_t>(&value->data)) return static_cast<double>(*integer);
            return std::get<double>(value->data);
        };
        const auto periodCount = [&](const std::string& field) {
            const auto type = kernel::StableMechanismTypeId("dillen.world.daily");
            const auto slot = Session().Catalog().ResolveFieldSlot(type, 1, field);
            const auto& instances = Session().Runtime().Query().Mechanisms().FindByType(type);
            Require(slot.has_value() && instances.size() == 1, "daily counter binding is absent or ambiguous");
            const auto* value = Session().Runtime().Query().Mechanisms().FindField(instances.front(), *slot);
            Require(value && std::holds_alternative<std::int64_t>(value->data), "daily counter has invalid type");
            return std::get<std::int64_t>(value->data);
        };
        const auto advance = [&](std::uint64_t hours) {
            std::string message;
            std::uint64_t completed = 0;
            Require(host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), hours, completed, message)
                && completed == hours, "simulation clock failed: " + message);
            for (const auto& invocation : Session().Runtime().LastTickAlgorithms().invocations)
                Require(static_cast<bool>(invocation), "simulation algorithm failed: " + invocation.message
                    + " at " + std::to_string(invocation.sourceSpan.begin.line));
        };
        const auto baseline = save();
        Require(inspector.Describe(country).find("awaiting first daily update") != std::string::npos,
            "initial inspection presented uncomputed IC as a computed value");
        Require(!Session().Catalog().FindContextProgram(kernel::StableContextProgramId("dillen.events::1000141")),
            "deferred conquer Event was silently registered");
        bool deferredCallRejected = false;
        try
        {
            deferredCallRejected = !ApplyCountryEffect("CHI", "neutrality = -1 country_event = 1000141");
        }
        catch (const std::exception&)
        {
            deferredCallRejected = true;
        }
        Require(deferredCallRejected && save() == baseline,
            "deferred conquer call mutated the world or bypassed strict registration");
        const auto initialStocks = *inspector.Field(country, "dillen.country.stockpiles", "amounts");
        advance(23);
        Require(number("day_updates") == 0 && periodCount("days") == 0,
            "country day update ran before the day boundary");
        advance(1);
        Require(number("day_updates") == 1 && number("ic") >= 5 && number("observed_provinces") > 0,
            "daily country aggregation failed: updates=" + std::to_string(number("day_updates"))
                + " ic=" + std::to_string(number("ic")) + " provinces=" + std::to_string(number("observed_provinces")));
        Require(periodCount("days") == 1 && periodCount("months") == 0 && periodCount("years") == 0
            && inspector.Describe(country).find("awaiting first daily update") == std::string::npos,
            "ordinary day changed monthly/yearly counters or left inspection uncomputed");
        if (!inspector.Member(&initialStocks, "energy"))
            Require(!inspector.Member(inspector.Field(country, "dillen.country.stockpiles", "amounts"), "energy")
                && number("available_ic") == 0, "missing historical inventory was invented");
        restore(baseline);
        kernel::WorldTransaction explicitTestFunding;
        const auto stocksType = kernel::StableComponentTypeId("dillen.country.stockpiles");
        const auto stockSlot = Session().Catalog().ResolveComponentFieldSlot(stocksType, 1, "amounts");
        Require(stockSlot.has_value(), "stock field missing");
        explicitTestFunding.commands.push_back(kernel::WorldCommand::SetComponentField(country, stocksType, *stockSlot,
            kernel::MechanismValue(kernel::MechanismValue::Object{
                {"energy", kernel::MechanismValue(1000.0)}, {"metal", kernel::MechanismValue(1000.0)},
                {"rare_materials", kernel::MechanismValue(1000.0)}, {"crude_oil", kernel::MechanismValue(1000.0)}})));
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(explicitTestFunding, Session().World().Tick())),
            "explicit test funding failed");
        Require(static_cast<bool>(ApplyCountryEffect("CHI",
            "production_share = 0.5 research_allocation = 1 queue_building = land_fort queue_building = air_base queue_research = militia_smallarms")),
            "native project admission failed");
        const auto queued = save();
        Require(!ApplyCountryEffect("CHI", "production_share = 1.5") && save() == queued,
            "invalid allocation was not rejected atomically");
        Require(!ApplyCountryEffect("CHI", "queue_building = land_fort production_share = 1.5") && save() == queued,
            "failed multi-effect admission retained a queued item or consumed its identity");
        Require(!ApplyCountryEffect("CHI", "research_allocation = -1") && save() == queued,
            "negative research allocation was accepted");
        Require(!ApplyCountryEffect("CHI", "queue_research = militia_smallarms") && save() == queued,
            "duplicate research admission was not rejected atomically");
        Require(static_cast<bool>(ApplyCountryEffect("CHI", "cancel_project = 1")), "project cancellation failed");
        const auto& remaining = std::get<kernel::MechanismValue::List>(
            inspector.Field(country, "dillen.country.projects", "production")->data);
        Require(remaining.size() == 1 && std::get<kernel::MechanismValue::Object>(remaining.front().data).at("id")
            == kernel::MechanismValue(std::int64_t{2}), "cancellation changed the surviving project identity or order");
        restore(queued);
        Require(static_cast<bool>(ApplyCountryEffect("CHI", "production_share = 0.1")), "limited production allocation failed");
        advance(24);
        const auto& limited = std::get<kernel::MechanismValue::List>(
            inspector.Field(country, "dillen.country.projects", "production")->data);
        Require(limited.size() == 2
            && std::get<double>(std::get<kernel::MechanismValue::Object>(limited[0].data).at("progress").data) > 0.0
            && std::get<double>(std::get<kernel::MechanismValue::Object>(limited[1].data).at("progress").data) == 0.0,
            "ordered production did not exhaust the limited allocation on the first project");
        restore(queued);
        advance(24);
        Require(number("available_ic") > 0, "explicit resources did not fund IC");
        const auto* production = inspector.Field(country, "dillen.country.projects", "production");
        Require(production && std::get<kernel::MechanismValue::List>(production->data).size() == 2,
            "production queue lost an unfinished project");
        const auto changed = save();
        advance(24);
        const auto continued = save();
        restore(changed);
        Require(save() == changed, "simulation save/load/save changed bytes");
        advance(24);
        Require(save() == continued, "simulation continuation diverged after reload");
        restore(queued);
        const auto projectsType = kernel::StableComponentTypeId("dillen.country.projects");
        const auto queueValue = [&](const std::string& field) {
            return std::get<kernel::MechanismValue::List>(inspector.Field(country, "dillen.country.projects", field)->data);
        };
        auto completingProduction = queueValue("production");
        for (auto& item : completingProduction.MutableItems())
        {
            auto& record = std::get<kernel::MechanismValue::Object>(item.data);
            const auto& key = std::get<std::string>(record.at("key").data);
            const auto* definition = Session().StaticDefinitions().Find(kernel::StableStaticDefinitionTypeId("dillen.building.definition"),
                "dillen.building." + key);
            Require(definition != nullptr, "production test Definition missing");
            record.at("progress") = kernel::MechanismValue(static_cast<double>(std::get<std::int64_t>(definition->fields.at("time").data)) - 0.5);
        }
        auto completingResearch = queueValue("research");
        std::get<kernel::MechanismValue::Object>(completingResearch.front().data).at("progress") = kernel::MechanismValue(99.5);
        const auto previousLevel = std::get<std::int64_t>(std::get<kernel::MechanismValue::Object>(
            inspector.Field(country, "dillen.country.projects", "levels")->data).at("militia_smallarms").data);
        kernel::WorldTransaction completionFixture;
        for (const auto& assignment : {std::pair<std::string, kernel::MechanismValue>{"production", kernel::MechanismValue(completingProduction)},
                {"research", kernel::MechanismValue(completingResearch)}})
        {
            const auto slot = Session().Catalog().ResolveComponentFieldSlot(projectsType, 1, assignment.first);
            Require(slot.has_value(), "project field missing");
            completionFixture.commands.push_back(kernel::WorldCommand::SetComponentField(country, projectsType, *slot, assignment.second));
        }
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(completionFixture, Session().World().Tick())),
            "explicit near-completion test fixture failed");
        advance(24);
        Require(queueValue("production").empty() && queueValue("completed").size() == 2,
            "production completion did not preserve both ordered items");
        Require(queueValue("research").size() == 1 && std::get<std::int64_t>(std::get<kernel::MechanismValue::Object>(
                inspector.Field(country, "dillen.country.projects", "levels")->data).at("militia_smallarms").data) == previousLevel + 1,
            "research completion did not increment the level and requeue the next level");
        restore(queued);
        const auto lifecycleType = kernel::StableComponentTypeId("dillen.country.lifecycle");
        const auto exileSlot = Session().Catalog().ResolveComponentFieldSlot(lifecycleType, 1, "government_in_exile");
        Require(exileSlot.has_value(), "exile field missing");
        kernel::WorldTransaction exileFixture;
        exileFixture.commands.push_back(kernel::WorldCommand::SetComponentField(country, lifecycleType, *exileSlot,
            kernel::MechanismValue(true)));
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(exileFixture, Session().World().Tick())), "exile test fixture failed");
        advance(24);
        Require(queueValue("production").empty() && queueValue("completed").empty(),
            "exiled production was updated before queue cancellation");
        for (const auto& date : {host::CalendarDate{1936, 2, 28, 0}, host::CalendarDate{1936, 12, 31, 0}})
        {
            restore(baseline);
            std::string message;
            const auto binding = apps::NativeWorldClockBinding();
            const auto initialized = Session().Catalog().ResolveComponentFieldSlot(binding.component,
                binding.schemaVersion, binding.initializedField);
            Require(initialized.has_value(), "clock initialized field missing");
            kernel::WorldTransaction resetAnchor;
            resetAnchor.commands.push_back(kernel::WorldCommand::SetComponentField(binding.entity,
                binding.component, *initialized, kernel::MechanismValue(false)));
            Require(static_cast<bool>(Session().Runtime().ApplyImmediate(resetAnchor, Session().World().Tick())),
                "test clock anchor reset failed");
            Require(host::InitializeWorldClock(Session().Runtime(), {binding, date}, message), message);
            advance(24);
            host::WorldClockReading reading;
            Require(host::ReadWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), reading, message), message);
            Require(reading.date.day == 1 && number("day_updates") == 1
                && (date.month == 2 ? reading.date.month == 3 : reading.date.month == 1 && reading.date.year == 1937),
                "daily/monthly/yearly calendar boundary failed");
            Require(periodCount("days") == 1 && periodCount("months") == 1
                && periodCount("years") == (date.month == 12 ? 1 : 0),
                "monthly/yearly mechanism counters did not follow the calendar boundary");
        }
        restore(changed);
        sessionMap_.Refresh(Session(), true);
        inspected_ = country;
        panel_.Close();
        resultText_ = "Round 4 checkpoint: explicit test funding; conquer deferred and strictly rejected.";
        Rebuild();
        std::cout << "ROUND4 DAILY/QUEUE PASS: explicit inventory, ordered projects, atomic admission, day/month/year counters, strict deferred-call rejection, byte-identical continuation.\n"
            << inspector.Describe(country) << '\n';
    }


    void CheckPortGeography()
    {
        apps::NativeWorldInspector inspector(Session());
        const auto type = kernel::StableStaticDefinitionTypeId("dillen.map.port.definition");
        std::map<std::int64_t, kernel::EntityId> provinces;
        for (const auto province : inspector.Entities("dillen.map.region"))
        {
            const auto* source = inspector.Field(province, "dillen.map.geography", "source_id");
            Require(source && std::holds_alternative<std::int64_t>(source->data), "province source identity missing");
            Require(provinces.emplace(std::get<std::int64_t>(source->data), province).second,
                "province source identity is not unique");
        }
        std::size_t definitions = 0;
        for (const auto& definition : Session().StaticDefinitions().All())
        {
            if (definition.type != type) continue;
            ++definitions;
            const auto provinceId = std::get<std::int64_t>(definition.fields.at("from").data);
            const auto& targets = std::get<kernel::MechanismValue::List>(definition.fields.at("to").data);
            Require(targets.size() == 1, "port geography requires exactly one sampled sea");
            const auto seaId = std::get<std::int64_t>(targets.front().data);
            Require(provinces.count(provinceId) && provinces.count(seaId), "port geography refers to an absent province");
            const auto province = provinces.at(provinceId);
            const auto sea = provinces.at(seaId);
            Require(*inspector.Field(province, "dillen.map.geography", "is_sea") == kernel::MechanismValue(std::int64_t{0})
                && *inspector.Field(sea, "dillen.map.geography", "is_sea") == kernel::MechanismValue(std::int64_t{1}),
                "port relation contradicts authoritative land/sea classification");
            Require(inspector.Related(province, "dillen.map.port_sea") == std::vector<kernel::EntityId>{sea},
                "frozen port definition and relation disagree");
            Require(std::get<std::int64_t>(definition.fields.at("position_line").data) > 0
                && definition.fields.at("source_file") == kernel::MechanismValue(std::string("map/source/positions.txt")),
                "port geography lost source provenance");
        }
        Require(definitions > 0, "native port geography was not mounted");
        std::cout << "ROUND8 PORT GEOGRAPHY PASS: " << definitions
            << " frozen point-sampled links, authoritative region identities and retained source locations.\n";
    }


    void CheckRoundNineReadDependencies()
    {
        using Value = kernel::MechanismValue;
        apps::NativeWorldInspector inspector(Session());
        persistence::RuntimePersistenceService persistence;
        const auto save = [&]() {
            std::vector<std::uint8_t> bytes;
            const auto result = persistence.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            const auto result = persistence.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
        };
        const auto initial = save();
        const std::set<std::string> importedAir = {
            "cas", "flying_bomb", "interceptor", "multi_role", "naval_bomber",
            "rocket_interceptor", "strategic_bomber", "tactical_bomber", "transport_plane"};
        std::size_t airDefinitions = 0, resolvedWings = 0, lawDefinitions = 0, ministerSources = 0, lawSources = 0;
        const auto definitionFor = [&](const Value& value) {
            const auto* reference = std::get_if<kernel::MechanismReference>(&value.data);
            Require(reference && reference->kind == kernel::MechanismReferenceKind::StaticDefinition,
                "read dependency lost its typed definition reference");
            const auto* definition = Session().StaticDefinitions().Find(kernel::StaticDefinitionId{reference->value});
            Require(definition != nullptr, "read dependency references a missing definition");
            return definition;
        };
        for (const auto& definition : Session().StaticDefinitions().All())
        {
            if (definition.type == kernel::StableStaticDefinitionTypeId("dillen.law.definition")) ++lawDefinitions;
            if (definition.type != kernel::StableStaticDefinitionTypeId("dillen.unit.definition")) continue;
            const auto key = std::get<std::string>(definition.fields.at("source_key").data);
            if (!importedAir.count(key)) continue;
            Require(definition.fields.at("type") == Value("air"), "imported air unit has wrong branch");
            ++airDefinitions;
        }
        Require(airDefinitions == importedAir.size() && lawDefinitions > 0, "air/law catalog incomplete");
        for (const auto unit : inspector.Entities("dillen.force.node"))
        {
            if (*inspector.Field(unit, "dillen.force.node", "kind") != Value("wing")) continue;
            const auto* type = inspector.Member(inspector.Field(unit, "dillen.force.node", "values"), "type");
            if (!type) continue;
            const auto* reference = std::get_if<kernel::MechanismReference>(&type->data);
            if (!reference) continue;
            const auto* definition = definitionFor(*type);
            if (importedAir.count(std::get<std::string>(definition->fields.at("source_key").data))) ++resolvedWings;
        }
        Require(resolvedWings > 0, "new air definitions did not resolve any real historical wing");
        const auto worlds = inspector.Entities("dillen.world.state");
        Require(worlds.size() == 1, "difficulty requires one explicit world");
        const auto* difficulty = definitionFor(*inspector.Field(worlds.front(), "dillen.world.settings", "difficulty"));
        Require(difficulty->canonicalName == "dillen.difficulty.normal"
            && difficulty->fields.at("player_neutral") == Value(true)
            && difficulty->fields.at("ai_neutral") == Value(true), "new world did not select declared normal difficulty");
        const auto resourceType = kernel::StableStaticDefinitionTypeId("dillen.strategic_resource.definition");
        std::size_t resourceDefinitions = 0, declaredDeposits = 0;
        for (const auto& definition : Session().StaticDefinitions().All())
            if (definition.type == resourceType) ++resourceDefinitions;
        Require(resourceDefinitions == 17, "strategic resource catalog incomplete");
        for (const auto province : inspector.Entities("dillen.map.region"))
        {
            const auto* key = inspector.Field(province, "dillen.map.strategic_resource", "source_key");
            const auto* status = inspector.Field(province, "dillen.map.strategic_resource", "status");
            Require(key && status, "province lost strategic deposit state");
            if (*key == Value(""))
            {
                Require(*status == Value("undeclared"), "missing deposit became an implicit resource");
                continue;
            }
            Require(*status == Value("declared"), "historical resource definition unresolved: " + inspector.Name(province));
            const auto* definition = definitionFor(*inspector.Field(province, "dillen.map.strategic_resource", "definition"));
            Require(definition->type == resourceType && definition->fields.at("source_key") == *key,
                "deposit resolved to another resource");
            const auto* history = inspector.Field(province, "dillen.source.initialization", "history");
            const auto* origin = inspector.Member(inspector.Member(history, "fields"), "strategic_resource");
            Require(inspector.Member(origin, "line") != nullptr && definition->source.line > 0,
                "resource deposit lost historical or static source map");
            ++declaredDeposits;
        }
        Require(declaredDeposits > 0, "historical deposit states were not mounted");
        kernel::EntityId sampledCountry;
        for (const auto country : inspector.Entities("dillen.country"))
        {
            Require(*inspector.Field(country, "dillen.country.modifier_inputs", "initialized") == Value(true),
                "modifier reads not initialized");
            Require(*inspector.Field(country, "dillen.country.modifier_inputs", "complete") == Value(false),
                "partial sources advertised as complete national modifiers");
            Require(*inspector.Field(country, "dillen.country.modifier_inputs", "difficulty_ready") == Value(true),
                "explicit normal difficulty was not resolved");
            const auto& difficultyValues = std::get<Value::Object>(inspector.Field(country, "dillen.country.modifier_inputs", "difficulty_values")->data);
            Require(difficultyValues.size() == 7, "difficulty field coverage incomplete");
            for (const auto& value : difficultyValues)
                Require(value.second == Value(0.0), "neutral difficulty introduced a hidden bonus");
            const auto& selected = std::get<Value::Object>(inspector.Field(country, "dillen.country.laws", "selected")->data);
            const auto& laws = std::get<Value::Object>(inspector.Field(country, "dillen.country.modifier_inputs", "law_sources")->data);
            const auto& ministers = std::get<Value::Object>(inspector.Field(country, "dillen.country.modifier_inputs", "minister_sources")->data);
            const auto& events = std::get<Value::Object>(inspector.Field(country, "dillen.country.modifier_inputs", "event_sources")->data);
            const auto& values = std::get<Value::Object>(inspector.Field(country, "dillen.country.modifier_inputs", "contributions")->data);
            Require(selected == laws, "historical law selections differ from projected sources");
            lawSources += laws.size();
            ministerSources += ministers.size();
            if (!laws.empty()) sampledCountry = country;
            for (const auto& minister : ministers)
            {
                const auto incumbents = inspector.Related(country, "dillen.country." + minister.first);
                Require(incumbents.size() == 1, "minister contribution has no unique incumbent");
                const auto* profile = definitionFor(*inspector.Field(incumbents.front(), "dillen.source.static_profile", "definition"));
                Require(profile->fields.at(minister.first) == definitionFor(minister.second)->fields.at("source_key"),
                    "minister contribution uses wrong office personality");
            }
            Require(values.size() == 5, "bounded modifier field coverage changed");
            for (const auto& value : values)
            {
                double expected = 0;
                for (const auto* sources : {&laws, &ministers, &events})
                    for (const auto& source : *sources)
                    {
                        const auto* definition = definitionFor(source.second);
                        const auto found = definition->fields.find(value.first);
                        if (found == definition->fields.end()) continue;
                        const auto* decimal = std::get_if<double>(&found->second.data);
                        expected += decimal ? *decimal : static_cast<double>(std::get<std::int64_t>(found->second.data));
                    }
                const auto raw = kernel::DecimalToInternal(expected);
                double stored = 0;
                Require(raw && kernel::InternalToStorage(raw.scaled, stored), "modifier oracle overflow");
                const double actual = std::get<double>(value.second.data);
                Require(std::abs(actual - stored) < 1e-9, "modifier oracle mismatch: " + inspector.Name(country) + "/" + value.first);
            }
        }
        Require(sampledCountry && ministerSources > 0 && lawSources > 0, "no real law/minister samples");
        const auto selectedType = kernel::StableComponentTypeId("dillen.country.laws");
        const auto selectedSlot = Session().Catalog().ResolveComponentFieldSlot(selectedType, 1, "selected");
        Require(selectedSlot.has_value(), "selected law field absent");
        kernel::WorldTransaction fixture;
        fixture.commands.push_back(kernel::WorldCommand::SetComponentField(sampledCountry, selectedType, *selectedSlot, Value(Value::Object{})));
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(fixture, Session().World().Tick())), "law gap fixture failed");
        Require(static_cast<bool>(ApplyMilitaryCommand("dillen.modifier.inputs::refresh", sampledCountry, {})), "modifier refresh failed: " + resultText_);
        Require(std::get<Value::Object>(inspector.Field(sampledCountry, "dillen.country.modifier_inputs", "law_sources")->data).empty()
            && !std::get<Value::Object>(inspector.Field(sampledCountry, "dillen.country.modifier_inputs", "missing")->data).empty(),
            "absent law selections retained stale contributions or became implicit defaults");
        const auto withGaps = save();
        restore(withGaps);
        Require(save() == withGaps, "partial modifier gaps changed during reload");
        restore(initial);
        const auto difficultyType = kernel::StableComponentTypeId("dillen.world.settings");
        const auto difficultySlot = Session().Catalog().ResolveComponentFieldSlot(difficultyType, 1, "difficulty");
        const auto* hard = Session().StaticDefinitions().Find(kernel::StableStaticDefinitionTypeId("dillen.difficulty.definition"), "dillen.difficulty.hard");
        Require(difficultySlot && hard, "non-neutral policy fixture unavailable");
        Require(!inspector.Field(sampledCountry, "dillen.country.control", "ai"), "fixture needs unspecified actor identity");
        kernel::WorldTransaction difficultyFixture;
        difficultyFixture.commands.push_back(kernel::WorldCommand::SetComponentField(worlds.front(), difficultyType,
            *difficultySlot, Value(kernel::MakeStaticDefinitionReference(hard->type, hard->id))));
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(difficultyFixture, Session().World().Tick())), "difficulty fixture failed");
        Require(static_cast<bool>(ApplyMilitaryCommand("dillen.modifier.inputs::refresh", sampledCountry, {})), "non-neutral refresh failed");
        Require(*inspector.Field(sampledCountry, "dillen.country.modifier_inputs", "difficulty_ready") == Value(false)
            && std::get<Value::Object>(inspector.Field(sampledCountry, "dillen.country.modifier_inputs", "difficulty_values")->data).empty()
            && std::get<Value::Object>(inspector.Field(sampledCountry, "dillen.country.modifier_inputs", "missing")->data).count("difficulty") == 1,
            "missing player/AI identity became an implicit difficulty bonus");
        const auto difficultyGap = save();
        restore(difficultyGap);
        Require(save() == difficultyGap, "difficulty gap changed during reload");
        restore(initial);
        Require(static_cast<bool>(ApplyMilitaryCommand("dillen.modifier.inputs::refresh", sampledCountry, {})), "modifier recovery failed");
        const auto recovered = save();
        restore(recovered);
        Require(save() == recovered, "law/minister projection changed during reload");
        restore(initial);
        std::cout << "ROUND9 READ DEPENDENCIES PASS: " << airDefinitions << " imported air definitions, "
            << resolvedWings << " real historical wings, " << lawDefinitions << " laws, " << lawSources
            << " historical law selections, " << ministerSources
            << " office contributions; five independent aggregate oracles; explicit withdrawal/recovery and byte-identical reload; full modifier inputs remain gated.\n" << std::flush;
        std::cout << "ROUND9 DIFFICULTY/DEPOSITS PASS: normal explicitly neutral; unspecified player/AI on hard remains a gap; "
            << resourceDefinitions << " resource definitions, " << declaredDeposits
            << " dated deposits with typed references and source maps; effective resource multiplier not fabricated.\n" << std::flush;
    }

    void CheckRoundNineIntegration(bool remainingOnly = false, bool closeoutOnly = false)
    {
        Require(unifiedSession_ && worldDate_.has_value(), "round nine requires the historical session");
        using Value = kernel::MechanismValue;
        apps::NativeWorldInspector inspector(Session());
        persistence::RuntimePersistenceService persistence;
        const auto save = [&]() {
            std::vector<std::uint8_t> bytes;
            const auto result = persistence.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            const auto result = persistence.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
        };
        const auto initial = save();
        if (!remainingOnly)
        {
            const auto technologyType = kernel::StableStaticDefinitionTypeId("dillen.technology.definition");
            std::size_t definitionCount = 0;
            for (const auto& definition : Session().StaticDefinitions().All())
                if (definition.type == technologyType) ++definitionCount;
            Require(definitionCount == 329, "native catalog must retain the 315 prior technologies and the 14 restored theory definitions");
            std::size_t readyCountries = 0;
            for (const auto country : inspector.Entities("dillen.country"))
            {
                Require(*inspector.Field(country, "dillen.country.technology", "catalog_ready") == Value(true),
                    "historical technology references remain unresolved: " + inspector.Name(country));
                const auto& levels = std::get<Value::Object>(inspector.Field(country, "dillen.country.projects", "levels")->data);
                const auto& scalars = std::get<Value::Object>(inspector.Field(country, "dillen.country.technology", "scalars")->data);
                Require(scalars.size() == 37, "country technology scalar coverage changed");
                for (const auto& scalar : scalars)
                {
                    double expected = 0;
                    for (const auto& definition : Session().StaticDefinitions().All())
                    {
                        if (definition.type != technologyType) continue;
                        const auto effect = definition.fields.find(scalar.first);
                        if (effect == definition.fields.end()) continue;
                        const auto level = levels.find(std::get<std::string>(definition.fields.at("source_key").data));
                        if (level == levels.end()) continue;
                        const auto* decimal = std::get_if<double>(&effect->second.data);
                        const double contribution = decimal ? *decimal : static_cast<double>(std::get<std::int64_t>(effect->second.data));
                        expected += contribution * static_cast<double>(std::get<std::int64_t>(level->second.data));
                    }
                    const auto rawExpected = kernel::DecimalToInternal(expected);
                    double storedExpected = 0;
                    Require(rawExpected && kernel::InternalToStorage(rawExpected.scaled, storedExpected), "technology oracle overflow");
                    Require(std::abs(std::get<double>(scalar.second.data) - storedExpected) < 1e-9,
                        "technology aggregate disagrees with frozen definition: " + inspector.Name(country) + "/" + scalar.first
                        + " expected=" + std::to_string(storedExpected) + " actual=" + std::to_string(std::get<double>(scalar.second.data)));
                }
                ++readyCountries;
            }
            const auto japan = inspector.Country("JAP");
            const auto projects = kernel::StableComponentTypeId("dillen.country.projects");
            const auto levelSlot = Session().Catalog().ResolveComponentFieldSlot(projects, 1, "levels");
            Require(levelSlot.has_value(), "technology level field missing");
            const auto writeLevels = [&](Value::Object values) {
                kernel::WorldTransaction transaction;
                transaction.commands.push_back(kernel::WorldCommand::SetComponentField(japan, projects, *levelSlot, Value(std::move(values))));
                Require(static_cast<bool>(Session().Runtime().ApplyImmediate(transaction, Session().World().Tick())), "technology fixture failed");
            };
            const auto baselineLevels = std::get<Value::Object>(inspector.Field(japan, "dillen.country.projects", "levels")->data);
            auto missingLevels = baselineLevels;
            missingLevels["round9_unknown_definition_fixture"] = Value(std::int64_t{1});
            writeLevels(missingLevels);
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.technology.state::refresh", japan, {})),
                "unknown technology should publish an explicit gap: " + resultText_);
            Require(*inspector.Field(japan, "dillen.country.technology", "catalog_ready") == Value(false)
                && std::get<Value::Object>(inspector.Field(japan, "dillen.country.technology", "scalars")->data).empty()
                && std::get<Value::Object>(inspector.Field(japan, "dillen.country.technology", "missing")->data).count("round9_unknown_definition_fixture") == 1
                && *inspector.Field(japan, "dillen.country.production", "technology_status") == Value("missing_catalog"),
                "unknown technology retained authoritative stale contributions");
            writeLevels(baselineLevels);
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.technology.state::refresh", japan, {})), "technology recovery failed");
            const auto recovered = save();
            restore(recovered);
            Require(save() == recovered, "technology projections changed during reload");
            auto negativeLevels = baselineLevels;
            negativeLevels["supply_transportation"] = Value(std::int64_t{-1});
            writeLevels(negativeLevels);
            const auto beforeRejected = save();
            Require(!ApplyMilitaryCommand("dillen.technology.state::refresh", japan, {}) && save() == beforeRejected,
                "invalid technology refresh committed partial contributions");
            restore(initial);
            std::cout << "ROUND9 TECHNOLOGY PASS: " << definitionCount << " definitions, " << readyCountries
                << " historical countries, 37 scalar oracles, explicit missing input withdrawal, recovery, negative rollback and byte-identical reload.\n" << std::flush;
            kernel::EntityId selectedForce, selectedCommander, selectedCountry;
            for (const auto force : inspector.Entities("dillen.force.node"))
            {
                const auto owners = inspector.Related(force, "dillen.country.force_node", true);
                const auto commanders = inspector.Related(force, "dillen.force.commander");
                if (owners.size() != 1 || commanders.size() > 1) continue;
                if (*inspector.Field(force, "dillen.force.node", "kind") != Value("division")) continue;
                if (inspector.Related(force, "dillen.force.parent", true).size() < 2) continue;
                bool readySubunits = true;
                for (const auto child : inspector.Related(force, "dillen.force.parent", true))
                {
                    if (*inspector.Field(child, "dillen.force.node", "kind") != Value("regiment")) continue;
                    const auto* initialized = inspector.Field(child, "dillen.force.military", "initialized");
                    const auto* organisation = inspector.Field(child, "dillen.force.military", "organisation");
                    readySubunits = readySubunits && initialized && *initialized == Value(true)
                        && organisation && std::holds_alternative<double>(organisation->data)
                        && std::get<double>(organisation->data) >= 0;
                }
                if (!readySubunits) continue;
                const auto candidates = commanders.empty()
                    ? inspector.Related(owners.front(), "dillen.commander.country", true) : commanders;
                for (const auto commander : candidates)
                {
                    const auto& state = std::get<Value::Object>(inspector.Field(commander, "dillen.commander.state", "values")->data);
                    const auto rank = state.find("rank");
                    if (rank == state.end() || rank->second != Value(std::int64_t{1})) continue;
                    const auto assignedForces = inspector.Related(commander, "dillen.force.commander", true);
                    if (!assignedForces.empty() && assignedForces != std::vector<kernel::EntityId>{force}) continue;
                    const auto result = ApplyMilitaryCommand("dillen.commander.assignment::assign", force, {owners.front(), commander});
                    if (!result) continue;
                    selectedForce = force;
                    selectedCommander = commander;
                    selectedCountry = owners.front();
                    break;
                }
                if (selectedForce) break;
            }
            Require(selectedForce.value != 0, "no real eligible division/commander found: " + resultText_);
            const auto firstRevision = Session().World().Revision();
            const auto firstRepeat = ApplyMilitaryCommand("dillen.commander.assignment::assign", selectedForce, {selectedCountry, selectedCommander});
            Require(firstRepeat && firstRepeat.effects.commands.empty() && Session().World().Revision() == firstRevision
                && inspector.Related(selectedForce, "dillen.force.commander") == std::vector<kernel::EntityId>{selectedCommander},
                "reassigning the current commander was not idempotent: " + resultText_);
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.commander.dismissal::dismiss", selectedForce, {selectedCountry})),
                "commander dismissal failed: " + resultText_);
            Require(inspector.Related(selectedForce, "dillen.force.commander").empty(), "dismissal retained assignment");
            const auto dismissed = save();
            std::map<kernel::EntityId, double> originalOrganisation;
            for (const auto child : inspector.Related(selectedForce, "dillen.force.parent", true))
                if (*inspector.Field(child, "dillen.force.node", "kind") == Value("regiment"))
                    originalOrganisation.emplace(child, std::get<double>(inspector.Field(child, "dillen.force.military", "organisation")->data));
            Require(!ApplyMilitaryCommand("dillen.commander.assignment::assign", selectedForce, {selectedCountry}) && save() == dismissed,
                "missing commander role committed an assignment");
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.commander.assignment::assign", selectedForce, {selectedCountry, selectedCommander})),
                "commander reassignment failed: " + resultText_);
            const auto assigned = save();
            for (const auto& child : originalOrganisation)
            {
                double expected = 0;
                const auto raw = kernel::DecimalToInternal(child.second * 0.5);
                Require(raw && kernel::InternalToStorage(raw.scaled, expected), "organisation oracle overflow");
                Require(std::abs(std::get<double>(inspector.Field(child.first, "dillen.force.military", "organisation")->data)
                    - expected) < 1e-9, "commander assignment did not apply declared organisation retention");
            }
            restore(dismissed);
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.commander.assignment::assign", selectedForce, {selectedCountry, selectedCommander}))
                && save() == assigned, "commander reassignment diverged after reload");
            const auto assignedRevision = Session().World().Revision();
            const auto repeatedAssignment = ApplyMilitaryCommand("dillen.commander.assignment::assign", selectedForce, {selectedCountry, selectedCommander});
            Require(repeatedAssignment && repeatedAssignment.effects.commands.empty()
                && Session().World().Revision() == assignedRevision, "repeat assignment reduced organisation again: " + resultText_);
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.commander.rank::promote", selectedCommander, {selectedCountry})),
                "commander promotion failed: " + resultText_);
            Require(inspector.Related(selectedForce, "dillen.force.commander").empty()
                && std::get<Value::Object>(inspector.Field(selectedCommander, "dillen.commander.state", "values")->data).at("rank") == Value(std::int64_t{2}),
                "promotion did not update authoritative rank and detach land commander atomically");
            const auto promoted = save();
            restore(promoted);
            Require(save() == promoted, "promoted commander state changed during reload");
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.commander.rank::demote", selectedCommander, {selectedCountry})),
                "commander demotion failed: " + resultText_);
            std::cout << "ROUND9 COMMANDER PASS: country=" << inspector.Name(selectedCountry)
                << " actor=" << selectedCountry.value
                << " force=" << selectedForce.value << " commander=" << selectedCommander.value
                << "; explicit dismissal/assignment, missing-role rollback, idempotency, promotion/demotion and reload continuation.\n" << std::flush;
            restore(initial);
        }
        std::vector<std::string> failures;
        std::size_t passedChecks = 0;
        const auto runCheck = [&](const std::string& name, const auto& check) {
            std::cout << "ROUND9 CHECK START: " << name << std::endl;
            try
            {
                check();
                ++passedChecks;
                std::cout << "ROUND9 CHECK PASS: " << name << std::endl;
            }
            catch (const std::exception& error)
            {
                failures.push_back(name + ": " + error.what());
                std::cerr << "ROUND9 CHECK FAILED: " << failures.back() << std::endl;
            }
            restore(initial);
        };
        if (!remainingOnly)
        {
            runCheck("defection scoring", [&] { CheckRoundNineDefectionScoring(); });
        }
        if (!closeoutOnly) runCheck("defection inputs", [&] { CheckRoundNineDefectionInputs(); });
        if (!remainingOnly)
        {
            runCheck("defection automatic cycle", [&] {
                apps::CheckRoundNineDefectionCycle(Session(),
                    [this](const std::string& effect, const std::string& subjectType, const std::string& operatorBinding) {
                        return CompileCountryEffect(effect, "", subjectType, operatorBinding);
                    }, Policy());
            });
            runCheck("defection transfer", [&] { CheckRoundNineDefectionTransfer(); });
            runCheck("tied defection transfer", [&] { CheckRoundNineDefectionTransfer(true); });
            runCheck("officers and growth", [&] { CheckRoundNineOfficersAndGrowth(); });
        }
        runCheck("paid components", [&] { CheckRoundNinePaidComponents(); });
        if (!closeoutOnly)
        {
            runCheck("transport arrival", [&] { CheckRoundNineTransportArrival(); });
            runCheck("pool routing", [&] { CheckRoundNinePoolRouting(); });
            runCheck("occupation and intelligence", [&] { CheckRoundNineOccupationIntelligence(); });
        }
        const apps::RoundNineDefectionCompiler compileContinuation = [this](const std::string& effect,
            const std::string& subjectType, const std::string& operatorBinding) {
            return CompileCountryEffect(effect, "", subjectType, operatorBinding);
        };
        runCheck("production lifecycle", [&] {
            apps::CheckRoundNineProductionAcceptance(Session(), compileContinuation, Policy());
        });
        runCheck("paid modernization", [&] {
            apps::CheckRoundNineModernizationAcceptance(Session(), compileContinuation, Policy());
        });
        runCheck("commander battle growth", [&] {
            apps::CheckRoundNineCommanderAcceptance(Session(), compileContinuation, Policy());
        });
        if (!closeoutOnly)
        {
            runCheck("strategic lifecycle", [&] {
                apps::CheckRoundNineStrategicAcceptance(Session(), compileContinuation, Policy());
            });
            runCheck("supply lifecycle", [&] {
                apps::CheckRoundNineSupply(Session(), compileContinuation, Policy());
            });
        }
        runCheck("underground lifecycle", [&] {
            apps::CheckRoundNineOccupationAcceptance(Session(), compileContinuation, Policy());
        });
        if (!closeoutOnly)
        {
            runCheck("air supply lifecycle", [&] {
                apps::CheckRoundNineAirSupplyCycle(Session(), compileContinuation, Policy());
            });
            runCheck("air encounter lifecycle", [&] {
                apps::CheckRoundNineSeaAirAcceptance(Session(), compileContinuation, Policy());
            });
        }
        if (!remainingOnly) runCheck("research conditions", [&] { CheckResearchConditions(); });
        std::cout << "ROUND9 CHECK SUMMARY: passed=" << passedChecks << " failed=" << failures.size()
            << "; initial world restored; coverage is limited to the listed groups.\n" << std::flush;
        if (!failures.empty())
        {
            resultText_ = "Round 9 checks: " + std::to_string(passedChecks) + " passed, "
                + std::to_string(failures.size()) + " failed. Initial world restored; see report.";
            Rebuild();
            std::string message = "round-nine integration rejected";
            for (const auto& failure : failures) message += "\n" + failure;
            throw std::runtime_error(message);
        }
        std::cout << (remainingOnly ? "ROUND9 REMAINING CHECKS PASS: selected integration groups listed above; not a full integration rerun.\n"
            : "ROUND9 INTEGRATION PASS: imported technology/state and commander operations; supply remains explicitly deferred; not full round-nine gameplay acceptance.\n") << std::flush;
        resultText_ = remainingOnly ? "Round 9 selected checks passed; initial world restored."
            : "Round 9 integration checks passed; initial world restored. See the report for coverage limits.";
        Rebuild();
    }

    void CheckRoundNineDefectionScoring()
    {
        using Value = kernel::MechanismValue;
        persistence::RuntimePersistenceService persistence;
        std::vector<std::uint8_t> initial;
        auto saved = persistence.Save(Session().Runtime(), initial);
        Require(static_cast<bool>(saved), saved.message);
        const auto world = apps::NativeWorldClockBinding().entity;
        const auto component = kernel::StableComponentTypeId("dillen.defection.state");
        const auto slot = Session().Catalog().ResolveComponentFieldSlot(component, 1, "work");
        Require(slot.has_value(), "defection state is not mounted");
        const auto program = CompileCountryEffect("score_pocket = yes", "", "dillen.world.state", "game.defection");
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.world.state").value, world.value, {}};
        for (const auto& role : program.effects.subject.roles)
        {
            if (role.schema.name == "world") arguments.roles.push_back(std::vector<kernel::MechanismReference>{
                {kernel::MechanismReferenceKind::Entity, kernel::StableEntityTypeId("dillen.world.state").value, world.value}});
            else arguments.roles.push_back(std::nullopt);
        }
        const auto capture = [&] {
            std::vector<std::uint8_t> bytes;
            const auto result = persistence.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            const auto result = persistence.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
        };
        const auto inputs = [] {
            return Value::Object{{"inputs_ready", Value(true)}, {"battle_present", Value(false)},
                {"capacity", Value(100.0)}, {"carried", Value(100.0)},
                {"full_strength", Value(100.0)}, {"strength_total", Value(100.0)},
                {"max_organisation", Value(100.0)}, {"organisation", Value(100.0)},
                {"own_initial", Value(100.0)}, {"enemy_initial", Value(100.0)},
                {"own_loss", Value(0.0)}, {"enemy_loss", Value(0.0)}};
        };
        const auto check = [&](Value::Object work, std::optional<std::int64_t> expected) {
            kernel::WorldTransaction setup;
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(world, component, *slot, Value(std::move(work))));
            const auto applied = Session().Runtime().ApplyImmediate(setup, Session().World().Tick());
            Require(static_cast<bool>(applied), "defection scoring fixture could not be staged");
            const auto before = capture();
            const auto result = Session().Runtime().ApplySemanticTransaction(program, arguments, Session().World().Tick(), Policy());
            if (!expected)
            {
                Require(!result && capture() == before, "invalid defection input was accepted or partially committed");
                return;
            }
            Require(static_cast<bool>(result), "native defection scoring rejected: " + result.effects.message);
            apps::NativeWorldInspector inspector(Session());
            const auto* probability = inspector.Member(inspector.Field(world, "dillen.defection.state", "work"), "probability_million");
            Require(probability && *probability == Value(*expected), "native defection normalization disagrees with approved oracle");
            const auto after = capture();
            restore(before);
            Require(static_cast<bool>(Session().Runtime().ApplySemanticTransaction(program, arguments, Session().World().Tick(), Policy()))
                && capture() == after, "defection scoring changed after save/reload");
        };
        try
        {
            check(inputs(), 0);
            auto work = inputs();
            work["carried"] = Value(0.0);
            check(work, 225000);
            work = inputs();
            work["battle_present"] = Value(true);
            work["own_loss"] = Value(100.0);
            check(work, 300000);
            work["carried"] = Value(0.0);
            work["strength_total"] = Value(0.0);
            work["organisation"] = Value(0.0);
            check(work, 750000);
            work = inputs();
            work["battle_present"] = Value(true);
            work["own_loss"] = Value(20.0);
            work["enemy_loss"] = Value(10.0);
            check(work, 200000);
            work["own_loss"] = Value(0.0);
            work["enemy_loss"] = Value(0.0);
            check(work, 0);
            work["capacity"] = Value(0.0);
            check(work, std::nullopt);
            work = inputs();
            work["inputs_ready"] = Value(false);
            check(work, std::nullopt);
            work = inputs();
            work.erase("capacity");
            check(work, std::nullopt);
            work = inputs();
            work["battle_present"] = Value(true);
            work["own_initial"] = Value(0.0);
            check(work, std::nullopt);
            std::cout << "ROUND9 DEFECTION SCORE PASS: approved 0/22.5/30/75 percent and loss-rate normalization; invalid/missing inputs rollback; byte-identical reload. Isolated scoring fixtures, not pocket/transfer acceptance.\n" << std::flush;
        }
        catch (...)
        {
            restore(initial);
            throw;
        }
        restore(initial);
    }

    void CheckRoundNineDefectionInputs()
    {
        using Value = kernel::MechanismValue;
        apps::NativeWorldInspector inspector(Session());
        const auto& catalog = Session().Catalog();
        const auto world = apps::NativeWorldClockBinding().entity;
        const auto country = inspector.Country("CHI");
        Require(country && *inspector.Field(country, "dillen.country.officers", "initialized") == Value(true),
            "defection input fixture requires an initialized country officer source");
        kernel::EntityId formation;
        std::vector<kernel::EntityId> leaves;
        for (const auto candidate : inspector.Related(country, "dillen.country.force_node"))
        {
            if (inspector.Text(inspector.Field(candidate, "dillen.force.node", "kind")) != "division"
                || inspector.Related(candidate, "dillen.force.location").size() != 1) continue;
            std::vector<kernel::EntityId> eligible;
            for (const auto child : inspector.Related(candidate, "dillen.force.parent", true))
            {
                const auto* history = inspector.Field(child, "dillen.force.battle_history", "initialized");
                const auto* latest = inspector.Field(child, "dillen.force.battle_history", "latest_completed_battles");
                if (inspector.Text(inspector.Field(child, "dillen.force.node", "kind")) == "regiment"
                    && *inspector.Field(child, "dillen.force.military", "initialized") == Value(true)
                    && history && *history == Value(true) && latest && *latest == Value(Value::List{})
                    && inspector.Related(child, "dillen.country.force_node", true) == std::vector<kernel::EntityId>{country})
                    eligible.push_back(child);
            }
            if (eligible.size() < 2) continue;
            formation = candidate;
            leaves = {eligible[0], eligible[1]};
            break;
        }
        Require(formation && leaves.size() == 2, "defection input fixture needs a real formation and two initialized leaves");
        Require(*inspector.Field(formation, "dillen.force.battle_history", "initialized") == Value(true)
            && *inspector.Field(formation, "dillen.force.battle_history", "latest_completed_battles") == Value(Value::List{}),
            "defection fixture formation must have explicitly initialized empty battle history");
        const auto province = inspector.Related(formation, "dillen.force.location").front();
        kernel::EntityId otherProvince;
        for (const auto candidate : inspector.Related(country, "dillen.country.controls_region"))
            if (candidate != province && inspector.Field(candidate, "dillen.supply.province", "amounts")
                && inspector.Related(candidate, "dillen.force.location", true).empty())
            {
                otherProvince = candidate;
                break;
            }
        Require(static_cast<bool>(otherProvince), "defection alias fixture requires a second real province");
        host::WorldClockReading clock;
        std::string message;
        const auto clockBinding = apps::NativeWorldClockBinding();
        Require(host::ReadWorldClock(Session().Runtime(), clockBinding, clock, message), message);
        const auto* calendarDefinition = Session().StaticDefinitions().Find(clock.calendar);
        Require(calendarDefinition != nullptr, "defection input fixture calendar missing");
        kernel::FixedCalendar calendar;
        calendar.unitsPerDay = static_cast<std::uint64_t>(std::get<std::int64_t>(calendarDefinition->fields.at(clockBinding.unitsPerDayField).data));
        calendar.unitsPerTick = static_cast<std::uint64_t>(std::get<std::int64_t>(calendarDefinition->fields.at(clockBinding.unitsPerTickField).data));
        for (const auto& length : std::get<Value::List>(calendarDefinition->fields.at(clockBinding.monthLengthsField).data))
            calendar.monthLengths.push_back(static_cast<std::uint64_t>(std::get<std::int64_t>(length.data)));
        std::uint64_t currentUnits = 0;
        Require(calendar.Encode(clock.date, currentUnits, message) && calendar.unitsPerDay > 0, message);
        const auto day = static_cast<std::int64_t>(currentUnits / calendar.unitsPerDay);
        persistence::RuntimePersistenceService persistence;
        const auto capture = [&](const runtime::KernelRuntime& runtime) {
            std::vector<std::uint8_t> bytes;
            const auto result = persistence.Save(runtime, bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto liveBefore = capture(Session().Runtime());
        auto isolatedWorld = Session().World();
        runtime::KernelRuntime isolated(isolatedWorld, catalog);
        const auto restore = [&](const auto& bytes) {
            const auto result = persistence.Load(isolated, bytes);
            Require(static_cast<bool>(result), result.message);
        };
        restore(liveBefore);
        const auto field = [&](kernel::EntityId entity, const std::string& componentName, const std::string& name) -> const Value& {
            const auto component = kernel::StableComponentTypeId(componentName);
            const auto slot = catalog.ResolveComponentFieldSlot(component, 1, name);
            const auto* stored = isolatedWorld.Components().Find(entity, component);
            Require(slot.has_value() && stored, "defection fixture field missing: " + componentName + "." + name);
            return stored->values.at(slot->value);
        };
        const auto set = [&](kernel::WorldTransaction& transaction, kernel::EntityId entity,
                             const std::string& componentName, const std::string& name, Value value) {
            const auto component = kernel::StableComponentTypeId(componentName);
            const auto slot = catalog.ResolveComponentFieldSlot(component, 1, name);
            Require(slot.has_value(), "defection fixture schema field missing: " + componentName + "." + name);
            transaction.commands.push_back(kernel::WorldCommand::SetComponentField(entity, component, *slot, std::move(value)));
        };
        const auto apply = [&](const kernel::WorldTransaction& transaction) {
            Require(static_cast<bool>(isolated.ApplyImmediate(transaction, isolatedWorld.Tick())), "defection input fixture setup rejected");
        };
        const auto reference = [](kernel::EntityId entity, const char* type) {
            return Value(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity,
                kernel::StableEntityTypeId(type).value, entity.value});
        };
        const auto gather = CompileCountryEffect("gather_pocket_inputs = yes", "", "dillen.world.state", "game.defection");
        const auto score = CompileCountryEffect("score_pocket = yes", "", "dillen.world.state", "game.defection");
        const auto execute = [&](const auto& program) {
            runtime::SemanticEffectArguments arguments;
            arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                kernel::StableEntityTypeId("dillen.world.state").value, world.value, {}};
            for (const auto& role : program.effects.subject.roles)
            {
                if (role.schema.name == "world") arguments.roles.push_back(std::vector<kernel::MechanismReference>{
                    {kernel::MechanismReferenceKind::Entity, kernel::StableEntityTypeId("dillen.world.state").value, world.value}});
                else arguments.roles.push_back(std::nullopt);
            }
            return isolated.ApplySemanticTransaction(program, arguments, isolatedWorld.Tick(), Policy());
        };
        const auto work = [&](const std::string& key) -> Value {
            const auto& values = std::get<Value::Object>(field(world, "dillen.defection.state", "work").data);
            const auto found = values.find(key);
            Require(found != values.end(), "defection input result missing: " + key);
            return found->second;
        };
        Value::Object inputs{{"actor", reference(country, "dillen.country")},
            {"origin", reference(province, "dillen.map.region")}, {"inputs_ready", Value(true)},
            {"status", Value("isolated_input_fixture")},
            {"provinces", Value(Value::List{reference(province, "dillen.map.region"), reference(province, "dillen.map.region")})},
            {"members", Value(Value::List{reference(formation, "dillen.force.node"),
                reference(leaves[0], "dillen.force.node"), reference(leaves[1], "dillen.force.node")})}};
        kernel::WorldTransaction setup;
        set(setup, world, "dillen.defection.state", "last_day", Value(day));
        set(setup, world, "dillen.defection.state", "work", Value(inputs));
        set(setup, formation, "dillen.supply.unit", "demand_known", Value(false));
        set(setup, formation, "dillen.supply.unit", "demand", Value(Value::Object{}));
        for (std::size_t index = 0; index < leaves.size(); ++index)
        {
            const auto leaf = leaves[index];
            const auto locationRelation = kernel::StableRelationTypeId("dillen.force.location");
            for (const auto old : inspector.Related(leaf, "dillen.force.location"))
                setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(locationRelation, leaf, old)));
            setup.commands.push_back(kernel::WorldCommand::AddRelation(locationRelation, leaf, province));
            set(setup, leaf, "dillen.force.military", "strength", Value(10.0));
            set(setup, leaf, "dillen.force.military", "organisation", Value(5.0));
            set(setup, leaf, "dillen.force.military", "paid_effective_ready", Value(true));
            set(setup, leaf, "dillen.force.military", "paid_effective_attributes",
                Value(Value::Object{{"max_strength", Value(20.0)}, {"max_organisation", Value(10.0)}}));
            set(setup, leaf, "dillen.supply.unit", "demand_known", Value(true));
            set(setup, leaf, "dillen.supply.unit", "demand_day", Value(day));
            set(setup, leaf, "dillen.supply.unit", "demand",
                Value(Value::Object{{"supplies", Value(index == 0 ? 2.0 : 3.0)}}));
            set(setup, leaf, "dillen.supply.unit", "direct_land_status", Value("unreachable"));
            set(setup, leaf, "dillen.supply.unit", "direct_land_day", Value(day));
            set(setup, leaf, "dillen.supply.unit", "direct_land_origin", reference(province, "dillen.map.region"));
            set(setup, leaf, "dillen.supply.unit", "direct_land_country", reference(country, "dillen.country"));
            set(setup, leaf, "dillen.supply.unit", "carried",
                Value(Value::Object{{"supplies", Value(999.0)}, {"source", Value("isolated_arrival_receipt")}}));
        }
        for (const auto pool : {province, otherProvince})
        {
            set(setup, pool, "dillen.supply.province", "inventory_initialized", Value(true));
            set(setup, pool, "dillen.supply.province", "capital_alias", Value(false));
            set(setup, pool, "dillen.supply.province", "amounts",
                Value(Value::Object{{"supplies", Value(40.0)}, {"fuel", Value(7.0)}}));
        }
        apply(setup);
        const auto fixture = capture(isolated);
        const auto check = [&](const std::string& name, bool ready, const std::string& status,
                               double expectedStock, std::size_t provinceCount, std::size_t countryCount) {
            const auto before = capture(isolated);
            const auto national = field(country, "dillen.country.stockpiles", "amounts");
            const auto local = field(province, "dillen.supply.province", "amounts");
            const auto secondary = field(otherProvince, "dillen.supply.province", "amounts");
            const auto receipt = field(leaves[0], "dillen.supply.unit", "carried");
            const auto gathered = execute(gather);
            Require(static_cast<bool>(gathered), name + ": native gather failed: " + gathered.effects.message);
            Require(work("inputs_ready") == Value(ready), name + ": input readiness mismatch");
            if (!status.empty()) Require(work("status") == Value(status), name + ": wrong missing-input diagnostic");
            if (ready)
            {
                Require(work("pool_days") == Value(15.0) && work("capacity") == Value(75.0),
                    name + ": parent without demand changed the sum of leaf demand times 15");
                Require(work("carried") == Value(expectedStock)
                    && std::get<Value::List>(work("counted_supply_provinces").data).size() == provinceCount
                    && std::get<Value::List>(work("counted_supply_countries").data).size() == countryCount,
                    name + ": shared inventory/treasury alias was counted more than once");
                Require(work("strength_total") == Value(20.0) && work("full_strength") == Value(40.0)
                    && work("organisation") == Value(10.0) && work("max_organisation") == Value(20.0)
                    && work("battle_present") == Value(false), name + ": parent or absent battle polluted leaf inputs");
            }
            Require(field(country, "dillen.country.stockpiles", "amounts") == national
                && field(province, "dillen.supply.province", "amounts") == local
                && field(otherProvince, "dillen.supply.province", "amounts") == secondary
                && field(leaves[0], "dillen.supply.unit", "carried") == receipt,
                name + ": input gathering mutated inventory or an arrival receipt");
            const auto after = capture(isolated);
            if (!ready)
                Require(!execute(score) && capture(isolated) == after, name + ": scoring accepted invalid inputs or partially committed");
            restore(before);
            const auto repeated = execute(gather);
            Require(static_cast<bool>(repeated) && capture(isolated) == after, name + ": gather diverged after reload");
            restore(after);
            Require(capture(isolated) == after, name + ": gathered state did not round-trip");
        };
        check("shared province with two leaves and parent", true, "", 40.0, 1, 0);
        restore(fixture);
        kernel::WorldTransaction aliasSetup;
        auto aliasInputs = inputs;
        aliasInputs["provinces"] = Value(Value::List{reference(province, "dillen.map.region"),
            reference(otherProvince, "dillen.map.region"), reference(province, "dillen.map.region")});
        set(aliasSetup, world, "dillen.defection.state", "work", Value(aliasInputs));
        auto treasury = std::get<Value::Object>(field(country, "dillen.country.stockpiles", "amounts").data);
        treasury["supplies"] = Value(70.0);
        set(aliasSetup, country, "dillen.country.stockpiles", "amounts", Value(treasury));
        for (const auto pool : {province, otherProvince})
        {
            set(aliasSetup, pool, "dillen.supply.province", "capital_alias", Value(true));
            set(aliasSetup, pool, "dillen.supply.province", "alias_initialized", Value(true));
            set(aliasSetup, pool, "dillen.supply.province", "pool_country", reference(country, "dillen.country"));
        }
        apply(aliasSetup);
        check("two province aliases of one treasury", true, "", 70.0, 2, 1);
        const auto reject = [&](const std::string& name, kernel::EntityId entity, const std::string& component,
                                const std::string& key, Value value, const std::string& status) {
            restore(fixture);
            kernel::WorldTransaction change;
            set(change, entity, component, key, std::move(value));
            apply(change);
            check(name, false, status, 0.0, 0, 0);
        };
        reject("uninitialized province pool", province, "dillen.supply.province", "inventory_initialized",
            Value(false), "shared_pool_uninitialized");
        reject("unknown leaf demand", leaves[0], "dillen.supply.unit", "demand_known",
            Value(false), "missing_supply_demand_or_effective_inputs");
        reject("stale leaf demand", leaves[0], "dillen.supply.unit", "demand_day",
            Value(day - 1), "missing_supply_demand_or_effective_inputs");
        reject("uninitialized battle source is not an empty history", leaves[0], "dillen.force.battle_history",
            "initialized", Value(false), "missing_battle_history");
        restore(fixture);
        kernel::WorldTransaction reachable;
        set(reachable, province, "dillen.supply.province", "amounts", Value(Value::Object{{"supplies", Value(0.0)}}));
        for (const auto leaf : leaves)
            set(reachable, leaf, "dillen.supply.unit", "direct_land_status", Value("reachable"));
        apply(reachable);
        check("reachable land route with zero stock", false, "land_route_not_proven_blocked", 0.0, 0, 0);
        restore(fixture);
        const auto boundaryProgram = CompileCountryEffect("inspect_boundary = yes", "", "dillen.world.state", "game.defection");
        const auto opponent = inspector.Country("CHC");
        std::vector<std::vector<kernel::EntityId>> enemyFormations;
        std::vector<kernel::EntityId> enemyLeaves;
        for (const auto candidate : inspector.Related(opponent, "dillen.country.force_node"))
        {
            if (inspector.Text(inspector.Field(candidate, "dillen.force.node", "kind")) != "division"
                || inspector.Related(candidate, "dillen.force.location").size() != 1
                || inspector.Related(candidate, "dillen.country.force_node", true) != std::vector<kernel::EntityId>{opponent}) continue;
            const auto children = inspector.Related(candidate, "dillen.force.parent", true);
            if (children.empty() || !std::all_of(children.begin(), children.end(), [&](auto child) {
                const auto* initialized = inspector.Field(child, "dillen.force.military", "initialized");
                return inspector.Text(inspector.Field(child, "dillen.force.node", "kind")) == "regiment"
                    && initialized && *initialized == Value(true)
                    && inspector.Related(child, "dillen.country.force_node", true) == std::vector<kernel::EntityId>{opponent}
                    && inspector.Related(child, "dillen.force.parent") == std::vector<kernel::EntityId>{candidate};
            })) continue;
            std::vector<kernel::EntityId> group{candidate};
            group.insert(group.end(), children.begin(), children.end());
            enemyFormations.push_back(std::move(group));
            enemyLeaves.push_back(children.front());
            if (enemyFormations.size() == 2) break;
        }
        Require(enemyFormations.size() == 2 && enemyLeaves.size() == 2,
            "boundary fixture requires two actual hostile divisions with initialized regiment children; leaf locations may be inherited");
        const auto move = [&](kernel::WorldTransaction& change, const std::vector<kernel::EntityId>& group,
                              kernel::EntityId destination) {
            const auto relation = kernel::StableRelationTypeId("dillen.force.location");
            for (const auto unit : group)
            {
                for (const auto old : isolatedWorld.Relations().Outgoing(relation, unit))
                    change.commands.push_back(kernel::WorldCommand::RemoveRelation(old));
                change.commands.push_back(kernel::WorldCommand::AddRelation(relation, unit, destination));
            }
        };
        const auto boundaryCase = [&](Value::List land, Value::List sea, bool expected, const std::string& label) {
            auto boundaryInputs = inputs;
            boundaryInputs["land_boundary"] = Value(std::move(land));
            boundaryInputs["sea_boundary"] = Value(std::move(sea));
            boundaryInputs["recipients"] = Value(Value::List{});
            kernel::WorldTransaction change;
            set(change, world, "dillen.defection.state", "work", Value(std::move(boundaryInputs)));
            apply(change);
            const auto before = capture(isolated);
            const auto result = execute(boundaryProgram);
            Require(static_cast<bool>(result), label + ": boundary program rejected: " + result.effects.message);
            Require(work("enclosed") == Value(expected), label + ": wrong enclosure result");
            const auto after = capture(isolated);
            restore(before);
            Require(static_cast<bool>(execute(boundaryProgram)) && capture(isolated) == after,
                label + ": boundary assessment diverged after reload");
        };
        boundaryCase({}, {}, false, "empty exterior cannot count as a blockade");
        restore(fixture);
        kernel::WorldTransaction guardedBoundary;
        move(guardedBoundary, enemyFormations[0], province);
        move(guardedBoundary, enemyFormations[1], otherProvince);
        set(guardedBoundary, enemyLeaves[0], "dillen.force.military", "strength", Value(3.0));
        set(guardedBoundary, enemyLeaves[1], "dillen.force.military", "strength", Value(7.0));
        apply(guardedBoundary);
        boundaryCase({reference(province, "dillen.map.region"), reference(otherProvince, "dillen.map.region")},
            {}, true, "every exterior land province has hostile troops");
        restore(fixture);
        kernel::WorldTransaction incompleteBoundary;
        move(incompleteBoundary, enemyFormations[0], province);
        move(incompleteBoundary, enemyFormations[1], province);
        set(incompleteBoundary, enemyLeaves[0], "dillen.force.military", "strength", Value(3.0));
        set(incompleteBoundary, enemyLeaves[1], "dillen.force.military", "strength", Value(7.0));
        apply(incompleteBoundary);
        boundaryCase({reference(province, "dillen.map.region"), reference(otherProvince, "dillen.map.region")},
            {}, false, "troops on one edge do not blockade another edge");
        Require(capture(Session().Runtime()) == liveBefore, "isolated defection fixtures changed the live world");
        std::cout << "ROUND9 DEFECTION INPUTS PASS: isolated explicit fixtures on initialized real identities; shared province counted once, no-demand parent excluded, (2+3)*15 capacity, treasury alias deduplication, arrival receipts excluded, uninitialized/stale sources and reachable zero-stock route rejected; empty and partial land exteriors rejected, all guarded land edges accepted, byte-identical reload. Not historical pocket, automatic daily detection or island-blockade acceptance.\n" << std::flush;
    }

    void CheckRoundNineDefectionTransfer(bool multipleRecipients = false)
    {
        using Value = kernel::MechanismValue;
        apps::NativeWorldInspector inspector(Session());
        persistence::RuntimePersistenceService persistence;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            const auto result = persistence.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            const auto result = persistence.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
        };
        const auto initial = save();
        try
        {
            const auto origin = inspector.Country("CHI"), recipient = inspector.Country("CHC");
            std::vector<kernel::EntityId> recipients{recipient};
            if (multipleRecipients)
            {
                auto candidates = inspector.Entities("dillen.country");
                std::sort(candidates.begin(), candidates.end(), [&](auto left, auto right) {
                    return inspector.Name(left) < inspector.Name(right);
                });
                const auto found = std::find_if(candidates.begin(), candidates.end(), [&](auto candidate) {
                    const auto* initialized = inspector.Field(candidate, "dillen.country.officers", "initialized");
                    return candidate != origin && candidate != recipient && initialized && *initialized == Value(true);
                });
                Require(found != candidates.end(), "tied defection fixture requires a second initialized recipient");
                recipients.push_back(*found);
            }
            std::sort(recipients.begin(), recipients.end(), [&](auto left, auto right) {
                return inspector.Name(left) < inspector.Name(right);
            });
            for (const auto country : recipients)
                Require(country && *inspector.Field(country, "dillen.country.officers", "initialized") == Value(true),
                    "defection recipient has no authoritative officer input");
            const auto world = apps::NativeWorldClockBinding().entity;
            const auto reference = [](kernel::EntityId entity, const char* type) {
                return Value(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity,
                    kernel::StableEntityTypeId(type).value, entity.value});
            };
            std::vector<kernel::EntityId> members;
            for (const auto candidate : inspector.Related(origin, "dillen.country.force_node"))
            {
                if (inspector.Text(inspector.Field(candidate, "dillen.force.node", "kind")) != "division") continue;
                const auto children = inspector.Related(candidate, "dillen.force.parent", true);
                if (children.empty() || inspector.Related(candidate, "dillen.force.location").size() != 1) continue;
                if (multipleRecipients && children.size() < 3) continue;
                if (!std::all_of(children.begin(), children.end(), [&](auto child) {
                    return inspector.Text(inspector.Field(child, "dillen.force.node", "kind")) == "regiment"
                        && *inspector.Field(child, "dillen.force.military", "initialized") == Value(true);
                })) continue;
                members = {candidate};
                members.insert(members.end(), children.begin(), children.end());
                break;
            }
            Require(!members.empty(), "defection transfer has no real initialized formation fixture");
            if (std::all_of(members.begin(), members.end(), [&](auto member) {
                return inspector.Related(member, "dillen.force.commander").empty();
            }))
            {
                const auto candidates = inspector.Related(origin, "dillen.commander.country", true);
                Require(!candidates.empty(), "defection posting fixture has no actual commander identity");
                const auto leader = candidates.front();
                const auto posting = kernel::StableRelationTypeId("dillen.force.commander");
                kernel::WorldTransaction setupPosting;
                for (const auto previous : inspector.Related(leader, "dillen.force.commander", true))
                    setupPosting.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(posting, previous, leader)));
                setupPosting.commands.push_back(kernel::WorldCommand::AddRelation(posting, members.front(), leader));
                Require(static_cast<bool>(Session().Runtime().ApplyImmediate(setupPosting, Session().World().Tick())),
                    "explicit commander posting fixture failed");
            }
            Value::List memberValues, provinceValues, recipientValues;
            std::map<kernel::EntityId, Value> recipientPools, recipientStocks;
            for (const auto country : recipients)
            {
                recipientValues.push_back(reference(country, "dillen.country"));
                recipientPools.emplace(country, *inspector.Field(country, "dillen.country.officers", "pool"));
                recipientStocks.emplace(country, *inspector.Field(country, "dillen.country.stockpiles", "amounts"));
            }
            const auto originalNodes = inspector.Entities("dillen.force.node");
            std::map<kernel::EntityId, std::vector<kernel::EntityId>> owners;
            std::map<kernel::EntityId, Value> strengths, organisations;
            std::map<kernel::EntityId, std::vector<kernel::EntityId>> leaders;
            double strength = 0.0, requirement = 0.0;
            for (const auto member : members)
            {
                memberValues.push_back(reference(member, "dillen.force.node"));
                for (const auto province : inspector.Related(member, "dillen.force.location"))
                    owners.emplace(province, inspector.Related(province, "dillen.country.owns_region", true));
                strengths.emplace(member, *inspector.Field(member, "dillen.force.military", "strength"));
                organisations.emplace(member, *inspector.Field(member, "dillen.force.military", "organisation"));
                for (const auto leader : inspector.Related(member, "dillen.force.commander"))
                    leaders.emplace(leader, inspector.Related(leader, "dillen.force.commander", true));
                if (inspector.Text(inspector.Field(member, "dillen.force.node", "kind")) != "regiment") continue;
                strength += std::get<double>(strengths.at(member).data);
                const auto* definitionValue = inspector.Member(inspector.Field(member, "dillen.force.node", "values"), "type");
                Require(definitionValue != nullptr, "defection fixture has no real unit Definition");
                const auto* definition = Session().StaticDefinitions().Find(kernel::StaticDefinitionId{
                    std::get<kernel::MechanismReference>(definitionValue->data).value});
                Require(definition != nullptr, "defection fixture unit Definition is unresolved");
                const auto officers = definition->fields.find("officers");
                if (officers != definition->fields.end()) requirement += std::get<double>(officers->second.data);
            }
            Require(!owners.empty(), "defection fixture has no actual province");
            for (const auto neighbor : inspector.Related(owners.begin()->first, "dillen.map.borders", true))
            {
                if (!inspector.Related(neighbor, "dillen.force.location", true).empty()) continue;
                if (inspector.Text(inspector.Field(neighbor, "dillen.map.geography", "is_sea")) != "0") continue;
                owners.emplace(neighbor, inspector.Related(neighbor, "dillen.country.owns_region", true));
                if (!multipleRecipients || owners.size() >= 3) break;
            }
            for (const auto& province : owners) provinceValues.push_back(reference(province.first, "dillen.map.region"));
            const auto originPool = *inspector.Field(origin, "dillen.country.officers", "pool");
            const auto originRequired = *inspector.Field(origin, "dillen.country.officers", "required");
            const auto originStocks = *inspector.Field(origin, "dillen.country.stockpiles", "amounts");
            std::vector<kernel::EntityId> orderedLeaves;
            for (const auto member : members)
                if (inspector.Text(inspector.Field(member, "dillen.force.node", "kind")) == "regiment") orderedLeaves.push_back(member);
            std::sort(orderedLeaves.begin(), orderedLeaves.end(), [&](auto left, auto right) {
                const auto leftStrength = std::get<double>(strengths.at(left).data);
                const auto rightStrength = std::get<double>(strengths.at(right).data);
                return leftStrength == rightStrength ? left < right : leftStrength > rightStrength;
            });
            std::map<kernel::EntityId, kernel::EntityId> expectedLeafOwners;
            std::vector<std::int64_t> assignedStrength(recipients.size(), 0);
            for (const auto leaf : orderedLeaves)
            {
                const auto lightest = std::min_element(assignedStrength.begin(), assignedStrength.end());
                expectedLeafOwners.emplace(leaf, recipients[static_cast<std::size_t>(lightest - assignedStrength.begin())]);
                *lightest += static_cast<std::int64_t>(std::llround(std::get<double>(strengths.at(leaf).data)
                    * kernel::kDecimalStorageScale));
            }
            const auto work = Value::Object{{"members", Value(memberValues)}, {"provinces", Value(provinceValues)},
                {"recipients", Value(recipientValues)}, {"strength_total", Value(strength)},
                {"origin_pools", Value(Value::List{Value(Value::Object{{"country", reference(origin, "dillen.country")},
                    {"pool", originPool}, {"required", originRequired}, {"defecting_required", Value(requirement)}})})}};
            const auto state = kernel::StableComponentTypeId("dillen.defection.state");
            const auto slot = Session().Catalog().ResolveComponentFieldSlot(state, 1, "work");
            Require(slot.has_value(), "defection transfer state is not mounted");
            kernel::WorldTransaction setup;
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(world, state, *slot, Value(work)));
            Require(static_cast<bool>(Session().Runtime().ApplyImmediate(setup, Session().World().Tick())), "defection transfer fixture setup failed");
            const auto before = save();
            const auto transaction = CompileCountryEffect("transfer_pocket = yes", "", "dillen.world.state", "game.defection");
            runtime::SemanticEffectArguments arguments;
            arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                kernel::StableEntityTypeId("dillen.world.state").value, world.value, {}};
            for (const auto& role : transaction.effects.subject.roles)
            {
                if (role.schema.name == "world") arguments.roles.push_back(std::vector<kernel::MechanismReference>{
                    {kernel::MechanismReferenceKind::Entity, kernel::StableEntityTypeId("dillen.world.state").value, world.value}});
                else arguments.roles.push_back(std::nullopt);
            }
            const auto result = Session().Runtime().ApplySemanticTransaction(transaction, arguments, Session().World().Tick(), Policy());
            Require(static_cast<bool>(result), "defection transfer rejected: " + result.effects.message + result.precondition.message);
            for (const auto member : members)
            {
                const auto actualOwners = inspector.Related(member, "dillen.country.force_node", true);
                Require(actualOwners.size() == 1 && std::find(recipients.begin(), recipients.end(), actualOwners.front()) != recipients.end()
                    && *inspector.Field(member, "dillen.force.military", "strength") == strengths.at(member)
                    && *inspector.Field(member, "dillen.force.military", "organisation") == organisations.at(member),
                    "defection duplicated ownership or healed a unit");
                const auto expected = expectedLeafOwners.find(member);
                if (expected == expectedLeafOwners.end()) continue;
                Require(actualOwners.front() == expected->second, "complete leaf allocation disagrees with strength balancing/tag tie break");
                const auto parents = inspector.Related(member, "dillen.force.parent");
                Require(parents.size() == 1 && inspector.Related(parents.front(), "dillen.country.force_node", true) == actualOwners,
                    "defection left an orphaned or cross-country minimum unit");
            }
            for (const auto node : inspector.Entities("dillen.force.node"))
            {
                if (std::find(originalNodes.begin(), originalNodes.end(), node) != originalNodes.end()) continue;
                const auto kind = inspector.Text(inspector.Field(node, "dillen.force.node", "kind"));
                Require(kind != "regiment" && kind != "ship" && kind != "wing", "defection cloned a minimum unit");
            }
            std::map<kernel::EntityId, std::size_t> provinceCounts;
            for (const auto& province : owners)
            {
                const auto controllers = inspector.Related(province.first, "dillen.country.controls_region", true);
                Require(inspector.Related(province.first, "dillen.country.owns_region", true) == province.second
                    && controllers.size() == 1 && std::find(recipients.begin(), recipients.end(), controllers.front()) != recipients.end(),
                    "defection changed province ownership or failed to transfer control");
                ++provinceCounts[controllers.front()];
            }
            for (std::size_t index = 0; index < recipients.size(); ++index)
                Require(provinceCounts[recipients[index]] == owners.size() / recipients.size() + (index < owners.size() % recipients.size() ? 1 : 0),
                    "indivisible province remainder ignored tag ordering");
            std::map<kernel::EntityId, std::size_t> commanderCounts;
            for (const auto& leader : leaders)
            {
                const auto countries = inspector.Related(leader.first, "dillen.commander.country");
                const auto postings = inspector.Related(leader.first, "dillen.force.commander", true);
                Require(countries.size() == 1 && std::find(recipients.begin(), recipients.end(), countries.front()) != recipients.end()
                    && postings.size() == 1 && inspector.Related(postings.front(), "dillen.country.force_node", true) == countries
                    && (multipleRecipients || postings == leader.second),
                    "defection failed to preserve the real commander's identity and posting");
                ++commanderCounts[countries.front()];
            }
            for (std::size_t index = 0; index < recipients.size(); ++index)
                Require(commanderCounts[recipients[index]] == leaders.size() / recipients.size() + (index < leaders.size() % recipients.size() ? 1 : 0),
                    "indivisible commander remainder ignored tag ordering");
            const auto remaining = std::get<double>(inspector.Field(origin, "dillen.country.officers", "pool")->data);
            double received = 0.0, originalRecipientPools = 0.0;
            for (const auto country : recipients)
            {
                received += std::get<double>(inspector.Field(country, "dillen.country.officers", "pool")->data);
                originalRecipientPools += std::get<double>(recipientPools.at(country).data);
                Require(*inspector.Field(country, "dillen.country.stockpiles", "amounts") == recipientStocks.at(country),
                    "defection changed a recipient's national stockpiles");
            }
            const auto moved = std::get<double>(originPool.data) * requirement / std::get<double>(originRequired.data);
            Require(std::abs(std::get<double>(originPool.data) - remaining - moved) < 0.011
                && std::abs(remaining + received - std::get<double>(originPool.data) - originalRecipientPools) < 0.011,
                "defection officer transfer violated the approved demand ratio or conservation");
            Require(*inspector.Field(origin, "dillen.country.stockpiles", "amounts") == originStocks,
                "defection changed national manpower or treasury");
            const auto after = save();
            restore(before);
            Require(static_cast<bool>(Session().Runtime().ApplySemanticTransaction(transaction, arguments, Session().World().Tick(), Policy()))
                && save() == after, "defection transfer diverged after reload");
            restore(before);
            auto limited = Policy();
            limited.instructionBudget = 1;
            Require(!Session().Runtime().ApplySemanticTransaction(transaction, arguments, Session().World().Tick(), limited)
                && save() == before, "defection budget failure partially transferred the pocket");
            std::cout << (multipleRecipients ? "ROUND9 TIED DEFECTION TRANSFER PASS: " : "ROUND9 DEFECTION TRANSFER PASS: ")
                << "isolated plan and explicit posting fixture on real identities; complete minimum units, control only, commander identity, strength/organisation, proportional officers, unchanged national pools, rollback/reload. Not automatic pocket acceptance.\n" << std::flush;
        }
        catch (...)
        {
            restore(initial);
            throw;
        }
        restore(initial);
    }

    void CheckRoundNineOfficersAndGrowth()
    {
        using Value = kernel::MechanismValue;
        apps::NativeWorldInspector inspector(Session());
        std::size_t ready = 0, gaps = 0;
        for (const auto country : inspector.Entities("dillen.country"))
        {
            const auto* initialized = inspector.Field(country, "dillen.country.officers", "initialized");
            Require(initialized != nullptr, "country has no mounted officer state");
            if (*initialized != Value(true))
            {
                ++gaps;
                const auto* pool = inspector.Field(country, "dillen.country.officers", "pool");
                Require(pool && pool->Kind() == kernel::MechanismValueKind::Null,
                    "unassembled officer source became a fabricated pool");
                continue;
            }
            ++ready;
            double required = 0.0;
            for (const auto part : inspector.Related(country, "dillen.country.force_node"))
            {
                const auto kind = inspector.Text(inspector.Field(part, "dillen.force.node", "kind"));
                if (kind != "regiment" && kind != "ship" && kind != "wing") continue;
                const auto* values = inspector.Field(part, "dillen.force.node", "values");
                const auto* type = inspector.Member(values, "type");
                Require(type != nullptr, "ready officer country has an untyped part");
                const auto* definition = Session().StaticDefinitions().Find(kernel::StaticDefinitionId{
                    std::get<kernel::MechanismReference>(type->data).value});
                Require(definition != nullptr, "ready officer country has an unresolved part");
                if (definition->fields.count("officers")) required += std::get<double>(definition->fields.at("officers").data);
            }
            const auto decimal = [&](const std::string& field) {
                const auto* value = inspector.Field(country, "dillen.country.officers", field);
                Require(value && std::holds_alternative<double>(value->data), "missing initialized officer field: " + field);
                return std::get<double>(value->data);
            };
            const auto ratio = decimal("history_ratio") == 0.0 ? 1.0 : decimal("history_ratio");
            Require(std::abs(decimal("required") - required) < 0.011
                && std::abs(decimal("pool") - required * ratio) < 0.011
                && std::abs(decimal("ratio") - (required < 0.001 ? 1.0 : std::min(decimal("maximum_ratio"), ratio))) < 0.011,
                "officer initialization disagrees with actual OOB requirements and dated history: " + inspector.Name(country));
        }
        Require(ready != 0, "no real country officer state initialized");
        persistence::RuntimePersistenceService persistence;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            const auto result = persistence.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            const auto result = persistence.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
        };
        const auto initial = save();
        try
        {
            const auto donor = inspector.Country("CHI"), recipient = inspector.Country("CHC");
            Require(donor && recipient && *inspector.Field(donor, "dillen.country.officers", "initialized") == Value(true)
                && *inspector.Field(recipient, "dillen.country.officers", "initialized") == Value(true),
                "split troop check requires real initialized CHI/CHC officer accounting");
            const auto donorForces = inspector.Related(donor, "dillen.country.force_node");
            const auto allForces = inspector.Entities("dillen.force.node");
            std::map<kernel::EntityId, Value> partValues;
            for (const auto force : donorForces) partValues.emplace(force, *inspector.Field(force, "dillen.force.node", "values"));
            const auto stockpile = kernel::StableComponentTypeId("dillen.country.stockpiles");
            const auto stockSlot = Session().Catalog().ResolveComponentFieldSlot(stockpile, 1, "amounts");
            Require(stockSlot.has_value(), "split troop test has no stockpile schema");
            kernel::WorldTransaction splitSetup;
            for (const auto& entry : {std::pair{donor, 100.0}, std::pair{recipient, 10.0}})
            {
                auto amounts = std::get<Value::Object>(inspector.Field(entry.first, "dillen.country.stockpiles", "amounts")->data);
                amounts["manpower"] = Value(entry.second);
                splitSetup.commands.push_back(kernel::WorldCommand::SetComponentField(entry.first, stockpile, *stockSlot, Value(amounts)));
            }
            Require(static_cast<bool>(Session().Runtime().ApplyImmediate(splitSetup, Session().World().Tick())), "split manpower fixture failed");
            const auto officerPool = [&](kernel::EntityId country) {
                return std::get<double>(inspector.Field(country, "dillen.country.officers", "pool")->data);
            };
            const auto manpower = [&](kernel::EntityId country) {
                return std::get<double>(std::get<Value::Object>(inspector.Field(country, "dillen.country.stockpiles", "amounts")->data).at("manpower").data);
            };
            const auto totalOfficers = officerPool(donor) + officerPool(recipient);
            const auto beforeSplit = save();
            Require(!ApplyCountryEffect("CHI", "CHC = { split_troops = -0.1 }") && save() == beforeSplit,
                "invalid troop split changed ownership, pools or RNG");
            auto split = ApplyCountryEffect("CHI", "CHC = { split_troops = 1.0 }");
            if (!split && split.budget.status == runtime::AlgorithmBudgetStatus::InstructionBudgetExceeded)
            {
                const auto rejection = resultText_;
                Require(save() == beforeSplit, "failed troop split changed the world before profiling");
                auto profilingPolicy = Policy();
                profilingPolicy.instructionBudget = 1048576;
                const auto profiled = ApplyCountryEffect("CHI", "CHC = { split_troops = 1.0 }", "", profilingPolicy);
                std::cerr << "ROUND9 SPLIT COST ONLY: committed=" << static_cast<bool>(profiled)
                    << " instructions=" << profiled.budget.instructionsConsumed
                    << " bounded_diagnostic_budget=" << profilingPolicy.instructionBudget
                    << "; diagnostic world restored, not normal-policy acceptance\n" << std::flush;
                restore(beforeSplit);
                resultText_ = rejection;
            }
            Require(static_cast<bool>(split), "actual troop split failed: " + resultText_);
            const auto transferred = std::get<std::int64_t>(inspector.Field(recipient, "dillen.country.split", "transferred_formations")->data);
            Require(transferred > 0 && manpower(donor) == 0.0 && manpower(recipient) == 110.0
                && std::abs(officerPool(donor) + officerPool(recipient) - totalOfficers) < 0.011
                && inspector.Entities("dillen.force.node") == allForces,
                "split troop ownership/pool conservation or entity identity failed");
            std::size_t moved = 0;
            for (const auto force : donorForces)
            {
                Require(*inspector.Field(force, "dillen.force.node", "values") == partValues.at(force),
                    "troop split rewrote historical identity or paid components");
                const auto owners = inspector.Related(force, "dillen.country.force_node", true);
                Require(owners.size() == 1 && (owners.front() == donor || owners.front() == recipient),
                    "troop split left missing or duplicated ownership");
                if (owners.front() == recipient) ++moved;
            }
            Require(moved > static_cast<std::size_t>(transferred), "troop split moved no immediate unit parts");
            const auto afterSplit = save();
            restore(beforeSplit);
            Require(static_cast<bool>(ApplyCountryEffect("CHI", "CHC = { split_troops = 1.0 }")) && save() == afterSplit,
                "troop split RNG or ownership continuation diverged after reload");
            std::cout << "ROUND9 SPLIT PASS: real CHI/CHC formations=" << transferred << " nodes=" << moved
                << "; explicit manpower fixture 100/10 -> 0/110, officer conservation, identity preservation, invalid rollback and same-RNG reload.\n" << std::flush;
            restore(initial);
            const auto leaders = inspector.Entities("dillen.commander");
            Require(!leaders.empty(), "commander growth check requires an existing historical person");
            const auto leader = leaders.front();
            const auto state = [&] {
                return std::get<Value::Object>(inspector.Field(leader, "dillen.commander.state", "values")->data);
            };
            auto fixture = state();
            fixture["skill"] = Value(std::int64_t{9});
            fixture["max_skill"] = Value(std::int64_t{10});
            fixture["rank"] = Value(std::int64_t{1});
            fixture["experience"] = Value(60000.0);
            const auto component = kernel::StableComponentTypeId("dillen.commander.state");
            const auto slot = Session().Catalog().ResolveComponentFieldSlot(component, 1, "values");
            Require(slot.has_value(), "commander state layout missing");
            kernel::WorldTransaction setup;
            setup.commands.push_back(kernel::WorldCommand::SetComponentField(leader, component, *slot, Value(fixture)));
            Require(static_cast<bool>(Session().Runtime().ApplyImmediate(setup, Session().World().Tick())), "commander threshold fixture failed");
            const auto growth = [&](const std::string& amount) {
                const auto transaction = CompileCountryEffect("gain_commander_experience = " + amount, "", "dillen.commander", "dillen.commander.growth");
                runtime::SemanticEffectArguments arguments;
                arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                    kernel::StableEntityTypeId("dillen.commander").value, leader.value, {}};
                arguments.roles.resize(transaction.effects.subject.roles.size());
                return Session().Runtime().ApplySemanticTransaction(transaction, arguments, Session().World().Tick(), Policy());
            };
            const auto atThreshold = save();
            Require(static_cast<bool>(growth("0.0")) && state().at("skill") == Value(std::int64_t{9})
                && state().at("experience") == Value(60000.0), "equal threshold incorrectly promoted the commander");
            const auto continueGrowth = [&] {
                auto result = growth("3.0");
                Require(static_cast<bool>(result), "commander experience failed: " + result.effects.message + result.precondition.message);
                Require(state().at("skill") == Value(std::int64_t{10})
                    && std::abs(std::get<double>(state().at("experience").data) - 60003.6) < 0.011,
                    "commander promotion multiplier or cumulative threshold incorrect");
                Require(static_cast<bool>(growth("3.0")) && state().at("skill") == Value(std::int64_t{10})
                    && std::abs(std::get<double>(state().at("experience").data) - 60004.6) < 0.011,
                    "skill cap discarded experience or permitted skill eleven");
            };
            continueGrowth();
            const auto capped = save();
            Require(!growth("-1.0") && save() == capped, "negative experience modified the world");
            restore(atThreshold);
            Require(static_cast<bool>(growth("0.0")), "threshold replay failed");
            continueGrowth();
            Require(save() == capped, "commander growth continuation diverged after reload");
            std::cout << "ROUND9 OFFICER / GROWTH PASS: " << ready << " real initialized country pools, " << gaps
                << " explicit source gaps; dated ratios, full part requirements and capped bonus ratio. Isolated experience threshold/cap fixture, no invented combat gain, atomic rejection and deterministic reload.\n" << std::flush;
        }
        catch (...)
        {
            restore(initial);
            throw;
        }
        restore(initial);
    }

    void CheckRoundNineOccupationIntelligence()
    {
        using Value = kernel::MechanismValue;
        apps::NativeWorldInspector inspector(Session());
        persistence::RuntimePersistenceService persistence;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            const auto result = persistence.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            const auto result = persistence.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
        };
        const auto initial = save();
        try
        {
            const auto china = inspector.Country("CHI"), japan = inspector.Country("JAP");
            Require(china && japan, "occupation/intelligence checks require actual registered countries");
            const auto compile = [&](const std::string& effect, const std::string& condition,
                                     const std::string& type, const std::string& role) {
                return CompileCountryEffect(effect, condition, type, "game.occupation_intelligence",
                    {{role, "dillen.country", "exactly_one", "fault", {}}});
            };
            const auto arguments = [&](const auto& transaction, kernel::EntityId subject, kernel::EntityId role) {
                runtime::SemanticEffectArguments result;
                const auto* entity = Session().World().Entities().Find(subject);
                Require(entity != nullptr, "occupation/intelligence subject missing");
                result.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                    entity->type.value, subject.value, {}};
                for (const auto& declared : transaction.effects.subject.roles)
                {
                    if (declared.schema.name == "world")
                        result.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
                            kernel::StableEntityTypeId("dillen.world.state").value, apps::NativeWorldClockBinding().entity.value}});
                    else if (role)
                        result.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
                            kernel::StableEntityTypeId("dillen.country").value, role.value}});
                    else result.roles.push_back(std::nullopt);
                }
                return result;
            };
            const auto execute = [&](const auto& transaction, kernel::EntityId subject, kernel::EntityId role) {
                return Session().Runtime().ApplySemanticTransaction(transaction, arguments(transaction, subject, role), Session().World().Tick(), Policy());
            };
            const auto query = [&](const auto& transaction, kernel::EntityId subject, kernel::EntityId role) {
                runtime::AlgorithmExecutionBudget budget(Policy());
                runtime::SemanticQueryContext context{Session().Runtime().Query(), Session().Runtime().Snapshot(), Session().Catalog(), budget};
                const auto input = arguments(transaction, subject, role);
                context.subject = input.subject;
                context.roles = input.roles;
                const auto result = runtime::EvaluateSemanticPredicate(transaction.Precondition(), context);
                Require(result.outcome != kernel::AlgorithmSemanticPredicateOutcome::Fault, result.message);
                return result.outcome == kernel::AlgorithmSemanticPredicateOutcome::Match;
            };
            const auto control = kernel::StableRelationTypeId("dillen.country.controls_region");
            const auto owned = inspector.Related(china, "dillen.country.owns_region");
            Require(!owned.empty(), "occupation fixture requires a real Chinese-owned province");
            const auto province = owned.front();
            kernel::WorldTransaction occupy;
            for (const auto owner : inspector.Related(province, "dillen.country.controls_region", true))
                occupy.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(control, owner, province)));
            occupy.commands.push_back(kernel::WorldCommand::AddRelation(control, japan, province));
            Require(static_cast<bool>(Session().Runtime().ApplyImmediate(occupy, Session().World().Tick())), "occupation fixture failed");
            const auto choose = compile("select_occupation_policy = military_government", "can_select_occupation_policy = military_government",
                "dillen.country", "occupied_owner");
            const auto selected = compile("select_occupation_policy = military_government", "has_occupation_policy = military_government",
                "dillen.country", "occupied_owner");
            Require(query(choose, japan, china) && !query(selected, japan, china), "occupation eligibility ignored real ownership/control");
            const auto beforeSelection = save();
            Require(!execute(choose, japan, {}) && save() == beforeSelection, "missing occupation owner committed a policy");
            auto outcome = execute(choose, japan, china);
            Require(static_cast<bool>(outcome), "occupation selection failed: " + outcome.effects.message + outcome.precondition.message);
            Require(query(selected, japan, china), "selected occupation policy is not queryable");
            const auto choices = *inspector.Field(japan, "dillen.country.occupation_policy", "selections");
            Require(static_cast<bool>(execute(choose, japan, china))
                && *inspector.Field(japan, "dillen.country.occupation_policy", "selections") == choices,
                "reselecting the same occupation policy changed selections");
            const auto chosen = save();
            restore(beforeSelection);
            Require(static_cast<bool>(execute(choose, japan, china)), "occupation replay failed");
            Require(static_cast<bool>(execute(choose, japan, china)) && save() == chosen, "occupation continuation changed after reload");
            kernel::WorldTransaction release;
            for (const auto occupied : inspector.Related(china, "dillen.country.owns_region"))
                for (const auto occupier : inspector.Related(occupied, "dillen.country.controls_region", true))
                    if (occupier == japan)
                    {
                        release.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(control, japan, occupied)));
                        release.commands.push_back(kernel::WorldCommand::AddRelation(control, china, occupied));
                    }
            Require(static_cast<bool>(Session().Runtime().ApplyImmediate(release, Session().World().Tick())), "occupation release fixture failed");
            const auto released = save();
            Require(!query(choose, japan, china) && !execute(choose, japan, china) && save() == released,
                "occupation commit did not revalidate changed control");
            restore(initial);
            const auto forces = inspector.Related(japan, "dillen.country.force_node");
            Require(!forces.empty(), "intelligence fixture requires actual OOB instances");
            const auto force = forces.front();
            const auto observe = compile("grant_unit_intelligence = { level = 7 days = 2 }", "", "dillen.force.node", "observer");
            const auto lower = compile("grant_unit_intelligence = { level = 3 days = 1 }", "", "dillen.force.node", "observer");
            const auto hasSeven = compile("remove_unit_intelligence = yes", "has_unit_intelligence = 7", "dillen.force.node", "observer");
            const auto hasEight = compile("remove_unit_intelligence = yes", "has_unit_intelligence = 8", "dillen.force.node", "observer");
            const auto hasThree = compile("remove_unit_intelligence = yes", "has_unit_intelligence = 3", "dillen.force.node", "observer");
            Require(!query(hasThree, force, china), "unobserved unit received fabricated intelligence");
            const auto noObservations = save();
            Require(!execute(observe, force, {}) && save() == noObservations, "missing observer created intelligence");
            outcome = execute(observe, force, china);
            Require(static_cast<bool>(outcome), "unit observation failed: " + outcome.effects.message + outcome.precondition.message);
            Require(query(hasSeven, force, china) && !query(hasEight, force, china) && !query(hasThree, force, japan),
                "unit observation threshold or observer isolation failed");
            Require(static_cast<bool>(execute(observe, force, japan)) && static_cast<bool>(execute(lower, force, china)),
                "independent or replacement observation failed");
            Require(query(hasThree, force, china) && !query(hasSeven, force, china) && query(hasSeven, force, japan),
                "replacing observation changed another observer or retained stale level");
            for (const auto& invalid : {std::string("level = -1 days = 1"), std::string("level = 1 days = 0")})
            {
                const auto invalidGrant = compile("grant_unit_intelligence = { " + invalid + " }", "", "dillen.force.node", "observer");
                const auto before = save();
                Require(!execute(invalidGrant, force, china) && save() == before, "invalid intelligence request partially committed");
            }
            const auto observations = save();
            restore(observations);
            Require(save() == observations && query(hasThree, force, china) && query(hasSeven, force, japan),
                "observation references or expiration changed on reload");
            const auto& observationEntries = std::get<Value::Object>(inspector.Field(force, "dillen.force.intelligence", "observations")->data);
            const auto expiration = std::get<std::int64_t>(std::get<Value::Object>(observationEntries.at("CHI").data).at("expires_day").data);
            const auto clockBinding = apps::NativeWorldClockBinding();
            const auto* calendarReference = inspector.Field(clockBinding.entity, "dillen.world.clock", "calendar");
            Require(calendarReference != nullptr, "intelligence boundary fixture has no calendar");
            const auto* calendarDefinition = Session().StaticDefinitions().Find(kernel::StaticDefinitionId{
                std::get<kernel::MechanismReference>(calendarReference->data).value});
            Require(calendarDefinition != nullptr, "intelligence boundary fixture calendar is unresolved");
            const auto unitsPerDay = std::get<std::int64_t>(calendarDefinition->fields.at(clockBinding.unitsPerDayField).data);
            const auto unitsPerTick = std::get<std::int64_t>(calendarDefinition->fields.at(clockBinding.unitsPerTickField).data);
            const auto originTick = std::get<std::int64_t>(inspector.Field(clockBinding.entity, "dillen.world.clock", "origin_tick")->data);
            const auto offset = (static_cast<std::int64_t>(Session().World().Tick()) - originTick) * unitsPerTick;
            const auto clockSlot = Session().Catalog().ResolveComponentFieldSlot(clockBinding.component, 1, clockBinding.originUnitsField);
            Require(clockSlot.has_value() && unitsPerTick > 0, "intelligence boundary fixture requires a positive declared tick");
            kernel::WorldTransaction boundary;
            boundary.commands.push_back(kernel::WorldCommand::SetComponentField(clockBinding.entity, clockBinding.component, *clockSlot,
                Value(expiration * unitsPerDay - unitsPerTick - offset)));
            Require(static_cast<bool>(Session().Runtime().ApplyImmediate(boundary, Session().World().Tick()))
                && query(hasThree, force, china), "observation expired before its declared calendar day");
            const auto atBoundary = save();
            const auto advance = [&] {
                std::uint64_t ticks = 0;
                std::string message;
                Require(host::AdvanceWorldClock(Session().Runtime(), clockBinding, 1, ticks, message) && ticks == 1,
                    "intelligence boundary tick failed: " + message);
                for (const auto& invocation : Session().Runtime().LastTickAlgorithms().invocations)
                    Require(static_cast<bool>(invocation), "intelligence boundary algorithm failed: " + invocation.message
                        + " algorithm=" + std::to_string(invocation.algorithm.value)
                        + " source=" + std::to_string(invocation.sourceSpan.begin.source)
                        + ":" + std::to_string(invocation.sourceSpan.begin.line)
                        + " instructions=" + std::to_string(invocation.budget.instructionsConsumed));
                Require(!query(hasThree, force, china) && query(hasSeven, force, japan)
                    && !std::get<Value::Object>(inspector.Field(force, "dillen.force.intelligence", "observations")->data).count("CHI"),
                    "observation expiration did not invalidate and physically remove only the expired observer");
            };
            advance();
            const auto expired = save();
            restore(atBoundary);
            advance();
            Require(save() == expired, "intelligence expiry continuation diverged after reload");
            restore(observations);
            const auto remove = compile("remove_unit_intelligence = yes", "", "dillen.force.node", "observer");
            Require(static_cast<bool>(execute(remove, force, china)) && !query(hasThree, force, china) && query(hasSeven, force, japan),
                "removing an observation leaked into another observer");
            std::cout << "ROUND9 OCCUPATION / INTELLIGENCE PASS: actual countries and OOB, explicit occupation and clock-boundary fixtures, control revalidation, typed policy selection, observer-isolated timed records, replacement, physical expiry, invalid rollback and reload continuation. This is not complete occupation economics, radar/fog or rebel-spawn acceptance.\n" << std::flush;
        }
        catch (...)
        {
            restore(initial);
            throw;
        }
        restore(initial);
    }

    void CheckRoundNinePaidComponents()
    {
        using Value = kernel::MechanismValue;
        apps::NativeWorldInspector inspector(Session());
        persistence::RuntimePersistenceService persistence;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            const auto result = persistence.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            const auto result = persistence.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
        };
        const auto initial = save();
        try
        {
            const auto value = [&](kernel::EntityId entity, const std::string& component, const std::string& field) -> Value {
                const auto* found = inspector.Field(entity, component, field);
                Require(found != nullptr, "paid component fixture missing field: " + component + "." + field);
                return *found;
            };
            const auto set = [&](kernel::WorldTransaction& transaction, kernel::EntityId entity,
                                 const std::string& component, const std::string& field, Value assigned) {
                const auto type = kernel::StableComponentTypeId(component);
                const auto slot = Session().Catalog().ResolveComponentFieldSlot(type, 1, field);
                Require(slot.has_value(), "paid component fixture unknown field: " + component + "." + field);
                transaction.commands.push_back(kernel::WorldCommand::SetComponentField(entity, type, *slot, std::move(assigned)));
            };
            const auto apply = [&](kernel::WorldTransaction& transaction) {
                Require(static_cast<bool>(Session().Runtime().ApplyImmediate(transaction, Session().World().Tick())),
                    "paid component fixture write failed");
            };
            kernel::EntityId selected;
            for (const auto force : inspector.Entities("dillen.force.node"))
            {
                const auto* source = inspector.Field(force, "dillen.force.node", "values");
                const auto* fields = source ? std::get_if<Value::Object>(&source->data) : nullptr;
                if (!fields || !fields->count("type")) continue;
                const auto* reference = std::get_if<kernel::MechanismReference>(&fields->at("type").data);
                const auto* definition = reference && reference->kind == kernel::MechanismReferenceKind::StaticDefinition
                    ? Session().StaticDefinitions().Find(kernel::StaticDefinitionId{reference->value}) : nullptr;
                if (definition && definition->fields.count("source_key")
                    && definition->fields.at("source_key") == Value("militia_brigade")
                    && inspector.Field(force, "dillen.force.military", "strength")
                    && inspector.Related(force, "dillen.country.force_node", true).size() == 1
                    && inspector.Related(force, "dillen.rebel.force_node", true).empty())
                {
                    selected = force;
                    break;
                }
            }
            Require(static_cast<bool>(selected), "paid component fixture requires an existing militia regiment");
            Value::Object paid;
            for (const auto& definition : Session().StaticDefinitions().All())
                if (definition.type == kernel::StableStaticDefinitionTypeId("dillen.technology.definition")
                    && definition.fields.count("militia_brigade"))
                    paid.emplace(std::get<std::string>(definition.fields.at("source_key").data), Value(std::int64_t{0}));
            Require(paid.count("militia_smallarms") && paid.count("peoples_army"), "paid component definitions missing");
            const auto checkUnmodeled = [&](kernel::EntityId selected, const Value::Object& expectedComponents) {
                const auto historicalFields = std::get<Value::Object>(value(selected, "dillen.force.node", "values").data);
                Require(!historicalFields.count("historical_model"), "unmodeled acceptance requires an actual unmodeled regiment");
                const auto historicalSource = value(selected, "dillen.source.initialization", "history");
                if (!apps::NativeWorldInspector::Member(
                        apps::NativeWorldInspector::Member(&historicalSource, "fields"), "is_reserve"))
                    Require(historicalFields.count("is_reserve") && historicalFields.at("is_reserve") == Value(false)
                        && historicalFields.count("is_reserve_origin")
                        && historicalFields.at("is_reserve_origin") == Value("native_oob_default_nonreserve"),
                        "actual absent OOB reserve flag did not use its declared initialization rule");
                const auto historicalStrength = value(selected, "dillen.force.military", "strength");
                const auto historicalOrganisation = value(selected, "dillen.force.military", "organisation");
                auto uninitializedFields = historicalFields;
                uninitializedFields.erase("technology_components");
                uninitializedFields.erase("technology_component_origin");
                uninitializedFields.erase("technology_component_status");
                kernel::WorldTransaction unmodeledFixture;
                set(unmodeledFixture, selected, "dillen.force.node", "values", Value(uninitializedFields));
                apply(unmodeledFixture);
                const auto unmodeledBefore = save();
                const auto initializeUnmodeled = CompileCountryEffect("initialize_unmodeled_unit_components = yes", "",
                    "dillen.force.node", "game.technology.unit_attributes");
                runtime::SemanticEffectArguments unmodeledArguments;
                unmodeledArguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                    kernel::StableEntityTypeId("dillen.force.node").value, selected.value, {}};
                for (const auto& role : initializeUnmodeled.effects.subject.roles)
                    if (role.schema.name == "world")
                        unmodeledArguments.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
                            kernel::StableEntityTypeId("dillen.world.state").value, apps::NativeWorldClockBinding().entity.value}});
                    else unmodeledArguments.roles.push_back(std::nullopt);
                const auto initializeHistorical = [&](const kernel::AlgorithmExecutionPolicy& policy) {
                    return Session().Runtime().ApplySemanticTransaction(initializeUnmodeled, unmodeledArguments,
                        Session().World().Tick(), policy);
                };
                auto unmodeledBudget = Policy();
                unmodeledBudget.instructionBudget = 64;
                Require(!initializeHistorical(unmodeledBudget) && save() == unmodeledBefore,
                    "unmodeled initialization leaked on budget failure");
                const auto historicalResult = initializeHistorical(Policy());
                Require(static_cast<bool>(historicalResult), "unmodeled initialization failed: " + historicalResult.effects.message);
                const auto initializedFields = std::get<Value::Object>(value(selected, "dillen.force.node", "values").data);
                Require(initializedFields.at("technology_components") == Value(expectedComponents)
                    && initializedFields.at("technology_component_status") == Value("historical_unmodeled_initial_components")
                    && value(selected, "dillen.source.initialization", "history") == historicalSource
                    && value(selected, "dillen.force.military", "strength") == historicalStrength
                    && value(selected, "dillen.force.military", "organisation") == historicalOrganisation,
                    "unmodeled initialization changed history/current strength or invented paid levels");
                const auto unmodeledAfter = save();
                restore(unmodeledBefore);
                Require(static_cast<bool>(initializeHistorical(Policy())) && save() == unmodeledAfter,
                    "unmodeled initialization diverged after reload");
                for (const auto hasExplicitModel : {false, true})
                {
                    restore(unmodeledBefore);
                    kernel::WorldTransaction unavailableSource;
                    if (hasExplicitModel)
                    {
                        auto unknownModelFields = uninitializedFields;
                        unknownModelFields["historical_model"] = Value(std::int64_t{999999});
                        set(unavailableSource, selected, "dillen.force.node", "values", Value(unknownModelFields));
                    }
                    else set(unavailableSource, selected, "dillen.source.initialization", "history", Value(Value::Object{}));
                    apply(unavailableSource);
                    const auto unavailableBefore = save();
                    const auto unavailable = initializeHistorical(Policy());
                    Require(!std::get<Value::Object>(value(selected, "dillen.force.node", "values").data).count("technology_components")
                        && (unavailable || save() == unavailableBefore),
                        "unknown explicit model or missing history became ready zero-level components");
                }
                restore(initial);
                std::cout << "ROUND9 HISTORICAL COMPONENTS PASS: real unmodeled OOB identity, frozen applicable zero components, provenance/current state preserved, explicit missing model not defaulted, budget rollback and reload; not a generic missing-state zero policy.\n" << std::flush;
            };
            bool checkedUnmodeled = false;
            for (const auto force : inspector.Entities("dillen.force.node"))
            {
                const auto* source = inspector.Field(force, "dillen.force.node", "values");
                const auto* fields = source ? std::get_if<Value::Object>(&source->data) : nullptr;
                if (!fields || !fields->count("type") || fields->count("historical_model")
                    || !inspector.Field(force, "dillen.force.military", "strength")
                    || !inspector.Field(force, "dillen.force.military", "organisation")) continue;
                const auto* history = inspector.Field(force, "dillen.source.initialization", "history");
                const auto* typeSource = apps::NativeWorldInspector::Member(
                    apps::NativeWorldInspector::Member(history, "fields"), "type");
                const auto* status = apps::NativeWorldInspector::Member(typeSource, "status");
                if (!status || *status != Value("applied")) continue;
                const auto* reference = std::get_if<kernel::MechanismReference>(&fields->at("type").data);
                const auto* definition = reference && reference->kind == kernel::MechanismReferenceKind::StaticDefinition
                    ? Session().StaticDefinitions().Find(kernel::StaticDefinitionId{reference->value}) : nullptr;
                if (!definition || !definition->fields.count("source_key")) continue;
                const auto& sourceKey = std::get<std::string>(definition->fields.at("source_key").data);
                Value::Object expected;
                for (const auto& technology : Session().StaticDefinitions().All())
                    if (technology.type == kernel::StableStaticDefinitionTypeId("dillen.technology.definition")
                        && technology.fields.count(sourceKey))
                        expected.emplace(std::get<std::string>(technology.fields.at("source_key").data), Value(std::int64_t{0}));
                if (expected.empty()) continue;
                checkUnmodeled(force, expected);
                checkedUnmodeled = true;
                break;
            }
            if (!checkedUnmodeled)
                std::cout << "ROUND9 HISTORICAL COMPONENTS UNCOVERED: no actual typed unmodeled historical leaf with applicable technologies; existing modeled units are not rewritten as fixtures.\n" << std::flush;
            paid["militia_smallarms"] = Value(std::int64_t{1});
            paid["peoples_army"] = Value(std::int64_t{1});
            auto fields = std::get<Value::Object>(value(selected, "dillen.force.node", "values").data);
            fields["technology_components"] = Value(paid);
            const auto provenance = value(selected, "dillen.source.initialization", "history");
            kernel::WorldTransaction fixture;
            set(fixture, selected, "dillen.force.node", "values", Value(fields));
            set(fixture, selected, "dillen.force.military", "strength", Value(0.25));
            set(fixture, selected, "dillen.force.military", "organisation", Value(3.0));
            apply(fixture);
            const auto transaction = CompileCountryEffect("refresh_paid_unit_attributes = yes", "", "dillen.force.node");
            runtime::SemanticEffectArguments arguments;
            arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                kernel::StableEntityTypeId("dillen.force.node").value, selected.value, {}};
            for (const auto& role : transaction.effects.subject.roles)
                if (role.schema.name == "world")
                    arguments.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
                        kernel::StableEntityTypeId("dillen.world.state").value, apps::NativeWorldClockBinding().entity.value}});
                else arguments.roles.push_back(std::nullopt);
            const auto refresh = [&] {
                return Session().Runtime().ApplySemanticTransaction(transaction, arguments, Session().World().Tick(), Policy());
            };
            const auto fixtureSave = save();
            auto limitedPolicy = Policy();
            limitedPolicy.instructionBudget = 64;
            Require(!Session().Runtime().ApplySemanticTransaction(transaction, arguments, Session().World().Tick(), limitedPolicy)
                && save() == fixtureSave, "paid attribute budget exhaustion leaked partial writes");
            const auto result = refresh();
            Require(static_cast<bool>(result), "paid attributes refresh failed: " + result.effects.message + result.precondition.message);
            Require(value(selected, "dillen.force.military", "paid_attributes_ready") == Value(true),
                "paid attributes retain missing inputs for the defined militia subtotal");
            const auto attributes = std::get<Value::Object>(value(selected, "dillen.force.military", "paid_attributes").data);
            Require(attributes.count("soft_attack") && attributes.count("default_organisation")
                && std::abs(std::get<double>(attributes.at("soft_attack").data) - 0.97) < 1e-9
                && std::abs(std::get<double>(attributes.at("default_organisation").data) - 25.0) < 1e-9,
                "paid technology subtotal differs from frozen militia base plus purchased levels");
            Require(value(selected, "dillen.force.military", "paid_components") == Value(paid)
                && value(selected, "dillen.force.military", "strength") == Value(0.25)
                && value(selected, "dillen.force.military", "organisation") == Value(3.0)
                && value(selected, "dillen.source.initialization", "history") == provenance,
                "attribute refresh healed the unit, rewrote paid components or changed historical provenance");
            const auto refreshed = save();
            restore(fixtureSave);
            Require(static_cast<bool>(refresh()) && save() == refreshed, "paid attribute continuation diverged after reload");
            const auto owners = inspector.Related(selected, "dillen.country.force_node", true);
            Require(owners.size() == 1, "paid component fixture has no unique owner");
            auto levels = std::get<Value::Object>(value(owners.front(), "dillen.country.projects", "levels").data);
            levels["militia_smallarms"] = Value(std::int64_t{7});
            kernel::WorldTransaction ownerChange;
            set(ownerChange, owners.front(), "dillen.country.projects", "levels", Value(levels));
            apply(ownerChange);
            Require(static_cast<bool>(refresh())
                && value(selected, "dillen.force.military", "paid_attributes") == Value(attributes),
                "existing purchased parts unexpectedly followed the country's current technology");
            const auto validState = save();
            const auto reject = [&](Value::Object invalid, const std::string& label) {
                restore(validState);
                auto altered = fields;
                altered["technology_components"] = Value(std::move(invalid));
                kernel::WorldTransaction change;
                set(change, selected, "dillen.force.node", "values", Value(std::move(altered)));
                apply(change);
                const auto before = save();
                Require(!refresh() && save() == before, "invalid paid components partially committed: " + label);
            };
            auto invalid = paid;
            invalid.erase("militia_smallarms");
            reject(invalid, "missing purchased component");
            invalid = paid;
            invalid["militia_smallarms"] = Value(std::int64_t{-1});
            reject(invalid, "negative level");
            invalid["militia_smallarms"] = Value(1.5);
            reject(invalid, "fractional purchased level");
            invalid = paid;
            invalid["unknown_paid_component"] = Value(std::int64_t{1});
            reject(invalid, "unknown component");
            restore(initial);
            const auto actor = inspector.Country("CHI");
            const auto capitals = inspector.Related(actor, "dillen.country.capital_region");
            Require(capitals.size() == 1, "paid deployment fixture requires the declared capital");
            const auto province = std::get<std::int64_t>(value(capitals.front(), "dillen.map.geography", "source_id").data);
            const auto deployCommand = "deploy_unit = { project = 9000001 province = " + std::to_string(province) + " }";
            const auto completedFixture = [&](const Value::Object& components) {
                Value::Object part{{"key", Value("militia_brigade")}, {"definition", fields.at("type")},
                    {"experience", Value(0.0)}, {"component_levels", Value(components)}};
                Value::Object completed{{"id", Value(std::int64_t{9000001})}, {"kind", Value("military")},
                    {"state", Value("ready_military")}, {"reserve", Value(false)}, {"key", Value("militia_brigade")},
                    {"parts", Value(Value::List{Value(part)})}};
                kernel::WorldTransaction transaction;
                set(transaction, actor, "dillen.country.projects", "completed", Value(Value::List{Value(completed)}));
                apply(transaction);
            };
            completedFixture(paid);
            kernel::WorldTransaction missingOfficers;
            set(missingOfficers, actor, "dillen.country.officers", "initialized", Value(false));
            apply(missingOfficers);
            const auto nonzero = save();
            Require(!ApplyCountryEffect("CHI", deployCommand) && save() == nonzero,
                "nonzero deployment bypassed missing authoritative officers or leaked staged entities");
            restore(initial);
            auto zero = paid;
            for (auto& component : zero.MutableItems()) component.second = Value(std::int64_t{0});
            completedFixture(zero);
            const auto beforeDeploy = save();
            const auto originalForces = inspector.Entities("dillen.force.node").size();
            const auto deploy = [&] {
                const auto result = ApplyCountryEffect("CHI", deployCommand);
                if (!result)
                {
                    const auto rejection = resultText_;
                    Require(save() == beforeDeploy, "zero-level deployment rejection leaked state");
                    auto diagnosticPolicy = Policy();
                    diagnosticPolicy.instructionBudget = 1000000;
                    const auto diagnostic = ApplyCountryEffect("CHI", deployCommand, "", diagnosticPolicy);
                    std::cout << "ROUND9 ZERO DEPLOY DIAGNOSTIC: " << resultText_
                        << "; instructions=" << diagnostic.budget.instructionsConsumed
                        << "; diagnostic only, not normal-budget acceptance\n" << std::flush;
                    restore(beforeDeploy);
                    resultText_ = rejection;
                }
                Require(static_cast<bool>(result), "complete zero-level paid deployment failed: " + resultText_);
                std::cout << "ROUND9 ZERO DEPLOY NORMAL: instructions=" << result.budget.instructionsConsumed
                    << "; budget=" << Policy().instructionBudget << std::endl;
            };
            deploy();
            Require(inspector.Entities("dillen.force.node").size() == originalForces + 2,
                "paid deployment did not atomically create exactly one formation and one part");
            const auto& completed = std::get<Value::List>(inspector.Field(actor, "dillen.country.projects", "completed")->data);
            const auto& deployed = std::get<Value::Object>(completed.front().data);
            Require(deployed.at("state") == Value("deployed"), "paid project was not marked deployed");
            const auto formation = kernel::EntityId{std::get<kernel::MechanismReference>(deployed.at("unit").data).value};
            const auto children = inspector.Related(formation, "dillen.force.parent", true);
            Require(children.size() == 1
                && value(children.front(), "dillen.force.military", "paid_attributes_ready") == Value(true)
                && value(children.front(), "dillen.force.military", "paid_components") == Value(zero)
                && value(children.front(), "dillen.force.military", "strength") == Value(30.0)
                && value(children.front(), "dillen.force.military", "paid_effective_ready") == Value(true)
                && value(children.front(), "dillen.force.military", "organisation")
                    == std::get<Value::Object>(value(children.front(), "dillen.force.military", "paid_effective_attributes").data).at("initial_organisation")
                && value(children.front(), "dillen.force.military", "organisation_source") == Value("production.paid_effective.initial_organisation"),
                "zero-level deployment bypassed the shared effective organisation producer");
            const auto afterDeploy = save();
            Require(!ApplyCountryEffect("CHI", deployCommand) && save() == afterDeploy,
                "completed deployment could be consumed twice");
            restore(beforeDeploy);
            deploy();
            Require(save() == afterDeploy, "paid deployment identities or attributes diverged after reload");
            const auto finalSubject = children.front();
            auto finalFields = std::get<Value::Object>(value(finalSubject, "dillen.force.node", "values").data);
            finalFields["technology_components"] = Value(paid);
            kernel::WorldTransaction finalFixture;
            set(finalFixture, finalSubject, "dillen.force.node", "values", Value(finalFields));
            set(finalFixture, finalSubject, "dillen.force.military", "strength", Value(0.25));
            set(finalFixture, finalSubject, "dillen.force.military", "organisation", Value(3.0));
            apply(finalFixture);
            auto finalArguments = arguments;
            finalArguments.subject->id = finalSubject.value;
            Require(static_cast<bool>(Session().Runtime().ApplySemanticTransaction(
                transaction, finalArguments, Session().World().Tick(), Policy())), "isolated final subtotal refresh failed");
            const auto finalTransaction = CompileCountryEffect("refresh_paid_unit_effective_attributes = yes", "", "dillen.force.node");
            const auto refreshFinal = [&] {
                return Session().Runtime().ApplySemanticTransaction(finalTransaction, finalArguments, Session().World().Tick(), Policy());
            };
            host::WorldClockReading clock;
            std::string clockMessage;
            const auto clockBinding = apps::NativeWorldClockBinding();
            Require(host::ReadWorldClock(Session().Runtime(), clockBinding, clock, clockMessage), clockMessage);
            const auto* calendarDefinition = Session().StaticDefinitions().Find(clock.calendar);
            Require(calendarDefinition != nullptr, "paid deployment calendar definition missing");
            kernel::FixedCalendar calendar;
            calendar.unitsPerDay = static_cast<std::uint64_t>(std::get<std::int64_t>(calendarDefinition->fields.at(clockBinding.unitsPerDayField).data));
            calendar.unitsPerTick = static_cast<std::uint64_t>(std::get<std::int64_t>(calendarDefinition->fields.at(clockBinding.unitsPerTickField).data));
            for (const auto& length : std::get<Value::List>(calendarDefinition->fields.at(clockBinding.monthLengthsField).data))
                calendar.monthLengths.push_back(static_cast<std::uint64_t>(std::get<std::int64_t>(length.data)));
            std::uint64_t currentUnits = 0;
            Require(calendar.Encode(clock.date, currentUnits, clockMessage), clockMessage);
            Value::Object snapshot;
            for (const auto& entry : std::vector<std::vector<std::string>>{
                {"technology_levels", "dillen.country.technology", "source_levels"},
                {"technology_sources", "dillen.country.technology", "sources"},
                {"technology_scalars", "dillen.country.technology", "scalars"},
                {"law_sources", "dillen.country.modifier_inputs", "law_sources"},
                {"minister_sources", "dillen.country.modifier_inputs", "minister_sources"},
                {"event_sources", "dillen.country.modifier_inputs", "event_sources"},
                {"difficulty_sources", "dillen.country.modifier_inputs", "difficulty_sources"},
                {"modifier_contributions", "dillen.country.modifier_inputs", "contributions"},
                {"selected_laws", "dillen.country.laws", "selected"},
                {"permanent_modifiers", "dillen.country.modifiers", "permanent"},
                {"timed_modifiers", "dillen.country.modifiers", "timed"}})
                snapshot.emplace(entry[0], value(actor, entry[1], entry[2]));
            const Value evidence(Value::Object{{"provider", Value("round9.isolated.organisation_fixture")},
                {"evidence", Value(Value::Object{{"isolated_test_input", Value(true)}})}});
            Value::Object organisation{{"complete", Value(true)}, {"profile", Value("regular_new_formation")},
                {"country", Value(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity,
                    kernel::StableEntityTypeId("dillen.country").value, actor.value})},
                {"definition", fields.at("type")}, {"parent_kind", Value("division")}, {"branch", Value("land")},
                {"valid_at_units", Value(static_cast<std::int64_t>(currentUnits))},
                {"hierarchy_bonus_raw", Value(std::int64_t{0})}, {"country_multiplier_applies", Value(true)},
                {"country_multiplier_raw", Value(std::int64_t{1200})}, {"branch_modifier_raw", Value(std::int64_t{100})},
                {"snapshot", Value(snapshot)}, {"sources", Value(Value::Object{{"hierarchy_bonus", evidence},
                    {"country_multiplier", evidence}, {"branch_modifier", evidence}})}};
            const auto assignOrganisation = [&](const Value::Object& input) {
                auto inputs = std::get<Value::Object>(value(actor, "dillen.country.production", "unit_inputs").data);
                auto unitInput = inputs.count("militia_brigade")
                    ? std::get<Value::Object>(inputs.at("militia_brigade").data) : Value::Object{};
                unitInput["organisation"] = Value(input);
                inputs["militia_brigade"] = Value(unitInput);
                kernel::WorldTransaction change;
                set(change, actor, "dillen.country.production", "unit_inputs", Value(inputs));
                apply(change);
            };
            for (const auto& fault : {std::string("complete"), std::string("valid_at_units"),
                std::string("snapshot"), std::string("sources")})
            {
                auto invalidInput = organisation;
                if (fault == "complete") invalidInput[fault] = Value(false);
                else if (fault == "valid_at_units") invalidInput[fault] = Value(static_cast<std::int64_t>(currentUnits) - 1);
                else invalidInput[fault] = Value(Value::Object{});
                assignOrganisation(invalidInput);
                const auto incomplete = refreshFinal();
                Require(static_cast<bool>(incomplete)
                    && value(finalSubject, "dillen.force.military", "paid_effective_ready") == Value(false)
                    && value(finalSubject, "dillen.force.military", "paid_effective_status") == Value("incomplete_or_stale_organisation_inputs")
                    && value(finalSubject, "dillen.force.military", "paid_effective_attributes") == Value(Value::Object{})
                    && value(finalSubject, "dillen.force.military", "strength") == Value(0.25)
                    && value(finalSubject, "dillen.force.military", "organisation") == Value(3.0),
                    "invalid organisation source became effective or changed unit state: " + fault);
            }
            assignOrganisation(organisation);
            const auto beforeFinalRefresh = save();
            const auto finalResult = refreshFinal();
            Require(static_cast<bool>(finalResult), "isolated final attribute refresh failed: " + finalResult.effects.message);
            const auto finalAttributes = std::get<Value::Object>(value(finalSubject, "dillen.force.military", "paid_effective_attributes").data);
            Require(finalAttributes.at("max_organisation_raw") == Value(std::int64_t{33000})
                && value(finalSubject, "dillen.force.military", "strength") == Value(0.25)
                && value(finalSubject, "dillen.force.military", "organisation") == Value(3.0),
                "isolated final arithmetic changed or attribute refresh healed the unit");
            const auto afterFinalRefresh = save();
            restore(beforeFinalRefresh);
            Require(static_cast<bool>(refreshFinal()) && save() == afterFinalRefresh,
                "isolated final attribute refresh diverged after reload");
            restore(initial);
            completedFixture(paid);
            const auto beforeEffectiveDeploy = save();
            std::cout << "ROUND9 DEPLOY SOURCES: technology="
                << inspector.Text(inspector.Field(actor, "dillen.country.technology", "catalog_ready"))
                << " difficulty=" << inspector.Text(inspector.Field(actor, "dillen.country.modifier_inputs", "difficulty_ready"))
                << " missing=" << inspector.Text(inspector.Field(actor, "dillen.country.modifier_inputs", "missing"))
                << std::endl;
            const auto effectiveDeploy = ApplyCountryEffect("CHI", deployCommand);
            if (!effectiveDeploy)
            {
                Require(save() == beforeEffectiveDeploy, "nonzero deployment rejection leaked staged state");
                const auto rejection = resultText_;
                auto profilingPolicy = Policy();
                profilingPolicy.instructionBudget = 1048576;
                const auto profiled = ApplyCountryEffect("CHI", deployCommand, "", profilingPolicy);
                std::cerr << "ROUND9 DEPLOY COST ONLY: committed=" << static_cast<bool>(profiled)
                    << " instructions=" << profiled.budget.instructionsConsumed
                    << " bounded_diagnostic_budget=" << profilingPolicy.instructionBudget
                    << " message=" << profiled.effects.message
                    << " detail=" << resultText_
                    << "; diagnostic world restored, not normal-policy acceptance" << std::endl;
                restore(beforeEffectiveDeploy);
                resultText_ = rejection;
            }
            Require(static_cast<bool>(effectiveDeploy),
                "nonzero paid deployment with actual organisation sources failed: " + resultText_);
            std::cout << "ROUND9 NONZERO DEPLOY NORMAL: instructions=" << effectiveDeploy.budget.instructionsConsumed
                << "; budget=" << Policy().instructionBudget << std::endl;
            const auto& effectiveCompleted = std::get<Value::List>(inspector.Field(actor, "dillen.country.projects", "completed")->data);
            const auto& effectiveProject = std::get<Value::Object>(effectiveCompleted.front().data);
            const auto effectiveFormation = kernel::EntityId{std::get<kernel::MechanismReference>(effectiveProject.at("unit").data).value};
            const auto effectiveChildren = inspector.Related(effectiveFormation, "dillen.force.parent", true);
            Require(effectiveProject.at("state") == Value("deployed") && effectiveChildren.size() == 1
                && inspector.Entities("dillen.force.node").size() == originalForces + 2,
                "nonzero deployment did not consume exactly one completed project");
            const auto effectivePart = effectiveChildren.front();
            const auto effectiveAttributes = std::get<Value::Object>(value(effectivePart, "dillen.force.military", "paid_effective_attributes").data);
            const auto* actualInput = inspector.Member(inspector.Member(inspector.Field(actor,
                "dillen.country.production", "unit_inputs"), "militia_brigade"), "organisation");
            const auto inputInteger = [&](const std::string& key) {
                const auto* member = inspector.Member(actualInput, key);
                Require(member && std::holds_alternative<std::int64_t>(member->data), "actual organisation source missing: " + key);
                return std::get<std::int64_t>(member->data);
            };
            const auto expectedRaw = ((std::int64_t{25000} + inputInteger("hierarchy_bonus_raw"))
                * inputInteger("country_multiplier_raw") / 1000)
                * (1000 + inputInteger("branch_modifier_raw")) / 1000;
            const auto internalOrganisation = kernel::DecimalToInternal(static_cast<double>(expectedRaw) / 1000.0);
            double storedOrganisation = 0;
            Require(internalOrganisation && kernel::InternalToStorage(internalOrganisation.scaled, storedOrganisation),
                "actual organisation storage oracle overflow");
            Require(value(effectivePart, "dillen.force.military", "paid_effective_ready") == Value(true)
                && value(effectivePart, "dillen.force.military", "paid_components") == Value(paid)
                && value(effectivePart, "dillen.force.military", "strength") == Value(30.0)
                && value(effectivePart, "dillen.force.military", "organisation") == Value(storedOrganisation)
                && effectiveAttributes.at("max_organisation_raw") == Value(expectedRaw),
                "nonzero deployment did not apply paid attributes and actual effective organisation atomically");
            const auto afterEffectiveDeploy = save();
            Require(!ApplyCountryEffect("CHI", deployCommand) && save() == afterEffectiveDeploy,
                "nonzero deployment could consume the completed project twice");
            restore(beforeEffectiveDeploy);
            Require(static_cast<bool>(ApplyCountryEffect("CHI", deployCommand)) && save() == afterEffectiveDeploy,
                "nonzero deployment continuation or generated identities diverged after reload");
            std::cout << "ROUND9 PAID COMPONENT PASS: real militia entity=" << selected.value
                << "; isolated purchased levels, soft attack 0.97 / base organisation subtotal 25; no healing or source rewrite, country-level independence, strict invalid rollback, synchronous zero/nonzero deployment and deterministic reload. Isolated final arithmetic 33 is separate from actual deployment organisation "
                << storedOrganisation
                << ". Completed project remains a fixture, not complete production payment acceptance.\n" << std::flush;
        }
        catch (...)
        {
            restore(initial);
            throw;
        }
        restore(initial);
    }

    void CheckRoundNinePoolRouting()
    {
        using Value = kernel::MechanismValue;
        using Block = kernel::AlgorithmSemanticEffectBlock;
        using Scope = kernel::AlgorithmSemanticScope;
        using Root = kernel::AlgorithmSemanticScopeRootKind;
        const auto& catalog = Session().Catalog();
        apps::NativeWorldInspector inspector(Session());
        const auto actor = inspector.Country("CHI");
        const auto capitals = inspector.Related(actor, "dillen.country.capital_region");
        Require(capitals.size() == 1, "pool fixture requires one declared capital");
        const auto capital = capitals.front();
        std::vector<kernel::EntityId> ports;
        for (const auto province : inspector.Related(actor, "dillen.country.controls_region"))
        {
            if (province != capital && inspector.Field(province, "dillen.supply.province", "amounts"))
                ports.push_back(province);
            if (ports.size() == 2) break;
        }
        Require(ports.size() == 2, "pool fixture requires two controlled province identities");
        const auto home = ports[0];
        const auto overseas = ports[1];
        const auto countryType = kernel::StableEntityTypeId("dillen.country");
        const auto provinceType = kernel::StableEntityTypeId("dillen.map.region");
        const std::string convoy = "dillen.country.convoys", supply = "dillen.supply.province", stocks = "dillen.country.stockpiles";
        const auto convoyType = kernel::StableComponentTypeId(convoy);
        const auto supplyType = kernel::StableComponentTypeId(supply);
        Require(catalog.FindContextProgram(kernel::StableContextProgramId("dillen.supply.network::daily")) != nullptr,
            "native supply network context program is not mounted");
        const auto network = CompileCountryEffect("run_supply_convoys = yes", "", "dillen.world.state", "game.supply.network");
        Require(network.resolved && network.effects.resolved, "native supply convoy Semantic IR is unresolved");
        const auto writes = [&](const Block& block, kernel::ComponentTypeId component,
                                const std::string& fieldName, const std::string& key) {
            return std::any_of(block.effects.begin(), block.effects.end(), [&](const auto& effect) {
                if (effect.component != component || effect.fieldName != fieldName || !effect.operand) return false;
                return std::any_of(effect.operand->nodes.begin(), effect.operand->nodes.end(), [&](const auto& node) {
                    const auto* text = std::get_if<std::string>(&node.constant.data);
                    return node.kind == kernel::AlgorithmSemanticExpressionKind::Constant && text && *text == key;
                });
            });
        };
        const Block* routing = nullptr;
        const Block* dispatch = nullptr;
        const Block* returns = nullptr;
        std::optional<kernel::AlgorithmSemanticEffect> stamp;
        std::function<void(const Block&)> visit = [&](const Block& block) {
            if (block.scope.name == "capital" && writes(block, convoyType, "work", "source_pool_kind"))
            {
                Require(!routing, "ambiguous source pool routing block");
                routing = &block;
            }
            if (block.scope.name == "destination" && writes(block, convoyType, "work", "settlement_ready"))
            {
                Require(!dispatch, "ambiguous cargo settlement block");
                dispatch = &block;
            }
            if (block.scope.name == "capital" && std::any_of(block.blocks.begin(), block.blocks.end(), [&](const auto& child) {
                    return child.scope.name == "hub" && writes(child, supplyType, "returned", "overseas_status");
                }))
            {
                Require(!returns, "ambiguous overseas return block");
                returns = &block;
            }
            for (const auto& effect : block.effects)
            {
                Block candidate;
                candidate.effects.push_back(effect);
                if (writes(candidate, convoyType, "work", "validated_day"))
                {
                    Require(!stamp.has_value(), "ambiguous convoy calendar stamp");
                    stamp = effect;
                }
            }
            for (const auto& child : block.blocks) visit(child);
        };
        visit(network.effects.block);
        Require(routing && dispatch && returns && stamp, "native supply convoy routing source blocks were not found");
        const auto reference = [&](kernel::EntityId entity, bool country = false) {
            return Value(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity,
                country ? countryType.value : provinceType.value, entity.value});
        };
        const auto constant = [](Value value) {
            kernel::AlgorithmSemanticExpression expression;
            kernel::AlgorithmSemanticExpressionNode node;
            node.kind = kernel::AlgorithmSemanticExpressionKind::Constant;
            node.constant = std::move(value);
            expression.nodes.push_back(std::move(node));
            expression.root = 0;
            return expression;
        };
        const auto bindProvince = [&](const std::string& name, kernel::EntityId entity) {
            Scope scope;
            scope.root = Root::Graph;
            scope.name = name;
            scope.graphStart = constant(reference(entity));
            scope.graphGoal = scope.graphStart;
            scope.graphFrom = "pool_fixture_" + name;
            scope.graphNodeLimit = 1;
            scope.graphIncludeStart = true;
            Scope neighbor;
            neighbor.root = Root::Current;
            scope.graphNeighbors.push_back(neighbor);
            return scope;
        };
        const auto compile = [&](std::vector<Block> blocks, kernel::EntityId origin, kernel::EntityId destination,
                                 std::vector<kernel::AlgorithmSemanticEffect> effects = {}) {
            Block body;
            body.scope.root = Root::Current;
            body.effects = std::move(effects);
            for (std::size_t index = 0; index < body.effects.size(); ++index)
                body.sequence.push_back({Block::StepKind::Effect, index});
            body.blocks = std::move(blocks);
            for (std::size_t index = 0; index < body.blocks.size(); ++index)
                body.sequence.push_back({Block::StepKind::Block, index});
            Scope rules;
            rules.root = Root::StaticDefinition;
            rules.name = "supply_rules";
            rules.staticDefinition = kernel::StableStaticDefinitionId(
                kernel::StableStaticDefinitionTypeId("dillen.supply.rules"), "dillen.supply.native");
            Scope clock;
            clock.root = Root::ComponentOwners;
            clock.queryKind = kernel::AlgorithmQueryKind::ComponentType;
            clock.queryType = kernel::StableComponentTypeId("dillen.world.clock").value;
            clock.name = "clock";
            Scope country;
            country.root = Root::Subject;
            country.name = "country";
            for (const auto& scope : {bindProvince("destination", destination), bindProvince("origin", origin), rules, clock, country})
            {
                Block wrapper;
                wrapper.scope = scope;
                wrapper.minimumMatches = 1;
                wrapper.maximumMatches = 1;
                wrapper.blocks.push_back(std::move(body));
                wrapper.sequence.push_back({Block::StepKind::Block, 0});
                body = std::move(wrapper);
            }
            kernel::AlgorithmSemanticQuerySubject subject;
            subject.referenceType = countryType.value;
            kernel::AlgorithmSemanticContextEffects compiled;
            kernel::AlgorithmSemanticBuildReport report;
            const bool resolved = kernel::ResolveContextSemanticEffects(body, subject, catalog, compiled, report);
            std::string message;
            for (const auto& issue : report.issues) message += issue.message + "; ";
            Require(resolved, "pool fixture cannot resolve original native supply convoy blocks: " + message);
            return compiled;
        };
        const auto outbound = compile({*routing, *dispatch}, home, overseas);
        const auto inbound = compile({*routing, *dispatch}, overseas, home);
        const auto samePool = compile({*routing, *dispatch}, home, capital);
        const auto returnOnly = compile({*returns}, home, overseas);
        const auto stampOnly = compile({}, home, overseas, {*stamp});
        auto isolatedWorld = Session().World();
        runtime::KernelRuntime isolated(isolatedWorld, catalog);
        persistence::RuntimePersistenceService persistence;
        const auto saveRuntime = [&](const runtime::KernelRuntime& runtime) {
            std::vector<std::uint8_t> bytes;
            const auto result = persistence.Save(runtime, bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto liveBefore = saveRuntime(Session().Runtime());
        const auto cloneLoaded = persistence.Load(isolated, liveBefore);
        Require(static_cast<bool>(cloneLoaded), cloneLoaded.message);
        const auto field = [&](kernel::EntityId entity, const std::string& componentName, const std::string& name) -> const Value& {
            const auto component = kernel::StableComponentTypeId(componentName);
            const auto slot = catalog.ResolveComponentFieldSlot(component, 1, name);
            const auto* stored = isolatedWorld.Components().Find(entity, component);
            Require(slot.has_value() && stored, "pool fixture field missing: " + componentName + "." + name);
            return stored->values.at(slot->value);
        };
        const auto set = [&](kernel::WorldTransaction& transaction, kernel::EntityId entity,
                             const std::string& componentName, const std::string& name, Value value) {
            const auto component = kernel::StableComponentTypeId(componentName);
            const auto slot = catalog.ResolveComponentFieldSlot(component, 1, name);
            Require(slot.has_value(), "pool fixture schema field missing");
            transaction.commands.push_back(kernel::WorldCommand::SetComponentField(entity, component, *slot, std::move(value)));
        };
        const auto apply = [&](const kernel::WorldTransaction& transaction) {
            Require(static_cast<bool>(isolated.ApplyImmediate(transaction, isolatedWorld.Tick())), "pool fixture transaction rejected");
        };
        const auto lower = [&](const kernel::AlgorithmSemanticContextEffects& program, std::uint32_t limit = 64000000) {
            kernel::AlgorithmExecutionPolicy policy;
            policy.instructionBudget = limit;
            runtime::AlgorithmExecutionBudget budget(policy);
            runtime::SemanticEffectContext context{isolatedWorld, catalog, budget, isolatedWorld.Tick()};
            context.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity, countryType.value, actor.value, {}};
            return runtime::LowerSemanticContextEffects(program, context);
        };
        const auto execute = [&](const kernel::AlgorithmSemanticContextEffects& program) {
            const auto outcome = lower(program);
            Require(static_cast<bool>(outcome), "pool source block rejected: " + outcome.message
                + " at line " + std::to_string(outcome.sourceSpan.begin.line));
            apply(kernel::WorldTransaction{outcome.commands});
        };
        const auto object = [&](kernel::EntityId entity, const std::string& component, const std::string& name) {
            return std::get<Value::Object>(field(entity, component, name).data);
        };
        const Value::Object zeros{{"supplies", Value(0.0)}, {"fuel", Value(0.0)}, {"energy", Value(0.0)}};
        const auto setup = [&](kernel::EntityId origin, kernel::EntityId destination, const std::string& cargoKey) {
            kernel::WorldTransaction fixture;
            set(fixture, actor, stocks, "amounts", Value(Value::Object{{"energy", Value(100.0)}, {"supplies", Value(100.0)}, {"fuel", Value(100.0)}}));
            Value::Object cargo;
            for (const auto* key : {"supplies", "fuel", "money", "crude_oil", "metal", "energy", "rare_materials"})
                cargo[key] = Value(cargoKey == key);
            Value::Object work{{"origin", reference(origin)}, {"destination", reference(destination)}, {"cargo", Value(cargo)},
                {"ships", Value(std::int64_t{4})}, {"required_ships", Value(std::int64_t{4})}, {"route_valid", Value(true)},
                {"pool_routing_ready", Value(false)}, {"transfers", Value(Value::Object{})}, {"resource_status", Value(Value::Object{})},
                {"daily", Value(zeros)}, {"last_day", Value(std::int64_t{-1})}};
            set(fixture, actor, convoy, "work", Value(work));
            set(fixture, actor, convoy, "route_valid", Value(true));
            set(fixture, actor, convoy, "today", Value(zeros));
            set(fixture, actor, convoy, "next_routes", Value(Value::List{}));
            for (const auto province : {capital, home, overseas})
            {
                for (const auto* key : {"area_known", "connected", "pool_known", "demand_known", "port_capacity_known"})
                    set(fixture, province, supply, key, Value(true));
                set(fixture, province, supply, "owner_area", reference(province == overseas ? overseas : capital));
                set(fixture, province, supply, "root", reference(province == overseas ? overseas : capital));
                set(fixture, province, supply, "capital_alias", Value(province == capital));
                set(fixture, province, supply, "is_root", Value(province != home));
                set(fixture, province, supply, "pool_country", reference(actor, true));
                set(fixture, province, supply, "port_capacity", Value(10.0));
                set(fixture, province, supply, "amounts", Value(Value::Object{{"energy", Value(province == overseas ? 7.0 : 999.0)},
                    {"supplies", Value(100.0)}, {"fuel", Value(100.0)}}));
                for (const auto* key : {"request", "demand", "used", "returned"}) set(fixture, province, supply, key, Value(zeros));
            }
            apply(fixture);
        };
        const auto energy = [&](kernel::EntityId entity, const std::string& component) {
            return std::get<double>(object(entity, component, "amounts").at("energy").data);
        };
        const auto total = [&]() { return energy(actor, stocks) + energy(home, supply) + energy(overseas, supply); };
        const auto expect = [&](double nation, double homeStock, double overseasStock, const std::string& status) {
            Require(energy(actor, stocks) == nation && energy(home, supply) == homeStock && energy(overseas, supply) == overseasStock,
                "pool routing changed the wrong inventory");
            Require(object(actor, convoy, "work").at("status") == Value(status), "pool routing status mismatch: " + status);
        };
        setup(home, overseas, "energy");
        const auto conserved = total();
        const auto beforeExport = saveRuntime(isolated);
        execute(outbound);
        expect(90, 999, 17, "settled");
        Require(total() == conserved && object(actor, convoy, "work").at("source_pool") == reference(actor, true)
            && object(actor, convoy, "work").at("destination_pool") == reference(overseas), "export identity or conservation failed");
        const auto exported = saveRuntime(isolated);
        const auto restoredExport = persistence.Load(isolated, beforeExport);
        Require(static_cast<bool>(restoredExport), restoredExport.message);
        execute(outbound);
        Require(saveRuntime(isolated) == exported, "pool export continuation diverged after reload");
        setup(overseas, home, "energy");
        execute(inbound);
        expect(107, 999, 0, "settled");
        Require(total() == conserved && object(actor, convoy, "work").at("destination_pool") == reference(actor, true),
            "overseas cargo did not credit the national pool");
        setup(home, capital, "supplies");
        execute(samePool);
        Require(object(actor, stocks, "amounts").at("supplies") == Value(100.0)
            && object(actor, convoy, "work").at("status") == Value("same_pool_noop")
            && object(actor, convoy, "today").at("supplies") == Value(0.0), "same national pool was counted as a shipment");
        setup(home, overseas, "energy");
        kernel::WorldTransaction missing;
        auto local = object(overseas, supply, "amounts");
        local.erase("energy");
        set(missing, overseas, supply, "amounts", Value(local));
        auto missingWork = object(actor, convoy, "work");
        auto selectedCargo = std::get<Value::Object>(missingWork.at("cargo").data);
        selectedCargo["supplies"] = Value(true);
        missingWork["cargo"] = Value(selectedCargo);
        set(missing, actor, convoy, "work", Value(missingWork));
        apply(missing);
        const auto stocksBeforeMissing = object(actor, stocks, "amounts");
        execute(outbound);
        Require(object(actor, stocks, "amounts") == stocksBeforeMissing && object(overseas, supply, "amounts") == local
            && object(actor, convoy, "work").at("status") == Value("rejected_resource_or_network"),
            "missing destination stock fabricated inventory or committed partial cargo");
        setup(overseas, home, "energy");
        kernel::WorldTransaction overallocated;
        auto excessWork = object(actor, convoy, "work");
        excessWork["ships"] = Value(std::int64_t{8});
        set(overallocated, actor, convoy, "work", Value(excessWork));
        apply(overallocated);
        execute(inbound);
        expect(100, 999, 7, "rejected_resource_or_network");
        Require(std::get<Value::Object>(object(actor, convoy, "work").at("resource_status").data).at("energy")
            == Value("insufficient_origin_balance"), "overallocated route silently clamped efficiency or overdrawn stock");
        setup(home, overseas, "energy");
        execute(stampOnly);
        const auto validatedDay = object(actor, convoy, "work").at("validated_day");
        kernel::WorldTransaction returnFixture;
        Value::List routes;
        for (const std::int64_t ships : {1, 2})
            routes.push_back(Value(Value::Object{{"validated_day", validatedDay}, {"route_valid", Value(true)},
                {"pool_routing_ready", Value(true)}, {"source_national", Value(true)}, {"destination", reference(overseas)},
                {"ships", Value(ships)}, {"required_ships", Value(std::int64_t{4})}}));
        set(returnFixture, actor, convoy, "next_routes", Value(routes));
        set(returnFixture, overseas, supply, "request", Value(Value::Object{{"supplies", Value(5.0)}, {"fuel", Value(0.0)}}));
        set(returnFixture, overseas, supply, "demand", Value(Value::Object{{"supplies", Value(2.0)}, {"fuel", Value(0.0)}}));
        apply(returnFixture);
        execute(returnOnly);
        Require(object(actor, stocks, "amounts").at("supplies") == Value(107.5)
            && object(overseas, supply, "amounts").at("supplies") == Value(92.5)
            && object(overseas, supply, "returned").at("overseas_capacity") == Value(7.5),
            "overseas surplus ignored aggregated inbound capacity or credited the wrong pool");
        setup(home, overseas, "energy");
        const auto beforeBudget = saveRuntime(isolated);
        const auto exhausted = lower(outbound, 1);
        Require(!exhausted && exhausted.commands.empty() && saveRuntime(isolated) == beforeBudget,
            "pool budget failure leaked a partial transaction");
        Require(saveRuntime(Session().Runtime()) == liveBefore
            && *inspector.Field(apps::NativeWorldClockBinding().entity, "dillen.supply.world", "mode") == Value("deferred"),
            "isolated pool accounting changed the live world or enabled supply network");
        std::cout << "ROUND9 POOL ROUTING PASS: original game.supply.network convoy routing/cargo/return IR, explicit isolated pools and port capacity; "
            << "national export/import, same-pool no-op, conservation, missing-key rejection, overdraw, return capacity, reload and budget rollback. "
            << "Route topology validation and whole-day supply are not exercised; live network remains deferred.\n" << std::flush;
    }

    void CheckResearchConditions()
    {
        Require(unifiedSession_ && worldDate_.has_value(), "research check requires the historical session");
        using Value = kernel::MechanismValue;
        apps::NativeWorldInspector inspector(Session());
        const auto country = inspector.Country("CHI");
        persistence::RuntimePersistenceService persistence;
        const auto save = [&]() {
            std::vector<std::uint8_t> bytes;
            const auto result = persistence.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            const auto result = persistence.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
        };
        const auto type = kernel::StableStaticDefinitionTypeId("dillen.technology.definition");
        const auto* definition = Session().StaticDefinitions().Find(type, "dillen.technology.smallwarship_radar");
        Require(definition != nullptr, "real repeated-OR technology was not imported");
        const auto& allow = std::get<Value::List>(definition->fields.at("allow").data);
        Require(allow.size() == 1, "research allow root was merged or duplicated");
        const auto& alternatives = std::get<Value::List>(std::get<Value::Object>(allow.front().data).at("or").data);
        Require(alternatives.size() == 2, "independent OR blocks were overwritten or merged");
        const auto* artillery = Session().StaticDefinitions().Find(type, "dillen.technology.at_barrell_sights");
        Require(artillery != nullptr, "repaired artillery source was not imported");
        const auto& effects = std::get<Value::List>(artillery->fields.at("glider_anti_tank_brigade").data);
        Require(effects.size() == 1 && std::get<Value::Object>(effects.front().data).at("hard_attack") == Value(0.5),
            "minimal artillery repair changed the authored effect");
        const auto modelType = kernel::StableStaticDefinitionTypeId("dillen.technology.unit_model");
        const auto* model = Session().StaticDefinitions().Find(modelType, "dillen.technology.model.jap.seaplane_carrier.1");
        Require(model != nullptr && model->source.virtualPath == "models/jap - ships.txt" && model->source.line == 430,
            "model duplicate did not retain the explicitly ordered last source record");
        const auto& components = std::get<Value::List>(model->fields.at("components").data);
        const std::map<std::string, std::int64_t> expectedComponents = {
            {"carrier_hanger", 1}, {"carrier_antiaircraft", 0}, {"carrier_engine", 1},
            {"carrier_armour", 1}, {"largewarship_radar", 0}
        };
        std::map<std::string, std::int64_t> actualComponents;
        for (const auto& component : components)
        {
            const auto& fields = std::get<Value::Object>(component.data);
            Require(actualComponents.emplace(std::get<std::string>(fields.at("technology").data),
                std::get<std::int64_t>(fields.at("level").data)).second, "model component identity repeated");
        }
        Require(actualComponents == expectedComponents, "model replacement changed authored component levels");
        const auto original = save();
        const auto japan = inspector.Country("JAP");
        const auto germany = inspector.Country("GER");
        const bool earlyHistory = worldDate_->year == 1933 && worldDate_->month == 1 && worldDate_->day == 1;
        Require(earlyHistory || (worldDate_->year == 1936 && worldDate_->month == 1 && worldDate_->day == 1),
            "research history check requires the documented 1933.1.1 or 1936.1.1 snapshot");
        const auto historicalProgress = [&](kernel::EntityId subject, const std::string& key, std::int64_t level,
                                            std::optional<double> progress) {
            const auto* current = inspector.Member(inspector.Field(subject, "dillen.country.projects", "levels"), key);
            const auto* pending = inspector.Member(inspector.Field(subject, "dillen.country.projects", "research_progress"), key);
            Require(current && *current == Value(level) && (progress ? pending && *pending == Value(*progress) : !pending),
                "fractional technology history mismatch: " + key + " level=" + inspector.Text(current)
                    + " pending=" + inspector.Text(pending));
            Require(std::get<Value::Object>(inspector.Field(subject, "dillen.country.projects", "history_technology")->data).empty(),
                "historical technology staging was retained as a second live state");
            Require(inspector.Origin(subject, key).find("countries/") != std::string::npos,
                "fractional technology history lost source provenance");
        };
        const auto initialProgress = earlyHistory ? std::optional<double>(50.0) : std::nullopt;
        double selectedProgress = initialProgress.value_or(0.0);
        historicalProgress(germany, "industral_efficiency", earlyHistory ? 3 : 4, initialProgress);
        historicalProgress(japan, "submarine_torpedoes", earlyHistory ? 1 : 3, initialProgress);
        runtime::SemanticEffectArguments historyArguments;
        historyArguments.subject = runtime::SemanticScopeSubject{
            kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, japan.value, {}};
        kernel::AlgorithmExecutionPolicy historyPolicy;
        historyPolicy.instructionBudget = 131072;
        const auto initializedRevision = Session().World().Revision();
        const auto repeatedInitialization = Session().Runtime().ApplyContextProgram(
            kernel::StableContextProgramId("dillen.technology.initialization::history"),
            std::nullopt, historyArguments, Session().World().Tick(), historyPolicy);
        Require(repeatedInitialization && repeatedInitialization.commit && !repeatedInitialization.commit->Changed()
                && Session().World().Revision() == initializedRevision,
            "repeated historical research initialization changed world state");
        historicalProgress(germany, "industral_efficiency", earlyHistory ? 3 : 4, initialProgress);
        historicalProgress(japan, "submarine_torpedoes", earlyHistory ? 1 : 3, initialProgress);
        const auto researchQueue = [&]() {
            return std::get<Value::List>(inspector.Field(japan, "dillen.country.projects", "research")->data);
        };
        Require(researchQueue().empty(), "historical partial progress implicitly queued research");
        const auto queueHistoricalResearch = [&]() {
            const auto selected = ApplyCountryEffect("JAP", "queue_research = submarine_torpedoes");
            Require(static_cast<bool>(selected),
                "historical partial research could not be selected: " + resultText_);
            const auto queued = researchQueue();
            Require(queued.size() == 1 && std::get<Value::Object>(queued.front().data).at("progress") == Value(selectedProgress),
                "research admission changed the date-selected historical progress");
            Require(inspector.Member(inspector.Field(japan, "dillen.country.projects", "research_progress"), "submarine_torpedoes") == nullptr,
                "selected research progress has two authoritative owners");
            const auto saved = save();
            restore(saved);
            Require(save() == saved, "historical research queue changed after save/reload");
        };
        queueHistoricalResearch();
        const auto selected = save();
        Require(!ApplyCountryEffect("JAP", "queue_research = submarine_torpedoes") && save() == selected,
            "duplicate research admission changed world state");
        if (earlyHistory)
        {
            const auto allocation = ApplyCountryEffect("JAP", "research_allocation = 1");
            Require(static_cast<bool>(allocation), "research allocation failed: " + resultText_);
            const auto beforeDay = save();
            const auto advanceResearch = [&]() {
                std::string message;
                std::uint64_t completed = 0;
                const bool advanced = host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), 24, completed, message);
                Require(advanced && completed == 24, "historical research clock failed: " + message);
                for (const auto& invocation : Session().Runtime().LastTickAlgorithms().invocations)
                    Require(static_cast<bool>(invocation), "historical research daily algorithm failed: " + invocation.message
                        + " at line " + std::to_string(invocation.sourceSpan.begin.line)
                        + " instructions=" + std::to_string(invocation.budget.instructionsConsumed));
                const auto world = apps::NativeWorldClockBinding().entity;
                Require(*inspector.Field(world, "dillen.supply.world", "mode") == Value("deferred")
                    && *inspector.Field(world, "dillen.supply.world", "status") == Value("deferred_round8_checkpoint")
                    && *inspector.Field(world, "dillen.supply.world", "days") == Value(std::int64_t{0})
                    && *inspector.Field(world, "dillen.supply.world", "flow_ready") == Value(false),
                    "adjusted checkpoint silently activated unfinished supply settlement");
            };
            advanceResearch();
            const auto progressed = researchQueue();
            Require(progressed.size() == 1, "historical research disappeared during daily investment");
            const double afterDay = std::get<double>(std::get<Value::Object>(progressed.front().data).at("progress").data);
            Require(afterDay > selectedProgress && afterDay < 100.0,
                "daily research did not add investment to the historical half-completed progress");
            const auto continuation = save();
            restore(beforeDay);
            advanceResearch();
            Require(save() == continuation, "historical research daily continuation diverged after reload");
            selectedProgress = afterDay;
            std::cout << "HISTORICAL RESEARCH DAILY PASS: JAP submarine_torpedoes 50 -> " << afterDay
                << "%; real leadership allocation, no inventory/technology fixture, byte-identical continuation; supply explicitly deferred" << std::endl;
        }
        const auto projectId = std::get<std::int64_t>(std::get<Value::Object>(researchQueue().front().data).at("id").data);
        const auto cancellation = ApplyCountryEffect("JAP", "cancel_project = " + std::to_string(projectId));
        Require(static_cast<bool>(cancellation),
            "research cancellation failed: " + resultText_);
        Require(researchQueue().empty(), "cancelled research remained selected");
        historicalProgress(japan, "submarine_torpedoes", earlyHistory ? 1 : 3, selectedProgress);
        const auto cancelled = save();
        restore(cancelled);
        Require(save() == cancelled, "unselected research progress changed after save/reload");
        queueHistoricalResearch();
        restore(original);
        std::cout << "HISTORICAL RESEARCH PASS: "
            << (earlyHistory ? "1933.1.1 GER 3+50%, JAP 1+50%" : "1936.1.1 GER 4, JAP 3, dated integers supersede earlier fractions")
            << "; selection/cancellation and reload retain one progress source" << std::endl;
        const auto projects = kernel::StableComponentTypeId("dillen.country.projects");
        const auto set = [&](kernel::WorldTransaction& transaction, const std::string& field, Value value) {
            const auto slot = Session().Catalog().ResolveComponentFieldSlot(projects, 1, field);
            Require(slot.has_value(), "research fixture field is absent");
            transaction.commands.push_back(kernel::WorldCommand::SetComponentField(country, projects, *slot, std::move(value)));
        };
        kernel::WorldTransaction invalidHistory;
        set(invalidHistory, "technology_initialized", Value(false));
        set(invalidHistory, "history_technology", Value(Value::Object{
            {"a_valid_fixture", Value(4.25)}, {"z_negative_fixture", Value(-0.5)}}));
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(invalidHistory, Session().World().Tick())),
            "invalid history fixture could not be installed");
        const auto beforeInvalidHistory = save();
        historyArguments.subject = runtime::SemanticScopeSubject{
            kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, country.value, {}};
        Require(!Session().Runtime().ApplyContextProgram(
            kernel::StableContextProgramId("dillen.technology.initialization::history"),
            std::nullopt, historyArguments, Session().World().Tick(), historyPolicy)
            && save() == beforeInvalidHistory, "negative history input committed partial level or progress writes");
        restore(original);
        const auto check = [&](std::int64_t shipLevel, std::optional<std::int64_t> radarLevel,
                               std::int64_t currentLevel, bool expected, const std::string& researchKey = "smallwarship_radar") {
            restore(original);
            auto levels = std::get<Value::Object>(inspector.Field(country, "dillen.country.projects", "levels")->data);
            levels["lightcruiser_technology"] = Value(shipLevel);
            levels["destroyer_technology"] = Value(std::int64_t{0});
            levels[researchKey] = Value(currentLevel);
            if (radarLevel) levels["radar"] = Value(*radarLevel);
            else levels.erase("radar");
            auto knowledge = std::get<Value::Object>(inspector.Field(country, "dillen.country.projects", "knowledge")->data);
            for (const auto* category : {"cruiser_practical", "destroyer_practical", "electornicegineering_theory"})
                knowledge[category] = Value(9.0);
            kernel::WorldTransaction fixture;
            set(fixture, "levels", Value(std::move(levels)));
            set(fixture, "knowledge", Value(std::move(knowledge)));
            set(fixture, "research", Value(Value::List{}));
            Require(static_cast<bool>(Session().Runtime().ApplyImmediate(fixture, Session().World().Tick())),
                "research fixture could not be installed");
            const auto before = save();
            const auto result = ApplyCountryEffect("CHI", "queue_research = " + researchKey);
            Require(static_cast<bool>(result) == expected, "research repeated OR/AND/NOT admission mismatch: " + resultText_);
            if (!expected) Require(save() == before, "rejected research order changed authoritative state");
            else
            {
                const auto& queue = std::get<Value::List>(inspector.Field(country, "dillen.country.projects", "research")->data);
                Require(queue.size() == 1 && std::get<Value::Object>(queue.front().data).at("key") == Value(researchKey),
                    "accepted research order did not create exactly one real project");
                const auto saved = save();
                restore(saved);
                Require(save() == saved, "research queue changed after save/reload");
            }
        };
        check(1, 0, 0, false);
        check(0, 1, 0, false);
        check(1, 1, 0, true);
        check(1, 1, 3, false);
        check(1, 3, 3, true);
        check(1, std::nullopt, 0, false);
        check(1, 1, 2, true, "smallwarship_asw");
        check(1, 1, 3, false, "smallwarship_asw");
        check(1, 3, 3, true, "smallwarship_asw");
        check(0, 1, 2, false, "smallwarship_asw");
        check(1, std::nullopt, 2, false, "smallwarship_asw");
        restore(original);
        inspected_ = japan;
        resultText_ = earlyHistory
            ? "Research checks passed: historical 50% progressed with daily investment; cancellation and reload retained progress. Initial 1933 world restored."
            : "Research checks passed: 1936 dated levels supersede earlier fractions; selection, cancellation and reload verified. Initial world restored.";
        Rebuild();
        std::cout << "RESEARCH BINDING PASS model last-record provenance, real repeated OR/AND/NOT, rejection rollback and queue reload; levels/practice are explicit test fixtures\n";
    }

    void CheckConstruction()
    {
        Require(unifiedSession_ && worldDate_.has_value(), "construction check requires the historical session");
        apps::NativeWorldInspector inspector(Session());
        const auto country = inspector.Country("CHI");
        const auto control = kernel::StableRelationTypeId("dillen.country.controls_region");
        persistence::RuntimePersistenceService persistence;
        const auto save = [&]() {
            std::vector<std::uint8_t> bytes;
            const auto result = persistence.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            const auto result = persistence.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
        };
        const auto set = [&](kernel::WorldTransaction& transaction, kernel::EntityId entity,
                             const std::string& component, const std::string& field, kernel::MechanismValue value) {
            const auto type = kernel::StableComponentTypeId(component);
            const auto slot = Session().Catalog().ResolveComponentFieldSlot(type, 1, field);
            Require(slot.has_value(), "construction fixture field missing");
            transaction.commands.push_back(kernel::WorldCommand::SetComponentField(entity, type, *slot, std::move(value)));
        };
        const auto apply = [&](kernel::WorldTransaction& transaction) {
            const auto result = Session().Runtime().ApplyImmediate(transaction, Session().World().Tick());
            Require(static_cast<bool>(result), "construction fixture transaction failed");
        };
        const auto advanceDay = [&]() {
            std::string message;
            std::uint64_t completed = 0;
            Require(host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), 24, completed, message)
                && completed == 24, "construction clock failed: " + message);
            for (const auto& invocation : Session().Runtime().LastTickAlgorithms().invocations)
                Require(static_cast<bool>(invocation), "construction daily algorithm failed: " + invocation.message
                    + " at line " + std::to_string(invocation.sourceSpan.begin.line)
                    + " instructions=" + std::to_string(invocation.budget.instructionsConsumed));
        };
        const auto queue = [&](const std::string& field) {
            return std::get<kernel::MechanismValue::List>(inspector.Field(country, "dillen.country.projects", field)->data);
        };
        const auto level = [&](kernel::EntityId province) {
            return std::get<std::int64_t>(inspector.Member(
                inspector.Field(province, "dillen.map.buildings", "levels"), "land_fort")->data);
        };
        kernel::EntityId site;
        for (const auto province : inspector.Related(country, "dillen.country.owns_region"))
            if (inspector.Related(province, "dillen.country.controls_region", true) == std::vector<kernel::EntityId>{country}
                && *inspector.Field(province, "dillen.map.geography", "is_sea") == kernel::MechanismValue(std::int64_t{0})
                && level(province) <= 8)
            {
                site = province;
                break;
            }
        Require(static_cast<bool>(site), "no owned and controlled construction site");
        const auto sourceId = inspector.Text(inspector.Field(site, "dillen.map.geography", "source_id"));
        const auto initialLevel = level(site);
        const std::string order = "queue_building_at = { province = " + sourceId + " building = land_fort }";
        kernel::WorldTransaction funding;
        auto stocks = std::get<kernel::MechanismValue::Object>(inspector.Field(country, "dillen.country.stockpiles", "amounts")->data);
        for (const auto* resource : {"energy", "metal", "rare_materials", "crude_oil"})
            stocks[resource] = kernel::MechanismValue(10000.0);
        set(funding, country, "dillen.country.stockpiles", "amounts", kernel::MechanismValue(stocks));
        auto knowledge = std::get<kernel::MechanismValue::Object>(inspector.Field(country, "dillen.country.projects", "knowledge")->data);
        knowledge["construction_practical"] = kernel::MechanismValue(9.0);
        set(funding, country, "dillen.country.projects", "knowledge", kernel::MechanismValue(knowledge));
        apply(funding);
        Require(static_cast<bool>(ApplyCountryEffect("CHI", "production_share = 1 " + order + " " + order)), resultText_);
        const auto queued = save();
        Require(queue("production").size() == 1 && level(site) == initialLevel
            && *inspector.Member(&queue("production").front(), "remaining") == kernel::MechanismValue(std::int64_t{2}),
            "targeted batches were not merged without constructing a building");
        for (const auto& invalid : {order + " production_share = 2",
                std::string("queue_building_at = { province = 999999 building = land_fort }"),
                std::string("queue_building_at = { province = ") + sourceId + " building = undefined_building }"})
            Require(!ApplyCountryEffect("CHI", invalid) && save() == queued, "invalid construction was not atomic");
        kernel::WorldTransaction capFixture;
        auto levels = std::get<kernel::MechanismValue::Object>(inspector.Field(site, "dillen.map.buildings", "levels")->data);
        levels["land_fort"] = kernel::MechanismValue(std::int64_t{9});
        set(capFixture, site, "dillen.map.buildings", "levels", kernel::MechanismValue(levels));
        apply(capFixture);
        const auto capped = save();
        Require(!ApplyCountryEffect("CHI", order) && save() == capped, "pending levels were ignored in construction admission");
        restore(queued);
        advanceDay();
        Require(level(site) == initialLevel && queue("production").size() == 1, "partial investment changed the building level");
        const auto quoted = queue("production");
        const auto duration = std::get<std::int64_t>(inspector.Member(&quoted.front(), "duration")->data);
        Require(duration > 0, "effective construction duration was not quoted");
        const auto partial = save();
        advanceDay();
        const auto continuation = save();
        restore(partial);
        Require(save() == partial, "construction save/load/save changed bytes");
        advanceDay();
        Require(save() == continuation, "construction investment diverged after reload");
        restore(queued);
        auto nearCompletion = quoted;
        for (auto& item : nearCompletion.MutableItems())
            std::get<kernel::MechanismValue::Object>(item.data)["progress"] = kernel::MechanismValue(static_cast<double>(duration) - 0.5);
        kernel::WorldTransaction completionFixture;
        set(completionFixture, country, "dillen.country.projects", "production", kernel::MechanismValue(nearCompletion));
        apply(completionFixture);
        const auto ready = save();
        kernel::WorldTransaction occupation;
        occupation.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(control, country, site)));
        occupation.commands.push_back(kernel::WorldCommand::AddRelation(control, inspector.Country("JAP"), site));
        apply(occupation);
        advanceDay();
        const auto blockedQueue = queue("production");
        Require(blockedQueue.size() == 1 && queue("completed").empty() && level(site) == initialLevel,
            "occupied construction was completed or discarded");
        for (const auto& item : blockedQueue)
        {
            const auto& record = std::get<kernel::MechanismValue::Object>(item.data);
            Require(record.at("state") == kernel::MechanismValue(std::string("blocked_site"))
                && record.at("progress") == kernel::MechanismValue(static_cast<double>(duration) - 0.5),
                "blocked project consumed investment or lost its progress");
        }
        const auto blocked = save();
        const auto liberate = [&]() {
            kernel::WorldTransaction liberation;
            liberation.commands.push_back(kernel::WorldCommand::RemoveRelation(
                kernel::StableRelationId(control, inspector.Country("JAP"), site)));
            liberation.commands.push_back(kernel::WorldCommand::AddRelation(control, country, site));
            apply(liberation);
            advanceDay();
        };
        liberate();
        const auto resumed = save();
        restore(blocked);
        Require(save() == blocked, "blocked project failed to reload");
        liberate();
        Require(save() == resumed, "resumed construction diverged after reload");
        restore(ready);
        advanceDay();
        Require(queue("production").size() == 1 && queue("completed").size() == 1 && level(site) == initialLevel + 1,
            "a merged batch did not install exactly one layer per completion");
        auto secondBatch = queue("production");
        const auto secondDuration = std::get<std::int64_t>(inspector.Member(&secondBatch.front(), "duration")->data);
        std::get<kernel::MechanismValue::Object>(secondBatch.front().data)["progress"]
            = kernel::MechanismValue(static_cast<double>(secondDuration) - 0.5);
        kernel::WorldTransaction secondCompletionFixture;
        set(secondCompletionFixture, country, "dillen.country.projects", "production", kernel::MechanismValue(secondBatch));
        apply(secondCompletionFixture);
        advanceDay();
        Require(queue("production").empty() && queue("completed").size() == 2 && level(site) == initialLevel + 2,
            "completed projects did not update the same authoritative province building");
        for (const auto& item : queue("completed"))
        {
            const auto& record = std::get<kernel::MechanismValue::Object>(item.data);
            Require(record.at("state") == kernel::MechanismValue(std::string("installed"))
                && std::get<kernel::MechanismReference>(record.at("province").data).value == site.value,
                "completed ledger lost the target or installation state");
        }
        const auto installed = save();
        advanceDay();
        Require(level(site) == initialLevel + 2 && queue("completed").size() == 2, "completion applied a second time");
        const auto installedContinuation = save();
        restore(installed);
        Require(save() == installed, "installed state failed byte-identical reload");
        advanceDay();
        Require(save() == installedContinuation, "installed state continuation diverged");
        restore(installed);
        sessionMap_.Refresh(Session(), true);
        inspected_ = site;
        panel_.Close();
        resultText_ = "Round 8 construction: province " + sourceId + " land_fort "
            + std::to_string(initialLevel) + " -> " + std::to_string(level(site))
            + ". Explicit inventory, practical and near-completion fixtures; not a natural construction run. Supply explicitly deferred.";
        Rebuild();
        std::cout << "ROUND8 CONSTRUCTION PASS: target/cap admission, failed transaction rollback, blocked/resumed investment, "
            "two one-level installations, exactly-once completion and byte-identical reload/continuation. "
            "Explicit inventory, practical and near-completion fixtures. Retaining installed test world.\n"
            << inspector.Describe(site) << '\n' << inspector.Describe(country) << std::endl;
    }
    runtime::SemanticScopeResult ForceTree(kernel::EntityId force) const
    {
        const auto* entity = Session().World().Entities().Find(force);
        Require(entity && entity->type == kernel::StableEntityTypeId("dillen.force.node"), "unknown force node");
        kernel::AlgorithmSemanticScope graph;
        graph.root = kernel::AlgorithmSemanticScopeRootKind::Graph;
        graph.graphStart.emplace();
        kernel::AlgorithmSemanticExpressionNode start;
        start.constant = kernel::MechanismValue(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity, entity->type.value, force.value});
        graph.graphStart->nodes.push_back(start);
        graph.graphStart->root = 0;
        graph.graphFrom = "parent";
        graph.graphNodeLimit = 16384;
        graph.graphIncludeStart = true;
        kernel::AlgorithmSemanticScope neighbors;
        neighbors.root = kernel::AlgorithmSemanticScopeRootKind::Current;
        kernel::AlgorithmSemanticScopeStep step;
        step.relationType = kernel::StableRelationTypeId("dillen.force.parent");
        step.direction = kernel::AlgorithmRelationDirection::Incoming;
        neighbors.steps.push_back(step);
        graph.graphNeighbors.push_back(neighbors);
        kernel::AlgorithmSemanticQuerySubject subject;
        subject.referenceType = entity->type.value;
        kernel::AlgorithmSemanticScope resolved;
        kernel::AlgorithmSemanticBuildReport report;
        std::uint32_t slots = 0;
        Require(kernel::ResolveQuerySemanticScope(graph, subject, Session().Catalog(), resolved, slots, report), "hierarchy Scope did not resolve");
        runtime::AlgorithmExecutionBudget budget(Policy());
        runtime::SemanticQueryContext context{Session().Runtime().Query(), Session().Runtime().Snapshot(), Session().Catalog(), budget};
        return runtime::EvaluateSemanticScope(resolved, slots, context);
    }

    void CheckMovement()
    {
        apps::NativeWorldInspector inspector(Session());
        persistence::RuntimePersistenceService storage;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            const auto result = storage.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            const auto result = storage.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
        };
        const auto advance = [&](std::uint64_t hours) {
            std::uint64_t completed = 0;
            std::string message;
            Require(host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), hours, completed, message)
                && completed == hours, "movement clock failed: " + message);
        };
        const auto number = [&](kernel::EntityId entity, const std::string& component, const std::string& field) {
            const auto* value = inspector.Field(entity, component, field);
            Require(value && std::holds_alternative<double>(value->data), "movement metric missing: " + field);
            return std::get<double>(value->data);
        };
        const auto baseline = save();
        const auto actor = inspector.Country("CHI");
        struct Candidate { kernel::EntityId force, origin, destination; double distance; };
        std::vector<Candidate> candidates;
        for (const auto force : inspector.Related(actor, "dillen.country.force_node"))
        {
            if (inspector.Text(inspector.Field(force, "dillen.force.node", "kind")) != "division") continue;
            const auto origins = inspector.Related(force, "dillen.force.location");
            if (origins.size() != 1) continue;
            const auto origin = origins.front();
            auto neighbors = inspector.Related(origin, "dillen.map.borders");
            const auto incoming = inspector.Related(origin, "dillen.map.borders", true);
            neighbors.insert(neighbors.end(), incoming.begin(), incoming.end());
            for (const auto destination : neighbors)
            {
                if (inspector.Related(destination, "dillen.country.controls_region", true) != std::vector<kernel::EntityId>{actor}
                    || inspector.Text(inspector.Field(destination, "dillen.map.geography", "is_sea")) != "0"
                    || inspector.Text(inspector.Field(destination, "dillen.map.geography", "has_position")) != "yes") continue;
                const auto delta = std::abs(number(origin, "dillen.map.geography", "center_x")
                    - number(destination, "dillen.map.geography", "center_x"));
                const auto horizontal = std::min(delta, number(origin, "dillen.map.geography", "wrap_width") - delta);
                const auto vertical = number(origin, "dillen.map.geography", "center_y")
                    - number(destination, "dillen.map.geography", "center_y");
                const auto distance = std::hypot(horizontal, vertical);
                if (distance > 1.0) candidates.push_back({force, origin, destination, distance});
            }
        }
        std::stable_sort(candidates.begin(), candidates.end(), [](const auto& left, const auto& right) {
            return left.distance < right.distance;
        });
        std::optional<Candidate> sample;
        for (const auto& candidate : candidates)
        {
            if (ApplyMilitaryCommand("dillen.force.movement::move", candidate.force, {actor, candidate.destination}))
            {
                sample = candidate;
                break;
            }
            Require(save() == baseline, "rejected movement leaked staged route fields");
        }
        Require(sample.has_value(), "no real assembled CHI division accepted a domestic movement order");
        const auto force = sample->force;
        const auto destination = sample->destination;
        const auto origin = sample->origin;
        const auto speed = number(force, "dillen.force.movement", "speed");
        Require(speed > 0.0 && inspector.Related(force, "dillen.force.location") == std::vector<kernel::EntityId>{origin},
            "order teleported the force or invented a zero speed");
        const auto ordered = save();
        const auto wrong = ApplyMilitaryCommand("dillen.force.movement::move", force, {inspector.Country("JAP"), destination});
        Require(!wrong && save() == ordered, "foreign actor changed movement state");
        const auto parents = inspector.Related(force, "dillen.force.parent");
        Require(parents.size() == 1, "movement sample has no unique hierarchy parent");
        Require(!ApplyMilitaryCommand("dillen.force.commands::reparent", force, {actor, parents.front()})
            && save() == ordered, "reparenting changed an active movement subtree");
        advance(1);
        Require(inspector.Text(inspector.Field(force, "dillen.force.movement", "status")) == "moving"
            && number(force, "dillen.force.movement", "progress") > 0.0
            && inspector.Related(force, "dillen.force.location") == std::vector<kernel::EntityId>{origin},
            "first movement hour did not retain in-edge progress");
        const auto midway = save();
        Require(!ApplyMilitaryCommand("dillen.force.movement::halt", force, {inspector.Country("JAP")})
            && save() == midway, "foreign actor halted an active movement order");
        Require(static_cast<bool>(ApplyMilitaryCommand("dillen.force.movement::halt", force, {actor})),
            "own movement halt was rejected");
        Require(inspector.Text(inspector.Field(force, "dillen.force.movement", "status")) == "idle"
            && number(force, "dillen.force.movement", "progress") == 0.0
            && inspector.Text(inspector.Field(force, "dillen.force.movement", "route")) == "list[0]",
            "halt left a live route or in-edge progress");
        const auto halted = save();
        restore(halted);
        Require(save() == halted, "halted order did not reload consistently");
        advance(1);
        Require(inspector.Related(force, "dillen.force.location") == std::vector<kernel::EntityId>{origin},
            "halted force moved on the next tick");
        restore(midway);
        Require(static_cast<bool>(ApplyMilitaryCommand("dillen.force.movement::move", force, {actor, origin}))
            && inspector.Text(inspector.Field(force, "dillen.force.movement", "status")) == "arrived"
            && number(force, "dillen.force.movement", "progress") == 0.0
            && inspector.Related(force, "dillen.force.location") == std::vector<kernel::EntityId>{origin},
            "redirecting an in-flight order to its present province retained the old destination");
        restore(midway);
        std::uint64_t hours = 0;
        while (inspector.Text(inspector.Field(force, "dillen.force.movement", "status")) == "moving" && hours < 2048)
        {
            advance(1);
            ++hours;
        }
        Require(inspector.Text(inspector.Field(force, "dillen.force.movement", "status")) == "arrived"
            && inspector.Related(force, "dillen.force.location") == std::vector<kernel::EntityId>{destination},
            "movement did not reach the ordered destination");
        const auto tree = ForceTree(force);
        Require(tree.status == runtime::SemanticScopeStatus::Ok, "arrived subtree query failed");
        for (const auto& member : tree.values)
            Require(inspector.Related(kernel::EntityId{member.id}, "dillen.force.location") == std::vector<kernel::EntityId>{destination},
                "movement left a subtree member at the old location");
        const auto arrived = save();
        restore(midway);
        Require(save() == midway, "in-flight order did not reload byte-identically");
        advance(hours);
        Require(save() == arrived, "reloaded in-flight order did not continue deterministically");
        restore(ordered);
        kernel::WorldTransaction changedControl;
        const auto control = kernel::StableRelationTypeId("dillen.country.controls_region");
        changedControl.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(control, actor, destination)));
        changedControl.commands.push_back(kernel::WorldCommand::AddRelation(control, inspector.Country("JAP"), destination));
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(changedControl, Session().World().Tick())),
            "movement permission test setup failed");
        advance(1);
        Require(inspector.Text(inspector.Field(force, "dillen.force.movement", "status")) == "blocked"
            && inspector.Related(force, "dillen.force.location") == std::vector<kernel::EntityId>{origin},
            "movement ignored changed territorial permission");
        Require(static_cast<bool>(ApplyMilitaryCommand("dillen.force.movement::halt", force, {actor}))
            && inspector.Text(inspector.Field(force, "dillen.force.movement", "status")) == "idle",
            "blocked movement could not be explicitly cancelled");
        restore(baseline);
        auto direct = inspector.Related(origin, "dillen.map.borders");
        const auto directIncoming = inspector.Related(origin, "dillen.map.borders", true);
        direct.insert(direct.end(), directIncoming.begin(), directIncoming.end());
        auto further = inspector.Related(destination, "dillen.map.borders");
        const auto furtherIncoming = inspector.Related(destination, "dillen.map.borders", true);
        further.insert(further.end(), furtherIncoming.begin(), furtherIncoming.end());
        kernel::EntityId multipleDestination;
        for (const auto candidate : further)
        {
            if (candidate == origin || std::find(direct.begin(), direct.end(), candidate) != direct.end()
                || inspector.Related(candidate, "dillen.country.controls_region", true) != std::vector<kernel::EntityId>{actor}) continue;
            if (ApplyMilitaryCommand("dillen.force.movement::move", force, {actor, candidate}))
            {
                multipleDestination = candidate;
                break;
            }
            Require(save() == baseline, "rejected multistep movement leaked state");
        }
        Require(static_cast<bool>(multipleDestination), "real neighboring topology has no eligible multi-edge route");
        const auto* route = inspector.Field(force, "dillen.force.movement", "route");
        const auto* legs = route ? std::get_if<kernel::MechanismValue::List>(&route->data) : nullptr;
        Require(legs && legs->size() >= 2, "multi-edge movement did not preserve its route");
        const auto legsCount = legs->size();
        double accumulatedDistance = 0.0;
        for (const auto& leg : *legs)
        {
            const auto* length = inspector.Member(&leg, "length");
            Require(length && std::holds_alternative<double>(length->data), "route edge lacks its frozen distance");
            accumulatedDistance += std::get<double>(length->data);
        }
        const auto movementType = kernel::StableComponentTypeId("dillen.force.movement");
        const auto speedSlot = Session().Catalog().ResolveComponentFieldSlot(movementType, 1, "speed");
        Require(speedSlot.has_value(), "movement speed field is not declared");
        const auto multiEdgeOrder = save();
        for (const double invalidSpeed : {0.0, -0.01})
        {
            restore(ordered);
            const auto orderedRoute = *inspector.Field(force, "dillen.force.movement", "route");
            kernel::WorldTransaction invalidSpeedFixture;
            invalidSpeedFixture.commands.push_back(kernel::WorldCommand::SetComponentField(force, movementType,
                *speedSlot, kernel::MechanismValue(invalidSpeed)));
            Require(static_cast<bool>(Session().Runtime().ApplyImmediate(invalidSpeedFixture, Session().World().Tick())),
                "explicit invalid-speed fixture was rejected");
            advance(1);
            Require(inspector.Text(inspector.Field(force, "dillen.force.movement", "status")) == "blocked"
                && number(force, "dillen.force.movement", "progress") == 0.0
                && *inspector.Field(force, "dillen.force.movement", "route") == orderedRoute
                && inspector.Related(force, "dillen.force.location") == std::vector<kernel::EntityId>{origin},
                "non-positive speed left a moving order stuck or changed its route/location");
            const auto blocked = save();
            restore(blocked);
            Require(save() == blocked, "invalid-speed blocked order did not reload consistently");
        }
        restore(multiEdgeOrder);
        kernel::WorldTransaction carryoverFixture;
        carryoverFixture.commands.push_back(kernel::WorldCommand::SetComponentField(force, movementType,
            *speedSlot, kernel::MechanismValue(accumulatedDistance + 1.0)));
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(carryoverFixture, Session().World().Tick())),
            "explicit carryover test speed was rejected");
        advance(1);
        Require(inspector.Text(inspector.Field(force, "dillen.force.movement", "status")) == "arrived"
            && inspector.Text(inspector.Field(force, "dillen.force.movement", "steps")) == std::to_string(legsCount)
            && inspector.Related(force, "dillen.force.location") == std::vector<kernel::EntityId>{multipleDestination},
            "same-tick movement discarded its remainder or skipped a route edge");
        restore(baseline);
        kernel::EntityId incompleteMember;
        for (const auto& member : tree.values)
            if (inspector.Text(inspector.Field(kernel::EntityId{member.id}, "dillen.force.node", "kind")) == "regiment")
            {
                incompleteMember = kernel::EntityId{member.id};
                break;
            }
        Require(static_cast<bool>(incompleteMember), "movement sample lacks a regiment for missing-source validation");
        auto incompleteValues = std::get<kernel::MechanismValue::Object>(
            inspector.Field(incompleteMember, "dillen.force.node", "values")->data);
        incompleteValues.erase("type");
        const auto nodeType = kernel::StableComponentTypeId("dillen.force.node");
        const auto militaryType = kernel::StableComponentTypeId("dillen.force.military");
        const auto valuesSlot = Session().Catalog().ResolveComponentFieldSlot(nodeType, 1, "values");
        const auto initializedSlot = Session().Catalog().ResolveComponentFieldSlot(militaryType, 1, "initialized");
        Require(valuesSlot && initializedSlot, "military source validation fields are absent");
        kernel::WorldTransaction missingSourceFixture;
        missingSourceFixture.commands.push_back(kernel::WorldCommand::SetComponentField(
            incompleteMember, nodeType, *valuesSlot, kernel::MechanismValue(incompleteValues)));
        missingSourceFixture.commands.push_back(kernel::WorldCommand::SetComponentField(
            incompleteMember, militaryType, *initializedSlot, kernel::MechanismValue(false)));
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(missingSourceFixture, Session().World().Tick())),
            "explicit missing-unit-source fixture failed");
        const auto incomplete = save();
        Require(!ApplyMilitaryCommand("dillen.force.movement::move", force, {actor, destination}) && save() == incomplete,
            "movement silently skipped a regiment whose unit type is missing");
        restore(baseline);
        inspected_ = force;
        std::cout << "ROUND6 MOVEMENT PASS: force=" << force.value << " destination="
            << inspector.Text(inspector.Field(destination, "dillen.map.geography", "source_id"))
            << " speed=" << speed << " hours=" << hours + 1
            << "; real raster metric, atomic subtree arrival, changed-control stop, rollback and deterministic in-flight reload;"
            << " explicit high-speed carryover fixture crossed " << legsCount << " edges in one tick;"
            << " halt, redirect, non-positive speed, missing unit source and ownership checks passed."
            << std::endl;
        resultText_ = "Movement verified. ~ move " + std::to_string(force.value) + " "
            + inspector.Text(inspector.Field(destination, "dillen.map.geography", "source_id")) + " CHI; tick 1";
        sessionMap_.Refresh(Session(), true);
        Rebuild();
    }

    std::vector<kernel::EntityId> PrepareLandEncounter()
    {
        Require(unifiedSession_ && !Loading(), "combat fixture requires a ready historical world");
        apps::NativeWorldInspector inspector(Session());
        Require(inspector.Entities("dillen.battle").empty(), "combat_demo requires a new world without battle records");
        const auto actor = inspector.Country("CHI");
        const auto opponent = inspector.Country("CHC");
        const auto world = inspector.Entities("dillen.world.state");
        Require(actor && opponent && world.size() == 1, "combat fixture countries/world missing");
        const auto formation = [&](kernel::EntityId country) {
            for (const auto unit : inspector.Related(country, "dillen.country.force_node"))
            {
                if (inspector.Text(inspector.Field(unit, "dillen.force.node", "kind")) != "division") continue;
                const auto children = inspector.Related(unit, "dillen.force.parent", true);
                if (children.empty()) continue;
                bool supported = true;
                for (const auto leaf : children)
                    supported = supported && inspector.Text(inspector.Field(leaf, "dillen.force.node", "kind")) == "regiment"
                        && inspector.Text(inspector.Field(leaf, "dillen.force.military", "initialized")) == "yes";
                if (supported) return unit;
            }
            return kernel::EntityId{};
        };
        const auto attacker = formation(actor), defender = formation(opponent);
        Require(attacker && defender, "native CHI/CHC division definitions unavailable");
        kernel::EntityId province;
        std::vector<kernel::EntityId> exits;
        for (const auto candidate : inspector.Related(opponent, "dillen.country.controls_region"))
        {
            if (inspector.Text(inspector.Field(candidate, "dillen.map.geography", "is_sea")) != "0") continue;
            auto adjacent = inspector.Related(candidate, "dillen.map.borders");
            const auto incoming = inspector.Related(candidate, "dillen.map.borders", true);
            adjacent.insert(adjacent.end(), incoming.begin(), incoming.end());
            std::sort(adjacent.begin(), adjacent.end());
            adjacent.erase(std::unique(adjacent.begin(), adjacent.end()), adjacent.end());
            exits.clear();
            for (const auto neighbour : adjacent)
            {
                if (inspector.Text(inspector.Field(neighbour, "dillen.map.geography", "is_sea")) != "0") continue;
                exits.push_back(neighbour);
            }
            if (exits.size() >= 2) { province = candidate; break; }
        }
        Require(static_cast<bool>(province), "native CHC province with two adjacent land provinces unavailable");
        kernel::WorldTransaction fixture;
        const auto location = kernel::StableRelationTypeId("dillen.force.location");
        const auto control = kernel::StableRelationTypeId("dillen.country.controls_region");
        for (std::size_t index = 0; index < 2; ++index)
        {
            for (const auto previous : inspector.Related(exits[index], "dillen.country.controls_region", true))
                fixture.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(control, previous, exits[index])));
            fixture.commands.push_back(kernel::WorldCommand::AddRelation(control, index == 0 ? actor : opponent, exits[index]));
        }
        for (const auto root : {attacker, defender})
        {
            const auto tree = ForceTree(root);
            Require(tree.status == runtime::SemanticScopeStatus::Ok, "fixture subtree unavailable");
            for (const auto& member : tree.values)
            {
                const kernel::EntityId unit{member.id};
                for (const auto previous : inspector.Related(unit, "dillen.force.location"))
                    fixture.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(location, unit, previous)));
                fixture.commands.push_back(kernel::WorldCommand::AddRelation(location, unit, province));
            }
        }
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(fixture, Session().World().Tick())), "explicit battle relocation fixture rejected");
        sessionMap_.Refresh(Session(), true);
        return {attacker, defender, actor, world.front(), province, exits[0], exits[1]};
    }

    void CheckRoundNineTransportArrival()
    {
        Require(unifiedSession_ && worldDate_.has_value(), "transport arrival check requires a historical session");
        using Value = kernel::MechanismValue;
        apps::NativeWorldInspector inspector(Session());
        persistence::RuntimePersistenceService persistence;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            const auto result = persistence.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), "transport save failed: " + result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            const auto result = persistence.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), "transport restore failed: " + result.message);
        };
        const auto initial = save();
        std::cout << "ROUND9 TRANSPORT FIXTURE: actual world entities/topology, explicit isolated capacity/weight/speed/range and port control; NOT real-world fuel/supply or airlift acceptance"
            << std::endl;
        try
        {
            const auto value = [&](kernel::EntityId entity, const std::string& component, const std::string& field) -> Value {
                const auto* found = inspector.Field(entity, component, field);
                Require(found != nullptr, "transport fixture missing field: " + component + "." + field);
                return *found;
            };
            const auto set = [&](kernel::WorldTransaction& transaction, kernel::EntityId entity,
                                 const std::string& component, const std::string& field, Value assigned) {
                const auto type = kernel::StableComponentTypeId(component);
                const auto slot = Session().Catalog().ResolveComponentFieldSlot(type, 1, field);
                Require(slot.has_value(), "transport fixture unknown field: " + component + "." + field);
                transaction.commands.push_back(kernel::WorldCommand::SetComponentField(entity, type, *slot, std::move(assigned)));
            };
            const auto apply = [&](kernel::WorldTransaction& transaction) {
                const auto result = Session().Runtime().ApplyImmediate(transaction, Session().World().Tick());
                Require(static_cast<bool>(result), "transport isolated fixture transaction rejected");
            };
            const auto advance = [&] {
                std::uint64_t completed = 0;
                std::string message;
                Require(host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), 1, completed, message)
                    && completed == 1, "transport movement tick failed: " + message);
                for (const auto& invocation : Session().Runtime().LastTickAlgorithms().invocations)
                    Require(static_cast<bool>(invocation), "transport tick algorithm failed: " + invocation.message
                        + " at line " + std::to_string(invocation.sourceSpan.begin.line));
            };
            const auto reference = [&](kernel::EntityId entity) {
                const auto* record = Session().World().Entities().Find(entity);
                Require(record != nullptr, "transport reference entity missing");
                return Value(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity, record->type.value, entity.value});
            };
            const auto actor = inspector.Country("JAP");
            Require(static_cast<bool>(actor), "transport prerequisite missing: real JAP country");
            const auto formation = [&](const std::string& kind, const std::string& leafKind, const std::string& branch) {
                for (const auto root : inspector.Related(actor, "dillen.country.force_node"))
                {
                    if (inspector.Text(inspector.Field(root, "dillen.force.node", "kind")) != kind
                        || !inspector.Related(root, "dillen.force.carried_by").empty()
                        || !inspector.Related(root, "dillen.force.carried_by", true).empty()) continue;
                    const auto children = inspector.Related(root, "dillen.force.parent", true);
                    if (children.empty()) continue;
                    bool valid = true;
                    for (const auto child : children)
                    {
                        const auto* values = inspector.Field(child, "dillen.force.node", "values");
                        const auto* fields = values ? std::get_if<Value::Object>(&values->data) : nullptr;
                        if (!fields || !fields->count("type")) { valid = false; break; }
                        const auto* definitionReference = std::get_if<kernel::MechanismReference>(&fields->at("type").data);
                        const auto* definition = definitionReference && definitionReference->kind == kernel::MechanismReferenceKind::StaticDefinition
                            ? Session().StaticDefinitions().Find(kernel::StaticDefinitionId{definitionReference->value}) : nullptr;
                        const auto* strength = inspector.Field(child, "dillen.force.military", "strength");
                        valid = valid && definition && definition->fields.count("type")
                            && definition->fields.at("type") == Value(branch)
                            && inspector.Text(inspector.Field(child, "dillen.force.node", "kind")) == leafKind
                            && inspector.Text(inspector.Field(child, "dillen.force.military", "initialized")) == "yes"
                            && strength && std::holds_alternative<double>(strength->data) && std::get<double>(strength->data) > 0.0
                            && inspector.Related(child, "dillen.force.parent", true).empty()
                            && inspector.Related(child, "dillen.country.force_node", true) == std::vector<kernel::EntityId>{actor};
                    }
                    if (valid) return root;
                }
                return kernel::EntityId{};
            };
            const auto carrier = formation("navy", "ship", "naval");
            const auto cargo = formation("division", "regiment", "land");
            Require(carrier && cargo, "transport prerequisite missing: fully typed real JAP navy/division; no synthetic unit substitute");
            kernel::EntityId origin, destination, sea;
            for (const auto region : inspector.Entities("dillen.map.region"))
            {
                if (inspector.Text(inspector.Field(region, "dillen.map.geography", "is_sea")) != "1"
                    || inspector.Text(inspector.Field(region, "dillen.map.geography", "has_position")) != "yes") continue;
                std::vector<kernel::EntityId> ports;
                for (const auto port : inspector.Related(region, "dillen.map.port_sea", true))
                {
                    const auto* levels = inspector.Field(port, "dillen.map.buildings", "levels");
                    const auto* buildings = levels ? std::get_if<Value::Object>(&levels->data) : nullptr;
                    if (!buildings || !buildings->count("naval_base")
                        || !std::holds_alternative<std::int64_t>(buildings->at("naval_base").data)
                        || std::get<std::int64_t>(buildings->at("naval_base").data) <= 0
                        || inspector.Text(inspector.Field(port, "dillen.map.geography", "is_sea")) != "0"
                        || inspector.Text(inspector.Field(port, "dillen.map.geography", "has_position")) != "yes") continue;
                    ports.push_back(port);
                }
                std::sort(ports.begin(), ports.end());
                ports.erase(std::unique(ports.begin(), ports.end()), ports.end());
                if (ports.size() >= 2) { origin = ports[0]; destination = ports[1]; sea = region; break; }
            }
            Require(origin && destination && sea, "transport prerequisite missing: two real naval ports sharing a real port_sea region");
            const auto carrierTree = ForceTree(carrier), cargoTree = ForceTree(cargo);
            Require(carrierTree.status == runtime::SemanticScopeStatus::Ok && cargoTree.status == runtime::SemanticScopeStatus::Ok,
                "transport fixture subtree query failed");
            const auto ships = inspector.Related(carrier, "dillen.force.parent", true);
            const auto regiments = inspector.Related(cargo, "dillen.force.parent", true);
            const auto location = kernel::StableRelationTypeId("dillen.force.location");
            const auto base = kernel::StableRelationTypeId("dillen.force.base");
            const auto control = kernel::StableRelationTypeId("dillen.country.controls_region");
            kernel::WorldTransaction setup;
            for (const auto port : {origin, destination})
            {
                for (const auto previous : inspector.Related(port, "dillen.country.controls_region", true))
                    setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(control, previous, port)));
                setup.commands.push_back(kernel::WorldCommand::AddRelation(control, actor, port));
            }
            for (const auto* tree : {&carrierTree, &cargoTree})
                for (const auto& entry : tree->values)
                {
                    const kernel::EntityId member{entry.id};
                    Require(inspector.Related(member, "dillen.battle.member", true).empty(), "transport fixture member already in battle");
                    for (const auto previous : inspector.Related(member, "dillen.force.location"))
                        setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(location, member, previous)));
                    setup.commands.push_back(kernel::WorldCommand::AddRelation(location, member, origin));
                    set(setup, member, "dillen.force.movement", "status", Value(std::string("idle")));
                    set(setup, member, "dillen.force.movement", "route", Value(Value::List{}));
                    set(setup, member, "dillen.force.movement", "remaining", Value(Value::List{}));
                    set(setup, member, "dillen.force.movement", "withdrawing", Value(false));
                    set(setup, member, "dillen.force.transport", "arrival_pending", Value(false));
                }
            for (const auto& entry : carrierTree.values)
            {
                const kernel::EntityId member{entry.id};
                for (const auto previous : inspector.Related(member, "dillen.force.base"))
                    setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(base, member, previous)));
                setup.commands.push_back(kernel::WorldCommand::AddRelation(base, member, origin));
                set(setup, member, "dillen.force.transport", "capacity_ready", Value(true));
                set(setup, member, "dillen.force.transport", "effective_capacity", Value(member == carrier ? 100.0 * ships.size() : 100.0));
            }
            for (const auto& entry : cargoTree.values)
            {
                const kernel::EntityId member{entry.id};
                set(setup, member, "dillen.force.transport", "weight_ready", Value(true));
                set(setup, member, "dillen.force.transport", "effective_weight", Value(member == cargo ? static_cast<double>(regiments.size()) : 1.0));
            }
            const auto configureSpeed = [&](kernel::WorldTransaction& transaction, double hourlySpeed) {
                for (const auto ship : ships)
                {
                    auto actual = std::get<Value::Object>(value(ship, "dillen.force.transport", "actual").data);
                    actual["maximum_speed"] = Value(hourlySpeed * 2.0);
                    actual["range"] = Value(100000.0);
                    set(transaction, ship, "dillen.force.transport", "actual", Value(std::move(actual)));
                }
            };
            configureSpeed(setup, 1.0);
            apply(setup);
            const auto baseline = save();
            const auto inventory = [&] {
                return std::vector<Value>{value(origin, "dillen.supply.province", "amounts"),
                    value(destination, "dillen.supply.province", "amounts"), value(cargo, "dillen.supply.unit", "carried")};
            };
            const auto initialInventory = inventory();
            const auto assertCarriedAt = [&](kernel::EntityId province) {
                Require(inspector.Related(cargo, "dillen.force.carried_by") == std::vector<kernel::EntityId>{carrier},
                    "transport lost or duplicated the cargo carrier reference");
                for (const auto* tree : {&carrierTree, &cargoTree})
                    for (const auto& entry : tree->values)
                        Require(inspector.Related(kernel::EntityId{entry.id}, "dillen.force.location") == std::vector<kernel::EntityId>{province},
                            "transport left a subtree at another province");
                Require(value(cargo, "dillen.force.transport", "arrival_pending") == Value(false), "transport emitted a receipt before unloading");
            };
            const auto embark = [&] {
                Require(static_cast<bool>(ApplyMilitaryCommand("dillen.force.transport::embark", cargo, {actor, carrier})),
                    "transport embark failed: " + resultText_);
            };
            const auto order = [&] {
                Require(static_cast<bool>(ApplyMilitaryCommand("dillen.force.missions::naval_transport", carrier, {actor, destination})),
                    "transport order failed: " + resultText_);
            };
            embark();
            assertCarriedAt(origin);
            const auto loaded = save();
            order();
            assertCarriedAt(origin);
            const auto route = std::get<Value::List>(value(carrier, "dillen.force.movement", "route").data);
            Require(route.size() >= 2, "transport fixture needs a real multi-edge route; no synthetic route substituted");
            const auto routeProvince = [&](std::size_t index) {
                const auto& record = std::get<Value::Object>(route.at(index).data);
                return kernel::EntityId{std::get<kernel::MechanismReference>(record.at("province").data).value};
            };
            const auto firstLength = std::get<double>(std::get<Value::Object>(route[0].data).at("length").data);
            const auto secondLength = std::get<double>(std::get<Value::Object>(route[1].data).at("length").data);
            Require(firstLength > 0.0 && secondLength > 0.1 && routeProvince(route.size() - 1) == destination
                && inspector.Text(inspector.Field(routeProvince(0), "dillen.map.geography", "is_sea")) == "1",
                "transport fixture lacks a positive sea departure edge or correct terminal port");
            double fastSpeed = 1.0;
            for (const auto& step : route) fastSpeed += std::get<double>(std::get<Value::Object>(step.data).at("length").data);
            kernel::WorldTransaction firstEdge;
            configureSpeed(firstEdge, std::ceil((firstLength + std::min(0.1, secondLength / 4.0)) * 100.0) / 100.0);
            apply(firstEdge);
            advance();
            assertCarriedAt(routeProvince(0));
            Require(value(carrier, "dillen.force.movement", "status") == Value(std::string("moving")), "transport failed to retain its in-flight route");
            const auto midway = save();
            kernel::EntityId expectedArrivalOrigin;
            const auto finish = [&] {
                const auto remaining = std::get<Value::List>(value(carrier, "dillen.force.movement", "route").data);
                const auto positions = inspector.Related(carrier, "dillen.force.location");
                Require(positions.size() == 1 && !remaining.empty(), "transport finish has no unique location or remaining route");
                expectedArrivalOrigin = positions.front();
                if (remaining.size() > 1)
                    expectedArrivalOrigin = kernel::EntityId{std::get<kernel::MechanismReference>(
                        std::get<Value::Object>(remaining[remaining.size() - 2].data).at("province").data).value};
                kernel::WorldTransaction speed;
                configureSpeed(speed, fastSpeed);
                apply(speed);
                advance();
            };
            const auto assertArrived = [&](bool returned = false) {
                Require(inspector.Related(cargo, "dillen.force.carried_by").empty()
                    && inspector.Related(carrier, "dillen.force.carried_by", true).empty(), "arrival retained carried references");
                Require(value(carrier, "dillen.force.movement", "status") == Value(returned ? "arrived" : "moving")
                    && value(carrier, "dillen.force.transport", "mission") == Value(returned ? "none" : "naval_move")
                    && inspector.Related(carrier, "dillen.force.location") == std::vector<kernel::EntityId>{returned ? origin : destination}
                    && inspector.Related(carrier, "dillen.force.base") == std::vector<kernel::EntityId>{origin}
                    && value(carrier, "dillen.force.transport", "used") == Value(std::int64_t{0})
                    && value(carrier, "dillen.force.transport", "ledger_ready") == Value(true), "arrival did not unload and retain the real return journey");
                for (const auto& entry : cargoTree.values)
                {
                    const kernel::EntityId member{entry.id};
                    Require(inspector.Related(member, "dillen.force.location") == std::vector<kernel::EntityId>{destination}
                        && value(member, "dillen.force.movement", "status") == Value(std::string("idle")), "unloaded cargo subtree not at destination/idle");
                }
                Require(value(cargo, "dillen.force.transport", "arrival_pending") == Value(true)
                    && value(cargo, "dillen.force.transport", "arrival_port") == reference(destination)
                    && value(cargo, "dillen.force.transport", "arrival_carrier") == reference(carrier)
                    && value(cargo, "dillen.force.transport", "arrival_origin_known") == Value(true)
                    && value(cargo, "dillen.force.transport", "arrival_origin") == reference(expectedArrivalOrigin),
                    "arrival receipt does not preserve actual origin/port/carrier");
                Require(inventory() == initialInventory, "movement/unloading created or transferred supply goods");
            };
            finish();
            assertArrived();
            const auto arrived = save();
            Require(!ApplyMilitaryCommand("dillen.force.transport::disembark", cargo, {actor, carrier}) && save() == arrived,
                "repeated automatic-arrival unload wrote another receipt");
            Require(!ApplyMilitaryCommand("dillen.force.transport::embark", cargo, {actor, carrier}) && save() == arrived,
                "re-embark overwrote an unconsumed arrival receipt");
            restore(arrived);
            Require(save() == arrived, "pending transport receipt did not reload byte-identically");
            advance();
            assertArrived(true);
            const auto returned = save();
            restore(arrived);
            advance();
            Require(save() == returned, "automatic return continuation diverged after reload");
            restore(arrived);
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.force.movement::halt", carrier, {actor})),
                "explicit return fixture halt failed: " + resultText_);
            const auto haltedReturn = save();
            Require(!ApplyMilitaryCommand("dillen.force.missions::naval_return", carrier, {actor, destination})
                && save() == haltedReturn, "naval return accepted a port other than the authoritative base");
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.force.missions::naval_return", carrier, {actor, origin})),
                "explicit return to base failed: " + resultText_);
            assertArrived();
            advance();
            assertArrived(true);
            restore(midway);
            Require(save() == midway, "in-flight transport did not reload byte-identically");
            finish();
            Require(save() == arrived, "identical transport continuation diverged after reload");
            restore(midway);
            kernel::WorldTransaction wrongDestination;
            set(wrongDestination, carrier, "dillen.force.transport", "destination", reference(origin));
            apply(wrongDestination);
            finish();
            assertCarriedAt(destination);
            Require(value(carrier, "dillen.force.movement", "status") == Value(std::string("blocked"))
                && inspector.Related(carrier, "dillen.force.base") == std::vector<kernel::EntityId>{origin},
                "wrong terminal port completed/unloaded/rebased the carrier");
            restore(midway);
            kernel::WorldTransaction emptyRoute;
            set(emptyRoute, carrier, "dillen.force.movement", "route", Value(Value::List{}));
            set(emptyRoute, carrier, "dillen.force.movement", "remaining", Value(Value::List{}));
            apply(emptyRoute);
            const auto emptyRouteWorld = save();
            const auto returnOwnership = [&] {
                return std::vector<std::vector<kernel::EntityId>>{
                    inspector.Related(carrier, "dillen.force.base"),
                    inspector.Related(origin, "dillen.country.owns_region", true),
                    inspector.Related(origin, "dillen.country.controls_region", true),
                    inspector.Related(origin, "dillen.rebel.controls_region", true),
                    inspector.Related(carrier, "dillen.country.force_node", true),
                    inspector.Related(cargo, "dillen.country.force_node", true)};
            };
            const auto originalReturnOwnership = returnOwnership();
            const auto originalCapacity = value(carrier, "dillen.force.transport", "capacity");
            const auto originalUsed = value(carrier, "dillen.force.transport", "used");
            advance();
            assertCarriedAt(routeProvince(0));
            Require(value(carrier, "dillen.force.movement", "status") == Value(std::string("moving"))
                && value(carrier, "dillen.force.transport", "mission") == Value(std::string("naval_move"))
                && value(carrier, "dillen.force.transport", "destination") == reference(origin)
                && value(carrier, "dillen.force.sea_air_mission", "enabled") == Value(true)
                && value(carrier, "dillen.force.sea_air_mission", "phase") == Value(std::string("returning"))
                && value(carrier, "dillen.force.sea_air_mission", "reason") == Value(std::string("return_route_started"))
                && value(carrier, "dillen.force.sea_air_mission", "issuer") == reference(actor)
                && value(carrier, "dillen.force.sea_air_mission", "outbound") == reference(destination),
                "empty outbound route did not start the guarded return to the authoritative base");
            const auto returnRoute = std::get<Value::List>(value(carrier, "dillen.force.movement", "route").data);
            Require(!returnRoute.empty(), "empty outbound route fabricated a return without a path");
            Require(std::get<Value::Object>(returnRoute.back().data).at("province") == reference(origin)
                && std::all_of(returnRoute.begin(), returnRoute.end(), [](const auto& step) {
                    return std::get<double>(std::get<Value::Object>(step.data).at("length").data) > 0.0;
                }), "replacement return path does not lead to the real base along positive-length edges");
            Require(returnOwnership() == originalReturnOwnership
                && inspector.Related(carrier, "dillen.force.base") == std::vector<kernel::EntityId>{origin}
                && value(carrier, "dillen.force.transport", "capacity") == originalCapacity
                && value(carrier, "dillen.force.transport", "used") == originalUsed
                && inventory() == initialInventory,
                "failed outbound route changed base ownership, cargo accounting or supply stock");
            const auto rerouted = save();
            restore(rerouted);
            Require(save() == rerouted, "prepared failure-return route did not reload byte-identically");
            restore(emptyRouteWorld);
            advance();
            assertCarriedAt(routeProvince(0));
            Require(save() == rerouted, "empty-route return preparation diverged after reload");
            restore(midway);
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.force.movement::halt", carrier, {actor})), "transport halt failed: " + resultText_);
            assertCarriedAt(routeProvince(0));
            Require(value(carrier, "dillen.force.movement", "status") == Value(std::string("idle"))
                && value(carrier, "dillen.force.movement", "route") == Value(Value::List{})
                && value(carrier, "dillen.force.transport", "mission") == Value(std::string("none")), "halt retained a live transport order");
            const auto halted = save();
            Require(!ApplyMilitaryCommand("dillen.force.transport::disembark", cargo, {actor, carrier}) && save() == halted,
                "manual sea unload changed the world");
            restore(halted);
            Require(save() == halted, "halted transport did not reload byte-identically");
            advance();
            assertCarriedAt(routeProvince(0));
            order();
            finish();
            assertArrived();
            restore(loaded);
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.force.transport::disembark", cargo, {actor, carrier})),
                "manual port unload failed: " + resultText_);
            Require(inspector.Related(cargo, "dillen.force.carried_by").empty()
                && value(cargo, "dillen.force.transport", "arrival_pending") == Value(true)
                && value(cargo, "dillen.force.transport", "arrival_port") == reference(origin)
                && value(cargo, "dillen.force.transport", "arrival_origin") == reference(origin)
                && inventory() == initialInventory, "same-port manual unload lost provenance or created goods");
            const auto manual = save();
            Require(!ApplyMilitaryCommand("dillen.force.transport::disembark", cargo, {actor, carrier}) && save() == manual,
                "repeated manual unload was not atomic");
            Require(!ApplyMilitaryCommand("dillen.force.transport::embark", cargo, {actor, carrier}) && save() == manual,
                "pending manual receipt was overwritten by embark");
            restore(loaded);
            auto missingActual = std::get<Value::Object>(value(ships.front(), "dillen.force.transport", "actual").data);
            missingActual.erase("maximum_speed");
            kernel::WorldTransaction missingSource;
            set(missingSource, ships.front(), "dillen.force.transport", "actual", Value(std::move(missingActual)));
            apply(missingSource);
            const auto unavailable = save();
            Require(!ApplyMilitaryCommand("dillen.force.missions::naval_transport", carrier, {actor, destination}) && save() == unavailable,
                "transport invented a missing effective speed");
            restore(baseline);
            Require(inventory() == initialInventory, "transport fixture baseline was not restored");
            restore(initial);
            Require(save() == initial, "transport fixture leaked into initial world");
            Rebuild();
            std::cout << "ROUND9 TRANSPORT ARRIVAL PASS: carrier=" << carrier.value << " cargo=" << cargo.value
                << " origin=" << origin.value << " destination=" << destination.value
                << "; explicit isolated fixture, normal/wrong/empty-route arrival, pending/repeated unload, halt/resume, missing speed, deterministic reload; initial world restored; NOT real-world logistics or air combat acceptance"
                << std::endl;
        }
        catch (...)
        {
            restore(initial);
            Rebuild();
            throw;
        }
    }

    std::string DescribeAI(const std::string& tag)
    {
        apps::NativeWorldInspector inspector(Session());
        const auto country = inspector.Country(tag);
        if (!country) return "Unknown country";
        std::string text = "AI " + tag
            + " | ai_controlled=" + inspector.Text(inspector.Field(country, "dillen.country.control", "ai"))
            + " | active=" + inspector.Text(inspector.Field(country, "dillen.country.lifecycle", "active"));
        std::size_t fieldIndex = 0;
        for (const auto* name : {"offset", "last_units", "updates", "decisions", "status", "air_returns", "military_status"})
            text += (fieldIndex++ % 4 == 0 ? "\n" : " | ") + std::string(name)
                + "=" + inspector.Text(inspector.Field(country, "dillen.country.ai", name));
        const auto* unavailable = inspector.Field(country, "dillen.country.ai", "unavailable");
        const auto* members = unavailable ? std::get_if<kernel::MechanismValue::List>(&unavailable->data) : nullptr;
        text += "\nunavailable=";
        if (!members) text += inspector.Text(unavailable);
        else
        {
            text += "[";
            for (std::size_t index = 0; index < members->size(); ++index)
                text += (index ? ", " : "") + inspector.Text(&(*members)[index]);
            text += "]";
        }
        return text;
    }

    void RestoreNativePlayer()
    {
        if (!worldDate_) return;
        apps::NativeWorldInspector inspector(Session());
        const auto* value = inspector.Field(apps::NativeWorldClockBinding().entity, "dillen.ai.session", "player");
        const auto* reference = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
        Require(reference && reference->kind == kernel::MechanismReferenceKind::Entity
            && reference->type == kernel::StableEntityTypeId("dillen.country").value
            && Session().World().Entities().All().count(kernel::EntityId{reference->value}),
            "saved world has no valid explicit player");
        player_ = kernel::EntityId{reference->value};
        initialSubject_ = EntityTag(player_);
    }

    void CheckRoundElevenPolicies()
    {
        apps::NativeWorldInspector inspector(Session());
        persistence::RuntimePersistenceService storage;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            const auto result = storage.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            const auto result = storage.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            RestoreNativePlayer();
            panel_.Close();
        };
        const auto initial = save();
        const auto world = apps::NativeWorldClockBinding().entity;
        const auto usa = inspector.Country("USA");
        const auto player = player_;
        try
        {
            Require(usa && usa != player, "policy acceptance needs a non-USA player");
            const auto description = DescribeAI("USA");
            const auto* unavailable = inspector.Field(usa, "dillen.country.ai", "unavailable");
            const auto* missing = unavailable ? std::get_if<kernel::MechanismValue::List>(&unavailable->data) : nullptr;
            Require(missing && !missing->empty(), "AI acceptance lost its explicit unavailable policy list");
            for (const auto& item : *missing)
                Require(description.find(inspector.Text(&item)) != std::string::npos,
                    "AI console hid an unavailable policy behind a list count");
            Require(description.find("ai_controlled=yes") != std::string::npos
                && DescribeAI(EntityTag(player)).find("ai_controlled=no") != std::string::npos,
                "AI console confused authoritative player and AI ownership");
            Require(std::count(description.begin(), description.end(), '\n') < 8,
                "AI console output pushed its ownership header out of the visible history");
            for (const auto& item : Session().World().Entities().All())
                if (item.second.type == kernel::StableEntityTypeId("dillen.country"))
                    Require(inspector.Field(item.first, "dillen.country.control", "ai")
                        && *inspector.Field(item.first, "dillen.country.control", "ai") == kernel::MechanismValue(item.first != player),
                        "authoritative control assignment is inconsistent");
            Require(!apps::InitializeNativePlayer(Session(), usa) && save() == initial,
                "initialization overwrote the saved player or random stream");
            Require(!ApplyMilitaryCommand("dillen.ai.policy::decisions", player, {world})
                && save() == initial, "AI policy modified the human player");
            std::uint64_t completed = 0;
            std::string message;
            const auto offset = std::get<std::int64_t>(inspector.Field(usa, "dillen.country.ai", "offset")->data);
            const auto hours = static_cast<std::uint64_t>(offset == 0 ? 24 : offset);
            Require(host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), hours, completed, message)
                && completed == hours, "policy clock advance failed: " + message);
            Require(*inspector.Field(usa, "dillen.country.ai", "updates") == kernel::MechanismValue(std::int64_t{1}),
                "staggered scheduler did not invoke the real USA policy exactly once");
            Require(*inspector.Field(player, "dillen.country.ai", "updates") == kernel::MechanismValue(std::int64_t{0}),
                "scheduler ran policy for the player");
            for (const auto& item : Session().World().Entities().All())
                if (item.second.type == kernel::StableEntityTypeId("dillen.country")
                    && *inspector.Field(item.first, "dillen.country.lifecycle", "active") == kernel::MechanismValue(false))
                    Require(*inspector.Field(item.first, "dillen.country.ai", "updates") == kernel::MechanismValue(std::int64_t{0})
                        && *inspector.Field(item.first, "dillen.country.ai", "military_status") == kernel::MechanismValue(std::string("uninitialized")),
                        "scheduler ran policy for an inactive country");
            const auto continued = save();
            restore(initial);
            completed = 0;
            Require(host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), hours, completed, message)
                && completed == hours && save() == continued, "AI schedule or RNG changed after reload");
            const auto* flags = inspector.Field(usa, "dillen.script.flags", "flags");
            const auto committed = std::get<std::int64_t>(inspector.Field(usa, "dillen.country.ai", "decisions")->data);
            Require((committed == 1 && inspector.Member(flags, "nd")
                    && inspector.Member(inspector.Field(usa, "dillen.country.modifiers", "permanent"), "us_new_deal"))
                || (committed == 0 && !inspector.Member(flags, "nd")),
                "decision score and actual atomic command result disagree");
            restore(initial);
            bool executed = false;
            for (int attempt = 0; attempt < 8 && !executed; ++attempt)
            {
                Require(static_cast<bool>(ApplyMilitaryCommand("dillen.ai.policy::decisions", usa, {world})),
                    "explicit policy evaluation failed: " + resultText_);
                executed = inspector.Member(inspector.Field(usa, "dillen.script.flags", "flags"), "nd");
            }
            Require(executed, "deterministic Decision sampling did not reach a successful native command");
            const auto commits = *inspector.Field(usa, "dillen.country.ai", "decisions");
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.ai.policy::decisions", usa, {world}))
                && *inspector.Field(usa, "dillen.country.ai", "decisions") == commits,
                "rechecked Decision executed despite changed potential");
            restore(initial);
            CheckRoundTenInteractionBoundary();
            Require(save() == initial, "policy acceptance changed the restored initial world");
            std::cout << "ROUND11 PASS: explicit saved player/AI ownership, player/inactive gates, daily stagger, frozen synchronous Decision, revalidation, atomic writes and byte-identical RNG/schedule continuation. Air maintenance queries existing effective inputs; economic/research/diplomatic/strategic military planning remains unavailable." << std::endl;
            resultText_ = "ROUND 11 policy baseline PASS; ai USA; tick <hours>. Other planners unavailable.";
            CheckMapInput();
            Open("1001", initialSubject_);
            Rebuild();
        }
        catch (...)
        {
            restore(initial);
            throw;
        }
    }

    void CheckRoundTenDiplomacy()
    {
        Require(unifiedSession_ && worldDate_.has_value(), "diplomacy check requires the historical session");
        apps::NativeWorldInspector inspector(Session());
        persistence::RuntimePersistenceService storage;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            Require(static_cast<bool>(storage.Save(Session().Runtime(), bytes)), "round10 save failed");
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            Require(static_cast<bool>(storage.Load(Session().Runtime(), bytes)), "round10 restore failed");
        };
        const auto related = [&](kernel::EntityId source, const char* relation, kernel::EntityId target) {
            const auto members = inspector.Related(source, relation);
            return std::find(members.begin(), members.end(), target) != members.end();
        };
        const auto condition = [&](const std::string& tag, const std::string& text) {
            const auto transaction = CompileCountryEffect("end_military_access = USA", text);
            runtime::AlgorithmExecutionBudget budget(Policy());
            runtime::SemanticQueryContext context{Session().Runtime().Query(), Session().Runtime().Snapshot(), Session().Catalog(), budget};
            context.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                kernel::StableEntityTypeId("dillen.country").value, inspector.Country(tag).value, {}};
            return runtime::EvaluateSemanticPredicate(transaction.Precondition(), context).outcome;
        };
        const auto initial = save();
        try
        {
            const auto china = inspector.Country("CHI");
            const auto japan = inspector.Country("JAP");
            const auto manchuria = inspector.Country("MAN");
            const auto tibet = inspector.Country("TIB");
            const auto usa = inspector.Country("USA");
            Require(china && japan && manchuria && tibet && usa, "round10 historical countries missing");
            Require(related(manchuria, "dillen.diplomacy.overlord", japan)
                && related(inspector.Country("CJD"), "dillen.diplomacy.overlord", japan),
                "round10 dated direct vassals missing");
            const auto* history = inspector.Field(manchuria, "dillen.source.initialization", "history");
            Require(history && std::get<kernel::MechanismValue::Object>(history->data).count("diplomacy"),
                "round10 diplomacy lost source provenance");
            std::cout << "ROUND10 HISTORY PASS: dated MAN/CJD overlords and source provenance; no second importer." << std::endl;

            Require(static_cast<bool>(ApplyCountryEffect("USA", "military_access = chi")), resultText_);
            Require(related(china, "dillen.diplomacy.military_access", usa)
                && !related(usa, "dillen.diplomacy.military_access", china), "native access direction reversed");
            Require(condition("CHI", "military_access = USA") == kernel::AlgorithmSemanticPredicateOutcome::Match
                && condition("USA", "military_access = CHI") == kernel::AlgorithmSemanticPredicateOutcome::NoMatch,
                "native access predicate used effect direction");
            const auto grantedRevision = Session().World().Revision();
            const auto repeated = ApplyCountryEffect("USA", "military_access = CHI");
            Require(repeated && repeated.effects.commands.empty() && Session().World().Revision() == grantedRevision,
                "native repeated access grant changed state");
            const auto granted = save();
            Require(!ApplyCountryEffect("USA", "end_military_access = CHI 999999 = { add_core = USA }")
                && save() == granted, "failed native access transaction leaked revocation");
            Require(!ApplyCountryEffect("USA", "military_access = USA") && save() == granted,
                "self access was accepted");
            Require(!ApplyCountryEffect("USA", "military_access = ZZZ") && save() == granted,
                "unknown country was accepted");
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.diplomacy.passage::revoke", usa, {china})), resultText_);
            const auto revoked = save();
            Require(condition("CHI", "military_access = USA") == kernel::AlgorithmSemanticPredicateOutcome::NoMatch,
                "existing command did not revoke native access");
            Require(!ApplyCountryEffect("CHI", "set_country_flag = round10_access_leak", "military_access = USA")
                && save() == revoked, "revoked access did not fail commit revalidation");
            restore(granted);
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.diplomacy.passage::revoke", usa, {china}))
                && save() == revoked, "access continuation diverged after reload");
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.diplomacy.passage::grant", usa, {china})), resultText_);
            Require(static_cast<bool>(ApplyCountryEffect("USA", "end_military_access = CHI end_military_access = CHI"))
                && !related(china, "dillen.diplomacy.military_access", usa), "native revocation did not consume existing access");
            restore(initial);
            std::cout << "ROUND10 ACCESS PASS: native trigger/effects, direction, case, idempotence, shared commands, strict targets, revalidation, atomic rollback and reload." << std::endl;

            const auto createWar = [&](const std::string& target) {
                const auto before = inspector.Related(china, "dillen.war.attacker", true);
                Require(static_cast<bool>(ApplyCountryEffect("CHI", "war = { target = " + target
                    + " attacker_goal = { casus_belli = conquer } }")), resultText_);
                const auto after = inspector.Related(china, "dillen.war.attacker", true);
                const auto found = std::find_if(after.begin(), after.end(), [&](auto war) {
                    return std::find(before.begin(), before.end(), war) == before.end();
                });
                Require(found != after.end(), "round10 fixture war not allocated");
                return *found;
            };
            const auto firstWar = createWar("JAP");
            const auto secondWar = createWar("MAN");
            const auto provinces = inspector.Related(manchuria, "dillen.country.owns_region");
            Require(!provinces.empty(), "round10 occupation fixture lacks a real owned province");
            const auto occupied = provinces.front();
            const auto ownership = inspector.Related(occupied, "dillen.country.owns_region", true);
            const auto cores = inspector.Related(occupied, "dillen.country.core_on_region", true);
            const auto control = kernel::StableRelationTypeId("dillen.country.controls_region");
            kernel::WorldTransaction setup;
            setup.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId("dillen.war.defender"), firstWar, manchuria));
            setup.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId("dillen.war.defender"), firstWar, tibet));
            setup.commands.push_back(kernel::WorldCommand::AddRelation(kernel::StableRelationTypeId("dillen.diplomacy.overlord"), tibet, manchuria));
            for (const auto previous : inspector.Related(occupied, "dillen.country.controls_region", true))
                setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(control, previous, occupied)));
            setup.commands.push_back(kernel::WorldCommand::AddRelation(control, china, occupied));
            Require(static_cast<bool>(Session().Runtime().ApplyImmediate(setup, Session().World().Tick())),
                "round10 explicit diplomacy fixture failed");
            const auto atWar = save();
            Require(!ApplyCountryEffect("CHI", "end_war = JAP 999999 = { add_core = CHI }") && save() == atWar,
                "failed peace retained participant or control changes");
            Require(static_cast<bool>(ApplyCountryEffect("CHI", "end_war = JAP")), resultText_);
            Require(inspector.Related(firstWar, "dillen.war.defender") == std::vector<kernel::EntityId>{tibet}
                && related(secondWar, "dillen.war.defender", manchuria)
                && related(firstWar, "dillen.war.attacker", china),
                "peace did not remove only target and direct participating vassals");
            Require(related(china, "dillen.country.controls_region", occupied),
                "peace returned occupation despite another opposing war");
            Require(related(manchuria, "dillen.diplomacy.overlord", japan)
                && related(tibet, "dillen.diplomacy.overlord", manchuria), "peace changed vassal ownership");
            const auto peacefulRevision = Session().World().Revision();
            const auto repeatedPeace = ApplyCountryEffect("CHI", "end_war = JAP");
            Require(repeatedPeace && repeatedPeace.effects.commands.empty()
                && Session().World().Revision() == peacefulRevision, "repeated peace changed state");
            const auto partialPeace = save();
            Require(static_cast<bool>(ApplyCountryEffect("CHI", "end_war = MAN")), resultText_);
            Require(related(manchuria, "dillen.country.controls_region", occupied)
                && inspector.Related(occupied, "dillen.country.owns_region", true) == ownership
                && inspector.Related(occupied, "dillen.country.core_on_region", true) == cores,
                "last opposing war failed control return or changed ownership/core");
            const auto finalPeace = save();
            restore(partialPeace);
            Require(static_cast<bool>(ApplyCountryEffect("CHI", "end_war = MAN")) && save() == finalPeace,
                "vassal peace continuation diverged after reload");
            restore(atWar);
            Require(static_cast<bool>(ApplyCountryEffect("JAP", "end_war = CHI"))
                && inspector.Related(firstWar, "dillen.war.attacker").empty()
                && related(secondWar, "dillen.war.attacker", china), "attacker departure affected unrelated war");
            std::cout << "ROUND10 PEACE PASS: explicit two-war fixture, direct vassals only, both sides, unrelated war/control retention, last-war return, ownership/core invariant, rollback and deterministic reload." << std::endl;
            restore(initial);
            Require(save() == initial, "round10 checks did not restore historical world");
            CheckRoundTenInteractionBoundary();
            CheckMapInput();
            std::cout << "ROUND10 DIPLOMACY PASS: original historical world restored; native Event1001 and interactive globe. Full conquer/other diplomacy not certified." << std::endl;
        }
        catch (...)
        {
            restore(initial);
            throw;
        }
    }

    void CheckRoundTenInteractionBoundary()
    {
        apps::NativeWorldInspector inspector(Session());
        persistence::RuntimePersistenceService storage;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            Require(static_cast<bool>(storage.Save(Session().Runtime(), bytes)), "round10 interaction save failed");
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            Require(static_cast<bool>(storage.Load(Session().Runtime(), bytes)), "round10 interaction restore failed");
        };
        const auto initial = save();
        try
        {
            for (const auto* effect : {"create_vassal = JAP", "release_vassal = JAP", "inherit = JAP",
                    "form_government_in_exile = yes", "join_faction = axis", "leave_faction = yes"})
            {
                std::string diagnostic;
                try { ApplyCountryEffect("USA", std::string("military_access = CHI ") + effect); }
                catch (const std::runtime_error& error) { diagnostic = error.what(); }
                Require(diagnostic.find("native_binding.effect_undefined") != std::string::npos
                    && save() == initial, "undeclared diplomacy was accepted, failed for an unrelated reason, or leaked a preceding grant");
                std::cout << "ROUND10 BOUNDARY REJECT: " << effect << " -> native_binding.effect_undefined" << std::endl;
            }
            Require(!Session().Catalog().FindContextProgram(kernel::StableContextProgramId("dillen.events::1000140")),
                "conquer boundary changed: audit the full chain before changing this checkpoint");
            bool rejectedCall = false;
            try { rejectedCall = !ApplyCountryEffect("CHI", "dissent = 1 country_event = 1000140"); }
            catch (const std::runtime_error& error)
            {
                rejectedCall = true;
                std::cout << "ROUND10 UNFROZEN CALL REJECT: " << error.what() << std::endl;
            }
            Require(rejectedCall && save() == initial && Session().Runtime().PendingContextCalls().empty(),
                "unfrozen conquer call retained state or a pending call");

            Open("1001", "CHI");
            const auto neutrality = PoliticalValue("neutrality");
            Require(!BuildQuads().empty() && panel_.Data().ResolveBool("event.ready"), "formal Event GUI is not ready");
            ClickOption(0);
            Require(lastResult_ && PoliticalValue("neutrality") == neutrality - 3.0,
                "formal Event option did not update the same authoritative world");
            const auto afterEvent = save();
            restore(initial);
            Open("1001", "CHI");
            ClickOption(0);
            Require(lastResult_ && save() == afterEvent, "formal Event choice diverged after restoring its starting state");
            restore(initial);
            Open("new_deal", "USA", {}, true);
            Require(panel_.Data().ResolveBool("event.visible") && panel_.Data().ResolveBool("event.ready")
                && !BuildQuads().empty(), "formal Decision GUI is not available to the historical USA");
            ClickOption(0);
            Require(static_cast<bool>(lastResult_), "formal Decision submit failed");
            const auto decisionAction = lastAction_;
            const auto usa = inspector.Country("USA");
            Require(inspector.Member(inspector.Field(usa, "dillen.script.flags", "flags"), "nd")
                && inspector.Member(inspector.Field(usa, "dillen.country.modifiers", "permanent"), "us_new_deal"),
                "formal Decision did not atomically create its flag and typed Modifier");
            const auto afterDecision = save();
            restore(afterDecision);
            Require(save() == afterDecision, "formal Decision save/load changed bytes");
            Require(!panel_.Submit(decisionAction, Session().Runtime(), Session().World().Tick(), Policy())
                && save() == afterDecision, "completed Decision executed a stale action twice");
            restore(initial);
            Open("new_deal", "USA", {}, true);
            const auto currentButton = std::find_if(widgets_.begin(), widgets_.end(), [](const auto& widget) {
                return widget.listName == "event_options" && widget.listIndex == 0;
            });
            Require(currentButton != widgets_.end() && currentButton->visible && currentButton->enabled,
                "current Decision button is unavailable before eligibility changes");
            auto currentAction = decisionAction;
            currentAction.listItemId = currentButton->listItemId;
            Require(static_cast<bool>(ApplyCountryEffect("USA", "set_country_flag = nd")), resultText_);
            const auto noLongerEligible = save();
            const auto eligibilityRejected = panel_.Submit(currentAction, Session().Runtime(), Session().World().Tick(), Policy());
            Require(eligibilityRejected.status == runtime::SemanticTransactionStatus::PreconditionRejected
                && eligibilityRejected.precondition.outcome == kernel::AlgorithmSemanticPredicateOutcome::NoMatch
                && save() == noLongerEligible
                && !inspector.Member(inspector.Field(usa, "dillen.country.modifiers", "permanent"), "us_new_deal"),
                "stale Decision bypassed its changed potential predicate");
            restore(initial);
            Open("new_deal", "USA", {}, true);
            ClickOption(0);
            Require(lastResult_ && save() == afterDecision, "formal Decision continuation diverged after reload");
            restore(initial);
            Open("1001", initialSubject_);
            Require(save() == initial, "round10 boundary checks changed the original world");
            std::cout << "ROUND10 INTERACTION PASS: formal Event1001/Decision new_deal native GUI, atomic fields, stale-action revalidation, byte-identical reload/continuation; six unbound diplomatic effects and unfrozen conquer remain rejected, not implemented." << std::endl;
        }
        catch (...)
        {
            restore(initial);
            throw;
        }
    }

    void CheckPassage()
    {
        std::cout << "ROUND7 PASSAGE: historical diplomacy and explicit permission fixture" << std::endl;
        apps::NativeWorldInspector inspector(Session());
        persistence::RuntimePersistenceService storage;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            Require(static_cast<bool>(storage.Save(Session().Runtime(), bytes)), "passage save failed");
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            Require(static_cast<bool>(storage.Load(Session().Runtime(), bytes)), "passage restore failed");
        };
        const auto advance = [&] {
            std::uint64_t completed = 0;
            std::string message;
            Require(host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), 1, completed, message)
                && completed == 1, "passage tick failed: " + message);
        };
        const auto initial = save();
        Require(inspector.Related(inspector.Country("MON"), "dillen.diplomacy.overlord")
                == std::vector<kernel::EntityId>{inspector.Country("SOV")},
            "historical vassal was not initialized");
        const auto allies = inspector.Related(inspector.Country("SOV"), "dillen.diplomacy.alliance");
        Require(std::find(allies.begin(), allies.end(), inspector.Country("MON")) != allies.end(),
            "historical alliance was not initialized");
        const auto* history = inspector.Field(inspector.Country("MON"), "dillen.source.initialization", "history");
        Require(history && std::get<kernel::MechanismValue::Object>(history->data).count("diplomacy"),
            "diplomacy lost source Definition provenance");
        const auto fixture = PrepareLandEncounter();
        const auto actor = fixture[2];
        const auto grantor = inspector.Country("USA");
        const auto origin = fixture[4];
        const auto destination = fixture[5];
        const auto control = kernel::StableRelationTypeId("dillen.country.controls_region");
        kernel::WorldTransaction setup;
        const auto territorialOwner = kernel::StableRelationTypeId("dillen.country.owns_region");
        for (const auto previous : inspector.Related(destination, "dillen.country.owns_region", true))
            setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(territorialOwner, previous, destination)));
        setup.commands.push_back(kernel::WorldCommand::AddRelation(territorialOwner, grantor, destination));
        for (const auto& entry : {std::pair{origin, actor}, std::pair{destination, grantor}})
        {
            for (const auto previous : inspector.Related(entry.first, "dillen.country.controls_region", true))
                setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(control, previous, entry.first)));
            setup.commands.push_back(kernel::WorldCommand::AddRelation(control, entry.second, entry.first));
        }
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(setup, Session().World().Tick())), "passage fixture failed");
        const auto baseline = save();
        const auto move = [&] { return ApplyMilitaryCommand("dillen.force.movement::move", fixture[0], {actor, destination}); };
        Require(!move() && save() == baseline, "neutral foreign transit was allowed");
        kernel::WorldTransaction friendlyOwner;
        friendlyOwner.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(territorialOwner, grantor, destination)));
        friendlyOwner.commands.push_back(kernel::WorldCommand::AddRelation(territorialOwner, actor, destination));
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(friendlyOwner, Session().World().Tick())), "friendly owner fixture failed");
        Require(static_cast<bool>(move()), "friendly territorial owner did not allow neutral-controller transit: " + resultText_);
        restore(baseline);
        Require(static_cast<bool>(ApplyMilitaryCommand("dillen.diplomacy.passage::grant", actor, {grantor})), resultText_);
        Require(!move(), "military access direction was reversed");
        restore(baseline);
        Require(static_cast<bool>(ApplyMilitaryCommand("dillen.diplomacy.passage::grant", grantor, {actor})), resultText_);
        const auto authorizedRevision = Session().World().Revision();
        const auto repeatedGrant = ApplyMilitaryCommand("dillen.diplomacy.passage::grant", grantor, {actor});
        Require(repeatedGrant && repeatedGrant.effects.commands.empty()
            && !repeatedGrant.commit->Changed() && Session().World().Revision() == authorizedRevision,
            "repeated military access changed authoritative state: " + resultText_);
        Require(static_cast<bool>(move()), "granted military access did not open route: " + resultText_);
        const auto ordered = save();
        const auto hostileMembers = inspector.Related(fixture[1], "dillen.force.parent", true);
        Require(hostileMembers.size() >= 2, "hostile strength aggregation fixture requires two members");
        const auto location = kernel::StableRelationTypeId("dillen.force.location");
        const auto military = kernel::StableComponentTypeId("dillen.force.military");
        const auto strength = Session().Catalog().ResolveComponentFieldSlot(military, 1, "strength");
        Require(strength.has_value(), "strength field is missing");
        kernel::WorldTransaction enemyFixture;
        for (std::size_t index = 0; index < 2; ++index)
        {
            const auto enemy = hostileMembers[index];
            for (const auto previous : inspector.Related(enemy, "dillen.force.location"))
                enemyFixture.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(location, enemy, previous)));
            enemyFixture.commands.push_back(kernel::WorldCommand::AddRelation(location, enemy, destination));
            enemyFixture.commands.push_back(kernel::WorldCommand::SetComponentField(enemy, military, *strength, kernel::MechanismValue(0.6)));
        }
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(enemyFixture, Session().World().Tick())), "hostile arrival fixture failed");
        advance();
        Require(inspector.Text(inspector.Field(fixture[0], "dillen.force.movement", "status")) == "blocked"
            && inspector.Related(fixture[0], "dillen.force.location") == std::vector<kernel::EntityId>{origin},
            "enemy strength was checked per member instead of summed");
        restore(ordered);
        advance();
        const auto oneHour = save();
        restore(ordered);
        advance();
        Require(save() == oneHour, "access-enabled movement diverged after reload");
        Require(static_cast<bool>(ApplyMilitaryCommand("dillen.diplomacy.passage::revoke", grantor, {actor})), resultText_);
        advance();
        Require(inspector.Text(inspector.Field(fixture[0], "dillen.force.movement", "status")) != "moving"
            && inspector.Related(fixture[0], "dillen.force.location") == std::vector<kernel::EntityId>{origin},
            "revoked access did not stop movement before entry");
        const auto branch = [&](const std::vector<std::tuple<std::string, kernel::EntityId, kernel::EntityId>>& relations) {
            restore(baseline);
            kernel::WorldTransaction transaction;
            for (const auto& relation : relations)
                transaction.commands.push_back(kernel::WorldCommand::AddRelation(
                    kernel::StableRelationTypeId(std::get<0>(relation)), std::get<1>(relation), std::get<2>(relation)));
            Require(static_cast<bool>(Session().Runtime().ApplyImmediate(transaction, Session().World().Tick())), "passage relation fixture failed");
            Require(static_cast<bool>(move()), "declared diplomatic permission did not open route: " + resultText_);
        };
        branch({{"dillen.diplomacy.alliance", actor, grantor}});
        branch({{"dillen.diplomacy.overlord", actor, grantor}});
        branch({{"dillen.diplomacy.overlord", grantor, actor}});
        branch({{"dillen.diplomacy.overlord", actor, inspector.Country("SOV")},
            {"dillen.diplomacy.overlord", grantor, inspector.Country("SOV")}});
        const auto factions = inspector.Entities("dillen.faction");
        Require(!factions.empty(), "passage faction fixture unavailable");
        branch({{"dillen.country.in_faction", actor, factions.front()}, {"dillen.country.in_faction", grantor, factions.front()}});
        const auto wars = inspector.Related(actor, "dillen.war.attacker", true);
        const auto defending = inspector.Related(actor, "dillen.war.defender", true);
        Require(!wars.empty() || !defending.empty(), "passage co-belligerent fixture unavailable");
        branch({{wars.empty() ? "dillen.war.defender" : "dillen.war.attacker",
            wars.empty() ? defending.front() : wars.front(), grantor}});
        restore(initial);
        Require(save() == initial, "passage fixture did not restore authoritative state");
        std::cout << "ROUND7 PASSAGE PASS: historical alliance/vassal sources; neutral rejection; directional access; alliance, parent, child, sibling, faction and same-side war; revocation; byte-identical continuation and restoration." << std::endl;
    }


    void CheckCrossings()
    {
        std::cout << "ROUND7 CROSSINGS: native strait and hostile-fleet fixture" << std::endl;
        apps::NativeWorldInspector inspector(Session());
        persistence::RuntimePersistenceService storage;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            Require(static_cast<bool>(storage.Save(Session().Runtime(), bytes)), "crossing save failed");
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            Require(static_cast<bool>(storage.Load(Session().Runtime(), bytes)), "crossing restore failed");
        };
        const auto initial = save();
        const auto fixture = PrepareLandEncounter();
        const auto unit = fixture[0];
        const auto actor = fixture[2];
        const auto origin = inspector.Province("1434");
        const auto destination = inspector.Province("1435");
        const auto sea = inspector.Province("10518");
        Require(origin && destination && sea, "native strait endpoints missing");
        kernel::EntityId fleet;
        for (const auto candidate : inspector.Entities("dillen.force.node"))
            if (inspector.Text(inspector.Field(candidate, "dillen.force.node", "kind")) == "navy"
                && !inspector.Related(candidate, "dillen.force.parent", true).empty())
            { fleet = candidate; break; }
        Require(static_cast<bool>(fleet), "native OOB has no nonempty fleet");
        const auto location = kernel::StableRelationTypeId("dillen.force.location");
        const auto control = kernel::StableRelationTypeId("dillen.country.controls_region");
        const auto ownership = kernel::StableRelationTypeId("dillen.country.force_node");
        const auto movement = kernel::StableComponentTypeId("dillen.force.movement");
        const auto withdrawing = Session().Catalog().ResolveComponentFieldSlot(movement, 1, "withdrawing");
        Require(withdrawing.has_value(), "withdrawal state field missing");
        auto adjacent = inspector.Related(origin, "dillen.map.connection");
        const auto incoming = inspector.Related(origin, "dillen.map.connection", true);
        adjacent.insert(adjacent.end(), incoming.begin(), incoming.end());
        Require(std::find(adjacent.begin(), adjacent.end(), destination) != adjacent.end(),
            "explicit sea crossing was omitted from navigation adjacency");
        const auto raster = inspector.Related(origin, "dillen.map.borders");
        const auto rasterIncoming = inspector.Related(origin, "dillen.map.borders", true);
        Require(std::find(raster.begin(), raster.end(), destination) == raster.end()
            && std::find(rasterIncoming.begin(), rasterIncoming.end(), destination) == rasterIncoming.end(),
            "crossing fixture must use a non-raster edge");
        kernel::WorldTransaction setup;
        for (const auto province : {origin, destination})
        {
            for (const auto previous : inspector.Related(province, "dillen.country.controls_region", true))
                setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(control, previous, province)));
            setup.commands.push_back(kernel::WorldCommand::AddRelation(control, actor, province));
        }
        for (const auto& relation : {"dillen.map.borders", "dillen.map.connection"})
        {
            const auto type = kernel::StableRelationTypeId(relation);
            for (const auto neighbor : inspector.Related(origin, relation))
                if (neighbor != destination)
                    setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(type, origin, neighbor)));
            for (const auto neighbor : inspector.Related(origin, relation, true))
                if (neighbor != destination)
                    setup.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(type, neighbor, origin)));
        }
        const auto relocate = [&](kernel::WorldTransaction& transaction, kernel::EntityId member, kernel::EntityId province) {
            for (const auto previous : inspector.Related(member, "dillen.force.location"))
                transaction.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(location, member, previous)));
            transaction.commands.push_back(kernel::WorldCommand::AddRelation(location, member, province));
        };
        const auto tree = ForceTree(unit);
        Require(tree.status == runtime::SemanticScopeStatus::Ok, "crossing unit subtree unavailable");
        for (const auto& member : tree.values) relocate(setup, kernel::EntityId{member.id}, origin);
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(setup, Session().World().Tick())), "crossing fixture setup failed");
        const auto baseline = save();
        const auto move = [&] { return ApplyMilitaryCommand("dillen.force.movement::move", unit, {actor, destination}); };
        Require(static_cast<bool>(move()), "unblocked native strait is not traversable: " + resultText_);
        const auto ordered = save();
        const auto route = inspector.Field(unit, "dillen.force.movement", "route");
        Require(route && std::get<kernel::MechanismValue::List>(route->data).size() == 1,
            "native strait route did not use its direct edge");
        const auto block = [&](kernel::EntityId owner, bool retreating) {
            kernel::WorldTransaction transaction;
            relocate(transaction, fleet, sea);
            for (const auto previous : inspector.Related(fleet, "dillen.country.force_node", true))
                transaction.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(ownership, previous, fleet)));
            transaction.commands.push_back(kernel::WorldCommand::AddRelation(ownership, owner, fleet));
            transaction.commands.push_back(kernel::WorldCommand::SetComponentField(fleet, movement, *withdrawing,
                kernel::MechanismValue(retreating)));
            Require(static_cast<bool>(Session().Runtime().ApplyImmediate(transaction, Session().World().Tick())),
                "explicit fleet fixture failed");
        };
        const auto advance = [&] {
            std::uint64_t completed = 0;
            std::string message;
            Require(host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), 1, completed, message)
                && completed == 1, "crossing tick failed: " + message);
        };
        const auto enemy = inspector.Country("CHC");
        block(enemy, false);
        const auto blockedOrder = save();
        advance();
        Require(inspector.Text(inspector.Field(unit, "dillen.force.movement", "status")) == "blocked"
            && inspector.Related(unit, "dillen.force.location") == std::vector<kernel::EntityId>{origin},
            "new blockade did not stop a previously issued crossing before entry");
        const auto stopped = save();
        restore(blockedOrder);
        advance();
        Require(save() == stopped, "blockade diverged after save/reload");
        restore(baseline);
        block(enemy, false);
        const auto denied = save();
        Require(!move() && save() == denied, "blocked strait accepted a new route or left partial writes");
        restore(baseline);
        block(enemy, true);
        Require(static_cast<bool>(move()), "retreating fleet incorrectly blockaded strait: " + resultText_);
        restore(baseline);
        block(actor, false);
        Require(static_cast<bool>(move()), "friendly fleet incorrectly blockaded strait: " + resultText_);
        restore(baseline);
        block(enemy, false);
        kernel::WorldTransaction emptyFleet;
        const auto parent = kernel::StableRelationTypeId("dillen.force.parent");
        for (const auto child : inspector.Related(fleet, "dillen.force.parent", true))
            emptyFleet.commands.push_back(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(parent, child, fleet)));
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(emptyFleet, Session().World().Tick())), "empty fleet fixture failed");
        Require(static_cast<bool>(move()), "empty fleet incorrectly blockaded strait: " + resultText_);
        restore(ordered);
        advance();
        const auto advanced = save();
        restore(ordered);
        advance();
        Require(save() == advanced, "unblocked strait movement diverged after reload");
        restore(initial);
        Require(save() == initial, "crossing fixture did not restore initial world");
        std::cout << "ROUND7 CROSSINGS PASS: native non-raster strait, hostile blockade, retreating/friendly/empty exceptions, order rollback, hourly recheck, deterministic reload; initial world restored." << std::endl;
    }

    void CheckLandCombat()
    {
        std::cout << "ROUND7 COMBAT: real world ready; explicit co-location and exit-controller fixture, not historical replay" << std::endl;
        apps::NativeWorldInspector inspector(Session());
        persistence::RuntimePersistenceService storage;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            const auto result = storage.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) { Require(static_cast<bool>(storage.Load(Session().Runtime(), bytes)), "combat restore failed"); };
        const auto advance = [&](std::uint64_t hours) {
            std::uint64_t completed = 0;
            std::string message;
            Require(host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), hours, completed, message)
                && completed == hours, "combat tick failed: " + message);
        };
        const auto initial = save();
        const auto sample = PrepareLandEncounter();
        const auto relocated = save();
        Require(!ApplyMilitaryCommand("dillen.combat::land", sample[0], {inspector.Country("JAP"), sample[1], sample[3]})
            && save() == relocated, "foreign actor started a battle or changed sequence");
        Require(static_cast<bool>(ApplyMilitaryCommand("dillen.combat::land", sample[0], {sample[2], sample[1], sample[3]})), resultText_);
        const auto battles = inspector.Entities("dillen.battle");
        Require(battles.size() == 1, "battle was not dynamically instantiated");
        const auto battle = battles.front();
        const auto engaged = save();
        Require(!ApplyMilitaryCommand("dillen.combat::land", sample[0], {sample[2], sample[1], sample[3]})
            && save() == engaged, "formation entered two battles");
        Require(!ApplyMilitaryCommand("dillen.force.movement::halt", sample[0], {sample[2]})
            && save() == engaged, "halt bypassed battle ownership");
        const auto parents = inspector.Related(sample[0], "dillen.force.parent");
        if (!parents.empty())
            Require(!ApplyMilitaryCommand("dillen.force.commands::reparent", sample[0], {sample[2], parents.front()})
                && save() == engaged, "reparent bypassed battle ownership");
        advance(1);
        const auto firstHour = save();
        Require(inspector.Text(inspector.Field(battle, "dillen.battle.state", "hours")) == "1"
            && inspector.Text(inspector.Field(battle, "dillen.battle.state", "status")) == "active", "battle ended before its four-hour gate");
        for (const auto member : inspector.Related(battle, "dillen.battle.member"))
            Require(inspector.Text(inspector.Field(member, "dillen.force.military", "pending_strength")) == "0"
                && inspector.Text(inspector.Field(member, "dillen.force.military", "pending_organisation")) == "0", "pending damage was not settled");
        restore(engaged);
        advance(1);
        Require(save() == firstHour, "combat RNG/state continuation differs after reload");
        for (const auto war : inspector.Entities("dillen.war"))
        {
            const auto attackers = inspector.Related(war, "dillen.war.attacker");
            const auto defenders = inspector.Related(war, "dillen.war.defender");
            if (attackers.empty() || defenders.empty()) continue;
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.war.commands::peace", war, {})), resultText_);
        }
        advance(1);
        Require(inspector.Text(inspector.Field(battle, "dillen.battle.state", "status")) == "cancelled"
            && inspector.Related(battle, "dillen.battle.member").empty(), "peace left a firing battle or locked participants");
        restore(firstHour);
        kernel::WorldTransaction removal;
        const auto removedTree = ForceTree(sample[1]);
        Require(removedTree.status == runtime::SemanticScopeStatus::Ok, "removed combat subtree unavailable");
        for (const auto& member : removedTree.values)
            removal.commands.push_back(kernel::WorldCommand::DestroyEntity(kernel::EntityId{member.id}));
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(removal, Session().World().Tick())), "explicit removal fixture failed");
        advance(1);
        Require(inspector.Text(inspector.Field(battle, "dillen.battle.state", "status")) == "cancelled"
            && inspector.Related(battle, "dillen.battle.member").empty(), "missing participant left an immortal battle");
        restore(firstHour);
        std::uint64_t hours = 1;
        while (inspector.Text(inspector.Field(battle, "dillen.battle.state", "status")) == "active" && hours < 128)
        {
            advance(1);
            ++hours;
        }
        const auto naturalStatus = inspector.Text(inspector.Field(battle, "dillen.battle.state", "status"));
        std::cout << "ROUND7 COMBAT outcome: status=" << naturalStatus << " hours=" << hours
            << " attacker_lost=" << inspector.Text(inspector.Field(battle, "dillen.battle.state", "attacker_lost"))
            << " defender_lost=" << inspector.Text(inspector.Field(battle, "dillen.battle.state", "defender_lost")) << std::endl;
        Require(hours >= 4 && (naturalStatus == "awaiting_retreat" || naturalStatus == "ended"),
            "native battle did not reach defeat/retreat state: " + naturalStatus + " hours=" + std::to_string(hours));
        Require(inspector.Text(inspector.Field(battle, "dillen.battle.state", "hit_count")) != "0"
            && inspector.Text(inspector.Field(battle, "dillen.battle.state", "strength_loss")) != "0", "battle did not apply real damage");
        const auto naturalHits = inspector.Text(inspector.Field(battle, "dillen.battle.state", "hit_count"));
        const auto naturalLoss = inspector.Text(inspector.Field(battle, "dillen.battle.state", "strength_loss"));
        const auto naturalFinished = save();
        restore(naturalFinished);
        Require(save() == naturalFinished, "natural combat outcome did not reload byte-identically");
        if (naturalStatus == "ended")
        {
            Require(inspector.Related(battle, "dillen.battle.member").empty()
                && (inspector.Related(battle, "dillen.battle.attacker").empty()
                    || inspector.Related(battle, "dillen.battle.defender").empty()), "annihilation did not remove the depleted formation");
            restore(engaged);
            kernel::WorldTransaction withdrawalFixture;
            const auto component = kernel::StableComponentTypeId("dillen.battle.state");
            const auto set = [&](const char* field, kernel::MechanismValue value) {
                const auto slot = Session().Catalog().ResolveComponentFieldSlot(component, 1, field);
                Require(slot.has_value(), "withdrawal fixture battle field unavailable");
                withdrawalFixture.commands.push_back(kernel::WorldCommand::SetComponentField(battle, component, *slot, std::move(value)));
            };
            set("status", kernel::MechanismValue(std::string("awaiting_retreat")));
            set("hours", kernel::MechanismValue(std::int64_t{4}));
            set("defender_lost", kernel::MechanismValue(true));
            Require(static_cast<bool>(Session().Runtime().ApplyImmediate(withdrawalFixture, Session().World().Tick())), "isolated withdrawal state fixture failed");
            std::cout << "ROUND7 WITHDRAWAL: explicit defeated-state fixture after separate natural annihilation acceptance; not another natural battle" << std::endl;
        }
        const auto provinceOwners = inspector.Related(sample[4], "dillen.country.owns_region", true);
        for (const auto* side : {"attacker", "defender"})
        {
            if (inspector.Text(inspector.Field(battle, "dillen.battle.state", std::string(side) + "_lost")) != "yes") continue;
            const auto units = inspector.Related(battle, "dillen.battle." + std::string(side));
            Require(units.size() == 1, "defeated formation identity unavailable");
            const auto unit = units.front();
            const auto owners = inspector.Related(unit, "dillen.country.force_node", true);
            Require(owners.size() == 1, "defeated formation owner unavailable");
            auto adjacent = inspector.Related(sample[4], "dillen.map.borders");
            const auto incoming = inspector.Related(sample[4], "dillen.map.borders", true);
            adjacent.insert(adjacent.end(), incoming.begin(), incoming.end());
            kernel::EntityId destination;
            for (const auto candidate : adjacent)
            {
                if (inspector.Text(inspector.Field(candidate, "dillen.map.geography", "is_sea")) != "0") continue;
                const auto controllers = inspector.Related(candidate, "dillen.country.controls_region", true);
                if (std::find(controllers.begin(), controllers.end(), owners.front()) != controllers.end()) { destination = candidate; break; }
            }
            Require(static_cast<bool>(destination), "explicit withdrawal fixture destination missing");
            const auto before = save();
            Require(!ApplyMilitaryCommand("dillen.combat.retreat::land", unit, {inspector.Country("JAP"), destination})
                && save() == before, "foreign actor ordered withdrawal");
            Require(static_cast<bool>(ApplyMilitaryCommand("dillen.combat.retreat::land", unit, {owners.front(), destination})), resultText_);
            Require(inspector.Related(unit, "dillen.force.location") == std::vector<kernel::EntityId>{sample[4]}, "withdrawal teleported the formation");
        }
        const auto withdrawing = save();
        advance(1);
        const auto withdrawalHour = save();
        restore(withdrawing);
        advance(1);
        Require(save() == withdrawalHour, "withdrawal continuation differs after reload");
        std::uint64_t withdrawalHours = 1;
        while (inspector.Text(inspector.Field(battle, "dillen.battle.state", "status")) == "awaiting_retreat" && withdrawalHours < 1024)
        {
            advance(1);
            ++withdrawalHours;
        }
        Require(inspector.Text(inspector.Field(battle, "dillen.battle.state", "status")) == "ended"
            && inspector.Related(battle, "dillen.battle.member").empty(), "withdrawal did not close the battle and release participants");
        Require(inspector.Related(sample[4], "dillen.country.owns_region", true) == provinceOwners, "combat incorrectly changed territorial ownership");
        const auto finished = save();
        restore(finished);
        Require(save() == finished, "battle outcome did not reload byte-identically");
        std::cout << "ROUND7 LAND DAMAGE PASS: attacker=" << sample[0].value << " defender=" << sample[1].value
            << " battle=" << battle.value << " hours=" << hours
            << " hits=" << naturalHits
            << " strength_loss=" << naturalLoss
            << " withdrawal_hours=" << withdrawalHours
            << "; guard rollback, staged damage, interruption, withdrawal and byte-identical RNG replay" << std::endl;
        restore(initial);
        Require(save() == initial, "combat fixture did not restore the real initial world");
        resultText_ = "Land damage acceptance PASS; ~ combat_demo creates an explicit native-force encounter fixture.";
        panel_.Close();
        sessionMap_.Refresh(Session(), true);
        Rebuild();
    }

    void CheckModifierReadings()
    {
        Require(unifiedSession_ && worldDate_.has_value(), "round7 check requires the historical session");
        std::cout << "ROUND7: real world ready; checking modifier expressions and daily consumers" << std::endl;
        CheckMapInput();
        apps::NativeWorldInspector inspector(Session());
        const auto country = inspector.Country("CHI");
        persistence::RuntimePersistenceService storage;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            const auto result = storage.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
            return bytes;
        };
        const auto restore = [&](const auto& bytes) {
            const auto result = storage.Load(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), result.message);
        };
        const auto advance = [&](std::uint64_t hours) {
            std::uint64_t completed = 0;
            std::string message;
            Require(host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), hours, completed, message)
                && completed == hours, "round7 clock failed: " + message);
        };
        const auto reading = [&](kernel::EntityId entity, const std::string& asset, const std::string& name) {
            const auto result = inspector.DeclaredReading(entity, asset, name);
            Require(result && result.items.size() == 1, "declared query failed: " + name + ": " + result.message);
            const auto* value = std::get_if<double>(&result.items.front().value.data);
            Require(value != nullptr, "declared query is not Decimal: " + name);
            return *value;
        };
        const auto modifier = [&](const std::string& name) { return reading(country, "dillen.country.modifier_readings", name); };
        const auto close = [](double left, double right) { return std::abs(left - right) < 0.011; };
        const auto daily = [&](const std::string& name) {
            const auto* value = inspector.Field(country, "dillen.country.daily", name);
            Require(value && std::holds_alternative<double>(value->data), "daily value missing: " + name);
            return std::get<double>(value->data);
        };
        const auto energy = [&] {
            const auto* value = inspector.Member(inspector.Field(country, "dillen.country.daily", "totals"), "energy");
            Require(value && std::holds_alternative<double>(value->data), "daily energy missing");
            return std::get<double>(value->data);
        };
        const auto baseline = save();
        Require(close(modifier("global_ic"), 0.0) && close(modifier("global_resources"), 0.0)
            && save() == baseline, "historical sample has unexpected modifiers or query mutated authority");
        kernel::EntityId unit;
        double softAttack = 0.0;
        for (const auto force : inspector.Related(country, "dillen.country.force_node"))
        {
            const auto result = inspector.DeclaredReading(force, "dillen.force.combat_readings", "soft_attack");
            if (!result || result.items.size() != 1 || !std::holds_alternative<double>(result.items.front().value.data)) continue;
            unit = force;
            softAttack = std::get<double>(result.items.front().value.data);
            break;
        }
        Require(static_cast<bool>(unit), "no real unit has a readable typed attack definition");
        Require(close(reading(unit, "dillen.force.combat_readings", "supply_satisfaction"), 1.0)
            && close(reading(unit, "dillen.force.combat_readings", "weather_correction"), 0.0), "basic configuration missing");
        advance(24);
        const auto baseIc = daily("ic");
        const auto baseEnergy = energy();
        restore(baseline);
        Require(static_cast<bool>(ApplyCountryEffect("CHI", "add_country_modifier = { name = nationalization_of_private_sector duration = -1 } "
            "add_country_modifier = { name = economic_boost duration = 1 } "
            "add_country_modifier = { name = ManChu_Coal_modifier duration = -1 } "
            "add_country_modifier = { name = revenge duration = -1 }")), "native modifier effects rejected: " + resultText_);
        Require(close(modifier("global_ic"), 0.13) && close(modifier("global_resources"), 0.1)
            && close(reading(unit, "dillen.force.combat_readings", "soft_attack"), softAttack * 1.2),
            "native static modifiers did not reach shared reads");
        const auto modified = save();
        advance(24);
        const auto modifiedIc = daily("ic");
        Require(close(modifier("global_ic"), 0.13) && close(modifiedIc, baseIc * 1.13),
            "expiry boundary or daily IC diverged from Query");
        Require(energy() > baseEnergy, "global_resources did not reach daily province production");
        const auto dayOne = save();
        restore(modified);
        advance(24);
        Require(save() == dayOne, "modifier/economy reload continuation diverged");
        advance(1);
        Require(close(modifier("global_ic"), 0.08), "timed modifier remained effective after expiry");
        const auto expired = save();
        restore(expired);
        Require(close(modifier("global_ic"), 0.08) && save() == expired, "expired query changed after reload");
        Require(static_cast<bool>(ApplyCountryEffect("CHI", "remove_country_modifier = nationalization_of_private_sector")), resultText_);
        Require(close(modifier("global_ic"), 0.0), "removed modifier still contributes");
        restore(baseline);
        Require(save() == baseline, "round7 test did not restore its starting world");
        inspected_ = unit;
        resultText_ = "Round 7 readings PASS; combat state/settlement NOT implemented. ~ modifiers CHI; combat_profile " + std::to_string(unit.value);
        panel_.Close();
        sessionMap_.Refresh(Session(), true);
        Rebuild();
        std::cout << "ROUND7 READINGS PASS: real unit=" << unit.value << " base_ic=" << baseIc << " modified_ic=" << modifiedIc
            << "; shared Query/Effect/daily aggregation, inclusive expiry, removal, byte-identical reload and restoration. Not combat acceptance.\n"
            << inspector.DeclaredReadings(unit, "dillen.force.combat_readings") << std::endl;
    }

    void CheckMilitaryFoundations()
    {
        std::cout << "ROUND6: world ready; checking military state and declared history" << std::endl;
        Require(unifiedSession_ && worldDate_.has_value(), "round6 check requires the historical session");
        CheckMapInput();
        apps::NativeWorldInspector inspector(Session());
        Require(inspector.Text(inspector.Field(inspector.Country("CHI"), "dillen.country.government", "identifier")) == "chinese_warlord",
            "explicit government history was not initialized");
        const auto factions = inspector.Related(inspector.Country("SOV"), "dillen.country.in_faction");
        Require(factions.size() == 1 && inspector.Text(inspector.Field(factions.front(), "dillen.faction.identity", "identifier")) == "comintern",
            "explicit faction history was not initialized");
        persistence::RuntimePersistenceService storage;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            const auto result = storage.Save(Session().Runtime(), bytes);
            Require(static_cast<bool>(result), "round6 save failed: " + result.message);
            return bytes;
        };
        const auto baseline = save();
        std::size_t initialized = 0, explicitStrength = 0, explicitOrganisation = 0, defaults = 0;
        kernel::EntityId sample;
        for (const auto force : inspector.Entities("dillen.force.node"))
        {
            const auto* values = inspector.Field(force, "dillen.force.node", "values");
            const auto* type = inspector.Member(values, "type");
            if (!type) continue;
            const auto* reference = std::get_if<kernel::MechanismReference>(&type->data);
            const auto* definition = reference ? Session().StaticDefinitions().Resolve(*reference) : nullptr;
            Require(definition != nullptr, "initialized force has an unresolved typed definition");
            const auto strength = definition->fields.find("max_strength");
            const auto organisation = definition->fields.find("default_organisation");
            if (strength == definition->fields.end() || organisation == definition->fields.end())
            {
                Require(inspector.Text(inspector.Field(force, "dillen.force.military", "initialized")) == "no", "missing military defaults were fabricated");
                continue;
            }
            const auto* rawStrength = inspector.Member(values, "strength");
            const auto* rawOrganisation = inspector.Member(values, "organisation");
            const auto* actualStrength = inspector.Field(force, "dillen.force.military", "strength");
            const auto* actualOrganisation = inspector.Field(force, "dillen.force.military", "organisation");
            Require(inspector.Text(inspector.Field(force, "dillen.force.military", "initialized")) == "yes"
                && actualStrength && *actualStrength == (rawStrength ? *rawStrength : strength->second)
                && actualOrganisation && *actualOrganisation == (rawOrganisation ? *rawOrganisation : organisation->second),
                "military initialization overwrote explicit history or did not use declared unit defaults");
            ++initialized;
            if (rawStrength) ++explicitStrength; else ++defaults;
            if (rawOrganisation) ++explicitOrganisation;
            if (!sample) sample = force;
        }
        Require(initialized > 0 && explicitStrength > 0 && defaults > 0, "real-world military initialization cases are missing");
        std::cout << "ROUND6: verified " << initialized << " initialized units; checking idempotence and runtime assembly" << std::endl;
        const auto world = inspector.Entities("dillen.world.state");
        Require(world.size() == 1, "world role is ambiguous");
        const auto repeated = ApplyMilitaryCommand("dillen.force.initialization::military", world.front(), {});
        Require(repeated && repeated.effects.commands.empty(), "repeated initializer wrote military state again");
        const auto component = kernel::StableComponentTypeId("dillen.force.military");
        const auto slot = Session().Catalog().ResolveComponentFieldSlot(component, 1, "strength");
        Require(slot.has_value(), "military strength slot is missing");
        kernel::WorldTransaction damage;
        damage.commands.push_back(kernel::WorldCommand::SetComponentField(sample, component, *slot, kernel::MechanismValue(0.25)));
        Require(static_cast<bool>(Session().Runtime().ApplyImmediate(damage, Session().World().Tick())), "explicit damage fixture failed");
        Require(static_cast<bool>(ApplyMilitaryCommand("dillen.force.initialization::military", world.front(), {}))
            && *inspector.Field(sample, "dillen.force.military", "strength") == kernel::MechanismValue(0.25), "initializer healed an existing unit");
        const auto beforeAssembly = inspector.Entities("dillen.force.node").size();
        const auto assembled = ApplyCountryEffect("CHI", "load_oob = 19A.txt");
        Require(static_cast<bool>(assembled), "runtime military assembly failed: " + resultText_);
        std::cout << "ROUND6: runtime assembly initialized; checking reload and hierarchy query" << std::endl;
        Require(inspector.Entities("dillen.force.node").size() > beforeAssembly, "runtime assembly created no nodes");
        for (const auto force : inspector.Related(inspector.Country("CHI"), "dillen.country.force_node"))
            if (inspector.Member(inspector.Field(force, "dillen.force.node", "values"), "type"))
                Require(inspector.Text(inspector.Field(force, "dillen.force.military", "initialized")) == "yes", "runtime typed unit did not initialize in its assembly transaction");
        const auto changed = save();
        Require(static_cast<bool>(storage.Load(Session().Runtime(), changed)) && save() == changed, "military state did not reload byte-identically");
        Require(inspector.MilitaryAudit().errors.empty(), "military initialization broke authority invariants");
        auto treeRoot = sample;
        auto parents = inspector.Related(treeRoot, "dillen.force.parent");
        std::set<kernel::EntityId> ancestry;
        while (!parents.empty())
        {
            Require(parents.size() == 1 && ancestry.insert(treeRoot).second, "invalid hierarchy in graph test");
            treeRoot = parents.front();
            parents = inspector.Related(treeRoot, "dillen.force.parent");
        }
        const auto graphBaseline = save();
        const auto tree = ForceTree(treeRoot);
        Require(tree.status == runtime::SemanticScopeStatus::Ok && tree.values.size() > 1
            && std::any_of(tree.values.begin(), tree.values.end(), [&](const auto& item) { return item.id == sample.value; })
            && save() == graphBaseline, "real force hierarchy query failed or changed the world");
        Require(static_cast<bool>(storage.Load(Session().Runtime(), baseline)) && save() == baseline, "round6 check did not restore the initial world");
        for (const auto* deferred : {"split_troops = 0.3", "form_government_in_exile = yes",
                "create_vassal = JAP", "country_event = 1000140"})
        {
            bool rejected = false;
            try
            {
                rejected = !ApplyCountryEffect("CHI", std::string("dissent = 1 ") + deferred);
                if (rejected) std::cout << "ROUND6 DEFERRED REJECT: " << resultText_ << '\n';
            }
            catch (const std::runtime_error& error)
            {
                rejected = true;
                std::cout << "ROUND6 DEFERRED REJECT: " << error.what() << '\n';
            }
            Require(rejected && save() == baseline,
                "deferred round6 mechanic executed or leaked the preceding dissent change");
        }
        inspected_ = sample;
        sessionMap_.Refresh(Session(), true);
        resultText_ = "Round 6 movement checkpoint: military initialization and graph query PASS. Combat and full diplomacy deferred.";
        Rebuild();
        std::cout << "ROUND6 FOUNDATIONS PASS: initialized=" << initialized << " explicit_strength=" << explicitStrength
            << " explicit_organisation=" << explicitOrganisation << " default_strength=" << defaults
            << "; government/faction history, no healing, runtime assembly and byte-identical reload.\n" << inspector.DescribeForce(sample) << '\n';
        CheckMovement();
    }

    void CheckMilitary()
    {
        Require(unifiedSession_ && worldDate_.has_value(), "military check requires the historical session");
        CheckMapInput();
        apps::NativeWorldInspector inspector(Session());
        const auto audit = inspector.MilitaryAudit();
        const auto unitType = kernel::StableStaticDefinitionTypeId("dillen.unit.definition");
        std::size_t unitDefinitions = 0, typedUnits = 0;
        for (const auto& definition : Session().StaticDefinitions().All()) if (definition.type == unitType) ++unitDefinitions;
        const auto* corrected = Session().StaticDefinitions().Find(unitType, "dillen.unit.alpine_artillery_brigadeb");
        std::cout << "Native unit Definitions=" << unitDefinitions << " corrected=" << (corrected != nullptr) << '\n';
        Require(corrected && corrected->fields.at("soft_attack") == kernel::MechanismValue(2.1) && unitDefinitions == 48,
            "native unit definitions or approved scalar correction did not load");
        for (const auto force : inspector.Entities("dillen.force.node"))
        {
            const auto* value = inspector.Member(inspector.Field(force, "dillen.force.node", "values"), "type");
            const auto* origin = inspector.Member(inspector.Member(inspector.Field(force, "dillen.source.initialization", "history"), "fields"), "type");
            const auto* identity = inspector.Member(origin, "identity");
            if (identity)
            {
                const auto name = kernel::NormalizeMechanismSymbol("dillen.unit." + inspector.Text(identity));
                if (Session().StaticDefinitions().Find(unitType, name)) Require(value != nullptr, "known unit type was mislabeled missing after symbol normalization");
            }
            if (!value) continue;
            const auto* reference = std::get_if<kernel::MechanismReference>(&value->data);
            Require(reference && reference->kind == kernel::MechanismReferenceKind::StaticDefinition
                && reference->type == unitType.value && Session().StaticDefinitions().Resolve(*reference), "unit type is not a resolvable typed Definition reference");
            ++typedUnits;
        }
        Require(typedUnits > 0 && !audit.gaps.empty(), "unit source gaps or typed instances were hidden");
        for (const auto& error : audit.errors) std::cout << "MILITARY ERROR " << error << '\n';
        for (const auto& gap : audit.gaps) std::cout << "MILITARY GAP " << gap << '\n';
        Require(audit.errors.empty(), "initial military world invariants failed");
        persistence::RuntimePersistenceService persistence;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            Require(static_cast<bool>(persistence.Save(Session().Runtime(), bytes)), "military save failed");
            return bytes;
        };
        const auto baseline = save();
        const auto restore = [&](const std::vector<std::uint8_t>& bytes) {
            Require(static_cast<bool>(persistence.Load(Session().Runtime(), bytes)) && save() == bytes, "military reload not byte-stable");
        };
        const auto apply = [&](const std::string& name, kernel::EntityId subject, const std::vector<kernel::EntityId>& roles, bool expected = true) {
            const auto before = save();
            const auto result = ApplyMilitaryCommand(name, subject, roles);
            Require(static_cast<bool>(result) == expected, resultText_);
            Require(expected || before == save(), "rejected military command mutated authority");
        };
        const auto china = inspector.Country("CHI"), japan = inspector.Country("JAP");
        kernel::EntityId child, parent, foreignParent;
        for (const auto node : inspector.Related(china, "dillen.country.force_node"))
        {
            const auto kind = inspector.Text(inspector.Field(node, "dillen.force.node", "kind"));
            if (kind == "division" && !child) child = node;
            if (kind == "theatre" && !parent) parent = node;
        }
        for (const auto node : inspector.Related(japan, "dillen.country.force_node"))
            if (inspector.Text(inspector.Field(node, "dillen.force.node", "kind")) == "theatre") { foreignParent = node; break; }
        Require(child && parent && foreignParent, "real OOB hierarchy candidates missing");
        const auto values = *inspector.Field(child, "dillen.force.node", "values");
        const auto location = inspector.Related(child, "dillen.force.location");
        apply("dillen.force.commands::reparent", child, {china, parent});
        Require(inspector.Related(child, "dillen.force.parent") == std::vector<kernel::EntityId>{parent}
            && *inspector.Field(child, "dillen.force.node", "values") == values
            && inspector.Related(child, "dillen.force.location") == location, "reparent changed values or location");
        apply("dillen.force.commands::reparent", child, {china, parent});
        apply("dillen.force.commands::reparent", child, {china, foreignParent}, false);
        apply("dillen.force.commands::reparent", child, {china, child}, false);
        apply("dillen.force.commands::reparent", parent, {china, child}, false);
        for (const auto node : inspector.Related(china, "dillen.country.force_node"))
            if (inspector.Text(inspector.Field(node, "dillen.force.node", "kind")) == "regiment")
            {
                apply("dillen.force.commands::reparent", node, {china, parent}, false);
                break;
            }
        const auto moved = save();
        restore(moved);
        Require(inspector.MilitaryAudit().errors.empty(), "reparent broke hierarchy invariants");
        restore(baseline);
        const auto war = inspector.MilitaryEntity("dillen.war", "SinoJapaneseWar");
        const auto secondWar = inspector.MilitaryEntity("dillen.war", "Chinesecivilwar");
        const auto communist = inspector.Country("CHC");
        Require(war && secondWar && inspector.WarActive(war) && inspector.WarActive(secondWar), "dated real wars were not mounted");
        const auto* history = inspector.Field(secondWar, "dillen.source.initialization", "history");
        const auto* fields = inspector.Member(history, "fields");
        Require(inspector.Text(inspector.Member(inspector.Member(fields, "1949.9"), "status")) == "invalid_date"
            && inspector.Text(inspector.Member(inspector.Member(fields, "1950.5"), "status")) == "invalid_date", "invalid war dates lost explicit provenance");
        const auto entities = Session().World().Entities().All().size();
        apply("dillen.war.commands::join_attacker", war, {china});
        apply("dillen.war.commands::join_attacker", war, {china});
        apply("dillen.war.commands::join_defender", war, {china}, false);
        for (const auto country : inspector.Entities("dillen.country"))
            if (inspector.Text(inspector.Field(country, "dillen.country.lifecycle", "active")) == "no")
            {
                apply("dillen.war.commands::join_attacker", war, {country}, false);
                break;
            }
        apply("dillen.war.commands::leave", war, {china});
        Require(inspector.Related(war, "dillen.war.attacker").size() == 3, "join/leave did not restore real attackers");
        const auto owned = inspector.Related(communist, "dillen.country.owns_region");
        Require(!owned.empty(), "real war defender has no test territory");
        const auto province = owned.front();
        const auto cores = inspector.Related(province, "dillen.country.core_on_region", true);
        Require(static_cast<bool>(ApplyCountryEffect("CHI", inspector.Name(province) + " = { change_controller = JAP }")), "cannot stage explicit control effect");
        apply("dillen.war.commands::join_attacker", secondWar, {japan});
        apply("dillen.war.commands::peace", war, {{}});
        Require(!inspector.WarActive(war) && inspector.Related(war, "dillen.war.attacker").empty()
            && inspector.Related(war, "dillen.war.defender").empty()
            && inspector.Related(province, "dillen.country.controls_region", true) == std::vector<kernel::EntityId>{japan},
            "peace removed occupation still justified by another active war");
        apply("dillen.war.commands::peace", secondWar, {{}});
        Require(inspector.Related(province, "dillen.country.controls_region", true) == std::vector<kernel::EntityId>{communist}
            && inspector.Related(province, "dillen.country.owns_region", true) == std::vector<kernel::EntityId>{communist}
            && inspector.Related(province, "dillen.country.core_on_region", true) == cores
            && Session().World().Entities().All().size() == entities, "peace cleanup changed ownership/core or destroyed stable identities");
        apply("dillen.war.commands::join_attacker", war, {china}, false);
        apply("dillen.war.commands::peace", war, {{}}, false);
        const auto ended = save();
        restore(ended);
        Require(!inspector.WarActive(war) && inspector.MilitaryAudit().errors.empty() && inspector.Audit().errors.empty(), "peace reload invariants failed");
        restore(baseline);
        sessionMap_.Refresh(Session(), true);
        ToggleConsole();
        ConsoleText("war SinoJapaneseWar");
        ConsoleKey(SDLK_RETURN);
        ConsoleKey(SDLK_ESCAPE);
        Require(inspected_ == war, "console war query did not reach the shared inspector");
        std::cout << "ROUND3 PASS: typed units, land hierarchy commands, rollback, existing-war join/leave, opposite-side rejection, "
            << "peace with multi-war occupation protection, stable war identities, byte-identical reload.\n"
            << "force_nodes=" << inspector.Entities("dillen.force.node").size() << " wars=" << inspector.Entities("dillen.war").size()
            << " unit_definitions=" << unitDefinitions << " typed_units=" << typedUnits << " unresolved_unit_types=" << audit.gaps.size() << '\n'
            << "reparent sample: " << child.value << " -> " << parent.value << " actor=CHI\n"
            << inspector.DescribeWar(war) << '\n' << inspector.DescribeForce(child) << '\n';
        resultText_ = "ROUND 3 PASS: hierarchy, war participation, peace cleanup, save/reload. Initial world restored.";
        Rebuild();
    }

    void CheckRuntimeAssemblies()
    {
        std::cout << "ROUND5 ASSEMBLY: checking native graph and transaction path" << std::endl;
        apps::NativeWorldInspector inspector(Session());
        persistence::RuntimePersistenceService storage;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            Require(static_cast<bool>(storage.Save(Session().Runtime(), bytes)), "runtime assembly save failed");
            return bytes;
        };
        const auto baseline = save();
        const auto country = inspector.Country("CHI");
        const auto japan = inspector.Country("JAP");
        for (const auto* deferred : {"split_troops = 0.3", "form_government_in_exile = yes",
                "create_vassal = JAP", "country_event = 1000140"})
        {
            bool rejected = false;
            try
            {
                rejected = !ApplyCountryEffect("CHI", std::string("dissent = 1 ") + deferred);
                if (rejected) std::cout << "DEFERRED REJECT: " << resultText_ << '\n';
            }
            catch (const std::runtime_error& error)
            {
                rejected = true;
                std::cout << "DEFERRED REJECT: " << error.what() << '\n';
            }
            Require(rejected && save() == baseline,
                "deferred mechanic was accepted or partially committed the preceding effect");
        }
        std::cout << "ROUND5 BOUNDARY PASS: deferred mechanics and unfrozen conquer call reject without partial writes" << std::endl;
        const auto* manpower = inspector.Member(inspector.Field(country, "dillen.country.stockpiles", "amounts"), "manpower");
        const auto* dissent = inspector.Field(country, "dillen.country.sentiment", "dissent");
        Require(manpower && *manpower == kernel::MechanismValue(0.0)
            && dissent && *dissent == kernel::MechanismValue(0.0), "declared manpower/dissent defaults were not initialized");
        Require(!inspector.Member(inspector.Field(country, "dillen.country.stockpiles", "amounts"), "money"),
            "unapproved missing resource was assigned an implicit default");
        Require(static_cast<bool>(ApplyCountryEffect("CHI", "dissent = -5")), resultText_);
        Require(*inspector.Field(country, "dillen.country.sentiment", "dissent") == kernel::MechanismValue(-5.0),
            "dissent did not use the declared initial state or was implicitly clamped");
        const auto changedDissent = save();
        Require(!ApplyCountryEffect("CHI", "dissent = 2 999999 = { add_core = CHI }") && save() == changedDissent
            && static_cast<bool>(storage.Load(Session().Runtime(), changedDissent)) && save() == changedDissent
            && static_cast<bool>(storage.Load(Session().Runtime(), baseline)) && save() == baseline,
            "dissent default/effect state failed rollback or reload");
        std::cout << "ROUND5 STATE PASS: declared manpower/dissent defaults, signed dissent, rollback/reload; other resources remain missing" << std::endl;
        const auto stream = kernel::StableRngStreamId("dillen.events.effects");
        const auto* initializedStream = Session().Runtime().RngSnapshot().Find(stream);
        Require(initializedStream && initializedStream->seed == 0 && initializedStream->drawCount == 0,
            "native world did not create the content-declared random stream exactly once");
        const std::string randomEffect = "random_list = { 1 = { neutrality = 1 } 3 = { neutrality = 2 } }";
        Require(!ApplyCountryEffect("CHI", randomEffect + " 999999 = { add_core = CHI }") && save() == baseline,
            "failed native random effect retained a draw or state mutation");
        Require(static_cast<bool>(ApplyCountryEffect("CHI", randomEffect)), resultText_);
        const auto sampled = save();
        const auto firstDraws = Session().Runtime().RngSnapshot().Find(stream)->drawCount;
        Require(firstDraws > 0, "native random selection did not consume its persistent stream");
        Require(static_cast<bool>(ApplyCountryEffect("CHI", randomEffect)), resultText_);
        const auto sampledContinuation = save();
        Require(Session().Runtime().RngSnapshot().Find(stream)->drawCount > firstDraws
            && static_cast<bool>(storage.Load(Session().Runtime(), sampled))
            && static_cast<bool>(ApplyCountryEffect("CHI", randomEffect)) && save() == sampledContinuation,
            "native random continuation diverged or reset its seed after reload");
        Require(static_cast<bool>(storage.Load(Session().Runtime(), baseline)) && save() == baseline,
            "native random check did not restore the initial world");
        std::cout << "ROUND5 RNG PASS: declared initialization, native weighted effect, rollback and identical reload continuation" << std::endl;
        const auto warsBefore = inspector.Related(country, "dillen.war.attacker", true);
        std::cout << "ROUND5 DIPLOMACY: dynamic war, separate peace and alliance transactions" << std::endl;
        Require(static_cast<bool>(ApplyCountryEffect("CHI", "war = { target = JAP attacker_goal = { casus_belli = conquer } }")), resultText_);
        const auto warsAfter = inspector.Related(country, "dillen.war.attacker", true);
        Require(warsAfter.size() == warsBefore.size() + 1, "declaration did not create a distinct war");
        const auto createdWar = *std::find_if(warsAfter.begin(), warsAfter.end(), [&](auto war) {
            return std::find(warsBefore.begin(), warsBefore.end(), war) == warsBefore.end();
        });
        Require(inspector.Related(createdWar, "dillen.war.defender") == std::vector<kernel::EntityId>{japan}
            && inspector.WarActive(createdWar), "new war has incorrect participants");
        const auto atWar = save();
        Require(!ApplyCountryEffect("CHI", "war = { target = CHI attacker_goal = { casus_belli = conquer } }") && save() == atWar,
            "self war was accepted or changed the allocation sequence");
        Require(!ApplyCountryEffect("CHI", "war = { target = TIB attacker_goal = { casus_belli = conquer } } 999999 = { add_core = CHI }")
            && save() == atWar, "failed parent transaction retained a new war or allocation sequence");
        Require(!ApplyCountryEffect("CHI", "war = { target = JAP attacker_goal = { casus_belli = conquer } }") && save() == atWar,
            "duplicate opposing war was accepted or allocated an identity");
        Require(static_cast<bool>(ApplyCountryEffect("CHI", "end_war = JAP")), resultText_);
        Require(inspector.Related(country, "dillen.war.attacker", true).size() == warsAfter.size()
            && inspector.Related(createdWar, "dillen.war.defender").empty() && !inspector.WarActive(createdWar),
            "separate peace incorrectly removed the caller rather than the named country");
        Require(static_cast<bool>(storage.Load(Session().Runtime(), atWar)) && save() == atWar,
            "dynamic war did not survive reload");
        Require(static_cast<bool>(storage.Load(Session().Runtime(), baseline)), "war check baseline restore failed");
        Require(static_cast<bool>(ApplyCountryEffect("CHI", "create_alliance = JAP")), resultText_);
        Require(inspector.Related(country, "dillen.diplomacy.alliance").size() == 1
            && inspector.Related(japan, "dillen.diplomacy.alliance").size() == 1, "alliance was not symmetric");
        Require(static_cast<bool>(ApplyCountryEffect("CHI", "create_alliance = JAP leave_alliance = JAP")), resultText_);
        Require(inspector.Related(country, "dillen.diplomacy.alliance").empty()
            && inspector.Related(japan, "dillen.diplomacy.alliance").empty(), "alliance removal left a reverse edge");
        Require(static_cast<bool>(storage.Load(Session().Runtime(), baseline)) && save() == baseline,
            "diplomacy checks did not restore their baseline");
        std::cout << "ROUND5 DIPLOMACY PASS: dynamic war, self/duplicate rejection, separate peace, symmetric alliance, rollback and reload" << std::endl;
        for (const auto& tag : {std::string("CHC"), std::string("CHI")})
        {
            std::cout << "ROUND5 ASSEMBLY: war query " << tag << std::endl;
            const auto transaction = CompileCountryEffect("set_country_flag = untouched", "war_with = JAP");
            runtime::AlgorithmExecutionBudget budget(Policy());
            runtime::SemanticQueryContext context{Session().Runtime().Query(), Session().Runtime().Snapshot(), Session().Catalog(), budget};
            context.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                kernel::StableEntityTypeId("dillen.country").value, inspector.Country(tag).value, {}};
            const auto outcome = runtime::EvaluateSemanticPredicate(transaction.Precondition(), context).outcome;
            Require(outcome == (tag == "CHC" ? kernel::AlgorithmSemanticPredicateOutcome::Match
                : kernel::AlgorithmSemanticPredicateOutcome::NoMatch), "war_with did not query the actual dated opposing war sides");
        }
        Require(save() == baseline, "war condition query changed the authoritative world");
        const auto initial = inspector.Related(country, "dillen.country.force_node").size();
        std::cout << "ROUND5 ASSEMBLY: first OOB transaction" << std::endl;
        Require(static_cast<bool>(ApplyCountryEffect("CHI", "load_oob = 19A.txt")), resultText_);
        const auto first = inspector.Related(country, "dillen.country.force_node");
        Require(first.size() == initial + 12, "runtime OOB did not instantiate the complete source hierarchy");
        std::cout << "ROUND5 ASSEMBLY: repeated OOB transaction" << std::endl;
        Require(static_cast<bool>(ApplyCountryEffect("CHI", "load_oob = 19A.txt")), resultText_);
        Require(inspector.Related(country, "dillen.country.force_node").size() == initial + 24,
            "repeated load_oob reused prior runtime identities");
        const auto loaded = save();
        const auto matchingBrigades = [&](const std::string& name) {
            std::vector<kernel::EntityId> matches;
            for (const auto node : inspector.Related(country, "dillen.country.force_node"))
                if (inspector.Text(inspector.Field(node, "dillen.force.node", "kind")) == "regiment"
                    && inspector.Text(inspector.Member(inspector.Field(node, "dillen.force.node", "values"), "name")) == name)
                    matches.push_back(node);
            return matches;
        };
        std::string brigadeName;
        for (const auto node : first)
            if (inspector.Text(inspector.Field(node, "dillen.force.node", "kind")) == "regiment")
            {
                const auto* name = inspector.Member(inspector.Field(node, "dillen.force.node", "values"), "name");
                if (name && matchingBrigades(inspector.Text(name)).size() >= 2)
                {
                    brigadeName = inspector.Text(name);
                    break;
                }
            }
        Require(!brigadeName.empty(), "real repeated OOB has no named brigade sample");
        std::ostringstream removal;
        removal << "remove_brigade = " << std::quoted(brigadeName);
        const auto matchingBefore = matchingBrigades(brigadeName);
        Require(!ApplyCountryEffect("CHI", removal.str() + " 999999 = { add_core = CHI }") && save() == loaded,
            "failed transaction retained a removed brigade");
        Require(static_cast<bool>(ApplyCountryEffect("CHI", removal.str())), resultText_);
        const auto matchingAfter = matchingBrigades(brigadeName);
        Require(matchingAfter.size() + 1 == matchingBefore.size()
            && std::find(matchingAfter.begin(), matchingAfter.end(), matchingBefore.front()) == matchingAfter.end()
            && inspector.MilitaryAudit().errors.empty(), "named removal did not remove exactly the first matching brigade");
        const auto removed = save();
        Require(static_cast<bool>(storage.Load(Session().Runtime(), removed)) && save() == removed,
            "removed brigade graph did not survive reload");
        std::cout << "ROUND5 REMOVAL PASS: named brigade, duplicate-name first match, atomic rollback and reload" << std::endl;
        Require(static_cast<bool>(storage.Load(Session().Runtime(), loaded)) && save() == loaded,
            "runtime assembly graph or allocation sequence was not persisted");
        Require(static_cast<bool>(ApplyCountryEffect("CHI", "load_oob = 19A.txt")), resultText_);
        const auto continued = save();
        Require(static_cast<bool>(storage.Load(Session().Runtime(), loaded))
            && static_cast<bool>(ApplyCountryEffect("CHI", "load_oob = 19A.txt")) && save() == continued,
            "runtime assembly identity sequence diverged after reload");
        Require(!ApplyCountryEffect("CHI", "load_oob = 19A.txt 999999 = { add_core = CHI }")
            && save() == continued, "failed parent transaction retained OOB nodes or counter changes");
        for (const auto* source : {"absent.txt", "../countries/CHI.txt", "CHC_Soviet_Support.txt"})
        {
            bool rejected = false;
            try { CompileCountryEffect(std::string("load_oob = ") + source); }
            catch (const std::runtime_error& error) { rejected = true; std::cout << "ASSEMBLY REJECT: " << error.what() << '\n'; }
            Require(rejected && save() == continued, "missing, escaping or unbound assembly source was accepted");
        }
        Require(inspector.MilitaryAudit().errors.empty(), "runtime OOB broke military graph invariants");
        const auto province = inspector.Province("9143");
        const auto* levels = inspector.Field(province, "dillen.map.buildings", "levels");
        const auto* industry = inspector.Member(levels, "industry");
        Require(industry && std::holds_alternative<std::int64_t>(industry->data), "industrial sample has no declared level");
        const auto initialIndustry = std::get<std::int64_t>(industry->data);
        Require(static_cast<bool>(ApplyCountryEffect("CHI", "9143 = { industry = 1 }")), resultText_);
        Require(inspector.Text(inspector.Member(inspector.Field(province, "dillen.map.buildings", "levels"), "industry"))
            == std::to_string(initialIndustry + 1), "industry did not increment the actual province level");
        Require(!ApplyCountryEffect("CHI", "9143 = { industry = 1 } 999999 = { add_core = CHI }")
            && inspector.Text(inspector.Member(inspector.Field(province, "dillen.map.buildings", "levels"), "industry"))
                == std::to_string(initialIndustry + 1), "failed transaction retained industrial changes");
        std::cout << "ROUND5 INDUSTRY PASS: actual province level increment and atomic failure" << std::endl;
        Require(static_cast<bool>(storage.Load(Session().Runtime(), baseline)) && save() == baseline,
            "runtime OOB test did not restore the authoritative world");
        std::cout << "ROUND5 ASSEMBLY PASS: real 19A hierarchy (12 nodes per call), unique repeat identities, "
            << "atomic rollback, strict unsupported-source refusal and byte-identical reload continuation.\n";
        resultText_ = "ROUND 5 CHECKPOINT: transactions and assembly verified; gameplay deferred to rounds 6-10.";
        Rebuild();
    }

    void ShowMilitarySample()
    {
        apps::NativeWorldInspector inspector(Session());
        for (const auto force : inspector.Related(inspector.Country(initialSubject_), "dillen.country.force_node"))
            if (inspector.Text(inspector.Field(force, "dillen.force.node", "kind")) == "regiment")
            {
                inspected_ = force;
                panel_.Close();
                Rebuild();
                return;
            }
    }

    void CheckLifecycle()
    {
        Require(unifiedSession_ && worldDate_.has_value(), "lifecycle check requires the historical session");
        CheckMapInput();
        apps::NativeWorldInspector inspector(Session());
        const auto audit = inspector.Audit();
        std::cout << audit.Summary() << '\n';
        for (const auto& gap : audit.gaps) std::cout << "INITIAL GAP " << gap << '\n';
        Require(audit.errors.empty(), "initial country/province invariants failed");
        persistence::RuntimePersistenceService persistence;
        const auto save = [&] {
            std::vector<std::uint8_t> bytes;
            Require(static_cast<bool>(persistence.Save(Session().Runtime(), bytes)), "lifecycle save failed");
            return bytes;
        };
        const auto baseline = save();
        const auto entityCount = Session().World().Entities().All().size();
        const auto country = inspector.Country("CHI");
        const auto other = inspector.Country("JAP");
        const auto owned = inspector.Related(country, "dillen.country.owns_region");
        Require(country && other && !owned.empty() && inspector.Country("chi") == country, "real country identity lookup failed");
        const auto province = owned.front();
        const auto provinceId = inspector.Name(province);
        const auto originalCores = inspector.Related(province, "dillen.country.core_on_region", true);
        Require(inspector.Province(provinceId) == province && inspector.Origin(province, "owner").find("missing") == std::string::npos,
            "province identity or initialization source is unavailable");
        const auto apply = [&](const std::string& tag, const std::string& body, bool expected = true, const std::string& condition = "") {
            const auto before = save();
            const auto result = ApplyCountryEffect(tag, body, condition);
            Require(static_cast<bool>(result) == expected, "lifecycle effect unexpected result: " + body + " / " + result.effects.message);
            Require(expected || save() == before, "rejected lifecycle transaction wrote partial state");
            Require(inspector.Audit().errors.empty(), "lifecycle effect broke a world invariant: " + body);
        };
        const auto single = [&](kernel::EntityId entity, const std::string& relation, kernel::EntityId target, bool incoming = false) {
            return inspector.Related(entity, relation, incoming) == std::vector<kernel::EntityId>{target};
        };
        ToggleConsole();
        ConsoleText("province " + provinceId);
        ConsoleKey(SDLK_RETURN);
        Require(inspected_ == province, "console province query did not bind the authoritative entity");
        ConsoleText("effect CHI " + provinceId + " = { change_controller = JAP }");
        ConsoleKey(SDLK_RETURN);
        ConsoleKey(SDLK_ESCAPE);
        Require(single(province, "dillen.country.controls_region", other, true), "console did not submit the declared country effect");
        apply("CHI", provinceId + " = { change_controller = JAP }");
        Require(single(province, "dillen.country.owns_region", country, true)
            && single(province, "dillen.country.controls_region", other, true)
            && originalCores == inspector.Related(province, "dillen.country.core_on_region", true)
            && inspector.Related(country, "dillen.country.owns_region") == owned,
            "control-only transfer changed owner/core or duplicated control");
        apply("CHI", "capital = " + provinceId);
        apply("CHI", "capital = " + provinceId, true, "capital = " + provinceId);
        Require(single(country, "dillen.country.capital_region", province), "capital replacement did not remain single-valued");
        apply("CHI", "capital = " + provinceId, false, "capital = 2147483647");
        apply("CHI", provinceId + " = { add_core = JAP add_core = JAP }");
        auto cores = inspector.Related(province, "dillen.country.core_on_region", true);
        Require(std::count(cores.begin(), cores.end(), other) == 1, "add_core was not idempotent");
        apply("CHI", provinceId + " = { remove_core = JAP remove_core = JAP }");
        cores = inspector.Related(province, "dillen.country.core_on_region", true);
        Require(std::find(cores.begin(), cores.end(), other) == cores.end(), "remove_core did not remove its relation");
        apply("CHI", provinceId + " = { add_core = JAP } capital = 2147483647", false);
        apply("CHI", provinceId + " = { add_core = JAP change_controller = ZZZ }", false);
        kernel::EntityId smallCountry, lastProvince;
        for (const auto candidate : inspector.Entities("dillen.country"))
        {
            const auto territories = inspector.Related(candidate, "dillen.country.owns_region");
            if (candidate != country && candidate != other && territories.size() == 1
                && apps::NativeWorldInspector::Text(inspector.Field(candidate, "dillen.country.lifecycle", "government_in_exile")) == "no")
            {
                smallCountry = candidate;
                lastProvince = territories.front();
                break;
            }
        }
        Require(static_cast<bool>(smallCountry), "real history has no single-territory lifecycle test candidate");
        const auto smallTag = inspector.Name(smallCountry);
        const auto lastId = inspector.Name(lastProvince);
        const auto lastCores = inspector.Related(lastProvince, "dillen.country.core_on_region", true);
        apply("CHI", lastId + " = { secede_province = CHI }");
        Require(single(lastProvince, "dillen.country.owns_region", country, true)
            && single(lastProvince, "dillen.country.controls_region", country, true)
            && inspector.Country(smallTag) == smallCountry
            && apps::NativeWorldInspector::Text(inspector.Field(smallCountry, "dillen.country.lifecycle", "active")) == "no"
            && inspector.Related(lastProvince, "dillen.country.core_on_region", true) == lastCores,
            "last-territory transfer broke identity, core, control or inactive state");
        apply(smallTag, "capital = " + lastId, false);
        apply("CHI", "capital = " + provinceId, false, smallTag + " = { tag = " + smallTag + " }");
        const auto changed = save();
        const auto inactiveDescription = inspector.Describe(smallCountry);
        apply("CHI", lastId + " = { secede_province = " + smallTag + " }");
        Require(inspector.Country(smallTag) == smallCountry && single(lastProvince, "dillen.country.owns_region", smallCountry, true)
            && single(lastProvince, "dillen.country.controls_region", smallCountry, true)
            && apps::NativeWorldInspector::Text(inspector.Field(smallCountry, "dillen.country.lifecycle", "active")) == "yes"
            && Session().World().Entities().All().size() == entityCount, "regaining territory did not revive the same country entity");
        Require(static_cast<bool>(persistence.Load(Session().Runtime(), changed)), "cannot reload changed lifecycle world");
        sessionMap_.Refresh(Session(), true);
        Rebuild();
        Require(save() == changed && inspector.Describe(smallCountry) == inactiveDescription
            && single(province, "dillen.country.controls_region", other, true) && inspector.Audit().errors.empty(),
            "save reload changed lifecycle query results");
        const auto& mapped = sessionMap_.View().World();
        Require(mapped.Stamp().revision == Session().World().Revision()
            && mapped.Relations().Incoming(kernel::StableRelationTypeId("dillen.country.controls_region"), province).size() == 1,
            "map did not observe the reloaded authority");
        Require(static_cast<bool>(persistence.Load(Session().Runtime(), baseline)), "cannot restore lifecycle baseline");
        sessionMap_.Refresh(Session(), true);
        inspected_ = province;
        Open("1001", initialSubject_);
        Rebuild();
        Require(save() == baseline, "lifecycle acceptance left mutations in the displayed initial world");
        std::cout << "ROUND2 PASS: identity/source lookup, independent control, single capital and predicate, idempotent cores, atomic rejection, "
            << "last-territory inactive gate and revival, same entities, byte-identical save/reload, map query refresh.\n"
            << "Lifecycle sample: " << smallTag << " province=" << lastId << "; control/capital sample=" << provinceId << '\n'
            << inspector.Describe(country) << '\n' << inspector.Describe(province) << '\n';
        resultText_ = "ROUND 2 PASS: lifecycle, atomic rollback, save/reload. Initial world restored.";
        Rebuild();
    }

    void CheckMapInput()
    {
        panel_.Close();
        Rebuild();
        const auto revision = Session().World().Revision();
        const auto camera = sessionMap_.Camera();
        Require(BeginMapDrag(700, 350), "exposed map did not receive drag input");
        Move(760, 370);
        EndMapDrag();
        Require(sessionMap_.Camera().lookAtU != camera.lookAtU, "drag did not orbit the globe");
        const auto rotated = sessionMap_.Camera();
        Require(!BeginMapDrag(1300, 642), "GUI allowed a map drag through its controls");
        Scroll(1300, 642, -40);
        Require(sessionMap_.Camera().distance == rotated.distance && sessionMap_.Camera().bend == rotated.bend,
            "GUI wheel input leaked into map zoom");
        Scroll(700, 350, -40);
        Require(sessionMap_.Camera().distance != rotated.distance || sessionMap_.Camera().bend != rotated.bend,
            "map wheel did not reach the existing camera controller");
        ToggleConsole();
        Require(!BeginMapDrag(700, 350), "console allowed map input through it");
        ToggleConsole();
        sessionMap_.ResetCamera();
        if (sessionMap_.IsOpen())
        {
            Draw(frameWidth, frameHeight);
            Require(sessionMap_.Pick(800, 450) != 0, "globe picking did not resolve its authoritative index");
            Press(800, 450);
            Release(800, 450);
            Require(resultText_.find("Map source_id=") == 0, "map click was not routed to authoritative selection");
        }
        Open("1001", initialSubject_);
        Require(!BeginMapDrag(500, 350) && Session().World().Revision() == revision,
            "native panel did not block map input or camera input modified world state");
    }

    kernel::AlgorithmSemanticContextTransaction CompileCountryEffect(const std::string& effect, const std::string& condition = "",
        const std::string& subjectType = "dillen.country", const std::string& operatorBinding = "",
        const std::vector<parser::NativeInteractionLayout::ContextRole>& extraRoles = {})
    {
        auto original = std::find_if(Session().NativeSources().begin(), Session().NativeSources().end(), [](const auto& document) {
            return document->bindingName == "game.production";
        });
        if (original == Session().NativeSources().end())
            original = std::find_if(Session().NativeSources().begin(), Session().NativeSources().end(), [](const auto& document) {
                return document->bindingName == "game.events.rhineland";
            });
        Require(original != Session().NativeSources().end(), "historical country operator declarations are not mounted");
        parser::NativeSourceBinding binding;
        binding.name = "debug.country.lifecycle";
        binding.pattern = "debug/country_effect.txt";
        binding.contentType = "game.event_text";
        binding.interactions = {(*original)->interactions.front().layout};
        binding.interactions.front().subjectEntityType = subjectType;
        if (subjectType != (*original)->interactions.front().layout.subjectEntityType)
        {
            binding.interactions.front().subjectGuardComponent.clear();
            binding.interactions.front().subjectGuardField.clear();
        }
        binding.operators = (*original)->Operators();
        if (!operatorBinding.empty())
        {
            const auto library = std::find_if(Session().NativeSources().begin(), Session().NativeSources().end(), [&](const auto& document) {
                return document->bindingName == operatorBinding;
            });
            if (library != Session().NativeSources().end()) binding.operators = (*library)->Operators();
            else
            {
                std::shared_ptr<const parser::NativeOperatorLibraries> libraries;
                for (const auto& declaration : binding.operators)
                    if (declaration.effectLibraries && declaration.effectLibraries->declarations.count(operatorBinding))
                    {
                        libraries = declaration.effectLibraries;
                        break;
                    }
                Require(libraries != nullptr, "command operator library is not declared: " + operatorBinding);
                binding.operators = libraries->declarations.at(operatorBinding);
                for (auto& declaration : binding.operators) declaration.effectLibraries = libraries;
            }
        }
        binding.interactions.front().contextRoles.insert(binding.interactions.front().contextRoles.end(), extraRoles.begin(), extraRoles.end());
        parser::TemplateRegistry templates;
        parser::ParserRegistry parsers;
        parser::DiagnosticBag diagnostics;
        Require(parser::RegisterNativeSourceBindings({binding}, templates, parsers, diagnostics), "country command frontend unavailable");
        const auto guard = condition.empty() ? std::string("is_triggered_only = yes") : "trigger = { " + condition + " }";
        parser::SourceBuffer source(0x7ffffffe, binding.pattern, binding.pattern,
            "country_event = { id = country_debug " + guard
                + " option = { option_id = apply name = DEBUG " + effect + " } }");
        parser::ParseArtifact artifact;
        Require(parsers.All().front().parseSource(source, diagnostics, artifact), "country command syntax rejected");
        const auto* document = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
        std::vector<authoring::BoundNativeInteraction> bound;
        kernel::AlgorithmSemanticContextTransaction transaction;
        authoring::NativeAssemblyBindingContext assemblies;
        assemblies.catalog = &Session().Catalog();
        for (const auto& native : Session().NativeSources())
            if (native->assemblyLayout) assemblies.sources.push_back(native.get());
        const bool accepted = document && authoring::BindNativeSourceDocument(**document, bound, diagnostics, &Session().StaticDefinitions(), &assemblies)
            && bound.size() == 1 && authoring::ResolveNativeInteractionTransaction(bound.front(), "apply", Session().Catalog(), transaction, diagnostics);
        std::string message;
        for (const auto& diagnostic : diagnostics.All()) message += parser::FormatDiagnostic(diagnostic) + '\n';
        Require(accepted, "country command binding rejected: " + message);
        return transaction;
    }

    runtime::SemanticTransactionResult ApplyCountryEffect(const std::string& tag, const std::string& effect,
        const std::string& condition = "", std::optional<kernel::AlgorithmExecutionPolicy> executionPolicy = std::nullopt)
    {
        Require(unifiedSession_ && !Loading(), "country commands require a ready historical session");
        const auto country = apps::NativeWorldInspector(Session()).Country(tag);
        Require(static_cast<bool>(country), "country identity is absent or ambiguous: " + tag);
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, country.value, {}};
        const auto transaction = CompileCountryEffect(effect, condition);
        for (const auto& role : transaction.effects.subject.roles)
        {
            if (role.schema.name == "world")
                arguments.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
                    kernel::StableEntityTypeId("dillen.world.state").value, apps::NativeWorldClockBinding().entity.value}});
            else arguments.roles.push_back(std::nullopt);
        }
        const auto policy = executionPolicy.value_or(Policy());
        const auto result = Session().Runtime().ApplySemanticTransaction(transaction, arguments,
            Session().World().Tick(), policy);
        resultText_ = result ? "Country effect committed atomically: " + effect : "Country effect rejected: "
            + (result.effects.message.empty() ? result.precondition.message : result.effects.message);
        if (!result)
        {
            const auto& span = result.effects.message.empty() ? result.precondition.sourceSpan : result.effects.sourceSpan;
            const auto* sourceDocument = Session().AuthoringSourceMap().FindDocument(span.begin.source);
            resultText_ += " [source=" + (sourceDocument ? sourceDocument->canonicalPath : std::to_string(span.begin.source)) + ":"
                + std::to_string(span.begin.line) + ":" + std::to_string(span.begin.column)
                + ", instructions=" + std::to_string(result.budget.instructionsConsumed)
                + ", budget=" + std::to_string(policy.instructionBudget) + "]";
        }
        if (panel_.Data().ResolveBool("event.open")) panel_.Refresh(Session().Runtime(), Policy());
        Rebuild();
        return result;
    }

    void Resume(std::uint64_t sequence)
    {
        runtime::PendingContextCall call;
        Require(Session().Runtime().FindContextCall(sequence, call) && call.arguments.subject
            && call.arguments.subject->kind == kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            "pending call does not identify a native entity subject");
        Require(call.dueTick <= Session().World().Tick(), "pending call is not due");
        for (const auto& document : nativeDocuments_)
            for (const auto& interaction : document->interactions)
                if (!interaction.layout.identityNamespace.empty() && kernel::StableContextProgramId(
                        interaction.layout.identityNamespace + "::" + interaction.identity) == call.program)
                {
                    Open(interaction.identity, EntityTag(kernel::EntityId{call.arguments.subject->id}), {},
                        interaction.layout.identityNamespace == "dillen.decisions", false, sequence);
                    return;
                }
        throw std::runtime_error("pending call has no loaded native presentation document");
    }

    void Open(const std::string& identity, const std::string& subjectTag = {}, const std::string& playerTag = {}, bool direct = false,
        bool request = false, std::uint64_t contextCallSequence = 0)
    {
        std::vector<std::pair<std::shared_ptr<const parser::NativeSourceDocument>, std::size_t>> matches;
        for (const auto& document : nativeDocuments_)
            for (std::size_t index = 0; index < document->interactions.size(); ++index)
                if (document->interactions[index].identity == identity
                    && (!direct || document->interactions[index].layout.identityNamespace == "dillen.decisions"))
                    matches.emplace_back(document, index);
        if (matches.empty()) throw std::runtime_error("native Event ID not found: " + identity);
        if (matches.size() != 1)
        {
            std::string definitions;
            for (const auto& match : matches)
                definitions += " " + std::string(match.first->source.VirtualPath()) + ":" + std::to_string(match.first->interactions[match.second].entry->span.begin.line);
            throw std::runtime_error("ambiguous native Event ID: " + identity + definitions);
        }
        const auto& document = matches.front().first;
        const auto index = matches.front().second;
        const auto& interaction = document->interactions[index];
        const bool provinceInteraction = interaction.layout.subjectEntityType == "dillen.map.region";
        const auto defaultTag = subjectTag.empty() && !provinceInteraction ? TestEventTag(interaction) : subjectTag;
        const auto selectedSubject = defaultTag.empty() ? subject_ : FindSubject(defaultTag);
        const auto subjectType = Session().World().Entities().All().at(selectedSubject).type;
        Require(!provinceInteraction || subjectType == kernel::StableEntityTypeId("dillen.map.region"),
            "province Event requires an explicit province:<id> subject");
        const auto selectedPlayer = unifiedSession_ ? FindSubject(initialSubject_)
            : playerTag.empty() ? (provinceInteraction ? player_ : selectedSubject) : FindSubject(playerTag);
        Require(!unifiedSession_ || playerTag.empty() || playerTag == initialSubject_,
            "session player is fixed by newgame, not the event subject");
        Require(Session().World().Entities().All().at(selectedPlayer).type == kernel::StableEntityTypeId("dillen.country"),
            "test player must be an explicit country, not a province owner inferred by the GUI");
        runtime::SemanticEffectArguments arguments;
        if (!interaction.layout.identityNamespace.empty())
        {
            arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                subjectType.value, selectedSubject.value, {}};
            for (const auto& role : interaction.layout.contextRoles)
            {
                if (role.name != "world")
                {
                    arguments.roles.push_back(std::nullopt);
                    continue;
                }
                const auto worldType = kernel::StableEntityTypeId("dillen.world.state");
                const auto worldEntity = kernel::StableEntityId(kernel::StableEntityDefinitionId(worldType,
                    worldDate_ ? "dillen.world.initial_state" : "sample.event.world"));
                arguments.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
                    worldType.value, worldEntity.value}});
            }
        }
        std::string message;
        const std::string windowName = direct ? "diplomatic_decision_entry" : "EventWindow";
        Require(assets_.Interpreter().FindWindow(windowName, Context(data_, selectedPlayer)) != nullptr,
            "player has no unique declared Event GUI template: " + EntityTag(selectedPlayer));
        if (!direct)
            Require(assets_.Interpreter().ValidateWindowSprites(windowName, Context(data_, selectedPlayer), message), message);
        if (eventWindow_.Name() != windowName)
            Require(eventWindow_.Bind(assets_.Interpreter(), windowName), "native interaction window is missing");
        if (request)
        {
            kernel::WorldCommand command;
            const auto program = kernel::StableContextProgramId(interaction.layout.identityNamespace + "::" + interaction.identity);
            Require(Session().Runtime().PrepareContextCall(program, arguments, Session().World().Tick(), command),
                "context call is not registered or its explicit arguments are invalid");
            kernel::WorldTransaction transaction;
            transaction.commands.push_back(std::move(command));
            const auto result = Session().Runtime().ApplyImmediate(transaction, Session().World().Tick());
            Require(static_cast<bool>(result), "context call request rejected");
            for (const auto& change : result.changes)
                if (const auto* added = std::get_if<kernel::ScheduledEventAddedChange>(&change)) contextCallSequence = added->event.sequence;
            Require(contextCallSequence != 0, "context call request has no committed identity");
        }
        Require(panel_.Open(document, index, {"event", eventWindow_.Name(), "event_options", "event.options", "event.choose",
            interaction.layout.identityNamespace.empty(), direct, direct ? "potential" : "", direct ? "select_button" : "", contextCallSequence},
            std::move(arguments), message), message);
        subject_ = selectedSubject;
        player_ = selectedPlayer;
        const bool enabled = panel_.Refresh(Session().Runtime(), Policy());
        selection_ = identity;
        currentSource_ = std::string(document->source.VirtualPath()) + ":" + std::to_string(interaction.entry->span.begin.line);
        list_ = {};
        input_ = {};
        resultText_ = identity == "undefined" ? undefinedDiagnostic_
            : enabled ? "已打开事件，资格通过。请点击左侧选项。" : "预览（仅按钮交互，不执行效果）：" + panel_.Message();
        const auto picture = panel_.Data().ResolveText("event.fields.picture");
        if (!picture.empty() && assets_.Interpreter().ResolveTexture(picture, "Dillen-Game/presentation").empty())
            console_.Print("Missing declared picture: " + picture + " | " + currentSource_);
        Rebuild();
    }

    void CheckNativeDecision()
    {
        persistence::RuntimePersistenceService persistence;
        std::vector<std::uint8_t> baseline, saved, reloaded;
        Require(static_cast<bool>(persistence.Save(Session().Runtime(), baseline)), "Decision baseline save failed");
        Open("new_deal", "USA", {}, true);
        Require(panel_.Data().ResolveBool("event.visible") && panel_.Data().ResolveBool("event.ready"),
            "formal new_deal is not available to the initialized USA");
        Require(!BuildQuads().empty(), "native Decision GUI did not render");
        const auto flags = [&]() -> const kernel::MechanismValue::Object& {
            return std::get<kernel::MechanismValue::Object>(SubjectState("dillen.script.flags", "flags").data);
        };
        const auto modifiers = [&]() -> const kernel::MechanismValue::Object& {
            return std::get<kernel::MechanismValue::Object>(SubjectState("dillen.country.modifiers", "permanent").data);
        };
        Require(!flags().count("nd") && modifiers().empty(), "Decision state was pre-applied");
        const parser::NativeSourceDocument* original = nullptr;
        for (const auto& source : Session().NativeSources())
            if (source->bindingName == "game.decisions.new_deal") original = source.get();
        Require(original != nullptr, "formal Decision source is missing");
        const auto compile = [&](const std::string& effect, const std::string& condition = "") {
            parser::NativeSourceBinding binding;
            binding.name = "test.decision.permanent";
            binding.pattern = "decisions/test.txt";
            binding.contentType = "game.decision_text";
            binding.interactions = {original->interactions.front().layout};
            binding.operators = original->Operators();
            parser::TemplateRegistry templates;
            parser::ParserRegistry parsers;
            parser::DiagnosticBag diagnostics;
            Require(parser::RegisterNativeSourceBindings({binding}, templates, parsers, diagnostics), "Decision variant registration failed");
            parser::SourceBuffer source(991, "decisions/test.txt", "decisions/test.txt",
                "diplomatic_decisions = { new_deal = { potential = { tag = USA } allow = { " + condition + " } effect = { " + effect + " } } }");
            parser::ParseArtifact artifact;
            Require(parsers.All().front().parseSource(source, diagnostics, artifact), "Decision variant parse failed");
            const auto* document = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
            std::vector<authoring::BoundNativeInteraction> bound;
            kernel::AlgorithmSemanticContextTransaction transaction;
            const bool accepted = document && authoring::BindNativeSourceDocument(**document, bound, diagnostics, &Session().StaticDefinitions())
                && bound.size() == 1 && authoring::ResolveNativeInteractionTransaction(bound.front(), std::nullopt, Session().Catalog(), transaction, diagnostics);
            if (!accepted) for (const auto& diagnostic : diagnostics.All()) std::cerr << parser::FormatDiagnostic(diagnostic) << '\n';
            Require(accepted, "Decision variant binding failed");
            return transaction;
        };
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, subject_.value, {}};
        for (const auto* effect : {
                "set_country_flag = nd add_country_modifier = { name = us_new_deal duration = -2 }",
                "set_country_flag = nd add_country_modifier = { name = undefined_modifier duration = -1 }"})
        {
            const auto transaction = compile(effect);
            const auto revision = Session().World().Revision();
            Require(!Session().Runtime().ApplySemanticTransaction(transaction, arguments, Session().World().Tick(), Policy())
                && Session().World().Revision() == revision && !flags().count("nd") && modifiers().empty(),
                "unsupported Modifier committed a partial Decision");
        }
        const auto timed = [&]() -> const kernel::MechanismValue::Object& {
            return std::get<kernel::MechanismValue::Object>(SubjectState("dillen.country.modifiers", "timed").data);
        };
        const auto addTimed = compile("add_country_modifier = { name = us_new_deal duration = 1 }");
        const auto readd = compile("add_country_modifier = { name = us_new_deal duration = 30 }");
        const auto modifierQuery = compile("remove_country_modifier = us_new_deal", "has_country_modifier = us_new_deal").Precondition();
        const auto modifierMatches = [&] {
            runtime::AlgorithmExecutionBudget budget(Policy());
            runtime::SemanticQueryContext context{Session().Runtime().Query(), Session().Runtime().Snapshot(), Session().Catalog(), budget};
            context.subject = arguments.subject;
            const auto result = runtime::EvaluateSemanticPredicate(modifierQuery, context);
            Require(result.outcome == kernel::AlgorithmSemanticPredicateOutcome::Match
                || result.outcome == kernel::AlgorithmSemanticPredicateOutcome::NoMatch, "Modifier predicate failed: " + result.message);
            return result.outcome == kernel::AlgorithmSemanticPredicateOutcome::Match;
        };
        Require(!modifierMatches(), "absent Modifier matched its predicate");
        std::vector<std::uint8_t> beforeTimed, waitingExpiry, expired, expiredAgain;
        Require(static_cast<bool>(persistence.Save(Session().Runtime(), beforeTimed)), "timed baseline save failed");
        Require(static_cast<bool>(Session().Runtime().ApplySemanticTransaction(addTimed, arguments, Session().World().Tick(), Policy()))
            && timed().size() == 1 && modifiers().empty() && modifierMatches(), "finite Modifier did not create a typed timed record");
        const auto timedOriginal = timed();
        Require(static_cast<bool>(Session().Runtime().ApplySemanticTransaction(readd, arguments, Session().World().Tick(), Policy()))
            && timed() == timedOriginal, "repeated finite Modifier refreshed its expiry");
        std::uint64_t completed = 0;
        std::string clockMessage;
        Require(host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), 24, completed, clockMessage)
            && timed() == timedOriginal && modifierMatches() && persistence.Save(Session().Runtime(), waitingExpiry), "Modifier expired at equality instead of strictly after its deadline");
        Require(host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), 1, completed, clockMessage)
            && timed().empty() && !modifierMatches() && persistence.Save(Session().Runtime(), expired), "content tick cleanup retained an expired Modifier");
        Require(persistence.Load(Session().Runtime(), waitingExpiry)
            && host::AdvanceWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), 1, completed, clockMessage)
            && persistence.Save(Session().Runtime(), expiredAgain) && expiredAgain == expired, "Modifier expiry replay changed authoritative bytes");
        Require(static_cast<bool>(Session().Runtime().ApplySemanticTransaction(addTimed, arguments, Session().World().Tick(), Policy()))
            && timed().size() == 1, "expired Modifier could not be added again");
        const auto remove = compile("remove_country_modifier = us_new_deal");
        Require(static_cast<bool>(Session().Runtime().ApplySemanticTransaction(remove, arguments, Session().World().Tick(), Policy()))
            && timed().empty() && persistence.Load(Session().Runtime(), beforeTimed), "explicit Modifier removal or baseline restore failed");
        const auto repeat = compile("add_country_modifier = { name = us_new_deal duration = -1 }");
        ClickOption(0);
        Require(lastResult_ && flags().count("nd") && modifiers().size() == 1 && modifierMatches(), "native Decision button did not commit both effects");
        const auto type = kernel::StableStaticDefinitionTypeId("dillen.event_modifier.definition");
        const auto definition = kernel::StableStaticDefinitionId(type, "dillen.event_modifier.us_new_deal");
        const auto* reference = std::get_if<kernel::MechanismReference>(&modifiers().at("us_new_deal").data);
        Require(reference && reference->kind == kernel::MechanismReferenceKind::StaticDefinition
            && reference->type == type.value && reference->value == definition.value
            && Session().Catalog().FindStaticDefinition(definition), "permanent Modifier lost its typed static source");
        const auto initial = modifiers();
        Require(static_cast<bool>(Session().Runtime().ApplySemanticTransaction(repeat, arguments, Session().World().Tick(), Policy()))
            && modifiers() == initial, "repeated permanent Modifier added a duplicate instance");
        Require(static_cast<bool>(persistence.Save(Session().Runtime(), saved))
            && static_cast<bool>(persistence.Load(Session().Runtime(), saved))
            && static_cast<bool>(persistence.Save(Session().Runtime(), reloaded)) && saved == reloaded,
            "Decision save/load/save changed authority");
        Open("new_deal", "USA", {}, true);
        Require(!panel_.Data().ResolveBool("event.visible") && !panel_.Data().ResolveBool("event.ready") && BuildQuads().empty(),
            "already applied Decision remained visible or executable");
        const auto revision = Session().World().Revision();
        Require(Session().Runtime().ApplyContextProgram(kernel::StableContextProgramId("dillen.decisions::new_deal"),
            std::nullopt, arguments, Session().World().Tick(), Policy()).status == runtime::SemanticTransactionStatus::PreconditionRejected
            && Session().World().Revision() == revision, "Decision did not recheck potential before commit");
        std::vector<std::uint8_t> pendingChild, afterChild, replayChild;
        const auto parent = compile("CHI = { neutrality = -1 country_event = 1001 }");
        const auto childSubject = FindSubject("CHI");
        const auto political = kernel::StableComponentTypeId("dillen.country.political_values");
        const auto politicalSlot = Session().Catalog().ResolveComponentFieldSlot(political, 1, "values");
        Require(politicalSlot.has_value(), "child political state is missing");
        const auto childNeutrality = [&] {
            const auto* value = Session().Runtime().Query().Components().FindField(childSubject, political, *politicalSlot);
            Require(value != nullptr, "child political values are missing");
            return std::get<double>(std::get<kernel::MechanismValue::Object>(value->data).at("neutrality").data);
        };
        const auto initialNeutrality = childNeutrality();
        Require(static_cast<bool>(Session().Runtime().ApplySemanticTransaction(parent, arguments, Session().World().Tick(), Policy())), "native cross-event effect failed");
        const auto childCalls = Session().Runtime().PendingContextCalls();
        Require(childCalls.size() == 1 && childCalls.front().dueTick == Session().World().Tick()
            && childCalls.front().arguments.subject->id == childSubject.value && childNeutrality() == initialNeutrality - 1
            && persistence.Save(Session().Runtime(), pendingChild), "child executed automatically or did not enter same-tick pending state");
        Resume(childCalls.front().sequence);
        ClickOption(0);
        Require(lastResult_ && PoliticalValue("neutrality") == initialNeutrality - 4
            && Session().Runtime().PendingContextCalls().empty() && persistence.Save(Session().Runtime(), afterChild), "formal child Event did not commit via native GUI");
        Require(static_cast<bool>(persistence.Load(Session().Runtime(), pendingChild)), "pending child restore failed");
        Resume(childCalls.front().sequence);
        ClickOption(0);
        Require(lastResult_ && persistence.Save(Session().Runtime(), replayChild) && replayChild == afterChild,
            "native cross-event choice replay changed authoritative bytes");
        Require(static_cast<bool>(persistence.Load(Session().Runtime(), baseline)), "Decision baseline restore failed");
        subject_ = FindSubject(initialSubject_);
        player_ = subject_;
        std::cout << "Formal Decision new_deal: native GUI, permanent/timed typed instances, no refresh, strict expiry cleanup, rollback and save/replay passed.\n";
    }

    void CheckNativeProvince()
    {
        const parser::NativeSourceDocument* original = nullptr;
        for (const auto& source : Session().NativeSources())
            if (source->bindingName == "game.events.province_notification") original = source.get();
        Require(original && original->interactions.size() == 6 && original->interactions.front().identity == "18050",
            "formal province notification was not selected");
        const auto regionType = kernel::StableEntityTypeId("dillen.map.region");
        const auto countryType = kernel::StableEntityTypeId("dillen.country");
        const auto geography = kernel::StableComponentTypeId("dillen.map.geography");
        const auto sourceId = Session().Catalog().ResolveComponentFieldSlot(geography, 1, "source_id");
        Require(sourceId.has_value(), "province identity field is missing");
        const auto findProvince = [&](std::int64_t number) {
            kernel::EntityId found;
            for (const auto& entity : Session().World().Entities().All())
            {
                if (entity.second.type != regionType) continue;
                const auto* record = Session().World().Components().Find(entity.first, geography);
                if (!record || record->values.at(sourceId->value) != kernel::MechanismValue(number)) continue;
                Require(!found, "province identity is ambiguous");
                found = entity.first;
            }
            Require(static_cast<bool>(found), "province identity is absent");
            return found;
        };
        const auto target = findProvince(630);
        const auto provinceSource = findProvince(631);
        const auto worldEntity = apps::NativeWorldClockBinding().entity;
        const auto flags = kernel::StableComponentTypeId("dillen.script.flags");
        const auto flagsSlot = Session().Catalog().ResolveComponentFieldSlot(flags, 1, "flags");
        Require(flagsSlot.has_value(), "world flags field is missing");
        const auto notified = [&] {
            const auto* value = Session().Runtime().Query().Components().FindField(worldEntity, flags, *flagsSlot);
            Require(value != nullptr, "world flags are missing");
            return std::get<kernel::MechanismValue::Object>(value->data).count("first_nuke") != 0;
        };
        persistence::RuntimePersistenceService persistence;
        std::vector<std::uint8_t> baseline;
        Require(!notified() && persistence.Save(Session().Runtime(), baseline), "province notification baseline is not explicit");
        const auto program = kernel::StableContextProgramId("dillen.events::18050");
        for (const bool fromProvince : {false, true})
        {
            parser::NativeSourceBinding binding;
            binding.name = "test.province.caller";
            binding.pattern = "events/caller.txt";
            binding.contentType = "game.event_text";
            binding.interactions = {original->interactions.front().layout};
            binding.interactions.front().selectedIdentities.clear();
            binding.interactions.front().subjectEntityType = fromProvince ? "dillen.map.region" : "dillen.country";
            binding.operators = original->Operators();
            parser::TemplateRegistry templates;
            parser::ParserRegistry parsers;
            parser::DiagnosticBag diagnostics;
            Require(parser::RegisterNativeSourceBindings({binding}, templates, parsers, diagnostics), "province caller registration failed");
            parser::SourceBuffer source(993, "events/caller.txt", "events/caller.txt",
                "province_event = { id = caller is_triggered_only = yes option = { option_id = apply 630 = { province_event = 18050 } } }");
            parser::ParseArtifact artifact;
            Require(parsers.All().front().parseSource(source, diagnostics, artifact), "province caller parse failed");
            const auto* document = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
            std::vector<authoring::BoundNativeInteraction> bound;
            kernel::AlgorithmSemanticContextTransaction transaction;
            const bool accepted = document && authoring::BindNativeSourceDocument(**document, bound, diagnostics, &Session().StaticDefinitions())
                && bound.size() == 1 && authoring::ResolveNativeInteractionTransaction(bound.front(), "apply", Session().Catalog(), transaction, diagnostics);
            if (!accepted) for (const auto& diagnostic : diagnostics.All()) std::cerr << parser::FormatDiagnostic(diagnostic) << '\n';
            Require(accepted, "province caller binding failed");
            runtime::SemanticEffectArguments arguments;
            arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                fromProvince ? regionType.value : countryType.value, fromProvince ? provinceSource.value : FindSubject("USA").value, {}};
            arguments.roles.resize(5);
            const auto revision = Session().World().Revision();
            Require(!Session().Runtime().ApplySemanticTransaction(transaction, arguments, Session().World().Tick(), Policy())
                && Session().World().Revision() == revision && Session().Runtime().PendingContextCalls().empty(),
                "missing world role must not authorize the province notification");
            arguments.roles[2] = std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
                kernel::StableEntityTypeId("dillen.world.state").value, worldEntity.value}};
            Require(static_cast<bool>(Session().Runtime().ApplySemanticTransaction(transaction, arguments, Session().World().Tick(), Policy())),
                "province call did not enter pending state");
            const auto calls = Session().Runtime().PendingContextCalls();
            Require(calls.size() == 1 && calls.front().program == program && calls.front().dueTick == Session().World().Tick()
                && calls.front().arguments.subject->id == target.value && !notified(), "province call changed its target or ran automatically");
            const auto& roles = calls.front().arguments.roles;
            Require(roles.size() == 5 && roles[3] && roles[3]->front().value == target.value
                && roles[fromProvince ? 4 : 0] && roles[fromProvince ? 4 : 0]->front().value == arguments.subject->id
                && !roles[fromProvince ? 0 : 4], "province call confused country, province source or target roles");
            std::vector<std::uint8_t> pending, committed, replayed;
            Require(static_cast<bool>(persistence.Save(Session().Runtime(), pending)), "province pending save failed");
            Resume(calls.front().sequence);
            ClickOption(0);
            Require(lastResult_ && notified()
                && Session().Runtime().PendingContextCalls().empty() && persistence.Save(Session().Runtime(), committed),
                "formal province choice did not commit its flag and consume its call atomically");
            Require(static_cast<bool>(persistence.Load(Session().Runtime(), pending)), "province pending restore failed");
            Resume(calls.front().sequence);
            ClickOption(0);
            Require(lastResult_ && persistence.Save(Session().Runtime(), replayed) && committed == replayed,
                "province GUI choice save/reload diverged");
            Require(Session().Runtime().ApplySemanticTransaction(transaction, arguments, Session().World().Tick(), Policy())
                && Session().Runtime().PendingContextCalls().empty(), "false province trigger must not queue a new call");
            Require(static_cast<bool>(persistence.Load(Session().Runtime(), baseline)), "province notification baseline restore failed");
        }
        const auto modifierType = kernel::StableStaticDefinitionTypeId("dillen.event_modifier.definition");
        std::size_t modifierCount = 0;
        for (const auto& definition : Session().Catalog().StaticDefinitions())
        {
            if (definition.type != modifierType) continue;
            ++modifierCount;
            const auto* source = Session().StaticDefinitions().Find(definition.id);
            Require(source && source->source.virtualPath == "event_modifiers.txt" && source->source.line > 0,
                "Modifier definition lost its original source");
        }
        Require(modifierCount == 696, "declared Modifier definitions were silently omitted");
        const auto* crisis = Session().StaticDefinitions().Find(kernel::StableStaticDefinitionId(modifierType, "dillen.event_modifier.political_crisis_in_austria"));
        Require(crisis && crisis->fields.at("ruling_party_support") == kernel::MechanismValue(-0.01), "Modifier numeric data changed");
        subject_ = FindSubject(initialSubject_);
        player_ = subject_;
        std::cout << "Formal province Event 18050: typed country/province sources, explicit world, rejection, pending choice and save/reload passed; 696 Modifier definitions traced.\n";
    }

    bool ConsoleOpen() const { return console_.IsOpen(); }
    const std::string& CurrentEvent() const { return selection_; }
    void ToggleConsole() { CancelInput(); console_.Toggle(); Rebuild(); }
    void ConsoleText(std::string_view text) { console_.Append(text); Rebuild(); }
    void ConsoleKey(SDL_Keycode key)
    {
        if (key == SDLK_ESCAPE) console_.Close();
        else if (key == SDLK_RETURN || key == SDLK_KP_ENTER)
        {
            if (Loading()) console_.Print("New world is loading; commands are paused until Ready.");
            else console_.Submit();
        }
        else if (key == SDLK_BACKSPACE) console_.Backspace();
        else if (key == SDLK_UP) console_.Previous();
        else if (key == SDLK_DOWN) console_.Next();
        Rebuild();
    }

    void Rebuild()
    {
        if (unifiedSession_) sessionMap_.Refresh(Session());
        std::ostringstream state;
        state << WorldStatus();
        data_.Set("test.state", state.str());
        data_.Set("test.flags", worldDate_ ? "Native historical world: missing data stays missing."
            : FlagSet() ? "world 旗标：已加入 new_core_native_event_probe_result" : "world 旗标：尚未加入测试成员");
        data_.Set("test.selection", "当前 Event id：" + selection_ + "  主体：" + SubjectTag() + "  玩家：" + PlayerTag());
        data_.Set("test.result", resultText_);
        data_.Set("test.inspection", unifiedSession_ && inspected_ ? apps::NativeWorldInspector(Session()).Describe(inspected_) : "");
        data_.Set("test.budget", budgetFailure_ ? "预算失败开关：开启（点击关闭，提交预算 = 2）" : "预算失败开关：关闭（点击开启）");
        data_.Set("test.closed", !worldDate_ && !panel_.Data().ResolveBool("event.open"));
        data_.Set("console.open", console_.IsOpen());
        data_.Set("console.output", console_.Output());
        data_.Set("console.input", "> " + console_.Input() + "_");
        const auto context = Context(data_);
        widgets_ = background_.ResolveLayout(context);
        mapBlockers_.clear();
        if (unifiedSession_)
        {
            const auto sessionWidgets = sessionControls_.ResolveLayout(context);
            widgets_.insert(widgets_.end(), sessionWidgets.begin(), sessionWidgets.end());
            mapBlockers_.insert(mapBlockers_.end(), sessionWidgets.begin(), sessionWidgets.end());
        }
        const auto controls = worldDate_ ? std::vector<gui::GuiResolvedWidget>{} : controls_.ResolveLayout(context);
        widgets_.insert(widgets_.end(), controls.begin(), controls.end());
        const auto eventWidgets = panel_.ResolveWidgets(eventWindow_, Context(panel_.Data()), list_);
        widgets_.insert(widgets_.end(), eventWidgets.begin(), eventWidgets.end());
        mapBlockers_.insert(mapBlockers_.end(), eventWidgets.begin(), eventWidgets.end());
        const auto consoleWidgets = consoleWindow_.ResolveLayout(context);
        widgets_.insert(widgets_.end(), consoleWidgets.begin(), consoleWidgets.end());
        mapBlockers_.insert(mapBlockers_.end(), consoleWidgets.begin(), consoleWidgets.end());
        std::stable_sort(widgets_.begin(), widgets_.end(), [](const auto& first, const auto& second) {
            return first.zOrder < second.zOrder;
        });
        for (std::size_t index = 0; index < widgets_.size(); ++index) widgets_[index].order = index;
        input_.pressed = nullptr;
        input_.hovered = nullptr;
        for (const auto& widget : widgets_)
        {
            if (SameWidget(widget, input_.pressedSnapshot) && !input_.pressedKey.empty()) input_.pressed = &widget;
            if (SameWidget(widget, input_.hoveredSnapshot) && !input_.hoveredKey.empty()) input_.hovered = &widget;
        }
    }

    void Move(int mouseX, int mouseY)
    {
        if (mapDragging_)
        {
            sessionMap_.Drag(mouseX - mapMouseX_, mouseY - mapMouseY_);
            mapMouseX_ = mouseX;
            mapMouseY_ = mouseY;
            return;
        }
        if (eventWindow_.MoveTo(mouseX, mouseY)) Rebuild();
        router_.ProcessMove(widgets_, input_, mouseX, mouseY);
    }

    void CancelInput()
    {
        input_ = {};
        eventWindow_.EndMove();
        mapDragging_ = false;
        mapPressed_ = false;
    }

    bool MapInputAllowed(int mouseX, int mouseY) const
    {
        return unifiedSession_ && !console_.IsOpen() && std::none_of(mapBlockers_.begin(), mapBlockers_.end(), [&](const auto& widget) {
            return widget.visible && widget.opacity > 0.0f && gui::PointInsideTransformedWidget(widget, mouseX, mouseY);
        });
    }

    bool BeginMapDrag(int mouseX, int mouseY)
    {
        if (!MapInputAllowed(mouseX, mouseY)) return false;
        mapDragging_ = true;
        mapMouseX_ = mouseX;
        mapMouseY_ = mouseY;
        return true;
    }

    void EndMapDrag() { mapDragging_ = false; }

    void Press(int mouseX, int mouseY)
    {
        if (MapInputAllowed(mouseX, mouseY)) { mapPressed_ = true; return; }
        Move(mouseX, mouseY);
        if (eventWindow_.BeginMove(widgets_, mouseX, mouseY))
        {
            input_ = {};
            return;
        }
        router_.ProcessPress(widgets_, input_, mouseX, mouseY);
    }

    void Release(int mouseX, int mouseY)
    {
        if (mapPressed_)
        {
            mapPressed_ = false;
            if (MapInputAllowed(mouseX, mouseY) && sessionMap_.IsOpen())
            {
                resultText_ = sessionMap_.Select(mouseX, mouseY);
                inspected_ = sessionMap_.SelectedEntity();
                Rebuild();
            }
            return;
        }
        if (eventWindow_.IsMoving())
        {
            Move(mouseX, mouseY);
            eventWindow_.EndMove();
            return;
        }
        router_.ProcessMove(widgets_, input_, mouseX, mouseY);
        const auto actions = router_.ProcessRelease(widgets_, input_, mouseX, mouseY);
        for (const auto& action : actions)
            bridge_.DispatchEvents(action.action == "event.choose" ? eventWindow_.Name() : controls_.Name(),
                {action}, mouseX, mouseY);
        Rebuild();
    }

    void Scroll(int mouseX, int mouseY, int delta)
    {
        if (MapInputAllowed(mouseX, mouseY))
        {
            sessionMap_.Zoom(-static_cast<double>(delta) / 40.0, mouseX, mouseY);
            return;
        }
        if (!panel_.Data().ResolveBool("event.open")) return;
        const auto* model = panel_.Data().FindList("event.options");
        if (!model) return;
        const auto layout = eventWindow_.BuildListRuntimeLayout("event_options", *model, list_, {}, Context(panel_.Data()));
        const auto& viewport = layout.viewport;
        if (mouseX < viewport.x || mouseX >= viewport.x + viewport.width
            || mouseY < viewport.y || mouseY >= viewport.y + viewport.height) return;
        list_.scrollOffset = std::clamp(list_.scrollOffset + delta, 0, layout.maximumScroll);
        Rebuild();
    }

    void ScrollToEnd()
    {
        const auto* model = panel_.Data().FindList("event.options");
        Require(model != nullptr, "choice model is missing");
        const auto layout = eventWindow_.BuildListRuntimeLayout("event_options", *model, list_, {}, Context(panel_.Data()));
        Scroll(layout.viewport.x + layout.viewport.width / 2, layout.viewport.y + layout.viewport.height / 2, 10000);
    }

    std::array<int, 5> FramebufferSample()
    {
        const auto* original = assets_.Interpreter().FindWindow("EventWindow", Context(panel_.Data()));
        const auto background = std::find_if(original->children.begin(), original->children.end(),
            [](const auto& child) { return child.name == "Background"; });
        Require(background != original->children.end(), "native Background is missing");
        int width = 0, height = 0;
        Require(TextureSize(background->spriteName, width, height) && width > 50 && height > 50, "native background texture is missing");
        const auto& rgba = textures_.at(background->spriteName).rgba;
        const auto pixel = (static_cast<std::size_t>(25) * width + 50) * 4;
        const double alpha = rgba[pixel + 3] / 255.0;
        return {original->rect.x + background->rect.x + 50, original->rect.y + background->rect.y + 25,
            static_cast<int>(std::lround(rgba[pixel] * alpha + 255 * 0.05 * (1 - alpha))),
            static_cast<int>(std::lround(rgba[pixel + 1] * alpha + 255 * 0.07 * (1 - alpha))),
            static_cast<int>(std::lround(rgba[pixel + 2] * alpha + 255 * 0.10 * (1 - alpha)))};
    }

    void CheckNativeLayout()
    {
        gui::GuiInterpreter original;
        std::string message;
        Require(original.LoadFile("Dillen-Game/presentation/interface/eventwindow.gui", message), message);
        const auto context = Context(panel_.Data());
        const auto* source = original.FindWindow("EventWindow", context);
        const auto* active = assets_.Interpreter().FindWindow("EventWindow", context);
        const auto sameRect = [](const auto& first, const auto& second) {
            return first.x == second.x && first.y == second.y && first.width == second.width && first.height == second.height;
        };
        Require(source && active && source->layoutVariant == active->layoutVariant
            && source->defaultLayout == active->defaultLayout && sameRect(source->rect, active->rect),
            "EventWindow template or geometry was replaced");
        for (const auto& child : source->children)
        {
            const auto bound = std::find_if(active->children.begin(), active->children.end(),
                [&](const auto& candidate) { return candidate.name == child.name; });
            Require(bound != active->children.end() && sameRect(child.rect, bound->rect)
                && child.font == bound->font && child.spriteName == bound->spriteName, "binding changed native layout or art: " + child.name);
        }
        const auto* prototype = original.FindTemplate("EventOptionButton", active->layoutVariant);
        const auto clone = std::find_if(active->children.begin(), active->children.end(),
            [](const auto& candidate) { return candidate.name == "EventOptionButton"; });
        Require(prototype && clone != active->children.end() && sameRect(prototype->rect, clone->rect)
            && prototype->font == "Arial12_black" && prototype->font == clone->font
            && prototype->spriteName == clone->spriteName, "native option prototype was replaced");
        const auto* model = panel_.Data().FindList("event.options");
        Require(model != nullptr, "native option binding has no list model");
        const auto layout = eventWindow_.BuildListRuntimeLayout("event_options", *model, {}, {}, context);
        const auto* step = original.FindPosition(active->layoutVariant + "::event_option_offset");
        Require(step && layout.rowStep == step->y && layout.viewport.x == active->rect.x + step->x,
            "option positions no longer use the native position resource");
        int width = 0, height = 0;
        Require(TextureSize(prototype->spriteName, width, height) && !layout.items.empty()
            && layout.items.front().rect.width == width && layout.items.front().rect.height == height,
            "option hit testing does not use its actual GFX texture dimensions");
        const auto commands = panel_.BuildTextCommands(eventWindow_, context, {});
        const auto title = std::find_if(commands.begin(), commands.end(), [](const auto& command) { return command.definition->name == "Title"; });
        const auto sourceTitle = std::find_if(source->children.begin(), source->children.end(),
            [](const auto& child) { return child.name == "Title"; });
        Require(title != commands.end() && sourceTitle != source->children.end() && title->font == sourceTitle->font,
            "native font style was replaced");
        const auto description = std::find_if(commands.begin(), commands.end(),
            [](const auto& command) { return command.definition->name == "Description"; });
        const auto sourceDescription = std::find_if(source->children.begin(), source->children.end(),
            [](const auto& child) { return child.name == "Description"; });
        Require(description != commands.end() && sourceDescription != source->children.end()
            && description->rect.width == sourceDescription->rect.width && description->rect.height == sourceDescription->rect.height,
            "native text-box maxWidth/maxHeight were not resolved");
        gui::GuiTextLayoutReport report;
        const auto text = gui::BuildGuiTextQuads({*title}, assets_.Interpreter(), fonts_.Source(), report);
        Require(report.unresolvedFont == 0 && report.missingGlyphs == 0 && !text.empty() && (text.front().colour & 0x00ffffffu) == 0,
            "the actual native black bitmap font cannot render its declared text");
        Require(!gui::BuildGuiTextQuads({*description}, assets_.Interpreter(), fonts_.Source(), report).empty()
            && report.unresolvedFont == 0 && report.missingGlyphs == 0, "native Event description cannot draw");
        const auto fontSource = fonts_.Source();
        const auto* outline = assets_.Interpreter().FindOutlineFont(description->font);
        std::string face;
        gui::GuiFontFace metrics;
        Require(outline && fontSource.outlineFace(*outline, face, metrics), "native description font declaration cannot resolve");
        const auto* character = fontSource.glyph(face, U'中');
        Require(character && character->width > 0 && character->height > 0,
            "native description font returned an empty Chinese glyph");
    }

    void Check()
    {
        if (worldDate_)
        {
            Require(Session().World().Entities().All().size() > 10000, "historical mode loaded an isolated fixture instead of the native world");
            ToggleConsole();
            ConsoleText("tick 25");
            ConsoleKey(SDLK_RETURN);
            ConsoleKey(SDLK_ESCAPE);
            Require(Session().World().Tick() == 25 && WorldStatus().find("hour=1 | tick=25") != std::string::npos,
                "historical console did not advance the authoritative clock");
            Rebuild();
            CheckNativeLayout();
            const auto initial = PoliticalValue("neutrality");
            Require(panel_.Data().ResolveBool("event.ready"), "formal Event 1001 is not executable on the native world");
            Require(!BuildQuads().empty(), "historical Event did not produce native presentation geometry");
            ClickOption(0);
            Require(lastResult_ && PoliticalValue("neutrality") == initial - 3.0,
                "formal Event 1001 did not change authoritative neutrality through the native GUI");
            Require(BuildQuads().empty(), "closed historical panel retained isolated test controls or text");
            persistence::RuntimePersistenceService persistence;
            std::vector<std::uint8_t> before, after;
            Require(static_cast<bool>(persistence.Save(Session().Runtime(), before)), "historical GUI save failed");
            Open("1002");
            Require(panel_.Data().ResolveBool("event.ready"), "formal Event 1002 initially ineligible");
            const auto lifecycle = kernel::StableComponentTypeId("dillen.country.lifecycle");
            const auto active = Session().Catalog().ResolveComponentFieldSlot(lifecycle, 1, "active");
            Require(active.has_value(), "active field absent from native world");
            kernel::WorldTransaction deactivate;
            deactivate.commands.push_back(kernel::WorldCommand::SetComponentField(subject_, lifecycle, *active, kernel::MechanismValue(false)));
            Require(static_cast<bool>(Session().Runtime().ApplyImmediate(deactivate, Session().World().Tick())), "cannot stage changed eligibility");
            runtime::SemanticEffectArguments arguments;
            arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                kernel::StableEntityTypeId("dillen.country").value, subject_.value, {}};
            const auto program = kernel::StableContextProgramId("dillen.events::1002");
            const auto revision = Session().World().Revision();
            const auto rejected = Session().Runtime().ApplyContextProgram(program,
                kernel::StableContextEntryId(program, "acknowledge"), arguments, Session().World().Tick(), Policy());
            Require(rejected.status == runtime::SemanticTransactionStatus::PreconditionRejected
                && Session().World().Revision() == revision, "formal Event did not revalidate changed subject eligibility");
            Require(static_cast<bool>(persistence.Load(Session().Runtime(), before)), "historical GUI reload failed");
            Require(static_cast<bool>(persistence.Save(Session().Runtime(), after)) && before == after,
                "historical GUI save/load/save changed world bytes");
            Open("1002");
            ClickOption(0);
            Require(lastResult_ && PoliticalValue("neutrality") == initial - 6.0,
                "formal Event 1002 did not execute after reload");
            Require(static_cast<bool>(persistence.Load(Session().Runtime(), before)), "cannot restore accepted Event checkpoint");
            CheckNativeDecision();
            CheckNativeProvince();
            ToggleConsole();
            ConsoleText("call 1001 CHI");
            ConsoleKey(SDLK_RETURN);
            ConsoleKey(SDLK_ESCAPE);
            const auto calls = Session().Runtime().PendingContextCalls();
            Require(calls.size() == 1 && calls.front().dueTick == Session().World().Tick(), "same-tick native call did not become pending");
            const auto waitingValue = PoliticalValue("neutrality");
            std::vector<std::uint8_t> waitingBytes, consumedBytes;
            Require(static_cast<bool>(persistence.Save(Session().Runtime(), waitingBytes)), "cannot save native pending choice");
            panel_.Close();
            ToggleConsole();
            ConsoleText("pending");
            ConsoleKey(SDLK_RETURN);
            Require(console_.Output().find("call=" + std::to_string(calls.front().sequence)) != std::string::npos,
                "pending console listing lost the authoritative call identity");
            ConsoleText("resume " + std::to_string(calls.front().sequence));
            ConsoleKey(SDLK_RETURN);
            ConsoleKey(SDLK_ESCAPE);
            ClickOption(0);
            Require(lastResult_ && PoliticalValue("neutrality") == waitingValue - 3.0
                && Session().Runtime().PendingContextCalls().empty(), "native choice did not atomically consume its pending call");
            Require(static_cast<bool>(persistence.Save(Session().Runtime(), consumedBytes)), "cannot save native consumed choice");
            Require(static_cast<bool>(persistence.Load(Session().Runtime(), waitingBytes)), "cannot restore native pending choice");
            Resume(calls.front().sequence);
            ClickOption(0);
            std::vector<std::uint8_t> consumedAgain;
            Require(lastResult_ && persistence.Save(Session().Runtime(), consumedAgain) && consumedAgain == consumedBytes,
                "restored pending GUI choice changed authoritative replay bytes");
            std::cout << "Formal pending Event 1001: call/pending/resume console, saved explicit context, atomic GUI choice and replay passed at tick "
                << Session().World().Tick() << '\n';
            Open("1001");
            std::cout << "Formal Events 1001/1002: historical initialization, native GUI submit, eligibility revalidation and save/load/save passed. neutrality="
                << initial << " -> " << initial - 3.0 << " -> " << initial - 6.0 << '\n';
            return;
        }
        ToggleConsole();
        ConsoleText("event 12301");
        ConsoleKey(SDLK_RETURN);
        Require(selection_ == "12301" && !panel_.Data().ResolveBool("event.ready"), "console did not open a real unregistered Event as preview");
        Require(Localize("2224title") == "国民党当局决堤花园口", "same-file last-row CSV selection is wrong");
        Require(Localize("4option1") == "万岁", "explicit file order was not applied");
        Require(localisation_.Find("civil_war_desc")->file.find("SF_Super_event.csv") != std::string::npos, "SemperFi exclusion did not reach the application");
        Require(!BuildQuads().empty(), "CSV preview or console produced no drawable geometry");
        ConsoleText("event 400");
        ConsoleKey(SDLK_RETURN);
        Require(selection_ == "400" && panel_.Data().ResolveBool("event.ready"), "console did not open executable native Event 400");
        ConsoleText("event not_an_event");
        ConsoleKey(SDLK_RETURN);
        Require(selection_ == "400" && console_.Output().find("not found") != std::string::npos, "console failure destroyed the current Event");
        ConsoleKey(SDLK_ESCAPE);
        Require(!ConsoleOpen(), "Escape did not close the console");
        CheckNativeLayout();
        CheckGuiTemplates();
        CheckVisualInteraction();
        for (const auto& identity : {"400", "401", "guard", "choices", "20990001", "undefined"})
        {
            Open(identity);
            Require(!BuildQuads().empty(), "a test Event produced no declared picture and text geometry");
        }
        Open("400");
        Require(Dissent() == 10.0, "initial value is not the declared 10");
        ClickOption(0);
        Require(Dissent() == 8.0 && !panel_.Data().ResolveBool("event.open"), "real Event 400 did not commit and close");
        const auto revision = Session().World().Revision();
        Require(!panel_.Submit(lastAction_, Session().Runtime(), 0, Policy()) && Session().World().Revision() == revision,
            "repeated GUI click executed twice");
        ClickControl("openguard");
        Require(!panel_.Data().ResolveBool("event.ready") && Dissent() == 8.0, "Trigger did not disable the option");
        ClickOption(0);
        Require(Dissent() == 8.0 && Session().World().Revision() == revision, "disabled option changed authority");
        ClickControl("open401");
        ClickOption(0);
        Require(Dissent() == 10.0, "real Event 401 did not commit");
        ClickControl("openguard");
        ClickOption(0);
        Require(lastResult_.status == runtime::SemanticTransactionStatus::Committed && Dissent() == 10.0,
            "body and selected Scope failed to read the staged value atomically");
        ClickControl("openchoices");
        ScrollToEnd();
        Require(list_.scrollOffset > 0, "six-choice list did not scroll");
        ClickOption(5);
        Require(Dissent() == 12.0 && lastResult_, "scrolled last option selected the wrong frozen entry");
        ClickControl("openflags");
        ClickOption(0);
        Require(FlagSet(), "explicit world role did not update the authoritative Object");
        ClickControl("reset");
        Require(Dissent() == 10.0 && !FlagSet(), "reset did not reload the declared isolated world");
        ClickControl("budget");
        const auto beforeBudget = Session().World().Revision();
        ClickOption(0);
        const auto budgetMessage = lastResult_.precondition.message + lastResult_.effects.message;
        Require((lastResult_.status == runtime::SemanticTransactionStatus::EffectsRejected
                || lastResult_.status == runtime::SemanticTransactionStatus::PreconditionRejected)
            && budgetMessage.find("budget") != std::string::npos && Dissent() == 10.0
            && Session().World().Revision() == beforeBudget && panel_.Data().ResolveBool("event.open")
            && !panel_.Message().empty(), "budget failure partially committed or lost its diagnostic");
        ClickControl("openundefined");
        Require(!panel_.Data().ResolveBool("event.ready") && resultText_.find("native_binding.effect_undefined") != std::string::npos,
            "undefined business has no strict, source-linked refusal");
        ClickOption(0);
        Require(Dissent() == 10.0, "undefined Effect executed");
        Require(!BuildQuads().empty(), "declared controls, text and pictures produced no geometry");
        std::cout << "Event interactive check: passed (real CSV, console IDs, read-only native previews, four button states, native window drag, real 400/401, Trigger, staged ROOT, choices, world role, rollback, strict diagnostics)\n";
        Load();
    }

    void OpenRenderer()
    {
        std::string message;
        Require(renderer_.Open(message), message);
        for (const auto& texture : textures_) Upload(texture.first);
    }

    void CloseRenderer() { renderer_.Close(); }

    SDL_Window* OpenSessionWindow() { return sessionMap_.OpenWindow(); }
    void CloseSessionWindow() { sessionMap_.Close(); }

    void Draw(int pixelWidth, int pixelHeight)
    {
        if (unifiedSession_)
        {
            sessionMap_.Refresh(Session());
            sessionMap_.Draw(pixelWidth, pixelHeight);
        }
        if (pixelWidth <= 0 || pixelHeight <= 0) return;
        auto quads = BuildQuads();
        const auto scale = [](gui::GuiRect rect, double horizontal, double vertical) {
            const int right = static_cast<int>(std::lround((rect.x + rect.width) * horizontal));
            const int bottom = static_cast<int>(std::lround((rect.y + rect.height) * vertical));
            rect.x = static_cast<int>(std::lround(rect.x * horizontal));
            rect.y = static_cast<int>(std::lround(rect.y * vertical));
            rect.width = right - rect.x;
            rect.height = bottom - rect.y;
            return rect;
        };
        for (auto& quad : quads)
        {
            quad.destination = scale(quad.destination, static_cast<double>(pixelWidth) / frameWidth,
                static_cast<double>(pixelHeight) / frameHeight);
            if (quad.hasClip) quad.clip = scale(quad.clip, static_cast<double>(pixelWidth) / frameWidth,
                static_cast<double>(pixelHeight) / frameHeight);
        }
        const auto vertices = gui::BuildGuiVertices(quads, [this](std::string_view name, int& width, int& height) {
            return TextureSize(name, width, height);
        });
        presentation::gl::GuiRenderer::DrawReport report;
        renderer_.Draw(vertices, pixelWidth, pixelHeight, report);
        Require((vertices.vertices.empty() || report.vertices > 0) && report.skippedBatches == 0,
            "GUI backend skipped a declared texture or all vertices");
    }

private:
    host::StandaloneSession& Session() { return *session_; }
    const host::StandaloneSession& Session() const { return *session_; }

    std::string InitializationGaps() const
    {
        using Value = kernel::MechanismValue;
        const auto type = kernel::StableComponentTypeId("dillen.source.initialization");
        const auto slot = Session().Catalog().ResolveComponentFieldSlot(type, 1, "history");
        if (!slot) return "No initialization provenance schema in this session";
        std::map<std::string, std::size_t> counts;
        std::ostringstream examples;
        std::size_t shown = 0;
        for (const auto& item : Session().Runtime().Query().Components().All())
        {
            const auto& component = item.second;
            if (component.type != type) continue;
            const auto* metadata = std::get_if<Value::Object>(&component.values.at(slot->value).data);
            if (!metadata || metadata->empty()) { ++counts["no_history"]; continue; }
            const auto fields = metadata->find("fields"), path = metadata->find("path");
            if (fields == metadata->end() || path == metadata->end()) { ++counts["invalid_provenance"]; continue; }
            const auto* members = std::get_if<Value::Object>(&fields->second.data);
            if (!members) { ++counts["invalid_provenance"]; continue; }
            for (const auto& field : *members)
            {
                const auto* origin = std::get_if<Value::Object>(&field.second.data);
                if (!origin || !origin->count("status")) { ++counts["invalid_provenance"]; continue; }
                const auto& status = std::get<std::string>(origin->at("status").data);
                ++counts[status];
                if (status == "unresolved" && shown++ < 6)
                {
                    examples << std::get<std::string>(path->second.data);
                    if (origin->count("line")) examples << ':' << std::get<std::int64_t>(origin->at("line").data);
                    examples << " | " << field.first << " | " << status << '\n';
                }
            }
        }
        std::ostringstream output;
        output << "Initialization coverage (not current-value provenance):";
        for (const auto& count : counts) output << ' ' << count.first << '=' << count.second;
        output << '\n' << examples.str();
        return output.str();
    }

    std::string Localize(std::string_view key) const
    {
        std::string literal;
        if (!presentation::DecodeEncodedText(key, "UTF-8", literal) && !presentation::DecodeEncodedText(key, "GBK", literal))
            return "[invalid source text]";
        if (const auto* entry = localisation_.Find(literal))
            return entry->valid ? presentation::ExpandLocalisationNewlines(entry->text) : "[invalid localisation: " + literal + "]";
        const auto test = data_.ResolveText("locale." + literal);
        if (!test.empty()) return test;
        return literal;
    }

    void LoadNativePreviews()
    {
        nativeDocuments_.assign(Session().NativeSources().begin(), Session().NativeSources().end());
        std::set<fs::path> present;
        for (const auto& document : nativeDocuments_) present.insert(fs::weakly_canonical(document->source.PhysicalPath()));
        parser::TemplateRegistry layoutTemplates;
        parser::ParserRegistry layoutParsers;
        parser::DiagnosticBag diagnostics;
        parser::FileCatalog layouts;
        Require(parser::RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers)
            && layouts.AddLayer({1, "events", "Dillen-Game/events", 0, {}, "events", {}})
            && layouts.AddLayer({2, "event_operator_libraries", "Dillen-Game/units/native", 0, {}, "native",
                {"officers.dsource", "operations.dsource"}}), "cannot register native Event source layouts");
        layoutTemplates.Freeze();
        layoutParsers.Freeze();
        parser::ParseWorkspace layoutWorkspace;
        Require(layouts.Build(layoutTemplates, diagnostics) && layouts.Parse(layoutParsers, layoutWorkspace, diagnostics), "cannot load native Event layouts");
        parser::TemplateRegistry templates;
        parser::ParserRegistry parsers;
        parser::FileCatalog catalog;
        Require(catalog.AddLayer({1, "events", "Dillen-Game/events", 0, {}, "events", {}}), "cannot register native Event files");
        std::vector<parser::NativeSourceBinding> nativeBindings;
        for (const auto& file : layoutWorkspace.files)
        {
            const auto* bindings = file.result.artifact.As<std::vector<parser::NativeSourceBinding>>();
            Require(bindings != nullptr, "native Event layout is invalid");
            nativeBindings.insert(nativeBindings.end(), bindings->begin(), bindings->end());
        }
        Require(parser::RegisterNativeSourceBindings(nativeBindings, templates, parsers, diagnostics), "native Event layout is invalid");
        templates.Freeze();
        parsers.Freeze();
        parser::ParseWorkspace workspace;
        Require(catalog.Build(templates, diagnostics) && catalog.Parse(parsers, workspace, diagnostics), "native Event corpus loading failed");
        for (const auto& file : workspace.files)
        {
            const auto* value = file.result.artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
            if (!value || !*value) continue;
            if (!(*value)->structured) { console_.Print("Skipped damaged Event source: " + file.catalog.virtualPath); continue; }
            if (present.insert(fs::weakly_canonical((*value)->source.PhysicalPath())).second) nativeDocuments_.push_back(*value);
        }
    }
    void CheckGuiTemplates()
    {
        const auto tagFor = [](const std::string& source) {
            auto parsed = syntax::ParseStructuredText(source, 1);
            Require(parsed.Succeeded(), "test recipient fixture has invalid syntax");
            parser::NativeInteraction interaction;
            interaction.layout.caseInsensitive = true;
            interaction.layout.logicalAll = "and";
            interaction.layout.logicalAny = "or";
            interaction.layout.logicalNot = "not";
            const auto& entry = parsed.document.root.entries.front();
            interaction.fields.push_back({parser::NativeInteractionFieldRole::Predicate, &entry,
                parser::BuildNativePredicate(entry, interaction.layout, true)});
            return TestEventTag(interaction);
        };
        Require(tagFor("trigger = { and = { TAG = \"JAP\" } CHI = { tag = CHI } not = { tag = CHI } or = { tag = CHI tag = JAP } }") == "JAP",
            "test recipient selector used another scope, negated tag or disjunction instead of a required root tag");
        for (const auto& source : {"trigger = { not = { tag = JAP } }", "trigger = { or = { tag = CHI tag = JAP } }",
            "trigger = { CHI = { tag = JAP } }", "trigger = { tag != JAP }"})
            Require(tagFor(source).empty(), "test recipient selector invented a positive root tag");
        bool rejected = false;
        try { tagFor("trigger = { tag = CHI tag = JAP }"); }
        catch (const std::runtime_error&) { rejected = true; }
        Require(rejected, "conflicting required root tags silently selected a test recipient");
        const auto revision = Session().World().Revision();
        ToggleConsole();
        ConsoleText("event 1000060");
        ConsoleKey(SDLK_RETURN);
        Require(selection_ == "1000060" && SubjectTag() == "JAP" && PlayerTag() == "JAP"
            && assets_.Interpreter().FindWindow("EventWindow", Context(panel_.Data()))->layoutVariant == "temp_jap",
            "native Event 1000060 did not default the test player to its explicitly declared Japanese recipient: " + console_.Output());
        ConsoleText("event 1000060 JAP CHI");
        ConsoleKey(SDLK_RETURN);
        Require(selection_ == "1000060" && SubjectTag() == "JAP" && PlayerTag() == "CHI"
            && assets_.Interpreter().FindWindow("EventWindow", Context(panel_.Data()))->layoutVariant == "temp_chi",
            "Event GUI followed the event subject instead of the independently supplied player");
        ConsoleText("event 1000060 JAP UNDECLARED");
        ConsoleKey(SDLK_RETURN);
        Require(selection_ == "1000060" && SubjectTag() == "JAP" && PlayerTag() == "CHI"
            && console_.Output().find("no declared test-world subject") != std::string::npos,
            "invalid player selection changed the active event or caller contexts");
        ConsoleText("event 22222 JAP");
        ConsoleKey(SDLK_RETURN);
        ConsoleKey(SDLK_ESCAPE);
        Require(SubjectTag() == "JAP" && PlayerTag() == "JAP" && selection_ == "22222", "console did not bind the explicitly declared Japanese subject and default test player");
        const auto context = Context(panel_.Data());
        const auto* selected = assets_.Interpreter().FindWindow("EventWindow", context);
        Require(selected && selected->layoutVariant == "temp_jap", "authoritative player tag did not select its declared template");
        const auto commands = panel_.BuildTextCommands(eventWindow_, context, list_);
        const auto title = std::find_if(commands.begin(), commands.end(), [](const auto& command) {
            return command.definition->name == "Title";
        });
        const auto description = std::find_if(commands.begin(), commands.end(), [](const auto& command) {
            return command.definition->name == "Description";
        });
        Require(title != commands.end() && title->definition->writingMode == "vertical_rl"
            && title->font == "EventTitleVertical" && title->rect.x == selected->rect.x + 642
            && title->rect.width == 48 && title->rect.height == 348
            && description != commands.end() && description->rect.x == selected->rect.x + 36,
            "Japanese title/body do not use their authored frames");
        gui::GuiTextLayoutReport report;
        const auto text = gui::BuildGuiTextQuads({*title}, assets_.Interpreter(), fonts_.Source(), report);
        Require(report.unresolvedFont == 0 && report.missingGlyphs == 0 && text.size() > 1
            && text.back().destination.y > text.front().destination.y
            && std::abs(text.back().destination.x - text.front().destination.x) <= 8,
            "real localized Japanese-template title did not render upright vertical glyphs");
        Require(!BuildQuads().empty(), "Japanese template did not render its actual resources");
        ClickOption(0);
        Require(!lastResult_ && Session().World().Revision() == revision, "template selection or preview clicked into authority");
        const auto beforeMove = panel_.ResolveWidgets(eventWindow_, context, list_);
        Press(selected->rect.x + 20, selected->rect.y + 20);
        Require(eventWindow_.IsMoving(), "selected Japanese window did not use its own drag root");
        Move(selected->rect.x + 38, selected->rect.y + 32);
        Release(selected->rect.x + 38, selected->rect.y + 32);
        const auto afterMove = panel_.ResolveWidgets(eventWindow_, context, list_);
        Require(beforeMove.size() == afterMove.size(), "Japanese drag changed the selected template tree");
        for (std::size_t index = 0; index < beforeMove.size(); ++index)
            Require(afterMove[index].rect.x == beforeMove[index].rect.x + 18
                && afterMove[index].rect.y == beforeMove[index].rect.y + 12,
                "Japanese image/title/button geometry diverged during dragging");
        Require(eventWindow_.Bind(assets_.Interpreter(), "EventWindow"), "cannot reset the template test placement");
        Open("22222", "CHC");
        Require(SubjectTag() == "CHC" && PlayerTag() == "CHC"
            && assets_.Interpreter().FindWindow("EventWindow", Context(panel_.Data()))->layoutVariant == "temp_chc",
            "declared CHC player did not select its native template");
        const auto communistCommands = panel_.BuildTextCommands(eventWindow_, Context(panel_.Data()), list_);
        const auto communistTitle = std::find_if(communistCommands.begin(), communistCommands.end(), [](const auto& command) {
            return command.definition->name == "Title";
        });
        const auto communistDescription = std::find_if(communistCommands.begin(), communistCommands.end(), [](const auto& command) {
            return command.definition->name == "Description";
        });
        Require(communistTitle != communistCommands.end() && communistTitle->definition->writingMode == "vertical_rl"
            && communistTitle->rect.x == 410 && communistTitle->rect.y == 128
            && communistDescription != communistCommands.end() && communistDescription->rect.x == 144
            && communistDescription->rect.y == 418 && !BuildQuads().empty(),
            "CHC template mixed its actual image/title/body resources or geometry");
        ClickOption(0);
        Require(!lastResult_ && Session().World().Revision() == revision, "CHC preview gained execution authority");
        Open("400", "CHI");
        Require(SubjectTag() == "CHI" && PlayerTag() == "CHI" && Dissent() == 10.0
            && assets_.Interpreter().FindWindow("EventWindow", Context(panel_.Data()))->layoutVariant == "temp_chi",
            "switching subject failed to restore the declared Chinese template and state");
    }

    void CheckVisualInteraction()
    {
        Open("22222");
        const auto option = std::find_if(widgets_.begin(), widgets_.end(), [](const auto& widget) {
            return widget.listName == "event_options" && widget.listIndex == 0;
        });
        Require(option != widgets_.end(), "native option for state verification is missing");
        const auto rectangle = option->rect;
        const auto sprite = option->spriteName;
        const auto effect = [&] {
            const auto quads = BuildQuads();
            const auto found = std::find_if(quads.begin(), quads.end(), [&](const auto& quad) {
                return quad.texture == sprite && quad.destination.x == rectangle.x && quad.destination.y == rectangle.y;
            });
            Require(found != quads.end(), "native button produced no quad");
            return found->effect;
        };
        const auto previewText = panel_.BuildTextCommands(eventWindow_, Context(panel_.Data()), list_);
        const auto previewCaption = std::find_if(previewText.begin(), previewText.end(), [](const auto& command) {
            return command.listName == "event_options" && command.listIndex == 0;
        });
        Require(previewCaption != previewText.end() && previewCaption->alignment == gui::GuiTextAlignment::Center
            && panel_.Data().ResolveBool("event.interactive") && !panel_.Data().ResolveBool("event.ready"),
            "native preview did not separate centered button interaction from effect permission");
        const auto previewRevision = Session().World().Revision();
        Move(rectangle.x + 10, rectangle.y + 10);
        Require(effect().additive[0] == 0.1f && !effect().grayscale, "native preview lost hover highlighting");
        Press(rectangle.x + 10, rectangle.y + 10);
        Require(effect().additive[0] == -0.1f, "native preview lost down highlighting");
        Release(rectangle.x + 10, rectangle.y + 10);
        Require(!lastResult_ && Session().World().Revision() == previewRevision
            && panel_.Data().ResolveBool("event.open") && resultText_.find("提交拒绝") != std::string::npos,
            "native preview click committed undefined business or hid its rejection");
        Open("400");
        CancelInput();
        Require(effect().additive[0] == 0.0f, "native up state is wrong");
        Move(rectangle.x + 10, rectangle.y + 10);
        Require(effect().additive[0] == 0.1f, "native over state did not reach the renderer");
        Press(rectangle.x + 10, rectangle.y + 10);
        Require(!eventWindow_.IsMoving() && effect().additive[0] == -0.1f, "choice press became a drag or lost its down state");
        Move(rectangle.x - 10, rectangle.y - 10);
        Require(effect().additive[0] == 0.0f, "leaving a pressed native button retained down shading");
        Release(rectangle.x - 10, rectangle.y - 10);
        Require(Dissent() == 10.0 && panel_.Data().ResolveBool("event.open"), "release outside the button submitted an effect");
        Press(rectangle.x + 10, rectangle.y + 10);
        CancelInput();
        Release(rectangle.x + 10, rectangle.y + 10);
        Require(Dissent() == 10.0, "focus cancellation retained a pending click");
        const auto before = panel_.ResolveWidgets(eventWindow_, Context(panel_.Data()), list_);
        const auto root = before.front().rect;
        Press(root.x + 50, root.y + 50);
        Require(eventWindow_.IsMoving(), "native moveable background did not start dragging");
        Move(root.x + 117, root.y + 94);
        Release(root.x + 117, root.y + 94);
        const auto after = panel_.ResolveWidgets(eventWindow_, Context(panel_.Data()), list_);
        Require(before.size() == after.size() && !eventWindow_.IsMoving(), "drag changed the native tree or did not release");
        for (std::size_t index = 0; index < before.size(); ++index)
            Require(after[index].rect.x == before[index].rect.x + 67 && after[index].rect.y == before[index].rect.y + 44,
                "native picture/button/hit geometry did not share the moved root");
        const auto text = panel_.BuildTextCommands(eventWindow_, Context(panel_.Data()), list_);
        const auto title = std::find_if(text.begin(), text.end(), [](const auto& command) { return command.definition->name == "Title"; });
        Require(title != text.end() && title->rect.x == root.x + 388 + 67 && title->rect.y == root.y + 64 + 44,
            "native title was left at its authored screen position");
        Press(root.x + 117, root.y + 94);
        CancelInput();
        Move(root.x + 150, root.y + 120);
        Require(eventWindow_.OffsetX() == 67 && eventWindow_.OffsetY() == 44, "focus cancellation left a live drag");
        Open("choices");
        ScrollToEnd();
        ClickOption(5);
        Require(Dissent() == 12.0 && lastResult_, "dragged/scrolling options no longer shared click geometry");
        Open("guard");
        const auto disabled = BuildQuads();
        Require(std::any_of(disabled.begin(), disabled.end(), [&](const auto& quad) {
            return quad.texture == sprite && quad.effect.grayscale;
        }), "native disabled state did not use the source shader's luminance");
        Load();
    }

    kernel::AlgorithmExecutionPolicy Policy() const
    {
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = worldDate_ ? 131072 : 512;
        return policy;
    }

    static bool SameWidget(const gui::GuiResolvedWidget& first, const gui::GuiResolvedWidget& second)
    {
        return first.definition && first.definition == second.definition && first.listName == second.listName
            && first.listItemId == second.listItemId && first.listIndex == second.listIndex;
    }

    gui::GuiLayoutContext Context(const gui::GuiDataRegistry& data, kernel::EntityId player = {})
    {
        auto context = data.MakeLayoutContext();
        context.textureSize = [this](std::string_view name, int& width, int& height) { return TextureSize(name, width, height); };
        context.localizationResolver = [this](std::string_view key) {
            return Localize(key);
        };
        const auto resolve = context.textResolver;
        const auto evaluate = context.conditionEvaluator;
        const auto playerTag = EntityTag(player ? player : player_);
        context.conditionEvaluator = [this, evaluate, playerTag](std::string_view condition) {
            return templateGroups_.Contains(condition) ? templateGroups_.Matches(condition, playerTag)
                : evaluate && evaluate(condition);
        };
        context.textResolver = [this, resolve](std::string_view key) {
            auto value = resolve ? resolve(key) : std::string{};
            if (key == "event.fields.picture" && (value.empty() || assets_.Interpreter().ResolveTexture(value, "Dillen-Game/presentation").empty()))
                return std::string("dillen_event_no_image");
            return value;
        };
        if (&data == &panel_.Data() && eventWindow_.Name() == "diplomatic_decision_entry")
        {
            auto hostContext = context;
            hostContext.textureSize = {};
            hostContext.hasRootClientRect = true;
            hostContext.rootClientRect = {0, 0, frameWidth, frameHeight};
            const auto host = assets_.Interpreter().ResolveWindowLayout("country_diplomacy", hostContext);
            const auto anchor = std::find_if(host.begin(), host.end(), [](const auto& widget) {
                return widget.definition && widget.definition->name == "decisions_listbox";
            });
            Require(anchor != host.end(), "native Decision list position is missing");
            context.windowOffsetX = anchor->rect.x;
            context.windowOffsetY = anchor->rect.y;
        }
        return context;
    }

    const kernel::MechanismValue& State(const std::string& entityName, const std::string& typeName,
        const std::string& componentName, const std::string& fieldName) const
    {
        const auto type = kernel::StableEntityTypeId(typeName);
        const auto entity = kernel::StableEntityId(kernel::StableEntityDefinitionId(type, entityName));
        const auto component = kernel::StableComponentTypeId(componentName);
        const auto slot = Session().Catalog().ResolveComponentFieldSlot(component, 1, fieldName);
        const auto* record = Session().World().Components().Find(entity, component);
        Require(slot.has_value() && record, "explicit test state field is missing");
        return record->values.at(slot->value);
    }

    double Dissent() const
    {
        return std::get<double>(SubjectState("dillen.country.sentiment", "dissent").data);
    }

    std::string WorldStatus() const
    {
        std::ostringstream status;
        status << (worldDate_ ? "Native historical world" : "Isolated test world")
            << " | entities=" << Session().World().Entities().All().size()
            << " | revision=" << Session().World().Revision() << " | subject=" << SubjectTag();
        const auto component = kernel::StableComponentTypeId("dillen.country.sentiment");
        const auto slot = Session().Catalog().ResolveComponentFieldSlot(component, 1, "dissent");
        const auto* record = Session().World().Components().Find(subject_, component);
        status << " | dissent=";
        if (slot && record && std::holds_alternative<double>(record->values.at(slot->value).data))
            status << std::get<double>(record->values.at(slot->value).data);
        else status << "missing";
        if (worldDate_)
        {
            host::WorldClockReading clock;
            std::string clockMessage;
            Require(host::ReadWorldClock(Session().Runtime(), apps::NativeWorldClockBinding(), clock, clockMessage), clockMessage);
            status << " | date=" << clock.date.year << '.' << clock.date.month << '.' << clock.date.day
                << " | hour=" << clock.date.unit << " | tick=" << clock.tick;
            const auto values = kernel::StableComponentTypeId("dillen.country.political_values");
            const auto* political = Session().World().Components().Find(subject_, values);
            const auto field = Session().Catalog().ResolveComponentFieldSlot(values, 1, "values");
            const auto* members = political && field
                ? std::get_if<kernel::MechanismValue::Object>(&political->values.at(field->value).data) : nullptr;
            for (const auto* name : {"neutrality", "national_unity"})
            {
                status << " | " << name << '=';
                if (members && members->count(name) && std::holds_alternative<double>(members->at(name).data))
                    status << std::get<double>(members->at(name).data);
                else status << "missing";
            }
            apps::NativeWorldInspector inspector(Session());
            const auto world = apps::NativeWorldClockBinding().entity;
            status << " | supply=" << inspector.Text(inspector.Field(world, "dillen.supply.world", "mode"))
                << '/' << inspector.Text(inspector.Field(world, "dillen.supply.world", "status"));
        }
        if (unifiedSession_)
            status << " | session=" << sessionGeneration_ << " | player=" << initialSubject_
                << " | map_revision=" << sessionMap_.Stamp().revision << " | map_entities=" << sessionMap_.Resolved();
        return status.str();
    }

    double PoliticalValue(const std::string& name) const
    {
        const auto& values = std::get<kernel::MechanismValue::Object>(SubjectState("dillen.country.political_values", "values").data);
        Require(values.count(name) && std::holds_alternative<double>(values.at(name).data), "explicit political value is missing: " + name);
        return std::get<double>(values.at(name).data);
    }

    const kernel::MechanismValue& SubjectState(const std::string& componentName, const std::string& fieldName) const
    {
        return EntityState(subject_, componentName, fieldName);
    }

    const kernel::MechanismValue& EntityState(kernel::EntityId entity, const std::string& componentName, const std::string& fieldName) const
    {
        const auto component = kernel::StableComponentTypeId(componentName);
        const auto slot = Session().Catalog().ResolveComponentFieldSlot(component, 1, fieldName);
        const auto* record = Session().World().Components().Find(entity, component);
        Require(slot.has_value() && record, "declared caller state is missing");
        return record->values.at(slot->value);
    }

    std::string SubjectTag() const
    {
        return EntityTag(subject_);
    }

    std::string PlayerTag() const
    {
        return EntityTag(player_);
    }

    std::string EntityTag(kernel::EntityId entity) const
    {
        if (Session().World().Entities().All().at(entity).type == kernel::StableEntityTypeId("dillen.map.region"))
            return "province:" + std::to_string(std::get<std::int64_t>(EntityState(entity, "dillen.map.geography", "source_id").data));
        return std::get<std::string>(EntityState(entity, "dillen.country.identity", "source_tag").data);
    }

    static std::string TestEventTag(const parser::NativeInteraction& interaction)
    {
        std::set<std::string> tags;
        std::function<void(const parser::NativePredicate&)> collect = [&](const auto& predicate) {
            if (predicate.kind == parser::NativePredicateKind::All)
            {
                for (const auto& child : predicate.children) collect(child);
                return;
            }
            if (predicate.kind != parser::NativePredicateKind::Atom || !predicate.entry) return;
            const auto& entry = *predicate.entry;
            if (!entry.key || entry.relation != syntax::RelationOperator::Assign || !entry.value
                || entry.value->kind != syntax::NodeKind::Scalar) return;
            auto key = std::string(entry.key->text);
            if (interaction.layout.caseInsensitive)
                std::transform(key.begin(), key.end(), key.begin(), [](unsigned char character) {
                    return static_cast<char>(std::tolower(character));
                });
            if (key != "tag") return;
            auto value = std::string(entry.value->scalar.text);
            if (entry.value->scalar.kind == syntax::TokenKind::QuotedString) value = syntax::DecodeQuotedString(value);
            Require(!value.empty(), "empty required root tag in test Event at line " + std::to_string(entry.span.begin.line));
            tags.insert(std::move(value));
        };
        for (const auto& field : interaction.fields)
            if (field.role == parser::NativeInteractionFieldRole::Predicate && field.predicate) collect(*field.predicate);
        Require(tags.size() <= 1, "conflicting required root tags in test Event; specify subject_tag explicitly");
        return tags.empty() ? std::string{} : *tags.begin();
    }

    kernel::EntityId FindSubject(const std::string& tag, const host::StandaloneSession* source = nullptr) const
    {
        const auto& session = source ? *source : Session();
        const bool province = tag.rfind("province:", 0) == 0;
        std::int64_t provinceNumber = 0;
        if (province)
        {
            const auto parsed = std::from_chars(tag.data() + 9, tag.data() + tag.size(), provinceNumber);
            Require(parsed.ec == std::errc{} && parsed.ptr == tag.data() + tag.size() && provinceNumber > 0,
                "province subject must use province:<positive id>");
        }
        const auto component = kernel::StableComponentTypeId(province ? "dillen.map.geography" : "dillen.country.identity");
        const auto slot = session.Catalog().ResolveComponentFieldSlot(component, 1, province ? "source_id" : "source_tag");
        Require(slot.has_value(), "subject identity schema is missing");
        kernel::EntityId selected;
        for (const auto& entity : session.World().Entities().All())
        {
            if (entity.second.type != kernel::StableEntityTypeId(province ? "dillen.map.region" : "dillen.country")) continue;
            const auto* record = session.World().Components().Find(entity.first, component);
            if (!record || record->values.at(slot->value) != (province ? kernel::MechanismValue(provinceNumber) : kernel::MechanismValue(tag))) continue;
            Require(!selected, "ambiguous test-world subject tag: " + tag);
            selected = entity.first;
        }
        Require(static_cast<bool>(selected), "no declared test-world subject for tag: " + tag);
        return selected;
    }

    bool FlagSet() const
    {
        const auto& flags = std::get<kernel::MechanismValue::Object>(
            State("sample.event.world", "dillen.world.state", "dillen.script.flags", "flags").data);
        return flags.find("new_core_native_event_probe_result") != flags.end();
    }

    bool Handle(const gui::GuiActionContext& action)
    {
        if (Loading()) return false;
        if (action.phase != "click") return false;
        if (unifiedSession_ && action.action == "session.open") { Open("1001"); return true; }
        if (unifiedSession_ && action.action == "session.close") { panel_.Close(); return true; }
        if (unifiedSession_ && action.action == "session.restart")
        {
            NewGame(std::to_string(worldDate_->year) + "." + std::to_string(worldDate_->month) + "." + std::to_string(worldDate_->day), initialSubject_);
            return true;
        }
        if (unifiedSession_ && action.action == "session.gaps")
        {
            console_.Print(InitializationGaps());
            console_.Toggle();
            return true;
        }
        if (unifiedSession_ && action.action == "session.audit")
        {
            const auto summary = apps::NativeWorldInspector(Session()).Audit().Summary();
            resultText_ = summary;
            console_.Print(summary);
            return true;
        }
        if (unifiedSession_ && action.action == "session.player") { inspected_ = player_; return true; }
        if (action.action == "event.choose")
        {
            auto policy = Policy();
            if (budgetFailure_) policy.instructionBudget = 2;
            lastAction_ = action;
            lastResult_ = panel_.Submit(action, Session().Runtime(), Session().World().Tick(), policy);
            resultText_ = lastResult_ ? "提交成功；本次事件面板已关闭。"
                : "提交拒绝：" + (!lastResult_.effects.message.empty() ? lastResult_.effects.message : lastResult_.precondition.message);
            if (!lastResult_) console_.Print(resultText_ + " | " + currentSource_);
            std::cout << "Event " << selection_ << ": " << (lastResult_ ? "committed" : "rejected") << "; " << WorldStatus() << '\n';
            return true;
        }
        const std::map<std::string, std::string> selections = {{"test.open400", "400"}, {"test.open401", "401"},
            {"test.openguard", "guard"}, {"test.openchoices", "choices"}, {"test.openflags", "20990001"}, {"test.openundefined", "undefined"}};
        const auto selected = selections.find(action.action);
        if (selected != selections.end()) Open(selected->second);
        else if (action.action == "test.reset") Load();
        else if (action.action == "test.budget") budgetFailure_ = !budgetFailure_;
        else if (action.action == "test.refresh")
        {
            panel_.Refresh(Session().Runtime(), Policy());
            resultText_ = selection_ == "undefined" ? undefinedDiagnostic_
                : panel_.Message().empty() ? "当前资格通过。" : "当前资格未通过：" + panel_.Message();
        }
        else return false;
        return true;
    }

    void ClickControl(const std::string& name)
    {
        Click([&](const auto& widget) { return widget.definition && widget.definition->name == name; });
    }

    void ClickOption(int index)
    {
        Click([&](const auto& widget) { return widget.listName == "event_options" && widget.listIndex == index; });
    }

    template<class Predicate>
    void Click(Predicate predicate)
    {
        const auto found = std::find_if(widgets_.begin(), widgets_.end(), predicate);
        Require(found != widgets_.end() && found->visible, "test click target is not visible");
        const int mouseX = found->rect.x + found->rect.width / 2;
        const int top = found->hasClipRect ? std::max(found->rect.y, found->clipRect.y) : found->rect.y;
        const int bottom = found->hasClipRect ? std::min(found->rect.y + found->rect.height, found->clipRect.y + found->clipRect.height)
            : found->rect.y + found->rect.height;
        Press(mouseX, (top + bottom) / 2);
        Release(mouseX, (top + bottom) / 2);
    }

    void Upload(const std::string& name)
    {
        const auto& texture = textures_.at(name);
        std::string message;
        Require(renderer_.UploadTexture(name, texture.width, texture.height, texture.rgba, message), message);
    }

    bool TextureSize(std::string_view name, int& width, int& height)
    {
        const std::string key(name);
        auto found = textures_.find(key);
        if (found == textures_.end())
        {
            const auto path = assets_.Interpreter().ResolveTexture(key, "Dillen-Game/presentation");
            if (path.empty()) return false;
            Texture texture;
            if (path.extension() == ".tga" || path.extension() == ".TGA")
            {
                auto image = presentation::LoadTga(path.string());
                Require(static_cast<bool>(image), image.message);
                texture = {static_cast<int>(image.width), static_cast<int>(image.height), std::move(image.rgba)};
            }
            else
            {
                auto image = presentation::LoadDds(path.string());
                Require(static_cast<bool>(image), image.message);
                texture = {static_cast<int>(image.width), static_cast<int>(image.height), std::move(image.rgba)};
            }
            found = textures_.emplace(key, std::move(texture)).first;
            if (renderer_.IsOpen()) Upload(key);
        }
        width = found->second.width;
        height = found->second.height;
        return true;
    }

    std::vector<gui::GuiDrawQuad> BuildQuads()
    {
        gui::GuiDrawListContext draw;
        draw.textureSize = [this](std::string_view name, int& width, int& height) { return TextureSize(name, width, height); };
        draw.inputState = &input_;
        draw.spriteEffect = [this](const auto& resource, auto state, auto& effect) {
            auto found = buttonEffects_.find(resource.effectFile);
            if (found == buttonEffects_.end())
            {
                const auto path = assets_.Interpreter().ResolveAssetPath(resource.effectFile, "Dillen-Game/presentation");
                presentation::GuiButtonStateEffect loaded;
                std::string message;
                Require(presentation::LoadGuiButtonStateEffect(path, loaded, message), message);
                found = buttonEffects_.emplace(resource.effectFile, loaded).first;
            }
            effect = found->second.Sample(state);
            return true;
        };
        gui::GuiDrawListReport drawReport;
        auto quads = gui::BuildGuiDrawList(assets_.Interpreter(), gui::BuildGuiRenderQueue(widgets_, {}), draw, drawReport);
        Require(drawReport.unresolvedTexture == 0, "an authored picture cannot be resolved");
        Require(drawReport.unresolvedEffect == 0, "an authored sprite effect cannot be resolved");
        auto commands = background_.BuildTextCommands(Context(data_));
        if (unifiedSession_)
        {
            const auto sessionText = sessionControls_.BuildTextCommands(Context(data_));
            commands.insert(commands.end(), sessionText.begin(), sessionText.end());
        }
        if (!worldDate_)
        {
            const auto controls = controls_.BuildTextCommands(Context(data_));
            commands.insert(commands.end(), controls.begin(), controls.end());
        }
        const auto eventText = panel_.BuildTextCommands(eventWindow_, Context(panel_.Data()), list_);
        commands.insert(commands.end(), eventText.begin(), eventText.end());
        const auto consoleText = consoleWindow_.BuildTextCommands(Context(data_));
        commands.insert(commands.end(), consoleText.begin(), consoleText.end());
        const auto source = fonts_.Source();
        gui::GuiTextLayoutReport textReport;
        const auto text = gui::BuildGuiTextQuads(commands, assets_.Interpreter(), source, textReport);
        if (textReport.unresolvedFont || textReport.missingGlyphs)
            for (const auto& command : commands)
            {
                gui::GuiTextLayoutReport detail;
                gui::BuildGuiTextQuads({command}, assets_.Interpreter(), source, detail);
                if (detail.unresolvedFont || detail.missingGlyphs)
                    throw std::runtime_error("font resolution failed for " + command.font + " / "
                        + command.definition->name + ": " + command.text);
            }
        Require(textReport.unresolvedFont == 0 && textReport.missingGlyphs == 0 && (commands.empty() || !text.empty()),
            "test text cannot draw every glyph with its declared real font");
        quads.insert(quads.end(), text.begin(), text.end());
        std::stable_sort(quads.begin(), quads.end(), [](const auto& first, const auto& second) { return first.zOrder < second.zOrder; });
        return quads;
    }

    std::optional<parser::NativeStateDate> worldDate_;
    std::string initialSubject_;
    std::unique_ptr<host::StandaloneSession> session_ = std::make_unique<host::StandaloneSession>();
    std::future<std::unique_ptr<host::StandaloneSession>> restart_;
    parser::NativeStateDate pendingDate_;
    std::string pendingPlayer_;
    bool unifiedSession_ = false;
    std::uint64_t sessionGeneration_ = 0;
    SessionMap sessionMap_;
    presentation::GuiAssetCatalog assets_;
    FontBackend fonts_;
    presentation::gl::GuiRenderer renderer_;
    adapter::NativeInteractionPanel panel_;
    gui::GuiConditionGroups templateGroups_;
    kernel::EntityId subject_;
    kernel::EntityId player_;
    kernel::EntityId inspected_;
    gui::GuiWindowRuntime eventWindow_, controls_, background_;
    gui::GuiWindowRuntime sessionControls_;
    gui::GuiWindowRuntime consoleWindow_;
    presentation::DebugConsole console_;
    presentation::LocalisationCsvCatalog localisation_;
    std::vector<std::shared_ptr<const parser::NativeSourceDocument>> nativeDocuments_;
    gui::GuiDataRegistry data_;
    gui::GuiEventRouter router_;
    gui::GuiLuaActionBridge bridge_;
    gui::GuiRuntimeInputState input_;
    gui::GuiListRuntimeState list_;
    gui::GuiActionContext lastAction_;
    runtime::SemanticTransactionResult lastResult_;
    std::vector<gui::GuiResolvedWidget> widgets_;
    std::vector<gui::GuiResolvedWidget> mapBlockers_;
    bool mapDragging_ = false, mapPressed_ = false;
    int mapMouseX_ = 0, mapMouseY_ = 0;
    std::map<std::string, Texture> textures_;
    std::map<std::string, presentation::GuiButtonStateEffect> buttonEffects_;
    std::string selection_, resultText_, undefinedDiagnostic_, currentSource_;
    bool budgetFailure_ = false;
};

fs::path Repository(fs::path start)
{
    start = fs::absolute(start);
    while (!start.empty())
    {
        if (fs::is_directory(start / "Dillen-Game") && fs::is_directory(start / "Project-Dillen")) return start;
        const auto parent = start.parent_path();
        if (parent == start) break;
        start = parent;
    }
    throw std::runtime_error("cannot find repository root; use --repo-root <path>");
}

}

int main(int argumentCount, char** arguments)
{
    try
    {
        bool check = false;
        bool smoke = false;
        bool unifiedSession = false;
        bool sessionCheck = false;
        bool sessionSmoke = false;
        bool keepSmokeWindow = false;
        bool lifecycleSmoke = false;
        bool militarySmoke = false;
        bool assemblySmoke = false;
        bool militaryFoundationsSmoke = false;
        bool modifierReadingsSmoke = false;
        bool landCombatSmoke = false;
        bool constructionSmoke = false;
        bool researchSmoke = false;
        bool roundNineSmoke = false;
        bool roundNineRecheckSmoke = false;
        bool roundNineCloseoutSmoke = false;
        bool roundNineResearchSmoke = false;
        bool roundTenSmoke = false;
        bool roundElevenSmoke = false;
        bool simulationSmoke = false;
        std::optional<parser::NativeStateDate> worldDate;
        std::string initialSubject = "CHI";
        fs::path repository = fs::current_path();
        for (int index = 1; index < argumentCount; ++index)
        {
            const std::string argument = arguments[index];
            if (argument == "--check") check = true;
            else if (argument == "--smoke") smoke = true;
            else if (argument == "--session") unifiedSession = true;
            else if (argument == "--session-check") { unifiedSession = true; sessionCheck = true; check = true; }
            else if (argument == "--session-smoke") { unifiedSession = true; sessionSmoke = true; }
            else if (argument == "--keep-smoke-window") keepSmokeWindow = true;
            else if (argument == "--lifecycle-smoke") { unifiedSession = true; sessionSmoke = true; lifecycleSmoke = true; }
            else if (argument == "--military-smoke") { unifiedSession = true; sessionSmoke = true; militarySmoke = true; }
            else if (argument == "--round5-smoke") { unifiedSession = true; sessionSmoke = true; militarySmoke = true; assemblySmoke = true; }
            else if (argument == "--round6-foundations-smoke" || argument == "--round6-smoke") { unifiedSession = true; sessionSmoke = true; militaryFoundationsSmoke = true; }
            else if (argument == "--round7-readings-smoke") { unifiedSession = true; sessionSmoke = true; modifierReadingsSmoke = true; }
            else if (argument == "--round7-combat-smoke") { unifiedSession = true; sessionSmoke = true; landCombatSmoke = true; }
            else if (argument == "--round8-construction-smoke") { unifiedSession = true; sessionSmoke = true; constructionSmoke = true; }
            else if (argument == "--round8-research-smoke") { unifiedSession = true; sessionSmoke = true; researchSmoke = true; }
            else if (argument == "--round9-smoke") { unifiedSession = true; sessionSmoke = true; roundNineSmoke = true; }
            else if (argument == "--round9-recheck-smoke") { unifiedSession = true; sessionSmoke = true; roundNineSmoke = true; roundNineRecheckSmoke = true; }
            else if (argument == "--round9-closeout-smoke") { unifiedSession = true; sessionSmoke = true; roundNineSmoke = true; roundNineRecheckSmoke = true; roundNineCloseoutSmoke = true; }
            else if (argument == "--round10-diplomacy-smoke") { unifiedSession = true; sessionSmoke = true; roundTenSmoke = true; }
            else if (argument == "--round11-policy-smoke") { unifiedSession = true; sessionSmoke = true; roundElevenSmoke = true; }
            else if (argument == "--round9-research-smoke") { unifiedSession = true; sessionSmoke = true; researchSmoke = true; roundNineResearchSmoke = true; }
            else if (argument == "--simulation-smoke") { unifiedSession = true; sessionSmoke = true; simulationSmoke = true; }
            else if (argument == "--world" && index + 1 < argumentCount)
            {
                parser::NativeStateDate date;
                Require(apps::ParseNativeWorldDate(arguments[++index], date), "world date requires positive year.month.day");
                worldDate = date;
            }
            else if (argument == "--subject" && index + 1 < argumentCount) initialSubject = arguments[++index];
            else if (argument == "--repo-root" && index + 1 < argumentCount) repository = arguments[++index];
            else throw std::runtime_error("usage: dillen_event_test [--repo-root <path>] [--world <date>] [--subject <tag>] [--check | --smoke | --session | --session-check | --session-smoke | --lifecycle-smoke]");
        }
        Require(!(check && smoke), "choose --check or --smoke, not both");
        Require(!(worldDate && smoke), "fixture smoke actions cannot run against the historical world");
        Require(!unifiedSession || worldDate.has_value(), "--session requires an explicit --world date and country --subject");
        Require(!sessionSmoke || (!check && !smoke), "session smoke cannot be combined with other checks");
        Require(!unifiedSession || !check || sessionCheck, "use --session-check for the unified world");
        fs::current_path(Repository(repository));
        EventTest application(worldDate, initialSubject, unifiedSession);
        application.Load();
        if (sessionCheck) application.CheckSession();
        else if (check || smoke) application.Check();
        if (check) return 0;
        if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        const std::string windowTitle = worldDate
            ? "Dillen Native World - " + std::to_string(worldDate->year) + "." + std::to_string(worldDate->month)
                + "." + std::to_string(worldDate->day) + " - " + initialSubject
            : "Dillen Event Interactive Test";
        SDL_Window* window = unifiedSession ? application.OpenSessionWindow()
            : SDL_CreateWindow(windowTitle.c_str(), frameWidth, frameHeight,
                SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | (smoke ? SDL_WINDOW_HIDDEN : 0));
        if (!window)
        {
            const std::string message = SDL_GetError();
            SDL_Quit();
            throw std::runtime_error(message);
        }
        SDL_GLContext context = unifiedSession ? SDL_GL_GetCurrentContext() : SDL_GL_CreateContext(window);
        if (!context)
        {
            const std::string message = SDL_GetError();
            SDL_DestroyWindow(window);
            SDL_Quit();
            throw std::runtime_error(message);
        }
        int result = 0;
        try
        {
            auto clearColor = reinterpret_cast<void (*)(float, float, float, float)>(SDL_GL_GetProcAddress("glClearColor"));
            auto clear = reinterpret_cast<void (*)(unsigned int)>(SDL_GL_GetProcAddress("glClear"));
            auto viewport = reinterpret_cast<void (*)(int, int, int, int)>(SDL_GL_GetProcAddress("glViewport"));
            auto readPixels = reinterpret_cast<void (*)(int, int, int, int, unsigned int, unsigned int, void*)>(SDL_GL_GetProcAddress("glReadPixels"));
            Require(clearColor && clear && viewport && readPixels, "OpenGL entry points are unavailable");
            application.OpenRenderer();
            SDL_GL_SetSwapInterval(1);
            if (smoke) { application.Open("choices"); application.ScrollToEnd(); }
            bool running = true;
            int smokePhase = 0;
            while (running)
            {
                application.PollRestart();
                int windowWidth = frameWidth, windowHeight = frameHeight;
                SDL_GetWindowSize(window, &windowWidth, &windowHeight);
                const auto mouseX = [&](float coordinate) { return static_cast<int>(std::lround(coordinate * frameWidth / std::max(1, windowWidth))); };
                const auto mouseY = [&](float coordinate) { return static_cast<int>(std::lround(coordinate * frameHeight / std::max(1, windowHeight))); };
                SDL_Event event;
                while (SDL_PollEvent(&event))
                {
                    if (event.type == SDL_EVENT_QUIT) running = false;
                    else if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_GRAVE)
                    {
                        if (!event.key.repeat)
                        {
                            application.ToggleConsole();
                            SDL_CaptureMouse(false);
                            if (application.ConsoleOpen()) SDL_StartTextInput(window);
                            else SDL_StopTextInput(window);
                        }
                    }
                    else if (event.type == SDL_EVENT_TEXT_INPUT && application.ConsoleOpen())
                    {
                        const std::string_view text(event.text.text);
                        if (text != "~" && text != "`") application.ConsoleText(text);
                    }
                    else if (event.type == SDL_EVENT_KEY_DOWN && application.ConsoleOpen())
                    {
                        application.ConsoleKey(event.key.key);
                        if (!application.ConsoleOpen()) SDL_StopTextInput(window);
                    }
                    else if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE) running = false;
                    else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
                    {
                        application.CancelInput();
                        SDL_CaptureMouse(false);
                    }
                    else if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED && application.ConsoleOpen()) SDL_StartTextInput(window);
                    else if (application.ConsoleOpen()) continue;
                    else if (event.type == SDL_EVENT_MOUSE_MOTION) application.Move(mouseX(event.motion.x), mouseY(event.motion.y));
                    else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)
                    {
                        application.Press(mouseX(event.button.x), mouseY(event.button.y));
                        SDL_CaptureMouse(true);
                    }
                    else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT)
                    {
                        application.Release(mouseX(event.button.x), mouseY(event.button.y));
                        SDL_CaptureMouse(false);
                    }
                    else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN
                        && (event.button.button == SDL_BUTTON_RIGHT || event.button.button == SDL_BUTTON_MIDDLE))
                        SDL_CaptureMouse(application.BeginMapDrag(mouseX(event.button.x), mouseY(event.button.y)));
                    else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP
                        && (event.button.button == SDL_BUTTON_RIGHT || event.button.button == SDL_BUTTON_MIDDLE))
                    {
                        application.EndMapDrag();
                        SDL_CaptureMouse(false);
                    }
                    else if (event.type == SDL_EVENT_MOUSE_WHEEL)
                    {
                        const float direction = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
                        application.Scroll(mouseX(event.wheel.mouse_x), mouseY(event.wheel.mouse_y), static_cast<int>(std::lround(-event.wheel.y * direction * 40)));
                    }
                }
                int pixelWidth = 0, pixelHeight = 0;
                SDL_GetWindowSizeInPixels(window, &pixelWidth, &pixelHeight);
                if (pixelWidth <= 0 || pixelHeight <= 0) { SDL_Delay(20); continue; }
                viewport(0, 0, pixelWidth, pixelHeight);
                clearColor(0.05f, 0.07f, 0.10f, 1.0f);
                clear(0x00004000);
                application.Draw(pixelWidth, pixelHeight);
                if (sessionSmoke)
                {
                    if (smokePhase == 0)
                    {
                        SDL_GL_SwapWindow(window);
                        if (roundNineSmoke || roundNineResearchSmoke)
                        {
                            SDL_SetWindowTitle(window, "Dillen Round 9 - Integration Checks Running");
                            if (!roundNineRecheckSmoke) application.CheckRoundNineReadDependencies();
                        }
                        if (roundElevenSmoke)
                        {
                            SDL_SetWindowTitle(window, "Dillen Round 11 - Policy Checks Running");
                            try
                            {
                                application.CheckRoundElevenPolicies();
                                SDL_SetWindowTitle(window, "Dillen Round 11 - Policy Baseline / Planners Pending");
                            }
                            catch (const std::exception& error)
                            {
                                if (!keepSmokeWindow) throw;
                                result = 1;
                                std::cerr << "ROUND11 POLICY FAILED: " << error.what() << std::endl;
                                SDL_SetWindowTitle(window, "Dillen Round 11 - FAILED - Inspection Only");
                            }
                        }
                        else if (roundTenSmoke)
                        {
                            SDL_SetWindowTitle(window, "Dillen Round 10 - Diplomacy Checks Running");
                            try
                            {
                                application.CheckRoundTenDiplomacy();
                                SDL_SetWindowTitle(window, "Dillen Round 10 - Access / Separate Peace Checkpoint");
                            }
                            catch (const std::exception& error)
                            {
                                if (!keepSmokeWindow) throw;
                                result = 1;
                                std::cerr << "ROUND10 DIPLOMACY FAILED: " << error.what() << std::endl;
                                SDL_SetWindowTitle(window, "Dillen Round 10 - FAILED - Inspection Only");
                            }
                        }
                        else if (roundNineSmoke)
                        {
                            try
                            {
                                application.CheckRoundNineIntegration(roundNineRecheckSmoke, roundNineCloseoutSmoke);
                                SDL_SetWindowTitle(window, roundNineRecheckSmoke ? "Dillen Round 9 - Remaining Checks" : "Dillen Round 9 - Integration Checkpoint");
                            }
                            catch (const std::exception& error)
                            {
                                if (!keepSmokeWindow) throw;
                                result = 1;
                                std::cerr << "ROUND9 INTEGRATION FAILED: " << error.what()
                                    << "; keeping the inspection window, exit status remains failure." << std::endl;
                                SDL_SetWindowTitle(window, "Dillen Round 9 - Integration FAILED - Inspection Only");
                            }
                        }
                        else if (constructionSmoke) { application.CheckPortGeography(); application.CheckResearchConditions(); application.CheckPassage(); application.CheckCrossings(); application.CheckLandCombat(); application.CheckConstruction(); SDL_SetWindowTitle(window, "Dillen Round 8 - Province Construction Checkpoint"); }
                        else if (researchSmoke) { application.CheckResearchConditions(); SDL_SetWindowTitle(window, roundNineResearchSmoke ? "Dillen Round 9 - Research Dependency Integration" : "Dillen Round 8 - Historical Research Checkpoint"); }
                        else if (landCombatSmoke) { application.CheckPassage(); application.CheckCrossings(); application.CheckLandCombat(); }
                        else if (modifierReadingsSmoke) application.CheckModifierReadings();
                        else if (militaryFoundationsSmoke) application.CheckMilitaryFoundations();
                        else if (assemblySmoke) application.CheckRuntimeAssemblies();
                        else if (simulationSmoke) application.CheckSimulation();
                        else if (militarySmoke) application.CheckMilitary();
                        else if (lifecycleSmoke) application.CheckLifecycle();
                        else application.CheckSession();
                        smokePhase = 1;
                        continue;
                    }
                    std::vector<std::uint8_t> capture(static_cast<std::size_t>(pixelWidth) * pixelHeight * 4);
                    readPixels(0, 0, pixelWidth, pixelHeight, 0x1908, 0x1401, capture.data());
                    const auto stride = static_cast<std::size_t>(pixelWidth) * 4;
                    bool varied = false;
                    for (std::size_t offset = 4; offset < capture.size(); offset += 4)
                        if (capture[offset] != capture[0] || capture[offset + 1] != capture[1] || capture[offset + 2] != capture[2]) { varied = true; break; }
                    Require(varied, "session window produced an empty framebuffer");
                    for (int row = 0; row < pixelHeight / 2; ++row)
                        std::swap_ranges(capture.begin() + row * stride, capture.begin() + (row + 1) * stride,
                            capture.begin() + (pixelHeight - 1 - row) * stride);
                    auto* surface = SDL_CreateSurfaceFrom(pixelWidth, pixelHeight, SDL_PIXELFORMAT_RGBA32, capture.data(), pixelWidth * 4);
                    Require(surface != nullptr, "cannot capture session framebuffer");
                    const auto capturePath = roundElevenSmoke
                        ? (result != 0
                            ? (smokePhase == 1 ? "Project-Dillen/build-render/round11-rejected.bmp" : "Project-Dillen/build-render/round11-rejected-map.bmp")
                            : (smokePhase == 1 ? "Project-Dillen/build-render/round11-policy.bmp" : "Project-Dillen/build-render/round11-policy-map.bmp"))
                        : roundTenSmoke
                        ? (result != 0
                            ? (smokePhase == 1 ? "Project-Dillen/build-render/round10-rejected.bmp" : "Project-Dillen/build-render/round10-rejected-map.bmp")
                            : (smokePhase == 1 ? "Project-Dillen/build-render/round10-diplomacy.bmp" : "Project-Dillen/build-render/round10-diplomacy-map.bmp"))
                        : roundNineResearchSmoke
                        ? (smokePhase == 1 ? "Project-Dillen/build-render/round9-research.bmp" : "Project-Dillen/build-render/round9-research-country.bmp")
                        : roundNineSmoke
                        ? (result != 0
                            ? (smokePhase == 1 ? "Project-Dillen/build-render/round9-rejected.bmp" : "Project-Dillen/build-render/round9-rejected-country.bmp")
                            : roundNineRecheckSmoke
                            ? (smokePhase == 1 ? "Project-Dillen/build-render/round9-recheck.bmp" : "Project-Dillen/build-render/round9-recheck-country.bmp")
                            : (smokePhase == 1 ? "Project-Dillen/build-render/round9-integration.bmp" : "Project-Dillen/build-render/round9-integration-country.bmp"))
                        : researchSmoke
                        ? (smokePhase == 1 ? "Project-Dillen/build-render/round8-research.bmp" : "Project-Dillen/build-render/round8-research-country.bmp")
                        : constructionSmoke
                        ? (smokePhase == 1 ? "Project-Dillen/build-render/round8-construction.bmp" : "Project-Dillen/build-render/round8-construction-country.bmp")
                        : landCombatSmoke
                        ? (smokePhase == 1 ? "Project-Dillen/build-render/round7-combat.bmp" : "Project-Dillen/build-render/round7-combat-map.bmp")
                        : modifierReadingsSmoke
                        ? (smokePhase == 1 ? "Project-Dillen/build-render/round7-readings.bmp" : "Project-Dillen/build-render/round7-readings-map.bmp")
                        : militaryFoundationsSmoke
                        ? (smokePhase == 1 ? "Project-Dillen/build-render/round6-movement.bmp" : "Project-Dillen/build-render/round6-movement-map.bmp")
                        : assemblySmoke
                        ? (smokePhase == 1 ? "Project-Dillen/build-render/round5-assembly.bmp" : "Project-Dillen/build-render/round5-assembly-map.bmp")
                        : simulationSmoke
                        ? (smokePhase == 1 ? "Project-Dillen/build-render/round4-simulation.bmp" : "Project-Dillen/build-render/round4-simulation-map.bmp")
                        : militarySmoke
                        ? (smokePhase == 1 ? "Project-Dillen/build-render/round3-military-war.bmp" : "Project-Dillen/build-render/round3-military-map.bmp")
                        : lifecycleSmoke
                        ? (smokePhase == 1 ? "Project-Dillen/build-render/round2-lifecycle-event.bmp" : "Project-Dillen/build-render/round2-lifecycle-map.bmp")
                        : (smokePhase == 1 ? "Project-Dillen/build-render/round1-session-event.bmp" : "Project-Dillen/build-render/round1-session-map.bmp");
                    const bool saved = SDL_SaveBMP(surface, capturePath);
                    SDL_DestroySurface(surface);
                    Require(saved, "cannot save session window evidence");
                    if (smokePhase == 1)
                    {
                        application.ToggleConsole();
                        application.ConsoleText("close");
                        application.ConsoleKey(SDLK_RETURN);
                        application.ConsoleKey(SDLK_ESCAPE);
                        if (constructionSmoke || researchSmoke || roundNineSmoke)
                        {
                            application.ToggleConsole();
                            application.ConsoleText(researchSmoke ? "economy JAP" : "economy CHI");
                            application.ConsoleKey(SDLK_RETURN);
                            application.ConsoleKey(SDLK_ESCAPE);
                        }
                        if (militarySmoke) application.ShowMilitarySample();
                        smokePhase = 2;
                    }
                    else
                    {
                        std::cout << (roundElevenSmoke ? "ROUND11 POLICY" : roundTenSmoke ? "ROUND10 DIPLOMACY" : roundNineRecheckSmoke ? "ROUND9 REMAINING CHECKS" : roundNineSmoke ? "ROUND9 INTEGRATION" : roundNineResearchSmoke ? "ROUND9 RESEARCH" : researchSmoke ? "ROUND8 RESEARCH" : constructionSmoke ? "ROUND8 CONSTRUCTION" : landCombatSmoke ? "ROUND7 LAND DAMAGE" : modifierReadingsSmoke ? "ROUND7 READINGS" : militaryFoundationsSmoke ? "ROUND6 FOUNDATIONS" : assemblySmoke ? "ROUND5 ASSEMBLY" : simulationSmoke ? "ROUND4" : militarySmoke ? "ROUND3" : lifecycleSmoke ? "ROUND2" : "ROUND1")
                            << (result != 0
                                ? " WINDOW RETAINED AFTER FAILURE: inspection only; captures do not establish acceptance."
                                : " WINDOW PASS: actual SDL/OpenGL shared-world view and two framebuffer captures.") << std::endl;
                        sessionSmoke = false;
                        running = keepSmokeWindow;
                    }
                }
                if (smoke)
                {
                    std::uint8_t pixel[4] = {};
                    if (smokePhase == 1)
                    {
                        Require(application.ConsoleOpen() && application.CurrentEvent() == "1000060", "SDL console text/key events did not open the native Japanese Event with its default test player");
                        readPixels(pixelWidth * 10 / frameWidth, pixelHeight - 1 - pixelHeight * 10 / frameHeight, 1, 1, 0x1908, 0x1401, pixel);
                        Require(std::abs(static_cast<int>(pixel[0]) - 9) <= 3 && std::abs(static_cast<int>(pixel[1]) - 11) <= 3
                            && std::abs(static_cast<int>(pixel[2]) - 17) <= 3, "console overlay was not rendered above the Event");
                        SDL_Event toggle{};
                        toggle.type = SDL_EVENT_KEY_DOWN;
                        toggle.key.scancode = SDL_SCANCODE_GRAVE;
                        toggle.key.key = SDLK_GRAVE;
                        toggle.key.down = true;
                        Require(SDL_PushEvent(&toggle), "cannot queue console close hotkey");
                        smokePhase = 2;
                        SDL_GL_SwapWindow(window);
                        continue;
                    }
                    const auto expected = application.FramebufferSample();
                    readPixels(pixelWidth * expected[0] / frameWidth, pixelHeight - 1 - pixelHeight * expected[1] / frameHeight,
                        1, 1, 0x1908, 0x1401, pixel);
                    Require(std::abs(static_cast<int>(pixel[0]) - expected[2]) <= 3
                        && std::abs(static_cast<int>(pixel[1]) - expected[3]) <= 3
                        && std::abs(static_cast<int>(pixel[2]) - expected[4]) <= 3,
                        "GUI did not produce the native GFX background pixels");
                    if (smokePhase == 0)
                    {
                        SDL_Event toggle{};
                        toggle.type = SDL_EVENT_KEY_DOWN;
                        toggle.key.scancode = SDL_SCANCODE_GRAVE;
                        toggle.key.key = SDLK_GRAVE;
                        toggle.key.down = true;
                        Require(SDL_PushEvent(&toggle), "cannot queue console hotkey");
                        SDL_Event text{};
                        text.type = SDL_EVENT_TEXT_INPUT;
                        text.text.text = "event 1000060";
                        Require(SDL_PushEvent(&text), "cannot queue console text");
                        SDL_Event submit{};
                        submit.type = SDL_EVENT_KEY_DOWN;
                        submit.key.key = SDLK_RETURN;
                        submit.key.scancode = SDL_SCANCODE_RETURN;
                        submit.key.down = true;
                        Require(SDL_PushEvent(&submit), "cannot queue console submission");
                        smokePhase = 1;
                    }
                    else
                    {
                        const bool japanese = smokePhase == 2;
                        Require(!application.ConsoleOpen() && application.CurrentEvent() == (japanese ? "1000060" : "22222"),
                            "captured template lost its Event or retained the console");
                        const auto stride = static_cast<std::size_t>(pixelWidth) * 4;
                        std::vector<std::uint8_t> frame(stride * pixelHeight);
                        readPixels(0, 0, pixelWidth, pixelHeight, 0x1908, 0x1401, frame.data());
                        for (int row = 0; row < pixelHeight / 2; ++row)
                            std::swap_ranges(frame.begin() + row * stride, frame.begin() + (row + 1) * stride,
                                frame.begin() + (pixelHeight - 1 - row) * stride);
                        auto* surface = SDL_CreateSurfaceFrom(pixelWidth, pixelHeight, SDL_PIXELFORMAT_RGBA32, frame.data(), pixelWidth * 4);
                        Require(surface != nullptr, "cannot capture the native-template GL frame");
                        const bool saved = SDL_SaveBMP(surface, japanese ? "Project-Dillen/build-render/event_jap.smoke.bmp"
                            : "Project-Dillen/build-render/event_chc.smoke.bmp");
                        SDL_DestroySurface(surface);
                        Require(saved, "cannot save the native-template GL frame");
                        if (japanese)
                        {
                            application.Open("22222", "CHC");
                            smokePhase = 3;
                        }
                        else
                        {
                            running = false;
                            std::cout << "Event interactive GL smoke: passed (JAP/CHC native templates, real CSV/native Event, SDL console toggle/text/Enter, overlay pixels, real textures/glyphs/scrolling)\n";
                        }
                    }
                }
                SDL_GL_SwapWindow(window);
                SDL_Delay(8);
            }
        }
        catch (const std::exception& error) { std::cerr << "Event test: " << error.what() << '\n'; result = 1; }
        application.CloseRenderer();
        if (unifiedSession) application.CloseSessionWindow();
        else
        {
            SDL_GL_DestroyContext(context);
            SDL_DestroyWindow(window);
        }
        SDL_Quit();
        return result;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Event test: " << error.what() << '\n';
        return 1;
    }
}
