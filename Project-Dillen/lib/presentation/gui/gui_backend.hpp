#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "gui_vertex_builder.hpp"

namespace dillen::presentation::gui {

// Rendering boundary for the existing CPU GUI interpreter. Backends receive
// its ordered triangles and decoded texture pages; they do not resolve UI.
class GuiBackend
{
public:
    struct DrawReport
    {
        std::size_t batches = 0;
        std::size_t skippedBatches = 0;
        std::size_t vertices = 0;
    };

    virtual ~GuiBackend() = default;
    virtual bool UploadTexture(std::string_view name, int width, int height,
        const std::vector<std::uint8_t>& rgba, std::string& message,
        bool linearFilter = false) = 0;
    virtual void Draw(const GuiVertexBuffer& buffer, int width, int height,
        DrawReport& report) = 0;
};

}
