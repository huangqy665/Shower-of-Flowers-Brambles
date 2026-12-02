#include <charconv>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <future>
#include <iomanip>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef FindWindow
#undef FindWindow
#endif
#endif

#include "frontend.hpp"
#include "event_window_drag_check.hpp"
#include "diplomacy_view.hpp"
#include "diplomacy_victory_check.hpp"
#include "../../tests/diplomacy_action_rows_check.hpp"
#include "panel_slider_check.hpp"
#include "production_ic_check.hpp"
#include "production_builder_check.hpp"
#include "government_graphics_check.hpp"
#include "war_statistics_check.hpp"
#include "diplomacy_passage.hpp"
#include "diplomacy_offers.hpp"
#include "expedition_dialog.hpp"
#include "sharing_dialog.hpp"
#include "licence_dialog.hpp"
#include "licence_check.hpp"
#include "war_choice_dialog.hpp"
#include "sharing_window_check.hpp"
#include "parameter_receipts.hpp"
#include "map_labels.hpp"
#include "presentation_sources.hpp"
#include "player_start.hpp"
#include "topbar_flag.hpp"
#include "topbar_economy_check.hpp"
#include "topbar_readings.hpp"
#include "../native_map_view.hpp"
#include "../native_world_inspector.hpp"
#include "../native_world_session.hpp"
#include "debug_console.hpp"
#include "fixed_point.hpp"
#include "gui_condition_groups.hpp"
#include "gui_query_publisher.hpp"
#include "localisation_csv.hpp"
#include "native_interaction_panel.hpp"
#include "runtime_persistence.hpp"
#include "source_provenance.hpp"

namespace {

using namespace dillen;
namespace gui = presentation::gui;
namespace fs = std::filesystem;

void Require(bool value, const std::string& message) { if (!value) throw std::runtime_error(message); }

class PlayerApplication
{
public:
    ~PlayerApplication()
    {
        if (operation_.valid()) operation_.wait();
        if (loading_.valid()) loading_.wait();
        frontend_.CloseRenderer();
        if (map_) map_->Close();
        CloseShell();
    }

    void Initialize(const std::string& date, const std::string& player, bool presentationOnly = false, bool backgroundCheck = false)
    {
        backgroundCheck_ = backgroundCheck;
        shell_ = SDL_CreateWindow("Dillen - Loading native presentation", 1600, 900,
            SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | (backgroundCheck ? SDL_WINDOW_HIDDEN : 0));
        Require(shell_ != nullptr, SDL_GetError());
        shellContext_ = SDL_GL_CreateContext(shell_);
        Require(shellContext_ != nullptr, SDL_GetError());
        window_ = shell_;
        SDL_GL_SetSwapInterval(1);
        assets_ = apps::LoadPlayerPresentation();
        std::string message;
        Require(localisation_.Load("Dillen-Game/localisation", "Dillen-Game/localisation/load_order.tsv",
            "Dillen-Game/localisation/excluded_entries.tsv", message), message);
        Require(groups_.LoadFile("Dillen-Game/common/event_temp.txt", message), message);
        std::string repertoire = "世界日期国家读取存档暂停运行建立缺失失败当前尚未接线原生操作选择来源原文权威状态窗口菜单推进小时";
        frontend_.localize = [this](auto key) { return Localize(key); };
        frontend_.cancelDrag = [this] { tabs_.CancelDrag(); };
        frontend_.listTooltip = [this](const gui::GuiResolvedWidget& widget) -> std::optional<std::string> {
            if (Busy() || !widget.definition) return std::nullopt;
            if (tabs_.IsOpen()) return tabs_.Tooltip(widget);
            if (!decisions_.IsOpen()) return std::nullopt;
            if (widget.listName == "player.decisions.rows") return decisions_.RowTooltip(widget);
            if (widget.listName == "diplomacy.factions" && widget.definition->tooltipSource == "dip.faction_vp_tip")
                return diplomacy_.FactionTip(widget.listItemId);
            if (const auto* goal = diplomacy_.GoalRow(widget.listName, widget.listItemId))
                return Localize(goal->casusBelli);
            if (widget.listName == "diplomacy.alignment" || widget.listName == "diplomacy.members")
                return Localize(diplomacy_.Tag(widget.listItemId));
            if (widget.definition->tooltipSource != "dip.description") return std::nullopt;
            if (widget.listName == apps::DiplomacyOffers::WhiteInbox)
            {
                const auto* item = offers_.WhiteInboxItem(widget.listItemId);
                const auto* reply = item ? offers_.FindRow(item->accept) : nullptr;
                return reply ? std::optional<std::string>{reply->description} : std::nullopt;
            }
            if (widget.listName == "diplomacy.parameters" || widget.listName == "diplomacy.parameter_receipts")
            {
                const auto found = std::find_if(parameterRows_.begin(), parameterRows_.end(), [&](const auto& row) { return row.id == widget.listItemId && row.keySpace == widget.listName; });
                return found != parameterRows_.end() ? std::optional<std::string>{found->data.ResolveText("dip.description")} : std::nullopt;
            }
            if (widget.listName != "diploaction_list") return std::nullopt;
            if (const auto* row = offers_.FindRow(widget.listItemId))
                return row->description;
            for (const auto& row : passage_.Rows()) if (row.id == widget.listItemId) return row.description;
            return std::nullopt;
        };
        presentationOnly_ = presentationOnly;
        startSelection_.Load(assets_, "Dillen-Game", date, player);
        for (const auto& bookmark : startSelection_.Bookmarks())
        {
            repertoire += Localize(bookmark.name);
            repertoire += Localize(bookmark.description);
            for (const auto& tag : bookmark.countries) repertoire += Localize(tag);
        }
        frontend_.Load(assets_, repertoire);
        std::string flagMessage;
        Require(topbarFlag_.Bind(frontend_.Interpreter(), assets_, flagMessage), flagMessage);
        topbarReadings_.SetLocalizer(frontend_.localize);
        topbarReadings_.Bind(assets_, frontend_.Interpreter());
        frontend_.ExtendText(topbarReadings_.Repertoire());
        province_.SetData(frontend_.data);
        province_.SetLocalizer([this](auto key) { return Localize(key); });
        frontend_.action = [this](const auto& action) {
            try { Handle(action); } catch (const std::exception& error) { Status(error.what()); }
        };
        PublishStartSelection();
        frontend_.data.Set("input.save", "Project-Dillen/saves/player.dsave");
        frontend_.data.Set("app.menu", true);
        frontend_.OpenRenderer();
        console_.Register("help", [](const auto&) { return "event <id>; start <date> <tag>; save <path>; load <path>; step; mapmode; world; gaps; menu. ~ closes console. Unknown business remains rejected."; });
        console_.Register("start", [this](const auto& arguments) {
            Require(arguments.size() == 2, "start <date> <tag>");
            Start(arguments[0], arguments[1]);
            return std::string("Starting explicit date and player.");
        });
        for (const auto* command : {"save", "load"})
            console_.Register(command, [this, load = std::string_view(command) == "load"](const auto& arguments) {
                Require(arguments.size() == 1, "save/load <path>");
                frontend_.data.Set("input.save", arguments.front());
                Save(load);
                if (overwritePath_) { console_.Close(); frontend_.data.Set("app.console", false); }
                return std::string("Save/load request submitted; overwrite requires confirmation.");
            });
        console_.Register("step", [this](const auto&) { Step(); return std::string("One tick requested."); });
        console_.Register("mapmode", [this](const auto&) {
            Require(map_ != nullptr, "map not ready");
            map_->SetMode((map_->ActiveMode() + 1) % map_->ModeCount());
            return std::string("Map mode changed.");
        });
        console_.Register("event", [this](const auto& arguments) {
            Require(arguments.size() == 1, "event <id>");
            OpenEvent(arguments.front());
            return panel_.Message();
        });
        console_.Register("pending", [this](const auto&) {
            Require(Ready(), "world not ready");
            presentedCalls_.clear();
            return std::string("Pending notifications will be shown without pausing time.");
        });
        console_.Register("world", [this](const auto&) { return frontend_.data.ResolveText("app.date") + " | " + frontend_.data.ResolveText("app.player"); });
        console_.Register("gaps", [this](const auto&) {
            Require(session_ && !Busy(), "world not ready");
            auto summary = apps::NativeWorldInspector(*session_).Audit().Summary();
            for (const auto& note : startupNotes_) summary += "\n" + note;
            return summary;
        });
        console_.Register("menu", [this](const auto&) { frontend_.data.Set("app.menu", true); return "Menu opened"; });
        console_.Print("Dillen native player frontend. ~ console / help. This integration is not yet the full merged-round delivery.");
        Status("单人游戏进入原生书签与选国界面；日期和推荐国家取自原生内容，CLI 显式配置保留。");
        SDL_SetWindowTitle(window_, "Dillen - Native Player Frontend");
        RefreshFlags();
        frontend_.Layout();
    }

    void PreloadMenu()
    {
        warmingMenu_ = true;
        Start(startSelection_.Date(), startSelection_.Player(), true);
        frontend_.data.Set("app.start_page", false);
        SDL_SetWindowTitle(window_, "Dillen - Loading bookmark history");
        frontend_.Layout();
    }

    void Start(std::string date, std::string player, bool preview = false)
    {
        Require(!Busy(), "a simulation operation is already running");
        ResetOffers();
        if (date.empty()) date = frontend_.data.ResolveText("input.date");
        if (player.empty()) player = frontend_.data.ResolveText("input.player");
        if (!preview && PreviewReady() && previewDate_ == date)
        {
            startSelection_.SelectCountry(player);
            PublishStartSelection();
            ConfirmStart();
            return;
        }
        parser::NativeStateDate parsed;
        Require(apps::ParseNativeWorldDate(date, parsed), "日期格式必须为正整数年.月.日");
        Require(!player.empty(), "必须指定玩家国家");
        frontend_.data.Set("input.date", date);
        frontend_.data.Set("input.player", player);
        preview_ = preview;
        frontend_.data.Set("app.start_page", preview);
        frontend_.data.Set("app.menu", false);
        loadingFailure_.clear();
        loadingDate_ = date;
        loadingPhase_.clear();
        paused_ = true;
        presentedCalls_.clear();
        CancelEventWindowMove();
        panel_.Close();
        CancelDecisionInput();
        tabs_.Close();
        decisions_.Close();
        province_.Close();
        frontend_.extraWidgets.clear();
        frontend_.images.clear();
        frontend_.maskedSprites.clear();
        frontend_.extraText.clear();
        frontend_.modalWidgets.clear();
        frontend_.modalText.clear();
        frontend_.data.Set("app.event_modal", false);
        overwritePath_.reset();
        loadingStarted_ = std::chrono::steady_clock::now();
        const bool needsMap = !map_;
        const auto previewThrough = preview ? startSelection_.PreviewThrough() : std::string{};
        loading_ = std::async(std::launch::async, [this, parsed, date, player, preview, needsMap, prepared = prepared_, previewThrough]() {
            Loaded result;
            result.preview = preview;
            result.date = date;
            auto options = apps::NativeWorldStartOptions(parsed);
            options.pauseAfterInitialProgram = previewThrough;
            options.eventRetention = runtime::WorldEventRetention::DispatchOnly;
            options.progress = [this](const auto& phase) {
                const std::lock_guard<std::mutex> lock(progressMutex_);
                loadingPhase_ = phase;
                std::cout << "WORLD_LOAD " << phase << std::endl;
            };
            result.session = std::make_unique<host::StandaloneSession>();
            host::StandaloneSessionReport report;
            result.prepared = prepared;
            if (!result.prepared)
            {
                auto config = apps::NativeWorldSessionConfig("Dillen-Game", parsed);
                config.progress = options.progress;
                for (auto& source : apps::PlayerPresentationSources()) config.sources.push_back(std::move(source));
                result.prepared = host::StandaloneSession::Prepare(config, report);
            }
            else options.progress("reuse_prepared_content_and_static_world");
            if (!result.prepared || !result.session->StartPrepared(result.prepared, options, report))
            {
                std::string message = report.message;
                for (const auto& diagnostic : report.diagnostics) message += "\n" + diagnostic;
                throw std::runtime_error(message);
            }
            result.notes = std::move(report.diagnostics);
            if (backgroundCheck_)
                for (const auto& note : result.notes) std::cout << "WORLD_SOURCE_NOTE " << note << '\n';
            if (!preview)
            {
                result.player = apps::NativeWorldInspector(*result.session).Country(player);
                Require(static_cast<bool>(result.player), "国家未登记或标识不唯一: " + player);
                const auto initialized = apps::InitializeNativePlayer(*result.session, result.player);
                Require(static_cast<bool>(initialized), initialized.effects.message);
            }
            if (needsMap)
            {
                options.progress("prepare_map_assets");
                result.map = std::make_unique<apps::NativeMapView>();
                result.map->Bind(*result.session);
                result.map->SetInputExtent(apps::PlayerFrontend::Width, apps::PlayerFrontend::Height);
            }
            return result;
        });
        Status(prepared_ ? "正在沿用已解析的历史和静态地图，装配所选日期的状态。"
                         : "正在解析原生内容、准备历史和地图。");
        RefreshFlags();
    }

    void PresentPending()
    {
        if (Ready() && !panel_.Data().ResolveBool("event.open"))
        {
            for (const auto& call : session_->Runtime().PendingContextCalls())
            {
                if (call.dueTick > session_->World().Tick() || !call.arguments.subject
                    || call.arguments.subject->kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity
                    || call.arguments.subject->id != player_.value || presentedCalls_.count(call.sequence)) continue;
                presentedCalls_.insert(call.sequence);
                for (const auto& document : session_->NativeSources())
                    for (const auto& interaction : document->interactions)
                        if (interaction.layout.identityNamespace == "dillen.events"
                            && kernel::StableContextProgramId(interaction.layout.identityNamespace + "::" + interaction.identity) == call.program)
                        {
                            try { OpenEvent(interaction.identity, call); }
                            catch (const std::exception& error) { Status(error.what()); }
                        }
                break;
            }
        }
    }

    bool Busy() const { return loading_.valid() || operation_.valid(); }
    bool Ready() const { return !Busy() && session_ && session_->IsReady() && !preview_; }
    bool PreviewReady() const { return !Busy() && session_ && session_->IsReady() && preview_; }
    SDL_Window* Window() const { return window_; }
    bool Running() const { return running_; }
    const std::string& LoadingFailure() const { return loadingFailure_; }

    void Poll()
    {
        const bool wasLoading = loading_.valid();
        if (loading_.valid())
        {
            const std::lock_guard<std::mutex> lock(progressMutex_);
            if (!loadingPhase_.empty())
            {
                frontend_.data.Set("app.status", "正在建立世界: " + loadingPhase_);
                if (warmingMenu_ && loadingPhase_ != lastLoadingTitle_)
                {
                    lastLoadingTitle_ = loadingPhase_;
                    SDL_SetWindowTitle(window_, ("Dillen - 正在载入：" + lastLoadingTitle_).c_str());
                }
            }
        }
        try
        {
            if (loading_.valid() && loading_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            {
                auto loaded = loading_.get();
                if (loaded.preview && !warmingMenu_ && loaded.date != startSelection_.Date())
                {
                    prepared_ = std::move(loaded.prepared);
                    Start(startSelection_.Date(), startSelection_.Player(), true);
                    return;
                }
                if (!session_ || !session_->IsReady() || &session_->Catalog() != &loaded.session->Catalog())
                {
                    std::string message;
                    std::vector<presentation_contract::PresentationAsset> playerQueries;
                    for (const auto& asset : assets_)
                    {
                        const auto role = asset.properties.find("subject_role");
                        if (asset.kind == "gui_query_binding" && role != asset.properties.end() && role->second == "player") playerQueries.push_back(asset);
                    }
                    Require(publisher_.Bind(playerQueries, loaded.session->Catalog(), message), message);
                    Require(province_.Bind(frontend_.Interpreter(), assets_, loaded.session->Catalog(), message), message);
                    labels_.Bind(assets_, loaded.session->Catalog());
                }
                const bool firstMap = !map_;
                if (firstMap)
                {
                    frontend_.CloseRenderer();
                    CloseShell();
                    map_ = std::move(loaded.map);
                }
                else map_->Bind(*loaded.session);
                ResetDecisionContext();
                prepared_ = loaded.preview ? std::move(loaded.prepared) : nullptr;
                session_ = std::move(loaded.session);
                startupNotes_ = std::move(loaded.notes);
                player_ = loaded.player;
                preview_ = loaded.preview;
                previewDate_ = loaded.date;
                inspected_ = {};
                if (firstMap)
                {
                    window_ = map_->OpenWindow("Dillen - Native World / Player Interface", !backgroundCheck_);
                    frontend_.OpenRenderer();
                }
                frontend_.ResetInput();
                const bool showMenu = std::exchange(warmingMenu_, false);
                frontend_.data.Set("app.menu", showMenu);
                frontend_.data.Set("app.start_page", preview_ && !showMenu);
                frontend_.data.Set("app.selection", false);
                Publish();
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - loadingStarted_).count();
                std::cout << "WORLD_READY milliseconds=" << elapsed << " entities=" << session_->World().Entities().All().size()
                    << " revision=" << session_->World().Revision() << std::endl;
                for (const auto& diagnostic : map_->Diagnostics()) std::cout << "MAP_GAP " << diagnostic << std::endl;
                if (showMenu) std::cout << "PLAYER_MENU_READY prepared=1 bookmark=" << previewDate_ << std::endl;
                Status(showMenu ? Localize("FE_SINGLE_PLAYER") : preview_ ? "预览已就绪，时间静止；点国旗或地图所有者选国，Play 确认。"
                    : "世界已就绪；左键选择省份，中键旋转/拖动地图，滚轮缩放。空格暂停/继续；~控制台。");
            }
            if (operation_.valid() && operation_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            {
                const bool restoredSave = std::exchange(loadingSave_, false);
                const auto message = operation_.get();
                if (confirmingPlayer_)
                {
                    FinishPlayerSelection(confirmingPlayer_);
                    confirmingPlayer_ = {};
                }
                if (restoredSave) ResetDecisionContext();
                Publish();
                Status(message);
                nextTick_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000 / speed_);
            }
        }
        catch (const std::exception& error)
        {
            if (wasLoading)
            {
                if (!warmingMenu_ && preview_ && loadingDate_ != startSelection_.Date())
                {
                    Start(startSelection_.Date(), startSelection_.Player(), true);
                    return;
                }
                loadingFailure_ = error.what();
                if (std::exchange(warmingMenu_, false)) frontend_.data.Set("app.menu", true);
                SDL_SetWindowTitle(window_, "Dillen - Bookmark loading failed");
            }
            if (confirmingPlayer_)
            {
                confirmingPlayer_ = {};
                loadingFailure_ = error.what();
            }
            paused_ = true;
            Status(error.what());
        }
        RefreshFlags();
        PresentPending();
        RebuildPanels();
        RebuildEvent();
        frontend_.Layout();
        if (!paused_ && Ready() && std::chrono::steady_clock::now() >= nextTick_)
        {
            Step();
            nextTick_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000 / speed_);
        }
    }

