#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "frontend.hpp"
#include "native_semantic_binding.hpp"
#include "production_ic_budget.hpp"
#include "research_leadership.hpp"
#include "research_effects.hpp"
#include "sharing_knowledge.hpp"
#include "standalone_session.hpp"

namespace dillen::apps {

class EconomyPanels
{
    friend class LicenceCatalogue;
    using Session = host::StandaloneSession;
    using Country = kernel::EntityId;
    using Value = kernel::MechanismValue;
    using Snapshot = runtime::WorldQuerySnapshot;
    using Data = presentation::gui::GuiDataRegistry;
    using Rect = presentation::gui::GuiRect;
    using Widget = presentation::gui::GuiResolvedWidget;
    using Event = presentation::gui::GuiActionEvent;
    using Interpreter = presentation::gui::GuiInterpreter;
    using Context = presentation::gui::GuiLayoutContext;
    enum class Panel { None, Production, Research };

    using Transaction = kernel::AlgorithmSemanticContextTransaction;
    using CommandName = std::pair<std::string, std::string>;
    struct CommandEntry
    {
        CommandName command;
        std::string scalar, quantity, issue;
        Transaction transaction;
    };
    struct CommandCache
    {
        const Session* session = nullptr;
        const kernel::FrozenRuntimeCatalog* catalog = nullptr;
        const runtime::KernelRuntime* runtime = nullptr;
        std::weak_ptr<const Snapshot> snapshot;
        std::uint64_t publication = 0, resolutions = 0, hits = 0;
        std::shared_ptr<kernel::AlgorithmSemanticResolutionCache> resolver;
        std::set<CommandName> templates;
        std::list<CommandEntry> entries;
    };

    struct Project
    {
        std::uint64_t id;
        std::string key;
        Data data;
    };
    struct Technology
    {
        std::uint64_t id;
        const kernel::StaticDefinition* definition = nullptr;
        std::string key, folder;
        std::optional<int> left, top;
        std::optional<double> difficulty, startYear, firstOffset, additionalOffset, maxLevel;
        std::string completion;
        std::vector<std::string> inputs;
        std::filesystem::path photo;
        bool requiresAllow = false;
    };
    struct ResearchCategory
    {
        std::optional<presentation::gui::PositionResource> position;
        std::string full, small;
        std::optional<double> knowledge;
        Data data;
    };
    struct Unit
    {
        std::string key, domain, counter, button, practical, practicalIcon;
        const kernel::StaticDefinition* definition = nullptr;
        std::vector<const kernel::StaticDefinition*> technologies;
        std::vector<std::string> activators;
        std::map<int, std::map<std::string, std::int64_t>> models;
    };
    struct DesignFigures
    {
        std::map<std::string, double> stats;
        std::optional<double> ic, manpower, days;
    };
    struct OrderPreview { std::optional<double> manpower, ic, days; };
    struct LeadershipRow
    {
        Data data;
        std::optional<std::int64_t> share, needCents;
    };
    struct ScrollArea
    {
        Rect clip{};
        int offset = 0, maximum = 0, step = 1;
        bool Move(int horizontal, int vertical, int delta)
        {
            if (clip.width <= 0 || clip.height <= 0 || horizontal < clip.x || horizontal >= clip.x + clip.width
                || vertical < clip.y || vertical >= clip.y + clip.height) return false;
            offset = static_cast<int>(std::clamp<std::int64_t>(offset - static_cast<std::int64_t>(delta) * step, 0, maximum));
            return true;
        }
    };

public:
    static std::vector<host::StandaloneSourceLayerConfig> SourceLayers()
    {
        return {{"player_economy_panels", "Dillen-Game/presentation/interface", 292, {}, "",
            {"economy_*.dasset", "packages/economy_panels.dpackage"}}};
    }

    bool Open(const std::string& action, PlayerFrontend& frontend, Session& session, Country player)
    {
        if (action != "panel.prod" && action != "panel.tech")
        {
            if (commands_.session && !SameWorld(session)) commands_ = {};
            return false;
        }
        Close();
        if (session.IsReady()) ObserveWorld(session, session.Runtime().AcquireQuerySnapshot(), true);
        else commands_ = {};
        PublishOutcome(frontend);
        panel_ = action == "panel.prod" ? Panel::Production : Panel::Research;
        session_ = &session;
        player_ = player;
        if (panel_ == Panel::Research && session.IsReady()) LoadTechnologies(frontend.Interpreter(), session);
        if (panel_ == Panel::Production && session.IsReady()) LoadProductionDefinitions(frontend.Interpreter(), session);
        Refresh(frontend, session);
        return true;
    }

    void Close()
    {
        panel_ = Panel::None;
        session_ = nullptr;
        player_ = {};
        publication_.reset();
        root_.Clear();
        queue_.clear();
        technologies_.clear();
        categories_.clear();
        researchFolders_.clear();
        researchUnits_.clear();
        researchBuildings_.clear();
        effects_.clear();
        effectsScroll_ = {};
        leadershipGross_.reset();
        researchCount_.reset();
        researchClock_ = {};
        researchTag_.clear();
        leadershipPins_ = 0;
        CancelResearchDrag();
        leadershipRevision_.reset();
        keys_.clear();
        cards_.clear();
        leadership_ = {};
        units_.clear();
        rationGroups_.clear();
        buildLimits_.clear();
        defaultModelCount_ = 0;
        figures_.clear();
        designSnapshot_.reset();
        previews_.clear();
        equipment_.clear();
        designPhoto_.clear();
        countryTag_.clear();
        designEfficiency_.reset();
        buildings_.clear();
        choices_.clear();
        ready_.clear();
        sites_.clear();
        builder_.clear();
        ic_ = {};
        icDrag_.reset();
        icGeometry_ = {};
        unit_ = deployment_ = 0;
        serial_ = 1;
        reserve_ = deployDismissed_ = false;
        pickerScroll_ = {};
        equipmentScroll_ = {};
        deploymentScroll_ = {};
        levels_ = {};
        runningProgress_.clear();
        selected_ = 0;
        folder_ = "infantry_folder";
        queueScroll_ = {};
        treeScroll_ = {};
        committed_ = false;
        error_.clear();
    }

    bool IsOpen() const { return panel_ != Panel::None; }
    bool ShowsProductionHome() const { return panel_ == Panel::Production && builder_.empty(); }
    void CancelResearchDrag() { leadershipDrag_.reset(); }
    bool LastCommitted() const { return committed_; }
    const std::string& LastError() const { return error_; }

    void CancelProductionDrag() { icDrag_.reset(); }
    bool BackFromProductionBuilder()
    {
        if (panel_ != Panel::Production || builder_.empty()) return false;
        builder_.clear();
        unit_ = 0;
        pickerScroll_ = {};
        equipmentScroll_ = {};
        choices_.clear();
        equipment_.clear();
        figures_.clear();
        previews_.clear();
        designPhoto_.clear();
        return true;
    }

    bool Scroll(int horizontal, int vertical, int delta)
    {
        if (!IsOpen()) return false;
        if (!builder_.empty()) return pickerScroll_.Move(horizontal, vertical, delta)
            || equipmentScroll_.Move(horizontal, vertical, delta);
        return (panel_ == Panel::Production && !deployDismissed_ && deploymentScroll_.Move(horizontal, vertical, delta))
            || (panel_ == Panel::Research && effectsScroll_.Move(horizontal, vertical, delta))
            || queueScroll_.Move(horizontal, vertical, delta) || treeScroll_.Move(horizontal, vertical, delta);
    }

    bool Handle(const Event& event, PlayerFrontend& frontend, Session& session, Country player)
    {
        if (panel_ == Panel::Production && event.action.compare(0, 11, "economy.ic_") == 0)
            return HandleProductionIc(event, frontend, session, player);
        if (panel_ == Panel::Research && event.action == "economy.leadership_drag")
            return HandleLeadershipDrag(event, frontend, session, player);
        if (!IsOpen() || event.phase != presentation::gui::GuiActionPhase::Click
            || event.action.compare(0, 8, "economy.") != 0) return false;
        if (event.action == "economy.close") { if (!BackFromProductionBuilder()) Close(); return true; }
        committed_ = false;
        error_.clear();
        if (&session != session_ || player != player_ || !session.IsReady() || !SameWorld(session))
        { if (!SameWorld(session)) commands_ = {}; error_ = "Economy panel no longer belongs to this country"; return true; }
        if (WorldRestarted(session.Runtime().AcquireQuerySnapshot()))
        {
            commands_ = {};
            Close();
            error_ = "Economy panel belongs to a previous world";
            PublishOutcome(frontend);
            return true;
        }
        Refresh(frontend, session);
        if (panel_ == Panel::Production && ProductionAction(event, frontend, session))
        { PublishOutcome(frontend); return true; }
        if (panel_ == Panel::Production && !builder_.empty()) return false;
        if (panel_ == Panel::Production && (event.action == "economy.build_convoy" || event.action == "economy.build_escort"))
        {
            const bool convoy = event.action == "economy.build_convoy";
            const auto program = Batch(convoy);
            if (!root_.ResolveBool(convoy ? "economy.can_convoy" : "economy.can_escort"))
                error_ = "Production order is unavailable for this country";
            else Record(session.Runtime().ApplyContextProgram(program, kernel::StableContextEntryId(program, "apply"),
                    Arguments(player, 1), session.World().Tick(), Policy()));
        }
        else if ((panel_ == Panel::Production && event.action == "economy.cancel_production")
              || (panel_ == Panel::Research && event.action == "economy.cancel_research"))
        {
            const bool production = panel_ == Panel::Production;
            const auto* row = FindProject(event, production ? "build_queue" : "current_research");
            if (!row) error_ = "Project no longer belongs to the displayed queue";
            else Invoke(session, production ? "game.production" : "game.events",
                    production ? "cancel_production" : "cancel_project", std::to_string(row->id));
        }
        else if (panel_ == Panel::Research && event.action.compare(0, 15, "economy.folder.") == 0)
        {
            const auto folder = event.action.substr(15);
            const auto* window = frontend.Interpreter().FindWindow("country_technology");
            if (researchFolders_.count(folder) && window && std::any_of(window->children.begin(), window->children.end(),
                    [&](const auto& widget) { return widget.name == "techtree_" + folder; }))
            {
                CancelResearchDrag();
                folder_ = folder;
                selected_ = 0;
                effectsScroll_ = {};
                treeScroll_ = {};
                publication_.reset();
                Refresh(frontend, session);
            }
            return true;
        }
        else if (panel_ == Panel::Research && event.action == "economy.research_select")
        {
            std::uint64_t id = 0;
            if (event.hasItemId && event.sourceListName == "tech_tree")
            {
                const auto tech = technologies_.find(event.itemId);
                if (tech != technologies_.end() && tech->second.folder == folder_ && tech->second.left)
                    id = tech->first;
            }
            else if (const auto* row = FindProject(event, "current_research"))
            {
                const auto tech = keys_.find(row->key);
                if (tech != keys_.end()) id = tech->second;
            }
            if (id)
            {
                if (selected_ != id) effectsScroll_ = {};
                selected_ = id;
                const auto& folder = technologies_.at(id).folder;
                if (folder != folder_ && researchFolders_.count(folder))
                {
                    folder_ = folder;
                    treeScroll_ = {};
                    publication_.reset();
                    Refresh(frontend, session);
                }
                else SetDetail(frontend, session);
            }
            return true;
        }
        else if (panel_ == Panel::Research && event.action == "economy.detail_close")
        { selected_ = 0; effectsScroll_ = {}; SetDetail(frontend, session); return true; }
        else if (panel_ == Panel::Research && event.action.compare(0, 19, "economy.leadership_") == 0)
            return LeadershipClick(event, frontend, session);
        else if (panel_ == Panel::Research && (event.action == "economy.research_first" || event.action == "economy.research_up"
            || event.action == "economy.research_down" || event.action == "economy.research_last"))
        {
            const auto* row = FindProject(event, "current_research");
            if (!row || event.sourceListIndex < 0 || static_cast<std::size_t>(event.sourceListIndex) >= queue_.size()
                || row != &queue_[event.sourceListIndex]) return true;
            const int last = static_cast<int>(queue_.size() - 1), from = event.sourceListIndex;
            const int to = event.action == "economy.research_first" ? 0 : event.action == "economy.research_up" ? from - 1
                : event.action == "economy.research_down" ? from + 1 : last;
            if (from != to && to >= 0 && to <= last && row->data.ResolveBool(from > to ? "research.can_up" : "research.can_down"))
                Invoke(session, "game.technology.algorithms", "reorder_research", std::to_string(row->id), std::to_string(to));
        }
        else if (panel_ == Panel::Research && event.action == "economy.research_start")
        {
            const auto found = technologies_.find(selected_);
            const auto queued = std::find_if(queue_.begin(), queue_.end(), [&](const Project& row) {
                return found != technologies_.end() && row.key == found->second.key;
            });
            if (queued != queue_.end()) Invoke(session, "game.events", "cancel_project", std::to_string(queued->id));
            else if (found == technologies_.end() || !root_.ResolveBool("economy.can_start"))
                error_ = "Research admission is unavailable for this project";
            else Invoke(session, "game.events", "queue_research", found->second.key);
        }
        else return false;
        publication_.reset();
        Refresh(frontend, session);
        PublishOutcome(frontend);
        return true;
    }

