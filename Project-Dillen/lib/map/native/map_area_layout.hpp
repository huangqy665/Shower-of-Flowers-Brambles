#pragma once

#include <complex>
#include <vector>

#include "desktop_gui.hpp"
#include "gpu_picking.hpp"

namespace dillen::map_native {

struct AreaGlyph
{
    std::string texture;
    presentation::gui::GuiRect source;
    std::complex<double> centre, tangent;
};

class AreaLayout
{
public:
    using Cells = std::vector<std::uint32_t>;

    void Bind(const presentation::MapIndexRaster& raster, const Cells& water, const Cells& blocked);
    Cells Connected(std::uint32_t anchor, const Cells& members, const std::vector<Cells>& links) const;
    std::vector<AreaGlyph> Lay(const Cells& cells, const desktop::DesktopGlyphRun& run) const;

private:
    struct Bounds
    {
        int left, bottom, right, top;
        void Include(int column, int row);
    };
    const presentation::MapIndexRaster* raster_ = nullptr;
    std::vector<Bounds> bounds_;
    std::vector<bool> water_, blocked_;
    std::uint16_t At(int column, int row) const;
};

}
