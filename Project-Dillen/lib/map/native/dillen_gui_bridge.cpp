#include "dillen_gui_session.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

#include "console_words.hpp"
#include "declared_session.hpp"
#include "desktop_gui.hpp"
#include "desktop_model.hpp"
#include "desktop_profile.hpp"
#include "gui_data.hpp"

namespace dillen::map_native {
namespace {

namespace gui = presentation::gui;
using GuiAction = gui::GuiActionContext;
using Asset = presentation_contract::PresentationAsset;

void Require(bool ok, const std::string& message)
{
    if (!ok) throw std::runtime_error(message.empty() ? "Native GUI operation failed" : message);
}

GuiAction Click(const std::string& name)
{
    GuiAction action;
    action.action = name;
    action.functionName = name;
    action.phase = "click";
    return action;
}

class CaptureBackend final : public gui::GuiBackend
{
public:
    struct Texture
    {
        std::uint32_t id = 0, width = 0, height = 0;
        std::uint64_t revision = 0;
        bool linear = false;
        std::vector<std::uint8_t> pixels;
    };

    bool UploadTexture(std::string_view name, int width, int height,
        const std::vector<std::uint8_t>& rgba, std::string& message, bool linear) override
    {
        message.clear();
        if (name.empty() || width <= 0 || height <= 0
            || static_cast<std::uint64_t>(width) * height * 4 != rgba.size())
        { message = "Invalid GUI texture upload"; return false; }
        const auto key = std::string(name);
        auto found = names.find(key);
        if (found == names.end())
        {
            if (textures.size() >= UINT32_MAX)
            { message = "Too many GUI textures"; return false; }
            Texture texture;
            texture.id = static_cast<std::uint32_t>(textures.size()) + 1;
            textures.push_back(std::move(texture));
            found = names.emplace(key, textures.back().id).first;
        }
        auto& texture = textures[found->second - 1];
        if (texture.width == static_cast<std::uint32_t>(width) && texture.height == static_cast<std::uint32_t>(height)
            && texture.linear == linear && texture.pixels == rgba) return true;
        texture.width = static_cast<std::uint32_t>(width);
        texture.height = static_cast<std::uint32_t>(height);
        texture.linear = linear;
        texture.pixels = rgba;
        ++texture.revision;
        if (++textureRevision == 0) ++textureRevision;
        return true;
    }

    void Draw(const gui::GuiVertexBuffer& buffer, int width, int height, DrawReport& report) override
    {
        report = {};
        if (buffer.VertexCount() > UINT32_MAX || buffer.batches.size() > UINT32_MAX)
            throw std::runtime_error("GUI frame exceeds the native ABI limits");
        if (std::any_of(buffer.vertices.begin(), buffer.vertices.end(), [](float value) { return !std::isfinite(value); }))
            throw std::runtime_error("GUI frame contains a nonfinite transformed vertex");
        auto& next = staging;
        next.clear();
        next.reserve(buffer.batches.size());
        for (const auto& source : buffer.batches)
        {
            std::uint32_t texture = 0;
            if (!source.texture.empty())
            {
                const auto found = names.find(source.texture);
                if (found == names.end()) { ++report.skippedBatches; continue; }
                texture = found->second;
            }
            if (source.firstVertex > buffer.VertexCount() || source.vertexCount > buffer.VertexCount() - source.firstVertex)
                throw std::runtime_error("Invalid GUI vertex batch range");
            dillen_gui_batch batch{};
            batch.texture_id = texture;
            batch.first_vertex = static_cast<std::uint32_t>(source.firstVertex);
            batch.vertex_count = static_cast<std::uint32_t>(source.vertexCount);
            batch.flags = (source.hasClip ? 1u : 0u) | (source.effect.grayscale ? 2u : 0u);
            batch.clip_x = source.clip.x; batch.clip_y = source.clip.y;
            batch.clip_width = source.clip.width; batch.clip_height = source.clip.height;
            std::copy(source.effect.additive.begin(), source.effect.additive.end(), batch.additive);
            std::copy(source.effect.grayscaleWeights.begin(), source.effect.grayscaleWeights.end(), batch.grayscale_weights);
            batch.sampler = static_cast<std::uint32_t>(source.effect.sampler);
            next.push_back(batch);
            ++report.batches;
            report.vertices += source.vertexCount;
        }
        vertices = buffer.vertices;
        batches.swap(next);
        viewportWidth = static_cast<std::uint32_t>(width);
        viewportHeight = static_cast<std::uint32_t>(height);
        ++revision;
    }