    void Append(PlayerFrontend& frontend, Session& session, Country player)
    {
        if (!IsOpen()) return;
        if (&session != session_ || player != player_ || !session.IsReady() || !SameWorld(session))
        { if (!SameWorld(session)) commands_ = {}; Close(); return; }
        if (panel_ == Panel::Production && WorldRestarted(session.Runtime().AcquireQuerySnapshot()))
        { commands_ = {}; Close(); return; }
        Refresh(frontend, session);
        const bool production = panel_ == Panel::Production;
        if (!production) ResearchCaptions(frontend);
        const auto context = frontend.Context(root_);
        const auto& gui = frontend.Interpreter();
        if (production && !builder_.empty())
        {
            const bool land = builder_ == "land", air = builder_ == "air";
            AppendAuxiliary(frontend, land ? "brigade_builder_window" : air ? "air_builder_window" : "ship_builder_window",
                "queue", land ? "brigade_entry_3" : air ? "build_air_entry" : "build_ship_entry", choices_, pickerScroll_);
            return;
        }
        const std::string window = production ? "country_production" : "country_technology";
        const auto widgets = gui.ResolveWindowLayout(window, context);
        const auto find = [&](const char* name) -> const Widget* {
            const auto result = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
                return widget.visible && widget.definition && widget.definition->name == name;
            });
            return result == widgets.end() ? nullptr : &*result;
        };
        for (auto widget : widgets)
        {
            widget.zOrder += baseZ_;
            widget.order = frontend.extraWidgets.size();
            frontend.extraWidgets.push_back(std::move(widget));
        }
        for (auto& label : gui.BuildTextCommands(window, context))
        { label.zOrder += baseZ_; frontend.extraText.push_back(std::move(label)); }
        queueScroll_.clip = treeScroll_.clip = {};
        if (const auto* slot = find(production ? "build_queue" : "current_research"))
            AppendQueue(frontend, *slot, context.rootClientRect, production ? "queue_entry" : "current_research_entry", queue_, queueScroll_);
        deploymentScroll_.clip = {};
        if (production)
            if (const auto* panel = find("country_production")) AppendProductionIc(frontend, *panel, context.rootClientRect);
        if (production && !deployDismissed_ && !ready_.empty())
            AppendAuxiliary(frontend, "sidebar_deploy", "deployment_queue", deployment_ ? "deployment_target_entry" : "deployment_entry",
                deployment_ ? sites_ : ready_, deploymentScroll_);
        if (!production)
        {
            if (const auto* panel = find("country_technology")) AppendLeadership(frontend, *panel, context.rootClientRect);
            if (const auto* slot = find("tech_tree"))
                AppendTree(frontend, *slot, context.rootClientRect, find(("bg_tech_" + folder_).c_str()), find("tech_details"));
            if (const auto* categories = find("tech_categories")) AppendKnowledge(frontend, *categories, context.rootClientRect);
            if (const auto* detail = find("tech_details"))
            {
                const auto selected = technologies_.find(selected_);
                if (selected != technologies_.end())
                {
                    if (const auto* box = find("input_box"))
                        AppendResearchInputs(frontend, *box, VisibleArea(*detail, context.rootClientRect), selected->second, false);
                    if (const auto* list = find("effects"))
                        AppendResearchEffects(frontend, *list, VisibleArea(*detail, context.rootClientRect));
                    if (const auto* photo = find("photo"); photo && !selected->second.photo.empty()
                        && VisibleArea(*photo, context.rootClientRect).width > 0 && VisibleArea(*photo, context.rootClientRect).height > 0)
                        frontend.images.push_back({*photo, selected->second.photo, "stretch"});
                }
            }
        }
    }

