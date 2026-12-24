#pragma once

#include <complex>
#include <optional>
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
    Cells Connected(std::uint32_t anchor, const Cells& members, const std::vector<Cells>& links);
    std::vector<AreaGlyph> Lay(const Cells& cells, const desktop::DesktopGlyphRun& run);

private:
    struct Bounds
    {
        int left, bottom, right, top;
        void Include(int column, int row);
    };
    struct Moments
    {
        Bounds extent;
        double count = 0, sumX = 0, sumY = 0, sumXX = 0, sumXY = 0, sumYY = 0;
    };
    const presentation::MapIndexRaster* raster_ = nullptr;
    std::vector<std::optional<Moments>> moments_;
    Cells marks_;
    std::uint32_t generation_ = 0;
    void NextGeneration();
    const Moments& Measure(std::uint32_t cell);
    std::vector<Bounds> bounds_;
    std::vector<bool> water_, blocked_;
    std::uint16_t At(int column, int row) const;
};

}
