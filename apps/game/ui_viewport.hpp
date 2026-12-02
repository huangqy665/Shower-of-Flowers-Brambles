#pragma once

#include <algorithm>
#include <cmath>

namespace dillen::apps {

struct PlayerUiViewport
{
    double scale = 1.0;
    int width = 1600;
    int height = 900;

    static PlayerUiViewport Fit(int pixelsWide, int pixelsHigh)
    {
        const double factor = std::min(std::max(1, pixelsWide) / 1600.0, std::max(1, pixelsHigh) / 900.0);
        return {factor, static_cast<int>(std::ceil(pixelsWide / factor)), static_cast<int>(std::ceil(pixelsHigh / factor))};
    }

    int Logical(double pixel) const { return static_cast<int>(std::lround(pixel / scale)); }
    int Pixel(double logical) const { return static_cast<int>(std::lround(logical * scale)); }
};

}
