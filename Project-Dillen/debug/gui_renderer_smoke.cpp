// The GUI renderer's one job, checked against real pixels.
//
// Everything upstream of this is gated headless: gui_interpreter_probe reads a
// .gui document and resolves it, gui_draw_list_probe turns resolved widgets
// into rectangles, gui_vertex_builder_probe turns rectangles into vertices and
// batches. All of that runs on any machine, with no GPU.
//
// What none of them can say is that the GL state this renderer sets matches
// what those vertices assume. That is a short list and every item on it fails
// silently:
//
//   * a flipped V draws every sprite upside down, which on a symmetric button
//     is invisible;
//   * a rotated colour channel turns one authored colour into another, which
//     looks like an art decision;
//   * the wrong blend function makes transparent edges dark instead of clear,
//     which reads as a halo somebody will later "fix" in the art;
//   * a scissor left enabled leaks into whatever draws next -- here, the map.
//
// So this uploads a page whose four quadrants are four different, unambiguous
// colours, draws it, and reads the framebuffer back. A wrong V, a wrong
// channel order or a wrong sample point all move a known colour to a place the
// probe checks.
//
// Exit 77 means "no GPU or no display", the same convention map_renderer_smoke
// uses. That is not a pass and not a failure: on a machine that cannot make a
// GL context there is nothing here to learn.
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include "gui_draw_list.hpp"
#include "gui_renderer.hpp"
#include "gui_vertex_builder.hpp"

namespace
{
using namespace dillen::presentation;

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "gui renderer: " << what << '\n';
        ++failures;
    }
}

using GLenum = unsigned int;
using GLint = int;
using GLsizei = int;
using GLfloat = float;
using GLbitfield = unsigned int;

constexpr GLenum GL_COLOR_BUFFER_BIT = 0x00004000;
constexpr GLenum GL_RGBA = 0x1908;
constexpr GLenum GL_UNSIGNED_BYTE = 0x1401;
constexpr GLenum GL_SCISSOR_TEST = 0x0C11;

