#pragma once

#include <algorithm>
#include <cstdint>

namespace dillen::apps {

class MapLabelFade
{
public:
    double Update(bool visible, std::uint64_t milliseconds, std::uint32_t duration)
    {
        return Update(visible, milliseconds, duration, duration);
    }

    double Update(bool visible, std::uint64_t milliseconds, std::uint32_t fadeIn, std::uint32_t fadeOut)
    {
        if (initialized_ && milliseconds >= previousTime_)
        {
            const auto duration = previousVisible_ ? fadeIn : fadeOut;
            const double step = duration ? static_cast<double>(milliseconds - previousTime_) / duration : 1.0;
            opacity_ = std::clamp(opacity_ + (previousVisible_ ? step : -step), 0.0, 1.0);
        }
        previousTime_ = milliseconds;
        previousVisible_ = visible;
        initialized_ = true;
        return opacity_;
    }

    double Opacity() const { return opacity_; }

private:
    double opacity_ = 0.0;
    std::uint64_t previousTime_ = 0;
    bool initialized_ = false;
    bool previousVisible_ = false;
};

}
