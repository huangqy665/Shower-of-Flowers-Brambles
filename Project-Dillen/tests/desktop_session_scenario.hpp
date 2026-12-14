#pragma once

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "declared_session.hpp"
#include "desktop_gui.hpp"
#include "desktop_model.hpp"
#include "desktop_profile.hpp"
#include "dillen_gui_session.hpp"
#include "execution_profile.hpp"
#include "file_catalog.hpp"
#include "gui_data.hpp"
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
        Require(!expected.empty() && registered, "empty interaction catalog: " + folder);
        std::cout << "desktop session: " << folder << " files=" << expected.size() << " structured=" << parsed
                  << " registered=" << registered << " unavailable=" << unavailable << std::endl;
    }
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

    void Diagnose() const
    {
        std::cerr << "desktop session: stage=" << stage_ << " available=" << gui_.Available()
                  << " busy=" << Busy() << " tick=" << Text("host.tick");
        for (auto key : {"app.date", "app.speed", "app.tick_interval_ms", "app.screen", "app.world", "app.panel", "app.paused", "host.paused", "app.console",
                         "start.bookmark", "start.date", "start.tag", "start.ready", "start.selected.available", "host.begun", "economy.can_convoy",
                         "province.selected_source_id", "start.map_owner.tag", "host.preview_date", "session.player_tag",
                         "dip.selected_id", "dip.selected_tag", "dip.filter.mode", "diplomacy.country_view",
                         "research.open", "research.folder", "research.committed", "research.error",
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
    std::string ChoosePlayer(const std::string& date, bool openingCountry)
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
        if (openingCountry) select(5494, "Nanjing", "CHI");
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

    bool DragSlider(const Control& thumb, const Control& track)
    {
        Until("idle before dragging " + thumb.Name(), [&] { return !Busy(); });
        int startX = 0, startY = 0, trackX = 0, trackY = 0;
        Require(gui_.Frontend().Locate(thumb.window, thumb.widget, thumb.list, thumb.index, startX, startY),
                "slider thumb not located: " + thumb.Name());
        Require(gui_.Frontend().Locate(track.window, track.widget, track.list, track.index, trackX, trackY),
                "slider track not located: " + track.Name());
        int endX = startX + (trackX - startX) / 2;
        if (endX == startX) endX = trackX;
        const int endY = startY + (trackY - startY) / 2;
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

    std::uint64_t AdvanceAndPause(const Control& pause)
    {
        const auto initial = Tick();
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
        Frame(interval / 2);
        Require(Tick() == initial, "clock advanced before the first full interval");
        for (unsigned hour = 1; hour <= 24; ++hour)
        {
            std::map<std::string, runtime::ExecutionProfileRecord> totals;
            std::optional<runtime::ExecutionProfileSession> execution;
            if (SmokeOption("DILLEN_CLOCK_PROFILE"))
                execution.emplace([&](const runtime::ExecutionProfileRecord& record) {
                    if (record.begin) return;
                    auto& sum = totals[record.stage];
                    ++sum.sequence;
                    sum.elapsedMicroseconds += record.elapsedMicroseconds;
                    if (std::string_view(record.stage).find("parallel_") == 0) sum.subject += record.subject;
                    sum.commands += record.commands;
                });
            const auto start = Clock::now();
            Frame(hour == 1 ? interval / 2 : interval);
            if (execution)
            {
                const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start);
                execution.reset();
                std::cout << "DESKTOP_HOUR hour=" << hour << " elapsed_us=" << elapsed.count() << '\n';
                for (const auto& [name, sum] : totals)
                    std::cout << "DESKTOP_SPAN hour=" << hour << " stage=" << name << " count=" << sum.sequence
                              << " inclusive_us=" << sum.elapsedMicroseconds << " commands=" << sum.commands
                              << " items=" << sum.subject << '\n';
                const auto& report = declared_.Session()->Runtime().LastTickAlgorithms();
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
            Require((SnapshotDay() == day) == (hour < 24), "unexpected day boundary at hour " + std::to_string(hour));
            if (hour == 24)
            {
                const auto& report = declared_.Session()->Runtime().LastTickAlgorithms();
                const auto daily = kernel::StableAlgorithmId("dillen.world.daily_update");
                const auto result = std::find_if(report.invocations.begin(), report.invocations.end(),
                    [&](const auto& entry) { return entry.algorithm == daily; });
                Require(result != report.invocations.end(), "calendar advanced without a daily update");
                Require(static_cast<bool>(*result), "daily update failed: " + result->message);
            }
        }
        Click(pause);
        Until("pause takes effect", [&] { return !Busy() && Flag("host.paused") && Flag("app.paused"); });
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

    void CheckDiplomacy()
    {
        const auto* decisions = Data().FindList("player.decisions.rows");
        Require(decisions && !decisions->empty(), "opening diplomacy has no decision");
        const auto visible = std::find_if(decisions->items.begin(), decisions->items.end(), [](const auto& row) {
            const auto* value = row.Find("visible");
            return value && presentation::gui::GuiDataValueToBool(*value);
        });
        Require(visible != decisions->items.end(), "no visible decision at the opening bookmark");
        const auto* identity = std::get_if<std::string>(visible->Find("identity"));
        Require(identity && !identity->empty(), "decision has no stable identity");
        const auto decision = *identity;
        const auto rowIndex = static_cast<int>(visible - decisions->items.begin());
        const auto* eligible = visible->Find("eligible");
        Require(eligible != nullptr, "decision lacks eligibility");
        const bool canAgree = presentation::gui::GuiDataValueToBool(*eligible);
        const auto title = visible->text;
        const auto beforeManpower = Text("player.manpower");
        const Control dismiss{"DecisionPreview", "EventOptionButton", "decision_preview_controls", 0};
        for (const auto* widget : {"name", "info_icon", "select_button"})
        {
            if (canAgree && std::string_view(widget) == "select_button") continue;
            std::cout << "desktop session: inspecting decision=" << decision << " control=" << widget
                      << " row=" << rowIndex << " eligible=" << canAgree << std::endl;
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
        std::cout << "desktop session: decision " << introduction << " event=" << eventId << " picture=" << picture
                  << " manpower=" << Text("player.manpower") << std::endl;
    }

    void CheckAllocationSlider(std::string_view windowName, std::string_view listName, std::string_view source,
                               std::string_view liveSource, std::string_view fractionKey,
                               std::string_view canMoreKey, std::string_view canLessKey, double scale = 1.0)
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
                const auto number = presentation::gui::GuiDataValueToNumber(*field) / scale;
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
        Click(first);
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
                Require(Flag("division.state.fits") && Flag("division.cost.available") && !Text("division.cost_ic").empty(),
                        "division design has no valid quote: " + Text("division.cost.status"));
                std::cout << "desktop session: designed two brigades IC=" << Text("division.cost_ic")
                          << " MP=" << Text("division.cost_mp") << " time=" << Text("division.cost_time")
                          << " available=" << Text("division.cost.available_mp") << std::endl;
                const bool enough = Data().EvaluateCondition("division.cost.available_mp >= division.cost.total_mp");
                const auto days = Data().ResolveNumber("division.cost.duration");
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
                    deliveryDays_ = days;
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

    void CheckProvinceOrder()
    {
        stage_ = "open province for an on-site order";
        std::uint32_t consumed = 0;
        gui_.Pick(5494, 0, 0, consumed);
        Require(consumed != 0, "province map selection not consumed");
        const Control close{"province_view", "close_button"};
        Until("Nanjing province", [&] { return !Busy() && Flag("province.open") && Visible(close); });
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
        Click(button);
        Until("one new building layer", [&] { return !Busy() && queued() == before + 1; });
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
        Require(player && deliveryDays_ > 1, "missing player or duration for delivery");
        const kernel::EntityId actor{std::get<kernel::MechanismReference>(player->data).value};
        const auto projects = kernel::StableComponentTypeId("dillen.country.projects");
        const auto slot = world.Catalog().ResolveComponentFieldSlot(projects, 1, "production");
        Require(slot.has_value(), "no production slot");
        auto& runtime = world.Runtime();
        const auto* lines = runtime.Query().Components().FindField(actor, projects, *slot);
        Require(lines != nullptr, "no production queue");
        const auto& queue = std::get<Value::List>(lines->data);
        const auto current = std::find_if(queue.begin(), queue.end(), [&](const Value& entry) {
            const auto& row = std::get<Value::Object>(entry.data);
            return std::get<std::int64_t>(row.at("id").data) == static_cast<std::int64_t>(deliveryOrder_);
        });
        Require(current != queue.end(), "division order vanished");
        Value::List ordered;
        ordered.push_back(*current);
        for (auto entry = queue.begin(); entry != queue.end(); ++entry)
            if (entry != current) ordered.push_back(*entry);
        auto& fields = std::get<Value::Object>(ordered[0].data);
        Require(std::get<Value::List>(fields.at("parts").data).size() == 2, "wrong division design");
        fields["progress"] = Value(deliveryDays_ - 0.001);
        kernel::WorldTransaction nearCompletion;
        nearCompletion.commands.push_back(kernel::WorldCommand::SetComponentField(actor, projects, *slot, Value(std::move(ordered))));
        Require(static_cast<bool>(runtime.ApplyImmediate(nearCompletion, Tick())), "could not prepare near-completion case");
        gui_.Invalidate();
        Frame();
    }

    void CheckDelivery()
    {
        stage_ = "place completed division from the desktop queue";
        const auto* roster = Data().FindList("military.roster");
        Require(roster && Data().ResolveNumber("production.placement.count") == 1, "missing completed division");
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
        stage_ = "move selected formation and stop";
        gui_.SetSelectedSource(5539);
        gui_.Action("military.move");
        Frame();
        const auto* route = Data().FindList("military.route");
        std::cout << "desktop session: order=" << Text("military.detail.order") << " waypoints="
                  << (route ? route->size() : 0) << " speed=" << Text("military.detail.speed") << std::endl;
        Require(Text("military.detail.order") == "moving" && route && !route->empty(), "formation order did not produce a route");
        Click({"single_unitpanel", "cancel_order_button"});
        Require(Text("military.detail.order") != "moving", "stop did not clear the movement order");
        Click({"single_unitpanel", "remove_unit_from_selection_button"});
        Require(Text("military.selected") == "0" && !Flag("military.unit.available"), "stale formation after deselection");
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
        InPanel("diplomacy", "topbarbutton_diplo", "country_diplomacy", [&] { CheckDiplomacy(); });
        if (mailSender_) CheckIncomingMail();
        InPanel("production", "topbarbutton_prod", "country_production", [&] {
            BuildQueue();
            CheckBuilders();
            CheckAllocationSlider("country_production", "production_ic", "production.ic.sorted", "production.ic.sorted",
                                  "fraction", "economy.ic_can_move", "economy.ic_can_move");
            Require(Text("production.ic.moving") == "-1", "production slider did not finish its press/release adjustment");
        });
        InPanel("research", "topbarbutton_tech", "country_technology", [&] {
            CheckResearchTabs();
            CheckAllocationSlider("country_technology", "research.leadership_live", "research.leadership_live",
                                  "research.leadership_live", "research.share", "research.can_more", "research.can_less", 32768);
            Require(Flag("research.committed") && Flag("research.dragging", false) && Flag("research.drag_finalizing", false)
                        && Text("research.error").empty(), "leadership slider did not commit cleanly");
        });
        Require(Flag("research.open", false), "research remained open after its close button");
        CheckConsoleFailure();
        InPanel("politics", "topbarbutton_politics", "country_politics", [&] {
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
    double deliveryDays_ = 0;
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
    const bool changeBookmark = !openingCountry || SecondBookmark();
    const auto bookmark = changeBookmark ? Bookmark("1936.1.1") : initialBookmark;
    if (changeBookmark)
    {
        Require(initialBookmark.id != bookmark.id, "1933 and 1936 bookmarks share an ID: " + bookmark.id);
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
    const auto player = ChoosePlayer(bookmark.value, openingCountry);
    Require(player == (openingCountry ? "CHI" : "GER"), "unexpected map selection: " + player);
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
    if (openingCountry) CheckOpeningPanels();
    else InProduction(begun, [&] { convoyId = OrderConvoy(); CheckBuildingSeries(); });

    if (deliveryOrder_) PrepareDelivery();
    const auto saved = AdvanceAndPause(pause);
    if (deliveryOrder_) CheckDelivery();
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
        return slot;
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
            CheckInteractionSources(declared, gui.Profile());
            std::cout << "desktop session: contentRoot=" << gui.Profile().contentRoot << " saveRoot=" << root << std::endl;
            Scenario scenario(declared, gui);
            try { slot = scenario.Run(root, openingCountry); }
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
