#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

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
#include "map_labels.hpp"
#include "presentation_sources.hpp"
#include "player_start.hpp"
#include "topbar_flag.hpp"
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

    void Initialize(const std::string& date, const std::string& player, bool presentationOnly = false)
    {
        shell_ = SDL_CreateWindow("Dillen - Loading native presentation", 1600, 900, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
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
            return apps::NativeWorldInspector(*session_).Audit().Summary();
        });
        console_.Register("menu", [this](const auto&) { frontend_.data.Set("app.menu", true); return "Menu opened"; });
        console_.Print("Dillen native player frontend. ~ console / help. This integration is not yet the full merged-round delivery.");
        Status("单人游戏进入原生书签与选国界面；日期和推荐国家取自原生内容，CLI 显式配置保留。");
        SDL_SetWindowTitle(window_, "Dillen - Native Player Frontend");
        RefreshFlags();
        frontend_.Layout();
    }

    void Start(std::string date, std::string player, bool preview = false)
    {
        Require(!Busy(), "a simulation operation is already running");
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
        loadingPhase_.clear();
        paused_ = true;
        presentedCalls_.clear();
        panel_.Close();
        decisions_.Close();
        decisionNotifications_.Close();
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
        loading_ = std::async(std::launch::async, [this, parsed, date, player, preview]() {
            Loaded result;
            result.preview = preview;
            result.date = date;
            auto config = apps::NativeWorldSessionConfig("Dillen-Game", parsed);
            config.eventRetention = runtime::WorldEventRetention::DispatchOnly;
            config.progress = [this](const auto& phase) {
                const std::lock_guard<std::mutex> lock(progressMutex_);
                loadingPhase_ = phase;
                std::cout << "WORLD_LOAD " << phase << std::endl;
            };
            for (auto& source : apps::PlayerPresentationSources()) config.sources.push_back(std::move(source));
            result.session = std::make_unique<host::StandaloneSession>();
            host::StandaloneSessionReport report;
            if (!result.session->Start(config, report))
            {
                std::string message = report.message;
                for (const auto& diagnostic : report.diagnostics) message += "\n" + diagnostic;
                throw std::runtime_error(message);
            }
            if (!preview)
            {
                result.player = apps::NativeWorldInspector(*result.session).Country(player);
                Require(static_cast<bool>(result.player), "国家未登记或标识不唯一: " + player);
                const auto initialized = apps::InitializeNativePlayer(*result.session, result.player);
                Require(static_cast<bool>(initialized), initialized.effects.message);
            }
            config.progress("prepare_map_assets");
            result.map = std::make_unique<apps::NativeMapView>();
            result.map->Bind(*result.session);
            result.map->SetInputExtent(apps::PlayerFrontend::Width, apps::PlayerFrontend::Height);
            return result;
        });
        Status("正在解析内容、构建指定日期的权威世界和准备地图；窗口仍可响应。");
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
    bool Ready() const { return session_ && !Busy() && !preview_; }
    bool PreviewReady() const { return session_ && !Busy() && preview_; }
    SDL_Window* Window() const { return window_; }
    bool Running() const { return running_; }
    const std::string& LoadingFailure() const { return loadingFailure_; }

    void Poll()
    {
        const bool wasLoading = loading_.valid();
        if (loading_.valid())
        {
            const std::lock_guard<std::mutex> lock(progressMutex_);
            if (!loadingPhase_.empty()) frontend_.data.Set("app.status", "正在建立世界: " + loadingPhase_);
        }
        try
        {
            if (loading_.valid() && loading_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            {
                auto loaded = loading_.get();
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
                frontend_.CloseRenderer();
                if (map_) map_->Close();
                CloseShell();
                session_ = std::move(loaded.session);
                map_ = std::move(loaded.map);
                player_ = loaded.player;
                preview_ = loaded.preview;
                previewDate_ = loaded.date;
                inspected_ = {};
                window_ = map_->OpenWindow("Dillen - Native World / Player Interface");
                frontend_.OpenRenderer();
                frontend_.ResetInput();
                frontend_.data.Set("app.menu", false);
                frontend_.data.Set("app.start_page", preview_);
                frontend_.data.Set("app.selection", false);
                Publish();
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - loadingStarted_).count();
                std::cout << "WORLD_READY milliseconds=" << elapsed << " entities=" << session_->World().Entities().All().size()
                    << " revision=" << session_->World().Revision() << std::endl;
                for (const auto& diagnostic : map_->Diagnostics()) std::cout << "MAP_GAP " << diagnostic << std::endl;
                Status(preview_ ? "预览已就绪，时间静止；点国旗或地图所有者选国，Play 确认。未接：CGM、独立场景、存档浏览、胜利条件。"
                    : "世界已就绪；左键选择省份，中键旋转/拖动地图，滚轮缩放。空格暂停/继续；~控制台。");
            }
            if (operation_.valid() && operation_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
            {
                const auto message = operation_.get();
                Publish();
                Status(message);
                nextTick_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000 / speed_);
            }
        }
        catch (const std::exception& error)
        {
            if (wasLoading) loadingFailure_ = error.what();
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
        if (event.type == SDL_EVENT_QUIT) { running_ = false; return; }
        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) { frontend_.ResetInput(); dragging_ = false; SDL_CaptureMouse(false); return; }
        if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_GRAVE && !event.key.repeat)
        {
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
                else if (frontend_.data.ResolveBool("app.event_modal")) { if (!Busy()) panel_.Close(); }
                else frontend_.data.Set("app.menu", !frontend_.data.ResolveBool("app.menu"));
            }
            else if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_SPACE && !event.key.repeat && Ready())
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
            if (event.button.button == SDL_BUTTON_LEFT) frontend_.Press(guiX, guiY);
            else if (event.button.button == SDL_BUTTON_MIDDLE && map_ && !frontend_.Contains(guiX, guiY))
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
                const bool overInterface = frontend_.Contains(guiX, guiY);
                frontend_.Release(guiX, guiY);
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
            else if (event.button.button == SDL_BUTTON_MIDDLE) { dragging_ = false; SDL_CaptureMouse(false); }
        }
        else if (event.type == SDL_EVENT_MOUSE_WHEEL)
        {
            const int currentX = horizontal(event.wheel.mouse_x), currentY = vertical(event.wheel.mouse_y);
            const int guiX = guiViewport.Logical(event.wheel.mouse_x), guiY = guiViewport.Logical(event.wheel.mouse_y);
            const float steps = event.wheel.y * (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1);
            const bool modal = frontend_.data.ResolveBool("app.console") || frontend_.data.ResolveBool("app.menu")
                || frontend_.data.ResolveBool("app.overwrite") || frontend_.data.ResolveBool("app.event_modal");
            if (!modal && !Busy() && province_.ScrollAt(guiX, guiY, -static_cast<int>(std::lround(steps))))
                RebuildPanels();
            else if (!modal && !Busy() && decisions_.ScrollAt(guiX, guiY, static_cast<int>(std::lround(steps))))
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
            frontend_.ResetInput();
            RebuildPanels();
            RebuildEvent();
            frontend_.Layout();
        }
    }

    void Draw()
    {
        SyncViewport();
        int width = 0, height = 0;
        SDL_GetWindowSizeInPixels(window_, &width, &height);
        if (width <= 0 || height <= 0) { SDL_Delay(20); return; }
        if (map_)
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
        frontend_.Draw(width, height);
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
            ClickStartWidget("shield", index + 1);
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
        ClickStartWidget("play_button");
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

    void VerifyReady(const std::vector<std::string>& checkTags)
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
        Draw();
        std::cout << "PLAYER_MAP_INPUT passed: Event middle-button pixel drag/release, right-button ignored, wheel, modal blocking, 1280x720 coordinates, camera restored" << std::endl;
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
        for (const auto& diagnostic : labels_.Diagnostics()) std::cout << "PLAYER_MAP_LABEL_DIAGNOSTIC " << diagnostic << std::endl;
        map_->ResetCamera();
        Draw();
        Require(labels_.Opacity() > 0.0, "province names disappeared instead of fading out");
        labelDeadline = SDL_GetTicks() + 5000;
        while (labels_.Opacity() > 0.0 && SDL_GetTicks() < labelDeadline) { SDL_Delay(16); Draw(); }
        Require(labels_.Opacity() == 0.0 && labels_.DrawnLabels() == 0, "province label fade-out did not finish");
        std::cout << "PLAYER_MAP_LABELS passed: native tahoma_60 face, unfolded-only time fade, fixed screen size, globe fade-out" << std::endl;
        OpenDecisions();
        RebuildPanels();
        frontend_.Layout();
        Draw();
        std::cout << "PLAYER_DECISION_VIEW entries=" << decisions_.Entries().size()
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
        std::cout << "PLAYER_WINDOW_CHECK passed: native menu, typed queries, province/Decision views, shared textured map, player identity, read-only display and save/reload. Other merged-round panels are pending." << std::endl;
    }
    void VerifyTopbar(const std::vector<std::string>& checkTags)
    {
        const auto revision = session_->World().Revision();
        const auto tick = session_->World().Tick();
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
        Require(frontend_.data.ResolveBool("player.ic_available.available"), "new-game usable IC was not calculated before the first tick");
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
            frontend_.Move(found->rect.x + found->rect.width / 2, found->rect.y + found->rect.height / 2);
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
            verifyReading("player.officers_ratio", inspector.Field(country, "dillen.country.officers", "ratio"));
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
        std::cout << "PLAYER_TOPBAR_MULTICOUNTRY_CHECK subjects=" << subjects.size()
            << " integrity=pass reload=pass incomplete_countries=" << incomplete << std::endl;
        VerifyPoliticalInitialization(tags);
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
        std::size_t computedDiplomacy = 0, missingSpies = 0;
        std::map<std::string, std::size_t> computedProduction, positiveProduction;
        for (const auto country : inspector.Entities("dillen.country"))
        {
            const auto* amounts = inspector.Field(country, "dillen.country.stockpiles", "amounts");
            if (amounts) stocks.emplace_back(country, *amounts);
            const auto* supplies = inspector.Field(country, "dillen.country.startup_supplies", "receipt");
            const auto suppliesStatus = inspector.Text(inspector.Member(supplies, "status"));
            const auto* supplyBalance = inspector.Member(amounts, "supplies");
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
            Require(static_cast<bool>(session_->Runtime().ApplyContextProgram(kernel::StableContextProgramId(program),
                std::nullopt, arguments, session_->World().Tick(), policy)), "topbar initializer retry failed");
        for (const auto& entry : stocks)
        {
            const auto* current = inspector.Field(entry.first, "dillen.country.stockpiles", "amounts");
            Require(current && *current == entry.second, "initializer retry reset a country inventory");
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
            && labelAsset->properties.at("visibility") == "flat_map" && labelAsset->content.size() == 1,
            "province names must not return to the temporary two-size zoom bands");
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
        ClickStartWidget("single_player_button");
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
        ClickStartWidget("bookmark", selectedBookmark);
        Require(frontend_.data.ResolveText("input.date") == startSelection_.Bookmarks()[selectedBookmark - 1].date,
            "bookmark date must come from native content");
        const auto selectedCountry = startSelection_.Bookmark().countries.size() > 1 ? std::uint64_t{2} : std::uint64_t{1};
        ClickStartWidget("shield", selectedCountry);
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
        ClickStartWidget("back_button");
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
        std::unique_ptr<host::StandaloneSession> session;
        std::unique_ptr<apps::NativeMapView> map;
        kernel::EntityId player;
        bool preview = false;
        std::string date;
    };
    void ClickStartWidget(const std::string& name, std::optional<std::uint64_t> item = {})
    {
        frontend_.Layout();
        const auto& widgets = frontend_.Widgets();
        const auto found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
            return widget.visible && widget.enabled && widget.definition && widget.definition->name == name
                && (!item || widget.listItemId == *item);
        });
        Require(found != widgets.end(), "native start action not available: " + name);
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
        Require(!Busy(), "world preview is still loading");
        Require(!session_ || preview_, "returning an active game to country selection is not implemented");
        frontend_.data.Set("app.menu", false);
        frontend_.data.Set("app.start_page", true);
        paused_ = true;
        PublishStartSelection();
        if (!presentationOnly_ && (!PreviewReady() || previewDate_ != startSelection_.Date()))
            Start(startSelection_.Date(), startSelection_.Player(), true);
    }
    void ConfirmStart()
    {
        Require(PreviewReady() && previewDate_ == startSelection_.Date(), "selected date preview is not ready");
        PublishStartSelection();
        Require(startCountryValid_, "selected country is missing or inactive in this world");
        const auto selected = apps::NativeWorldInspector(*session_).Country(startSelection_.Player());
        const auto initialized = apps::InitializeNativePlayer(*session_, selected);
        Require(static_cast<bool>(initialized), initialized.effects.message);
        player_ = selected;
        preview_ = false;
        frontend_.data.Set("app.start_page", false);
        frontend_.data.Set("app.menu", false);
        frontend_.maskedSprites.clear();
        Publish();
        RefreshFlags();
        Status("已确认玩家国家；沿用预览世界，不重建、不推进时间。");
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
            return binding.widget.listName == "start.countries" || binding.widget.listName == "start.selected_country";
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
        frontend_.data.Set("app.playback", std::string(paused_ ? "已暂停" : "运行中") + " / " + std::to_string(speed_) + "×");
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
    }
    void Handle(const gui::GuiActionEvent& event)
    {
        if (event.phase == gui::GuiActionPhase::Click && event.action == "status.notice")
        {
            if (!console_.IsOpen()) console_.Toggle();
            Status(topbarReadings_.Notice(event.itemId));
            frontend_.data.Set("app.console", true);
            return;
        }
        const auto& name = event.action;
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
            Require(!Busy() && event.hasItemId, "bookmark selection unavailable");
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
        else if (name == "app.decisions") OpenDecisions();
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
        else if (name.rfind("panel.", 0) == 0) Status("该正式面板仍在本轮接线中，不以占位按钮冒充完成: " + name);
    }
    void BindDecisionPanel(apps::PlayerDecisionPanel& panel, kernel::EntityId country)
    {
        const auto declaration = std::find_if(assets_.begin(), assets_.end(), [](const auto& asset) {
            return asset.canonicalName == "dillen.presentation.player_decisions.panel";
        });
        Require(declaration != assets_.end(), "Decision presentation declaration missing");
        apps::PlayerDecisionPanel::RoleBindings roles;
        roles["world"] = {{kernel::MechanismReferenceKind::Entity,
            kernel::StableEntityTypeId("dillen.world.state").value, apps::NativeWorldClockBinding().entity.value}};
        std::string message;
        Require(panel.Open(frontend_.Interpreter(), *declaration, session_->NativeSources(), localisation_,
            session_->Runtime(), country, roles, Policy(), message), message);
    }
    void RefreshDecisionNotifications(kernel::EntityId country)
    {
        if (!decisionNotifications_.IsOpen() || decisionNotifications_.Player() != country)
            BindDecisionPanel(decisionNotifications_, country);
        else
        {
            std::string message;
            Require(decisionNotifications_.Refresh(session_->Runtime(), Policy(), message), message);
        }
        const auto entries = decisionNotifications_.Entries();
        const auto count = std::count_if(entries.begin(), entries.end(), [](const auto& entry) {
            return entry.registered && entry.visible && entry.enabled && !entry.diagnostic;
        });
        frontend_.data.Set("player.decisions_available", count != 0);
        frontend_.data.Set("player.decisions_available_count", static_cast<std::int64_t>(count));
        std::string names;
        for (const auto& entry : entries)
            if (entry.registered && entry.visible && entry.enabled && !entry.diagnostic)
            {
                if (!names.empty()) names += '\n';
                names += entry.title;
            }
        frontend_.data.Set("player.decisions_list", names);
        frontend_.data.Set("player.decisions_list.available", true);
    }
    void OpenDecisions()
    {
        Require(Ready(), "world not ready");
        BindDecisionPanel(decisions_, player_);
        frontend_.ExtendText(decisions_.TextRepertoire());
        frontend_.data.Set("app.menu", false);
    }
    void RebuildPanels()
    {
        if (Busy()) return;
        frontend_.extraWidgets = province_.ResolveWidgets(frontend_.Context(frontend_.data));
        frontend_.extraText = province_.BuildTextCommands(frontend_.Context(frontend_.data));
        frontend_.images = province_.PictureBindings();
        frontend_.maskedSprites.clear();
        for (const auto& flag : province_.FlagBindings())
            if (flag.available) frontend_.maskedSprites.push_back({flag.widget, flag.texturePath});
        const auto widgets = decisions_.ResolveWidgets([this](const auto& data) { return frontend_.Context(data); });
        const auto text = decisions_.BuildTextCommands();
        frontend_.extraWidgets.insert(frontend_.extraWidgets.end(), widgets.begin(), widgets.end());
        frontend_.extraText.insert(frontend_.extraText.end(), text.begin(), text.end());
        const auto notices = topbarReadings_.ResolveNotices(frontend_.data, frontend_.Context(frontend_.data));
        frontend_.extraWidgets.insert(frontend_.extraWidgets.end(), notices.begin(), notices.end());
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
        frontend_.data.Set("app.menu", false);
        console_.Close(); frontend_.data.Set("app.console", false);
        Status(panel_.Message());
    }
    void RebuildEvent()
    {
        if (Busy()) return;
        frontend_.data.Set("app.event_modal", panel_.Data().ResolveBool("event.open"));
        frontend_.modalWidgets = panel_.ResolveWidgets(eventWindow_, EventContext(), eventList_, frontend_.Input());
        frontend_.modalText = panel_.BuildTextCommands(eventWindow_, EventContext(), eventList_);
        for (auto& widget : frontend_.modalWidgets) widget.zOrder += 5000;
        for (auto& text : frontend_.modalText) text.zOrder += 5000;
    }
    apps::PlayerFrontend frontend_;
    std::vector<presentation_contract::PresentationAsset> assets_;
    presentation::LocalisationCsvCatalog localisation_;
    presentation::DebugConsole console_;
    gui::GuiConditionGroups groups_;
    adapter::GuiQueryPublisher publisher_;
    apps::PlayerTopbarReadings topbarReadings_;
    adapter::NativeInteractionPanel panel_;
    apps::PlayerProvincePanel province_;
    apps::PlayerDecisionPanel decisions_;
    apps::PlayerDecisionPanel decisionNotifications_;
    apps::NativeMapLabels labels_;
    apps::PlayerTopbarFlag topbarFlag_;
    gui::GuiWindowRuntime eventWindow_;
    gui::GuiListRuntimeState eventList_;
    std::unique_ptr<host::StandaloneSession> session_;
    std::unique_ptr<apps::NativeMapView> map_;
    std::future<Loaded> loading_;
    std::future<std::string> operation_;
    std::mutex progressMutex_;
    std::string loadingPhase_;
    std::string loadingFailure_;
    std::optional<fs::path> overwritePath_;
    std::set<std::uint64_t> presentedCalls_;
    kernel::EntityId player_, inspected_;
    apps::PlayerStartSelection startSelection_;
    bool preview_ = false, presentationOnly_ = false, startCountryValid_ = false;
    std::string previewDate_;
    std::set<fs::path> missingStartFlags_;
    SDL_Window* window_ = nullptr;
    SDL_Window* shell_ = nullptr;
    SDL_GLContext shellContext_ = nullptr;
    bool running_ = true, paused_ = true, dragging_ = false;
    int speed_ = 1, lastX_ = 0, lastY_ = 0;
    std::chrono::steady_clock::time_point nextTick_{}, loadingStarted_{};
};

}

