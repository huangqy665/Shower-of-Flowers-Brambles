// Quads into vertices and batches, with no GPU.
//
// This is the last step before GL, and the last one a probe can read. What it
// decides is small and entirely arithmetic -- normalised UVs, unpacked
// colours, two triangles per rectangle, where one draw call ends -- and every
// one of those is wrong in a way a screenshot hides rather than shows:
//
//   * a V axis flipped draws every sprite upside down, which on a symmetric
//     button or a tiled border looks exactly like a correct frame;
//   * a colour channel rotated turns orange into blue, which looks like an art
//     choice until somebody compares against the original;
//   * a batch boundary one quad late draws a sprite with the previous
//     texture's page, which lands somewhere in the atlas and produces
//     plausible garbage.
//
// So the assertions below are mostly about exact float values and exact batch
// spans. The GL side that consumes this is gated separately, where a context
// exists.
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#include "gui_draw_list.hpp"
#include "gui_vertex_builder.hpp"

namespace
{
using namespace dillen::presentation;

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "gui vertex builder: " << what << '\n';
        ++failures;
    }
}

bool Near(float value, float expected)
{
    return std::fabs(value - expected) < 1e-5f;
}

// One vertex, as nine floats.
struct Vertex
{
    float x;
    float y;
    float u;
    float v;
    float r;
    float g;
    float b;
    float a;
    float textured;
};

Vertex At(const gui::GuiVertexBuffer& buffer, std::size_t index)
{
    const std::size_t at = index * gui::GuiVertexBuffer::kFloatsPerVertex;
    return {
        buffer.vertices[at], buffer.vertices[at + 1],
        buffer.vertices[at + 2], buffer.vertices[at + 3],
        buffer.vertices[at + 4], buffer.vertices[at + 5],
        buffer.vertices[at + 6], buffer.vertices[at + 7],
        buffer.vertices[at + 8]
    };
}

gui::GuiDrawQuad Quad(
    const gui::GuiRect& destination,
    const gui::GuiRect& source,
    const std::string& texture,
    std::uint32_t colour = 0xFFFFFFFFu
)
{
    gui::GuiDrawQuad quad;
    quad.destination = destination;
    quad.source = source;
    quad.texture = texture;
    quad.colour = colour;
    return quad;
}

// Pages: every sprite is 64x32 unless named otherwise, so a source rect maps
// to UVs the probe can state.
bool PageSize(std::string_view name, int& width, int& height)
{
    if (name == "absent")
    {
        return false;
    }
    if (name == "wide")
    {
        width = 256;
        height = 64;
        return true;
    }
    width = 64;
    height = 32;
    return true;
}

}

