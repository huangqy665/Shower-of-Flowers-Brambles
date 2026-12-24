#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "gui_backend.hpp"

namespace dillen::presentation::gl {

// The GUI's GL backend: uploads what the interpreter decided, and decides
// nothing.
//
// The interface it draws was authored for Direct3D 9 and, until this existed,
// could only be drawn by the injected D3D9 host in hoi3oracle. Nothing of that
// host came across. What came across is the part that was never graphics: the
// interpreter, the render queue, the draw list and the vertex builder. By the
// time a buffer reaches this class every decision has been made on the CPU --
// which rectangles, in what order, sampling where, in what colour, clipped to
// what -- and is already covered by probes that run without a GPU.
//
// So this file is deliberately small and deliberately dumb. It owns a program,
// a vertex array, a buffer and a texture cache, and it walks batches in the
// order it was given. The one thing it must get right that no headless probe
// can check is that the state it sets matches what the vertices assume:
// straight alpha blending, no depth, scissor on for a clipped batch and off
// again afterwards.
//
// It does NOT create a GL context. The window and the context belong to the
// host that also owns the map renderer; this attaches to whatever is current
// when Open is called, which is what lets the interface be drawn over the map
// in one frame rather than in a second window.

class GuiRenderer : public gui::GuiBackend
{
public:
    GuiRenderer();
    ~GuiRenderer() override;
    GuiRenderer(const GuiRenderer&) = delete;
    GuiRenderer& operator=(const GuiRenderer&) = delete;

    // Loads the GL entry points from the CURRENT context and builds the
    // program. Fails rather than half-initialising if anything is missing --
    // a partially loaded function table is the kind of state that crashes
    // three frames later somewhere unrelated.
    bool Open(std::string& message);
    void Close();
    bool IsOpen() const noexcept;

    // Uploads (or replaces) the page behind a sprite name. `rgba` is
    // width * height * 4, top row first -- what both image decoders produce.
    //
    // Names rather than handles, because that is what the draw list carries
    // and what the .gfx authored. A name uploaded twice replaces the first,
    // so a re-decoded page does not leak a texture.
    bool UploadTexture(
        std::string_view name,
        int width,
        int height,
        const std::vector<std::uint8_t>& rgba,
        std::string& message,
        bool linearFilter = false
    ) override;

    bool HasTexture(std::string_view name) const;
    std::size_t TextureCount() const noexcept;

    bool UploadTexture(std::uint32_t id, int width, int height,
        const std::vector<std::uint8_t>& rgba, std::string& message, bool linearFilter);
    bool BeginDraw(int viewportWidth, int viewportHeight, std::size_t vertexCount);
    void UpdateVertices(std::size_t firstVertex, const std::vector<float>& vertices);
    void DrawBatch(std::uint32_t textureId, const gui::GuiVertexBatch& batch);
    void EndDraw();

    // Draws a built vertex buffer into the current framebuffer, in viewport
    // pixels with y down. Batches naming a texture that was never uploaded
    // are SKIPPED, and counted in `skippedBatches` -- drawing them with
    // whatever happened to be bound would paint one sprite with another's
    // page, which reads as an art bug rather than a missing upload.
    using DrawReport = gui::GuiBackend::DrawReport;

    void Draw(
        const gui::GuiVertexBuffer& buffer,
        int viewportWidth,
        int viewportHeight,
        DrawReport& report
    ) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