int main(int count, char** arguments)
{
    bool menuCheck = false, worldCheck = false, keepWindow = false, autostart = false;
    std::string date, player;
    std::vector<std::string> checkTags;
    try
    {
        for (int index = 1; index < count; ++index)
        {
            const std::string argument(arguments[index]);
            if (argument == "--repo-root" && index + 1 < count) fs::current_path(arguments[++index]);
            else if (argument == "--menu-check") menuCheck = true;
            else if (argument == "--world-check") { worldCheck = true; autostart = true; }
            else if (argument == "--keep-window") keepWindow = true;
            else if (argument == "--start") autostart = true;
            else if (argument == "--date" && index + 1 < count) date = arguments[++index];
            else if (argument == "--player" && index + 1 < count) player = arguments[++index];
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
            else throw std::runtime_error("usage: dillen_game [--repo-root path] [--start] [--date date] [--player tag] [--menu-check | --world-check [--check-tags tag,...]] [--keep-window]");
        }
        Require(checkTags.empty() || worldCheck, "--check-tags is only available for --world-check acceptance");
        Require(checkTags.empty() || checkTags.size() >= 7, "--check-tags requires at least seven countries");
        Require(fs::exists("Dillen-Game"), "run from repository root or use --repo-root");
        Require(SDL_Init(SDL_INIT_VIDEO), SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        {
            PlayerApplication application;
            application.Initialize(date, player, menuCheck);
            application.Draw();
            std::cout << "PLAYER_MENU_READY" << std::endl;
            if (autostart) application.Start(date, player, worldCheck);
            bool checked = false;
            std::uint64_t frames = 0;
            while (application.Running())
            {
                SDL_Event event;
                while (SDL_PollEvent(&event)) application.Event(event);
                application.Poll();
                if (worldCheck && !application.LoadingFailure().empty()) throw std::runtime_error(application.LoadingFailure());
                application.Draw();
                if (menuCheck && ++frames == 6)
                {
                    application.VerifyPresentation();
                    std::cout << "PLAYER_MENU_CHECK passed: native declaration, texture/font resolution, rendered bootstrap" << std::endl;
                    if (!keepWindow) break;
                }
                if (worldCheck && !checked && application.PreviewReady())
                    application.VerifyStartPreview();
                if (worldCheck && !checked && application.Ready())
                {
                    application.VerifyReady(checkTags); checked = true;
                    if (!keepWindow) break;
                }
                if (worldCheck && !application.Busy() && !application.Ready() && !application.PreviewReady())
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