private:
    static constexpr int baseZ_ = 4000;
    Panel panel_ = Panel::None;
    Session* session_ = nullptr;
    Country player_{};
    std::optional<std::uint64_t> publication_;
    Data root_;
    std::vector<Project> queue_;
    std::map<std::uint64_t, Technology> technologies_;
    std::map<std::string, ResearchCategory> categories_;
    std::set<std::string> researchFolders_;
    bool skillIndicator_ = false;
    std::optional<std::int64_t> leadershipRevision_;
    int leadershipLocks_ = 0;
    int leadershipPins_ = 0;
    std::optional<std::int64_t> leadershipGross_;
    std::optional<std::size_t> researchCount_;
    research::Clock researchClock_;
    std::string researchTag_;
    std::map<std::string, const kernel::StaticDefinition*> researchUnits_;
    std::set<std::string> researchBuildings_;
    std::vector<Project> effects_;
    ScrollArea effectsScroll_;
    std::optional<ResearchLeadershipDrag> leadershipDrag_;
    std::map<std::string, std::uint64_t> keys_;
    std::map<std::uint64_t, Data> cards_;
    std::array<LeadershipRow, 4> leadership_{};
    static constexpr std::size_t commandCapacity_ = 32;
    CommandCache commands_;
    Value levels_;
    std::map<std::string, std::optional<double>> runningProgress_;
    bool active_ = false, committed_ = false;
    std::uint64_t selected_ = 0;
    std::string folder_ = "infantry_folder", error_;
    ScrollArea queueScroll_, treeScroll_;
    ScrollArea pickerScroll_, equipmentScroll_, deploymentScroll_;
    std::map<std::uint64_t, Unit> units_;
    std::map<std::string, bool> buildings_;
    std::vector<Project> choices_, ready_, sites_;
    std::string builder_;
    std::string countryTag_, sortColumn_;
    int defaultModelCount_ = 0;
    std::map<std::string, std::string> rationGroups_;
    std::map<std::string, std::int64_t> buildLimits_;
    std::optional<double> designEfficiency_;
    std::map<std::string, bool> nextAscending_;
    bool sortAscending_ = false, sizeCounter_ = false;
    std::map<std::uint64_t, DesignFigures> figures_;
    std::map<std::tuple<std::uint64_t, bool, int>, OrderPreview> previews_;
    std::vector<Project> equipment_;
    std::filesystem::path designPhoto_;
    std::uint64_t unit_ = 0, deployment_ = 0;
    int serial_ = 1;
    bool reserve_ = false, deployDismissed_ = false;
    Value activeUnits_, manpower_;
    runtime::WorldQuerySnapshotHandle designSnapshot_;
    bool catalogReady_ = false;
    struct IcView
    {
        ProductionIcBudget budget;
        std::array<std::optional<std::int64_t>, ProductionIcBudget::count> needs{};
        bool knownCapacity = false, knownShares = false, editable = false;
    } ic_;
    struct IcDrag { ProductionIcBudget before, preview; int slot; std::string widget; };
    struct IcGeometry { Rect bar{}, track{}, thumb{}, clip{}; };
    std::optional<IcDrag> icDrag_;
    std::array<IcGeometry, ProductionIcBudget::count> icGeometry_{};
    void ReadProductionIc(const Session&, const Snapshot&, bool);
    void AppendProductionIc(PlayerFrontend&, const Widget&, Rect);
    bool HandleProductionIc(const Event&, PlayerFrontend&, Session&, Country);
    void StoreProductionIc(PlayerFrontend&, Session&, const ProductionIcBudget&, int pin = -1);

    static const Value* Field(const Session& session, const Snapshot& snapshot, Country owner, const char* component, const char* name)
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, name);
        return slot ? snapshot.Components().FindField(owner, type, *slot) : nullptr;
    }
    template<class Map>
    static const Value* Lookup(const Map& values, const std::string& name)
    {
        const auto found = values.find(name);
        return found == values.end() ? nullptr : &found->second;
    }
    template<class Type>
    static const Type* As(const Value* value) { return value ? std::get_if<Type>(&value->data) : nullptr; }
    static const Value* Member(const Value* value, const std::string& name)
    {
        const auto* object = As<Value::Object>(value);
        return object ? Lookup(*object, name) : nullptr;
    }
    static std::optional<double> Number(const Value* value)
    {
        if (const auto* count = As<std::int64_t>(value)) return static_cast<double>(*count);
        if (const auto* decimal = As<double>(value); decimal && std::isfinite(*decimal)) return *decimal;
        return {};
    }
    static bool Flag(const Value* value) { const auto* flag = As<bool>(value); return flag && *flag; }
    static std::string Format(std::optional<double> number)
    {
        if (!number) return {};
        std::ostringstream stream;
        stream << std::setprecision(12) << *number;
        return stream.str();
    }
    static std::string Local(const PlayerFrontend& frontend, const std::string& key)
    {
        if (key.empty() || !frontend.localize) return {};
        const auto text = frontend.localize(key);
        return text == key ? std::string{} : text;
    }
    static runtime::SemanticEffectArguments Arguments(Country player, std::size_t roles)
    {
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, player.value, {}};
        arguments.roles.resize(roles);
        return arguments;
    }
    static kernel::ContextProgramId Batch(bool convoy)
    { return kernel::StableContextProgramId(convoy ? "dillen.production::convoy_batch" : "dillen.production::escort_batch"); }
    const Project* FindProject(const Event& event, const char* list) const
    {
        if (!event.hasItemId || event.sourceListName != list) return nullptr;
        const auto found = std::find_if(queue_.begin(), queue_.end(), [&](const auto& entry) { return entry.id == event.itemId; });
        return found == queue_.end() ? nullptr : &*found;
    }
    void Record(const runtime::SemanticTransactionResult& result)
    {
        committed_ = result && result.commit && result.commit->Changed();
        if (!committed_)
        {
            error_ = result.effects.message.empty() ? result.precondition.message : result.effects.message;
            if (error_.empty()) error_ = "Economy command did not change the world";
        }
    }
    void PublishOutcome(PlayerFrontend& frontend) const
    {
        frontend.data.Set("economy.command_error", error_);
        frontend.data.Set("economy.command_committed", committed_);
        frontend.data.Set("economy.command_templates", static_cast<std::uint64_t>(commands_.templates.size()));
        frontend.data.Set("economy.command_resolutions", commands_.resolutions);
        frontend.data.Set("economy.command_cache_hits", commands_.hits);
        frontend.data.Set("economy.command_cache_size", static_cast<std::uint64_t>(commands_.entries.size()));
    }
    bool SameWorld(const Session& session) const
    {
        return session.IsReady() && commands_.session == &session && commands_.catalog == &session.Catalog()
            && commands_.runtime == &session.Runtime();
    }
    bool WorldRestarted(const runtime::WorldQuerySnapshotHandle& snapshot) const
    {
        return snapshot->Publication() < commands_.publication || (snapshot->Publication() == commands_.publication
            && (commands_.snapshot.owner_before(snapshot) || snapshot.owner_before(commands_.snapshot)));
    }
    void ObserveWorld(const Session& session, const runtime::WorldQuerySnapshotHandle& snapshot, bool reopening = false)
    {
        const auto publication = snapshot->Publication();
        const bool differentView = commands_.snapshot.owner_before(snapshot) || snapshot.owner_before(commands_.snapshot);
        if (!SameWorld(session) || WorldRestarted(snapshot) || (reopening && differentView))
        {
            commands_ = {};
            commands_.session = &session;
            commands_.catalog = &session.Catalog();
            commands_.runtime = &session.Runtime();
        }
        commands_.snapshot = snapshot;
        commands_.publication = publication;
    }

    static kernel::AlgorithmExecutionPolicy Policy()
    {
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 131072;
        return policy;
    }
    static bool Matched(const runtime::SemanticPredicateResult& result)
    { return result.outcome == kernel::AlgorithmSemanticPredicateOutcome::Match; }

    void LoadProductionDefinitions(const Interpreter&, const Session&);
    DesignFigures ReadFigures(const Unit&) const;
    void ReadBuildLimits();
    std::optional<double> DesignEfficiency() const;
    void PriceDesign(DesignFigures&, const Unit&, const Value* costs, const Value* modifiers) const;
    void SortChoices();
    void SetChoices(const PlayerFrontend&);
    void SetDesign(const PlayerFrontend&);
    std::optional<double> PreviewOrder(const Unit&);
    void SetModel(const PlayerFrontend&, const Unit&);

    void LoadTechnologies(const Interpreter& gui, const Session& session)
    {
        const auto type = kernel::StableStaticDefinitionTypeId("dillen.technology.definition");
        const auto groups = kernel::StableStaticDefinitionTypeId("dillen.technology.category_group");
        const std::filesystem::path assets = "Dillen-Game/presentation";
        const auto sprite = [&](const std::string& name, int frames = 1) {
            const auto* declared = gui.FindSprite(name);
            std::error_code error;
            return declared && declared->frameCount == frames && std::filesystem::is_regular_file(gui.ResolveTexture(name, assets), error)
                ? name : std::string{};
        };
        skillIndicator_ = !sprite("GFX_tech_skill_indicator", 21).empty();
        for (const auto& definition : session.StaticDefinitions().All())
        {
            if (definition.type == kernel::StableStaticDefinitionTypeId("dillen.unit.definition")
                || definition.type == kernel::StableStaticDefinitionTypeId("dillen.building.definition"))
            {
                if (const auto* key = As<std::string>(Lookup(definition.fields, "source_key")))
                {
                    if (definition.type == kernel::StableStaticDefinitionTypeId("dillen.unit.definition")) researchUnits_[*key] = &definition;
                    else researchBuildings_.insert(*key);
                }
                continue;
            }
            if (definition.type == groups)
            {
                const auto* group = As<std::string>(Lookup(definition.fields, "source_key"));
                const auto* members = As<Value::List>(Lookup(definition.fields, "members"));
                if (!group || !members) continue;
                for (const auto& member : *members)
                {
                    const auto* name = As<std::string>(&member);
                    if (!name || name->empty()) continue;
                    if (*group == "folders") { researchFolders_.insert(*name); continue; }
                    if (*group != "theoretical" && *group != "practical") continue;
                    auto& category = categories_[*name];
                    if (const auto* position = gui.FindPosition(*name + "_position")) category.position = *position;
                    category.full = sprite("icon_" + *name);
                    category.small = sprite("icon_" + *name + "_small");
                }
                continue;
            }
            if (definition.type != type) continue;
            const auto* key = As<std::string>(Lookup(definition.fields, "source_key"));
            const auto* folder = As<std::string>(Lookup(definition.fields, "folder"));
            if (!key || !folder || key->empty()) continue;
            Technology tech{};
            tech.definition = &definition;
            tech.id = definition.id.value;
            tech.key = *key;
            tech.folder = *folder;
            if (const auto* category = As<std::string>(Lookup(definition.fields, "on_completion"))) tech.completion = *category;
            if (const auto* groupsOfInputs = As<Value::List>(Lookup(definition.fields, "research_bonus_from")))
                for (const auto& group : *groupsOfInputs)
                    if (const auto* weights = As<Value::Object>(&group))
                        for (const auto& [name, weight] : *weights)
                            if (Number(&weight)) tech.inputs.push_back(name);
            if (std::filesystem::path(*key).filename() == *key)
            {
                const auto photo = assets / "gfx/pictures/tech" / (*key + ".tga");
                std::error_code error;
                if (std::filesystem::is_regular_file(photo, error)) tech.photo = photo;
            }
            if (const auto* allow = Lookup(definition.fields, "allow"))
            {
                const auto* clauses = As<Value::List>(allow);
                tech.requiresAllow = !clauses || !clauses->empty();
            }
            if (const auto* position = gui.FindPosition(*key + "_position"))
            { tech.left = position->x; tech.top = position->y; }
            tech.difficulty = Number(Lookup(definition.fields, "difficulty"));
            tech.startYear = Number(Lookup(definition.fields, "start_year"));
            tech.firstOffset = Number(Lookup(definition.fields, "first_offset"));
            tech.additionalOffset = Number(Lookup(definition.fields, "additional_offset"));
            tech.maxLevel = Number(Lookup(definition.fields, "max_level"));
            keys_.emplace(*key, tech.id);
            technologies_.emplace(tech.id, std::move(tech));
        }
    }
    std::optional<double> DisplayLevel(const Technology& tech) const
    {
        if (!As<Value::Object>(&levels_)) return {};
        const auto* entry = Member(&levels_, tech.key);
        if (!entry) return 0.0;
        const auto* level = As<std::int64_t>(entry);
        if (!level || *level < 0) return {};
        return static_cast<double>(*level);
    }
    static std::optional<double> TargetYear(const Technology& tech, std::optional<double> level)
    {
        if (!level) return {};
        if (*level < 1) return tech.startYear;
        if (!tech.firstOffset || !tech.additionalOffset) return {};
        return *tech.firstOffset + (*level - 1) * *tech.additionalOffset;
    }
    static bool CanAdvance(const Technology& tech, double level)
    {
        return tech.maxLevel && tech.additionalOffset && level >= 0
            && level + 1 <= (*tech.maxLevel == 0 ? 1 : *tech.maxLevel)
            && (*tech.additionalOffset != 0 || level + 1 <= 1);
    }
    static void Progress(Data& data, const std::optional<double>& percent)
    {
        data.Set("economy.has_progress", percent.has_value());
        if (percent)
        {
            data.Set("economy.fraction", std::clamp(*percent / 100.0, 0.0, 1.0));
            data.Set("economy.progress_text", Format(percent) + "%");
        }
    }
    static std::string ProjectName(const PlayerFrontend& frontend, const std::string& key)
    {
        auto name = Local(frontend, key);
        if (name.empty() && (key == "convoy" || key == "escort"))
            name = Local(frontend, key == "convoy" ? "BUILD_CONVOY" : "BUILD_ESCORT");
        return name.empty() ? key : name;
    }

    void Refresh(PlayerFrontend& frontend, Session& session)
    {
        if (!session.IsReady()) return;
        const auto stamp = session.Runtime().Query().Stamp().publication;
        if (publication_ && *publication_ == stamp) return;
        const auto snapshot = session.Runtime().AcquireQuerySnapshot();
        if (panel_ == Panel::Research && WorldRestarted(snapshot)) { CancelResearchDrag(); leadershipPins_ = 0; }
        ObserveWorld(session, snapshot);
        publication_ = snapshot->Stamp().publication;
        root_.Clear();
        leadership_ = {};
        queue_.clear();
        cards_.clear();
        runningProgress_.clear();
        active_ = false;
        levels_ = {};
        const auto* entity = snapshot->Entities().Find(player_);
        if (!entity || entity->type != kernel::StableEntityTypeId("dillen.country"))
        {
            if (panel_ == Panel::Production)
            { BackFromProductionBuilder(); designSnapshot_.reset(); ic_ = {}; icDrag_.reset(); icGeometry_ = {}; }
            if (panel_ == Panel::Research)
            { leadershipGross_.reset(); leadershipRevision_.reset(); researchCount_.reset(); effects_.clear(); CancelResearchDrag(); ReadKnowledge(session.Catalog(), *snapshot); }
            return;
        }
        const auto field = [&](const char* component, const char* name) {
            return Field(session, *snapshot, player_, component, name);
        };
        active_ = Flag(field("dillen.country.lifecycle", "active"));
        const bool production = panel_ == Panel::Production;
        if (production)
        {
            const auto* stocks = field("dillen.country.stockpiles", "amounts");
            const auto save = [](Value& target, const Value* source) { target = source ? *source : Value{}; };
            save(manpower_, Member(stocks, "manpower"));
            save(activeUnits_, field("dillen.country.technology", "active_units"));
            if (designSnapshot_ != snapshot) previews_.clear();
            designSnapshot_ = snapshot;
            const auto* sourceLevels = field("dillen.country.technology", "source_levels");
            const auto* designLevels = field("dillen.country.projects", "levels");
            catalogReady_ = Flag(field("dillen.country.technology", "catalog_ready"))
                && sourceLevels && designLevels && *sourceLevels == *designLevels;
            const auto* exile = As<bool>(field("dillen.country.lifecycle", "government_in_exile"));
            const bool producer = active_ && exile && !*exile;
            ReadProductionIc(session, *snapshot, producer);
            root_.Set("economy.producer", producer);
            for (const auto& [key, eligible] : buildings_) root_.Set("economy.buildable." + key, producer && eligible);
            ready_.clear();
            if (const auto* completed = As<Value::List>(field("dillen.country.projects", "completed")))
                for (const auto& item : *completed)
                {
                    const auto* state = As<std::string>(Member(&item, "state"));
                    const auto* kind = As<std::string>(Member(&item, "kind"));
                    const auto* key = As<std::string>(Member(&item, "key"));
                    const auto* id = As<std::int64_t>(Member(&item, "id"));
                    if (!state || !kind || !key || !id || *id <= 0 || !producer) continue;
                    if (!((*kind == "building" && *state == "ready" && !Member(&item, "province"))
                        || (*kind == "military" && *state == "ready_military"))) continue;
                    Project project{static_cast<std::uint64_t>(*id), *kind, {}};
                    project.data.Set("economy.name", ProjectName(frontend, *key));
                    ready_.push_back(std::move(project));
                }
            if (!Row(ready_, deployment_)) deployment_ = 0;
            if (deployment_) ReadSites(frontend, session, *snapshot);
            if (!builder_.empty()) SetChoices(frontend);
            for (const bool convoy : {true, false})
            {
                const auto program = Batch(convoy);
                root_.Set(convoy ? "economy.can_convoy" : "economy.can_escort",
                    active_ && exile && !*exile && session.Catalog().FindContextProgram(program)
                    && Matched(session.Runtime().CheckContextProgram(program, Arguments(player_, 1), Policy())));
            }
        }
        else
        {
            researchClock_.ReadFrom(session, snapshot->Tick(), [&](Country owner, const char* name) {
                return Field(session, *snapshot, owner, "dillen.world.clock", name);
            });
            const auto* tag = As<std::string>(field("dillen.country.identity", "source_tag"));
            researchTag_ = tag ? *tag : std::string{};
            ReadLeadership(frontend, session, *snapshot);
            const auto* initialized = As<bool>(field("dillen.country.projects", "technology_initialized"));
            if (initialized && *initialized)
                if (const auto* value = field("dillen.country.projects", "levels")) levels_ = *value;
            ReadKnowledge(session.Catalog(), *snapshot);
            for (const auto& folder : researchFolders_)
            {
                root_.Set("economy.folder." + folder, folder == folder_);
                root_.Set("research.frame." + folder, folder == folder_ ? 2 : 1);
            }
        }
        const auto* list = As<Value::List>(field("dillen.country.projects", production ? "production" : "research"));
        if (list)
        {
            for (const auto& item : *list)
            {
                const auto* id = As<std::int64_t>(Member(&item, "id"));
                const auto* key = As<std::string>(Member(&item, "key"));
                if (!id || *id <= 0 || !key) continue;
                Project row{static_cast<std::uint64_t>(*id), *key, {}};
                row.data.Set("economy.name", ProjectName(frontend, *key));
                if (production)
                {
                    row.data.Set("economy.remaining", Format(Number(Member(&item, "remaining"))));
                    const auto* site = As<kernel::MechanismReference>(Member(&item, "province"));
                    if (site && site->kind == kernel::MechanismReferenceKind::Entity
                        && site->type == kernel::StableEntityTypeId("dillen.map.region").value)
                    {
                        const auto* number = As<std::int64_t>(Field(session, *snapshot, Country{site->value}, "dillen.map.geography", "source_id"));
                        if (number && *number > 0) row.data.Set("economy.target", Local(frontend, "PROV" + std::to_string(*number)));
                    }
                }
                else
                {
                    auto percent = Number(Member(&item, "progress"));
                    if (percent && (*percent < 0 || *percent > 100)) percent.reset();
                    runningProgress_.emplace(*key, percent);
                    Progress(row.data, percent);
                }
                queue_.push_back(std::move(row));
            }
        }
        if (!production)
        {
            SetResearchQueue(frontend, session, *snapshot, list);
            for (const auto& [id, tech] : technologies_)
            {
                if (tech.folder != folder_ || !tech.left || !tech.top) continue;
                auto& data = cards_[id];
                const auto level = DisplayLevel(tech);
                const auto queued = runningProgress_.find(tech.key);
                const bool one = tech.maxLevel && tech.additionalOffset && (*tech.maxLevel <= 1 || *tech.additionalOffset == 0);
                const bool finished = one && level && *level >= 1;
                const bool admitted = MayStartResearch(session, tech);
                auto name = Local(frontend, tech.key);
                if (!name.empty() && !one && level && tech.maxLevel && *tech.maxLevel > 0)
                {
                    if (*level < *tech.maxLevel) name += ": " + Format(*level + 1) + " / " + Format(tech.maxLevel);
                    else if (const auto max = Local(frontend, "TECH_AT_MAX"); !max.empty()) name += ": " + max;
                }
                data.Set("economy.name", name);
                data.Set("economy.year", finished ? std::string{} : Format(TargetYear(tech, level)));
                data.Set("economy.difficulty", finished ? std::string{} : ResearchDifficulty(tech.difficulty));
                data.Set("economy.queued", queued != runningProgress_.end());
                data.Set("economy.oneshot", admitted && one);
                data.Set("economy.repeat", admitted && !one);
                data.Set("research.cannot", !finished && !admitted);
                data.Set("economy.finished", finished);
                SetFinishIcon(data, tech, true);
                if (level && tech.maxLevel && *tech.maxLevel > 0)
                    Progress(data, one ? 0.0 : std::floor(*level * 100.0 / *tech.maxLevel));
            }
            SetDetail(frontend, session);
        }
    }
    void SetFinishIcon(Data& data, const Technology& tech, bool small) const
    {
        const auto found = categories_.find(tech.completion);
        const auto sprite = found == categories_.end() ? std::string{} : (small ? found->second.small : found->second.full);
        data.Set("research.has_finish", !sprite.empty());
        data.Set("research.finish", sprite);
    }
    bool MayStartResearch(const Session& session, const Technology& tech) const
    { return !runningProgress_.count(tech.key) && ResearchEligible(session, tech).value_or(false); }
    std::optional<bool> ResearchEligible(const Session& session, const Technology& tech) const
    {
        const auto known = [&](const std::string& key) {
            const auto found = categories_.find(key);
            return found != categories_.end() && found->second.knowledge.has_value();
        };
        const auto* level = As<std::int64_t>(Member(&levels_, tech.key));
        if (!level || !tech.maxLevel || !tech.additionalOffset
            || !known(tech.completion) || !std::all_of(tech.inputs.begin(), tech.inputs.end(), known)) return {};
        if (!active_ || !CanAdvance(tech, *level)) return false;
        if (!tech.requiresAllow) return true;
        const auto program = kernel::StableContextProgramId("dillen.technology.requirements::" + tech.key);
        if (!session.Catalog().FindContextProgram(program)) return {};
        const auto result = session.Runtime().QueryContextPredicate(program, kernel::StableContextPredicateId(program, "allow"),
            Arguments(player_, 0), Policy());
        if (Matched(result)) return true;
        if (result.outcome == kernel::AlgorithmSemanticPredicateOutcome::NoMatch) return false;
        return {};
    }
    void SetResearchQueue(const PlayerFrontend& frontend, const Session& session, const Snapshot& snapshot, const Value::List* list)
    {
        researchCount_.reset();
        if (!list) return;
        researchCount_ = list->size();
        if (list->size() <= static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max() / 100))
            leadership_[0].needCents = static_cast<std::int64_t>(list->size()) * 100;
        const bool validOrder = queue_.size() == list->size() && list->size() <= static_cast<std::size_t>(std::numeric_limits<int>::max());
        const bool reorder = active_ && validOrder && session.FindNativeEffectCommand("game.technology.algorithms", "reorder_research");
        const auto get = [&](const char* component, const char* name) { return Field(session, snapshot, player_, component, name); };
        const auto* receipt = get("dillen.country.political_leadership", "leadership");
        const auto* status = As<std::string>(Member(receipt, "status"));
        const auto total = Number(get("dillen.country.daily", "leadership"));
        const auto spend = Number(get("dillen.country.projects", "research_allocation"));
        std::optional<double> left;
        if (validOrder && leadershipGross_ && status && *status == "complete" && total && *total >= 0 && spend && *spend >= 0)
            left = std::min(*total, *spend);
        const auto* rules = session.StaticDefinitions().Find(kernel::StableStaticDefinitionTypeId("dillen.technology.rules"), "dillen.technology.rules.native");
        const auto local = [&](const std::string& key) { return Local(frontend, key); };
        for (std::size_t index = 0; index < queue_.size(); ++index)
        {
            auto& row = queue_[index];
            auto& data = row.data;
            data.Set("research.can_up", reorder && index > 0);
            data.Set("research.can_down", reorder && index + 1 < queue_.size());
            auto name = local(row.key);
            data.Set("economy.name", name);
            const auto known = keys_.find(row.key);
            if (known == keys_.end()) { left.reset(); continue; }
            const auto& tech = technologies_.at(known->second);
            const auto level = DisplayLevel(tech);
            if (level && *level >= 0 && *level < 3999 && *level == std::floor(*level))
            {
                const int next = static_cast<int>(*level) + 1;
                data.Set("economy.level", research::QueueLevel(next));
                if (!name.empty() && tech.additionalOffset && *tech.additionalOffset != 0 && tech.maxLevel && *tech.maxLevel > 1)
                    data.Set("economy.name", name + ": " + std::to_string(next));
            }
            const auto eligible = ResearchEligible(session, tech);
            if (!eligible && left && *left > 0) left.reset();
            if (!left) continue;
            const double investment = eligible.value_or(false) ? std::min(1.0, *left) : 0.0;
            *left -= investment;
            data.Set("research.full", investment >= 0.99);
            data.Set("research.partial", investment > 0 && investment < 0.99);
            data.Set("research.unfunded", investment == 0);
            if (investment == 0) { data.Set("research.date", "?"); continue; }
            const auto progress = runningProgress_.at(tech.key);
            const auto target = TargetYear(tech, level);
            if (!rules || !researchClock_.now || !tech.difficulty || !target || !progress || *progress < 0 || *progress > 100) continue;
            const auto rule = [&](const char* key) { return Number(Lookup(rules->fields, key)); };
            const auto base = rule("research_base_days"), difficulty = rule("difficulty_factor"),
                cap = rule("research_discount_cap"), ahead = rule("year_impact");
            if (!base || !difficulty || !cap || !ahead) continue;
            double discount = 0;
            bool complete = true;
            if (const auto* inputs = As<Value::List>(Lookup(tech.definition->fields, "research_bonus_from")))
                for (const auto& block : *inputs)
                    if (const auto* weights = As<Value::Object>(&block))
                        for (const auto& [key, weight] : *weights)
                        {
                            const auto category = categories_.find(key);
                            const auto factor = Number(&weight);
                            if (!factor || category == categories_.end() || !category->second.knowledge) { complete = false; continue; }
                            const auto practice = std::clamp(*category->second.knowledge, 0.0, 20.0) - 5.0;
                            discount += 0.1 * (practice > 1.0 ? std::sqrt(practice) : practice) * *factor;
                        }
            const double cost = *base * (1 + *difficulty * *tech.difficulty) * (1 - std::min(*cap, discount))
                * (1 + *ahead * std::max(0.0, *target - static_cast<double>(researchClock_.date.year)));
            if (complete && cost > 0 && std::isfinite(cost))
                data.Set("research.date", researchClock_.Finish(std::ceil((100 - *progress) * cost / (100 * investment)), local));
        }
    }
    void SetDetail(PlayerFrontend& frontend, const Session& session)
    {
        const auto found = technologies_.find(selected_);
        effects_.clear();
        root_.Set("economy.detail", found != technologies_.end());
        root_.Set("economy.can_start", false);
        if (found == technologies_.end()) return;
        const auto& tech = found->second;
        const auto level = DisplayLevel(tech);
        const bool queued = runningProgress_.count(tech.key) != 0;
        root_.Set("economy.selected_queued", queued);
        root_.Set("research.has_photo", !tech.photo.empty());
        const bool single = tech.additionalOffset && tech.maxLevel && (*tech.additionalOffset == 0 || *tech.maxLevel <= 1);
        const bool finished = single && level && *level >= 1;
        root_.Set("research.finished", finished);
        SetFinishIcon(root_, tech, false);
        const auto local = [&](const std::string& key) { return Local(frontend, key); };
        const auto name = local(tech.key);
        std::string title = name, model;
        if (level)
        {
            const double next = single ? 1.0 : *level + 1;
            if (!name.empty()) title += " (" + Format(next) + ")";
            const auto suffix = tech.key + "_" + Format(single ? *level : next);
            if (!researchTag_.empty()) model = local(researchTag_ + "_" + suffix);
            if (model.empty()) model = local(suffix);
            if (model.empty() && !name.empty()) model = single ? name : name + ": " + Format(next);
            std::string repertoire;
            for (auto& line : research::Effects(*tech.definition, next, researchTag_, researchUnits_, researchBuildings_, local))
            {
                repertoire += line;
                Data data;
                data.Set("research.effect", std::move(line));
                effects_.push_back({effects_.size() + 1, {}, std::move(data)});
            }
            if (const auto* entry = frontend.Interpreter().FindWindow("detail_entry"); entry && !repertoire.empty())
                for (const auto& box : entry->children)
                    if (box.name == "text" && !box.font.empty()) frontend.PrepareTooltipText(box.font, repertoire);
        }
        root_.Set("economy.selected_name", title);
        root_.Set("economy.selected_level", model);
        root_.Set("economy.selected_desc", local(tech.key + "_desc"));
        root_.Set("economy.selected_difficulty", finished ? std::string{} : ResearchDifficulty(tech.difficulty));
        root_.Set("economy.selected_year", finished ? std::string{} : Format(TargetYear(tech, level)));
        const bool start = MayStartResearch(session, tech);
        root_.Set("economy.can_start", start);
        root_.Set("research.can_toggle", start || queued);
        root_.Set("research.start", local(queued ? "cancel" : "ITEM_RESEARCH_START"));
    }
    static std::string ResearchDifficulty(std::optional<double> difficulty)
    { return difficulty ? (*difficulty < 3 ? "§G" : *difficulty > 5 ? "§R" : "§Y") + Format(difficulty) : std::string{}; }

    static Rect Intersect(Rect first, Rect second)
    {
        const int left = std::max(first.x, second.x), top = std::max(first.y, second.y);
        return {left, top, std::max(0, std::min(first.x + first.width, second.x + second.width) - left),
            std::max(0, std::min(first.y + first.height, second.y + second.height) - top)};
    }
    static Rect VisibleArea(const Widget& slot, Rect viewport)
    {
        return Intersect(slot.rect, slot.hasClipRect ? Intersect(slot.clipRect, viewport) : viewport);
    }
    void ReadLeadership(const PlayerFrontend& frontend, const Session& session, const Snapshot& snapshot)
    {
        static constexpr const char* titles[]{"DISTRIBUTE_RESEARCH", "DISTRIBUTE_ESPIONAGE", "DISTRIBUTE_DIPLOMACY", "DISTRIBUTE_NCO"};
        const auto field = [&](const char* name) { return Field(session, snapshot, player_, "dillen.country.political_leadership", name); };
        leadershipGross_ = researchClock_.Gross(field("leadership"));
        const auto* allocation = field("allocation");
        const auto* status = As<std::string>(field("allocation_status"));
        const bool applied = status && (*status == "applied_initial_shares" || *status == "applied_native_reset" || *status == "applied_command");
        const auto* revision = As<std::int64_t>(Member(allocation, "revision"));
        const auto* supply = Field(session, snapshot, player_, "dillen.country.supply", "allocation");
        const auto* mirror = Member(supply, "ic_slider_locks");
        const auto* mask = As<std::int64_t>(mirror);
        const bool validMask = As<Value::Object>(supply) && (!mirror || (mask && *mask >= 0 && *mask < 64));
        leadershipLocks_ = validMask && mask ? static_cast<int>(*mask & 15) : 0;
        bool valid = active_ && leadershipGross_ && *leadershipGross_ > 0 && applied && validMask && revision && *revision >= 0
            && *revision < std::numeric_limits<std::int64_t>::max();
        std::int64_t sum = 0;
        for (std::size_t index = 0; index < leadership_.size(); ++index)
        {
            auto& row = leadership_[index];
            row.data.Set("economy.budget_title", Local(frontend, titles[index]));
            const auto* slot = Member(Member(allocation, "slots"), ResearchLeadershipDrag::screenKeys[index]);
            const auto* share = As<std::int64_t>(Member(slot, "share_q15"));
            const auto* efficiency = As<std::int64_t>(Member(slot, "efficiency_q15"));
            if (!efficiency || *efficiency < 0 || *efficiency > 2147483647) valid = false;
            if (!applied || !share || *share < 0 || *share > ResearchLeadershipDrag::scale) { valid = false; continue; }
            row.share = *share;
            sum += *share;
        }
        leadershipRevision_.reset();
        if (valid && sum <= ResearchLeadershipDrag::scale && session.FindNativeEffectCommand("game.technology.algorithms", "set_research_leadership"))
            leadershipRevision_ = *revision;
        leadership_[2].needCents = DiplomacyNeed(session, snapshot);
        if (leadershipDrag_ && (leadershipGross_ != leadershipDrag_->grossMilli || leadershipRevision_ != leadershipDrag_->revision
            || (leadershipPins_ | leadershipLocks_) != leadershipDrag_->locks
            || !std::equal(leadership_.begin(), leadership_.end(), leadershipDrag_->original.begin(),
                [](const LeadershipRow& row, std::int64_t share) { return row.share == share; }))) CancelResearchDrag();
    }
    std::optional<std::int64_t> DiplomacyNeed(const Session& session, const Snapshot& snapshot) const
    {
        const auto* rules = session.StaticDefinitions().Find(kernel::StableStaticDefinitionTypeId("dillen.country.political_pools.rules"),
            "dillen.country.political_pools.native");
        const auto* rate = rules ? As<std::int64_t>(Lookup(rules->fields, "diplomacy_rate_milli")) : nullptr;
        const auto type = kernel::StableRelationTypeId("dillen.diplomacy.faction_pact_actor");
        if (!rate || *rate <= 0 || !session.Catalog().FindRelationLayout(type)) return {};
        std::int64_t count = 0;
        for (const auto id : snapshot.Relations().Incoming(type, player_))
        {
            const auto* link = snapshot.Relations().Find(id);
            if (!link) return {};
            const auto* kind = As<std::string>(Field(session, snapshot, link->source, "dillen.diplomacy.faction_pact_state", "kind"));
            const auto* ended = As<std::int64_t>(Field(session, snapshot, link->source, "dillen.diplomacy.faction_pact_state", "ended_units"));
            if (!kind || !ended) return {};
            if (*kind == "influence" && *ended == -1) ++count;
        }
        if (!count) return 0;
        const auto due = Number(Field(session, snapshot, player_, "dillen.diplomacy.faction_seat", "upkeep_due"));
        if (!due || *due != static_cast<double>(count) || count > std::numeric_limits<std::int64_t>::max() / 1000000) return {};
        return (count * 1000000 / *rate) / 10;
    }
    void ResearchCaptions(const PlayerFrontend& frontend)
    {
        using Budget = ResearchLeadershipDrag;
        auto label = Local(frontend, "DISPOSAL_OF_LEADERSHIP");
        if (leadershipGross_ && !label.empty()) label += ":§Y " + Budget::Points(Budget::Cents(*leadershipGross_, Budget::scale));
        root_.Set("research.leadership_label", label);
        const auto share = leadershipDrag_ ? std::optional<std::int64_t>(leadershipDrag_->preview[0]) : leadership_[0].share;
        std::string projects;
        if (leadershipGross_ && share && researchCount_)
        {
            projects = Local(frontend, "CURR_RES_LABEL");
            const auto replace = [&](const char* token, const std::string& value) {
                const auto index = projects.find(token);
                if (index != std::string::npos) projects.replace(index, std::string_view(token).size(), value);
            };
            const auto allocated = *leadershipGross_ * *share / Budget::scale;
            replace("$CURR$", (*researchCount_ > static_cast<std::uint64_t>((allocated + 999) / 1000) ? std::string("§Y") : std::string("§G"))
                + std::to_string(*researchCount_) + "§W");
            replace("$MAX$", Budget::Points(Budget::Cents(*leadershipGross_, *share)));
        }
        root_.Set("research.projects_label", projects);
    }
    ResearchLeadershipDrag LeadershipEdit(int index) const
    {
        ResearchLeadershipDrag edit;
        edit.row = index;
        edit.locks = leadershipLocks_ | leadershipPins_;
        if (!leadershipRevision_ || !leadershipGross_) return edit;
        edit.grossMilli = *leadershipGross_;
        edit.revision = *leadershipRevision_;
        for (std::size_t row = 0; row < leadership_.size(); ++row) edit.original[row] = *leadership_[row].share;
        edit.preview = edit.original;
        return edit;
    }
    void CommitLeadership(const ResearchLeadershipDrag& edit, PlayerFrontend& frontend, Session& session)
    {
        if (edit.preview == edit.original) return;
        Invoke(session, "game.technology.algorithms", "set_research_leadership",
            std::to_string(edit.NativePair(0)), std::to_string(edit.NativePair(2)));
        publication_.reset();
        Refresh(frontend, session);
        PublishOutcome(frontend);
    }
    static std::optional<double> LeadershipTrack(const PlayerFrontend& frontend, int index, double pointer)
    {
        const Widget* track = nullptr;
        const Widget* thumb = nullptr;
        for (const auto& part : frontend.extraWidgets)
        {
            if (!part.visible || !part.definition || part.listName != "country_leadership_sliders" || part.listIndex != index) continue;
            if (part.definition->name == "ds_TrackButton") track = &part;
            if (part.definition->name == "ds_SliderButton") thumb = &part;
        }
        if (!track || !thumb || track->rect.width <= thumb->rect.width) return {};
        return std::clamp((pointer - track->rect.x - thumb->rect.width / 2.0) / (track->rect.width - thumb->rect.width), 0.0, 1.0);
    }
    bool LeadershipClick(const Event& event, PlayerFrontend& frontend, Session& session)
    {
        const int index = event.sourceListIndex;
        if (!leadershipRevision_ || index < 0 || index >= 4 || event.sourceListName != "country_leadership_sliders"
            || !event.hasItemId || event.itemId != static_cast<std::uint64_t>(index + 1) || (leadershipLocks_ & (1 << index))) return true;
        CancelResearchDrag();
        if (event.action == "economy.leadership_lock" && (event.sourceWidgetName == "ds_TrackButton" || event.sourceWidgetName == "ds_SliderButton"))
        { leadershipPins_ ^= 1 << index; return true; }
        auto edit = LeadershipEdit(index);
        const bool pin = event.action == "economy.leadership_need" && event.sourceWidgetName == "ic_need_button";
        if (pin) edit.locks &= ~(1 << index);
        if (!edit.Editable()) return true;
        if (event.action == "economy.leadership_track" && event.sourceWidgetName == "ds_TrackButton")
        {
            if (const auto target = LeadershipTrack(frontend, index, frontend.Input().dragStartMouseX))
            { edit.initialNormalized = -1; edit.Move(*target); CommitLeadership(edit, frontend, session); }
            return true;
        }
        if (pin && leadership_[index].needCents) edit.MoveToCents(*leadership_[index].needCents);
        else if (event.action == "economy.leadership_more" && event.sourceWidgetName == "ds_downButton") edit.Step(1);
        else if (event.action == "economy.leadership_less" && event.sourceWidgetName == "ds_upButton") edit.Step(-1);
        else return true;
        CommitLeadership(edit, frontend, session);
        if (pin && (edit.preview == edit.original || committed_)) leadershipPins_ |= 1 << index;
        return true;
    }
    bool HandleLeadershipDrag(const Event& event, PlayerFrontend& frontend, Session& session, Country player)
    {
        using Phase = presentation::gui::GuiActionPhase;
        if (event.phase != Phase::DragStart && event.phase != Phase::Drag && event.phase != Phase::DragEnd) return false;
        if (&session != session_ || player != player_ || !SameWorld(session)
            || WorldRestarted(session.Runtime().AcquireQuerySnapshot()))
        { CancelResearchDrag(); return true; }
        Refresh(frontend, session);
        const int index = event.sourceListIndex;
        const bool track = event.sourceWidgetName == "ds_TrackButton";
        const auto normalized = event.parameters.find(track ? "dragx" : "normalized");
        if (!leadershipRevision_ || index < 0 || index >= static_cast<int>(leadership_.size()) || !LeadershipEdit(index).Editable()
            || event.sourceListName != "country_leadership_sliders" || (!track && event.sourceWidgetName != "ds_SliderButton")
            || !event.hasItemId || event.itemId != static_cast<std::uint64_t>(index + 1) || normalized == event.parameters.end())
        { CancelResearchDrag(); return true; }
        double amount = 0;
        const auto& text = normalized->second;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), amount);
        if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || !std::isfinite(amount))
        { CancelResearchDrag(); return true; }
        if (track) amount = LeadershipTrack(frontend, index, amount).value_or(-1.0);
        if (amount < 0 || amount > 1) { CancelResearchDrag(); return true; }
        if (event.phase == Phase::DragStart)
        {
            auto& drag = leadershipDrag_.emplace(LeadershipEdit(index));
            drag.fromTrack = track;
            drag.initialNormalized = track ? -1 : amount;
            if (track) drag.Move(amount);
            committed_ = false;
            error_.clear();
            PublishOutcome(frontend);
            return true;
        }
        if (!leadershipDrag_ || leadershipDrag_->row != index || leadershipDrag_->fromTrack != track) { CancelResearchDrag(); return true; }
        leadershipDrag_->Move(amount);
        if (event.phase != Phase::DragEnd) return true;
        const auto drag = *leadershipDrag_;
        CancelResearchDrag();
        CommitLeadership(drag, frontend, session);
        return true;
    }
    void AppendLeadership(PlayerFrontend& frontend, const Widget& panel, Rect viewport)
    {
        const auto& gui = frontend.Interpreter();
        const auto* first = gui.FindPosition("leadership_slider_start");
        const auto* step = gui.FindPosition("leadership_slider_offset");
        if (!first || !step) return;
        const auto container = gui.ResolveRootRect("country_leadership_sliders", frontend.Context(root_));
        const auto clip = Intersect(VisibleArea(panel, viewport), container);
        if (clip.width <= 0 || clip.height <= 0) return;
        for (int index = 0; index < static_cast<int>(leadership_.size()); ++index)
        {
            const auto& row = leadership_[index];
            auto display = row.data;
            const auto share = leadershipDrag_ ? std::optional<std::int64_t>(leadershipDrag_->preview[index]) : row.share;
            if (share && leadershipGross_)
            {
                const auto cents = ResearchLeadershipDrag::Cents(*leadershipGross_, *share);
                const std::string colour = index == 2 && row.needCents ? (*row.needCents > cents ? "§R" : "§W") : "";
                display.Set("economy.budget_value", colour + ResearchLeadershipDrag::Points(cents));
            }
            const auto need = row.needCents ? Local(frontend, "SLIDER_NEED") : std::string{};
            display.Set("research.has_need", !need.empty());
            if (!need.empty()) display.Set("research.need", need + ResearchLeadershipDrag::Points(*row.needCents));
            auto context = frontend.Context(display);
            context.rootClientRect = container;
            context.windowOffsetX += first->x + step->x * index;
            context.windowOffsetY += first->y + step->y * index;
            auto widgets = gui.ResolveWindowLayout("tech_slider", context);
            const auto bar = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
                return widget.visible && widget.definition && widget.definition->name == "actual_slider";
            });
            if (bar == widgets.end()) continue;
            const auto bounds = bar->rect;
            const auto* scrollbar = bar->definition;
            const auto width = [&](const char* name) {
                const auto part = std::find_if(widgets.begin(), widgets.end(), [&](const Widget& widget) {
                    return widget.visible && widget.definition && widget.definition->name == name;
                });
                return part == widgets.end() ? 0 : part->rect.width;
            };
            const int left = width("ds_upButton"), right = width("ds_downButton");
            const Rect track{bounds.x + left, bounds.y, std::max(0, bounds.width - left - right), bounds.height};
            const bool editable = LeadershipEdit(index).Editable();
            const auto rowBegin = frontend.extraWidgets.size();
            for (auto& widget : widgets)
            {
                if (!widget.visible || !widget.definition) continue;
                const auto& name = widget.definition->name;
                if (name == scrollbar->trackName)
                {
                    widget.rect = track;
                    widget.enabled = leadershipRevision_.has_value() && !(leadershipLocks_ & (1 << index));
                }
                if (name == "ds_upButton" || name == "ds_downButton")
                {
                    widget.rect.x = name == "ds_upButton" ? bounds.x : bounds.x + bounds.width - right;
                    widget.rect.y = bounds.y;
                    auto stepEdit = LeadershipEdit(index);
                    widget.enabled = stepEdit.Step(name == "ds_upButton" ? -1 : 1);
                }
                if (name == "ic_need_button")
                    widget.enabled = row.needCents && leadershipRevision_ && !(leadershipLocks_ & (1 << index));
                if (widget.definition->name == scrollbar->sliderName)
                {
                    if (!share || !leadershipGross_ || !*leadershipGross_) continue;
                    widget.rect.x = track.x + static_cast<int>(std::lround(std::max(0, track.width - widget.rect.width) * (*share / 32768.0)));
                    widget.rect.y = bounds.y + (bounds.height - widget.rect.height) / 2;
                    widget.enabled = editable;
                    ++widget.zOrder;
                }
                widget.listName = "country_leadership_sliders";
                widget.listIndex = index;
                widget.listItemId = static_cast<std::uint64_t>(index + 1);
                widget.zOrder += baseZ_ + panel.zOrder + 1;
                widget.clipRect = widget.hasClipRect ? Intersect(widget.clipRect, clip) : clip;
                widget.hasClipRect = true;
                widget.order = frontend.extraWidgets.size();
                frontend.extraWidgets.push_back(std::move(widget));
            }
            std::stable_sort(frontend.extraWidgets.begin() + rowBegin, frontend.extraWidgets.end(),
                [](const Widget& lower, const Widget& upper) { return lower.zOrder < upper.zOrder; });
            for (auto position = rowBegin; position < frontend.extraWidgets.size(); ++position)
                frontend.extraWidgets[position].order = position;
            for (auto label : gui.BuildTextCommands("tech_slider", context))
            {
                label.listName = "country_leadership_sliders";
                label.listIndex = index;
                label.listItemId = static_cast<std::uint64_t>(index + 1);
                label.zOrder += baseZ_ + panel.zOrder + 1;
                label.clipRect = label.hasClipRect ? Intersect(label.clipRect, clip) : clip;
                label.hasClipRect = true;
                frontend.extraText.push_back(std::move(label));
            }
        }
    }
    static void Place(PlayerFrontend& frontend, const Widget& slot, Rect clip, const std::string& prototype,
        const Data& data, int index, std::uint64_t id, int horizontal, int vertical)
    {
        auto context = frontend.Context(data);
        context.rootClientRect = slot.rect;
        context.windowOffsetX += horizontal;
        context.windowOffsetY += vertical;
        const auto decorate = [&](auto& item) {
            item.listName = slot.definition->name;
            item.listIndex = index;
            item.listItemId = id;
            item.zOrder += baseZ_ + slot.zOrder + 1;
            item.opacity *= slot.opacity;
            item.clipRect = item.hasClipRect ? Intersect(item.clipRect, clip) : clip;
            item.hasClipRect = true;
        };
        const auto& gui = frontend.Interpreter();
        for (auto widget : gui.ResolveWindowLayout(prototype, context))
        {
            if (!widget.visible) continue;
            decorate(widget);
            widget.enabled = widget.enabled && slot.enabled;
            widget.order = frontend.extraWidgets.size();
            frontend.extraWidgets.push_back(std::move(widget));
        }
        for (auto label : gui.BuildTextCommands(prototype, context))
        { decorate(label); frontend.extraText.push_back(std::move(label)); }
    }
    void AppendQueue(PlayerFrontend& frontend, const Widget& slot, Rect viewport, const char* prototype,
        const std::vector<Project>& rows, ScrollArea& area)
    {
        const auto* row = frontend.Interpreter().FindWindow(prototype);
        if (!row || row->rect.height <= 0) return;
        area.clip = VisibleArea(slot, viewport);
        area.step = std::max(1, row->rect.height + slot.definition->spacing);
        const auto count = static_cast<int>(std::min<std::size_t>(rows.size(), std::numeric_limits<int>::max() / area.step));
        area.maximum = std::max(0, count * area.step - slot.definition->spacing - slot.rect.height);
        area.offset = std::clamp(area.offset, 0, area.maximum);
        if (area.clip.width == 0 || area.clip.height == 0) return;
        const int first = std::max(0, (area.offset + area.clip.y - slot.rect.y - slot.definition->textBorderY) / area.step - 1);
        for (int index = first; index < count; ++index)
        {
            const int top = slot.definition->textBorderY + index * area.step - area.offset;
            if (slot.rect.y + top >= area.clip.y + area.clip.height) break;
            if (slot.rect.y + top + row->rect.height <= area.clip.y) continue;
            Place(frontend, slot, area.clip, prototype, rows[index].data, index, rows[index].id, slot.definition->textBorderX, top);
        }
    }
    void AppendTree(PlayerFrontend& frontend, const Widget& slot, Rect viewport, const Widget* background, const Widget* detail)
    {
        const auto* entry = frontend.Interpreter().FindWindow("tech_entry");
        if (!entry) return;
        auto& area = treeScroll_;
        area.clip = VisibleArea(slot, viewport);
        if (background && background->rect.width > 0 && background->rect.height > 0)
            area.clip = Intersect(area.clip, background->rect);
        if (detail) area.clip.height = std::clamp(detail->rect.y - area.clip.y, 0, area.clip.height);
        if (area.clip.width == 0 || area.clip.height == 0) return;
        area.step = std::max(1, entry->rect.height);
        int lowest = area.clip.y;
        for (const auto& [id, tech] : technologies_)
            if (tech.folder == folder_ && tech.top) lowest = std::max(lowest, slot.rect.y + *tech.top + area.step);
        area.maximum = std::max(0, lowest - area.clip.y - area.clip.height);
        area.offset = std::clamp(area.offset, 0, area.maximum);
        int index = 0;
        for (const auto& [id, tech] : technologies_)
        {
            if (tech.folder != folder_ || !tech.left || !tech.top) continue;
            const int top = *tech.top - area.offset;
            const auto data = cards_.find(id);
            if (data != cards_.end() && slot.rect.y + top + area.step >= area.clip.y && slot.rect.y + top - area.step < area.clip.y + area.clip.height)
            {
                const auto first = frontend.extraWidgets.size();
                Place(frontend, slot, area.clip, "tech_entry", data->second, index, id, *tech.left, top);
                const auto input = std::find_if(frontend.extraWidgets.begin() + first, frontend.extraWidgets.end(), [](const Widget& widget) {
                    return widget.definition && widget.definition->name == "input_box";
                });
                if (input != frontend.extraWidgets.end())
                {
                    auto box = *input;
                    box.zOrder -= baseZ_;
                    AppendResearchInputs(frontend, box, area.clip, tech, true);
                }
            }
            ++index;
        }
    }
    void AppendResearchInputs(PlayerFrontend& frontend, const Widget& box, Rect clip, const Technology& tech, bool small) const
    {
        const auto* entry = frontend.Interpreter().FindWindow("tech_category_entry");
        if (!entry || clip.width <= 0 || clip.height <= 0) return;
        const int step = entry->rect.width + box.definition->spacing;
        for (std::size_t index = 0; index < tech.inputs.size(); ++index)
        {
            const auto category = categories_.find(tech.inputs[index]);
            if (category == categories_.end()) continue;
            const auto& sprite = small ? category->second.small : category->second.full;
            if (sprite.empty()) continue;
            Data data;
            data.Set("research.icon", sprite);
            data.Set("research.has_icon", true);
            Place(frontend, box, clip, "tech_category_entry", data, static_cast<int>(index), tech.id, static_cast<int>(index) * step, 0);
        }
    }
    void AppendResearchEffects(PlayerFrontend& frontend, const Widget& list, Rect viewport)
    {
        const auto& gui = frontend.Interpreter();
        const auto* prototype = gui.FindWindow("detail_entry");
        auto& area = effectsScroll_;
        area.clip = VisibleArea(list, viewport);
        if (!prototype || prototype->rect.height <= 0 || area.clip.width <= 0 || area.clip.height <= 0) return;
        area.step = prototype->rect.height + list.definition->spacing;
        std::vector<int> heights;
        int total = 0;
        for (const auto& effect : effects_)
        {
            auto context = frontend.Context(effect.data);
            context.rootClientRect = list.rect;
            int height = prototype->rect.height;
            for (auto label : gui.BuildTextCommands("detail_entry", context))
            {
                label.rect.width = std::min(label.rect.width, list.rect.width);
                height = std::max(height, context.measureText(label).height);
            }
            heights.push_back(height);
            total += height + list.definition->spacing;
        }
        area.maximum = std::max(0, total - list.definition->spacing - list.rect.height);
        area.offset = std::clamp(area.offset, 0, area.maximum);
        int top = -area.offset;
        for (std::size_t index = 0; index < effects_.size() && list.rect.y + top < area.clip.y + area.clip.height; ++index)
        {
            const int height = heights[index];
            if (list.rect.y + top + height > area.clip.y)
            {
                const auto start = frontend.extraText.size();
                Place(frontend, list, area.clip, "detail_entry", effects_[index].data, static_cast<int>(index), effects_[index].id, 0, top);
                for (auto label = frontend.extraText.begin() + start; label != frontend.extraText.end(); ++label)
                { label->rect.width = std::min(label->rect.width, list.rect.width); label->rect.height = height; }
            }
            top += height + list.definition->spacing;
        }
    }
    void ReadKnowledge(const sharing::Catalog& catalog, const sharing::Snapshot& snapshot)
    {
        for (auto& [name, category] : categories_)
        {
            auto value = sharing::Read(catalog, snapshot, player_, name);
            if (value && *value < 0) value.reset();
            category.knowledge = value;
            auto& data = category.data;
            data.Set("research.has_icon", !category.full.empty());
            data.Set("research.icon", category.full);
            data.Set("research.has_value", value.has_value());
            data.Set("research.has_indicator", skillIndicator_ && value.has_value());
            if (!value) continue;
            const auto steps = *value > 0 ? static_cast<int>(std::clamp(*value, 1.0, 20.0)) : 0;
            data.Set("research.skill_frame", 1 + steps);
            std::ostringstream text;
            if (*value < 0.1) text << '-';
            else text << std::fixed << std::setprecision(1) << std::trunc(*value * 10.0) / 10.0;
            data.Set("research.skill", text.str());
        }
    }
    void AppendKnowledge(PlayerFrontend& frontend, const Widget& slot, Rect viewport) const
    {
        const auto clip = VisibleArea(slot, viewport);
        if (clip.width <= 0 || clip.height <= 0) return;
        int index = 0;
        for (const auto& [name, category] : categories_)
        {
            if (category.position)
                Place(frontend, slot, clip, "tech_category_skill_entry", category.data, index, index + 1,
                    category.position->x, category.position->y);
            ++index;
        }
    }

    static const Project* Row(const std::vector<Project>& rows, std::uint64_t id)
    {
        const auto found = std::find_if(rows.begin(), rows.end(), [&](const auto& row) { return row.id == id; });
        return found == rows.end() ? nullptr : &*found;
    }
    void ReadSites(const PlayerFrontend& frontend, const Session& session, const Snapshot& snapshot)
    {
        sites_.clear();
        const auto related = [&](const char* name) {
            std::set<Country> result;
            const auto type = kernel::StableRelationTypeId(name);
            for (const auto id : snapshot.Relations().Outgoing(type, player_))
                if (const auto* edge = snapshot.Relations().Find(id)) result.insert(edge->target);
            return result;
        };
        const auto controlled = related("dillen.country.controls_region");
        for (const auto province : related("dillen.country.owns_region"))
        {
            if (!controlled.count(province)) continue;
            const auto* source = As<std::int64_t>(Field(session, snapshot, province, "dillen.map.geography", "source_id"));
            const auto* sea = As<std::int64_t>(Field(session, snapshot, province, "dillen.map.geography", "is_sea"));
            if (!source || *source <= 0 || !sea || *sea != 0) continue;
            Project site{province.value, std::to_string(*source), {}};
            auto name = Local(frontend, "PROV" + site.key);
            site.data.Set("economy.name", name.empty() ? site.key : name);
            if (!name.empty()) site.data.Set("economy.location", site.key);
            sites_.push_back(std::move(site));
        }
        std::sort(sites_.begin(), sites_.end(), [](const auto& first, const auto& second) {
            return std::make_pair(first.key.size(), first.key) < std::make_pair(second.key.size(), second.key);
        });
    }
    bool ProductionAction(const Event& event, PlayerFrontend& frontend, Session& session)
    {
        const auto& action = event.action;
        const auto control = [&](const char* name) {
            return event.sourceWidgetName == name && event.sourceListName.empty() && !event.hasItemId;
        };
        if (!builder_.empty())
        {
            if (action == "economy.builder_close")
            { if (control("cancel")) BackFromProductionBuilder(); return true; }
            if (action == "economy.unit_select")
            {
                if (event.sourceWidgetName == "select" && event.sourceListName == "queue" && event.hasItemId
                    && event.sourceListIndex >= 0 && static_cast<std::size_t>(event.sourceListIndex) < choices_.size()
                    && choices_[event.sourceListIndex].id == event.itemId && unit_ != event.itemId)
                { unit_ = event.itemId; equipmentScroll_ = {}; SetDesign(frontend); }
                return true;
            }
            if (action == "economy.builder_sort")
            {
                if (!event.hasItemId && event.sourceWidgetName.compare(0, 5, "sort_") == 0
                    && root_.ResolveBool("builder." + event.sourceWidgetName))
                {
                    sortColumn_ = event.sourceWidgetName.substr(5);
                    sortAscending_ = nextAscending_[sortColumn_];
                    nextAscending_[sortColumn_] = !sortAscending_;
                    pickerScroll_.offset = 0;
                    SortChoices();
                }
                return true;
            }
            if (action == "economy.serial_add" || action == "economy.serial_sub")
            {
                if (!control(action == "economy.serial_add" ? "serial_plus" : "serial_minus")) return true;
                if (action == "economy.serial_add" && serial_ < 99) ++serial_;
                if (action == "economy.serial_sub" && serial_ > 1) --serial_;
                SetDesign(frontend);
                return true;
            }
            if (action == "economy.reserve" && builder_ == "land")
            { if (control("as_reserves")) { reserve_ = !reserve_; SetChoices(frontend); } return true; }
            if (action != "economy.unit_order") return false;
            if (!control("accept")) return true;
            const auto* choice = Row(choices_, unit_);
            if (!choice || !root_.ResolveBool("economy.can_order")) return true;
            Invoke(session, "game.production", reserve_ ? "queue_reserve" : "queue_unit", choice->key, std::to_string(serial_));
            if (committed_) BackFromProductionBuilder();
        }
        else if (action == "economy.builder.land" || action == "economy.builder.naval" || action == "economy.builder.air")
        {
            if (!root_.ResolveBool("economy.producer") || !control(action == "economy.builder.land" ? "brig_attach"
                : action == "economy.builder.air" ? "build_air_button" : "build_ship_button")) return true;
            builder_ = action.substr(std::string("economy.builder.").size());
            icDrag_.reset();
            unit_ = 0;
            reserve_ = false;
            serial_ = 1;
            pickerScroll_ = {};
            equipmentScroll_ = {};
            sortColumn_ = "prio";
            sortAscending_ = false;
            nextAscending_.clear();
            SetChoices(frontend);
            return true;
        }
        else if (action.compare(0, 17, "economy.building.") == 0)
        {
            const auto key = action.substr(17);
            if (!root_.ResolveBool("economy.buildable." + key)) { error_ = "This building cannot be ordered for later deployment"; return true; }
            Invoke(session, "game.events", "queue_building", key);
        }
        else if (action == "economy.deploy_close")
        {
            if (deployment_) deployment_ = 0;
            else deployDismissed_ = true;
            deploymentScroll_ = {};
            return true;
        }
        else if (action == "economy.deploy_select" || action == "economy.deploy_target")
        {
            if (deployDismissed_ || !event.hasItemId || event.sourceListName != "deployment_queue") return true;
            if (action == "economy.deploy_select")
            {
                if (!deployment_ && Row(ready_, event.itemId))
                {
                    deployment_ = event.itemId;
                    deploymentScroll_ = {};
                    ReadSites(frontend, session, *session.Runtime().AcquireQuerySnapshot());
                }
                return true;
            }
            const auto* project = Row(ready_, deployment_);
            const auto* site = Row(sites_, event.itemId);
            if (!site || !project) { error_ = "Deployment project or target is no longer available"; return true; }
            Invoke(session, "game.production", project->key == "military" ? "deploy_unit" : "deploy_building",
                std::to_string(deployment_), site->key);
            if (committed_) { deployment_ = 0; deploymentScroll_ = {}; }
        }
        else return false;
        publication_.reset();
        Refresh(frontend, session);
        return true;
    }
    void AppendAuxiliary(PlayerFrontend& frontend, const char* name, const char* list, const char* row,
        const std::vector<Project>& entries, ScrollArea& area)
    {
        const auto context = frontend.Context(root_);
        const auto& gui = frontend.Interpreter();
        auto widgets = gui.ResolveWindowLayout(name, context);
        std::optional<Widget> slot, stats, equipment;
        int detailsBottom = context.rootClientRect.y + context.rootClientRect.height;
        for (auto& widget : widgets)
        {
            if (!widget.definition || !widget.visible) continue;
            widget.zOrder += 40;
            if (widget.definition->name == list) slot = widget;
            if (!builder_.empty())
            {
                const auto& widgetName = widget.definition->name;
                if (widgetName == "cancel") detailsBottom = std::min(detailsBottom, widget.rect.y);
                if (widgetName == "stats_pos") { stats = widget; widget.enabled = false; }
                if (widgetName == "models" || widgetName == "selected_plane_desc_list")
                { equipment = widget; widget.enabled = false; }
                if ((widgetName == "selected_brigade_photo" || widgetName == "selected_plane_photo"
                    || widgetName == "selected_ship_photo") && !designPhoto_.empty())
                    frontend.images.push_back({widget, designPhoto_, "stretch"});
            }
            if (widget.definition->name == "as_reserves") widget.sourcedFrame = reserve_ ? 2 : 1;
            widget.zOrder += baseZ_;
            widget.order = frontend.extraWidgets.size();
            frontend.extraWidgets.push_back(std::move(widget));
        }
        for (auto label : gui.BuildTextCommands(name, context))
        { label.zOrder += baseZ_ + 40; frontend.extraText.push_back(std::move(label)); }
        area.clip = {};
        if (slot) AppendQueue(frontend, *slot, context.rootClientRect, row, entries, area);
        if (builder_.empty()) return;
        equipmentScroll_.clip = {};
        if (slot && stats)
            if (const auto* selected = Row(choices_, unit_))
            {
                stats->rect.width = slot->rect.width;
                const auto* prototype = gui.FindWindow(row);
                if (prototype)
                {
                    stats->rect.height = prototype->rect.height;
                    auto data = selected->data;
                    data.Set("builder.pick", false);
                    Place(frontend, *stats, VisibleArea(*stats, context.rootClientRect), row, data, 0, unit_, 0, 0);
                }
            }
        if (equipment)
        {
            if (equipment->definition->name == "models")
                equipment->rect.height = std::clamp(detailsBottom - equipment->rect.y, 0, equipment->rect.height);
            AppendQueue(frontend, *equipment, context.rootClientRect, builder_ == "air" ? "air_desc_entry" : "shipbuild_model_entry",
                equipment_, equipmentScroll_);
        }
    }

    static std::optional<Value> Literal(kernel::MechanismValueKind kind, const std::string& input)
    {
        if (kind == kernel::MechanismValueKind::String) return Value(input);
        if (kind != kernel::MechanismValueKind::Integer || input.empty()) return std::nullopt;
        std::int64_t number = 0;
        const auto parsed = std::from_chars(input.data(), input.data() + input.size(), number);
        if (parsed.ec != std::errc{} || parsed.ptr != input.data() + input.size()) return std::nullopt;
        return Value(number);
    }
    void Specialize(const Session& session, const authoring::NativeEffectCommand& command, CommandEntry& entry)
    {
        const auto& types = command.effect->parameterTypes;
        std::vector<Value> arguments;
        if (types.size() == (entry.quantity.empty() ? 1u : 2u))
            for (std::size_t index = 0; index < types.size(); ++index)
            {
                auto value = Literal(types[index], index == 0 ? entry.scalar : entry.quantity);
                if (!value) break;
                arguments.push_back(std::move(*value));
            }
        if (commands_.resolutions++ % commandCapacity_ == 0) commands_.resolver = kernel::CreateAlgorithmSemanticResolutionCache();
        kernel::AlgorithmSemanticBuildReport report;
        if (!authoring::ResolveNativeEffectCommand(command, arguments, session.Catalog(),
                entry.transaction, report, commands_.resolver.get()))
            entry.issue = report.issues.empty() ? "Native economy command resolution failed" : report.issues.front().message;
    }
    const CommandEntry& ResolveCommand(const Session& session, const CommandName& command, const std::string& scalar, const std::string& quantity)
    {
        auto& entries = commands_.entries;
        const auto hit = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) {
            return entry.command == command && entry.scalar == scalar && entry.quantity == quantity;
        });
        if (hit != entries.end())
        {
            ++commands_.hits;
            entries.splice(entries.begin(), entries, hit);
            return entries.front();
        }
        if (entries.size() == commandCapacity_) entries.pop_back();
        auto& entry = entries.emplace_front(CommandEntry{command, scalar, quantity, {}, {}});
        const auto* prepared = session.FindNativeEffectCommand(command.first, command.second);
        if (!prepared) { entry.issue = "Native economy command was not selected: " + command.first + "::" + command.second; return entry; }
        commands_.templates.insert(command);
        Specialize(session, *prepared, entry);
        return entry;
    }
    void Invoke(Session& session, const std::string& library, const std::string& operation, const std::string& scalar,
        const std::string& quantity = {})
    {
        if (scalar.empty() || scalar.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != std::string::npos
            || quantity.find_first_not_of("0123456789") != std::string::npos)
        { error_ = "Invalid native economy command argument"; return; }
        const auto& entry = ResolveCommand(session, {library, operation}, scalar, quantity);
        if (!entry.issue.empty() || !entry.transaction.resolved) { error_ = entry.issue; return; }
        const auto& transaction = entry.transaction;
        const auto& roles = transaction.effects.subject.roles;
        auto arguments = Arguments(player_, roles.size());
        if (operation == "deploy_unit")
        {
            const auto worldType = kernel::StableEntityTypeId("dillen.world.state");
            const auto snapshot = session.Runtime().AcquireQuerySnapshot();
            const auto& worlds = snapshot->Entities().FindByType(worldType);
            if (worlds.size() != 1 || roles.size() != 1 || roles.front().schema.name != "world")
            { error_ = "Unit deployment requires one authoritative world and its world role"; return; }
            arguments.roles.front() = std::vector<kernel::MechanismReference>{
                {kernel::MechanismReferenceKind::Entity, worldType.value, worlds.front().value}};
        }
        Record(session.Runtime().ApplySemanticTransaction(transaction, arguments, session.World().Tick(), Policy()));
    }
};

}

#include "economy_production.hpp"
