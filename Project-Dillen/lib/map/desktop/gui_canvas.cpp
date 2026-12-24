#include "gui_canvas.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace dillen::map_host {

namespace gui = presentation::gui;

struct GuiFrame
{
    struct Draw
    {
        std::uint32_t texture{};
        gui::GuiVertexBatch batch;
        SharedArray<float> vertices;
    };

    std::vector<Draw> draws;
    std::vector<dillen_gui_cover> covers;
    std::size_t map_vertices{};
    std::size_t vertex_count{};
};

struct GuiUploads
{
    struct Page
    {
        std::uint32_t id;
        std::uint64_t revision;
        int width, height;
        bool linear;
        std::vector<std::uint8_t> pixels;
    };

    std::vector<std::shared_ptr<const Page>> pages;
};

namespace {

constexpr std::size_t box_vertices = 4 * gui::GuiVertexBuffer::kVerticesPerQuad;
constexpr std::size_t stride = gui::GuiVertexBuffer::kFloatsPerVertex;

std::shared_ptr<const GuiFrame> copy_frame(const dillen_gui_frame& source, const GuiFrame* prior)
{
    if (source.vertex_count > INT32_MAX - box_vertices || (source.vertex_count && !source.vertices)
        || (source.batch_count && !source.batches) || (source.cover_count && !source.covers)
        || source.map_vertex_count > source.vertex_count || source.map_vertex_count % 3)
        throw std::runtime_error("Invalid GUI geometry");

    auto frame = std::make_shared<GuiFrame>();
    frame->vertex_count = static_cast<std::size_t>(source.vertex_count);
    if (source.cover_count) frame->covers.assign(source.covers, source.covers + source.cover_count);
    frame->map_vertices = source.map_vertex_count;
    frame->draws.reserve(source.batch_count);
    for (std::size_t index = 0; index < source.batch_count; ++index)
    {
        const auto& input = source.batches[index];
        if (input.vertex_count % 3 || input.first_vertex > source.vertex_count
            || input.vertex_count > source.vertex_count - input.first_vertex
            || input.texture_id > source.texture_count)
            throw std::runtime_error("Invalid GUI triangle batch");
        if (!input.vertex_count) continue;

        const auto slot = frame->draws.size();
        const auto* old = prior && slot < prior->draws.size() ? &prior->draws[slot] : nullptr;
        auto& draw = frame->draws.emplace_back();
        draw.texture = input.texture_id;
        auto& batch = draw.batch;
        batch.firstVertex = box_vertices + input.first_vertex;
        batch.vertexCount = input.vertex_count;
        batch.hasClip = (input.flags & 1u) != 0;
        batch.clip = {input.clip_x, input.clip_y, input.clip_width, input.clip_height};
        batch.effect.grayscale = (input.flags & 2u) != 0;
        batch.effect.sampler = static_cast<gui::GuiSampler>(input.sampler);
        std::copy_n(input.additive, 4, batch.effect.additive.begin());
        std::copy_n(input.grayscale_weights, 3, batch.effect.grayscaleWeights.begin());

        const float* begin = source.vertices + input.first_vertex * stride;
        const auto count = batch.vertexCount * stride;
        if (old && old->vertices->size() == count
            && std::memcmp(old->vertices->data(), begin, count * sizeof(float)) == 0)
            draw.vertices = old->vertices;
        else
            draw.vertices = std::make_shared<const std::vector<float>>(begin, begin + count);
    }
    return frame;
}

std::vector<float> outline(const SDL_Rect& box)
{
    std::vector<float> vertices;
    vertices.reserve(box_vertices * stride);
    const auto vertex = [&](float horizontal, float vertical) {
        vertices.insert(vertices.end(), {horizontal, vertical, 0, 0, 1, 1, 1, 1, 0});
    };
    const auto quad = [&](float left, float top, float right, float bottom) {
        vertex(left, top);
        vertex(right, top);
        vertex(right, bottom);
        vertex(left, top);
        vertex(right, bottom);
        vertex(left, bottom);
    };
    const float left = static_cast<float>(box.x);
    const float top = static_cast<float>(box.y);
    const float right = left + static_cast<float>(box.w);
    const float bottom = top + static_cast<float>(box.h);
    quad(left - 1, top - 1, right + 1, top + 1);
    quad(left - 1, bottom - 1, right + 1, bottom + 1);
    quad(left - 1, top, left + 1, bottom);
    quad(right - 1, top, right + 1, bottom);
    return vertices;
}

}

bool covers_camera(const GuiFrame& frame, SDL_Point pixel, bool wheel)
{
    return std::any_of(frame.covers.begin(), frame.covers.end(), [&](const auto& cover) {
        const SDL_Rect region{cover.x, cover.y, cover.width, cover.height};
        return (wheel || !cover.wheel_only) && SDL_PointInRect(&pixel, &region);
    });
}

