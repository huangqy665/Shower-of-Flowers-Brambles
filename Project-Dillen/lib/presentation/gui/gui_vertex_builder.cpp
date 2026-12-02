#include "gui_vertex_builder.hpp"

namespace dillen::presentation::gui {

namespace {

bool SameClip(const GuiDrawQuad& quad, const GuiVertexBatch& batch)
{
    if (quad.hasClip != batch.hasClip)
    {
        return false;
    }
    if (!quad.hasClip)
    {
        return true;
    }
    return quad.clip.x == batch.clip.x
        && quad.clip.y == batch.clip.y
        && quad.clip.width == batch.clip.width
        && quad.clip.height == batch.clip.height;
}

}

GuiVertexBuffer BuildGuiVertices(
    const std::vector<GuiDrawQuad>& quads,
    const std::function<bool(std::string_view name, int& width, int& height)>&
        textureSize
)
{
    GuiVertexBuffer buffer;
    buffer.vertices.reserve(
        quads.size()
        * GuiVertexBuffer::kVerticesPerQuad
        * GuiVertexBuffer::kFloatsPerVertex
    );

    for (const GuiDrawQuad& quad : quads)
    {
        // A zero-area destination draws nothing. Dropped here rather than
        // uploaded, because six degenerate vertices cost a draw call's worth
        // of bandwidth and rasterise to nothing.
        if (quad.destination.width <= 0 || quad.destination.height <= 0)
        {
            continue;
        }

        const bool textured = !quad.texture.empty();
        float u0 = 0.0f;
        float v0 = 0.0f;
        float u1 = 0.0f;
        float v1 = 0.0f;
        if (textured)
        {
            int width = 0;
            int height = 0;
            if (!textureSize
                || !textureSize(quad.texture, width, height)
                || width <= 0
                || height <= 0)
            {
                // The texture went away between building the list and
                // building its vertices. Skipped rather than drawn with
                // whatever UVs a zero size would produce -- that is a full
                // white quad over the interface, which looks like a rendering
                // bug rather than a missing sprite.
                continue;
            }
            const float pageWidth = static_cast<float>(width);
            const float pageHeight = static_cast<float>(height);
            u0 = static_cast<float>(quad.source.x) / pageWidth;
            v0 = static_cast<float>(quad.source.y) / pageHeight;
            u1 = static_cast<float>(quad.source.x + quad.source.width)
                / pageWidth;
            v1 = static_cast<float>(quad.source.y + quad.source.height)
                / pageHeight;
        }

        const float red = static_cast<float>(quad.colour & 0xFFu) / 255.0f;
        const float green =
            static_cast<float>((quad.colour >> 8) & 0xFFu) / 255.0f;
        const float blue =
            static_cast<float>((quad.colour >> 16) & 0xFFu) / 255.0f;
        const float alpha =
            static_cast<float>((quad.colour >> 24) & 0xFFu) / 255.0f;

        const float left = static_cast<float>(quad.destination.x);
        const float top = static_cast<float>(quad.destination.y);
        const float right = left + static_cast<float>(quad.destination.width);
        const float bottom = top + static_cast<float>(quad.destination.height);

        // V is NOT flipped. The decoders normalise every page to top row
        // first, and the destination is in viewport pixels with y down, so
        // source top maps to destination top and the two agree without a
        // flip anywhere. Writing it down because "add a 1 - v" is the first
        // thing anybody tries when a sprite looks wrong, and here it would
        // be the bug rather than the fix.
        const float corners[GuiVertexBuffer::kVerticesPerQuad][4] = {
            {left, top, u0, v0},
            {right, top, u1, v0},
            {right, bottom, u1, v1},
            {left, top, u0, v0},
            {right, bottom, u1, v1},
            {left, bottom, u0, v1}
        };

        // A new batch whenever the texture or the clip changes. Consecutive
        // only -- see the header for why the order is never rearranged.
        if (buffer.batches.empty()
            || buffer.batches.back().texture != quad.texture
            || !(buffer.batches.back().effect == quad.effect)
            || !SameClip(quad, buffer.batches.back()))
        {
            GuiVertexBatch batch;
            batch.texture = quad.texture;
            batch.clip = quad.clip;
            batch.hasClip = quad.hasClip;
            batch.firstVertex = buffer.VertexCount();
            batch.vertexCount = 0;
            batch.effect = quad.effect;
            buffer.batches.push_back(std::move(batch));
        }

        for (const float* corner : corners)
        {
            buffer.vertices.push_back(corner[0]);
            buffer.vertices.push_back(corner[1]);
            buffer.vertices.push_back(corner[2]);
            buffer.vertices.push_back(corner[3]);
            buffer.vertices.push_back(red);
            buffer.vertices.push_back(green);
            buffer.vertices.push_back(blue);
            buffer.vertices.push_back(alpha);
            buffer.vertices.push_back(textured ? 1.0f : 0.0f);
        }
        buffer.batches.back().vertexCount +=
            GuiVertexBuffer::kVerticesPerQuad;
    }
    return buffer;
}

}