    void Event(const SDL_Event& event)
    {
        SyncViewport();
        int width = 1600, height = 900;
        SDL_GetWindowSize(window_, &width, &height);
        const auto horizontal = [&](float value) { return static_cast<int>(std::lround(value * 1600 / std::max(1, width))); };
        const auto vertical = [&](float value) { return static_cast<int>(std::lround(value * 900 / std::max(1, height))); };
        const auto guiViewport = apps::PlayerUiViewport::Fit(width, height);
        if (RouteEventWindowInput(event, guiViewport)) return;
        if (tabs_.RouteWarStatisticsInput(event, window_, frontend_, Ready() && !Busy())) { RebuildPanels(); return; }
        if (event.type == SDL_EVENT_QUIT) { running_ = false; return; }
        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) { frontend_.ResetInput(); dragging_ = false; SDL_CaptureMouse(false); RebuildPanels(); return; }
        if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_GRAVE && !event.key.repeat)
        {
            CloseOfferDialog();
            console_.Toggle();
            frontend_.data.Set("app.console", console_.IsOpen());
            PublishConsole();
            frontend_.ResetInput();
            dragging_ = false;
            SDL_CaptureMouse(false);
            frontend_.Layout();
            if (console_.IsOpen()) frontend_.Focus("console_edit");
            return;
        }
        if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_TEXT_INPUT || event.type == SDL_EVENT_TEXT_EDITING)
        {
            if (ParameterDialogOpen() && event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)
            {
                if (warChoice_.IsOpen()) warChoice_.Escape(frontend_); else CloseParameterDialogs();
                RebuildEvent(); frontend_.Layout(); return;
            }
            if (offerPreview_ && event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)
            {
                if (offerPreview_->tradeDraft && Ready() && !offers_.FinishTrade(session_->Runtime(), Policy(), false)) return;
                CloseOfferDialog();
                frontend_.Layout();
                return;
            }
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE && !Busy() && !console_.IsOpen()
                && !overwritePath_ && !frontend_.data.ResolveBool("app.event_modal") && !frontend_.data.ResolveBool("app.menu")
                && !frontend_.data.ResolveBool("app.save_page") && tabs_.BackFromProductionBuilder())
            { frontend_.ResetInput(); RebuildPanels(); frontend_.Layout(); return; }
            const auto result = frontend_.Keyboard(event);
            if (result.submitted && console_.IsOpen())
            {
                console_.Append(frontend_.data.ResolveText("console.input"));
                console_.Submit();
                PublishConsole();
                frontend_.data.Set("console.input", "");
                frontend_.ClearEdit("console_edit");
            }
            if (result.consumed) return;
            if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)
            {
                if (console_.IsOpen()) { console_.Close(); frontend_.data.Set("app.console", false); }
                else if (overwritePath_) overwritePath_.reset();
                else if (frontend_.data.ResolveBool("app.save_page")) frontend_.data.Set("app.save_page", false);
                else if (frontend_.data.ResolveBool("app.event_modal"))
                {
                    if (!Busy()) { panel_.Close(); RebuildEvent(); frontend_.Layout(); }
                }
                else if (tabs_.IsOpen() && !Busy() && !frontend_.data.ResolveBool("app.menu")) tabs_.Close();
                else if (decisions_.IsOpen() && !Busy() && !frontend_.data.ResolveBool("app.menu")) decisions_.Close();
                else frontend_.data.Set("app.menu", !frontend_.data.ResolveBool("app.menu"));
            }
            else if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_SPACE && !event.key.repeat && Ready() && !offerPreview_)
                paused_ = !paused_;
            return;
        }
        if (event.type == SDL_EVENT_MOUSE_MOTION)
        {
            const int currentX = horizontal(event.motion.x), currentY = vertical(event.motion.y);
            if (dragging_ && map_) map_->Drag(currentX - lastX_, currentY - lastY_);
            lastX_ = currentX; lastY_ = currentY;
            frontend_.Move(guiViewport.Logical(event.motion.x), guiViewport.Logical(event.motion.y));
        }
        else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
        {
            const int currentX = horizontal(event.button.x), currentY = vertical(event.button.y);
            const int guiX = guiViewport.Logical(event.button.x), guiY = guiViewport.Logical(event.button.y);
            if (event.button.button == SDL_BUTTON_LEFT)
            {
                frontend_.Press(guiX, guiY);
                if (frontend_.HasPressedDrag()) SDL_CaptureMouse(true);
            }
            else if (event.button.button == SDL_BUTTON_RIGHT) frontend_.SecondaryButton(guiX, guiY, true);
            else if (event.button.button == SDL_BUTTON_MIDDLE && map_ && !frontend_.HasPressedDrag() && !frontend_.Contains(guiX, guiY))
            {
                dragging_ = true; lastX_ = currentX; lastY_ = currentY; SDL_CaptureMouse(true);
            }
        }
        else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP)
        {
            const int currentX = horizontal(event.button.x), currentY = vertical(event.button.y);
            const int guiX = guiViewport.Logical(event.button.x), guiY = guiViewport.Logical(event.button.y);
            if (event.button.button == SDL_BUTTON_LEFT)
            {
                const bool wasControlDrag = frontend_.HasPressedDrag();
                const bool overInterface = wasControlDrag || frontend_.Contains(guiX, guiY);
                frontend_.Release(guiX, guiY);
                if (wasControlDrag && !dragging_) SDL_CaptureMouse(false);
                if (!overInterface && (Ready() || PreviewReady()))
                {
                    map_->Select(currentX, currentY);
                    inspected_ = map_->SelectedEntity();
                    frontend_.data.Set("app.selection", false);
                    if (PreviewReady()) SelectStartProvince(inspected_);
                    else if (inspected_ && !province_.Refresh(*session_, inspected_, Policy())) Status(province_.Message());
                    else if (!inspected_) province_.Close();
                }
            }
            else if (event.button.button == SDL_BUTTON_RIGHT) frontend_.SecondaryButton(guiX, guiY, false);
            else if (event.button.button == SDL_BUTTON_MIDDLE) { dragging_ = false; SDL_CaptureMouse(false); }
        }
        else if (event.type == SDL_EVENT_MOUSE_WHEEL)
        {
            const int currentX = horizontal(event.wheel.mouse_x), currentY = vertical(event.wheel.mouse_y);
            const int guiX = guiViewport.Logical(event.wheel.mouse_x), guiY = guiViewport.Logical(event.wheel.mouse_y);
            const float steps = event.wheel.y * (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1);
            if (ParameterDialogOpen())
            {
                const auto travel = static_cast<int>(std::lround(steps));
                if (sharing_.Scroll(guiX, guiY, travel) || expedition_.Scroll(guiX, guiY, travel)
                    || licence_.Scroll(guiX, guiY, travel) || warChoice_.Scroll(guiX, guiY, travel)) RebuildEvent();
                return;
            }
            const bool modal = offerPreview_.has_value() || frontend_.data.ResolveBool("app.console") || frontend_.data.ResolveBool("app.menu")
                || frontend_.data.ResolveBool("app.overwrite") || frontend_.data.ResolveBool("app.event_modal");
            if (!modal && !Busy() && tabs_.IsOpen() && tabs_.Scroll(guiX, guiY, static_cast<int>(std::lround(steps))))
                RebuildPanels();
            else if (!modal && !Busy() && decisions_.IsOpen() && diplomacy_.Scroll(guiX, guiY, static_cast<int>(std::lround(steps))))
                RebuildPanels();
            else if (!modal && !Busy() && decisions_.ScrollAt(guiX, guiY, static_cast<int>(std::lround(steps))))
                RebuildPanels();
            else if (!modal && !Busy() && province_.ScrollAt(guiX, guiY, -static_cast<int>(std::lround(steps))))
                RebuildPanels();
            else if (map_ && !frontend_.Contains(guiX, guiY)) map_->Zoom(steps, currentX, currentY);
        }
    }

    void SyncViewport()
    {
        int width = 0, height = 0;
        SDL_GetWindowSizeInPixels(window_, &width, &height);
        if (width > 0 && height > 0 && frontend_.ResizeViewport(width, height))
        {
            CancelEventWindowMove();
            frontend_.ResetInput();
            RebuildPanels();
            RebuildEvent();
            frontend_.Layout();
        }
    }

    void Draw(const std::string& capture = {})
    {
        SyncViewport();
        int width = 0, height = 0;
        SDL_GetWindowSizeInPixels(window_, &width, &height);
        if (width <= 0 || height <= 0) { SDL_Delay(20); return; }
        if (map_ && !(preview_ && frontend_.data.ResolveBool("app.menu")))
        {
            map_->Draw(width, height);
            frontend_.mapQuads = labels_.BuildText(*map_, {frontend_.Interpreter(), frontend_.FontSource(),
                frontend_.Context(frontend_.data), width, height, frontend_.TextRevision(), {}, SDL_GetTicks(), frontend_.Viewport().scale});
        }
        else
        {
            using ClearColor = void (*)(float, float, float, float);
            using Clear = void (*)(unsigned int);
            using Viewport = void (*)(int, int, int, int);
            reinterpret_cast<Viewport>(SDL_GL_GetProcAddress("glViewport"))(0, 0, width, height);
            reinterpret_cast<ClearColor>(SDL_GL_GetProcAddress("glClearColor"))(0.02f, 0.035f, 0.05f, 1.0f);
            reinterpret_cast<Clear>(SDL_GL_GetProcAddress("glClear"))(0x00004000);
        }
        frontend_.SyncTextInput(window_);
        AppendStartFlags();
        topbarFlag_.Append(frontend_.Widgets(), frontend_.data, frontend_.maskedSprites);
        apps::GovernmentPanels::AppendGraphics(frontend_);
        frontend_.Draw(width, height);
        if (!capture.empty())
        {
            if (const auto* directory = SDL_getenv("DILLEN_GUI_CAPTURE_DIR"))
            {
                using ReadPixels = void (*)(int, int, int, int, unsigned, unsigned, void*);
                const auto read = reinterpret_cast<ReadPixels>(SDL_GL_GetProcAddress("glReadPixels"));
                Require(read != nullptr, "frame capture requires glReadPixels");
                std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * height * 4);
                read(0, 0, width, height, 0x1908, 0x1401, pixels.data());
                const std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
                    SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_RGBA32, pixels.data(), width * 4), SDL_DestroySurface);
                fs::create_directories(directory);
                const auto path = fs::path(directory) / (capture + ".png");
                Require(surface && SDL_FlipSurface(surface.get(), SDL_FLIP_VERTICAL) && SDL_SavePNG(surface.get(), path.string().c_str()), SDL_GetError());
            }
        }
        SDL_GL_SwapWindow(window_);
    }

    void VerifyStartPreview()
    {
        Require(PreviewReady() && !Ready() && !player_, "world check must begin in an unassigned preview");
        const auto* previewSession = session_.get();
        const auto tick = session_->World().Tick();
        const auto requestedPlayer = startSelection_.Player();
        persistence::RuntimePersistenceService persistence;
        std::vector<std::uint8_t> before, after;
        Require(static_cast<bool>(persistence.Save(session_->Runtime(), before)), "preview save failed");
        frontend_.Layout();
        Draw();
        apps::NativeWorldInspector inspector(*session_);
        bool mapSelected = false;
        int pixelWidth = 0, pixelHeight = 0, windowWidth = 0, windowHeight = 0;
        SDL_GetWindowSizeInPixels(window_, &pixelWidth, &pixelHeight);
        SDL_GetWindowSize(window_, &windowWidth, &windowHeight);
        for (const auto province : inspector.Entities("dillen.map.region"))
        {
            apps::NativeMapScreenPoint point;
            if (!map_->ProjectEntity(province, point)) continue;
            const int horizontal = frontend_.Viewport().Logical(point.pixelX);
            const int vertical = frontend_.Viewport().Logical(point.pixelY);
            if (frontend_.Contains(horizontal, vertical)) continue;
            for (const auto type : {SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_EVENT_MOUSE_BUTTON_UP})
            {
                SDL_Event input{};
                input.type = type;
                input.button.button = SDL_BUTTON_LEFT;
                input.button.x = static_cast<float>(point.pixelX * windowWidth / pixelWidth);
                input.button.y = static_cast<float>(point.pixelY * windowHeight / pixelHeight);
                Event(input);
            }
            const auto owners = inspector.Related(map_->SelectedEntity(), "dillen.country.owns_region", true);
            if (owners.size() != 1) continue;
            Require(startSelection_.Player() == inspector.Name(owners.front()), "map selection did not use authoritative owner");
            mapSelected = true;
            break;
        }
        Require(mapSelected, "preview check found no selectable owned province on the visible map");
        bool flagSelected = false;
        for (std::size_t index = 0; index < startSelection_.Bookmark().countries.size(); ++index)
        {
            const auto& tag = startSelection_.Bookmark().countries[index];
            if (tag == startSelection_.Player()) continue;
            ClickNativeWidget("shield", index + 1);
            Require(startSelection_.Player() == tag, "native country flag did not change pending tag");
            flagSelected = true;
            break;
        }
        Require(flagSelected, "bookmark needs a second recommended country to verify tag changes");
        Require(session_.get() == previewSession && session_->World().Tick() == tick && !player_, "selection rebuilt or advanced preview");
        Require(static_cast<bool>(persistence.Save(session_->Runtime(), after)) && before == after,
            "country/map selection mutated the authoritative preview");
        startSelection_.SelectCountry(requestedPlayer);
        PublishStartSelection();
        RefreshFlags();
        ClickNativeWidget("play_button");
        while (Busy()) { Poll(); SDL_Delay(2); }
        Require(loadingFailure_.empty(), loadingFailure_);
        Require(Ready() && !PreviewReady() && session_.get() == previewSession, "Play did not reuse preview world");
        Require(player_ == inspector.Country(requestedPlayer) && session_->World().Tick() == tick, "player identity/date mismatch after Play");
        std::size_t players = 0;
        for (const auto country : inspector.Entities("dillen.country"))
        {
            const auto* value = inspector.Field(country, "dillen.country.control", "ai");
            const auto* ai = value ? std::get_if<bool>(&value->data) : nullptr;
            Require(ai != nullptr, "player confirmation omitted country control identity");
            if (!*ai) { ++players; Require(country == player_, "another country received player identity"); }
        }
        Require(players == 1, "player confirmation must assign exactly one player country");
        frontend_.Layout();
        std::cout << "PLAYER_START_CHECK passed: one preview, map owner click, native flag click, no selection mutation/ticks, Play identity" << std::endl;
    }

    void VerifyBookmarks(const std::vector<std::string>& dates, const fs::path& historySamples)
    {
        Require(PreviewReady() && prepared_ && frontend_.data.ResolveBool("app.menu"), "main menu has no prepared bookmark");
        const auto* catalog = &session_->Catalog();
        const auto* nativeWindow = window_;
        std::map<std::string, std::string> previewDigests;
        ClickNativeWidget("single_player_button");
        Require(frontend_.data.ResolveBool("app.start_page") && !Busy(), "entering the preloaded lobby started another world");
        for (const auto& date : dates)
        {
            const auto& bookmarks = startSelection_.Bookmarks();
            const auto bookmark = std::find_if(bookmarks.begin(), bookmarks.end(), [&](const auto& value) { return value.date == date; });
            Require(bookmark != bookmarks.end(), "not a native bookmark: " + date);
            const auto started = SDL_GetTicks();
            ClickNativeWidget("bookmark", static_cast<std::uint64_t>(bookmark - bookmarks.begin() + 1));
            while (Busy()) { Poll(); SDL_Delay(2); }
            const auto switchDuration = SDL_GetTicks() - started;
            Require(loadingFailure_.empty(), loadingFailure_);
            Require(previewDate_ == date && startSelection_.Date() == date && PreviewReady()
                && &session_->Catalog() == catalog && window_ == nativeWindow && !player_, "bookmark changed the static catalog/window or lost the selection");
            apps::NativeWorldInspector inspector(*session_);
            const auto& primary = map_->Palette();
            const auto& overlay = map_->PatternPalette();
            Require(primary.size() == overlay.size() && !overlay.empty(), "political map did not bind the secondary colour query");
            std::size_t occupied = 0;
            const auto identityColour = [&](kernel::EntityId entity, const char* component) -> std::uint32_t {
                const auto* field = inspector.Field(entity, component, "colour");
                if (!field) return 0;
                const auto* colour = std::get_if<std::int64_t>(&field->data);
                Require(colour && *colour >= 0 && *colour <= 0xffffff, "invalid stored identity colour");
                const auto rgb = static_cast<std::uint32_t>(*colour);
                return 0xff000000u | (rgb >> 16) | (rgb & 0xff00u) | ((rgb & 0xffu) << 16);
            };
            for (std::uint32_t index = 1; index < primary.size(); ++index)
            {
                const auto province = map_->EntityForIndex(index);
                if (!province) { Require(!overlay[index], "controller colour for a missing province"); continue; }
                const auto owners = inspector.Related(province, "dillen.country.owns_region", true);
                const auto countries = inspector.Related(province, "dillen.country.controls_region", true);
                const auto rebels = inspector.Related(province, "dillen.rebel.controls_region", true);
                Require(owners.size() <= 1 && countries.size() + rebels.size() <= 1, "ambiguous province rights");
                const auto owner = owners.empty() ? 0u : identityColour(owners.front(), "dillen.country.identity");
                const auto controller = !countries.empty() ? identityColour(countries.front(), "dillen.country.identity")
                    : !rebels.empty() ? identityColour(rebels.front(), "dillen.rebel.identity") : 0u;
                Require((!owner || owner == primary[index]) && controller == overlay[index], "province colours disagree with authoritative rights");
                if (owner && controller && owner != controller) ++occupied;
            }
            if (!historySamples.empty()) VerifyHistorySamples(historySamples, date);
            Draw("bookmark-" + date);
            std::cout << "PLAYER_BOOKMARK_SWITCH date=" << date << " ms=" << switchDuration
                << " static_catalog_reused=1 window_reused=1 occupied_colours=" << occupied << std::endl;
            if (std::count(dates.begin(), dates.end(), date) > 1)
            {
                std::vector<std::uint8_t> bytes;
                Require(static_cast<bool>(persistence::RuntimePersistenceService{}.Save(session_->Runtime(), bytes))
                    && !bytes.empty(), "could not serialize the bookmark preview");
                const auto digest = source::ComputeSourceContentDigest({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
                const auto [previous, firstVisit] = previewDigests.emplace(date, digest);
                Require(previous->second == digest, "returning to the same bookmark changed its authoritative world");
                if (!firstVisit) std::cout << "PLAYER_BOOKMARK_REVISIT date=" << date << " sha256=" << digest << std::endl;
            }
        }
        VerifyStartPreview();
        std::cout << "PLAYER_BOOKMARK_CHECK passed; Play resumed " << dates.back() << std::endl;
    }

    std::string VerifyDecisionControl(const std::string& identity, const std::string& control, const std::string& operation)
    {
        RebuildPanels();
        ClickNativeWidget("topbarbutton_diplo");
        Require(decisions_.IsOpen(), "native diplomacy tab did not open");
        RebuildPanels();
        frontend_.Layout();
        const auto entries = decisions_.Entries();
        const auto row = std::find_if(entries.begin(), entries.end(), [&](const auto& entry) { return entry.identity == identity; });
        Require(row != entries.end() && row->registered, "no frozen Decision row: " + identity);
        if (operation == "visible" && !row->visible) { decisions_.Close(); return "no"; }
        Require(row->visible && row->hasLocalizedTitle, identity + ": " + row->reason + " " + row->localisationIssue);
        auto findButton = [&] {
            return std::find_if(frontend_.extraWidgets.begin(), frontend_.extraWidgets.end(), [&](const auto& widget) {
                return widget.listName == "player.decisions.rows" && widget.listItemId == row->id
                    && widget.visible && widget.definition && widget.definition->name == control;
            });
        };
        auto button = findButton();
        Require(button != frontend_.extraWidgets.end() && button->hasClipRect, "no native Decision control: " + identity + "/" + control);
        decisions_.SetScrollOffset(decisions_.ScrollOffset() + std::max(0,
            button->rect.y + button->rect.height - button->clipRect.y - button->clipRect.height));
        RebuildPanels();
        frontend_.Layout();
        button = findButton();
        Require(button != frontend_.extraWidgets.end(), "Decision control disappeared on scroll: " + identity);
        const auto text = std::find_if(frontend_.extraText.begin(), frontend_.extraText.end(), [&](const auto& label) {
            return label.listName == button->listName && label.listItemId == row->id && label.text == row->title
                && label.hasClipRect && label.rect.y < label.clipRect.y + label.clipRect.height
                && label.rect.y + label.rect.height > label.clipRect.y;
        });
        Require(text != frontend_.extraText.end(), "Decision title not drawn in native list: " + identity);
        std::cout << "PLAYER_DECISION_ROW " << identity << " title=" << row->title << " enabled=" << button->enabled
            << " source=" << row->source << std::endl;
        if (operation == "visible" || operation == "enabled")
        {
            const bool matches = operation == "visible" || button->enabled;
            decisions_.Close();
            return matches ? "yes" : "no";
        }
        const bool opensEvent = operation == "opens" || operation == "opens-once";
        Require((opensEvent || operation == "submit") && button->enabled, "cannot submit Decision: " + identity + " " + row->reason);
        persistence::RuntimePersistenceService persistence;
        std::vector<std::uint8_t> before;
        Require(static_cast<bool>(persistence.Save(session_->Runtime(), before)), "could not preserve sample baseline");
        const auto previousCalls = presentedCalls_;
        const auto revision = session_->World().Revision();
        const auto horizontal = button->rect.x + button->rect.width / 2;
        const auto vertical = button->rect.y + button->rect.height / 2;
        frontend_.Press(horizontal, vertical);
        frontend_.Release(horizontal, vertical);
        Require(operation_.valid(), "click did not reach the Decision command: " + identity);
        const auto message = operation_.get();
        Require(session_->World().Revision() > revision, "Decision click did not commit: " + message);
        if (operation == "opens-once")
        {
            const auto updated = decisions_.Entries();
            const auto after = std::find_if(updated.begin(), updated.end(), [&](const auto& entry) { return entry.identity == identity; });
            Require(after != updated.end() && after->registered && !after->visible,
                "one-shot Decision still visible after commit: " + identity);
        }
        std::string actual = "committed";
        if (opensEvent)
        {
            PresentPending();
            RebuildEvent();
            frontend_.Layout();
            Require(panel_.Data().ResolveBool("event.interactive") && !frontend_.modalText.empty(),
                "Decision did not open an interactive native EventWindow: " + identity);
            actual = panel_.Data().ResolveText("event.identity");
        }
        std::cout << "PLAYER_DECISION_CLICK " << identity << " result=" << actual << std::endl;
        panel_.Close();
        Require(static_cast<bool>(persistence.Load(session_->Runtime(), before)), "could not restore sample baseline");
        presentedCalls_ = previousCalls;
        ResetDecisionContext();
        Publish();
        RebuildPanels();
        RebuildEvent();
        frontend_.Layout();
        return actual;
    }

    void VerifyHistorySamples(const fs::path& path, const std::string& date)
    {
        std::ifstream samples(path);
        Require(samples.is_open(), "cannot open history acceptance table: " + path.string());
        apps::NativeWorldInspector inspector(*session_);
        std::size_t tested = 0;
        std::string line;
        while (std::getline(samples, line))
        {
            if (line.empty() || line.front() == '#') continue;
            std::istringstream row(line);
            std::string when, kind, identity, component, field, member, expected, extra;
            Require(static_cast<bool>(row >> when >> kind >> identity >> component >> field >> member >> expected)
                && !(row >> extra), "invalid acceptance row: " + line);
            if (when != date && when != "*") continue;
            if (kind == "player-decision")
            {
                Require(player_ == inspector.Country(identity), "GUI sample must use the selected player: " + line);
                const auto actual = VerifyDecisionControl(component, field, member);
                Require(actual == expected, "Decision acceptance: " + line + " actual=" + actual);
                ++tested;
                continue;
            }
            kernel::EntityId entity;
            if (kind == "province") entity = inspector.Province(identity);
            else if (kind == "country" || kind == "country-pair" || kind == "outgoing" || kind == "outgoing-province" || kind == "outgoing-count") entity = inspector.Country(identity);
            else
                for (const auto candidate : inspector.Entities(kind))
                    if (identity == "*" || inspector.Name(candidate) == identity)
                    {
                        Require(!entity, "ambiguous acceptance subject: " + line);
                        entity = candidate;
                    }
            Require(static_cast<bool>(entity), "missing acceptance subject: " + line);
            std::string actual;
            if (kind == "country-pair")
            {
                const auto target = inspector.Country(member);
                Require(static_cast<bool>(target), "missing pair predicate target: " + line);
                const auto countryType = kernel::StableEntityTypeId("dillen.country");
                const auto program = kernel::StableContextProgramId(component);
                runtime::SemanticEffectArguments arguments;
                arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                    countryType.value, entity.value, {}};
                arguments.roles.push_back(std::vector<kernel::MechanismReference>{
                    {kernel::MechanismReferenceKind::Entity, countryType.value, target.value}});
                const auto result = session_->Runtime().QueryContextPredicate(program,
                    kernel::StableContextPredicateId(program, field), arguments, Policy());
                using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
                Require(result.outcome == Outcome::Match || result.outcome == Outcome::NoMatch,
                    "indeterminate pair predicate: " + line + ": " + result.message);
                actual = result.outcome == Outcome::Match ? "yes" : "no";
            }
            else if (kind == "outgoing-count")
            {
                Require(member == "-", "invalid relation count row: " + line);
                const auto targets = inspector.Related(entity, component);
                actual = std::to_string(std::count_if(targets.begin(), targets.end(), [&](const auto target) {
                    return field == "*" || inspector.Name(target) == field;
                }));
            }
            else if (kind == "outgoing" || kind == "outgoing-province")
            {
                const auto target = kind == "outgoing-province" ? inspector.Province(field) : inspector.Country(field);
                Require(static_cast<bool>(target) && member == "-", "invalid relation row: " + line);
                const auto targets = inspector.Related(entity, component);
                actual = std::binary_search(targets.begin(), targets.end(), target) ? "yes" : "no";
            }
            else
            {
                const auto* value = inspector.Field(entity, component, field);
                if (!member.empty() && member.front() == '/')
                {
                    std::istringstream pathMembers(member.substr(1));
                    std::string key;
                    while (std::getline(pathMembers, key, '/')) value = inspector.Member(value, key);
                }
                else if (member != "-") value = inspector.Member(value, member);
                actual = inspector.Text(value);
            }
            Require(actual == expected, "history acceptance: " + line + " actual=" + actual);
            ++tested;
        }
        Require(tested > 0 && !samples.bad(), "no readable samples for " + date);
        std::cout << "PLAYER_HISTORY_SAMPLES date=" << date << " passed=" << tested << std::endl;
    }

    void VerifyEventWindowDrag()
    {
        Require(Ready(), "event drag check requires an initialized player world");
        const auto revision = session_->World().Revision();
        const bool wasOpen = panel_.Data().ResolveBool("event.open");
        if (!wasOpen) OpenEvent("1000002");
        const auto placement = eventWindow_;
        const auto rebuild = [&] { RebuildEvent(); frontend_.Layout(); };
        const auto restore = [&] {
            CancelEventWindowMove();
            eventDragPress_ = false;
            eventWindow_ = placement;
            frontend_.ResetInput();
            if (!wasOpen) panel_.Close();
            rebuild();
        };
        try
        {
            rebuild();
            Require(EventWindowOnTop(), "event drag check requires the foreground event modal");
            apps::CheckPlayerEventWindowDrag(window_, frontend_, eventWindow_,
                [this](const SDL_Event& input) { Event(input); }, rebuild);
            Require(!Busy() && session_->World().Revision() == revision, "event drag check changed the world");
        }
        catch (...) { restore(); throw; }
        restore();
        std::cout << "PLAYER_EVENT_WINDOW_DRAG passed: SDL capture/release/focus loss, native moveable=1/0, "
            "rebuilt widgets/text/clips, moved option click dispatched without submitting business" << std::endl;
    }

    void VerifyReady(const std::vector<std::string>& checkTags, bool checkOfferResend)
    {
        Require(Ready() && map_->IsOpen() && map_->Resolved() > 0, "native world/map not ready");
        Require(map_->Stamp().revision == session_->World().Revision(), "map/world snapshot mismatch");
        Draw();
        const auto topbar = topbarFlag_.Resolve(frontend_.Widgets(), frontend_.data);
        Require(topbar && topbar->texturePath.stem().string() == frontend_.data.ResolveText("player.topbar_flag_tag"),
            "native topbar flag must bind the authoritative player tag: " + topbarFlag_.Message());
        Require(std::any_of(frontend_.maskedSprites.begin(), frontend_.maskedSprites.end(), [](const auto& binding) {
            return binding.widget.definition && binding.widget.definition->name == "player_flag";
        }), "topbar player flag was not added to the native masked-sprite renderer");
        std::cout << "PLAYER_TOPBAR_FLAG passed: authoritative player tag, native frame/mask and real flag texture" << std::endl;
        for (const auto& query : publisher_.Results())
            Require(query.second.status != runtime::QueryEvaluationStatus::Fault
                && query.second.status != runtime::QueryEvaluationStatus::BudgetExceeded, query.first + ": " + query.second.message);
        persistence::RuntimePersistenceService persistence;
        std::vector<std::uint8_t> before, after;
        Require(static_cast<bool>(persistence.Save(session_->Runtime(), before)), "save failed");
        const auto sameCamera = [](const auto& first, const auto& second) {
            return std::abs(first.lookAtU - second.lookAtU) < 1e-12
                && std::abs(first.lookAtV - second.lookAtV) < 1e-12
                && std::abs(first.distance - second.distance) < 1e-12
                && std::abs(first.bend - second.bend) < 1e-12
                && first.orientationLocked == second.orientationLocked
                && std::abs(first.orientationV - second.orientationV) < 1e-12;
        };
        const auto sendMouse = [&](Uint32 type, int horizontal, int vertical, float wheel = 0.0f,
                                   Uint8 button = SDL_BUTTON_MIDDLE) {
            int width = 0, height = 0;
            SDL_GetWindowSize(window_, &width, &height);
            const float mouseX = static_cast<float>(horizontal) * width / apps::PlayerFrontend::Width;
            const float mouseY = static_cast<float>(vertical) * height / apps::PlayerFrontend::Height;
            SDL_Event input{};
            input.type = type;
            if (type == SDL_EVENT_MOUSE_MOTION)
            {
                input.motion.windowID = SDL_GetWindowID(window_);
                input.motion.x = mouseX; input.motion.y = mouseY;
            }
            else if (type == SDL_EVENT_MOUSE_WHEEL)
            {
                input.wheel.windowID = SDL_GetWindowID(window_);
                input.wheel.mouse_x = mouseX; input.wheel.mouse_y = mouseY;
                input.wheel.y = wheel; input.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
            }
            else
            {
                input.button.windowID = SDL_GetWindowID(window_);
                input.button.button = button;
                input.button.x = mouseX; input.button.y = mouseY;
            }
            Event(input);
        };
        const auto drag = [&](int horizontal, int vertical) {
            sendMouse(SDL_EVENT_MOUSE_BUTTON_DOWN, horizontal, vertical);
            sendMouse(SDL_EVENT_MOUSE_MOTION, horizontal + 80, vertical + 20);
            sendMouse(SDL_EVENT_MOUSE_BUTTON_UP, horizontal + 80, vertical + 20);
            Require(!dragging_, "middle-button release retained map capture");
        };
        const auto verifyBlocked = [&](int horizontal, int vertical) {
            const auto camera = map_->Camera();
            Require(frontend_.Contains(horizontal, vertical), "native panel did not block map input");
            drag(horizontal, vertical);
            sendMouse(SDL_EVENT_MOUSE_WHEEL, horizontal, vertical, 1.0f);
            Require(sameCamera(camera, map_->Camera()), "native panel leaked drag/wheel to map");
        };
        const auto originalCamera = map_->Camera();
        presentation::MapCameraController expected(presentation::MapProjection{});
        expected.Reset(presentation::MapCamera{});
        Require(sameCamera(originalCamera, expected.Camera()), "input check requires untouched startup camera");
        int originalWidth = 0, originalHeight = 0;
        SDL_GetWindowSize(window_, &originalWidth, &originalHeight);
        const bool originalMenu = frontend_.data.ResolveBool("app.menu");
        const int originalX = lastX_, originalY = lastY_;
        const auto restoreInput = [&] {
            dragging_ = false; SDL_CaptureMouse(false);
            lastX_ = originalX; lastY_ = originalY;
            frontend_.ResetInput();
            frontend_.data.Set("app.menu", originalMenu);
            map_->ResetCamera();
            SDL_SetWindowSize(window_, originalWidth, originalHeight);
            SDL_SyncWindow(window_);
            frontend_.Layout();
        };
        try
        {
            Require(SDL_SetWindowSize(window_, 1280, 720) && SDL_SyncWindow(window_), SDL_GetError());
            int width = 0, height = 0;
            SDL_GetWindowSize(window_, &width, &height);
            Require(width == 1280 && height == 720, "input check resize did not complete");
            frontend_.Layout();
            Draw();
            Require(!frontend_.Contains(800, 450), "native GUI unexpectedly covers map centre");
            sendMouse(SDL_EVENT_MOUSE_BUTTON_DOWN, 800, 450, 0.0f, SDL_BUTTON_RIGHT);
            Require(!dragging_, "right button must not capture map dragging");
            sendMouse(SDL_EVENT_MOUSE_MOTION, 880, 470);
            sendMouse(SDL_EVENT_MOUSE_BUTTON_UP, 880, 470, 0.0f, SDL_BUTTON_RIGHT);
            Require(sameCamera(map_->Camera(), originalCamera), "right-button drag must not rotate the map");
            drag(800, 450);
            expected.Drag(80, 20);
            Require(sameCamera(map_->Camera(), expected.Camera()), "Event middle-button drag must pass pixel deltas, not normalized fractions");
            sendMouse(SDL_EVENT_MOUSE_MOTION, 900, 480);
            Require(sameCamera(map_->Camera(), expected.Camera()), "map drag continued after middle-button release");
            Draw();
            sendMouse(SDL_EVENT_MOUSE_WHEEL, 880, 470, 1.0f);
            Require(std::abs(map_->Camera().distance - expected.Camera().distance * expected.Limits().zoomStep) < 1e-12,
                "Event wheel did not reach map zoom");
            frontend_.data.Set("app.menu", true);
            frontend_.Layout();
            verifyBlocked(800, 450);
        }
        catch (...) { restoreInput(); throw; }
        restoreInput();
        Require(sameCamera(originalCamera, map_->Camera()), "input check did not restore startup camera");
        std::string boundaryReading;
        Require(map_->CheckBoundaryWrap(boundaryReading), boundaryReading);
        std::cout << "PLAYER_MAP_BOUNDARY_WRAP passed: " << boundaryReading << std::endl;
        Draw();
        std::cout << "PLAYER_MAP_INPUT passed: Event middle-button pixel drag/release, right-button ignored, wheel, modal blocking, 1280x720 coordinates, camera restored" << std::endl;
        std::string wrapDiagnostic;
        Require(map_->CheckBoundaryWrap(wrapDiagnostic), wrapDiagnostic);
        std::cout << "PLAYER_BOUNDARY_WRAP " << wrapDiagnostic << std::endl;
        Require(labels_.DrawnLabels() == 0 && labels_.Opacity() == 0.0, "province names must stay hidden on the globe");
        apps::NativeMapScreenPoint labelAnchor;
        int labelPixelWidth = 0, labelPixelHeight = 0;
        SDL_GetWindowSizeInPixels(window_, &labelPixelWidth, &labelPixelHeight);
        apps::NativeWorldInspector labelInspector(*session_);
        double nearestLabel = std::numeric_limits<double>::max();
        for (const auto province : labelInspector.Entities("dillen.map.region"))
        {
            const auto* value = labelInspector.Field(province, "dillen.map.geography", "is_sea");
            const auto* sea = value ? std::get_if<std::int64_t>(&value->data) : nullptr;
            apps::NativeMapScreenPoint point;
            if (!sea || *sea != 0 || !map_->ProjectEntity(province, point)
                || std::abs(point.pixelY - labelPixelHeight * 0.5) > labelPixelHeight * 0.1) continue;
            const auto owners = labelInspector.Related(province, "dillen.country.owns_region", true);
            if (owners.size() != 1 || owners.front() == player_) continue;
            const double distance = std::hypot(point.pixelX - labelPixelWidth * 0.5, point.pixelY - labelPixelHeight * 0.5);
            if (distance < nearestLabel) { nearestLabel = distance; labelAnchor = point; }
        }
        Require(nearestLabel != std::numeric_limits<double>::max(), "label check requires visible equatorial land");
        map_->Zoom(100.0, static_cast<int>(labelAnchor.pixelX * apps::PlayerFrontend::Width / labelPixelWidth),
            static_cast<int>(labelAnchor.pixelY * apps::PlayerFrontend::Height / labelPixelHeight));
        Draw();
        Require(map_->CameraMode() == presentation::MapCameraMode::Flat && labels_.Opacity() == 0.0,
            "province names must start fading only after the map is unfolded");
        auto labelDeadline = SDL_GetTicks() + 5000;
        while (labels_.Opacity() < 1.0 && SDL_GetTicks() < labelDeadline) { SDL_Delay(16); Draw(); }
        Require(labels_.Opacity() == 1.0 && labels_.DrawnLabels() > 0, "unfolded province labels failed to fade in");
        const auto foreignNames = std::count_if(labels_.DrawnEntities().begin(), labels_.DrawnEntities().end(), [&](const auto entity) {
            const auto owners = labelInspector.Related(entity, "dillen.country.owns_region", true);
            return owners.size() == 1 && owners.front() != player_;
        });
        Require(foreignNames > 0, "no foreign province name reached the actual map draw list");
        std::cout << "PLAYER_FOREIGN_LABELS drawn=" << foreignNames << " atlas_fallback=" << labels_.FallbackLabels() << std::endl;
        for (const auto& diagnostic : labels_.Diagnostics()) std::cout << "PLAYER_MAP_LABEL_DIAGNOSTIC " << diagnostic << std::endl;
        map_->Zoom(-1.0, apps::PlayerFrontend::Width / 2, apps::PlayerFrontend::Height / 2);
        Draw();
        Require(labels_.Opacity() > 0.0, "province names disappeared instead of fading out");
        labelDeadline = SDL_GetTicks() + 500;
        while (labels_.Opacity() > 0.0 && SDL_GetTicks() < labelDeadline) { SDL_Delay(16); Draw(); }
        Require(labels_.Opacity() == 0.0 && labels_.DrawnLabels() == 0, "province label fade-out did not finish");
        map_->ResetCamera();
        std::cout << "PLAYER_MAP_LABELS candidates=" << labels_.CachedRows()
            << " passed: near-limit fade-in, one-notch fade-out, fixed screen size" << std::endl;
        OpenDecisions();
        RebuildPanels();
        frontend_.Layout();
        Draw();
        Require(diplomacy_.CountryCount() >= 7 && diplomacy_.Selected() == player_, "diplomacy did not query live country identities");
        const auto rowButton = std::find_if(frontend_.extraWidgets.begin(), frontend_.extraWidgets.end(), [&](const auto& widget) {
            return widget.listName == "country_listbox" && widget.visible && widget.definition
                && widget.definition->name == "country_button" && widget.listItemId != player_.value
                && widget.rect.y >= widget.clipRect.y && widget.rect.y + widget.rect.height <= widget.clipRect.y + widget.clipRect.height;
        });
        Require(rowButton != frontend_.extraWidgets.end(), "diplomacy has no visible foreign country row");
        const auto chosenCountry = rowButton->listItemId;
        const auto lookup = [&](const char* name, std::uint64_t row = 0) -> gui::GuiResolvedWidget {
            for (const auto& widget : frontend_.extraWidgets)
                if (widget.definition && widget.visible && widget.definition->name == name && (!row || widget.listItemId == row)) return widget;
            throw std::runtime_error(std::string("missing native diplomacy widget: ") + name);
        };
        const auto list = lookup("country_listbox");
        const auto flag = lookup("country_icon", chosenCountry);
        const auto origin = lookup("diplomatic_country_entry", chosenCountry).rect;
        Require(origin.x == list.rect.x + list.definition->textBorderX
            && flag.rect.x == origin.x + flag.definition->rect.x
            && flag.rect.x < list.rect.x && flag.clipRect.x <= flag.rect.x
            && flag.clipRect.y == list.rect.y && flag.clipRect.height == list.rect.height,
            "native country flag lost its horizontal offset or its vertical scroll clip");
        const auto root = lookup("country_diplomacy").rect;
        const auto* start = frontend_.Interpreter().FindPosition("diplomacy_sort_faction_start");
        const auto* offset = frontend_.Interpreter().FindPosition("diplomacy_sort_faction_offset");
        const auto* continentOrigin = frontend_.Interpreter().FindPosition("continent_offset");
        const auto* continentStep = frontend_.Interpreter().FindPosition("continent_start");
        const auto* continentEnd = frontend_.Interpreter().FindPosition("continent_end");
        Require(continentOrigin && continentStep && continentEnd, "missing continent filter positions");
        int continentX = continentOrigin->x, continentY = continentOrigin->y;
        std::size_t continents = 0, aligners = 0, factionMembers = 0;
        for (const auto& widget : frontend_.extraWidgets)
        {
            if (!widget.visible || !widget.definition) continue;
            if (widget.listName == "diplomacy.alignment") ++aligners;
            if (widget.listName == "diplomacy.members" && widget.definition->name == "faction_button") ++factionMembers;
            if (widget.listName != "diplomacy.continents") continue;
            Require(widget.rect.x == root.x + continentX && widget.rect.y == root.y + continentY
                && widget.rect.width > 0 && widget.rect.height > 0, "continent filter lost native wrapping or texture extent");
            ++continents;
            continentX += continentStep->x;
            continentY += continentStep->y;
            if (continentX >= continentEnd->x) { continentX = continentOrigin->x; continentY += continentEnd->y; }
        }
        Require(continents && aligners && factionMembers, "missing live continent, alignment or faction widgets");
        for (const auto& widget : frontend_.extraWidgets)
            if (widget.listName == "diplomacy.factions" && widget.definition && widget.definition->name == "faction_symbol_big_button")
                Require(start && offset && widget.rect.x == root.x + start->x + widget.listIndex * offset->x + widget.definition->rect.x
                    && widget.rect.y == root.y + start->y + widget.listIndex * offset->y + widget.definition->rect.y,
                    "faction filter lost the native start or step position");
        const int buttonX = (flag.rect.x + list.rect.x) / 2, buttonY = flag.rect.y + flag.rect.height / 2;
        frontend_.Press(buttonX, buttonY);
        frontend_.Release(buttonX, buttonY);
        RebuildPanels();
        frontend_.Layout();
        Require(diplomacy_.Selected().value == chosenCountry && decisions_.Player() == player_
            && decisions_.Data().ResolveText("dip.name") == Localize(diplomacy_.Tag(chosenCountry))
            && passage_.Rows().size() <= 1, "foreign selection failed or rebound the player's Decision subject");
        std::cout << "PLAYER_DIPLOMACY_VIEW active_countries=" << diplomacy_.CountryCount()
            << " selected=" << diplomacy_.Tag(chosenCountry) << " flag_overhang=" << list.rect.x - flag.rect.x
            << " native_offset_click=pass passage_actions=" << passage_.Rows().size() << std::endl;
        const auto clickTab = [&](const char* buttonName, const char* expected) {
            const auto button = lookup(buttonName);
            const int horizontal = button.rect.x + button.rect.width / 2, vertical = button.rect.y + button.rect.height / 2;
            frontend_.Press(horizontal, vertical); frontend_.Release(horizontal, vertical);
            RebuildPanels(); frontend_.Layout();
            Require(lookup(expected).visible && diplomacy_.Selected().value == chosenCountry, "diplomatic tab did not preserve the selected subject");
        };
        clickTab("toggle_diploview_button_relation", "relation_list_window");
        clickTab("toggle_diploview_button_goals", "goal_list_window");
        clickTab("toggle_diploview_button_country", "diplostatus_list");
        {
            apps::DiplomacyList reader;
            reader.Bind(frontend_.Interpreter(), "diplostatus_list", "diplo_status_entry");
            const auto slot = lookup("diplostatus_list");
            std::vector<apps::DiplomacyList::Row> entries{{1, {}}};
            std::string paragraph;
            for (int index = 0; index < 60; ++index) paragraph += decisions_.Data().ResolveText("dip.name");
            entries.front().data.Set("dip.status", paragraph);
            const auto render = [&]() {
                std::vector<gui::GuiResolvedWidget> widgets{slot};
                std::vector<gui::GuiTextCommand> labels;
                reader.Append(widgets, labels, entries, [this](const auto& values){ return frontend_.Context(values); });
                Require(labels.size() == 1 && labels.front().text == paragraph, "diplomatic status lost text");
                return labels.front();
            };
            const auto first = render();
            Require(first.wrap && first.hasClipRect && first.rect.height > first.clipRect.height, "diplomatic text was not measured as wrapping");
            Require(reader.Scroll(slot.rect.x + slot.rect.width / 2, slot.rect.y + slot.rect.height / 2, -1000), "status viewport ignored wheel");
            const auto last = render();
            Require(last.rect.y < first.rect.y && last.rect.y + last.rect.height <= last.clipRect.y + last.clipRect.height,
                "end of diplomatic status is not reachable");
            const auto headline = std::find_if(frontend_.extraText.begin(), frontend_.extraText.end(), [](const auto& label){
                return label.definition && label.definition->name == "headline_diplo";
            });
            Require(headline != frontend_.extraText.end(), "missing native diplomacy headline");
            std::cout << "DIPLOMACY_TEXT wrapped_height=" << first.rect.height << " viewport=" << first.clipRect.height
                << " last_line_reachable=yes headline=" << headline->rect.x << "," << headline->rect.y << std::endl;
        }
        std::cout << "DIPLOMACY_CONTROLS continents=" << continents << " alignment=" << aligners
            << " faction_members=" << factionMembers << " tab_clicks=3" << std::endl;
        const auto panelEntries = decisions_.Entries();
        std::cout << "PLAYER_DECISION_VIEW entries=" << panelEntries.size()
            << " visible=" << std::count_if(panelEntries.begin(), panelEntries.end(), [](const auto& row) { return row.visible; })
            << " executable=" << decisions_.ReadNotifications().count
            << " diagnostics=" << decisions_.Diagnostics().size() << std::endl;
        decisions_.Close();
        apps::NativeWorldInspector inspector(*session_);
        const auto controlled = inspector.Related(player_, "dillen.country.controls_region");
        kernel::EntityId photoProvince, noPhotoProvince;
        std::filesystem::path expectedPhoto;
        for (const auto entity : controlled)
        {
            const auto* value = inspector.Field(entity, "dillen.map.geography", "source_id");
            const auto* sourceId = value ? std::get_if<std::int64_t>(&value->data) : nullptr;
            if (!sourceId || *sourceId <= 0) continue;
            const auto path = fs::path("Dillen-Game/presentation/gfx/interface/prov_pictures")
                / ("provimg_" + std::to_string(*sourceId) + ".dds");
            if (!photoProvince && fs::is_regular_file(path)) { photoProvince = entity; expectedPhoto = path; }
            if (!noPhotoProvince && !fs::is_regular_file(path)) noPhotoProvince = entity;
            if (photoProvince && noPhotoProvince) break;
        }
        if (!controlled.empty())
        {
            Require(province_.Refresh(*session_, controlled.front(), Policy()), province_.Message());
            RebuildPanels();
            frontend_.Layout();
            Draw();
            Require(!frontend_.extraWidgets.empty(), "native province panel produced no widgets");
            const auto blocker = std::find_if(frontend_.extraWidgets.begin(), frontend_.extraWidgets.end(), [](const auto& widget) {
                const int horizontal = widget.rect.x + widget.rect.width / 2;
                const int vertical = widget.rect.y + widget.rect.height / 2;
                return widget.visible && widget.definition && widget.definition->type != gui::WidgetType::Window
                    && widget.rect.width > 0 && widget.rect.height > 0
                    && horizontal >= 0 && horizontal < apps::PlayerFrontend::Width
                    && vertical >= 0 && vertical < apps::PlayerFrontend::Height;
            });
            Require(blocker != frontend_.extraWidgets.end(), "native province panel has no visible input blocker");
            verifyBlocked(blocker->rect.x + blocker->rect.width / 2, blocker->rect.y + blocker->rect.height / 2);
            std::size_t buildingCount = 0;
            const auto dimensions = frontend_.Context(frontend_.data).textureSize;
            for (const auto& widget : frontend_.extraWidgets)
            {
                if (!widget.definition || widget.definition->name != "building_icon") continue;
                int width = 0, height = 0;
                const auto* sprite = frontend_.Interpreter().FindSprite(widget.spriteName);
                Require(sprite && dimensions(widget.spriteName, width, height), "missing bound building image");
                const auto frame = gui::ResolveSpriteFrameSourceRect(*sprite, width, height, widget.definition->frame);
                Require(widget.rect.width == frame.width && widget.rect.height == frame.height,
                    "building icon retained dimensions from a previous sprite");
                ++buildingCount;
            }
            Require(buildingCount == 10, "native province building rows are incomplete");
            Require(std::any_of(province_.FlagBindings().begin(), province_.FlagBindings().end(), [](const auto& flag) {
                return flag.role == "owner" && flag.available && flag.widget.visible;
            }), "native province owner flag has no explicit texture binding");
            const auto* adjacentRows = frontend_.data.FindList("province.view.adjacent");
            if (adjacentRows && !adjacentRows->empty())
            {
                const auto adjacentIcon = std::find_if(frontend_.extraWidgets.begin(), frontend_.extraWidgets.end(), [](const auto& widget) {
                    return widget.visible && widget.definition && widget.definition->name == "adj_icon";
                });
                Require(adjacentIcon != frontend_.extraWidgets.end() && !adjacentIcon->spriteName.empty(),
                    "native adjacency types were not connected to the GUI icon");
                const auto tooltipText = adjacentIcon->definition->tooltip;
                Require(tooltipText.find('\n') != std::string::npos, "native adjacency tooltip has no localized connection type");
                frontend_.Move(adjacentIcon->rect.x + adjacentIcon->rect.width / 2, adjacentIcon->rect.y + adjacentIcon->rect.height / 2);
                const auto tooltipDeadline = SDL_GetTicks() + 2000;
                do { Draw(); SDL_Delay(16); } while (!frontend_.TooltipVisible() && SDL_GetTicks() < tooltipDeadline);
                Require(frontend_.TooltipVisible() && frontend_.TooltipText() == tooltipText,
                    "native adjacency tooltip was not rendered for the hovered row");
                frontend_.ResetInput();
                const auto found = std::find_if(frontend_.extraWidgets.begin(), frontend_.extraWidgets.end(), [](const auto& widget) {
                    return widget.visible && widget.definition && widget.listName == "province.view.adjacent"
                        && !widget.definition->actions.onClick.empty();
                });
                Require(found != frontend_.extraWidgets.end(), "native adjacent province list is not interactive");
                const auto target = kernel::EntityId{found->listItemId};
                const auto row = *found;
                const int horizontal = row.rect.x + row.rect.width / 2, vertical = row.rect.y + row.rect.height / 2;
                frontend_.Press(horizontal, vertical);
                frontend_.Release(horizontal, vertical);
                Require(province_.Selection() == target && map_->SelectedEntity() == target,
                    "native adjacent province click did not select its declared entity");
                RebuildPanels();
                frontend_.Layout();
                Draw();
            }
            Require(photoProvince && noPhotoProvince, "province photo check needs real covered and uncovered selections");
            for (const auto selection : {photoProvince, noPhotoProvince, photoProvince})
            {
                Require(province_.Refresh(*session_, selection, Policy()), province_.Message());
                RebuildPanels();
                frontend_.Layout();
                Draw();
                if (selection == photoProvince)
                    Require(frontend_.images.size() == 1 && frontend_.images.front().source == expectedPhoto
                        && frontend_.images.front().widget.rect.width == 256 && frontend_.images.front().widget.rect.height == 152,
                        "province picture did not bind its authoritative source ID to the native slot");
                else
                {
                    const auto* value = inspector.Field(selection, "dillen.map.geography", "terrain");
                    const auto* terrain = value ? std::get_if<std::string>(&value->data) : nullptr;
                    Require(terrain && !terrain->empty(), "uncovered province has no authoritative terrain");
                    const auto sprite = "GFX_terrainimg_" + *terrain;
                    const auto expectedTexture = frontend_.Interpreter().ResolveTexture(sprite, "Dillen-Game/presentation");
                    Require(frontend_.images.size() == 1 && province_.TerrainSprite() == sprite
                        && province_.PicturePath() == expectedTexture && frontend_.images.front().source == expectedTexture
                        && expectedTexture != expectedPhoto && frontend_.images.front().widget.rect.width == 256
                        && frontend_.images.front().widget.rect.height == 152,
                        "missing province photo did not use its authoritative terrain through native GFX");
                    std::cout << "PLAYER_PROVINCE_TERRAIN sprite=" << sprite << " texture=" << expectedTexture.generic_string() << std::endl;
                }
            }
            std::cout << "PLAYER_PROVINCE_IMAGES passed: 10 native building sizes; source-ID photo=" << expectedPhoto.generic_string()
                << "; native 256x152 slot; authoritative terrain fallback and photo reselection" << std::endl;
            std::cout << "PLAYER_PROVINCE_BINDINGS passed: native owner/core flags and adjacent entity selection; no world mutation" << std::endl;
            std::cout << "PLAYER_ADJACENCY_TOOLTIP passed: native type sprite and localized hovered-row tooltip" << std::endl;
            std::cout << "PLAYER_PROVINCE_VIEW entity=" << controlled.front().value
                << " gaps=" << province_.Gaps().size() << std::endl;
            province_.Close();
        }
        Require(static_cast<bool>(persistence.Save(session_->Runtime(), after)) && before == after, "GUI reads changed authoritative state");
        if (!checkTags.empty()) VerifyDiplomaticAction(checkTags);
        VerifyOfferBridge(checkOfferResend);
        Require(static_cast<bool>(persistence.Load(session_->Runtime(), before)), "reload failed");
        Require(static_cast<bool>(persistence.Save(session_->Runtime(), after)) && before == after, "reload changed authoritative state");
        Publish();
        VerifyTopbar(checkTags);
        if (!controlled.empty())
        {
            inspected_ = photoProvince ? photoProvince : controlled.front();
            Require(province_.Refresh(*session_, inspected_, Policy()), province_.Message());
            Require(map_->SelectEntity(inspected_), "photo province is absent from the map snapshot");
        }
        RebuildPanels();
        std::cout << "PLAYER_WINDOW_CHECK passed: native menu, typed queries, province/Decision views, shared textured map, player identity, read-only display and save/reload. Use --check-panels for native tab interactions." << std::endl;
    }
    void VerifyNativeTabs(const std::vector<std::string>& daySubjects)
    {
        Require(Ready(), "tabs require a playable world");
        decisions_.Close();
        province_.Close();
        panel_.Close();
        CancelEventWindowMove();
        frontend_.data.Set("app.menu", false);
        RebuildEvent();
        const auto tick = session_->World().Tick();
        const auto revision = session_->World().Revision();
        for (const auto* tab : {"prod", "tech", "politics", "intelligence", "theatre", "statistics", "war_statistics"})
        {
            const bool warStatistics = std::string_view(tab) == "war_statistics";
            ClickNativeWidget(warStatistics ? "swm_open" : std::string("topbarbutton_") + tab);
            Require(tabs_.IsOpen(), std::string("topbar did not open ") + tab);
            RebuildPanels();
            frontend_.Layout();
            Draw(std::string("panel-") + tab);
            const auto controls = std::count_if(frontend_.extraWidgets.begin(), frontend_.extraWidgets.end(), [](const auto& widget) {
                return widget.visible && widget.enabled && widget.definition && !widget.definition->actions.onClick.empty();
            });
            const auto rows = std::count_if(frontend_.extraWidgets.begin(), frontend_.extraWidgets.end(), [](const auto& widget) {
                return widget.visible && !widget.listName.empty();
            });
            const auto texts = std::count_if(frontend_.extraText.begin(), frontend_.extraText.end(), [](const auto& text) { return !text.text.empty(); });
            Require(controls > 0 && texts > 0, std::string("native panel has no input or text: ") + tab);
            if (std::string_view(tab) == "prod")
            {
                std::string issue;
                if (!apps::CheckProductionIcLayout(frontend_, true, issue)) throw std::runtime_error("native industrial controls: " + issue);
                apps::CheckProductionBuilders(frontend_, *session_,
                    [this](const auto& name, auto id, auto list) { ClickNativeWidget(name, id, list); },
                    [this](const auto& name) { Draw(name); },
                    [this] { SDL_Event escape{}; escape.type = SDL_EVENT_KEY_DOWN; escape.key.key = SDLK_ESCAPE; Event(escape); RebuildPanels(); frontend_.Layout(); });
                const auto findControl = [&](std::string_view name, std::string_view list = {}) {
                    return std::find_if(frontend_.Widgets().begin(), frontend_.Widgets().end(), [&](const auto& widget) {
                        return widget.visible && widget.definition && widget.definition->name == name && widget.listName == list;
                    });
                };
                ClickNativeWidget("build_division_button");
                Require(findControl("division_designer") != frontend_.Widgets().end() && findControl("divdesign_bg") != frontend_.Widgets().end()
                    && findControl("country_production") == frontend_.Widgets().end(), "original division designer did not replace production");
                const auto draft = std::find_if(frontend_.Widgets().begin(), frontend_.Widgets().end(), [](const auto& widget) {
                    return widget.visible && widget.enabled && widget.listName == "division.choices" && widget.definition
                        && widget.definition->actions.onClick == "division.add";
                });
                Require(draft != frontend_.Widgets().end(), "no available brigade in the original designer");
                const auto firstBrigade = draft->listItemId;
                ClickNativeWidget("select", firstBrigade, "division.choices");
                const auto remove = findControl("cancel", "division.design");
                Require(remove != frontend_.Widgets().end() && session_->World().Revision() == revision, "brigade selection did not edit a local draft");
                const auto selectedSlot = remove->listItemId;
                const auto second = std::find_if(frontend_.Widgets().begin(), frontend_.Widgets().end(), [&](const auto& widget) {
                    return widget.visible && widget.enabled && widget.listName == "division.choices" && widget.definition
                        && widget.definition->actions.onClick == "division.add" && widget.listItemId != firstBrigade;
                });
                Require(second != frontend_.Widgets().end(), "no second brigade for the designer");
                ClickNativeWidget("select", second->listItemId, "division.choices");
                const auto order = findControl("accept");
                Require(order != frontend_.Widgets().end() && session_->World().Revision() == revision, "local division preview changed the world");
                const bool quoted = order->enabled;
                Draw("production-division-designer");
                ClickNativeWidget("cancel", selectedSlot, "division.design");
                const auto remaining = findControl("cancel", "division.design");
                Require(remaining != frontend_.Widgets().end() && remaining->listItemId != selectedSlot, "wrong brigade removed from draft");
                ClickNativeWidget("cancel", remaining->listItemId, "division.design");
                Require(findControl("cancel", "division.design") == frontend_.Widgets().end(), "removing the last draft brigade failed");
                ClickNativeWidget("cancel");
                Require(findControl("country_production") != frontend_.Widgets().end() && findControl("division_designer") == frontend_.Widgets().end(),
                    "division designer cancel did not return to production");
                std::cout << "PLAYER_DIVISION_DESIGNER native_window=1 brigades=2 draft_add_remove=pass order_quoted=" << quoted
                    << " cancel_to_production=pass" << std::endl;
            }
            if (std::string_view(tab) == "tech") VerifyResearchFolders();
            if (std::string_view(tab) == "statistics") ClickNativeWidget("ledger_economy");
            if (warStatistics)
            {
                apps::CheckWarStatisticsPanel(frontend_, *session_, player_, [this](const auto& name) { Draw(name); });
                std::cout << "PLAYER_WAR_STATISTICS sections=3 charts=14 durations=3 opponent_selection=pass authority=readonly" << std::endl;
            }
            if (std::string_view(tab) == "politics")
            {
                apps::CheckGovernmentGraphics(frontend_, *session_, player_, "politics");
                ClickNativeWidget("select_button", {}, "laws_listbox");
                ClickNativeWidget("name", {}, "law_list");
                ClickNativeWidget("cancel");
            }
            if (std::string_view(tab) == "intelligence")
            {
                ClickNativeWidget("country_button", {}, "country_listbox");
                Draw("panel-intelligence-target");
                apps::CheckGovernmentGraphics(frontend_, *session_, player_, "intelligence");
                ClickNativeWidget("button_viewministers");
                Draw("panel-intelligence-cabinet");
                apps::CheckGovernmentGraphics(frontend_, *session_, player_, "intelligence-ministers");
            }
            if (std::string_view(tab) == "theatre")
            {
                apps::NativeWorldInspector inspector(*session_);
                std::optional<std::pair<kernel::EntityId, kernel::EntityId>> target;
                for (const auto& widget : frontend_.Widgets())
                {
                    if (!widget.visible || !widget.enabled || widget.listName != "my_theatres"
                        || !widget.definition || widget.definition->name != "background_button") continue;
                    const kernel::EntityId theatre{widget.listItemId};
                    const auto locations = inspector.Related(theatre, "dillen.force.location");
                    if (locations.size() == 1) { target.emplace(theatre, locations.front()); break; }
                }
                if (target)
                {
                    ClickNativeWidget("background_button", target->first.value, "my_theatres");
                    const auto distance = map_->Camera().distance;
                    ClickNativeWidget("goto_button");
                    Require(!tabs_.IsOpen(), "theatre Go To did not reveal the map");
                    Draw();
                    apps::NativeMapScreenPoint position;
                    int width = 0, height = 0;
                    SDL_GetWindowSizeInPixels(window_, &width, &height);
                    Require(map_->ProjectEntity(target->second, position) && map_->Camera().distance == distance
                        && std::abs(position.pixelX - width * 0.5) <= width * 0.01
                        && std::abs(position.pixelY - height * 0.5) <= height * 0.01, "theatre Go To did not center on the authority's HQ");
                    std::cout << "PLAYER_THEATRE_GOTO province=" << inspector.Name(target->second) << " centered=1" << std::endl;
                }
            }
            if (tabs_.IsOpen()) ClickNativeWidget("close_button");
            Require(!tabs_.IsOpen(), std::string("native close button did not close ") + tab);
            std::cout << "PLAYER_NATIVE_TAB " << tab << " controls=" << controls << " row_widgets=" << rows << " texts=" << texts << std::endl;
        }
        Require(session_->World().Tick() == tick && session_->World().Revision() == revision,
            "browsing government tabs changed simulation state");
        VerifyPanelQueues(daySubjects);
        std::cout << "PLAYER_NATIVE_TABS_CHECK passed" << std::endl;
    }
    void VerifyResearchFolders()
    {
        apps::ResearchPanelCheck::LeadershipControls(frontend_, *session_, player_);
        std::vector<std::string> buttons;
        std::set<std::uint64_t> categories;
        for (const auto& widget : frontend_.Widgets())
        {
            if (!widget.visible || !widget.definition) continue;
            if (widget.enabled && widget.definition->actions.onClick.rfind("economy.folder.", 0) == 0)
                buttons.push_back(widget.definition->name);
            if (widget.listName == "tech_categories" && widget.definition->name == "tech_cat_icon" && !widget.spriteName.empty())
                categories.insert(widget.listItemId);
        }
        Require(!buttons.empty() && !categories.empty(), "research folders or original knowledge-category sprites missing");
        for (const auto& button : buttons)
        {
            ClickNativeWidget(button);
            std::set<std::uint64_t> visibleCards;
            bool selected = false;
            for (const auto& widget : frontend_.Widgets())
            {
                if (!widget.visible || !widget.definition) continue;
                if (widget.definition->name == button && widget.sourcedFrame == 2) selected = true;
                if (widget.listName == "tech_tree" && widget.definition->actions.onClick == "economy.research_select")
                    visibleCards.insert(widget.listItemId);
            }
            Require(selected, "research category was not selected by clicking its native tab: " + button);
            apps::ResearchPanelCheck::Frame(frontend_, *session_, player_, button.substr(std::string_view("techtree_").size()));
            if (button == "techtree_theory_folder" || button == "techtree_land_doctrine_folder") Draw(button);
            std::cout << "PLAYER_RESEARCH_FOLDER " << button << " rendered_cards=" << visibleCards.size()
                << " knowledge_icons=" << categories.size() << std::endl;
        }
        const auto type = kernel::StableStaticDefinitionTypeId("dillen.technology.definition");
        for (const std::string key : {"gun_base", "militia_support", "infantry_research"})
        {
            const auto& catalog = session_->StaticDefinitions().All();
            const auto tech = std::find_if(catalog.begin(), catalog.end(), [&](const auto& entry) {
                return entry.type == type && std::get<std::string>(entry.fields.at("source_key").data) == key;
            });
            Require(tech != catalog.end(), "missing research detail test subject: " + key);
            const auto folder = std::get<std::string>(tech->fields.at("folder").data);
            ClickNativeWidget("techtree_" + folder);
            const auto card = std::find_if(frontend_.Widgets().begin(), frontend_.Widgets().end(), [&](const auto& widget) {
                return widget.visible && widget.enabled && widget.listName == "tech_tree" && widget.listItemId == tech->id.value
                    && widget.definition && widget.definition->actions.onClick == "economy.research_select";
            });
            Require(card != frontend_.Widgets().end(), "could not find native research card: " + key);
            const auto buttonName = card->definition->name;
            ClickNativeWidget(buttonName, tech->id.value, "tech_tree");
            apps::ResearchPanelCheck::Frame(frontend_, *session_, player_, folder, key);
            Draw("research-detail-" + key);
            ClickNativeWidget("close");
            std::cout << "PLAYER_RESEARCH_DETAIL " << key << " photo="
                << fs::is_regular_file(fs::path("Dillen-Game/presentation/gfx/pictures/tech") / (key + ".tga")) << std::endl;
        }
    }
    void VerifyPanelQueues(const std::vector<std::string>& daySubjects)
    {
        apps::NativeWorldInspector inspector(*session_);
        const auto queueIds = [&](const char* field) {
            std::set<std::uint64_t> ids;
            const auto* value = inspector.Field(player_, "dillen.country.projects", field);
            const auto* list = value ? std::get_if<kernel::MechanismValue::List>(&value->data) : nullptr;
            Require(list != nullptr, std::string("missing native project queue: ") + field);
            for (const auto& entry : *list)
            {
                const auto* id = inspector.Member(&entry, "id");
                const auto* number = id ? std::get_if<std::int64_t>(&id->data) : nullptr;
                Require(number && *number > 0 && ids.insert(static_cast<std::uint64_t>(*number)).second, "invalid queued ID");
            }
            return ids;
        };
        const auto verifyChange = [&](const char* field, const char* list, const std::set<std::uint64_t>& before) {
            const auto queued = queueIds(field);
            const auto added = std::find_if(queued.begin(), queued.end(), [&](auto id) { return before.count(id) == 0; });
            Require(queued.size() == before.size() + 1 && added != queued.end(),
                std::string(field) + " did not enqueue: " + frontend_.data.ResolveText("economy.command_error"));
            Draw(std::string("queued-") + field);
            ClickNativeWidget("cancel", *added, list);
            Require(queueIds(field) == before && frontend_.data.ResolveBool("economy.command_committed"),
                std::string(field) + " did not cancel the selected row: " + frontend_.data.ResolveText("economy.command_error"));
            std::cout << "PLAYER_NATIVE_QUEUE " << field << " id=" << *added << " admitted=1 cancelled=1" << std::endl;
        };
        persistence::RuntimePersistenceService persistence;
        std::vector<std::uint8_t> saved;
        Require(static_cast<bool>(persistence.Save(session_->Runtime(), saved)), "could not save before panel commands");
        apps::CheckPlayerPanelSliders(window_, frontend_, *session_, player_,
            [this](const SDL_Event& input) { Event(input); }, [this] { RebuildPanels(); frontend_.Layout(); });
        std::cout << "PLAYER_PANEL_SLIDERS production=committed leadership=committed preview=readonly combined_reload=pass" << std::endl;
        const auto priority = [&]() {
            const auto* setting = inspector.Member(inspector.Field(player_, "dillen.country.political_pools", "spy_placement"), "home_priority");
            const auto* level = setting ? std::get_if<std::int64_t>(&setting->data) : nullptr;
            Require(level && *level >= 0 && *level < 4, "home intelligence priority is not initialized");
            return *level;
        };
        const auto originalPriority = priority();
        ClickNativeWidget("topbarbutton_intelligence");
        ClickNativeWidget("own_priority");
        const auto newPriority = priority();
        Require(newPriority == (originalPriority + 1) % 4, "home priority button did not update the authority");
        ClickNativeWidget("close_button");
        std::vector<std::uint8_t> afterPriority;
        Require(static_cast<bool>(persistence.Save(session_->Runtime(), afterPriority))
            && static_cast<bool>(persistence.Load(session_->Runtime(), afterPriority)) && priority() == newPriority,
            "home priority did not survive reload");
        Publish();
        std::cout << "PLAYER_NATIVE_HOME_PRIORITY before=" << originalPriority << " after=" << newPriority << " reload=pass" << std::endl;
        ClickNativeWidget("topbarbutton_prod");
        const auto production = queueIds("production");
        ClickNativeWidget("convoy");
        verifyChange("production", "build_queue", production);
        ClickNativeWidget("close_button");
        ClickNativeWidget("topbarbutton_tech");
        const auto clickResearch = [this](const auto& name, auto id, auto list) { ClickNativeWidget(name, id, list); };
        apps::ResearchPanelCheck::PointSteps(frontend_, *session_, player_, clickResearch);
        const auto research = queueIds("research");
        std::vector<std::pair<std::string, std::uint64_t>> cards;
        for (const auto& widget : frontend_.Widgets())
            if (widget.visible && widget.enabled && widget.listName == "tech_tree" && widget.definition
                && widget.definition->actions.onClick == "economy.research_select")
                cards.emplace_back(widget.definition->name, widget.listItemId);
        std::vector<std::uint64_t> admitted;
        for (const auto& [name, id] : cards)
        {
            ClickNativeWidget(name, id, "tech_tree");
            if (std::none_of(frontend_.Widgets().begin(), frontend_.Widgets().end(), [](const auto& widget) {
                return widget.visible && widget.enabled && widget.definition && widget.definition->actions.onClick == "economy.research_start";
            })) continue;
            ClickNativeWidget("start");
            const auto after = queueIds("research");
            const auto added = std::find_if(after.begin(), after.end(), [&](auto item) {
                return !research.count(item) && std::find(admitted.begin(), admitted.end(), item) == admitted.end();
            });
            Require(added != after.end(), "research click did not append a project");
            admitted.push_back(*added);
            apps::ResearchPanelCheck::Queue(frontend_, *session_, player_, *added);
            if (admitted.size() == 2) break;
        }
        Require(!admitted.empty(), "none of the displayed research projects could be admitted by this world");
        if (admitted.size() == 2 && research.empty()) apps::ResearchPanelCheck::TwoRowOrder(frontend_, *session_, player_, clickResearch);
        Draw("queued-research");
        for (const auto id : admitted) ClickNativeWidget("cancel", id, "current_research");
        Require(queueIds("research") == research, "research cancel did not remove exactly the queued projects");
        std::cout << "PLAYER_NATIVE_RESEARCH_QUEUE projects=" << admitted.size() << " original_rows=pass state_and_text=pass cancel=pass" << std::endl;
        tabs_.Close();
        if (!daySubjects.empty())
        {
            const auto distribution = apps::ReadProductionIcReceipt(*session_, player_);
            Require(distribution.has_value(), "missing committed IC allocation before the new day");
            VerifyEconomyDay(daySubjects);
            Require(apps::ReadProductionIcReceipt(*session_, player_) == distribution, "daily update or reload replaced the player's industrial allocation");
            std::cout << "PLAYER_PANEL_IC_NEW_DAY shares=6 remainder=conserved locks=preserved production_and_supplies=verified reload=pass" << std::endl;
        }
        Require(static_cast<bool>(persistence.Load(session_->Runtime(), saved)), "could not restore panel test world");
        ResetDecisionContext();
        Publish();
        RebuildPanels();
    }
    void VerifyTopbarPlayback()
    {
        const bool originalPause = paused_;
        const int originalSpeed = speed_;
        const auto layout = [&]() { RefreshFlags(); frontend_.Layout(); };
        const auto restore = [&]() {
            paused_ = originalPause;
            speed_ = originalSpeed;
            frontend_.ResetInput();
            layout();
        };
        const auto widget = [&](std::string_view name) -> const gui::GuiResolvedWidget& {
            const auto& widgets = frontend_.Widgets();
            const auto found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& item) {
                return item.definition && item.visible && item.definition->name == name;
            });
            Require(found != widgets.end(), "native playback widget missing: " + std::string(name));
            return *found;
        };
        const auto click = [&](std::string_view name) {
            const auto& target = widget(name);
            const int horizontal = target.rect.x + (name == "speed_indicator" ? 6 : target.rect.width / 2);
            const int vertical = target.rect.y + (name == "speed_indicator" ? 21 : target.rect.height / 2);
            frontend_.Press(horizontal, vertical);
            frontend_.Release(horizontal, vertical);
            layout();
        };
        gui::GuiDrawListContext context;
        context.textureSize = frontend_.Context(frontend_.data).textureSize;
        const auto checkFrame = [&](const char* name, const char* sprite, int count, int frame, int width, int height) {
            const auto& target = widget(name);
            const auto* resource = frontend_.Interpreter().FindSprite(sprite);
            Require(resource && resource->frameCount == count, std::string(name) + ": native atlas frame count changed");
            gui::GuiDrawListReport report;
            const auto quads = gui::BuildGuiDrawList(frontend_.Interpreter(),
                {{gui::GuiRenderCommandType::Button, &target}}, context, report);
            Require(quads.size() == 1 && quads.front().texture == sprite
                && quads.front().source.x == (frame - 1) * width && quads.front().source.y == 0
                && quads.front().source.width == width && quads.front().source.height == height,
                std::string(name) + ": expected native atlas frame " + std::to_string(frame));
        };
        const auto check = [&](bool paused, int speed) {
            Require(paused_ == paused && speed_ == speed, "native playback click selected the wrong state");
            checkFrame("pause_bg", "GFX_pause_bg", 2, paused ? 1 : 2, 180, 24);
            checkFrame("speed_indicator", "GFX_speed_indicator", 6, paused ? 1 : speed + 1, 32, 32);
        };
        try
        {
            paused_ = true; speed_ = 1; layout();
            click("button_speeddown"); check(true, 1);
            click("speed_indicator"); check(false, 1);
            for (int speed = 2; speed <= 5; ++speed) { click("button_speedup"); check(false, speed); }
            click("button_speedup"); check(false, 5);
            click("pause_bg"); check(true, 5);
            click("button_speeddown"); check(true, 4);
            click("speed_indicator"); check(false, 4);
        }
        catch (...) { restore(); throw; }
        restore();
        std::cout << "PLAYER_TOPBAR_PLAYBACK passed: native clicks, pause and speeds 1-5 atlas rects" << std::endl;
    }
    void VerifyTopbar(const std::vector<std::string>& checkTags)
    {
        const auto revision = session_->World().Revision();
        const auto tick = session_->World().Tick();
        VerifyTopbarPlayback();
        for (const auto* name : {"energy", "metal", "rare_materials", "crude_oil", "supplies", "fuel", "money",
            "manpower", "dissent", "national_unity", "ic", "diplomacy", "espionage", "officers"})
        {
            const auto key = std::string("topbar.") + name;
            const auto text = frontend_.data.ResolveText(key);
            Require(!text.empty() && text.find('[') == std::string::npos,
                "topbar leaked an internal placeholder: " + key);
            Require(!frontend_.data.ResolveText(key + ".tooltip").empty(), "topbar source tooltip missing: " + key);
            std::cout << "PLAYER_TOPBAR " << name << "=" << text
                << " available=" << frontend_.data.ResolveBool(key + ".available") << std::endl;
        }
        apps::NativeWorldInspector inspector(*session_);
        Require(frontend_.data.ResolveBool("player.ic_available.available")
            == (inspector.Text(inspector.Field(player_, "dillen.country.daily", "capacity_known")) == "yes"),
            "topbar usable IC availability disagrees with the selected player's capacity source");
        topbarReadings_.Publish(frontend_.data);
        for (const auto& diagnostic : topbarReadings_.Diagnostics())
            std::cout << "PLAYER_TOPBAR_DIAGNOSTIC " << diagnostic << std::endl;
        RebuildPanels();
        frontend_.Layout();
        for (const auto* widgetName : {"ic_number", "supplies_number", "diplomacy_number", "leadership_number"})
        {
            const auto found = std::find_if(frontend_.Widgets().begin(), frontend_.Widgets().end(), [&](const auto& widget) {
                return widget.visible && widget.definition && widget.definition->name == widgetName;
            });
            Require(found != frontend_.Widgets().end(), "native topbar tooltip target missing");
            const auto expected = frontend_.data.ResolveText(found->definition->tooltipSource);
            Require(!expected.empty(), "native topbar tooltip binding is empty");
            const int vertical = found->rect.y + found->rect.height / 2;
            int horizontal = found->rect.x;
            for (; horizontal < found->rect.x + found->rect.width; ++horizontal)
            {
                const auto* hit = gui::HitTestGuiHoverWidgets(frontend_.Widgets(), horizontal, vertical);
                if (hit && hit->definition == found->definition) break;
            }
            Require(horizontal < found->rect.x + found->rect.width,
                "topbar number has no exposed hover target: " + std::string(widgetName));
            frontend_.Move(horizontal, vertical);
            const auto deadline = SDL_GetTicks() + 2000;
            do { Draw(); SDL_Delay(16); } while (!frontend_.TooltipVisible() && SDL_GetTicks() < deadline);
            Require(frontend_.TooltipVisible() && frontend_.TooltipText() == expected,
                "native topbar dynamic tooltip was not rendered: " + std::string(widgetName));
            frontend_.ResetInput();
        }
        for (const auto& widget : frontend_.extraWidgets)
            if (widget.listName == "status.notices")
                Require(widget.spriteName == "GFX_alerticons" && widget.definition
                    && widget.definition->actions.onClick == "app.decisions"
                    && frontend_.data.ResolveBool("player.decisions_available"),
                    "notice did not represent an available native gameplay action");
        const auto notice = std::find_if(frontend_.extraWidgets.begin(), frontend_.extraWidgets.end(), [](const auto& widget) {
            return widget.listName == "status.notices" && widget.visible;
        });
        Require((notice != frontend_.extraWidgets.end()) == frontend_.data.ResolveBool("player.decisions_available"),
            "native Decision notice disagrees with live eligibility");
        if (notice != frontend_.extraWidgets.end())
        {
            const int noticeX = notice->rect.x + notice->rect.width / 2;
            const int noticeY = notice->rect.y + notice->rect.height / 2;
            frontend_.Press(noticeX, noticeY);
            RebuildPanels();
            frontend_.Layout();
            Draw();
            frontend_.Release(noticeX, noticeY);
            Require(decisions_.IsOpen() && decisions_.Player() == player_,
                "native Decision notice did not open the current player's real Decision panel");
            decisions_.Close();
        }
        frontend_.ResetInput();
        Require(session_->World().Revision() == revision && session_->World().Tick() == tick,
            "topbar publication advanced or mutated the authoritative world");
        VerifyTopbarCountries(checkTags);
        VerifyTopbarInitialization();
        std::cout << "PLAYER_TOPBAR_CHECK passed: typed source readings, explicit gaps, native alerts, read-only reload publication" << std::endl;
    }
    void VerifyTopbarCountries(std::vector<std::string> tags)
    {
        if (tags.empty())
            for (const auto& bookmark : startSelection_.Bookmarks())
                for (const auto& tag : bookmark.countries)
                    if (tags.size() < 8 && std::find(tags.begin(), tags.end(), tag) == tags.end()) tags.push_back(tag);
        Require(tags.size() >= 7, "world acceptance requires at least seven explicit distinct country tags");
        apps::NativeWorldInspector inspector(*session_);
        std::set<std::uint64_t> subjects;
        std::map<std::string, std::map<std::string, kernel::MechanismValue>> readings;
        const auto originalData = frontend_.data;
        const auto revision = session_->World().Revision();
        const auto tick = session_->World().Tick();
        persistence::RuntimePersistenceService persistence;
        std::vector<std::uint8_t> baseline, after;
        Require(static_cast<bool>(persistence.Save(session_->Runtime(), baseline)), "multi-country baseline save failed");
        std::size_t incomplete = 0;
        std::vector<std::string> economyFailures;
        for (const auto& tag : tags)
        {
            const auto country = inspector.Country(tag);
            Require(country && subjects.insert(country.value).second, "unknown or repeated acceptance country: " + tag);
            frontend_.data.Set("app.player", tag);
            frontend_.data.Set("app.player_name", Localize(tag));
            publisher_.Publish(session_->Runtime().Query(), session_->Catalog(),
                {{"player", {kernel::QuerySubjectKind::Entity, country.value}}}, frontend_.data, Policy());
            RefreshDecisionNotifications(country);
            topbarReadings_.Publish(frontend_.data);
            try { std::cout << apps::TopbarEconomyCheck::Validate(inspector, country, frontend_.data, tag) << std::endl; }
            catch (const std::exception& error)
            {
                economyFailures.emplace_back(error.what());
                std::cout << "PLAYER_TOPBAR_ECONOMY_FAILURE " << error.what() << " receipt="
                    << inspector.Text(inspector.Field(country, "dillen.country.daily", "economy_readings")) << std::endl;
            }
            const auto* amounts = inspector.Field(country, "dillen.country.stockpiles", "amounts");
            const auto verifyReading = [&](const std::string& query, const kernel::MechanismValue* expected) {
                const auto found = publisher_.Results().find(query);
                Require(found != publisher_.Results().end(), "acceptance query missing: " + query);
                const bool present = expected && expected->Kind() != kernel::MechanismValueKind::Null;
                Require(static_cast<bool>(found->second) == present, "country query availability mismatch: " + tag + "/" + query);
                if (present)
                    Require(found->second.items.size() == 1 && found->second.items.front().value == *expected,
                        "country authoritative reading mismatch: " + tag + "/" + query);
            };
            verifyReading("player.dissent", inspector.Field(country, "dillen.country.sentiment", "dissent"));
            verifyReading("player.national_unity", inspector.Member(inspector.Field(country, "dillen.country.political_values", "values"), "national_unity"));
            const bool initialized = inspector.Text(inspector.Field(country, "dillen.country.officers", "initialized")) == "yes";
            verifyReading("player.officers_ratio", initialized ? inspector.Field(country, "dillen.country.officers", "ratio") : nullptr);
            const auto officerTooltip = frontend_.data.ResolveText("topbar.officers.tooltip");
            auto verifyOfficerDetail = [&](const char* query, const char* token, const kernel::MechanismValue* expected) {
                verifyReading(query, expected);
                const bool available = frontend_.data.ResolveBool(std::string(query) + ".available");
                Require((officerTooltip.find(token) == std::string::npos) == available,
                    "officer tooltip availability disagrees with authority: " + tag + "/" + query);
            };
            verifyOfficerDetail("player.officers_pool", "$OFFICERS$", initialized ? inspector.Field(country, "dillen.country.officers", "pool") : nullptr);
            verifyOfficerDetail("player.officers_required", "$NEED$", initialized ? inspector.Field(country, "dillen.country.officers", "required") : nullptr);
            const auto* sources = inspector.Field(country, "dillen.country.officers", "sources");
            const auto* units = sources ? std::get_if<kernel::MechanismValue::List>(&sources->data) : nullptr;
            Require(!initialized || units, "initialized officer pool lacks unit receipts: " + tag);
            const kernel::MechanismValue unitCount{static_cast<std::int64_t>(units ? units->size() : 0)};
            verifyOfficerDetail("player.officers_units", "$DIVISIONS$", initialized ? &unitCount : nullptr);
            verifyReading("player.ic_complete", inspector.Field(country, "dillen.country.daily", "capacity_complete"));
            for (const auto& fields : {std::pair{"base_ic", "base_ic_known"}, std::pair{"available_ic", "capacity_known"}})
                verifyReading(std::string("player.") + (std::string_view(fields.first) == "base_ic" ? "ic_base" : "ic_available"),
                    inspector.Text(inspector.Field(country, "dillen.country.daily", fields.second)) == "yes"
                        ? inspector.Field(country, "dillen.country.daily", fields.first) : nullptr);
            for (const auto* resource : {"energy", "metal", "rare_materials", "crude_oil", "supplies", "fuel", "money", "manpower", "diplo_influence", "spies"})
            {
                const auto query = std::string("player.") + (std::string_view(resource) == "diplo_influence" ? "diplomacy"
                    : std::string_view(resource) == "spies" ? "espionage" : resource);
                const auto result = publisher_.Results().find(query);
                Require(result != publisher_.Results().end(), "acceptance query missing: " + query);
                const auto* expected = inspector.Member(amounts, resource);
                Require(result->second.status != runtime::QueryEvaluationStatus::Fault
                    && result->second.status != runtime::QueryEvaluationStatus::BudgetExceeded,
                    tag + "/" + query + ": " + result->second.message);
                Require(static_cast<bool>(result->second) == (expected != nullptr),
                    "country-specific availability mismatch: " + tag + "/" + query);
                if (expected)
                    Require(result->second.items.size() == 1 && result->second.items.front().value == *expected,
                        "country-specific authoritative value mismatch: " + tag + "/" + query);
            }
            const auto nativeReadings = frontend_.Interpreter().BuildTextCommands("topbar", frontend_.Context(frontend_.data));
            for (const auto* number : {"leadership_number", "diplomacy_number", "espionage_number"})
            {
                const auto command = std::find_if(nativeReadings.begin(), nativeReadings.end(), [&](const auto& label) {
                    return label.definition && label.definition->name == number;
                });
                Require(command != nativeReadings.end() && !command->text.empty()
                    && command->text == frontend_.data.ResolveText(command->definition->textSource),
                    "native topbar number did not draw its bound reading: " + tag + "/" + number);
            }
            std::string missing;
            for (const auto* name : {"energy", "metal", "rare_materials", "crude_oil", "supplies", "fuel", "money",
                "manpower", "dissent", "national_unity", "ic", "diplomacy", "espionage", "officers"})
            {
                const auto key = std::string("topbar.") + name;
                const auto text = frontend_.data.ResolveText(key);
                Require(!text.empty() && text.find('[') == std::string::npos, "invalid country readout: " + tag + "/" + key);
                if (!frontend_.data.ResolveBool(key + ".available")) missing += (missing.empty() ? "" : ",") + std::string(name);
                std::cout << "PLAYER_TOPBAR_COUNTRY " << tag << " " << name << "=" << text
                    << " available=" << frontend_.data.ResolveBool(key + ".available") << std::endl;
            }
            for (const auto& [name, result] : publisher_.Results())
            {
                Require(result.status != runtime::QueryEvaluationStatus::Fault
                    && result.status != runtime::QueryEvaluationStatus::BudgetExceeded, tag + "/" + name + ": " + result.message);
                if (result && result.items.size() == 1) readings[tag].emplace(name, result.items.front().value);
            }
            const bool complete = missing.empty() && frontend_.data.ResolveBool("player.ic_complete");
            if (!complete) ++incomplete;
            const auto owned = inspector.Related(country, "dillen.country.owns_region");
            const auto controlled = inspector.Related(country, "dillen.country.controls_region");
            std::cout << "PLAYER_TOPBAR_COUNTRY_RESULT " << tag << " entity=" << country.value
                << " owned=" << owned.size() << " controlled=" << controlled.size()
                << " query_integrity=pass completeness=" << (complete ? "complete" : "incomplete")
                << " unavailable=" << (missing.empty() ? "none" : missing)
                << " decisions_available=" << frontend_.data.ResolveText("player.decisions_available_count") << std::endl;
            for (const auto* resource : {"money", "fuel", "supplies"})
            {
                const auto* receipt = std::string_view(resource) == "supplies"
                    ? inspector.Field(country, "dillen.country.startup_supplies", "receipt")
                    : inspector.Field(country, "dillen.country.startup_production", resource);
                std::cout << "PLAYER_TOPBAR_COUNTRY_SOURCE " << tag << " " << resource
                    << " status=" << inspector.Text(inspector.Member(receipt, "status")) << std::endl;
                std::cout << "PLAYER_TOPBAR_COUNTRY_RECEIPT " << tag << " " << resource
                    << "=" << inspector.Text(receipt) << std::endl;
            }
            const auto* leadership = inspector.Field(country, "dillen.country.political_leadership", "leadership");
            std::cout << "PLAYER_TOPBAR_COUNTRY_RECEIPT " << tag << " capacity="
                << inspector.Text(inspector.Member(inspector.Field(country, "dillen.country.daily", "totals"), "capacity"))
                << " leadership_missing=" << inspector.Text(inspector.Field(country, "dillen.country.political_leadership", "missing"))
                << " allocation=" << inspector.Text(inspector.Field(country, "dillen.country.political_leadership", "allocation"))
                << std::endl;
            std::cout << "PLAYER_TOPBAR_COUNTRY_SOURCE " << tag << " leadership status="
                << inspector.Text(inspector.Member(leadership, "status")) << " declared_gross_milli="
                << inspector.Text(inspector.Member(leadership, "declared_gross_milli"))
                << " allocation=" << inspector.Text(inspector.Field(country, "dillen.country.political_leadership", "allocation_status")) << std::endl;
            const auto* pools = inspector.Field(country, "dillen.country.political_pools", "initialization");
            for (const auto* pool : {"diplo_influence", "spies"})
                std::cout << "PLAYER_TOPBAR_COUNTRY_SOURCE " << tag << " " << pool
                    << " status=" << inspector.Text(inspector.Member(inspector.Member(pools, pool), "status")) << std::endl;
            RebuildPanels();
            frontend_.Layout();
            Draw();
            const auto flag = topbarFlag_.Resolve(frontend_.Widgets(), frontend_.data);
            Require(flag && flag->texturePath.stem().string() == tag,
                "multi-country topbar retained another country's flag: " + tag);
        }
        Require(session_->World().Revision() == revision && session_->World().Tick() == tick,
            "multi-country presentation changed the authoritative world");
        Require(persistence.Save(session_->Runtime(), after) && baseline == after, "multi-country queries changed saved state");
        Require(static_cast<bool>(persistence.Load(session_->Runtime(), baseline)), "multi-country reload failed");
        for (const auto& tag : tags)
        {
            const auto country = inspector.Country(tag);
            publisher_.Publish(session_->Runtime().Query(), session_->Catalog(),
                {{"player", {kernel::QuerySubjectKind::Entity, country.value}}}, frontend_.data, Policy());
            std::map<std::string, kernel::MechanismValue> restored;
            for (const auto& [name, result] : publisher_.Results())
                if (result && result.items.size() == 1) restored.emplace(name, result.items.front().value);
            Require(restored == readings.at(tag), "country query results changed after reload: " + tag);
        }
        frontend_.data = originalData;
        Publish();
        RebuildPanels();
        frontend_.Layout();
        if (!economyFailures.empty())
            throw std::runtime_error(std::to_string(economyFailures.size()) + " country economy checks failed; first: " + economyFailures.front());
        std::cout << "PLAYER_TOPBAR_MULTICOUNTRY_CHECK subjects=" << subjects.size()
            << " integrity=pass reload=pass incomplete_countries=" << incomplete << std::endl;
        VerifyPoliticalInitialization(tags);
    }
    void VerifyDiplomacyVictory(const std::vector<std::string>& tags)
    {
        panel_.Close();
        CancelEventWindowMove();
        RebuildEvent();
        apps::NativeWorldInspector inspector(*session_);
        apps::DiplomacyVictoryCheck expected(inspector);
        const auto revision = session_->World().Revision();
        Require(expected.total > 0, "the real bookmark has no victory points to test");
        const auto clock = apps::NativeWorldClockBinding();
        const auto* origin = inspector.Field(clock.entity, "dillen.world.clock", clock.originUnitsField);
        const auto* originTick = inspector.Field(clock.entity, "dillen.world.clock", clock.originTickField);
        Require(origin && originTick && std::get<std::int64_t>(originTick->data) >= 0
            && static_cast<std::uint64_t>(std::get<std::int64_t>(originTick->data)) == session_->World().Tick(), "expected a paused opening bookmark");
        ClickNativeWidget("topbarbutton_diplo");
        Require(decisions_.IsOpen(), "diplomacy did not open from the top bar");
        const auto rebuild = [&] { RebuildPanels(); frontend_.Layout(); };
        const auto find = [&](const char* name, std::optional<std::uint64_t> row = {}) -> std::optional<gui::GuiResolvedWidget> {
            for (const auto& widget : frontend_.Widgets())
                if (widget.visible && widget.definition && widget.definition->name == name && (!row || widget.listItemId == *row))
                    return widget;
            return {};
        };
        const auto asset = std::find_if(session_->PresentationAssets().begin(), session_->PresentationAssets().end(), [](const auto& entry) {
            return entry.canonicalName == "dillen.presentation.player_decisions.panel";
        });
        Require(asset != session_->PresentationAssets().end(), "missing native diplomacy panel");
        std::istringstream groups(asset->properties.at("faction_filters"));
        std::string faction;
        std::uint64_t group = 0;
        rebuild();
        while (groups >> faction)
        {
            const auto bar = find("victory_progress", ++group);
            Require(bar.has_value(), "missing native faction VP bar: " + faction);
            apps::DiplomacyVictoryCheck::VerifyBar(frontend_.Interpreter(), *bar, "faction_progress", expected.factions[faction] / expected.total);
            const auto tip = frontend_.listTooltip(*bar);
            Require(tip && !tip->empty() && tip->find('$') == std::string::npos, "unresolved original faction VP tooltip");
            std::cout << "PLAYER_FACTION_VP " << faction << " controlled=" << expected.factions[faction] << " world=" << expected.total << std::endl;
        }
        Require(group != 0, "no faction bars tested");
        bool captured = false;
        for (const auto& tag : tags)
        {
            const auto country = inspector.Country(tag);
            Require(static_cast<bool>(country), "unknown VP test country: " + tag);
            ClickNativeWidget("all_button");
            rebuild();
            const auto list = find("country_listbox");
            Require(list.has_value(), "no native diplomacy country list");
            for (std::size_t attempt = 0;; ++attempt)
            {
                const auto row = find("country_button", country.value);
                if (row && (!row->hasClipRect || (row->rect.y + row->rect.height / 2 >= row->clipRect.y
                    && row->rect.y + row->rect.height / 2 < row->clipRect.y + row->clipRect.height))) break;
                Require(attempt < diplomacy_.CountryCount() && diplomacy_.Scroll(list->rect.x + list->rect.width / 2, list->rect.y + list->rect.height / 2, -2),
                    "could not scroll to " + tag + " in the original list");
                rebuild();
            }
            ClickNativeWidget("country_button", country.value, "country_listbox");
            rebuild();
            Require(diplomacy_.Selected() == country, "clicked the wrong diplomacy row");
            dillen::tests::CheckDiplomacyActionRows(passage_, offers_, player_, country, std::get<std::int64_t>(origin->data));
            const auto& score = expected.countries[country];
            const auto bar = find("surrender_progress");
            Require(bar.has_value() == (score.owned > 0 && score.unresolved == 0), "incorrect VP bar availability: " + tag);
            if (bar) apps::DiplomacyVictoryCheck::VerifyBar(frontend_.Interpreter(), *bar, "surrender_progress", score.held / score.owned);
            const auto standing = apps::DiplomacyVictoryCheck::Standing(inspector, country, player_);
            const auto relation = find("label_relation_value");
            Require(relation.has_value() == standing.has_value() && (!standing || decisions_.ViewData().ResolveText("dip.current_relation") == std::to_string(*standing)),
                "wrong known/unknown directed standing from " + tag + " to player");
            if (!captured || (bar && score.held > 0 && score.held < score.owned)) { Draw("diplomacy-vp-" + loadingDate_ + "-" + tag); captured = true; }
            std::vector<apps::DiplomacyList::Row> menu;
            apps::AppendPassageRows(menu, passage_);
            AppendOffers(menu, country, session_->Runtime().Query().Stamp().publication);
            Require(offerDeclaration_ && offerIssue_.empty(), "diplomacy data binding: " + offerIssue_);
            std::ostringstream kinds;
            for (const auto& item : menu)
            {
                const auto kind = item.data.ResolveText("dip.kind");
                if (kind == "revoke_access")
                    Require(item.data.ResolveText("dip.action") == Localize("REVOKEMILACCTITLE"), "incorrect revoke title");
                else
                {
                    const auto titleKey = offerDeclaration_->properties.at(kind + "_title");
                    Require(item.data.ResolveText("dip.action") == presentation::ExpandLocalisationNewlines(Localize(titleKey)), "non-native action title: " + kind);
                }
                kinds << ' ' << kind << '=' << item.data.ResolveBool("dip.enabled");
            }
            std::cout << "PLAYER_COUNTRY_VP " << tag << " held=" << score.held << " owned=" << score.owned
                << " unknown_control=" << score.unresolved << " relation_to_player=" << (standing ? std::to_string(*standing) : "unknown")
                << " diplomacy_rows=" << menu.size() << " availability:" << kinds.str() << std::endl;
        }
        ClickNativeWidget("close_button");
        Require(!decisions_.IsOpen() && session_->World().Revision() == revision, "browsing VP bars mutated the world");
        std::cout << "PLAYER_DIPLOMACY_VP_CHECK subjects=" << tags.size() << " factions=" << group << " textures=pass" << std::endl;
        VerifyTradeDialog(tags);
        apps::CheckTechnologySharingWindow(frontend_, session_->Runtime(), Policy());
        RebuildEvent(); frontend_.Layout();
        std::cout << "PLAYER_DIPLOMACY_SHARING original_window=pass theory_selection=pass" << std::endl;
        VerifyProductionLicence(tags);
    }

    void VerifyProductionLicence(const std::vector<std::string>& tags)
    {
        auto& runtime = session_->Runtime();
        apps::NativeWorldInspector inspector(*session_);
        for (const auto& sellerTag : tags)
        {
            const auto seller = inspector.Country(sellerTag);
            if (!seller || seller == player_ || !apps::LicenceOrders::CanOpen(*session_, player_, seller)) continue;
            apps::LicenceCatalogue catalogue;
            catalogue.Refresh(frontend_, *session_, player_, seller);
            if (!catalogue.cash || *catalogue.cash < 4 || !catalogue.men || !std::any_of(catalogue.rows.begin(), catalogue.rows.end(),
                    [&](const auto& row){ return row.manpower && *row.manpower > 0 && *row.manpower <= *catalogue.men / 4 && !row.model.empty(); })) continue;
            persistence::RuntimePersistenceService storage;
            std::vector<std::uint8_t> before;
            Require(static_cast<bool>(storage.Save(runtime, before)), "cannot checkpoint native production licence");
            for (bool accept : {false, true})
            {
                apps::CheckLicenceSettlement(frontend_, *session_, player_, seller, accept);
                Require(static_cast<bool>(storage.Load(runtime, before)), "cannot restore native production licence checkpoint");
            }
            ResetDecisionContext(); RebuildEvent(); frontend_.Layout();
            std::cout << "PLAYER_DIPLOMACY_LICENCE seller=" << sellerTag << " designs=1 serial=2 parallel=2 accepted=1 rejected=1 restore=pass" << std::endl;
            return;
        }
        std::cout << "PLAYER_DIPLOMACY_LICENCE targets=" << tags.size() << " affordable_2x2=0 settlement=not_exercised" << std::endl;
    }

    void VerifyTradeDialog(std::vector<std::string> tags)
    {
        const auto& policy = Policy();
        auto& runtime = session_->Runtime();
        apps::NativeWorldInspector inspector(*session_);
        const auto layout = [&] { RebuildPanels(); frontend_.Layout(); };
        OpenDecisions();
        layout();
        tags.insert(tags.end(), {"CYN","CGX","CSX","CHC","TIB","NEP","MON","MAN"});
        std::set<kernel::EntityId> seen;
        for (const auto& tag : tags)
        {
            const auto country = inspector.Country(tag);
            if (!country || country == player_ || !seen.insert(country).second) continue;
            gui::GuiActionEvent selection;
            selection.action = "diplomacy.country"; selection.sourceListName = "country_listbox";
            selection.itemId = country.value; selection.hasItemId = true;
            Handle(selection);
            layout();
            const auto eligible = std::find_if(offers_.Rows().begin(), offers_.Rows().end(),
                [](const auto& row) { return row.kind == "trade" && row.action == apps::DiplomacyOffers::Action::Request && row.enabled; });
            if (diplomacy_.Selected() != country || eligible == offers_.Rows().end()) continue;
            persistence::RuntimePersistenceService storage;
            std::vector<std::uint8_t> saved;
            Require(static_cast<bool>(storage.Save(runtime, saved)), "cannot checkpoint the trade interaction");
            Require(ClickDiplomaticActionRow(eligible->id) && offerPreview_ && offerPreview_->tradeDraft, "original TradeDiplomacyDialog did not open");
            const auto reading = offers_.ReadTrade(runtime, policy);
            Require(reading && std::all_of(reading->places.begin(), reading->places.end(), [](int place) { return place == 500; })
                && !reading->canSend, "invalid or funded empty draft");
            const auto clickAction = [&](const std::string& action) {
                frontend_.Layout();
                for (const auto& widget : frontend_.Widgets())
                {
                    if (!widget.visible || !widget.enabled || !widget.definition || widget.definition->actions.onClick != action) continue;
                    const int x = widget.rect.x + widget.rect.width / 2, y = widget.rect.y + widget.rect.height / 2;
                    frontend_.Press(x,y); frontend_.Release(x,y); return;
                }
                throw std::runtime_error("original trade control not available: " + action);
            };
            bool sent = false;
            for (std::size_t index = 0; index < reading->places.size() && !sent; ++index)
                for (const auto op : {"buy","sell"})
                {
                    const auto key = std::string(apps::DiplomacyOffers::TradeGoods[index]);
                    clickAction("diplomacy.trade." + std::string(op) + "." + key);
                    const auto change = offers_.ReadTrade(runtime, policy);
                    Require(change && change->places[index] == (std::string_view(op) == "buy" ? 501 : 499), "original trade slider did not change the authoritative draft: " + key);
                    if (change->canSend)
                    {
                        Draw("diplomacy-native-trade");
                        clickAction("diplomacy.trade.send");
                        Require(!offerPreview_ && !offers_.ExistingTradeDraft(runtime), "send did not seal the trade draft");
                        sent = true; break;
                    }
                    clickAction("diplomacy.trade.reset." + key);
                }
            bool settled = false, cancelled = false;
            if (sent)
            {
                apps::DiplomacyOffers inbox;
                std::string message;
                Require(inbox.Open(*offerDeclaration_, localisation_, runtime, country, player_, policy, message), "trade inbox: " + message);
                const auto row = std::find_if(inbox.Pending().begin(), inbox.Pending().end(), [&](const auto& item) {
                    return item.kind == "trade" && item.sender == player_ && item.recipient == country && item.canReply;
                });
                Require(row != inbox.Pending().end(), "trade has no bilateral receipt");
                const auto* accept = inbox.FindRow(row->accept);
                Require(accept != nullptr, "trade receipt lacks its own answer");
                const bool canTrade = accept->enabled;
                Require(inbox.Execute(canTrade ? row->accept : row->reject, runtime, country, player_, policy, message), "trade receipt could not settle: " + message);
                settled = canTrade;
                layout();
                if (settled)
                {
                    const auto cancel = std::find_if(offers_.Rows().begin(), offers_.Rows().end(), [](const auto& item) { return item.kind == "cancel_trade" && item.enabled; });
                    Require(cancel != offers_.Rows().end() && ClickDiplomaticActionRow(cancel->id) && offerPreview_, "accepted route lacks its original cancel control");
                    ClickNativeWidget("AgreeButton");
                    Require(operation_.valid(), "cancel produced no route command");
                    message = operation_.get();
                    layout();
                    Require(std::none_of(offers_.Rows().begin(), offers_.Rows().end(), [](const auto& item) { return item.kind == "cancel_trade"; }), "route not cancelled: " + message);
                    cancelled = true;
                }
            }
            else clickAction("diplomacy.trade.cancel");
            Require(static_cast<bool>(storage.Load(runtime, saved)), "cannot restore trade checkpoint");
            ResetDecisionContext();
            layout();
            std::cout << "PLAYER_DIPLOMACY_TRADE country=" << tag << " sliders=pass sent=" << sent << " accepted=" << settled << " cancelled=" << cancelled << " restore=pass" << std::endl;
            return;
        }
        ClickNativeWidget("close_button");
        std::cout << "PLAYER_DIPLOMACY_TRADE targets=" << seen.size() << " eligible_land_cash=0 settlement=not_exercised" << std::endl;
    }

    void VerifyEconomyDay(const std::vector<std::string>& tags)
    {
        auto& runtime = session_->Runtime();
        const auto clock = apps::NativeWorldClockBinding();
        host::WorldClockReading opening, current;
        std::string error;
        Require(host::ReadWorldClock(runtime, clock, opening, error), error);
        apps::NativeWorldInspector inspector(*session_);
        const auto balance = [&](kernel::EntityId country, std::string_view name) {
            return name == "manpower" ? inspector.Member(inspector.Field(country, "dillen.country.stockpiles", "amounts"), "manpower")
                : inspector.Field(country, "dillen.country.sentiment", "dissent");
        };
        std::map<std::pair<std::string, std::string>, std::string> openingBalance;
        for (const auto& tag : tags)
            for (const auto* name : {"manpower", "dissent"})
                openingBalance.emplace(std::make_pair(tag, name), inspector.Text(balance(inspector.Country(tag), name)));
        const auto ticks = [&](const std::string& field) {
            const auto slot = session_->Catalog().ResolveStaticDefinitionFieldSlot(opening.calendar, field);
            const auto* value = slot ? session_->Catalog().FindStaticDefinitionValue(opening.calendar, *slot) : nullptr;
            const auto* integer = value ? std::get_if<std::int64_t>(&value->data) : nullptr;
            Require(integer && *integer > 0, "invalid calendar in economy day check: " + field);
            return static_cast<std::uint64_t>(*integer);
        };
        const auto remaining = ticks(clock.unitsPerDayField) - opening.date.unit;
        const auto perTick = ticks(clock.unitsPerTickField);
        const auto count = remaining / perTick + (remaining % perTick != 0);
        for (std::uint64_t index = 0; index < count; ++index)
        {
            std::uint64_t completed = 0;
            const auto advanced = host::AdvanceWorldClock(runtime, clock, 1, completed, error);
            Require(advanced && completed == 1, "daily economy clock: " + error);
            for (const auto& invocation : runtime.LastTickAlgorithms().invocations)
            {
                if (index + 1 == count && invocation.algorithm == kernel::StableAlgorithmId("dillen.world.daily_update"))
                    std::cout << "PLAYER_ECONOMY_DAY_BUDGET tick=" << runtime.Query().Tick()
                        << " instructions=" << invocation.budget.instructionsConsumed
                        << " elapsed_us=" << invocation.budget.elapsedMicroseconds << std::endl;
                if (invocation) continue;
                const auto* source = session_->AuthoringSourceMap().FindDocument(invocation.sourceSpan.begin.source);
                const auto failure = "tick=" + std::to_string(runtime.Query().Tick()) + " algorithm=" + std::to_string(invocation.algorithm.value)
                    + " at " + (source ? source->canonicalPath : "?") + ":" + std::to_string(invocation.sourceSpan.begin.line)
                    + " " + invocation.message;
                std::cout << "PLAYER_ALGORITHM_FAULT " << failure << std::endl;
                Require(invocation.algorithm != kernel::StableAlgorithmId("dillen.world.daily_update"), "daily economy: " + failure);
            }
        }
        Require(host::ReadWorldClock(runtime, clock, current, error) && current.date.day != opening.date.day, "did not cross the native day boundary");
        const auto originalData = frontend_.data;
        std::set<std::string> posted, changedBalances;
        const auto verify = [&]() {
            std::vector<std::string> rows;
            for (const auto& tag : tags)
            {
                const auto country = inspector.Country(tag);
                frontend_.data.Set("app.player", tag);
                frontend_.data.Set("app.player_name", Localize(tag));
                publisher_.Publish(runtime.Query(), session_->Catalog(), {{"player",{kernel::QuerySubjectKind::Entity,country.value}}}, frontend_.data, Policy());
                topbarReadings_.Publish(frontend_.data);
                auto row = apps::TopbarEconomyCheck::Validate(inspector, country, frontend_.data, tag);
                const auto* settlement = inspector.Field(country, "dillen.country.daily", "economy_settlement");
                for (const std::string name : {"manpower", "dissent"})
                {
                    const auto* actual = balance(country, name);
                    if (inspector.Text(inspector.Member(settlement, name + "_status")) == "applied")
                    {
                        posted.insert(tag);
                        const auto* applied = inspector.Member(settlement, name + "_posted");
                        Require(actual && applied && *actual == *applied, tag + ": day-end " + name + " differs from the settlement receipt");
                        if (inspector.Text(actual) != openingBalance.at({tag, name}))
                            changedBalances.insert(name);
                    }
                    row += " " + name + ".balance=" + openingBalance.at({tag, name}) + "->" + inspector.Text(actual);
                }
                rows.push_back(std::move(row));
            }
            return rows;
        };
        const auto rows = verify();
        for (const auto& row : rows) std::cout << "DAY " << row << std::endl;
        for (const auto& tag : tags)
        {
            const auto country = inspector.Country(tag);
            const auto daily = [&](const char* field) { return inspector.Field(country, "dillen.country.daily", field); };
            std::cout << "PLAYER_DAILY_SOURCES " << tag << " economy=" << inspector.Text(daily("economy_sources"))
                << " province_gaps=" << inspector.Text(inspector.Member(daily("economy_readings"), "manpower_province_gaps"))
                << " ceiling=" << inspector.Text(daily("manpower_ceiling"))
                << " base_ic_known=" << inspector.Text(daily("base_ic_known")) << std::endl;
        }
        persistence::RuntimePersistenceService persistence;
        std::vector<std::uint8_t> state;
        Require(changedBalances.size() == 2 && persistence.Save(runtime, state) && persistence.Load(runtime, state)
            && rows == verify(), "daily authoritative postings missing or changed on reload");
        frontend_.data = originalData;
        Publish();
        std::cout << "PLAYER_ECONOMY_DAY_CHECK subjects=" << tags.size() << " posted_countries=" << posted.size()
            << " changed_balances=" << changedBalances.size()
            << " tick=" << current.tick << " reload=pass" << std::endl;
    }
    void VerifyPoliticalInitialization(const std::vector<std::string>& tags)
    {
        apps::NativeWorldInspector inspector(*session_);
        using Value = kernel::MechanismValue;
        const auto component = kernel::StableComponentTypeId("dillen.country.political_leadership");
        const auto leadershipSlot = session_->Catalog().ResolveComponentFieldSlot(component, 1, "leadership");
        Require(leadershipSlot.has_value(), "political leadership field is missing");
        persistence::RuntimePersistenceService persistence;
        std::vector<std::uint8_t> baseline, restored;
        Require(static_cast<bool>(persistence.Save(session_->Runtime(), baseline)), "political baseline save failed");
        const auto integer = [&](const Value* object, const char* key) {
            const auto* value = inspector.Member(object, key);
            const auto* number = value ? std::get_if<std::int64_t>(&value->data) : nullptr;
            Require(number != nullptr, std::string("political receipt is missing Integer ") + key);
            return *number;
        };
        for (const auto& tag : tags)
        {
            const auto country = inspector.Country(tag);
            const auto* leadership = inspector.Field(country, "dillen.country.political_leadership", "leadership");
            const auto* provincesValue = inspector.Member(leadership, "provinces");
            const auto* provinces = provincesValue ? std::get_if<Value::List>(&provincesValue->data) : nullptr;
            Require(provinces != nullptr, "political province receipts are missing: " + tag);
            std::set<std::uint64_t> receipts;
            std::int64_t total = 0;
            for (const auto& receipt : *provinces)
            {
                const auto* referenceValue = inspector.Member(&receipt, "province");
                const auto* reference = referenceValue ? std::get_if<kernel::MechanismReference>(&referenceValue->data) : nullptr;
                Require(reference && reference->kind == kernel::MechanismReferenceKind::Entity
                    && receipts.insert(reference->value).second, "duplicate or invalid political receipt: " + tag);
                const kernel::EntityId province{reference->value};
                const auto* base = inspector.Member(inspector.Field(province, "dillen.map.base_values", "amounts"), "leadership");
                Require(inspector.Text(inspector.Member(&receipt, "base_present")) == (base ? "yes" : "no"),
                    "political receipt lost missing-source distinction: " + tag);
                for (const auto* source : {"static_sources", "event_sources"})
                {
                    const auto* expected = inspector.Field(province, "dillen.supply.province", source);
                    const auto* actual = inspector.Member(&receipt, source);
                    Require(expected && actual && *expected == *actual, "political receipt lost modifier sources: " + tag);
                }
                const auto contribution = integer(&receipt, "contribution_milli");
                Require(contribution >= 0, "negative political province contribution: " + tag);
                total += contribution;
            }
            const auto controlled = inspector.Related(country, "dillen.country.controls_region");
            Require(receipts.size() == controlled.size() && std::all_of(controlled.begin(), controlled.end(),
                [&](const auto province) { return receipts.count(province.value) != 0; }),
                "political receipts do not match controlled provinces: " + tag);
            Require(total == integer(leadership, "province_milli"), "political receipt sum differs from authority: " + tag);
            std::map<std::string, Value> before;
            for (const auto* field : {"allocation", "leadership", "missing", "projection", "growth"})
            {
                const auto* value = inspector.Field(country, "dillen.country.political_leadership", field);
                Require(value != nullptr, "political field is missing: " + tag + "/" + field);
                before.emplace(field, *value);
            }
            runtime::SemanticEffectArguments arguments;
            arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                kernel::StableEntityTypeId("dillen.country").value, country.value, {}};
            kernel::AlgorithmExecutionPolicy policy;
            policy.instructionBudget = 8000000;
            const auto result = session_->Runtime().ApplyContextProgram(
                kernel::StableContextProgramId("dillen.country.political_producers::initialize"),
                std::nullopt, arguments, session_->World().Tick(), policy);
            Require(static_cast<bool>(result), "political retry failed: " + tag + "/" + result.effects.message);
            const auto writes = std::count_if(result.effects.commands.begin(), result.effects.commands.end(), [&](const auto& command) {
                const auto* write = std::get_if<kernel::ComponentSetFieldCommand>(&command.payload);
                return write && write->owner == country && write->component == component && write->field == *leadershipSlot;
            });
            Require(writes < 64, "political receipts regressed to per-province accumulated writes: " + tag);
            for (const auto& [field, value] : before)
            {
                const auto* current = inspector.Field(country, "dillen.country.political_leadership", field);
                Require(current && *current == value, "political initialization is not idempotent: " + tag + "/" + field);
            }
            std::cout << "PLAYER_POLITICAL_INITIALIZATION " << tag << " provinces=" << receipts.size()
                << " leadership_writes=" << writes << " commands=" << result.effects.commands.size()
                << " instructions=" << result.budget.instructionsConsumed << " idempotence=pass sources=pass" << std::endl;
        }
        Require(static_cast<bool>(persistence.Load(session_->Runtime(), baseline)), "political reload failed");
        Require(persistence.Save(session_->Runtime(), restored) && restored == baseline, "political reload changed saved state");
        std::cout << "PLAYER_POLITICAL_INITIALIZATION_CHECK subjects=" << tags.size() << " reload=pass" << std::endl;
    }
    void VerifyTopbarInitialization()
    {
        apps::NativeWorldInspector inspector(*session_);
        std::vector<std::pair<kernel::EntityId, kernel::MechanismValue>> stocks;
        std::map<kernel::EntityId, std::map<std::string, kernel::MechanismValue>> receipts;
        std::size_t computedDiplomacy = 0, missingSpies = 0;
        std::map<std::string, std::size_t> computedProduction, positiveProduction;
        for (const auto country : inspector.Entities("dillen.country"))
        {
            const auto* amounts = inspector.Field(country, "dillen.country.stockpiles", "amounts");
            if (amounts) stocks.emplace_back(country, *amounts);
            const auto* supplies = inspector.Field(country, "dillen.country.startup_supplies", "receipt");
            const auto suppliesStatus = inspector.Text(inspector.Member(supplies, "status"));
            const auto* supplyBalance = inspector.Member(amounts, "supplies");
            if (suppliesStatus == "computed_country_startup_production" || suppliesStatus == "preserved_existing")
                receipts[country].emplace("supplies", *supplies);
            if (suppliesStatus == "computed_country_startup_production")
            {
                const auto* grossValue = inspector.Member(supplies, "gross_q15");
                const auto* gross = grossValue ? std::get_if<std::int64_t>(&grossValue->data) : nullptr;
                const auto* balance = supplyBalance ? std::get_if<double>(&supplyBalance->data) : nullptr;
                Require(gross && balance, "supplies initializer has invalid authority or Q15 receipt");
                const auto scaled = kernel::IntegerToInternal(*gross);
                Require(static_cast<bool>(scaled), "supplies gross exceeds fixed-point range");
                const auto product = kernel::FixedMultiply(scaled.scaled, kernel::IntegerToInternal(30).scaled);
                Require(static_cast<bool>(product), "supplies multiplier exceeds fixed-point range");
                const auto quotient = kernel::FixedDivide(product.scaled, kernel::IntegerToInternal(32768).scaled);
                double expected = 0.0;
                Require(quotient && kernel::InternalToStorage(quotient.scaled, expected) && expected == *balance,
                    "supplies inventory differs from its actual production receipt: " + inspector.Name(country));
                ++computedProduction["supplies"];
                if (*balance > 0) ++positiveProduction["supplies"];
            }
            else if (suppliesStatus.rfind("missing_", 0) == 0)
                Require(!supplyBalance, "supplies initializer fabricated unknown stock");
            for (const auto* resource : {"money", "fuel"})
            {
                const auto* receipt = inspector.Field(country, "dillen.country.startup_production", resource);
                const auto status = inspector.Text(inspector.Member(receipt, "status"));
                const auto* value = inspector.Member(amounts, resource);
                const auto* balance = value ? std::get_if<double>(&value->data) : nullptr;
                if (status == "computed_country_startup_production" || status == "preserved_existing")
                    receipts[country].emplace(resource, *receipt);
                if (status == "computed_country_startup_production")
                {
                    const auto* grossValue = inspector.Member(receipt, "gross_milli");
                    const auto* multiplierValue = inspector.Member(receipt, "multiplier");
                    const auto* gross = grossValue ? std::get_if<std::int64_t>(&grossValue->data) : nullptr;
                    const auto* multiplier = multiplierValue ? std::get_if<double>(&multiplierValue->data) : nullptr;
                    Require(balance && gross && multiplier,
                        "startup production receipt has invalid numeric types: " + inspector.Name(country) + "/" + resource);
                    const auto grossScaled = kernel::IntegerToInternal(*gross);
                    const auto multiplierScaled = kernel::DecimalToInternal(*multiplier);
                    Require(grossScaled && multiplierScaled, "startup production input cannot be represented");
                    const auto product = kernel::FixedMultiply(grossScaled.scaled, multiplierScaled.scaled);
                    Require(static_cast<bool>(product), "startup production product overflowed");
                    const auto expectedScaled = kernel::FixedDivide(product.scaled, kernel::IntegerToInternal(1000).scaled);
                    double expectedBalance = 0.0;
                    Require(expectedScaled && kernel::InternalToStorage(expectedScaled.scaled, expectedBalance)
                        && *balance == expectedBalance,
                        "startup production disagrees with fixed-point receipt: " + inspector.Name(country) + "/" + resource
                            + " balance=" + inspector.Text(value) + " receipt=" + inspector.Text(receipt));
                    ++computedProduction[resource];
                    if (*balance > 0) ++positiveProduction[resource];
                    const auto* inputCrude = inspector.Member(inspector.Member(receipt, "inputs"), "crude_oil");
                    if (inputCrude)
                        Require(inspector.Member(amounts, "crude_oil") && *inputCrude == *inspector.Member(amounts, "crude_oil"),
                            "startup refinery consumed crude while deriving initial fuel");
                }
                else if (status == "preserved_existing")
                    Require(value && inspector.Member(receipt, "amount") && *value == *inspector.Member(receipt, "amount"),
                        "startup production overwrote an existing inventory");
                else if (status.rfind("missing_", 0) == 0)
                    Require(!value, "startup production manufactured an unknown inventory");
            }
            const auto* initialization = inspector.Field(country, "dillen.country.political_pools", "initialization");
            const auto* diplomacy = inspector.Member(initialization, "diplo_influence");
            if (inspector.Text(inspector.Member(diplomacy, "status")) == "computed_base_ic")
            {
                const auto* baseValue = inspector.Field(country, "dillen.country.daily", "base_ic");
                const auto* balanceValue = inspector.Member(amounts, "diplo_influence");
                const auto* base = baseValue ? std::get_if<double>(&baseValue->data) : nullptr;
                const auto* balance = balanceValue ? std::get_if<double>(&balanceValue->data) : nullptr;
                Require(base && balance && *balance == std::floor(*base / 5.0),
                    "startup diplomacy disagrees with authoritative base IC: " + inspector.Name(country));
                ++computedDiplomacy;
            }
            if (inspector.Text(inspector.Member(inspector.Member(initialization, "spies"), "status"))
                == "missing_startup_spy_inputs")
            {
                Require(!inspector.Member(amounts, "spies"), "unknown spies were fabricated as zero");
                ++missingSpies;
            }
        }
        Require(computedDiplomacy > 0, "political initializer did not exercise real diplomacy initialization");
        Require(computedProduction["money"] > 0 && computedProduction["fuel"] > 0,
            "startup production did not exercise real initialization branches");
        persistence::RuntimePersistenceService persistence;
        std::vector<std::uint8_t> before, after;
        Require(static_cast<bool>(persistence.Save(session_->Runtime(), before)), "topbar baseline save failed");
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.world.state").value, apps::NativeWorldClockBinding().entity.value, {}};
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 20000000;
        for (const auto* program : {"dillen.country.political_pools::initialize", "dillen.country.startup_production::initialize"})
        {
            const auto result = session_->Runtime().ApplyContextProgram(kernel::StableContextProgramId(program),
                std::nullopt, arguments, session_->World().Tick(), policy);
            Require(static_cast<bool>(result), std::string(program) + ": "
                + (result.effects.message.empty() ? result.precondition.message : result.effects.message));
        }
        for (const auto& entry : stocks)
        {
            const auto* current = inspector.Field(entry.first, "dillen.country.stockpiles", "amounts");
            Require(current && *current == entry.second, "initializer retry reset a country inventory");
        }
        for (const auto& [country, resources] : receipts)
            for (const auto& [resource, receipt] : resources)
            {
                const auto* current = resource == "supplies"
                    ? inspector.Field(country, "dillen.country.startup_supplies", "receipt")
                    : inspector.Field(country, "dillen.country.startup_production", resource);
                Require(current && *current == receipt, "initializer retry replaced the initial source: "
                    + inspector.Name(country) + "/" + resource);
            }
        Require(static_cast<bool>(persistence.Load(session_->Runtime(), before)), "topbar baseline reload failed");
        Require(static_cast<bool>(persistence.Save(session_->Runtime(), after)) && before == after,
            "topbar inventory reload changed authoritative state");
        Publish();
        std::cout << "PLAYER_TOPBAR_INITIALIZATION_CHECK passed: diplomacy=" << computedDiplomacy
            << " explicit_missing_spies=" << missingSpies
            << " money=" << computedProduction["money"] << " positive_money=" << positiveProduction["money"]
            << " fuel=" << computedProduction["fuel"] << " positive_fuel=" << positiveProduction["fuel"]
            << " supplies=" << computedProduction["supplies"] << " positive_supplies=" << positiveProduction["supplies"]
            << " initializer_idempotence=pass reload=pass" << std::endl;
    }
    void VerifyPresentation()
    {
        int originalWidth = 0, originalHeight = 0;
        SDL_GetWindowSize(window_, &originalWidth, &originalHeight);
        for (const auto& size : {std::pair{1280, 900}, std::pair{1600, 720}})
        {
            Require(SDL_SetWindowSize(window_, size.first, size.second) && SDL_SyncWindow(window_), SDL_GetError());
            Draw();
            const auto& viewport = frontend_.Viewport();
            int pixelWidth = 0, pixelHeight = 0;
            SDL_GetWindowSizeInPixels(window_, &pixelWidth, &pixelHeight);
            Require(std::abs(viewport.scale - std::min(pixelWidth / 1600.0, pixelHeight / 900.0)) < 1e-9,
                "native UI did not choose one scale for both axes");
            Require(std::abs(viewport.Logical(viewport.Pixel(400)) - 400) <= 1, "resized UI hit coordinates do not round-trip");
            const auto candidate = std::find_if(frontend_.Widgets().begin(), frontend_.Widgets().end(), [](const auto& widget) {
                return widget.visible && widget.definition && widget.definition->name == "single_player_button";
            });
            Require(candidate != frontend_.Widgets().end(), "resizing lost the native menu widget");
            int actualWidth = 0, actualHeight = 0;
            SDL_GetWindowSize(window_, &actualWidth, &actualHeight);
            const auto inputViewport = apps::PlayerUiViewport::Fit(actualWidth, actualHeight);
            const int centerX = candidate->rect.x + candidate->rect.width / 2;
            const int centerY = candidate->rect.y + candidate->rect.height / 2;
            SDL_Event move{};
            move.type = SDL_EVENT_MOUSE_MOTION;
            move.motion.x = static_cast<float>(inputViewport.Pixel(centerX));
            move.motion.y = static_cast<float>(inputViewport.Pixel(centerY));
            Event(move);
            Require(frontend_.Input().hovered && frontend_.Input().hoveredSnapshot.definition == candidate->definition,
                "uniformly scaled native UI lost its pointer hit area");
        }
        Require(SDL_SetWindowSize(window_, originalWidth, originalHeight) && SDL_SyncWindow(window_), SDL_GetError());
        Draw();
        frontend_.ResetInput();
        std::cout << "PLAYER_UI_SCALE passed: tall/wide window resize, one scale for both axes, inverse hit coordinates" << std::endl;
        apps::MapLabelFade fade;
        Require(fade.Update(false, 0, 1500) == 0.0 && fade.Update(true, 100, 1500) == 0.0,
            "map label fade must not pop at a visibility threshold");
        Require(std::abs(fade.Update(true, 850, 1500) - 0.5) < 1e-9, "map label fade must use elapsed time");
        Require(std::abs(fade.Update(false, 850, 1500) - 0.5) < 1e-9, "map label fade reversal must remain continuous");
        Require(fade.Update(false, 1600, 1500) == 0.0, "map label fade-out must complete");
        const auto* mapFont = frontend_.Interpreter().FindBitmapFont("tahoma_60");
        Require(mapFont && mapFont->fontName == "Arial45chi", "native province name font must come from core.gfx");
        const auto labelAsset = std::find_if(assets_.begin(), assets_.end(), [](const auto& asset) { return asset.kind == "map_text_layer"; });
        Require(labelAsset != assets_.end() && labelAsset->properties.at("font_style") == "tahoma_60"
            && labelAsset->properties.at("visibility") == "distance_band" && labelAsset->content.size() == 1,
            "province names require the declared single near-limit visibility band");
        Require(std::any_of(labelAsset->content.front().children.begin(), labelAsset->content.front().children.end(),
            [](const auto& field) { return field.key == "font_pixels" && field.value == "24"; }),
            "province names must use the enlarged 24-pixel content declaration");
        const auto verify = [&](std::string_view widgetName) {
            frontend_.Layout();
            const auto& widgets = frontend_.Widgets();
            Require(std::any_of(widgets.begin(), widgets.end(), [&](const auto& widget) {
                return widget.visible && widget.definition && widget.definition->name == widgetName;
            }), "native player widget not visible: " + std::string(widgetName));
            Draw();
        };
        Require(frontend_.Interpreter().FindWindow("DillenStart") == nullptr
            && frontend_.Interpreter().FindWindow("DillenStatus") == nullptr
            && frontend_.Interpreter().FindWindow("DillenDecisions") == nullptr,
            "custom replacement frontend must not be mounted");
        frontend_.data.Set("app.menu", true);
        frontend_.data.Set("app.world", false);
        verify("single_player_button");
        const auto initialDate = startSelection_.Date(), initialPlayer = startSelection_.Player();
        ClickNativeWidget("single_player_button");
        verify("bookmarks_list");
        verify("selected_nation_label");
        verify("play_button");
        Require(frontend_.data.ResolveBool("app.start_page") && !Busy() && !session_, "menu check must not construct a world");
        Require(frontend_.Interpreter().FindSprite("GFX_thinshield")
            && frontend_.Interpreter().FindWindow("bookmark_entry"), "native lobby resources missing");
        const auto bookmarkCount = startSelection_.Bookmarks().size();
        Require(bookmarkCount > 0, "native bookmarks missing");
        VerifyBookmarkLayout();
        const auto selectedBookmark = bookmarkCount > 1 ? std::uint64_t{2} : std::uint64_t{1};
        ClickNativeWidget("bookmark", selectedBookmark);
        Require(frontend_.data.ResolveText("input.date") == startSelection_.Bookmarks()[selectedBookmark - 1].date,
            "bookmark date must come from native content");
        const auto selectedCountry = startSelection_.Bookmark().countries.size() > 1 ? std::uint64_t{2} : std::uint64_t{1};
        ClickNativeWidget("shield", selectedCountry);
        Require(frontend_.data.ResolveText("input.player") == startSelection_.Bookmark().countries[selectedCountry - 1],
            "native flag selection did not publish the selected tag");
        std::set<std::string> countryTitles;
        for (const auto& tag : startSelection_.Bookmark().countries)
        {
            if (!countryTitles.insert(tag).second) continue;
            startSelection_.SelectCountry(tag);
            PublishStartSelection();
            verify("selected_nation_label");
            const auto title = frontend_.data.ResolveText("start.country_title");
            Require(title == Localize(tag) && title != tag,
                "country selection title must contain only its native localized name: " + tag);
            const auto& widgets = frontend_.Widgets();
            const auto label = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
                return widget.visible && widget.definition && widget.definition->name == "selected_nation_label";
            });
            Require(label != widgets.end() && label->definition->font == "Arial16"
                && label->definition->textSource == "start.country_title",
                "country title must retain the native GUI font and binding");
            std::cout << "PLAYER_COUNTRY_TITLE " << tag << " name=" << title << std::endl;
        }
        Require(countryTitles.size() >= 7, "country title acceptance requires at least seven native countries");
        Require(!frontend_.data.ResolveBool("start.ready"), "Play must reject a missing preview");
        ClickNativeWidget("back_button");
        verify("single_player_button");
        startSelection_.Load(assets_, "Dillen-Game", initialDate, initialPlayer);
        PublishStartSelection();
        std::cout << "PLAYER_LOBBY_CHECK passed: native bookmarks/flag GUI actions, disabled unimplemented options, CLI/content defaults retained" << std::endl;
        frontend_.data.Set("app.world", true);
        frontend_.data.Set("app.menu", false);
        frontend_.data.Set("decisions.open", true);
        gui::GuiWindowRuntime diplomacy;
        Require(diplomacy.Bind(frontend_.Interpreter(), "country_diplomacy"), "native diplomacy layout missing");
        frontend_.extraWidgets = diplomacy.ResolveLayout(frontend_.Context(frontend_.data));
        frontend_.extraText = diplomacy.BuildTextCommands(frontend_.Context(frontend_.data));
        verify("decisions_listbox");
        frontend_.extraWidgets.clear();
        frontend_.extraText.clear();
        frontend_.data.Set("decisions.open", false);
        frontend_.data.Set("app.menu", true);
        verify("menu_save_button");
        frontend_.data.Set("app.save_page", true);
        verify("game_name");
        frontend_.data.Set("app.overwrite", true);
        frontend_.data.Set("app.confirm_description", "Overwrite player.dsave?");
        verify("AgreeButton");
        frontend_.data.Set("app.overwrite", false);
        frontend_.data.Set("app.console", true);
        PublishConsole();
        verify("console_edit");
        verify("console_text");
        frontend_.data.Set("app.console", false);
        frontend_.data.Set("app.save_page", false);
        frontend_.data.Set("app.world", false);
        RefreshFlags();
        frontend_.Layout();
    }