int main()
{
    // --- one textured quad, every number stated --------------------------
    {
        const std::vector<gui::GuiDrawQuad> quads = {
            Quad({10, 20, 30, 40}, {16, 8, 32, 16}, "page")
        };
        const gui::GuiVertexBuffer buffer =
            gui::BuildGuiVertices(quads, PageSize);
        Check(buffer.VertexCount() == 6u,
            "one quad produced " + std::to_string(buffer.VertexCount())
                + " vertices, expected 6");
        Check(buffer.batches.size() == 1u, "one quad produced more than one batch");
        if (buffer.VertexCount() == 6u)
        {
            const Vertex first = At(buffer, 0);
            const Vertex third = At(buffer, 2);
            // Destination corners, in viewport pixels with y down.
            Check(Near(first.x, 10.0f) && Near(first.y, 20.0f),
                "the first vertex is not the destination's top-left");
            Check(Near(third.x, 40.0f) && Near(third.y, 60.0f),
                "the third vertex is not the destination's bottom-right");
            // UVs: source (16,8) over a 64x32 page is (0.25, 0.25); the far
            // corner (48,24) is (0.75, 0.75).
            Check(Near(first.u, 0.25f) && Near(first.v, 0.25f),
                "the first UV is (" + std::to_string(first.u) + ","
                    + std::to_string(first.v)
                    + "), expected (0.25,0.25) -- texels are not being divided"
                      " by the page size");
            Check(Near(third.u, 0.75f) && Near(third.v, 0.75f),
                "the far UV is (" + std::to_string(third.u) + ","
                    + std::to_string(third.v) + "), expected (0.75,0.75)");
            // V is NOT flipped: the top of the source maps to the top of the
            // destination. Stated as its own assertion because "add 1 - v" is
            // the first thing anybody tries when a sprite looks wrong.
            Check(first.v < third.v,
                "V decreases down the quad -- the axis was flipped, but both "
                "the decoders and the destination are top-row-first");
            Check(Near(first.textured, 1.0f),
                "a textured quad is not flagged as textured");
        }
    }

    // --- a non-square page, where a wrong divisor still looks plausible ---
    {
        const std::vector<gui::GuiDrawQuad> quads = {
            Quad({0, 0, 10, 10}, {64, 16, 64, 16}, "wide")
        };
        const gui::GuiVertexBuffer buffer =
            gui::BuildGuiVertices(quads, PageSize);
        if (buffer.VertexCount() == 6u)
        {
            const Vertex first = At(buffer, 0);
            const Vertex third = At(buffer, 2);
            // 256x64 page: u = 64/256 = 0.25, v = 16/64 = 0.25, and the far
            // corner is u = 0.5, v = 0.5. Dividing both axes by the same
            // number -- the classic mistake -- would give v = 0.0625.
            Check(Near(first.u, 0.25f) && Near(first.v, 0.25f),
                "a non-square page gave UV (" + std::to_string(first.u) + ","
                    + std::to_string(first.v)
                    + "), expected (0.25,0.25) -- the axes are sharing a "
                      "divisor");
            Check(Near(third.u, 0.5f) && Near(third.v, 0.5f),
                "a non-square page's far UV is wrong");
        }
    }

    // --- colour unpacking -------------------------------------------------
    {
        // 0xAABBGGRR: alpha 0x40, blue 0x00, green 0x80, red 0xFF.
        const std::vector<gui::GuiDrawQuad> quads = {
            Quad({0, 0, 4, 4}, {0, 0, 4, 4}, "page", 0x400080FFu)
        };
        const gui::GuiVertexBuffer buffer =
            gui::BuildGuiVertices(quads, PageSize);
        if (buffer.VertexCount() == 6u)
        {
            const Vertex vertex = At(buffer, 0);
            Check(Near(vertex.r, 1.0f),
                "red unpacked to " + std::to_string(vertex.r)
                    + ", expected 1.0 -- the channel order is rotated");
            Check(Near(vertex.g, 128.0f / 255.0f),
                "green unpacked to " + std::to_string(vertex.g));
            Check(Near(vertex.b, 0.0f),
                "blue unpacked to " + std::to_string(vertex.b)
                    + ", expected 0.0");
            Check(Near(vertex.a, 64.0f / 255.0f),
                "alpha unpacked to " + std::to_string(vertex.a));
        }
    }

    // --- an untextured fill ------------------------------------------------
    {
        gui::GuiDrawQuad fill;
        fill.destination = {5, 5, 20, 10};
        fill.colour = 0xFF0000FFu;
        const gui::GuiVertexBuffer buffer =
            gui::BuildGuiVertices({fill}, PageSize);
        Check(buffer.VertexCount() == 6u, "a fill produced no vertices");
        if (buffer.VertexCount() == 6u)
        {
            Check(Near(At(buffer, 0).textured, 0.0f),
                "a fill is flagged as textured -- it would sample whatever "
                "texture the previous batch left bound");
            Check(buffer.batches.size() == 1u
                    && buffer.batches[0].texture.empty(),
                "a fill's batch names a texture");
        }
    }

    // --- batching ----------------------------------------------------------
    {
        // Two quads on one page, then one on another, then back to the first.
        // The last must NOT join the first batch: reordering would put it
        // behind the sprite it was meant to cover.
        const std::vector<gui::GuiDrawQuad> quads = {
            Quad({0, 0, 4, 4}, {0, 0, 4, 4}, "page"),
            Quad({4, 0, 4, 4}, {0, 0, 4, 4}, "page"),
            Quad({8, 0, 4, 4}, {0, 0, 4, 4}, "wide"),
            Quad({12, 0, 4, 4}, {0, 0, 4, 4}, "page")
        };
        const gui::GuiVertexBuffer buffer =
            gui::BuildGuiVertices(quads, PageSize);
        Check(buffer.batches.size() == 3u,
            "four quads over two pages produced "
                + std::to_string(buffer.batches.size())
                + " batches, expected 3 -- consecutive only, never reordered");
        if (buffer.batches.size() == 3u)
        {
            Check(buffer.batches[0].vertexCount == 12u
                    && buffer.batches[1].vertexCount == 6u
                    && buffer.batches[2].vertexCount == 6u,
                "the batch spans are wrong");
            Check(buffer.batches[0].firstVertex == 0u
                    && buffer.batches[1].firstVertex == 12u
                    && buffer.batches[2].firstVertex == 18u,
                "the batches do not tile the vertex array");
            Check(buffer.batches[2].texture == "page",
                "the fourth quad was merged into the first batch");
        }
        // Every batch's span lies inside the array, and together they cover
        // it exactly. A backend draws these spans blind.
        std::size_t covered = 0;
        for (const gui::GuiVertexBatch& batch : buffer.batches)
        {
            Check(batch.firstVertex + batch.vertexCount
                    <= buffer.VertexCount(),
                "a batch reaches past the end of the vertex array");
            covered += batch.vertexCount;
        }
        Check(covered == buffer.VertexCount(),
            "the batches cover " + std::to_string(covered) + " of "
                + std::to_string(buffer.VertexCount()) + " vertices");
    }
    {
        // A clip change splits a batch even on the same texture, because a
        // scissor is per draw call.
        gui::GuiDrawQuad first = Quad({0, 0, 4, 4}, {0, 0, 4, 4}, "page");
        gui::GuiDrawQuad second = Quad({4, 0, 4, 4}, {0, 0, 4, 4}, "page");
        second.hasClip = true;
        second.clip = {0, 0, 8, 8};
        gui::GuiDrawQuad third = Quad({8, 0, 4, 4}, {0, 0, 4, 4}, "page");
        third.hasClip = true;
        third.clip = {0, 0, 8, 8};
        const gui::GuiVertexBuffer buffer =
            gui::BuildGuiVertices({first, second, third}, PageSize);
        Check(buffer.batches.size() == 2u,
            "a clip change did not split the batch, got "
                + std::to_string(buffer.batches.size()) + " batches");
        if (buffer.batches.size() == 2u)
        {
            Check(!buffer.batches[0].hasClip && buffer.batches[1].hasClip,
                "the clip did not land on the right batch");
            Check(buffer.batches[1].vertexCount == 12u,
                "the two clipped quads were not merged into one batch");
        }
    }

    // --- what is dropped ---------------------------------------------------
    {
        const std::vector<gui::GuiDrawQuad> quads = {
            Quad({0, 0, 0, 10}, {0, 0, 4, 4}, "page"),    // no width
            Quad({0, 0, 10, 0}, {0, 0, 4, 4}, "page"),    // no height
            Quad({0, 0, 4, 4}, {0, 0, 4, 4}, "absent"),   // unknown page
            Quad({0, 0, 4, 4}, {0, 0, 4, 4}, "page")      // the only real one
        };
        const gui::GuiVertexBuffer buffer =
            gui::BuildGuiVertices(quads, PageSize);
        Check(buffer.VertexCount() == 6u,
            "zero-area and unresolvable quads produced "
                + std::to_string(buffer.VertexCount())
                + " vertices, expected only the one real quad's 6");
        Check(buffer.batches.size() == 1u,
            "dropped quads still opened batches");
    }
    {
        // No resolver at all: textured quads cannot be sized, so none are
        // emitted -- but a fill needs no page and must survive.
        gui::GuiDrawQuad fill;
        fill.destination = {0, 0, 4, 4};
        const std::vector<gui::GuiDrawQuad> quads = {
            Quad({0, 0, 4, 4}, {0, 0, 4, 4}, "page"),
            fill
        };
        const gui::GuiVertexBuffer buffer =
            gui::BuildGuiVertices(quads, nullptr);
        Check(buffer.VertexCount() == 6u,
            "with no texture resolver, " + std::to_string(buffer.VertexCount())
                + " vertices were built -- expected only the untextured fill");
    }
    {
        const gui::GuiVertexBuffer buffer =
            gui::BuildGuiVertices({}, PageSize);
        Check(buffer.vertices.empty() && buffer.batches.empty(),
            "an empty draw list produced vertices");
    }

    if (failures != 0)
    {
        std::cerr << "gui vertex builder: " << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "gui vertex builder: passed (normalised UVs, unpacked "
              << "colours, consecutive batching and clip splits)\n";
    return 0;
}
