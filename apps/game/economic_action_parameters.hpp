#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace dillen::apps::economic {

inline constexpr std::array<std::pair<std::string_view, std::string_view>, 6> TradeSliders{{
    {"crude_slider", "crude_oil"}, {"fuel_slider", "fuel"}, {"supplies_slider", "supplies"},
    {"metal_slider", "metal"}, {"rare_met_slider", "rare_materials"}, {"energy_slider", "energy"}
}};

inline std::optional<std::string> NextTradeEdit(std::string_view widget, int frozenPlace, int requestedPlace)
{
    const auto slider = std::find_if(TradeSliders.begin(), TradeSliders.end(),
        [widget](const auto& entry) { return entry.first == widget; });
    if (slider == TradeSliders.end() || frozenPlace < 0 || frozenPlace > 1000
        || requestedPlace < 0 || requestedPlace > 1000 || frozenPlace == requestedPlace) return std::nullopt;
    std::string entry(slider->second);
    if (requestedPlace == 500) return entry + "_reset";
    entry += requestedPlace > frozenPlace ? "_buy" : "_sell";
    const int distance = std::max(requestedPlace, frozenPlace) - std::min(requestedPlace, frozenPlace);
    if (distance >= 100) entry += "_100";
    else if (distance >= 10) entry += "_10";
    return entry;
}

struct ThreatObserver
{
    std::string tag;
    std::optional<std::int64_t> resistanceMilli, alignmentFactorMilli;
};

struct ThreatProvince
{
    std::optional<int> spanPixels, controllerIndex;
    std::optional<std::vector<std::size_t>> orderedNeighbours;
};

using SpreadMilli = std::map<std::string, std::int64_t>;

inline std::optional<SpreadMilli> ProjectEmbargoThreat(
    const std::vector<ThreatProvince>& provinces, std::size_t actingCapital,
    const std::vector<ThreatObserver>& countries, std::size_t fearedIndex,
    std::optional<std::int64_t> impactMilli, std::optional<bool> hasFactionGroup)
{
    if (actingCapital >= provinces.size() || fearedIndex >= countries.size() || !impactMilli || !hasFactionGroup
        || *impactMilli < -1000000 || *impactMilli > 1000000) return std::nullopt;
    SpreadMilli spread;
    for (const auto& country : countries)
        if (country.tag.empty() || country.tag == "---" || !spread.emplace(country.tag, 0).second)
            return std::nullopt;
    spread.erase(countries[fearedIndex].tag);
    const auto whole = (1000 + *impactMilli) / (*hasFactionGroup ? 1 : 2);
    const auto minimum = whole * 50 / 1000;
    std::vector<int> distance(provinces.size(), 99999);
    std::vector<bool> marked(countries.size(), false);
    std::deque<std::size_t> queue{actingCapital};
    distance[actingCapital] = 0;
    marked[fearedIndex] = true;
    while (!queue.empty())
    {
        const auto current = queue.front();
        queue.pop_front();
        if (!provinces[current].orderedNeighbours) return std::nullopt;
        for (const auto next : *provinces[current].orderedNeighbours)
        {
            if (next >= provinces.size()) return std::nullopt;
            const auto& province = provinces[next];
            if (!province.spanPixels || *province.spanPixels < 0) return std::nullopt;
            const int span = *province.spanPixels;
            const int far = distance[current] + (span < 30 ? 1 : span < 60 ? 2 : span < 90 ? 3 : 4);
            if (distance[next] <= far) continue;
            auto left = std::max(whole - 130 * far, minimum);
            if (!province.controllerIndex) return std::nullopt;
            const int holder = *province.controllerIndex;
            if (holder < -1 || (holder >= 0 && static_cast<std::size_t>(holder) >= countries.size()))
                return std::nullopt;
            if (holder >= 0 && !marked[holder] && left > 0)
            {
                const auto& observer = countries[holder];
                if (!observer.resistanceMilli || !observer.alignmentFactorMilli
                    || *observer.resistanceMilli < -1000000 || *observer.resistanceMilli > 1000000
                    || *observer.alignmentFactorMilli < -1 || *observer.alignmentFactorMilli > 1000000)
                    return std::nullopt;
                left = left * (1000 - *observer.resistanceMilli) / 1000;
                const auto change = left * *observer.alignmentFactorMilli / 1000;
                if (change < -1000000000 || change > 1000000000) return std::nullopt;
                spread.at(observer.tag) = change;
                marked[holder] = true;
            }
            distance[next] = far;
            if (left > 0) queue.push_back(next);
        }
    }
    return spread;
}

}
