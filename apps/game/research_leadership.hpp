#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <string>

namespace dillen::apps {

struct ResearchLeadershipDrag
{
    using Shares = std::array<std::int64_t, 4>;
    static constexpr std::int64_t scale = 32768;
    inline static constexpr std::array<const char*, 4> screenKeys{"research", "espionage", "diplomacy", "officers"};
    int row = -1;
    int locks = 0;
    std::int64_t revision = -1;
    std::int64_t grossMilli = 0;
    double initialNormalized = 0.0;
    bool fromTrack = false;
    Shares original{}, preview{};

    static bool ValidGross(std::int64_t gross)
    { return gross >= 0 && gross <= std::numeric_limits<std::int64_t>::max() / (2 * scale); }

    static std::int64_t Cents(std::int64_t gross, std::int64_t share)
    { return (gross * share + 5 * scale) / (10 * scale); }

    static std::string Points(std::int64_t cents)
    { return std::to_string(cents / 100) + (cents % 100 < 10 ? ".0" : ".") + std::to_string(cents % 100); }

    bool Editable() const
    { return grossMilli > 0 && ValidGross(grossMilli) && row >= 0 && row < 4 && !(locks & (1 << row)) && (locks | (1 << row)) != 15; }

    void MoveToCents(std::int64_t target)
    {
        preview = original;
        if (!Editable()) return;
        const auto maximum = Cents(grossMilli, scale);
        target = std::clamp(target, std::int64_t{}, maximum);
        const auto current = Cents(grossMilli, original[row]);
        const auto requested = target == 0 ? 0 : target == maximum ? scale : (target * 10 * scale + grossMilli / 2) / grossMilli;
        if (target == current && target != 0 && target != maximum) return;
        preview[row] = requested;
        if (target > current) preview[row] = std::max(preview[row], original[row] + 1);
        if (target < current) preview[row] = std::min(preview[row], original[row] - 1);
        std::int64_t limit = scale;
        for (int index = 0; index < 4; ++index)
            if (locks & (1 << index)) limit -= original[index];
        preview[row] = std::clamp(preview[row], std::int64_t{}, limit);
        if (preview[row] == original[row]) return;
        auto remainder = scale - std::accumulate(preview.begin(), preview.end(), std::int64_t{});
        while (remainder)
        {
            int available = 0;
            for (int index = 0; index < 4; ++index)
                if (index != row && !(locks & (1 << index)) && (remainder > 0 ? preview[index] < scale : preview[index] > 0)) ++available;
            if (!available) { preview[row] = std::clamp(preview[row] + remainder, std::int64_t{}, scale); break; }
            const auto step = remainder / available;
            const auto sign = remainder > 0 ? 1 : -1;
            auto odd = std::abs(remainder % available);
            for (int index = 3; index >= 0; --index)
            {
                const auto old = preview[index];
                if (index == row || (locks & (1 << index)) || (sign > 0 ? old == scale : old == 0)) continue;
                preview[index] = std::clamp(old + step + (odd > 0 ? sign : 0), std::int64_t{}, scale);
                if (odd > 0) --odd;
                remainder -= preview[index] - old;
            }
        }
    }

    bool Step(int direction)
    {
        preview = original;
        if (!Editable() || (direction != 1 && direction != -1)) return false;
        const auto target = Cents(grossMilli, original[row]) + direction;
        MoveToCents(target);
        if (Cents(grossMilli, preview[row]) == target) return true;
        preview = original;
        return false;
    }

    void Move(double normalized)
    {
        preview = original;
        if (Editable() && std::isfinite(normalized) && normalized != initialNormalized)
            MoveToCents(std::llround(std::clamp(normalized, 0.0, 1.0) * grossMilli / 10.0));
    }

    std::int64_t NativePair(int first) const { return preview[3 - first] + 65536 * preview[2 - first]; }
};

}