    std::map<std::string, std::uint32_t, std::less<>> names;
    std::vector<Texture> textures;
    std::vector<float> vertices;
    std::vector<dillen_gui_batch> batches, staging;
    std::uint32_t viewportWidth = 0, viewportHeight = 0;
    std::uint32_t textureRevision = 0;
    std::uint64_t revision = 0;
};

}

struct GuiSession::Impl
{
    host::DeclaredSession* session = nullptr;
    presentation::GuiAssetCatalog catalog;
    desktop::DesktopProfile profile;
    CaptureBackend backend;
    desktop::DesktopGui frontend;
    std::vector<dillen_gui_cover> covers;
    std::uint64_t coverRevision = 0;
    desktop::DesktopModel model;
    std::string status = "GUI has not been opened";
    std::string modeSource, selectionSource, hoverSource;
    bool available = false, dirty = true;
    bool clockEnabled = false;
    double clockElapsed = 0;
    int mouseX = -1, mouseY = -1;
    std::uint64_t dataRevision = 0, publication = 0, worldRevision = 0, tick = 0;
    host::StandaloneSession* lastWorld = nullptr;
    std::weak_ptr<const runtime::WorldQuerySnapshot> lastSnapshot;

    bool Visible(const std::string& condition)
    {
        return condition.empty() || model.Evaluate(condition, model.Data());
    }

    double ClockInterval()
    {
        if (!session || !session->Session() || !session->HasBegun() || session->IsPaused()
            || profile.intervalSource.empty() || !Visible(profile.tickCondition)) return 0;
        const auto milliseconds = model.Data().ResolveNumber(profile.intervalSource);
        return std::isfinite(milliseconds) && milliseconds > 0 ? milliseconds / 1000.0 : 0;
    }

    void Console(const std::string& line)
    {
        std::string output;
        bool valid = false;
        auto words = host::TokenizeConsoleLine(line, valid);
        if (!valid) output = "Unclosed quoted argument";
        else if (!words.empty())
        {
            auto name = std::move(words.front());
            words.erase(words.begin());
            if (!model.ExecuteConsole(name, words, output) && output.empty()) output = "Command rejected: " + name;
        }
        gui::GuiListModel lines;
        if (const auto* existing = model.Data().FindList(profile.consoleList)) lines = *existing;
        const auto append = [&](const std::string& text) {
            if (text.empty()) return;
            gui::GuiListItem row;
            row.id = lines.empty() ? 1 : lines.items.back().id + 1;
            row.text = text;
            row.fields.emplace("text", text);
            lines.items.push_back(std::move(row));
        };
        append(line); append(output);
        if (lines.size() > 200) lines.items.erase(lines.items.begin(), lines.items.end() - 200);
        model.Data().SetList(profile.consoleList, std::move(lines));
        model.Data().Set(profile.consoleSource, "");
    }

    void Dispatch(const GuiAction& action)
    {
        dirty = true;
        if (!action.action.empty())
        {
            std::string message;
            Require(model.Dispatch(action, message), message);
            return;
        }
        if (action.fallbackOperation != "text_changed" && action.fallbackOperation != "text_submit") return;
        const auto target = action.parameters.find("target"), text = action.parameters.find("text");
        if (target == action.parameters.end() || target->second.empty() || text == action.parameters.end()
            || text->second.size() > 65536) throw std::runtime_error("Invalid native GUI text action");
        model.Data().Set(target->second, text->second);
        if (action.fallbackOperation == "text_submit" && target->second == profile.consoleSource)
            Console(text->second);
    }

