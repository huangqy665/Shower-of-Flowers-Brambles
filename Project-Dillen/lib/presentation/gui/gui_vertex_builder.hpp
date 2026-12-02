#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "gui_draw_list.hpp"

namespace dillen::presentation::gui {

// Quads turned into vertices and batches, with no graphics API.
//
// This is the last step before a backend, and deliberately the last step that
// can still be read by a probe. Everything a GL or Vulkan or software renderer
// would otherwise do on its own -- normalising texel coordinates, unpacking
// colours, expanding a rectangle into two triangles, deciding where one draw
// call ends and the next begins -- is arithmetic, and arithmetic that is wrong
// in ways a screenshot hides: a V axis flipped, a colour channel rotated, a
// batch boundary in the wrong place so one sprite draws with another's
// texture. None of those need a GPU to catch.
//
// The vertex layout matches what presentation's overlay pass already uploads,
// nine floats per vertex:
//
//     x  y      viewport pixels, y down
//     u  v      NORMALISED 0..1, not texels
//     r  g  b  a
//     textured  1.0 to sample the texture, 0.0 for a flat fill
//
// UVs are normalised here rather than in the shader, which is where the two
// paths differ. The font overlay has one atlas and can hand its size to the
// vertex shader as a uniform; a GUI frame samples many textures of different
// sizes, so the division has to happen per quad -- and doing it here makes it
// checkable.

struct GuiVertexBatch
{
    // The sprite resource name, or empty for untextured fills. A backend maps
    // this to whatever it uploaded; nothing here knows about texture objects.
    std::string texture;
    // Scissor for this batch. Batches split on a clip change as well as a
    // texture change, because a scissor is per draw call.
    GuiRect clip;
    bool hasClip = false;
    // Into the vertex array, in vertices (not floats, not quads).
    std::size_t firstVertex = 0;
    std::size_t vertexCount = 0;
    GuiColourEffect effect;
};

struct GuiVertexBuffer
{
    std::vector<float> vertices;
    std::vector<GuiVertexBatch> batches;

    static constexpr std::size_t kFloatsPerVertex = 9;
    static constexpr std::size_t kVerticesPerQuad = 6;

    std::size_t VertexCount() const
    {
        return vertices.size() / kFloatsPerVertex;
    }
};

// Builds the vertex buffer for a draw list.
//
// `textureSize` answers the same question it answers for the draw list, and
// for the same reason -- the UV division needs the page's real dimensions. It
// is asked again rather than carried on the quad because a quad is a
// description of what to draw, not a snapshot of the texture table: between
// building a list and drawing it, a texture may have been re-uploaded at a
// different size, and the second answer is the right one.
//
// Quads are visited in list order and consecutive quads sharing a texture and
// a clip go in one batch. Order is never rearranged to make bigger batches:
// the list is already sorted by z, and reordering would put a sprite behind
// something it was meant to cover.
GuiVertexBuffer BuildGuiVertices(
    const std::vector<GuiDrawQuad>& quads,
    const std::function<bool(std::string_view name, int& width, int& height)>&
        textureSize
);

}