void GuiCapture::capture(dillen_map_handle handle, RenderSnapshot& snapshot,
    const RenderSnapshot* previous, std::uint32_t acknowledged)
{
    dillen_gui_frame source{};
    source.struct_size = sizeof(source);
    if (snapshot.camera_pending)
        DrawProjected(handle, *snapshot.pose, snapshot.width, snapshot.height, source);
    else
        check_bridge(handle, dillen_gui_draw(handle, snapshot.width, snapshot.height, &source));
    snapshot.map_projected = true;
    if (previous && source.revision == previous->gui.frame_revision)
        snapshot.frame = previous->frame;
    else
        snapshot.frame = copy_frame(source, previous ? previous->frame.get() : nullptr);

    auto& info = snapshot.gui;
    info.struct_size = sizeof(info);
    check_bridge(handle, dillen_gui_get_info(handle, &info));
    if (previous && previous->gui.texture_revision != acknowledged)
        snapshot.uploads = previous->uploads;
    if (previous && info.texture_revision == previous->gui.texture_revision
        && info.texture_count == previous->gui.texture_count) return;

    auto changes = std::make_shared<GuiUploads>();
    revisions_.resize(info.texture_count);
    std::size_t pending = 0;
    for (std::size_t index = 0; index < revisions_.size(); ++index)
    {
        const auto id = static_cast<std::uint32_t>(index + 1);
        dillen_gui_texture texture{};
        texture.struct_size = sizeof(texture);
        check_bridge(handle, dillen_gui_get_texture(handle, id, &texture));
        const bool outstanding = snapshot.uploads && pending < snapshot.uploads->pages.size()
            && snapshot.uploads->pages[pending]->id == id;
        if (revisions_[index] != texture.revision)
        {
            if (!texture.rgba || !texture.width || !texture.height || texture.width > INT32_MAX
                || texture.height > INT32_MAX || texture.byte_count > SIZE_MAX
                || texture.byte_count != static_cast<std::uint64_t>(texture.width) * texture.height * 4)
                throw std::runtime_error("Invalid GUI texture");
            auto page = std::make_shared<GuiUploads::Page>();
            page->id = id;
            page->revision = texture.revision;
            page->width = static_cast<int>(texture.width);
            page->height = static_cast<int>(texture.height);
            page->linear = texture.linear_filter != 0;
            page->pixels.assign(texture.rgba, texture.rgba + texture.byte_count);
            changes->pages.push_back(std::move(page));
            revisions_[index] = texture.revision;
        }
        else if (outstanding)
            changes->pages.push_back(snapshot.uploads->pages[pending]);
        if (outstanding) ++pending;
    }
    snapshot.uploads = std::move(changes);
}

GuiCanvas::GuiCanvas(SDL_Window* window) : window_(window)
{
    std::string message;
    if (!renderer_.Open(message)) throw std::runtime_error(message);
}

GuiCanvas::~GuiCanvas()
{
    if (editing_) SDL_StopTextInput(window_);
}

void GuiCanvas::text_input(const dillen_gui_info& info)
{
    const bool active = info.wants_text_input != 0;
    if (!active)
    {
        if (editing_) SDL_StopTextInput(window_);
        editing_ = false;
        return;
    }
    const float density = SDL_GetWindowPixelDensity(window_);
    const auto coordinate = [density](int value) {
        return density > 0 ? static_cast<int>(static_cast<float>(value) / density) : value;
    };
    const SDL_Rect area{coordinate(info.text_x), coordinate(info.text_y),
        std::max(1, coordinate(info.text_width)), std::max(1, coordinate(info.text_height))};
    if (!editing_ || !SDL_RectsEqual(&input_area_, &area))
    {
        if (!SDL_SetTextInputArea(window_, &area, 0)) throw std::runtime_error(SDL_GetError());
        input_area_ = area;
    }
    if (!editing_ && !SDL_StartTextInput(window_)) throw std::runtime_error(SDL_GetError());
    editing_ = true;
}

void GuiCanvas::upload(const RenderSnapshot& snapshot)
{
    if (!snapshot.uploads || uploaded_ == snapshot.gui.texture_revision) return;
    revisions_.resize(snapshot.gui.texture_count);
    for (const auto& page : snapshot.uploads->pages)
    {
        auto& current = revisions_.at(page->id - 1);
        if (current == page->revision) continue;
        std::string message;
        if (!renderer_.UploadTexture(page->id, page->width, page->height, page->pixels, message, page->linear))
            throw std::runtime_error(message);
        current = page->revision;
    }
    uploaded_ = snapshot.gui.texture_revision;
}

void GuiCanvas::draw(const RenderSnapshot& snapshot)
{
    text_input(snapshot.gui);
    upload(snapshot);
    const auto& frame = snapshot.frame;
    const auto& box = snapshot.box;
    const bool visible = box.w != 0 || box.h != 0;
    if (!visible && (!frame || frame->draws.empty())) return;
    const bool resized = renderer_.BeginDraw(snapshot.width, snapshot.height,
        box_vertices + (frame ? frame->vertex_count : 0));
    if (frame)
    {
        if (resized || frame_ != frame)
        {
            for (std::size_t index = 0; index < frame->draws.size(); ++index)
            {
                const auto& draw = frame->draws[index];
                if (!resized && frame_ && index < frame_->draws.size())
                {
                    const auto& prior = frame_->draws[index];
                    if (prior.batch.firstVertex == draw.batch.firstVertex && prior.vertices == draw.vertices)
                        continue;
                }
                renderer_.UpdateVertices(draw.batch.firstVertex, *draw.vertices);
            }
        }
        const auto first = box_vertices + (snapshot.map_projected ? 0 : frame->map_vertices);
        for (const auto& draw : frame->draws)
        {
            auto batch = draw.batch;
            if (batch.firstVertex < first)
            {
                const auto skip = first - batch.firstVertex;
                if (skip >= batch.vertexCount) continue;
                batch.firstVertex += skip;
                batch.vertexCount -= skip;
            }
            renderer_.DrawBatch(draw.texture, batch);
        }
    }
    frame_ = frame;
    if (visible)
    {
        if (resized || !SDL_RectsEqual(&box_, &box)) renderer_.UpdateVertices(0, outline(box));
        gui::GuiVertexBatch border;
        border.vertexCount = box_vertices;
        renderer_.DrawBatch(0, border);
    }
    box_ = box;
    renderer_.EndDraw();
}

}