    void Input(const desktop::DesktopGuiInput& input, std::uint32_t& consumed)
    {
        std::vector<GuiAction> actions;
        consumed = frontend.Input(input, [&](const GuiAction& action) { actions.push_back(action); }) ? 1u : 0u;
        for (const auto& action : actions)
        {
            // Each event observes a current publication, including a target
            // changed by a preceding event in the same native input call.
            Refresh();
            Dispatch(action);
        }
    }

    void Refresh()
    {
        if (!available) return;
        auto* world = session->Session();
        const auto snapshot = world ? world->Runtime().AcquireQuerySnapshot() : nullptr;
        if (lastWorld != world && !hoverSource.empty()) model.Data().Set(hoverSource, std::int64_t{0});
        if (!dirty && lastWorld == world && lastSnapshot.lock() == snapshot
            && (!snapshot || (publication == snapshot->Publication() && worldRevision == snapshot->Revision()
                && tick == snapshot->Tick()))) return;
        std::string message;
        std::string failure;
        if (!model.Refresh(message))
        {
            if (!dataRevision || profile.recoveryAction.empty()) throw std::runtime_error(message);
            failure = message.empty() ? "Native GUI refresh failed" : message;
            std::string issue;
            if (!model.Dispatch(Click(profile.recoveryAction), issue) || !model.Refresh(issue))
                throw std::runtime_error(failure + "; recovery failed: " + issue);
        }
        lastWorld = world;
        lastSnapshot = snapshot;
        publication = snapshot ? snapshot->Publication() : 0;
        worldRevision = snapshot ? snapshot->Revision() : 0;
        tick = snapshot ? snapshot->Tick() : 0;
        dirty = false;
        const bool enabled = ClockInterval() > 0;
        if (!enabled || enabled != clockEnabled) clockElapsed = 0;
        clockEnabled = enabled;
        ++dataRevision;
        if (!failure.empty()) throw std::runtime_error(failure);
    }
};

GuiSession::GuiSession() : impl_(std::make_unique<Impl>()) {}
GuiSession::~GuiSession() = default;

void GuiSession::Open(host::DeclaredSession& session, const std::vector<Asset>& assets,
    const std::filesystem::path& sessionPath, const std::filesystem::path& contentRoot,
    const std::filesystem::path& saveRootOverride)
{
    GuiSession candidate;
    candidate.Prepare(session, assets, sessionPath, contentRoot, saveRootOverride);
    candidate.Activate();
    impl_ = std::move(candidate.impl_);
}

void GuiSession::Prepare(host::DeclaredSession& session, const std::vector<Asset>& assets,
    const std::filesystem::path& sessionPath, const std::filesystem::path& contentRoot,
    const std::filesystem::path& saveRootOverride)
{
    auto candidate = std::make_unique<Impl>();
    const bool hasView = std::any_of(assets.begin(), assets.end(), [](const auto& asset) { return asset.kind == "desktop_view"; });
    const bool hasSource = std::any_of(assets.begin(), assets.end(), [](const auto& asset) { return asset.kind == "gui_source"; });
    if (!hasView || !hasSource)
    {
        candidate->status = !hasView ? "GUI unavailable: no desktop_view is declared" : "GUI unavailable: no gui_source is declared";
        impl_ = std::move(candidate);
        return;
    }
    Require(session.Session() != nullptr, "Select a world before opening its declared GUI");
    auto& state = *candidate;
    state.session = &session;
    std::string message;
    Require(state.profile.Bind(assets, sessionPath, message, contentRoot), message);
    if (!saveRootOverride.empty())
    {
        Require(saveRootOverride.is_absolute() && std::filesystem::is_directory(saveRootOverride),
            "The host save directory must be an existing absolute directory");
        state.profile.saveRoot = std::filesystem::canonical(saveRootOverride);
    }
    Require(state.catalog.Load(assets, message) == presentation::GuiAssetCatalogStatus::Ok, message);
    std::vector<std::string> names;
    for (const auto& entry : state.profile.windows)
    {
        Require(state.catalog.Interpreter().FindWindow(entry.name) != nullptr,
            "Unknown declared desktop window: " + entry.name);
        names.push_back(entry.name);
    }
    Require(state.frontend.Open(state.catalog, assets, state.profile.contentRoot, message, state.backend), message);
    Require(state.frontend.Preload(names, message), message);
    state.model.SetResourceResolver([owner = &state](std::string_view kind, std::string_view name) {
        return owner->frontend.ResourceMetadata(kind, name);
    });
    // The map bridge already caches and publishes identities/palettes/groups.
    // Retaining DesktopModel's legacy projection would reload static IDs.
    state.model.SetMapProjectionEnabled(false);
    Require(state.model.Bind(session, state.catalog, state.profile.contentRoot, state.profile.saveRoot, message), message);
    auto& data = state.model.Data();
    const auto& existing = data.Conditions();
    std::shared_ptr<gui::GuiConditions> extra;
    const auto prepare = [&](const std::string& expression) {
        if (expression.empty() || (existing && existing->Find(expression))) return;
        if (!extra) extra = std::make_shared<gui::GuiConditions>(existing);
        extra->Prepare(expression);
    };
    prepare(state.profile.tickCondition);
    for (const auto& entry : state.profile.windows) prepare(entry.condition);
    for (const auto* actions : {&state.profile.keys, &state.profile.picks})
        for (const auto& entry : *actions)
        {
            prepare(entry.condition);
            prepare(entry.acceptCondition);
        }
    for (const auto& asset : assets)
        if (asset.kind == "desktop_map")
        {
            for (const auto& [key, value] : asset.properties)
                if (key.size() >= 5 && key.compare(key.size() - 5, 5, "_when") == 0) prepare(value);
            const auto mode = asset.properties.find("mode_source"), selection = asset.properties.find("selection_source");
            if (mode != asset.properties.end()) state.modeSource = mode->second;
            if (selection != asset.properties.end()) state.selectionSource = selection->second;
            const auto hover = asset.properties.find("hover_source");
            if (hover != asset.properties.end() && !hover->second.empty())
            {
                state.hoverSource = hover->second;
                data.Set(state.hoverSource, std::int64_t{0});
            }
        }
    if (extra) data.SetConditions(std::move(extra));
    state.available = true;
    state.status = "GUI ready";
    impl_ = std::move(candidate);
}

void GuiSession::Activate()
{
    if (!Available()) return;
    auto& state = *impl_;
    auto& session = *state.session;
    Require(session.Session() != nullptr, "Select a world before opening its declared GUI");
    state.dirty = true;
    state.clockElapsed = 0;
    state.Refresh();
    if (!state.profile.startupAction.empty())
    {
        state.Dispatch(Click(state.profile.startupAction));
        state.Refresh();
    }
    SyncSelectedDate();
    if (state.dirty) state.Refresh();
}

void GuiSession::SyncSelectedDate()
{
    if (!Available()) return;
    auto& state = *impl_;
    const auto& session = *state.session;
    if (session.SelectedDate() && !state.profile.dateTarget.empty())
    {
        const auto& date = *session.SelectedDate();
        state.model.Data().Set(state.profile.dateTarget, std::to_string(date.year) + "."
            + std::to_string(date.month) + "." + std::to_string(date.day));
        state.dirty = true;
    }
}

bool GuiSession::Available() const { return impl_->available; }
desktop::DesktopGui& GuiSession::Frontend() { return impl_->frontend; }
desktop::DesktopModel& GuiSession::Model() { return impl_->model; }
const desktop::DesktopProfile& GuiSession::Profile() const { return impl_->profile; }
const std::string& GuiSession::Status() const { return impl_->status; }
void GuiSession::Invalidate() { impl_->dirty = true; }
void GuiSession::Refresh() { impl_->Refresh(); }
std::uint64_t GuiSession::DataRevision() const { return impl_->dataRevision; }

std::optional<std::string> GuiSession::Mode() const
{
    if (!Available() || impl_->modeSource.empty()) return {};
    const auto& data = impl_->model.Data();
    const auto* raw = data.Find(impl_->modeSource);
    const auto* mode = raw ? std::get_if<std::string>(raw) : nullptr;
    Require(mode && !mode->empty() && (!data.Find(impl_->modeSource + ".available")
        || data.ResolveBool(impl_->modeSource + ".available")), "Unavailable GUI map mode source: " + impl_->modeSource);
    return *mode;
}

std::optional<std::uint32_t> GuiSession::SelectedSource() const
{
    if (!Available() || impl_->selectionSource.empty()) return {};
    const auto* raw = impl_->model.Data().Find(impl_->selectionSource);
    const auto* value = raw ? std::get_if<std::int64_t>(raw) : nullptr;
    return value && *value > 0 && static_cast<std::uint64_t>(*value) <= UINT32_MAX
        ? static_cast<std::uint32_t>(*value) : 0u;
}

void GuiSession::SetMode(const std::string& mode)
{
    if (!Available() || impl_->modeSource.empty()) return;
    impl_->model.Data().Set(impl_->modeSource, mode);
    Invalidate();
}

void GuiSession::SetSelectedSource(std::uint32_t source)
{
    if (!Available() || impl_->selectionSource.empty()) return;
    impl_->model.Data().Set(impl_->selectionSource, static_cast<std::int64_t>(source));
    Invalidate();
}

void GuiSession::Info(dillen_gui_info& output) const
{
    output = {};
    output.struct_size = sizeof(output);
    output.available = Available() ? 1u : 0u;
    output.texture_count = static_cast<std::uint32_t>(impl_->backend.textures.size());
    output.texture_revision = impl_->backend.textureRevision;
    output.wants_text_input = impl_->frontend.WantsTextInput() ? 1u : 0u;
    output.quit_requested = Available() && impl_->model.QuitRequested() ? 1u : 0u;
    output.logical_width = static_cast<std::uint32_t>(impl_->profile.width);
    output.logical_height = static_cast<std::uint32_t>(impl_->profile.height);
    output.frame_revision = impl_->backend.revision;
    const auto rect = impl_->frontend.TextInputRect();
    output.text_x = rect.x; output.text_y = rect.y;
    output.text_width = rect.width; output.text_height = rect.height;
}

void GuiSession::Update(double elapsedSeconds, const map_host::TickDispatcher& dispatch)
{
    Require(std::isfinite(elapsedSeconds) && elapsedSeconds >= 0, "GUI elapsed time must be finite and nonnegative");
    if (!Available()) return;
    Refresh();
    const auto interval = impl_->ClockInterval();
    if (!(interval > 0))
    {
        impl_->clockElapsed = 0;
        impl_->clockEnabled = false;
        return;
    }
    // Compare before adding so a very long suspended frame cannot overflow.
    // DesktopWindow starts a fresh interval after one completed operation;
    // it does not run a catch-up loop for accumulated wall-clock time.
    if (elapsedSeconds < interval - impl_->clockElapsed)
    {
        impl_->clockElapsed += elapsedSeconds;
        return;
    }
    impl_->clockElapsed = 0;
    impl_->dirty = true;
    const auto advance = [session = impl_->session] {
        std::string message;
        std::uint64_t completed = 0;
        if (!session->Advance(1, completed, message))
            throw std::runtime_error("desktop advance stopped after " + std::to_string(completed) + " tick(s): " + message);
    };
    if (dispatch) dispatch(advance);
    else advance();
    Refresh();
}

void GuiSession::Draw(std::uint32_t width, std::uint32_t height, dillen_gui_frame& output, bool refresh)
{
    Require(width > 0 && height > 0 && width <= 32768 && height <= 32768, "Invalid GUI framebuffer dimensions");
    output = {};
    output.struct_size = sizeof(output);
    output.width = width; output.height = height;
    if (!Available()) return;
    if (refresh) Refresh();
    if (impl_->frontend.NeedsRedraw(static_cast<int>(width), static_cast<int>(height), impl_->dataRevision))
    {
        std::vector<std::string> names;
        for (const auto& entry : impl_->profile.windows)
            if (impl_->Visible(entry.condition)) names.push_back(entry.name);
        auto context = impl_->model.Data().MakeLayoutContext();
        context.hasRootClientRect = true;
        context.rootClientRect = {0, 0, impl_->profile.width, impl_->profile.height};
        context.conditionEvaluator = [this](std::string_view expression) {
            return impl_->model.Evaluate(expression, impl_->model.Data());
        };
        context.localizationResolver = [this](std::string_view key) { return impl_->model.Localize(key); };
        context.localizeStaticText = true;
        std::string message;
        Require(impl_->frontend.Draw(names, context, static_cast<int>(width), static_cast<int>(height), message, impl_->dataRevision), message);
    }
    const auto coverRevision = impl_->frontend.CoverRevision();
    if (impl_->coverRevision != coverRevision)
    {
        impl_->covers.clear();
        impl_->frontend.VisitCovers([&](gui::GuiRect rect, bool wheelOnly) {
            impl_->covers.push_back({rect.x, rect.y, rect.width, rect.height, wheelOnly ? 1u : 0u});
        });
        Require(impl_->covers.size() <= UINT32_MAX, "GUI cover count exceeds the native ABI limit");
        impl_->coverRevision = coverRevision;
    }
    const auto& capture = impl_->backend;
    output.available = 1;
    output.vertices = capture.vertices.empty() ? nullptr : capture.vertices.data();
    output.batches = capture.batches.empty() ? nullptr : capture.batches.data();
    output.vertex_count = capture.vertices.size() / gui::GuiVertexBuffer::kFloatsPerVertex;
    output.batch_count = static_cast<std::uint32_t>(capture.batches.size());
    output.texture_count = static_cast<std::uint32_t>(capture.textures.size());
    output.revision = capture.revision;
    output.covers = impl_->covers.empty() ? nullptr : impl_->covers.data();
    output.cover_count = static_cast<std::uint32_t>(impl_->covers.size());
    output.map_vertex_count = static_cast<std::uint32_t>(impl_->frontend.MapVertexCount());
}

void GuiSession::Texture(std::uint32_t textureId, dillen_gui_texture& output) const
{
    Require(textureId > 0 && textureId <= impl_->backend.textures.size(), "GUI texture ID is out of range");
    const auto& texture = impl_->backend.textures[textureId - 1];
    output = {};
    output.struct_size = sizeof(output);
    output.texture_id = texture.id;
    output.width = texture.width; output.height = texture.height;
    output.rgba = texture.pixels.data();
    output.byte_count = texture.pixels.size();
    output.revision = texture.revision;
    output.linear_filter = texture.linear ? 1u : 0u;
}

void GuiSession::Pointer(int x, int y, std::uint32_t flags, double wheel, std::uint32_t& consumed)
{
    consumed = 0;
    Require(((flags & ~7u) == 0 || flags == DILLEN_GUI_SECONDARY_PRESS || flags == DILLEN_GUI_SECONDARY_RELEASE)
        && std::isfinite(wheel), "Invalid GUI pointer input");
    if (!Available()) return;
    Refresh();
    impl_->mouseX = x; impl_->mouseY = y;
    desktop::DesktopGuiInput input;
    input.mouseX = x; input.mouseY = y;
    input.pressed = (flags & DILLEN_GUI_PRESS) != 0;
    input.released = (flags & DILLEN_GUI_RELEASE) != 0;
    input.leftDragged = (flags & DILLEN_GUI_DRAG) != 0;
    input.secondaryPressed = flags == DILLEN_GUI_SECONDARY_PRESS;
    input.secondaryReleased = flags == DILLEN_GUI_SECONDARY_RELEASE;
    input.wheel = wheel;
    impl_->Input(input, consumed);
}

void GuiSession::Key(std::uint32_t key, std::uint32_t flags, std::uint32_t scancode, std::uint32_t& consumed)
{
    consumed = 0;
    Require(key <= DILLEN_GUI_KEY_SELECT_ALL && (flags & ~15u) == 0 && scancode <= 511, "Invalid GUI key input");
    if (!Available()) return;
    Refresh();
    for (const auto& binding : impl_->profile.keys)
        if (scancode && static_cast<std::uint32_t>(binding.code) == scancode && impl_->Visible(binding.condition))
        {
            consumed = 1;
            if (!(flags & DILLEN_GUI_REPEAT)) impl_->Dispatch(Click(binding.action));
            return;
        }
    desktop::DesktopGuiInput input;
    input.mouseX = impl_->mouseX; input.mouseY = impl_->mouseY;
    gui::GuiKeyEvent event;
    event.key = static_cast<gui::GuiKey>(key);
    event.shift = (flags & DILLEN_GUI_SHIFT) != 0;
    event.control = (flags & DILLEN_GUI_CONTROL) != 0;
    event.alt = (flags & DILLEN_GUI_ALT) != 0;
    event.repeat = (flags & DILLEN_GUI_REPEAT) != 0;
    input.keysPressed.push_back(event);
    impl_->Input(input, consumed);
}

void GuiSession::Text(const std::string& text, bool editing, int start, int length, std::uint32_t& consumed)
{
    consumed = 0;
    Require(text.size() <= 65536 && start >= 0 && length >= 0, "Invalid GUI text input");
    if (!Available()) return;
    Refresh();
    desktop::DesktopGuiInput input;
    input.mouseX = impl_->mouseX; input.mouseY = impl_->mouseY;
    if (editing)
    {
        input.hasPreedit = true;
        input.preedit = text;
        input.preeditStart = start; input.preeditLength = length;
    }
    else input.textInput.push_back(text);
    impl_->Input(input, consumed);
}

void GuiSession::Pick(std::uint32_t sourceId, int x, int y, std::uint32_t& consumed)
{
    consumed = 0;
    if (!Available() || sourceId == 0) return;
    Refresh();
    for (const auto& binding : impl_->profile.picks)
    {
        if (!impl_->Visible(binding.condition)) continue;
        auto& data = impl_->model.Data();
        const auto* current = data.Find(binding.target);
        const auto previous = current ? std::optional<gui::GuiDataValue>(*current) : std::nullopt;
        const auto restore = [&] {
            if (previous) data.Set(binding.target, *previous);
            else data.Remove(binding.target);
            Invalidate();
        };
        data.Set(binding.target, static_cast<std::int64_t>(sourceId));
        Invalidate();
        try
        {
            Refresh();
            if (!impl_->Visible(binding.acceptCondition))
            {
                restore();
                Refresh();
                return;
            }
            auto action = Click(binding.action);
            action.mouseX = x; action.mouseY = y;
            impl_->Dispatch(action);
            consumed = 1;
        }
        catch (...)
        {
            restore();
            throw;
        }
        return;
    }
}

void GuiSession::Action(const std::string& name)
{
    Require(Available(), "Declared GUI is unavailable");
    Require(!name.empty() && name.size() <= 4096, "Invalid GUI action name");
    Refresh();
    impl_->Dispatch(Click(name));
}

}