void (*glClearColorFn)(GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
void (*glClearFn)(GLbitfield) = nullptr;
void (*glReadPixelsFn)(
    GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*) = nullptr;
unsigned char (*glIsEnabledFn)(GLenum) = nullptr;

struct Pixel
{
    int r = 0;
    int g = 0;
    int b = 0;
    int a = 0;
};

std::string Show(const Pixel& pixel)
{
    return std::to_string(pixel.r) + "," + std::to_string(pixel.g) + ","
        + std::to_string(pixel.b) + "," + std::to_string(pixel.a);
}

// Reads one pixel, converting from GL's bottom-left origin to the top-left
// coordinates everything else here uses.
Pixel ReadAt(int x, int y, int width, int height)
{
    (void)width;
    std::uint8_t rgba[4] = {};
    glReadPixelsFn(x, height - 1 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return {rgba[0], rgba[1], rgba[2], rgba[3]};
}

bool Near(int value, int expected, int tolerance = 2)
{
    return value >= expected - tolerance && value <= expected + tolerance;
}

}

int main()
{
    constexpr int kWidth = 64;
    constexpr int kHeight = 64;

    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::cerr << "gui renderer: SDL video is unavailable ("
                  << SDL_GetError() << ") -- skipping\n";
        return 77;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(
        SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_Window* window = SDL_CreateWindow(
        "dillen gui renderer smoke",
        kWidth,
        kHeight,
        SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN
    );
    if (window == nullptr)
    {
        std::cerr << "gui renderer: no GL window (" << SDL_GetError()
                  << ") -- skipping\n";
        SDL_Quit();
        return 77;
    }
    SDL_GLContext context = SDL_GL_CreateContext(window);
    if (context == nullptr)
    {
        std::cerr << "gui renderer: no GL 3.3 core context ("
                  << SDL_GetError() << ") -- skipping\n";
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 77;
    }

    glClearColorFn = reinterpret_cast<decltype(glClearColorFn)>(
        SDL_GL_GetProcAddress("glClearColor"));
    glClearFn = reinterpret_cast<decltype(glClearFn)>(
        SDL_GL_GetProcAddress("glClear"));
    glReadPixelsFn = reinterpret_cast<decltype(glReadPixelsFn)>(
        SDL_GL_GetProcAddress("glReadPixels"));
    glIsEnabledFn = reinterpret_cast<decltype(glIsEnabledFn)>(
        SDL_GL_GetProcAddress("glIsEnabled"));
    if (glClearColorFn == nullptr || glClearFn == nullptr
        || glReadPixelsFn == nullptr || glIsEnabledFn == nullptr)
    {
        std::cerr << "gui renderer: the context is missing basic GL entry "
                     "points -- skipping\n";
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 77;
    }

    gl::GuiRenderer renderer;
    std::string message;
    if (!renderer.Open(message))
    {
        std::cerr << "gui renderer: " << message << " -- skipping\n";
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 77;
    }

    // --- a page whose quadrants are unmistakable ---------------------------
    //
    // 2x2 texels, top row first, as both decoders produce:
    //
    //     red    green
    //     blue   white
    //
    // Four colours no two of which share a channel pattern, so a rotated
    // channel order and a flipped axis produce different wrong answers rather
    // than the same one.
    const std::vector<std::uint8_t> page = {
        255, 0, 0, 255,      0, 255, 0, 255,
        0, 0, 255, 255,      255, 255, 255, 255
    };
    Check(renderer.UploadTexture("page", 2, 2, page, message),
        "the page did not upload: " + message);
    Check(renderer.HasTexture("page") && renderer.TextureCount() == 1u,
        "the renderer does not report the uploaded page");
    {
        std::string rejected;
        Check(!renderer.UploadTexture("bad", 2, 2, {1, 2, 3}, rejected),
            "a page whose bytes do not match its size was accepted");
    }

    // --- one quad covering the viewport ------------------------------------
    gui::GuiDrawQuad quad;
    quad.destination = {0, 0, kWidth, kHeight};
    quad.source = {0, 0, 2, 2};
    quad.texture = "page";
    const auto pageSize = [](std::string_view name, int& width, int& height)
    {
        if (name != "page")
        {
            return false;
        }
        width = 2;
        height = 2;
        return true;
    };
    const gui::GuiVertexBuffer buffer =
        gui::BuildGuiVertices({quad}, pageSize);
    Check(buffer.VertexCount() == 6u, "the quad did not become six vertices");

    glClearColorFn(0.0f, 0.0f, 0.0f, 1.0f);
    glClearFn(GL_COLOR_BUFFER_BIT);
    gl::GuiRenderer::DrawReport report;
    renderer.Draw(buffer, kWidth, kHeight, report);
    Check(report.batches == 1u && report.vertices == 6u,
        "the draw report is " + std::to_string(report.batches) + " batches / "
            + std::to_string(report.vertices) + " vertices, expected 1/6");

    // The quadrants, sampled well inside each. This is the assertion the whole
    // file exists for: it fails differently for a flipped V (red and blue
    // swap), a rotated channel order (red reads as blue everywhere) and a
    // wrong sample point (all four read the same).
    struct Corner
    {
        int x;
        int y;
        Pixel expected;
        const char* name;
    };
    const Corner corners[] = {
        {kWidth / 4, kHeight / 4, {255, 0, 0, 255}, "top-left"},
        {kWidth * 3 / 4, kHeight / 4, {0, 255, 0, 255}, "top-right"},
        {kWidth / 4, kHeight * 3 / 4, {0, 0, 255, 255}, "bottom-left"},
        {kWidth * 3 / 4, kHeight * 3 / 4, {255, 255, 255, 255}, "bottom-right"}
    };
    for (const Corner& corner : corners)
    {
        const Pixel got = ReadAt(corner.x, corner.y, kWidth, kHeight);
        Check(
            Near(got.r, corner.expected.r)
                && Near(got.g, corner.expected.g)
                && Near(got.b, corner.expected.b),
            std::string("the ") + corner.name + " quadrant read " + Show(got)
                + ", expected " + Show(corner.expected)
                + " -- a flipped V swaps top and bottom, a rotated channel "
                  "order swaps red and blue"
        );
    }

    {
        const std::vector<std::uint8_t> ramp{0, 0, 0, 255, 255, 255, 255, 255};
        Check(renderer.UploadTexture("point-page", 2, 1, ramp, message), message);
        Check(renderer.UploadTexture("linear-page", 2, 1, ramp, message, true), message);
        const auto rampSize = [](std::string_view name, int& width, int& height) {
            width = 2; height = 1;
            return name == "point-page" || name == "linear-page";
        };
        using Sampler = gui::GuiSampler;
        const Sampler sequence[] = {Sampler::TextureDefault, Sampler::LinearWrap, Sampler::PointWrap, Sampler::TextureDefault};
        std::vector<gui::GuiDrawQuad> draws;
        for (int row = 0; row < 2; ++row)
            for (int column = 0; column < 4; ++column)
            {
                auto sample = quad;
                sample.texture = row == 0 ? "point-page" : "linear-page";
                sample.source = {0, 0, 2, 1};
                sample.destination = {16 * column, 16 * row, 16, 16};
                sample.effect.sampler = sequence[column];
                draws.push_back(sample);
            }
        auto reduced = draws[1];
        reduced.destination = {0, 32, 1, 1};
        draws.push_back(reduced);
        const auto sampled = gui::BuildGuiVertices(draws, rampSize);
        Check(sampled.batches.size() == draws.size(), "same texture with different sampler merged into one batch");
        renderer.Draw(sampled, kWidth, kHeight, report);
        for (int row = 0; row < 2; ++row)
            for (int column = 0; column < 4; ++column)
            {
                const bool linear = column == 1 || (row == 1 && column != 2);
                const auto pixel = ReadAt(16 * column + 7, 16 * row + 8, kWidth, kHeight);
                Check(Near(pixel.r, linear ? 112 : 0), "per-draw magnification or the uploaded page default leaked: " + Show(pixel));
            }
        Check(Near(ReadAt(16, 8, kWidth, kHeight).r, 112) && Near(ReadAt(0, 24, kWidth, kHeight).r, 0),
            "native linear wrap and the font-style default clamp were not distinct at the edge");
        Check(Near(ReadAt(0, 32, kWidth, kHeight).r, 128), "native minification did not interpolate both texels");
    }

    {
        auto shaded = quad;
        shaded.effect.additive = {0.1f, 0.1f, 0.1f, 0.0f};
        renderer.Draw(gui::BuildGuiVertices({shaded}, pageSize), kWidth, kHeight, report);
        const auto over = ReadAt(kWidth / 4, kHeight / 4, kWidth, kHeight);
        Check(Near(over.r, 255) && Near(over.g, 26) && Near(over.b, 26), "over did not add RGB before tint");
        shaded.effect.additive = {-0.1f, -0.1f, -0.1f, 0.0f};
        renderer.Draw(gui::BuildGuiVertices({shaded}, pageSize), kWidth, kHeight, report);
        const auto down = ReadAt(kWidth / 4, kHeight / 4, kWidth, kHeight);
        Check(Near(down.r, 230) && Near(down.g, 0) && Near(down.b, 0), "down did not subtract RGB");
        shaded.effect = {};
        shaded.effect.grayscale = true;
        shaded.effect.grayscaleWeights = {0.212671f, 0.715160f, 0.072169f};
        renderer.Draw(gui::BuildGuiVertices({shaded}, pageSize), kWidth, kHeight, report);
        const auto disabled = ReadAt(kWidth / 4, kHeight / 4, kWidth, kHeight);
        Check(Near(disabled.r, 54) && Near(disabled.g, 54) && Near(disabled.b, 54), "disabled did not compute weighted luminance");
        shaded.effect.additive = {0.1f, 0.1f, 0.1f, 0.0f};
        shaded.colour = 0xff808080u;
        renderer.Draw(gui::BuildGuiVertices({shaded}, pageSize), kWidth, kHeight, report);
        const auto tinted = ReadAt(kWidth / 4, kHeight / 4, kWidth, kHeight);
        Check(Near(tinted.r, 40) && Near(tinted.g, 40) && Near(tinted.b, 40), "effect/tint operation order changed");
        renderer.Draw(buffer, kWidth, kHeight, report);
        const auto normal = ReadAt(kWidth / 4, kHeight / 4, kWidth, kHeight);
        Check(Near(normal.r, 255) && Near(normal.g, 0) && Near(normal.b, 0), "effect leaked into a subsequent normal batch");
    }

    // --- the vertex colour tints, and alpha blends -------------------------
    {
        // Half-alpha white over a cleared black framebuffer must land near
        // half grey. Straight (not premultiplied) alpha is the assumption the
        // draw list's colours were built under; premultiplied would give full
        // white here.
        gui::GuiDrawQuad tint;
        tint.destination = {0, 0, kWidth, kHeight};
        tint.colour = 0x80FFFFFFu;   // 0xAABBGGRR: alpha 0x80, white
        const gui::GuiVertexBuffer tinted =
            gui::BuildGuiVertices({tint}, pageSize);
        glClearColorFn(0.0f, 0.0f, 0.0f, 1.0f);
        glClearFn(GL_COLOR_BUFFER_BIT);
        gl::GuiRenderer::DrawReport tintReport;
        renderer.Draw(tinted, kWidth, kHeight, tintReport);
        const Pixel got = ReadAt(kWidth / 2, kHeight / 2, kWidth, kHeight);
        Check(Near(got.r, 128, 4) && Near(got.g, 128, 4)
                && Near(got.b, 128, 4),
            "a half-alpha white fill over black read " + Show(got)
                + ", expected about 128 grey -- the blend is not straight "
                  "alpha");
    }

    // --- clipping, and that it is turned back off --------------------------
    {
        gui::GuiDrawQuad clipped;
        clipped.destination = {0, 0, kWidth, kHeight};
        clipped.colour = 0xFF0000FFu;   // opaque red
        clipped.hasClip = true;
        clipped.clip = {0, 0, kWidth / 2, kHeight / 2};
        const gui::GuiVertexBuffer buffer2 =
            gui::BuildGuiVertices({clipped}, pageSize);
        glClearColorFn(0.0f, 0.0f, 0.0f, 1.0f);
        glClearFn(GL_COLOR_BUFFER_BIT);
        gl::GuiRenderer::DrawReport clipReport;
        renderer.Draw(buffer2, kWidth, kHeight, clipReport);
        const Pixel inside = ReadAt(4, 4, kWidth, kHeight);
        const Pixel outside =
            ReadAt(kWidth - 4, kHeight - 4, kWidth, kHeight);
        Check(Near(inside.r, 255) && Near(inside.g, 0),
            "inside the clip read " + Show(inside) + ", expected red");
        Check(Near(outside.r, 0) && Near(outside.g, 0),
            "outside the clip read " + Show(outside)
                + ", expected the cleared black -- the scissor rect is in the "
                  "wrong place, or upside down");
        // Left enabled, the next thing drawn -- the map -- would be clipped to
        // a corner of the screen with nothing to explain it.
        Check(glIsEnabledFn(GL_SCISSOR_TEST) == 0,
            "the scissor test was left enabled after drawing");
    }

    // --- a batch naming a texture nobody uploaded --------------------------
    {
        gui::GuiDrawQuad missing;
        missing.destination = {0, 0, kWidth, kHeight};
        missing.source = {0, 0, 2, 2};
        missing.texture = "never_uploaded";
        const auto anySize =
            [](std::string_view, int& width, int& height)
        {
            width = 2;
            height = 2;
            return true;
        };
        const gui::GuiVertexBuffer buffer3 =
            gui::BuildGuiVertices({missing}, anySize);
        glClearColorFn(0.0f, 0.0f, 0.0f, 1.0f);
        glClearFn(GL_COLOR_BUFFER_BIT);
        gl::GuiRenderer::DrawReport missingReport;
        renderer.Draw(buffer3, kWidth, kHeight, missingReport);
        Check(missingReport.skippedBatches == 1u
                && missingReport.batches == 0u,
            "a batch naming an unuploaded texture was drawn anyway");
        const Pixel got = ReadAt(kWidth / 2, kHeight / 2, kWidth, kHeight);
        Check(Near(got.r, 0) && Near(got.g, 0) && Near(got.b, 0),
            "the frame is not still black after a skipped batch -- the "
            "sprite was drawn with whatever page was left bound");
    }

    renderer.Close();
    Check(!renderer.IsOpen(), "the renderer still reports open after Close");

    SDL_GL_DestroyContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();

    if (failures != 0)
    {
        std::cerr << "gui renderer: " << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "GUI renderer: passed (quadrants, tint, straight-alpha "
                 "blend, scissor and skipped batches, read back from a real "
                 "framebuffer)\n";
    return 0;
}