private:
    void VerifyBookmarkLayout()
    {
        const auto find = [&](std::string_view name, std::uint64_t item = 0) {
            const auto& widgets = frontend_.Widgets();
            const auto found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
                return widget.visible && widget.definition && widget.definition->name == name
                    && (!item || widget.listItemId == item);
            });
            Require(found != widgets.end(), "native bookmark layout missing: " + std::string(name));
            return *found;
        };
        const auto list = find("bookmarks_list");
        const auto* entry = frontend_.Interpreter().FindWindow("bookmark_entry");
        Require(entry != nullptr, "native bookmark entry missing");
        const int border = list.definition->textBorderX;
        const int spacing = list.definition->spacing;
        for (std::size_t index = 0; index < startSelection_.Bookmarks().size(); ++index)
        {
            const auto bookmark = find("bookmark", index + 1);
            const auto title = find("title", index + 1);
            const auto date = find("date", index + 1);
            const int originX = list.rect.x + border;
            const int originY = list.rect.y + border + spacing + static_cast<int>(index) * (entry->rect.height + spacing);
            Require(bookmark.rect.x == originX + bookmark.definition->rect.x
                && bookmark.rect.y == originY + bookmark.definition->rect.y,
                "bookmark rows must apply native uniform border and leading spacing");
            Require(bookmark.rect.x >= bookmark.clipRect.x && bookmark.rect.y >= bookmark.clipRect.y
                && bookmark.rect.x + bookmark.rect.width <= bookmark.clipRect.x + bookmark.clipRect.width
                && bookmark.rect.y + bookmark.rect.height <= bookmark.clipRect.y + bookmark.clipRect.height,
                "native bookmark background is cropped by its list container");
            Require(title.rect.x == originX + title.definition->rect.x
                && title.rect.y == originY + title.definition->rect.y
                && date.rect.x == originX + date.definition->rect.x
                && date.rect.y == originY + date.definition->rect.y,
                "bookmark text must follow temp_frontend.gui positions");
            Require(title.definition->font == "impact_small" && date.definition->font == "Arial12",
                "bookmark text must retain native fonts");
        }
        const auto first = find("bookmark", 1);
        const auto tab = find("savedgame_tab");
        Require(first.rect.y >= tab.rect.y + tab.rect.height, "bookmark list overlaps the native tabs");
        const int horizontal = first.rect.x + first.rect.width - 2;
        const int vertical = first.rect.y + first.rect.height / 2;
        frontend_.Press(horizontal, vertical);
        frontend_.Layout();
        Require(find("bookmark", 1).definition == first.definition,
            "bookmark definition must remain alive between pointer press and release");
        frontend_.Release(horizontal, vertical);
        Require(startSelection_.Bookmark().source == startSelection_.Bookmarks().front().source,
            "bookmark right edge must remain clickable after a frame rebuild");
        std::cout << "PLAYER_BOOKMARK_LAYOUT passed: native border/leading spacing, complete backgrounds, text/fonts and cross-frame right-edge click" << std::endl;
    }

    struct Loaded {
        host::StandaloneSession::Prepared prepared;
        std::vector<std::string> notes;
        std::unique_ptr<host::StandaloneSession> session;
        std::unique_ptr<apps::NativeMapView> map;
        kernel::EntityId player;
        bool preview = false;
        std::string date;
    };
    void ClickNativeWidget(const std::string& name, std::optional<std::uint64_t> item = {}, std::string_view list = {})
    {
        frontend_.Layout();
        const auto& widgets = frontend_.Widgets();
        const auto found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
            return widget.visible && widget.enabled && widget.definition && widget.definition->name == name
                && (!item || widget.listItemId == *item) && (list.empty() || widget.listName == list);
        });
        Require(found != widgets.end(), "native GUI action not available: " + name);
        const int horizontal = found->rect.x + found->rect.width / 2;
        const int vertical = found->rect.y + found->rect.height / 2;
        frontend_.Press(horizontal, vertical);
        frontend_.Release(horizontal, vertical);
        frontend_.Layout();
    }
    void PublishStartSelection()
    {
        startSelection_.Publish(frontend_.data, [this](auto key) { return Localize(key); });
        startCountryValid_ = false;
        frontend_.data.Set("start.head_of_state", "[任职展示未接线]");
        if (PreviewReady() && previewDate_ == startSelection_.Date())
        {
            apps::NativeWorldInspector inspector(*session_);
            const auto country = inspector.Country(startSelection_.Player());
            const auto* value = inspector.Field(country, "dillen.country.lifecycle", "active");
            const auto* active = value ? std::get_if<bool>(&value->data) : nullptr;
            startCountryValid_ = country && active && *active;
            frontend_.data.Set("start.country_status", !country ? "[该日期世界没有此国家实体]"
                : !active ? "[缺少国家活跃状态]" : !*active ? "[非活跃国家，不可开始]"
                : "领土 " + std::to_string(inspector.Related(country, "dillen.country.owns_region").size())
                    + " / 控制 " + std::to_string(inspector.Related(country, "dillen.country.controls_region").size()));
            frontend_.data.Set("start.status", "时间静止；选择国旗或地图所有者，Play 开始。");
        }
        else
        {
            frontend_.data.Set("start.country_status", "[等待指定日期权威预览]");
            frontend_.data.Set("start.status", "选择书签建立预览。未接：场景/CGM/存档浏览/胜利条件。");
        }
        frontend_.data.Set("start.ready", startCountryValid_ && !Busy());
    }
    void BeginStartPreview()
    {
        Require(!operation_.valid() && !warmingMenu_, "world operation in progress");
        Require(!session_ || preview_, "returning an active game to country selection is not implemented");
        frontend_.data.Set("app.menu", false);
        frontend_.data.Set("app.start_page", true);
        paused_ = true;
        PublishStartSelection();
        if (loading_.valid()) return;
        if (!presentationOnly_ && (!PreviewReady() || previewDate_ != startSelection_.Date()))
            Start(startSelection_.Date(), startSelection_.Player(), true);
    }
    void ConfirmStart()
    {
        Require(PreviewReady() && previewDate_ == startSelection_.Date(), "selected date preview is not ready");
        PublishStartSelection();
        Require(startCountryValid_, "selected country is missing or inactive in this world");
        const auto selected = apps::NativeWorldInspector(*session_).Country(startSelection_.Player());
        if (session_->HasDeferredInitialization())
        {
            confirmingPlayer_ = selected;
            operation_ = std::async(std::launch::async, [this, selected]() -> std::string {
                host::StandaloneSessionReport report;
                if (!session_->FinishInitialization(report))
                {
                    std::string message = report.message;
                    for (const auto& diagnostic : report.diagnostics) message += "\n" + diagnostic;
                    throw std::runtime_error(message);
                }
                const auto initialized = apps::InitializeNativePlayer(*session_, selected);
                Require(static_cast<bool>(initialized), initialized.effects.message);
                return "开局初始化完成，沿用选国世界。";
            });
            return;
        }
        const auto initialized = apps::InitializeNativePlayer(*session_, selected);
        Require(static_cast<bool>(initialized), initialized.effects.message);
        FinishPlayerSelection(selected);
        Publish();
        RefreshFlags();
        Status("已确认玩家国家；沿用预览世界，不重建、不推进时间。");
    }
    void FinishPlayerSelection(kernel::EntityId selected)
    {
        player_ = selected;
        preview_ = false;
        prepared_.reset();
        frontend_.data.Set("app.start_page", false);
        frontend_.data.Set("app.menu", false);
        frontend_.maskedSprites.clear();
    }
    void SelectStartProvince(kernel::EntityId province)
    {
        Require(PreviewReady(), "country selection requires a ready preview world");
        apps::NativeWorldInspector inspector(*session_);
        const auto owners = inspector.Related(province, "dillen.country.owns_region", true);
        if (owners.size() != 1)
        {
            Status("该地块没有唯一国家所有者，未改变待选国家。");
            return;
        }
        startSelection_.SelectCountry(inspector.Text(inspector.Field(owners.front(), "dillen.country.identity", "source_tag")));
        PublishStartSelection();
        frontend_.ExtendText(frontend_.data.ResolveText("start.country_title"));
    }
    void AppendStartFlags()
    {
        auto& bindings = frontend_.maskedSprites;
        bindings.erase(std::remove_if(bindings.begin(), bindings.end(), [](const auto& binding) {
            return binding.widget.listName == "start.countries" || binding.widget.listName == "start.selected_country" || binding.widget.listName == "dip.offer.flags";
        }), bindings.end());
        for (const auto& flag : frontend_.StartFlagBindings())
        {
            const auto path = startSelection_.FlagPath(flag.tag);
            if (fs::is_regular_file(path)) frontend_.maskedSprites.push_back({flag.widget, path});
            else if (missingStartFlags_.insert(path).second) std::cout << "START_FLAG_GAP " << path.string() << std::endl;
        }
    }
    void CloseShell()
    {
        if (shellContext_) { SDL_GL_DestroyContext(shellContext_); shellContext_ = nullptr; }
        if (shell_) { SDL_DestroyWindow(shell_); shell_ = nullptr; }
    }
    void PublishConsole()
    {
        const auto history = console_.Output(30);
        if (history == frontend_.data.ResolveText("console.history")) return;
        frontend_.data.Set("console.history", history);
        gui::GuiListModel lines;
        std::istringstream input(history);
        std::string text;
        while (std::getline(input, text))
        {
            gui::GuiListItem line;
            line.id = lines.items.size() + 1;
            line.text = text;
            line.fields["text"] = text;
            lines.items.push_back(std::move(line));
        }
        const auto* previous = frontend_.data.FindList("console.lines");
        lines.revision = previous ? previous->revision + 1 : 1;
        frontend_.data.SetList("console.lines", std::move(lines));
    }
    void Status(const std::string& value)
    {
        frontend_.data.Set("app.status", value);
        console_.Print(value);
        PublishConsole();
        std::cout << value << std::endl;
    }
    std::string Localize(std::string_view key) const
    {
        const auto* value = localisation_.Find(key);
        return value && value->valid ? presentation::ExpandLocalisationNewlines(value->text) : std::string(key);
    }
    kernel::AlgorithmExecutionPolicy Policy() const { kernel::AlgorithmExecutionPolicy policy; policy.instructionBudget = 131072; return policy; }
    void RefreshFlags()
    {
        frontend_.data.Set("app.world", session_ != nullptr && !preview_);
        frontend_.data.Set("app.command", Ready());
        frontend_.data.Set("app.idle", !Busy());
        frontend_.data.Set("app.bookmarks", !warmingMenu_ && !operation_.valid() && (!session_ || preview_));
        frontend_.data.Set("app.playback", std::string(paused_ ? "已暂停" : "运行中") + " / " + std::to_string(speed_) + "×");
        frontend_.data.Set("app.pause_bg_frame", paused_ ? 1 : 2);
        frontend_.data.Set("app.speed_indicator_frame", paused_ ? 1 : speed_ + 1);
        frontend_.data.Set("app.overwrite", overwritePath_.has_value());
        frontend_.data.Set("app.confirm_title", Localize("MENU_BAR_SAVE_GAME"));
        frontend_.data.Set("app.confirm_description", overwritePath_ ? "Overwrite " + overwritePath_->string() + "?" : "");
        frontend_.data.Set("app.frontend_status", "Dillen");
        frontend_.data.Set("start.ready", PreviewReady() && startCountryValid_ && previewDate_ == startSelection_.Date());
        if (frontend_.data.ResolveBool("app.start_page") && Busy())
            frontend_.data.Set("start.status", "正在构建指定日期世界；预览不推进时间。");
    }
    void Publish()
    {
        if (!session_) return;
        // The map refreshes by publication: Bind already drew this snapshot,
        // and after a tick only the parts whose world stores changed rebuild.
        // A reload also publishes a newer snapshot, so nothing here needs
        // the forced path that discards the view.
        if (preview_)
        {
            PublishStartSelection();
            map_->Refresh(*session_);
            labels_.Refresh(*session_);
            return;
        }
        apps::NativeWorldInspector inspector(*session_);
        const auto* control = inspector.Field(player_, "dillen.country.control", "ai");
        if (!control || !std::holds_alternative<bool>(control->data) || std::get<bool>(control->data))
        {
            player_ = {};
            for (const auto country : inspector.Entities("dillen.country"))
            {
                const auto* ai = inspector.Field(country, "dillen.country.control", "ai");
                if (ai && std::holds_alternative<bool>(ai->data) && !std::get<bool>(ai->data))
                { Require(!player_, "save contains multiple player countries"); player_ = country; }
            }
            Require(static_cast<bool>(player_), "save has no explicit player country");
        }
        frontend_.data.Set("app.player", inspector.Text(inspector.Field(player_, "dillen.country.identity", "source_tag")));
        frontend_.data.Set("app.player_name", Localize(frontend_.data.ResolveText("app.player")));
        host::WorldClockReading clock;
        std::string message;
        Require(host::ReadWorldClock(session_->Runtime(), apps::NativeWorldClockBinding(), clock, message), message);
        frontend_.data.Set("app.date", std::to_string(clock.date.year) + "." + std::to_string(clock.date.month)
            + "." + std::to_string(clock.date.day) + " " + std::to_string(clock.date.unit) + ":00");
        publisher_.Publish(session_->Runtime().Query(), session_->Catalog(), {{"player", {kernel::QuerySubjectKind::Entity, player_.value}}}, frontend_.data, Policy());
        RefreshDecisionNotifications(player_);
        std::int64_t pendingChoices = 0;
        for (const auto& call : session_->Runtime().PendingContextCalls())
            if (call.dueTick <= session_->World().Tick() && call.arguments.subject
                && call.arguments.subject->kind == kernel::AlgorithmSemanticScopeSubjectKind::Entity
                && call.arguments.subject->id == player_.value) ++pendingChoices;
        frontend_.data.Set("player.pending_choices", pendingChoices);
        topbarReadings_.Publish(frontend_.data);
        map_->Refresh(*session_);
        labels_.Refresh(*session_);
        if (inspected_) frontend_.data.Set("app.inspection", inspector.Describe(inspected_));
        if (province_.IsOpen()) province_.Refresh(*session_, province_.Selection(), Policy());
        if (decisions_.IsOpen())
        {
            if (decisions_.Player() != player_) decisions_.Close();
            else Require(decisions_.Refresh(session_->Runtime(), Policy(), message), message);
        }
        if (panel_.Data().ResolveBool("event.open")) panel_.Refresh(session_->Runtime(), Policy());
    }
    void Step()
    {
        Require(Ready(), "world is not ready");
        operation_ = std::async(std::launch::async, [this]() {
            std::uint64_t completed = 0;
            std::string message;
            Require(host::AdvanceWorldClock(session_->Runtime(), apps::NativeWorldClockBinding(), 1, completed, message), message);
            return "权威时钟已推进 " + std::to_string(completed) + " 小时；面板与地图已刷新。";
        });
    }
    void Save(bool load, bool confirmed = false)
    {
        Require(Ready(), "请先建立同版本世界再存读档");
        const fs::path path(frontend_.data.ResolveText("input.save"));
        Require(!path.empty(), "存档路径为空");
        if (!load && fs::exists(path) && !confirmed)
        {
            overwritePath_ = path;
            Status("此存档已存在。请确认覆盖，或取消并更换存档路径。");
            return;
        }
        if (confirmed)
            Require(overwritePath_ && *overwritePath_ == path, "存档路径已改变，请重新确认覆盖");
        overwritePath_.reset();
        paused_ = true;
        panel_.Close();
        operation_ = std::async(std::launch::async, [this, path, load, confirmed]() {
            persistence::RuntimePersistenceService persistence;
            std::vector<std::uint8_t> bytes;
            if (load)
            {
                std::ifstream input(path, std::ios::binary);
                Require(static_cast<bool>(input), "无法读取存档: " + path.string());
                bytes.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
                const auto result = persistence.Load(session_->Runtime(), bytes);
                Require(static_cast<bool>(result), result.message);
            }
            else
            {
                const auto result = persistence.Save(session_->Runtime(), bytes);
                Require(static_cast<bool>(result), result.message);
                if (path.has_parent_path()) fs::create_directories(path.parent_path());
                auto temporary = path; temporary += ".pending";
                { std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
                    output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                    output.close(); Require(static_cast<bool>(output), "写入存档失败"); }
                if (fs::exists(path))
                {
                    Require(confirmed, "存档路径已被其他写入占用；未覆盖，请重新确认");
#ifdef _WIN32
                    Require(ReplaceFileW(path.c_str(), temporary.c_str(), nullptr, 0, nullptr, nullptr) != 0,
                        "原子替换存档失败；旧档保留，待写文件: " + temporary.string());
#else
                    fs::rename(temporary, path);
#endif
                }
                else fs::rename(temporary, path);
            }
            return std::string(load ? "已恢复权威存档: " : "已保存权威世界: ") + path.string();
        });
        loadingSave_ = load;
    }
    void Handle(const gui::GuiActionEvent& event)
    {
        if (offerPreview_)
        {
            if (offerPreview_->tradeDraft) HandleTradeDialog(event);
            else HandleOfferDialog(event);
            return;
        }
        if (ParameterDialogOpen())
        {
            if (Ready() && !Busy() && (event.phase == gui::GuiActionPhase::Click || licence_.IsOpen()))
            {
                std::string issue;
                auto& runtime = session_->Runtime();
                const auto before = runtime.Query().Stamp().publication;
                if (sharing_.IsOpen()) sharing_.Handle(event, runtime, player_, diplomacy_.Selected(), Policy(), issue);
                else if (licence_.IsOpen()) licence_.Handle(event, frontend_);
                else if (warChoice_.IsOpen()) warChoice_.Handle(event, frontend_);
                else if (receiptPreview_)
                {
                    if (event.action == "diplomacy.offer.agree" || event.action == "diplomacy.offer.decline")
                    {
                        if (diplomacy_.Selected() == receiptPreview_->sender)
                            apps::ParameterReceipts::Respond(*session_, player_, *receiptPreview_, event.action == "diplomacy.offer.agree");
                        CloseParameterDialogs();
                    }
                }
                else if (stopSharing_)
                {
                    if (event.action == "diplomacy.offer.agree")
                    {
                        apps::SharingDialog::ConfirmStop(runtime, *stopSharing_, player_, diplomacy_.Selected(), Policy(), issue);
                        CloseParameterDialogs();
                    }
                    else if (event.action == "diplomacy.offer.decline") CloseParameterDialogs();
                }
                else expedition_.Handle(frontend_, *session_, player_, event);
                frontend_.data.Set("sharing.open", sharing_.IsOpen());
                if (!issue.empty()) std::cerr << "Diplomacy selection: " << issue << '\n';
                if (runtime.Query().Stamp().publication != before) Publish();
                RebuildPanels(); RebuildEvent(); frontend_.Layout();
            }
            return;
        }
        if (event.phase == gui::GuiActionPhase::Click && event.action == "status.notice")
        {
            if (!console_.IsOpen()) console_.Toggle();
            Status(topbarReadings_.Notice(event.itemId));
            frontend_.data.Set("app.console", true);
            return;
        }
        const auto& name = event.action;
        if (Ready() && tabs_.IsOpen())
        {
            const auto stamp = session_->Runtime().Query().Stamp().publication;
            if (tabs_.Handle(event, frontend_, *session_, player_))
            {
                if (const auto location = tabs_.TakeFocusProvince(); location && map_)
                    map_->CenterOnEntity(location);
                if (session_->Runtime().Query().Stamp().publication != stamp) Publish();
                RebuildPanels();
                return;
            }
        }
        if (event.phase != gui::GuiActionPhase::Click) return;
        if (name.rfind("diplomacy.", 0) == 0)
        {
            if (!Ready() || !decisions_.IsOpen() || !decisions_.BoundTo(session_->Runtime(), player_)) return;
            const bool whiteInbox = event.sourceListName == apps::DiplomacyOffers::WhiteInbox;
            if (name == "diplomacy.submit" && event.sourceListName == "diplomacy.parameter_receipts" && event.hasItemId
                && event.sourceWidgetName == "button_diploaction" && offerPublication_ == session_->Runtime().Query().Stamp().publication)
            {
                const auto offer = std::find_if(parameterReceipts_.begin(), parameterReceipts_.end(), [&](const auto& row) {
                    return row.id.value == event.itemId && row.recipient == player_ && row.sender == diplomacy_.Selected() && row.canRespond;
                });
                if (offer == parameterReceipts_.end()) return;
                if (offer->source == apps::ParameterReceipts::Source::Licence) licence_.OpenReply(frontend_, *session_, player_, offer->id);
                else if (offer->source == apps::ParameterReceipts::Source::CallAlly) warChoice_.OpenReceipt(frontend_, *session_, player_, offer->id);
                else { receiptPreview_ = *offer; ShowParameterPrompt(offer->title, offer->body, offer->canAccept, offer->canRespond); }
                frontend_.ResetInput(); RebuildEvent(); frontend_.Layout(); return;
            }
            if (event.sourceListName == "diplomacy.parameters" && name == "diplomacy.submit" && event.hasItemId && event.sourceWidgetName == "button_diploaction")
            {
                const auto published = session_->Runtime().Query().Stamp().publication;
                if (!offerPublication_ || *offerPublication_ != published || diplomacy_.Selected() != offerTarget_) return;
                const auto row = std::find_if(parameterRows_.begin(), parameterRows_.end(), [&](const auto& item) { return item.id == event.itemId; });
                if (row == parameterRows_.end() || !row->data.ResolveBool("dip.enabled")) return;
                const auto kind = row->data.ResolveText("dip.kind");
                if (kind == "share_technology")
                {
                    const auto pair = apps::SharingDialog::Endpoints(session_->Runtime(), player_, offerTarget_);
                    frontend_.data.Set("sharing.open", sharing_.Open(frontend_, session_->Runtime(), pair, Policy()));
                }
                else if (kind == "stop_sharing")
                {
                    const auto pair = apps::SharingDialog::Endpoints(session_->Runtime(), player_, offerTarget_);
                    stopSharing_ = apps::SharingDialog::PrepareStop(frontend_, session_->Runtime(), pair, Policy());
                    if (stopSharing_) ShowParameterPrompt(stopSharing_->title, stopSharing_->description, true, true);
                }
                else if (kind == "buy_licence") licence_.Open(frontend_, *session_, player_, offerTarget_);
                else if (const auto mode = apps::WarChoiceDialog::ModeForKind(kind))
                    warChoice_.Open(frontend_, *session_, player_, offerTarget_, *mode);
                else expedition_.Open(frontend_, *session_, player_, offerTarget_, kind);
                frontend_.ResetInput(); RebuildEvent(); frontend_.Layout(); return;
            }
            if (name == "diplomacy.submit" && event.hasItemId && (whiteInbox || event.sourceListName == "diploaction_list")
                && event.sourceWidgetName == "button_diploaction" && event.phase == gui::GuiActionPhase::Click)
            {
                const auto row = event.itemId;
                const auto target = diplomacy_.Selected();
                if (whiteInbox || apps::DiplomacyOffers::IsOfferRow(row))
                {
                    const auto* receipt = whiteInbox ? offers_.WhiteInboxItem(row) : nullptr;
                    if (whiteInbox && (!receipt || !receipt->canReply)) return;
                    const auto handle = receipt ? receipt->accept : row;
                    const auto* offer = offers_.FindRow(handle);
                    if (offer && (receipt || (offer->enabled && !(offer->war && offer->offer))))
                    {
                        const auto preview = offers_.Preview(handle);
                        if (preview && preview->tradeDraft && !offers_.BeginTrade(session_->Runtime(), Policy())) return;
                        frontend_.ResetInput();
                        SyncOfferDialog(handle);
                        frontend_.Layout();
                    }
                    return;
                }
                operation_ = std::async(std::launch::async, [this, row, target]() {
                    std::string message;
                    passage_.Submit(row, session_->Runtime(), player_, target, Policy(), message);
                    return message;
                });
            }
            else if (diplomacy_.Handle(event)) RebuildPanels();
            return;
        }
        if (name.rfind("player.decisions.", 0) == 0)
        {
            Require(Ready(), "world operation in progress");
            if (name == "player.decisions.submit")
            {
                const auto submitted = event;
                operation_ = std::async(std::launch::async, [this, submitted]() {
                    const auto result = decisions_.Submit(submitted, session_->Runtime(), Policy());
                    return result ? decisions_.LastResult() : "Decision rejected: "
                        + (result.effects.message.empty() ? result.precondition.message : result.effects.message);
                });
            }
            else if (decisions_.Handle(event) && name == "player.decisions.inspect")
                Status(decisions_.Data().ResolveText("decisions.tooltip"));
            return;
        }
        if (!Busy() && province_.HandleAction(event)) return;
        if (!Busy())
            if (const auto adjacent = province_.AdjacentSelection(event))
            {
                Require(Ready() && map_ && map_->SelectEntity(*adjacent), "adjacent province is not in the current map snapshot");
                inspected_ = *adjacent;
                Require(province_.Refresh(*session_, inspected_, Policy()), province_.Message());
                return;
            }
        if (name == "app.start_setup" || name == "app.start_preview") BeginStartPreview();
        else if (name == "app.start_bookmark")
        {
            Require(!operation_.valid() && !warmingMenu_ && event.hasItemId, "bookmark selection unavailable");
            startSelection_.SelectBookmark(event.itemId);
            BeginStartPreview();
        }
        else if (name == "app.start_country")
        {
            Require(!Busy() && event.hasItemId, "country selection unavailable");
            startSelection_.SelectCountry(event.itemId);
            PublishStartSelection();
        }
        else if (name == "app.start_back")
        {
            Require(!Busy(), "world preview is still loading");
            frontend_.data.Set("app.start_page", false);
            frontend_.data.Set("app.menu", true);
            frontend_.maskedSprites.clear();
        }
        else if (name == "app.start") ConfirmStart();
        else if (name == "app.quit") running_ = false;
        else if (name == "app.menu") { frontend_.data.Set("app.menu", true); frontend_.data.Set("app.save_page", false); }
        else if (name == "app.resume") { frontend_.data.Set("app.menu", false); frontend_.data.Set("app.save_page", false); }
        else if (name == "app.pause") paused_ = !paused_;
        else if (name == "app.faster") speed_ = std::min(5, speed_ + 1);
        else if (name == "app.slower") speed_ = std::max(1, speed_ - 1);
        else if (name == "app.step") Step();
        else if (name == "app.save") Save(false);
        else if (name == "app.save_page") { Require(Ready(), "world not ready"); frontend_.data.Set("app.save_page", true); }
        else if (name == "app.save_page_close") frontend_.data.Set("app.save_page", false);
        else if (name == "app.save_confirm") Save(false, true);
        else if (name == "app.save_cancel") { overwritePath_.reset(); Status("已取消覆盖存档。"); }
        else if (name == "app.load") Save(true);
        else if (name == "app.mapmode" && map_) map_->SetMode((map_->ActiveMode() + 1) % map_->ModeCount());
        else if (name == "app.decisions" || name == "app.diplomacy")
        {
            if (event.sourceListName == "status.notices" && (!Ready()
                || !decisionNotifications_.BoundTo(session_->Runtime(), player_)
                || !frontend_.data.ResolveBool("player.decisions_available"))) return;
            OpenDecisions();
        }
        else if (name == "app.country")
        {
            Require(Ready(), "world not ready"); inspected_ = player_;
            Status(apps::NativeWorldInspector(*session_).Describe(player_));
        }
        else if (name == "app.close_selection") frontend_.data.Set("app.selection", false);
        else if (name == "event.choose")
        {
            Require(Ready(), "world operation in progress");
            gui::GuiActionContext context;
            context.action = event.action; context.windowName = "EventWindow";
            context.listName = event.sourceListName; context.listItemId = event.itemId;
            context.hasListItemId = event.hasItemId; context.widgetName = event.sourceWidgetName;
            context.phase = "click";
            operation_ = std::async(std::launch::async, [this, context]() {
                const auto result = panel_.Submit(context, session_->Runtime(), session_->World().Tick(), Policy());
                if (!result) return std::string("Event rejected: ")
                    + (result.effects.message.empty() ? result.precondition.message : result.effects.message);
                return std::string("原生事件事务已提交；时间播放状态不自动改变。");
            });
        }
        else if (event.phase == gui::GuiActionPhase::Click && name.rfind("panel.", 0) == 0)
        {
            Require(Ready(), "world not ready");
            Require(tabs_.Open(name, frontend_, *session_, player_), "no native panel bound to: " + name);
            CancelDecisionInput();
            decisions_.Close();
            province_.Close();
            frontend_.ResetInput();
            RebuildPanels();
        }
    }
    bool BindDecisionPanel(apps::PlayerDecisionPanel& panel, kernel::EntityId country, std::string& message)
    {
        const auto declaration = std::find_if(assets_.begin(), assets_.end(), [](const auto& asset) {
            return asset.canonicalName == "dillen.presentation.player_decisions.panel";
        });
        if (declaration == assets_.end())
        { message = "Decision presentation declaration missing"; return false; }
        apps::PlayerDecisionPanel::RoleBindings roles;
        roles["world"] = {{kernel::MechanismReferenceKind::Entity,
            kernel::StableEntityTypeId("dillen.world.state").value, apps::NativeWorldClockBinding().entity.value}};
        return panel.Open(frontend_.Interpreter(), *declaration, session_->NativeSources(), localisation_,
            session_->Runtime(), country, roles, Policy(), message);
    }
    void CancelDecisionInput()
    {
        const auto& input = frontend_.Input();
        const auto decisionWidget = [](const auto& widget) {
            return widget.listName == "player.decisions.rows" || (widget.listName == "status.notices"
                && widget.definition && widget.definition->actions.onClick == "app.decisions");
        };
        if (decisionWidget(input.pressedSnapshot) || decisionWidget(input.hoveredSnapshot)) frontend_.ResetInput();
    }
    void PublishDecisionReading(const apps::PlayerDecisionPanel::NotificationReading& reading)
    {
        frontend_.data.Set("player.decisions_available", reading.count != 0);
        frontend_.data.Set("player.decisions_available_count", reading.count);
        frontend_.data.Set("player.decisions_list", reading.titles);
        frontend_.data.Set("player.decisions_list.available", reading.titlesAvailable);
    }
    void CloseOfferDialog()
    {
        CloseParameterDialogs();
        if (offerPreview_) frontend_.ResetInput();
        offerPreview_.reset();
        frontend_.data.Set("dip.offer.open", false);
        frontend_.data.Set("dip.trade.open", false);
    }
    void ResetOffers()
    {
        CloseOfferDialog();
        offers_.Close();
        offerDeclaration_ = nullptr;
        offerTarget_ = {};
        offerPublication_.reset();
        offerIssue_.clear();
        parameterRows_.clear();
        parameterReceipts_.clear();
    }
    void ShowParameterPrompt(const std::string& title, const std::string& description, bool accept, bool decline)
    {
        frontend_.data.Set("dip.offer.title", title);
        frontend_.data.Set("dip.offer.description", description);
        frontend_.data.Set("dip.offer.target_tag", diplomacy_.Tag(offerTarget_.value));
        frontend_.data.Set("dip.offer.agree_title", Localize("ACCEPT"));
        frontend_.data.Set("dip.offer.decline_title", Localize("DECLINE"));
        frontend_.data.Set("dip.offer.can_agree", accept);
        frontend_.data.Set("dip.offer.can_decline", decline);
        frontend_.data.Set("dip.offer.open", true);
        frontend_.PrepareTooltipText("Arial12_black", title + description);
    }
    bool ParameterDialogOpen() const { return sharing_.IsOpen() || expedition_.IsOpen() || licence_.IsOpen() || warChoice_.IsOpen() || stopSharing_.has_value() || receiptPreview_.has_value(); }
    void CloseParameterDialogs()
    {
        if (!ParameterDialogOpen()) return;
        sharing_.Close();
        expedition_.Close(frontend_);
        licence_.Close(frontend_);
        warChoice_.Close(frontend_);
        if (stopSharing_ || receiptPreview_) frontend_.data.Set("dip.offer.open", false);
        stopSharing_.reset();
        receiptPreview_.reset();
        frontend_.data.Set("sharing.open", false);
        frontend_.ResetInput();
    }
    void RefreshParameterRows(kernel::EntityId target)
    {
        parameterRows_.clear();
        parameterReceipts_.clear();
        if (!target || target == player_ || !offerDeclaration_) return;
        parameterReceipts_ = apps::ParameterReceipts::Rows(frontend_, *session_, player_);
        for (const auto& ticket : parameterReceipts_)
        {
            if (ticket.status != "pending" || (ticket.incoming ? ticket.sender : ticket.recipient) != target) continue;
            apps::DiplomacyList::Row row{ticket.id.value, {}, "diplomacy.parameter_receipts"};
            row.data.Set("dip.kind", std::string(ticket.source == apps::ParameterReceipts::Source::Expedition ? "send_expedition"
                : ticket.source == apps::ParameterReceipts::Source::CallAlly ? "call_ally" : "buy_licence"));
            row.data.Set("dip.receipt.id", std::to_string(ticket.id.value));
            row.data.Set("dip.action", ticket.title);
            row.data.Set("dip.description", ticket.body);
            row.data.Set("dip.enabled", ticket.incoming && ticket.canRespond);
            parameterRows_.push_back(std::move(row));
        }
        const auto& runtime = session_->Runtime();
        const auto pair = apps::SharingDialog::Endpoints(runtime, player_, target);
        if (auto sharing = apps::SharingDialog::Menu(frontend_, runtime, pair, Policy()))
        {
            sharing->keySpace = "diplomacy.parameters";
            parameterRows_.push_back(std::move(*sharing));
        }
        runtime::SemanticEffectArguments pairArgs;
        const auto country = kernel::StableEntityTypeId("dillen.country");
        pairArgs.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity, country.value, player_.value, {}};
        pairArgs.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity, country.value, target.value}});
        const auto listing = kernel::StableContextProgramId("dillen.diplomacy.menu::rows");
        for (const auto& choice : apps::WarChoiceDialog::Menu(*session_, player_, target))
        {
            const std::string kind = choice.kind;
            apps::DiplomacyList::Row row{kernel::StableContextPredicateId(listing, kind).value, {}, "diplomacy.parameters"};
            row.data.Set("dip.kind", kind);
            row.data.Set("dip.enabled", choice.enabled);
            row.data.Set("dip.action", Localize(offerDeclaration_->properties.at(kind + "_title")));
            auto description = Localize(offerDeclaration_->properties.at(kind + "_description"));
            const auto countryName = Localize(diplomacy_.Tag(target.value));
            for (auto at = description.find("$COUNTRY$"); at != std::string::npos; at = description.find("$COUNTRY$", at + countryName.size()))
                description.replace(at, 9, countryName);
            row.data.Set("dip.description", description);
            parameterRows_.push_back(std::move(row));
        }
        const auto licenceChoice = kernel::StableContextPredicateId(listing, "buy_licence");
        if (runtime.QueryContextPredicate(listing, licenceChoice, pairArgs, Policy()).outcome == kernel::AlgorithmSemanticPredicateOutcome::Match)
        {
            apps::DiplomacyList::Row row{licenceChoice.value, {}, "diplomacy.parameters"};
            row.data.Set("dip.kind", std::string("buy_licence"));
            row.data.Set("dip.enabled", apps::LicenceOrders::CanOpen(*session_, player_, target));
            row.data.Set("dip.action", Localize("BUYLICENCETITLE"));
            row.data.Set("dip.description", Localize("BUYLICENCEDESC"));
            parameterRows_.push_back(std::move(row));
        }
        const std::pair<const char*,const char*> variants[] = {{"send_expedition","send"},{"return_expedition","give_back"},{"recall_expedition","retrieve"}};
        for (const auto& [kind, criterion] : variants)
        {
            const auto roles = std::map<std::string,kernel::EntityId>{{"recipient", target}};
            const bool eligible = apps::ExpeditionDialog::Test(*session_, "rows", criterion, player_, roles);
            if (!eligible && (std::string_view(criterion) != "send" || !apps::ExpeditionDialog::Test(*session_, "rows", "bound", player_, roles))) continue;
            apps::DiplomacyList::Row row{kernel::StableContextPredicateId(kernel::StableContextProgramId("dillen.diplomacy.expedition::rows"), criterion).value, {}, "diplomacy.parameters"};
            row.data.Set("dip.kind", std::string(kind));
            row.data.Set("dip.enabled", eligible);
            row.data.Set("dip.action", Localize(offerDeclaration_->properties.at(std::string(kind) + "_title")));
            row.data.Set("dip.description", Localize(offerDeclaration_->properties.at(std::string(kind) + "_description")));
            parameterRows_.push_back(std::move(row));
        }
    }
    void SyncOfferDialog(std::uint64_t id)
    {
        auto next = offers_.Preview(id);
        if (!next || next->player != player_ || next->target != diplomacy_.Selected()
            || (offerPreview_ && (next->agree != offerPreview_->agree || next->decline != offerPreview_->decline)))
        { CloseOfferDialog(); return; }
        frontend_.PrepareTooltipText("Arial12_black", next->title + next->description + next->agreeTitle + next->declineTitle);
        frontend_.data.Set("dip.offer.title", next->title);
        frontend_.data.Set("dip.offer.description", next->tradeDraft ? Localize("TRADEDESC") : next->description);
        frontend_.data.Set("dip.offer.target_tag", diplomacy_.Tag(next->target.value));
        frontend_.data.Set("dip.offer.agree_title", next->agreeTitle);
        frontend_.data.Set("dip.offer.decline_title", next->declineTitle);
        frontend_.data.Set("dip.offer.can_agree", next->canAgree);
        frontend_.data.Set("dip.offer.can_decline", next->canDecline);
        offerPreview_ = std::move(next);
        frontend_.data.Set("dip.offer.open", !offerPreview_->tradeDraft);
        frontend_.data.Set("dip.trade.open", offerPreview_->tradeDraft);
        if (offerPreview_->tradeDraft && !SyncTradeControls()) CloseOfferDialog();
    }
    bool SyncTradeControls()
    {
        const auto state = offers_.ReadTrade(session_->Runtime(), Policy());
        if (!state) return false;
        auto& data = frontend_.data;
        const auto pattern = Localize("TRADE_DAY");
        const auto position = pattern.find("$VAL$");
        if (position == std::string::npos) return false;
        for (std::size_t index = 0; index < state->places.size(); ++index)
        {
            const auto path = std::string("dip.trade.") + apps::DiplomacyOffers::TradeGoods[index];
            std::ostringstream number;
            number << std::fixed << std::setprecision(2) << (state->places[index] - 500) * state->quantityPerStep;
            auto value = pattern;
            value.replace(position, 5, number.str());
            data.Set(path + ".text", value);
            data.Set(path + ".fraction", state->places[index] / 1000.0);
        }
        data.Set("dip.trade.can_send", state->canSend);
        return true;
    }
    void HandleTradeDialog(const gui::GuiActionEvent& event)
    {
        using Phase = gui::GuiActionPhase;
        if (!Ready() || !event.widget || !event.widget->visible || !event.widget->enabled
            || !offerPreview_ || offerPreview_->target != diplomacy_.Selected() || offerPreview_->player != player_
            || event.action.rfind("diplomacy.trade.", 0) != 0) return;
        const auto action = event.action.substr(16);
        if (action == "send" || action == "cancel")
        {
            if (event.phase != Phase::Click || !offers_.FinishTrade(session_->Runtime(), Policy(), action == "send")) return;
            CloseOfferDialog();
            offerPublication_.reset();
            Publish();
            RebuildPanels();
            return;
        }
        const auto split = action.find('.');
        if (split == std::string::npos) return;
        const auto op = action.substr(0, split);
        const auto key = action.substr(split + 1);
        const auto& goods = apps::DiplomacyOffers::TradeGoods;
        const auto found = std::find(goods.begin(), goods.end(), key);
        if (found == goods.end()) return;
        const auto index = static_cast<std::size_t>(found - goods.begin());
        const auto prefix = std::string("dip.trade.") + key;
        int place = static_cast<int>(std::lround(frontend_.data.ResolveNumber(prefix + ".fraction") * 1000));
        if (op == "position")
        {
            const auto width = frontend_.data.ResolveNumber(prefix + ".travel");
            const auto pointer = event.parameters.find("dragx");
            if (width <= 0 || pointer == event.parameters.end()) return;
            int mouse = 0;
            if (std::from_chars(pointer->second.data(), pointer->second.data() + pointer->second.size(), mouse).ec != std::errc{}) return;
            place = static_cast<int>(std::lround(std::clamp((mouse - frontend_.data.ResolveNumber(prefix + ".start")) / width, 0.0, 1.0) * 1000));
            if (event.phase == Phase::Drag || event.phase == Phase::DragStart)
            {
                frontend_.data.Set(prefix + ".fraction", place / 1000.0);
                frontend_.Layout();
                return;
            }
            if (event.phase != Phase::DragEnd && event.phase != Phase::Click) return;
        }
        else
        {
            if (event.phase != Phase::Click) return;
            if (op == "reset") place = 500;
            else if (op == "buy") ++place;
            else if (op == "sell") --place;
            else return;
        }
        offers_.EditTrade(session_->Runtime(), Policy(), index, std::clamp(place, 0, 1000));
        SyncTradeControls();
        frontend_.Layout();
    }
    void AppendOffers(std::vector<apps::DiplomacyList::Row>& actions, kernel::EntityId target, std::uint64_t stamp)
    {
        Require(offerDeclaration_ != nullptr, "Diplomacy panel has no bound offer declaration");
        const auto& runtime = session_->Runtime();
        const bool selectionChanged = !offerPublication_ || target != offerTarget_;
        if (selectionChanged || offerPublication_ != stamp)
        {
            std::string message;
            bool available = false;
            if (selectionChanged || !offerIssue_.empty())
            {
                CloseOfferDialog();
                available = offers_.Open(*offerDeclaration_, localisation_, runtime, player_, target, Policy(), message);
            }
            else
            {
                available = offers_.Refresh(runtime, Policy(), message);
                if (available && offerPreview_) SyncOfferDialog(offerPreview_->agree);
            }
            offerTarget_ = target;
            offerPublication_ = stamp;
            if (!available)
            {
                CloseOfferDialog();
                offers_.Close();
                if (offerIssue_ != message) std::cerr << "Diplomacy action binding: " << message << '\n';
                offerIssue_ = std::move(message);
                return;
            }
            offerIssue_.clear();
            RefreshParameterRows(target);
            std::string titles;
            for (const auto& row : offers_.Rows()) titles += row.title;
            if (!titles.empty()) frontend_.PrepareTooltipText("Arial12_black", titles);
        }
        actions.insert(actions.end(), parameterRows_.begin(), parameterRows_.end());
        apps::AppendOfferRows(actions, offers_);
    }
    void HandleOfferDialog(const gui::GuiActionEvent& event)
    {
        const bool agree = event.action == "diplomacy.offer.agree";
        if ((!agree && event.action != "diplomacy.offer.decline") || event.phase != gui::GuiActionPhase::Click
            || !event.widget || !event.widget->visible || !event.widget->enabled || !event.sourceListName.empty()) return;
        const auto* window = frontend_.Interpreter().FindWindow("DefaultDiplomacyDialog");
        if (!window || std::none_of(window->children.begin(), window->children.end(), [&](const auto& child) {
                return &child == event.widget->definition && child.name == (agree ? "AgreeButton" : "DeclineButton");
            })) return;
        const auto dialog = *offerPreview_;
        if (!(agree ? dialog.canAgree : dialog.canDecline)) return;
        const auto command = agree ? dialog.agree : dialog.decline;
        if (!command) { CloseOfferDialog(); frontend_.Layout(); return; }
        if (!Ready()) return;
        CloseOfferDialog();
        frontend_.Layout();
        if (!decisions_.IsOpen() || !decisions_.BoundTo(session_->Runtime(), player_)
            || dialog.player != player_ || dialog.target != diplomacy_.Selected()) return;
        operation_ = std::async(std::launch::async, [this, command, player = dialog.player, target = dialog.target]() {
            std::string message;
            offers_.Execute(command, session_->Runtime(), player, target, Policy(), message);
            return message;
        });
    }
    void ResetDecisionContext()
    {
        ResetOffers();
        CancelDecisionInput();
        decisions_.Close();
        decisionNotifications_.Close();
        decisionNotificationDiagnostic_.clear();
        PublishDecisionReading({});
    }
    void RefreshDecisionNotifications(kernel::EntityId country)
    {
        const auto& runtime = session_->Runtime();
        const bool bound = decisionNotifications_.BoundTo(runtime, country);
        if (!bound) CancelDecisionInput();
        apps::PlayerDecisionPanel::NotificationReading reading;
        if (bound ? decisionNotifications_.Refresh(runtime, Policy(), reading.diagnostic)
                  : BindDecisionPanel(decisionNotifications_, country, reading.diagnostic))
            reading = decisionNotifications_.ReadNotifications();
        else decisionNotifications_.Close();
        PublishDecisionReading(reading);
        auto diagnostic = reading.diagnostic.empty() ? std::string{} :
            "PLAYER_DECISION_NOTIFICATION_DIAGNOSTIC country=" + std::to_string(country.value) + ": " + reading.diagnostic;
        if (diagnostic != decisionNotificationDiagnostic_)
        {
            if (!diagnostic.empty()) std::cerr << diagnostic << '\n';
            decisionNotificationDiagnostic_ = std::move(diagnostic);
        }
    }
    bool ClickDiplomaticActionRow(std::uint64_t id, const std::string* expectedTooltip = nullptr)
    {
        frontend_.Layout();
        const auto& widgets = frontend_.Widgets();
        const auto list = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
            return widget.visible && widget.definition && widget.definition->name == "diploaction_list";
        });
        if (list == widgets.end()) return false;
        const int x = list->rect.x + list->rect.width / 2, y = list->rect.y + list->rect.height / 2;
        const int rows = static_cast<int>(offers_.Rows().size() + passage_.Rows().size() + parameterRows_.size()) + 2;
        diplomacy_.Scroll(x, y, rows);
        for (int attempt = 0; attempt < rows; ++attempt)
        {
            RebuildPanels();
            frontend_.Layout();
            for (const auto& widget : frontend_.Widgets())
            {
                if ((widget.listName != "diploaction_list" && widget.listName != "diplomacy.parameters") || !widget.definition || widget.definition->name != "button_diploaction"
                    || widget.listItemId != id || !widget.visible || !widget.enabled) continue;
                const auto& rect = widget.rect;
                const auto clip = widget.hasClipRect ? widget.clipRect : rect;
                const auto left = std::max(rect.x, clip.x), top = std::max(rect.y, clip.y);
                const auto right = std::min(rect.x + rect.width, clip.x + clip.width), bottom = std::min(rect.y + rect.height, clip.y + clip.height);
                if (left >= right || top >= bottom) continue;
                if (expectedTooltip) Require(frontend_.listTooltip(widget) == *expectedTooltip, "diplomatic action tooltip does not match the displayed offer");
                frontend_.Press((left + right) / 2, (top + bottom) / 2);
                frontend_.Release((left + right) / 2, (top + bottom) / 2);
                return true;
            }
            if (!diplomacy_.Scroll(x, y, -1)) break;
        }
        return false;
    }
    void VerifyOfferBridge(bool checkResend)
    {
        using Action = apps::DiplomacyOffers::Action;
        auto& runtime = session_->Runtime();
        const auto rebuild = [&]() { RebuildPanels(); frontend_.Layout(); };
        const auto select = [&](kernel::EntityId id) {
            gui::GuiActionEvent event;
            event.action = "diplomacy.country"; event.sourceListName = "country_listbox";
            event.itemId = id.value; event.hasItemId = true;
            Handle(event);
            return diplomacy_.Selected() == id;
        };
        const auto click = [&](std::string_view name, std::uint64_t rowId = 0) {
            if (rowId && name == "button_diploaction")
            {
                Require(ClickDiplomaticActionRow(rowId), "original diplomacy row is missing or disabled: " + std::to_string(rowId));
                return;
            }
            frontend_.Layout();
            for (const auto& widget : frontend_.Widgets())
            {
                if (!widget.definition || !widget.visible || !widget.enabled || widget.definition->name != name
                    || widget.listItemId != rowId || (rowId && widget.listName != "diploaction_list")) continue;
                auto rect = widget.rect;
                if (widget.hasClipRect)
                {
                    const int left = std::max(rect.x, widget.clipRect.x), top = std::max(rect.y, widget.clipRect.y);
                    rect = {left, top, std::min(rect.x + rect.width, widget.clipRect.x + widget.clipRect.width) - left,
                        std::min(rect.y + rect.height, widget.clipRect.y + widget.clipRect.height) - top};
                }
                if (rect.width <= 0 || rect.height <= 0) continue;
                const int horizontal = rect.x + rect.width / 2, vertical = rect.y + rect.height / 2;
                frontend_.Press(horizontal, vertical);
                frontend_.Release(horizontal, vertical);
                return;
            }
            throw std::runtime_error("Missing native offer button: " + std::string(name));
        };
        const auto finish = [&]() {
            Require(operation_.valid(), "offer dialog did not dispatch a world operation");
            const auto message = operation_.get();
            rebuild();
            return message;
        };
        OpenDecisions();
        rebuild();
        kernel::EntityId peer;
        std::uint64_t request = 0;
        const auto grant = [&](bool grantsAccess) -> std::uint64_t {
            for (const auto& row : passage_.Rows()) if (row.enabled && row.grantsAccess == grantsAccess) return row.id;
            return 0;
        };
        const auto countryType = kernel::StableEntityTypeId("dillen.country");
        const auto program = kernel::StableContextProgramId("dillen.diplomacy.offer::request_access");
        const auto args = [&](kernel::EntityId sender, kernel::EntityId recipient) {
            runtime::SemanticEffectArguments arguments;
            arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                countryType.value, sender.value, {}};
            arguments.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
                countryType.value, recipient.value}});
            return arguments;
        };
        const apps::NativeWorldInspector inspector(*session_);
        const auto checkWhitePeace = [&]() {
            Require(offerPublication_ && offerIssue_.empty(), "white peace inbox queries did not bind: " + offerIssue_);
            const std::string domain = "dillen.diplomacy.white_peace::";
            for (const auto* name : {"terms", "propose", "respond"})
                Require(runtime.Catalog().FindContextProgram(kernel::StableContextProgramId(domain + name)) != nullptr,
                    "Missing white peace program: " + domain + name);
            const auto snapshot = runtime.AcquireQuerySnapshot();
            const auto channels = snapshot->Entities().FindByType(kernel::StableEntityTypeId("dillen.diplomacy.dispatch_pair")).size();
            const auto& relations = snapshot->Relations();
            const auto attacker = kernel::StableRelationTypeId("dillen.war.attacker");
            const auto defender = kernel::StableRelationTypeId("dillen.war.defender");
            std::map<kernel::EntityId, std::set<kernel::EntityId>> opponents;
            for (const auto side : {attacker, defender})
                for (const auto id : relations.Incoming(side, player_))
                    if (const auto* edge = relations.Find(id))
                        for (const auto other : relations.Outgoing(side == attacker ? defender : attacker, edge->source))
                            if (const auto* country = relations.Find(other)) opponents[country->target].insert(edge->source);
            const auto revision = session_->World().Revision();
            std::size_t proposals = 0, termsQueried = 0;
            for (const auto& [country, wars] : opponents)
            {
                if (!select(country)) continue;
                Require(offerIssue_.empty(), "white peace GUI failed to open: " + offerIssue_);
                for (const auto war : wars)
                    Require(offers_.WhiteTerms().count(war) == 1, "war terms were not queried independently of dispatch");
                termsQueried += offers_.WhiteTerms().size();
                for (const auto& row : offers_.Rows())
                {
                    if (row.kind != "white_peace" || row.action != Action::Request) continue;
                    Require(row.peer == country && wars.count(row.war) && (!row.enabled || row.channel)
                        && row.program == domain + "propose" && relations.Outgoing(attacker, row.war).size() == 1
                        && relations.Outgoing(defender, row.war).size() == 1, "unbound or multilateral peace button");
                    if (row.enabled) ++proposals;
                }
            }
            Require(channels || proposals == 0, "white peace proposal without an authoritative dispatch pair");
            std::vector<apps::DiplomacyList::Row> displayed;
            AppendOffers(displayed, diplomacy_.Selected(), *offerPublication_);
            std::size_t inbox = 0, visible = 0;
            for (const auto& item : offers_.Pending())
            {
                if (item.kind != "white_peace" || item.recipient != player_) continue;
                const auto* accept = offers_.FindRow(item.accept);
                const auto* reject = offers_.FindRow(item.reject);
                Require(accept && reject && item.war && accept->offer == item.id && reject->offer == item.id
                    && accept->war == item.war && reject->war == item.war && accept->peer == item.sender
                    && reject->peer == item.sender && accept->program == domain + "respond" && reject->program == domain + "respond",
                    "white peace reply failed to freeze the original offer, sender and war");
                Require(item.status == "pending" && item.createdUnits != -1 && item.answeredUnits == -1, "invalid pending white peace timestamps");
                if (offers_.WhiteInboxItem(item.id.value))
                {
                    const auto row = std::find_if(displayed.begin(), displayed.end(), [&](const auto& entry) {
                        return entry.keySpace == apps::DiplomacyOffers::WhiteInbox && entry.id == item.id.value;
                    });
                    Require(row != displayed.end() && row->data.ResolveText("dip.receipt.war") == std::to_string(item.war.value)
                        && row->data.ResolveText("dip.receipt.sender") == std::to_string(item.sender.value)
                        && row->data.ResolveText("dip.receipt.receiver") == std::to_string(player_.value)
                        && row->data.ResolveText("dip.receipt.status") == item.status
                        && row->data.ResolveText("dip.receipt.created_units") == std::to_string(item.createdUnits)
                        && row->data.ResolveText("dip.receipt.answered_units") == std::to_string(item.answeredUnits)
                        && row->data.ResolveBool("dip.enabled") == (accept->enabled || reject->enabled), "incorrect white peace inbox projection");
                    ++visible;
                }
                ++inbox;
            }
            const auto inboxRows = std::count_if(displayed.begin(), displayed.end(), [](const auto& row) {
                return row.keySpace == apps::DiplomacyOffers::WhiteInbox;
            });
            Require(static_cast<std::size_t>(inboxRows) == visible, "duplicate or unrelated white peace inbox rows");
            Require(session_->World().Revision() == revision, "read-only white peace queries changed the world");
            std::cout << "PLAYER_WHITE_PEACE_GATE receipt_fields=6 channels=" << channels << " opponents=" << opponents.size()
                << " terms_queried=" << termsQueried << " proposals_selectable=" << proposals << " incoming=" << inbox << " visible_receipts=" << visible
                << " settlement=not_exercised" << std::endl;
        };
        const auto balance = [&](kernel::EntityId payer) {
            return inspector.Member(inspector.Field(payer, "dillen.country.stockpiles", "amounts"), "diplo_influence");
        };
        const auto tariff = kernel::StableStaticDefinitionId(kernel::StableStaticDefinitionTypeId("dillen.diplomacy.offer_price"),
            "dillen.diplomacy.offer_price.request_access");
        const auto priceSlot = runtime.Catalog().ResolveStaticDefinitionFieldSlot(tariff, "influence");
        const auto* price = priceSlot ? runtime.Catalog().FindStaticDefinitionValue(tariff, *priceSlot) : nullptr;
        const auto* cost = price ? std::get_if<double>(&price->data) : nullptr;
        Require(cost && *cost >= 0.0, "offer check requires the registered request_access tariff");
        const auto* funds = balance(player_);
        const auto* amount = funds ? std::get_if<double>(&funds->data) : nullptr;
        Require(!funds || amount, "unexpected type for player's authoritative diplo_influence");
        using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
        const auto outcomeName = [](Outcome value) {
            switch (value)
            {
            case Outcome::Match: return "Match";
            case Outcome::NoMatch: return "NoMatch";
            case Outcome::Missing: return "Missing";
            case Outcome::Empty: return "Empty";
            default: return "Fault";
            }
        };
        std::string firstFailure;
        std::size_t hudTargets = 0;
        const auto countries = runtime.Query().Entities().FindByType(countryType);
        std::vector<std::string> funded;
        std::size_t activeCount = 0, unknownBalance = 0, belowOne = 0;
        for (const auto country : countries)
        {
            const auto* lifecycle = inspector.Field(country, "dillen.country.lifecycle", "active");
            const auto* active = lifecycle ? std::get_if<bool>(&lifecycle->data) : nullptr;
            if (!active || !*active) continue;
            ++activeCount;
            const auto* value = balance(country);
            const auto* points = value ? std::get_if<double>(&value->data) : nullptr;
            if (!points || !std::isfinite(*points)) { ++unknownBalance; continue; }
            if (*points < 1.0) { ++belowOne; continue; }
            const auto* identity = inspector.Field(country, "dillen.country.identity", "source_tag");
            const auto* tag = identity ? std::get_if<std::string>(&identity->data) : nullptr;
            Require(tag && !tag->empty() && *tag != "---", "funded active country missing its authoritative tag");
            funded.push_back(*tag + "=" + inspector.Text(value));
        }
        std::sort(funded.begin(), funded.end());
        std::ostringstream inventory;
        for (std::size_t index = 0; index < funded.size(); ++index)
            inventory << (index ? "," : "") << funded[index];
        std::cout << "PLAYER_OFFER_FUNDS threshold=1 active=" << activeCount << " known_ge_1=" << funded.size()
            << " known_lt_1=" << belowOne << " missing_or_invalid=" << unknownBalance
            << " tags=" << (funded.empty() ? "(none)" : inventory.str()) << std::endl;
        checkWhitePeace();
        for (const auto country : countries)
        {
            if (country == player_ || diplomacy_.Tag(country.value).empty() || !select(country)) continue;
            ++hudTargets;
            const std::string pair = "player=" + inspector.Name(player_) + " target=" + inspector.Name(country)
                + " player_balance=" + inspector.Text(funds) + " peer_balance=" + inspector.Text(balance(country))
                + " cost=" + inspector.Text(price);
            Require(offerIssue_.empty(), pair + " offers.Open/Refresh failed: " + offerIssue_);
            const auto row = std::find_if(offers_.Rows().begin(), offers_.Rows().end(), [&](const auto& item) {
                return item.peer == country && item.action == Action::Request && item.kind == "request_access";
            });
            const auto forward = args(player_, country);
            const auto legal = runtime.QueryContextPredicate(program, kernel::StableContextPredicateId(program, "eligible"), forward, Policy());
            const auto trigger = runtime.CheckContextProgram(program, forward, Policy());
            const auto reverse = runtime.CheckContextProgram(program, args(country, player_), Policy());
            if (row == offers_.Rows().end())
            {
                Require(legal.outcome != Outcome::Match && trigger.outcome != Outcome::Match, pair + " eligible request missing from diplomacy GUI");
                continue;
            }
            const auto describe = [&]() {
                return pair + " open=yes eligible=" + outcomeName(legal.outcome) + " trigger=" + outcomeName(trigger.outcome)
                    + " row_reason=" + row->reason + " reverse_trigger=" + outcomeName(reverse.outcome)
                    + " reverse_reason=" + reverse.message + " grant=" + (grant(true) ? "yes" : "no");
            };
            Require(trigger.outcome == Outcome::Match || trigger.outcome == Outcome::NoMatch, describe() + " " + trigger.message);
            Require(reverse.outcome == Outcome::Match || reverse.outcome == Outcome::NoMatch, describe());
            Require(row->enabled == (trigger.outcome == Outcome::Match), "HUD and program disagree: " + describe());
            if (row->enabled && reverse.outcome == Outcome::Match && grant(true))
            {
                std::cout << "PLAYER_OFFER_PAIR " << describe() << " examined=" << hudTargets << std::endl;
                peer = country; request = row->id;
                break;
            }
            if (firstFailure.empty())
            {
                firstFailure = describe();
                std::cout << "PLAYER_OFFER_FIRST_BLOCK " << firstFailure << std::endl;
            }
            if ((!amount || *amount < *cost) && legal.outcome == Outcome::Match && trigger.outcome == Outcome::NoMatch
                && !row->enabled && std::none_of(offers_.Pending().begin(), offers_.Pending().end(), [&](const auto& item) {
                    return item.sender == player_ && item.recipient == country && item.kind == row->kind;
                }))
            {
                const auto revision = session_->World().Revision();
                std::string reason;
                Require(!offers_.Execute(row->id, runtime, player_, country, Policy(), reason)
                    && revision == session_->World().Revision(), "unfunded request was not blocked without mutation");
                std::cout << "PLAYER_DIPLOMACY_OFFER_COST_BLOCK " << pair << " eligible=Match trigger=NoMatch reason=" << reason
                    << " positive_roundtrip=NOT_PASSED reason=" << (funded.empty()
                        ? "no_verified_funded_active_sender" : "selected_player_unfunded") << std::endl;
                decisions_.Close();
                ResetOffers();
                frontend_.ResetInput();
                Require(!funded.empty(), "外交提议正向未通过：没有余额可核实且至少有 1 点外交点数的活跃国家。");
                Require(!checkResend, "resend check requires a funded, bidirectionally eligible pair");
                return;
            }
        }
        Require(request != 0, "外交提议正向未通过：no bidirectionally eligible HUD pair; country_entities=" + std::to_string(countries.size())
            + " selected_foreign=" + std::to_string(hudTargets) + " first=" + firstFailure);
        const auto accessOffer = kernel::StableContextProgramId("dillen.diplomacy.offer::offer_access");
        const auto peerArgs = args(peer, player_);
        if (runtime.CheckContextProgram(accessOffer, peerArgs, Policy()).outcome == Outcome::Match)
        {
            persistence::RuntimePersistenceService branch;
            std::vector<std::uint8_t> beforeOffer;
            Require(static_cast<bool>(branch.Save(runtime, beforeOffer)), "could not save the offered-access branch");
            const auto hasAccess = [&](kernel::EntityId holder, kernel::EntityId grantor) {
                const auto grants = inspector.Related(holder, "dillen.diplomacy.military_access");
                return std::find(grants.begin(), grants.end(), grantor) != grants.end();
            };
            const bool otherDirection = hasAccess(peer, player_);
            const auto result = runtime.ApplyContextProgram(accessOffer, std::nullopt, peerArgs, runtime.Query().Tick(), Policy());
            Require(result && !hasAccess(player_, peer), "an offer of military access failed or settled before consent");
            rebuild();
            const auto incomingOffer = std::find_if(offers_.Pending().begin(), offers_.Pending().end(), [&](const auto& item) {
                return item.kind == "offer_access" && item.sender == peer && item.recipient == player_;
            });
            Require(incomingOffer != offers_.Pending().end() && incomingOffer->accept && incomingOffer->reject, "missing offered-access reply");
            const auto receipt = incomingOffer->id;
            click("button_diploaction", incomingOffer->accept);
            click("AgreeButton");
            const auto accepted = finish();
            Require(hasAccess(player_, peer) && hasAccess(peer, player_) == otherDirection
                && inspector.Text(inspector.Field(receipt, "dillen.diplomacy.offer_state", "status")) == "accepted",
                "accepting the offer did not grant the recipient access to the sender: " + accepted);
            Require(static_cast<bool>(branch.Load(runtime, beforeOffer)), "could not restore the offered-access branch");
            ResetDecisionContext();
            OpenDecisions();
            rebuild();
            Require(select(peer) && !hasAccess(player_, peer), "offered access survived restoration of the pre-offer world");
            const auto refreshed = std::find_if(offers_.Rows().begin(), offers_.Rows().end(), [&](const auto& row) {
                return row.peer == peer && row.action == Action::Request && row.kind == "request_access" && row.enabled;
            });
            Require(refreshed != offers_.Rows().end(), "original request missing after offered-access branch");
            request = refreshed->id;
            std::cout << "PLAYER_OFFER_ACCESS peer=" << inspector.Name(peer) << " accepted_direction=recipient_to_sender reload=pass" << std::endl;
        }
        const auto start = session_->World().Revision();
        const auto expectedTooltip = offers_.FindRow(request)->description;
        Require(ClickDiplomaticActionRow(request, &expectedTooltip), "missing native request control");
        Require(offerPreview_ && offerPreview_->agree == request && !offerPreview_->decline, "request did not freeze a draft");
        Require(frontend_.Contains(0, 0), "offer dialog allowed map click-through");
        Draw();
        click("DeclineButton");
        Require(!offerPreview_ && !operation_.valid() && session_->World().Revision() == start, "draft cancel changed the world");
        click("button_diploaction", request);
        click("AgreeButton");
        const auto sent = finish();
        const auto pending = [&](kernel::EntityId sender, kernel::EntityId recipient) -> apps::DiplomacyOffers::PendingOffer {
            for (const auto& item : offers_.Pending())
                if (item.sender == sender && item.recipient == recipient && item.kind == "request_access") return item;
            return {};
        };
        const auto outgoing = pending(player_, peer);
        Require(outgoing.id && !outgoing.cancel && !outgoing.accept && !outgoing.reject, "outbox must be a read-only receipt: " + sent);
        Require(!offers_.FindRow(request) || !offers_.FindRow(request)->enabled, "duplicate request remained enabled");
        persistence::RuntimePersistenceService storage;
        std::vector<std::uint8_t> saved;
        const auto reverseArgs = args(peer, player_);
        const auto eligibleId = kernel::StableContextPredicateId(program, "eligible");
        const auto inspectReverse = [&]() {
            const auto eligible = runtime.QueryContextPredicate(program, eligibleId, reverseArgs, Policy());
            const auto trigger = runtime.CheckContextProgram(program, reverseArgs, Policy());
            return std::pair{eligible.outcome, trigger.outcome};
        };
        const auto state = [&]() {
            const auto [eligible, trigger] = inspectReverse();
            std::ostringstream info;
            info << "tick=" << runtime.Query().Tick() << " sender=" << inspector.Name(peer) << " recipient=" << inspector.Name(player_)
                 << " balance=" << inspector.Text(balance(peer)) << " cost=" << inspector.Text(price)
                 << " eligible=" << outcomeName(eligible) << " trigger=" << outcomeName(trigger);
            return info.str();
        };
        const auto baseline = state();
        std::cout << "PLAYER_OFFER_CHECKPOINT stage=before_reverse_save " << baseline << std::endl;
        Require(static_cast<bool>(storage.Save(runtime, saved)), "cannot save before reverse request");
        const auto restoreBranch = [&](const char* stage) {
            Require(static_cast<bool>(storage.Load(runtime, saved)), std::string("cannot load reverse branch: ") + stage);
            ResetDecisionContext();
            OpenDecisions();
            rebuild();
            const auto observed = state();
            std::cout << "PLAYER_OFFER_CHECKPOINT stage=" << stage << ' ' << observed << std::endl;
            Require(observed == baseline, std::string(stage) + ": reverse preflight changed after load: " + baseline + " -> " + observed);
            Require(select(peer) && pending(player_, peer).id == outgoing.id && !pending(peer, player_).id && !offers_.FindRow(request),
                std::string(stage) + ": checkpoint lost outbox, retained reverse receipt or retained old action");
        };
        const auto incoming = [&](const char* stage, bool expectBlocked = false) -> apps::DiplomacyOffers::PendingOffer {
            const auto observed = state();
            const auto revisionBefore = session_->World().Revision();
            const auto result = runtime.ApplyContextProgram(program, std::nullopt, reverseArgs, runtime.Query().Tick(), Policy());
            using Status = runtime::SemanticTransactionStatus;
            const auto outcome = result.status == Status::Committed ? "Committed" :
                result.status == Status::PreconditionRejected ? "PreconditionRejected" :
                result.status == Status::EffectsRejected ? "EffectsRejected" :
                result.status == Status::CommitRejected ? "CommitRejected" : "Other";
            std::ostringstream detail;
            detail << "stage=" << stage << ' ' << observed << " outcome=" << outcome << '(' << static_cast<int>(result.status)
                   << ") precondition=" << outcomeName(result.precondition.outcome)
                   << " commit=" << (!result.commit ? "none" : !*result.commit ? "rejected" : result.commit->Changed() ? "changed" : "unchanged")
                   << " revision=" << revisionBefore << "->" << session_->World().Revision()
                   << " predicate_detail=" << result.precondition.message << " effect_detail=" << result.effects.message;
            std::cout << "PLAYER_OFFER_SUBMIT " << detail.str() << std::endl;
            if (expectBlocked)
            {
                Require(result.status == Status::PreconditionRejected && result.precondition.outcome == Outcome::NoMatch &&
                    !result.commit && revisionBefore == session_->World().Revision(), detail.str());
                return {};
            }
            Require(result && result.commit && result.commit->Changed(), detail.str());
            rebuild();
            const auto item = pending(peer, player_);
            Require(item.id && item.accept && item.reject && !item.cancel, "missing incoming offer buttons");
            return item;
        };
        restoreBranch("reject_post_load");
        const auto first = incoming("reject_branch_send");
        click("button_diploaction", first.accept);
        Require(offerPreview_ && offerPreview_->agree == first.accept && offerPreview_->decline == first.reject,
            "answer dialog did not freeze both options for one offer");
        std::string message;
        Require(passage_.Submit(grant(true), runtime, player_, peer, Policy(), message), message);
        rebuild();
        Require(offerPreview_ && !offerPreview_->canAgree && offerPreview_->canDecline,
            "changed passage terms did not disable acceptance independently of timely rejection");
        click("DeclineButton");
        const auto rejected = finish();
        Require(!pending(peer, player_).id && pending(player_, peer).id == outgoing.id, "wrong offer rejected: " + rejected);
        Require(passage_.Submit(grant(false), runtime, player_, peer, Policy(), message), message);
        const auto revision = session_->World().Revision();
        Require(!offers_.Execute(first.accept, runtime, player_, peer, Policy(), message)
            && session_->World().Revision() == revision, "stale answer mutated a rejected offer");
        Require(runtime.CheckContextProgram(program, args(peer, player_), Policy()).outcome == Outcome::NoMatch,
            "rejection cleared the same-direction dispatch cooldown");
        if (checkResend)
        {
            const auto startTick = runtime.Query().Tick();
            const auto advance = [&](unsigned hours) {
                std::uint64_t completed = 0;
                const bool ok = host::AdvanceWorldClock(runtime, apps::NativeWorldClockBinding(), hours, completed, message);
                Require(ok && completed == hours, "real clock stopped at tick " + std::to_string(runtime.Query().Tick()) + ": " + message);
            };
            for (unsigned day = 1; day <= 7; ++day)
            {
                advance(24);
                std::cout << "PLAYER_OFFER_CLOCK elapsed_hours=" << day * 24 << " tick=" << runtime.Query().Tick() << std::endl;
            }
            Require(runtime.Query().Tick() - startTick == 168 && inspectReverse() == std::pair{Outcome::Match, Outcome::NoMatch},
                "unexpected dispatch boundary: " + state());
            incoming("resend_T_plus_168", true);
            advance(1);
            Require(runtime.Query().Tick() - startTick == 169, "dispatch test did not advance to T+169");
            const auto replacement = incoming("resend_T_plus_169");
            const auto beforeStale = session_->World().Revision();
            for (const auto stale : {first.accept, first.reject})
                Require(!offers_.Execute(stale, runtime, player_, peer, Policy(), message)
                    && session_->World().Revision() == beforeStale, "old answer mutated the replacement offer");
            const auto createdUnits = [&](kernel::EntityId offer) {
                const auto* value = inspector.Field(offer, "dillen.diplomacy.offer_state", "created_units");
                const auto* units = value ? std::get_if<std::int64_t>(&value->data) : nullptr;
                Require(units && *units >= 0, "missing authoritative request_access timestamp: " + std::to_string(offer.value));
                return *units;
            };
            const auto firstUnits = createdUnits(first.id);
            const auto replacementUnits = createdUnits(replacement.id);
            Require(first.id != replacement.id && replacementUnits - firstUnits == 169 && pending(peer, player_).id == replacement.id
                && inspector.Text(inspector.Field(first.id, "dillen.diplomacy.offer_state", "status")) == "rejected",
                "unexpected request_access receipts: old=" + std::to_string(first.id.value) + "@" + std::to_string(firstUnits)
                + " new=" + std::to_string(replacement.id.value) + "@" + std::to_string(replacementUnits));
            std::cout << "PLAYER_OFFER_RESEND passed old_offer=" << first.id.value << " new_offer=" << replacement.id.value
                      << " elapsed_calendar_hours=" << replacementUnits - firstUnits << " stale_accept_and_reject=no_mutation" << std::endl;
        }
        restoreBranch("accept_post_load");
        const auto second = incoming("accept_branch_send");
        click("button_diploaction", second.accept);
        click("AgreeButton");
        const auto accepted = finish();
        Require(!pending(peer, player_).id && pending(player_, peer).id == outgoing.id && grant(false),
            "accept did not grant directed access for the exact incoming offer: " + accepted);
        decisions_.Close();
        ResetOffers();
        frontend_.ResetInput();
        std::cout << "PLAYER_DIPLOMACY_OFFERS target=" << diplomacy_.Tag(peer.value)
            << " native_draft_cancel/send/reload/recheck/reject/stale/accept=pass" << std::endl;
    }
    void VerifyDiplomaticAction(const std::vector<std::string>& checkTags)
    {
        OpenDecisions();
        RebuildPanels();
        frontend_.Layout();
        for (const auto& tag : checkTags)
        {
            const auto id = apps::NativeWorldInspector(*session_).Country(tag);
            if (!id || id == player_) continue;
            gui::GuiActionEvent select;
            select.phase = gui::GuiActionPhase::Click;
            select.action = "diplomacy.country";
            select.sourceListName = "country_listbox";
            select.itemId = id.value; select.hasItemId = true;
            Handle(select);
            if (std::none_of(passage_.Rows().begin(), passage_.Rows().end(), [](const auto& row) { return row.enabled; })) continue;
            persistence::RuntimePersistenceService persistence;
            std::vector<std::uint8_t> before;
            Require(static_cast<bool>(persistence.Save(session_->Runtime(), before)), "could not save before testing revoke");
            std::string message;
            if (passage_.Rows().front().grantsAccess)
            {
                std::vector<apps::DiplomacyList::Row> visible;
                apps::AppendPassageRows(visible, passage_);
                Require(visible.empty(), "a one-sided grant is masquerading as an offer in the player menu");
                Require(passage_.Submit(passage_.Rows().front().id, session_->Runtime(), player_, id, Policy(), message), message);
                RebuildPanels();
            }
            Require(passage_.Rows().size() == 1 && !passage_.Rows().front().grantsAccess, "issued access is not revocable");
            const auto revoke = passage_.Rows().front();
            const auto revision = session_->World().Revision();
            Require(ClickDiplomaticActionRow(revoke.id) && operation_.valid(), "native revoke row did not dispatch");
            const auto result = operation_.get();
            RebuildPanels();
            Require(result == revoke.title && session_->World().Revision() > revision && passage_.Rows().size() == 1 &&
                passage_.Rows().front().grantsAccess && passage_.Rows().front().id != revoke.id, "revoke did not retire the selected row");
            Require(static_cast<bool>(persistence.Load(session_->Runtime(), before)), "could not restore the passage check");
            ResetOffers();
            decisions_.Close();
            frontend_.ResetInput();
            std::cout << "PLAYER_DIPLOMACY_COMMIT target=" << tag << " direct_grant_not_listed=pass native_revoke=pass restore=pass" << std::endl;
            return;
        }
        throw std::runtime_error("no checked country with eligible diplomatic passage command");
    }
    void OpenDecisions()
    {
        Require(Ready(), "world not ready");
        tabs_.Close();
        std::string message;
        Require(BindDecisionPanel(decisions_, player_, message), message);
        const auto asset = std::find_if(assets_.begin(), assets_.end(), [](const auto& value) {
            return value.canonicalName == "dillen.presentation.player_decisions.panel";
        });
        diplomaticDeclaration_ = &*asset;
        ResetOffers();
        const auto offers = std::find_if(assets_.begin(), assets_.end(), [](const auto& value) {
            return value.canonicalName == "dillen.presentation.diplomacy.offers";
        });
        Require(offers != assets_.end(), "Missing offers GUI query declaration");
        offerDeclaration_ = &*offers;
        diplomacy_.Bind(frontend_.Interpreter(), *session_, *asset, player_);
        passage_.Close();
        passageTarget_ = {};
        passagePublication_.reset();
        frontend_.ExtendText(decisions_.TextRepertoire());
        frontend_.data.Set("app.menu", false);
    }
    void RebuildPanels()
    {
        if (Busy()) return;
        if (!decisions_.IsOpen() && offerDeclaration_) ResetOffers();
        frontend_.extraWidgets = province_.ResolveWidgets(frontend_.Context(frontend_.data));
        frontend_.extraText = province_.BuildTextCommands(frontend_.Context(frontend_.data));
        frontend_.images = province_.PictureBindings();
        frontend_.maskedSprites.clear();
        for (const auto& flag : province_.FlagBindings())
            if (flag.available) frontend_.maskedSprites.push_back({flag.widget, flag.texturePath});
        const auto factory = [this](const auto& data) { return frontend_.Context(data); };
        if (decisions_.IsOpen())
            diplomacy_.Refresh(*session_, frontend_.localize, localisation_, decisions_.ViewData());
        auto widgets = decisions_.ResolveWidgets(factory);
        auto text = decisions_.BuildTextCommands();
        if (decisions_.IsOpen())
        {
            const auto target = diplomacy_.Selected();
            const auto stamp = session_->Runtime().Query().Stamp().publication;
            std::string message;
            if (target != passageTarget_)
            {
                passage_.Close();
                if (target) Require(passage_.Open(*diplomaticDeclaration_, localisation_, session_->Runtime(),
                    player_, target, Policy(), message), message);
                passageTarget_ = target;
                passagePublication_ = stamp;
            }
            else if (target && passagePublication_ != stamp)
            {
                Require(passage_.Refresh(session_->Runtime(), Policy(), message), message);
                passagePublication_ = stamp;
            }
            std::vector<apps::DiplomacyList::Row> actions;
            apps::AppendPassageRows(actions, passage_);
            AppendOffers(actions, target, stamp);
            diplomacy_.Append(widgets, text, actions, factory);
            for (const auto& widget : widgets)
            {
                if (!widget.visible || !widget.definition) continue;
                const bool rowFlag = (widget.listName == "country_listbox" && widget.definition->name == "country_icon")
                    || (widget.listName == "diplomacy.members" && widget.definition->name == "faction_button")
                    || (widget.listName == "diplomacy.alignment" && widget.definition->name == "alignment_button");
                const auto* goal = widget.definition->name == "wargoal_flag"
                    ? diplomacy_.GoalRow(widget.listName, widget.listItemId) : nullptr;
                if (!rowFlag && !goal && widget.definition->name != "country_flag") continue;
                const auto tag = goal ? (widget.listName == "goals_by_us" ? goal->receiverTag : goal->actorTag)
                    : diplomacy_.Tag(rowFlag ? widget.listItemId : target.value);
                if (tag.empty()) continue;
                const auto path = startSelection_.FlagPath(tag);
                if (fs::is_regular_file(path)) frontend_.maskedSprites.push_back({widget, path});
            }
        }
        frontend_.extraWidgets.insert(frontend_.extraWidgets.end(), widgets.begin(), widgets.end());
        frontend_.extraText.insert(frontend_.extraText.end(), text.begin(), text.end());
        const auto notices = topbarReadings_.ResolveNotices(frontend_.data, frontend_.Context(frontend_.data));
        frontend_.extraWidgets.insert(frontend_.extraWidgets.end(), notices.begin(), notices.end());
        if (Ready() && tabs_.IsOpen()) tabs_.Append(frontend_, *session_, player_);
    }
    gui::GuiLayoutContext EventContext()
    {
        auto context = frontend_.Context(panel_.Data());
        const auto base = context.conditionEvaluator;
        const auto tag = frontend_.data.ResolveText("app.player");
        context.conditionEvaluator = [this, base, tag](auto expression) { return groups_.Contains(expression) ? groups_.Matches(expression, tag) : base(expression); };
        return context;
    }
    void OpenEvent(const std::string& identity, const std::optional<runtime::PendingContextCall>& pending = {})
    {
        Require(Ready(), "world not ready");
        std::vector<std::pair<std::shared_ptr<const parser::NativeSourceDocument>, std::size_t>> matches;
        for (const auto& document : session_->NativeSources())
            for (std::size_t index = 0; index < document->interactions.size(); ++index)
                if (document->interactions[index].identity == identity && document->interactions[index].layout.identityNamespace == "dillen.events")
                    matches.emplace_back(document, index);
        Require(matches.size() == 1, "当前正式世界未唯一登记此事件: " + identity);
        const auto& interaction = matches.front().first->interactions[matches.front().second];
        Require(interaction.layout.subjectEntityType == "dillen.country", "此入口需要显式国家主体，不能猜省份事件主体");
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, player_.value, {}};
        for (const auto& role : interaction.layout.contextRoles)
            if (role.name == "world") arguments.roles.push_back(std::vector<kernel::MechanismReference>{
                {kernel::MechanismReferenceKind::Entity, kernel::StableEntityTypeId("dillen.world.state").value, apps::NativeWorldClockBinding().entity.value}});
            else arguments.roles.push_back(std::nullopt);
        if (pending) arguments = pending->arguments;
        std::string message;
        CancelEventWindowMove();
        Require(eventWindow_.Bind(frontend_.Interpreter(), "EventWindow"), "missing EventWindow");
        Require(frontend_.Interpreter().ValidateWindowSprites("EventWindow", EventContext(), message), message);
        Require(panel_.Open(matches.front().first, matches.front().second,
            {"event", "EventWindow", "event_options", "event.options", "event.choose", false, false, "", "", pending ? pending->sequence : 0},
            std::move(arguments), message), message);
        panel_.Refresh(session_->Runtime(), Policy());
        std::string eventText = Localize(panel_.Data().ResolveText("event.fields.title"))
            + Localize(panel_.Data().ResolveText("event.fields.desc"));
        if (const auto* options = panel_.Data().FindList("event.options"))
            for (const auto& option : options->items)
                for (const auto& field : option.fields) eventText += Localize(gui::GuiDataValueToText(field.second));
        frontend_.ExtendText(eventText);
        eventList_ = {};
        CloseOfferDialog();
        frontend_.data.Set("app.menu", false);
        console_.Close(); frontend_.data.Set("app.console", false);
        Status(panel_.Message());
        RebuildEvent();
        frontend_.Layout();
    }
    bool EventWindowOnTop() const
    {
        return !Busy() && panel_.Data().ResolveBool("event.open") && frontend_.data.ResolveBool("app.event_modal")
            && !frontend_.data.ResolveBool("app.console") && !frontend_.data.ResolveBool("app.overwrite")
            && !frontend_.data.ResolveBool("app.start_page") && !frontend_.data.ResolveBool("app.menu")
            && !frontend_.data.ResolveBool("app.save_page");
    }
    void CancelEventWindowMove()
    {
        if (!eventWindow_.IsMoving()) return;
        eventWindow_.EndMove();
        SDL_CaptureMouse(false);
    }
    bool RouteEventWindowInput(const SDL_Event& event, const apps::PlayerUiViewport& viewport)
    {
        if (!eventDragPress_ && !frontend_.data.ResolveBool("app.event_modal")) return false;
        const auto windowId = SDL_GetWindowID(window_);
        if (event.type == SDL_EVENT_QUIT || ((event.type == SDL_EVENT_WINDOW_FOCUS_LOST
            || event.type == SDL_EVENT_WINDOW_HIDDEN || event.type == SDL_EVENT_WINDOW_MINIMIZED) && event.window.windowID == windowId)
            || (event.type == SDL_EVENT_KEY_DOWN && (event.key.key == SDLK_ESCAPE || event.key.scancode == SDL_SCANCODE_GRAVE)))
        {
            CancelEventWindowMove();
            return false;
        }
        const bool motion = event.type == SDL_EVENT_MOUSE_MOTION;
        const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        const bool up = event.type == SDL_EVENT_MOUSE_BUTTON_UP;
        if (!motion && !down && !up) return eventWindow_.IsMoving() && event.type == SDL_EVENT_MOUSE_WHEEL;
        const auto source = motion ? event.motion.windowID : event.button.windowID;
        if (source && source != windowId) return true;
        if (eventWindow_.IsMoving() && (!EventWindowOnTop() || !(SDL_GetWindowFlags(window_) & SDL_WINDOW_MOUSE_CAPTURE)))
            CancelEventWindowMove();
        const int horizontal = viewport.Logical(motion ? event.motion.x : event.button.x);
        const int vertical = viewport.Logical(motion ? event.motion.y : event.button.y);
        const bool left = !motion && event.button.button == SDL_BUTTON_LEFT;
        if (eventWindow_.IsMoving())
        {
            if ((motion || (left && up)) && eventWindow_.MoveTo(horizontal, vertical))
            {
                RebuildEvent();
                frontend_.Layout();
            }
            if (!left || !up) return true;
        }
        if (left && up && eventDragPress_)
        {
            CancelEventWindowMove();
            eventDragPress_ = false;
            return true;
        }
        if (!left || !down) return false;
        eventDragPress_ = false;
        if (!EventWindowOnTop() || dragging_ || !eventWindow_.BeginMove(frontend_.modalWidgets, horizontal, vertical)) return false;
        eventDragPress_ = true;
        frontend_.ResetInput();
        if (SDL_GetMouseFocus() != window_) eventWindow_.EndMove();
        else if (!SDL_CaptureMouse(true) || !(SDL_GetWindowFlags(window_) & SDL_WINDOW_MOUSE_CAPTURE)) CancelEventWindowMove();
        return true;
    }
    void RebuildEvent()
    {
        if (eventWindow_.IsMoving() && !EventWindowOnTop()) CancelEventWindowMove();
        if (Busy()) return;
        frontend_.data.Set("app.event_modal", panel_.Data().ResolveBool("event.open"));
        const auto context = EventContext();
        frontend_.modalWidgets = panel_.ResolveWidgets(eventWindow_, context, eventList_, frontend_.Input());
        frontend_.modalText = panel_.BuildTextCommands(eventWindow_, context, eventList_);
        for (auto& widget : frontend_.modalWidgets) widget.zOrder += 5000;
        for (auto& text : frontend_.modalText) text.zOrder += 5000;
        if (Ready() && !frontend_.data.ResolveBool("app.event_modal"))
        {
            if (sharing_.IsOpen()) sharing_.Append(frontend_);
            else if (expedition_.IsOpen()) expedition_.Append(frontend_, *session_, player_);
            else if (licence_.IsOpen()) licence_.Append(frontend_);
            else if (warChoice_.IsOpen()) warChoice_.Append(frontend_);
        }
    }
    apps::PlayerFrontend frontend_;
    apps::PlayerPanelTabs tabs_;
    std::vector<presentation_contract::PresentationAsset> assets_;
    presentation::LocalisationCsvCatalog localisation_;
    presentation::DebugConsole console_;
    gui::GuiConditionGroups groups_;
    adapter::GuiQueryPublisher publisher_;
    apps::PlayerTopbarReadings topbarReadings_;
    adapter::NativeInteractionPanel panel_;
    apps::PlayerProvincePanel province_;
    apps::PlayerDecisionPanel decisions_;
    apps::PlayerDiplomacyView diplomacy_;
    apps::DiplomacyPassage passage_;
    apps::DiplomacyOffers offers_;
    apps::SharingDialog sharing_;
    apps::ExpeditionDialog expedition_;
    apps::DiplomacyLicenceDialog licence_;
    apps::WarChoiceDialog warChoice_;
    std::optional<apps::SharingDialog::StopPrompt> stopSharing_;
    std::vector<apps::DiplomacyList::Row> parameterRows_;
    std::vector<apps::ParameterReceipts::Row> parameterReceipts_;
    std::optional<apps::ParameterReceipts::Row> receiptPreview_;
    const presentation_contract::PresentationAsset* offerDeclaration_ = nullptr;
    kernel::EntityId offerTarget_;
    std::optional<std::uint64_t> offerPublication_;
    std::string offerIssue_;
    std::optional<apps::DiplomacyOffers::Dialog> offerPreview_;
    const presentation_contract::PresentationAsset* diplomaticDeclaration_ = nullptr;
    kernel::EntityId passageTarget_;
    std::optional<std::uint64_t> passagePublication_;
    apps::PlayerDecisionPanel decisionNotifications_;
    std::string decisionNotificationDiagnostic_;
    bool loadingSave_ = false;
    apps::NativeMapLabels labels_;
    apps::PlayerTopbarFlag topbarFlag_;
    gui::GuiWindowRuntime eventWindow_;
    bool eventDragPress_ = false;
    gui::GuiListRuntimeState eventList_;
    std::unique_ptr<host::StandaloneSession> session_;
    host::StandaloneSession::Prepared prepared_;
    kernel::EntityId confirmingPlayer_;
    bool warmingMenu_ = false;
    std::string lastLoadingTitle_;
    std::unique_ptr<apps::NativeMapView> map_;
    std::future<Loaded> loading_;
    std::future<std::string> operation_;
    std::mutex progressMutex_;
    std::string loadingPhase_;
    std::string loadingFailure_;
    std::string loadingDate_;
    std::optional<fs::path> overwritePath_;
    std::set<std::uint64_t> presentedCalls_;
    kernel::EntityId player_, inspected_;
    apps::PlayerStartSelection startSelection_;
    bool preview_ = false, presentationOnly_ = false, startCountryValid_ = false;
    std::string previewDate_;
    std::vector<std::string> startupNotes_;
    std::set<fs::path> missingStartFlags_;
    SDL_Window* window_ = nullptr;
    SDL_Window* shell_ = nullptr;
    bool backgroundCheck_ = false;
    SDL_GLContext shellContext_ = nullptr;
    bool running_ = true, paused_ = true, dragging_ = false;
    int speed_ = 1, lastX_ = 0, lastY_ = 0;
    std::chrono::steady_clock::time_point nextTick_{}, loadingStarted_{};
};

}

int main(int count, char** arguments)
{
    bool menuCheck = false, worldCheck = false, historyOnly = false, keepWindow = false, autostart = false;
    bool checkOfferResend = false;
    bool checkEventDrag = false;
    bool checkPanels = false;
    bool checkVictory = false;
    bool checkEconomyDay = false;
    fs::path historySamples;
    std::string date, player;
    std::vector<std::string> checkTags;
    std::vector<std::string> checkBookmarks;
    try
    {
        for (int index = 1; index < count; ++index)
        {
            const std::string argument(arguments[index]);
            if (argument == "--repo-root" && index + 1 < count) fs::current_path(arguments[++index]);
            else if (argument == "--menu-check") menuCheck = true;
            else if (argument == "--check-bookmarks" && index + 1 < count)
            {
                std::istringstream dates(arguments[++index]);
                std::string bookmark;
                while (std::getline(dates, bookmark, ',')) checkBookmarks.push_back(bookmark);
                Require(!checkBookmarks.empty(), "--check-bookmarks needs dates");
            }
            else if (argument == "--world-check") { worldCheck = true; autostart = true; }
            else if (argument == "--check-offer-resend") checkOfferResend = true;
            else if (argument == "--check-panels") { checkPanels = true; autostart = true; }
            else if (argument == "--check-victory") { checkVictory = true; autostart = true; }
            else if (argument == "--check-economy-day") checkEconomyDay = true;
            else if (argument == "--check-event-drag") { checkEventDrag = true; autostart = true; }
            else if (argument == "--history-check" && index + 1 < count)
            {
                historyOnly = true; autostart = true; historySamples = arguments[++index];
            }
            else if (argument == "--keep-window") keepWindow = true;
            else if (argument == "--start") autostart = true;
            else if (argument == "--date" && index + 1 < count) date = arguments[++index];
            else if (argument == "--player" && index + 1 < count) player = arguments[++index];
            else if (argument == "--check-history" && index + 1 < count) historySamples = arguments[++index];
            else if (argument == "--check-tags" && index + 1 < count)
            {
                std::istringstream input(arguments[++index]);
                std::string tag;
                while (std::getline(input, tag, ','))
                {
                    Require(!tag.empty(), "empty country in --check-tags");
                    checkTags.push_back(tag);
                }
            }
            else throw std::runtime_error("usage: dillen_game [--repo-root path] [--start] [--date date] [--player tag] [--menu-check | --check-bookmarks date,... | --history-check table | --world-check | --check-panels | --check-victory] [--check-tags tag,...] [--check-economy-day] [--check-history table] [--check-offer-resend] [--check-event-drag] [--keep-window]");
        }
        const bool runWorldChecks = worldCheck || historyOnly || checkPanels || checkEventDrag || checkVictory;
        Require(!checkVictory || !checkTags.empty(), "--check-victory requires --check-tags");
        Require(checkTags.empty() || runWorldChecks, "--check-tags requires world, panel or history acceptance");
        Require(!checkEconomyDay || !checkTags.empty(), "--check-economy-day requires explicit --check-tags");
        Require(checkBookmarks.empty() || (!menuCheck && !autostart), "bookmark-switch check starts from the real main menu");
        Require(!checkOfferResend || worldCheck, "--check-offer-resend requires --world-check");
        Require(!checkEventDrag || (!menuCheck && !historyOnly), "event drag check requires a player window");
        Require(!historyOnly || (!menuCheck && !worldCheck), "choose one acceptance mode");
        Require(historySamples.empty() || !checkBookmarks.empty() || ((worldCheck || historyOnly || checkPanels) && !date.empty()),
            "history samples require a bookmark sequence or a dated acceptance mode");
        Require(checkTags.empty() || checkTags.size() >= 7, "--check-tags requires at least seven countries");
        Require(fs::exists("Dillen-Game"), "run from repository root or use --repo-root");
        Require(SDL_Init(SDL_INIT_VIDEO), SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        {
            PlayerApplication application;
            application.Initialize(date, player, menuCheck, (menuCheck || runWorldChecks || !checkBookmarks.empty()) && !keepWindow && !checkEventDrag);
            if (autostart) application.Start(date, player, worldCheck);
            else if (!menuCheck) application.PreloadMenu();
            else std::cout << "PLAYER_MENU_READY presentation_check=1" << std::endl;
            application.Draw();
            bool checked = false;
            std::uint64_t frames = 0;
            while (application.Running())
            {
                SDL_Event event;
                while (SDL_PollEvent(&event)) application.Event(event);
                application.Poll();
                if (!checkBookmarks.empty() && !checked)
                {
                    Require(application.LoadingFailure().empty(), application.LoadingFailure());
                    if (application.PreviewReady())
                    {
                        application.VerifyBookmarks(checkBookmarks, historySamples);
                        checked = true;
                        if (!keepWindow) break;
                    }
                }
                if (runWorldChecks && !application.LoadingFailure().empty()) throw std::runtime_error(application.LoadingFailure());
                application.Draw();
                if (menuCheck && ++frames == 6)
                {
                    application.VerifyPresentation();
                    std::cout << "PLAYER_MENU_CHECK passed: native declaration, texture/font resolution, rendered bootstrap" << std::endl;
                    if (!keepWindow) break;
                }
                if (worldCheck && !checked && application.PreviewReady())
                    application.VerifyStartPreview();
                if (runWorldChecks && !checked && application.Ready())
                {
                    if (checkEventDrag) application.VerifyEventWindowDrag();
                    if (checkPanels) application.VerifyNativeTabs(checkEconomyDay ? checkTags : std::vector<std::string>{});
                    if ((checkPanels || checkVictory) && !checkTags.empty()) application.VerifyDiplomacyVictory(checkTags);
                    if (!historySamples.empty()) application.VerifyHistorySamples(historySamples, date);
                    if (worldCheck) application.VerifyReady(checkTags, checkOfferResend);
                    else if (!checkTags.empty() && (!checkVictory || checkPanels || historyOnly)) application.VerifyTopbarCountries(checkTags);
                    if (checkEconomyDay && !checkPanels) application.VerifyEconomyDay(checkTags);
                    checked = true;
                    if (!keepWindow) break;
                }
                if (runWorldChecks && !application.Busy() && !application.Ready() && !application.PreviewReady())
                    throw std::runtime_error("world startup failed; see status log");
                SDL_Delay(2);
            }
        }
        SDL_Quit();
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "DILLEN PLAYER ERROR: " << error.what() << std::endl;
        SDL_Quit();
        return 1;
    }
}
