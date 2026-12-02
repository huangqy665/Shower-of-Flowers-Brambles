#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "kernel_runtime.hpp"

namespace dillen::apps {

class DiplomacyWarSnapshot
{
    using Integer = std::int64_t;
    using Value = kernel::MechanismValue;

public:
    struct Observer
    {
        kernel::EntityId country;
        std::string tag;
        std::optional<Integer> feltFromActor, resistance, alignmentFactor;
    };

    struct Province
    {
        kernel::EntityId region;
        std::int32_t span;
        std::optional<std::size_t> controller;
        std::vector<std::size_t> edgesInSourceOrder;
    };

    struct Terms
    {
        std::size_t actor, recipient, actingCapital;
        Integer units, sequence, lastWarUnits, effectiveNeutralityMilli, warCeilingMilli, nameOrder;
        std::optional<Integer> impact;
        bool actorHasFactionGroup;
    };

    static std::optional<Value> DeclarationFrame(const Terms& terms,
        const std::vector<Observer>& countries, const std::vector<Province>& provinces)
    {
        if (terms.actor >= countries.size() || terms.recipient >= countries.size() || terms.actor == terms.recipient
            || terms.actingCapital >= provinces.size() || !provinces[terms.actingCapital].region
            || !terms.impact || terms.units < 0 || terms.sequence < 0 || terms.lastWarUnits < -1
            || terms.lastWarUnits > terms.units || terms.effectiveNeutralityMilli < 0
            || terms.effectiveNeutralityMilli > 100000 || terms.warCeilingMilli < 0 || terms.nameOrder < 1)
            return std::nullopt;
        std::set<std::string> tags;
        std::set<std::uint64_t> identities;
        for (const auto& observer : countries)
            if (!observer.country || observer.tag.empty() || !tags.insert(observer.tag).second
                || !identities.insert(observer.country.value).second) return std::nullopt;
        for (const auto& province : provinces)
        {
            if (province.span < 0 || (province.controller && *province.controller >= countries.size())) return std::nullopt;
            for (const auto next : province.edgesInSourceOrder) if (next >= provinces.size()) return std::nullopt;
        }
        if (*terms.impact > std::numeric_limits<Integer>::max() - 1000) return std::nullopt;
        const auto scaled = Product(33000, 1000 + *terms.impact);
        if (!scaled) return std::nullopt;
        const Integer whole = *scaled / 1000 / (terms.actorHasFactionGroup ? 1 : 2);
        const Integer floor = whole / 20;
        std::vector<Integer> distance(provinces.size(), 99999), changes(countries.size(), 0);
        std::vector<bool> marked(countries.size(), false);
        std::deque<std::size_t> queue{terms.actingCapital};
        distance[terms.actingCapital] = 0;
        marked[terms.actor] = true;
        while (!queue.empty())
        {
            const auto current = queue.front();
            queue.pop_front();
            for (const auto next : provinces[current].edgesInSourceOrder)
            {
                const auto& province = provinces[next];
                const Integer far = distance[current] + (province.span < 30 ? 1 : province.span < 60 ? 2 : province.span < 90 ? 3 : 4);
                if (distance[next] <= far) continue;
                Integer left = std::max(whole - 130 * far, floor);
                if (province.controller && !marked[*province.controller] && left > 0)
                {
                    const auto index = *province.controller;
                    const auto& observer = countries[index];
                    if (!observer.resistance || !observer.alignmentFactor
                        || *observer.resistance < 1000 - std::numeric_limits<Integer>::max()) return std::nullopt;
                    const auto resisted = Product(left, 1000 - *observer.resistance);
                    if (!resisted) return std::nullopt;
                    left = *resisted / 1000;
                    const auto aligned = Product(left, *observer.alignmentFactor);
                    if (!aligned) return std::nullopt;
                    changes[index] = *aligned / 1000;
                    marked[index] = true;
                }
                distance[next] = far;
                if (left > 0) queue.push_back(next);
            }
        }
        Value::Object impacts;
        for (std::size_t index = 0; index < countries.size(); ++index)
        {
            if (index == terms.actor) continue;
            const auto& observer = countries[index];
            if (changes[index] && (!observer.feltFromActor || *observer.feltFromActor < 0
                || (changes[index] > 0 && *observer.feltFromActor > std::numeric_limits<Integer>::max() - changes[index])))
                return std::nullopt;
            Value::Object result;
            result["observer"] = Reference("dillen.country", observer.country);
            result["before_milli"] = Value(observer.feltFromActor.value_or(-1));
            result["delta_milli"] = Value(changes[index]);
            impacts[observer.tag] = Value(std::move(result));
        }
        Value::Object frame;
        frame["actor"] = Reference("dillen.country", countries[terms.actor].country);
        frame["recipient"] = Reference("dillen.country", countries[terms.recipient].country);
        frame["acting_capital"] = Reference("dillen.map.region", provinces[terms.actingCapital].region);
        frame["units"] = Value(terms.units);
        frame["sequence"] = Value(terms.sequence);
        frame["base_milli"] = Value(Integer{33000});
        frame["last_war_units"] = Value(terms.lastWarUnits);
        frame["effective_neutrality_milli"] = Value(terms.effectiveNeutralityMilli);
        frame["war_ceiling_milli"] = Value(terms.warCeilingMilli);
        frame["name_order"] = Value(terms.nameOrder);
        frame["impacts"] = Value(std::move(impacts));
        return Value(std::move(frame));
    }

private:
    static Value Reference(const char* type, kernel::EntityId id)
    {
        return Value(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity,
            kernel::StableEntityTypeId(type).value, id.value});
    }

    static std::optional<Integer> Product(Integer first, Integer second)
    {
        constexpr auto high = std::numeric_limits<Integer>::max();
        constexpr auto low = std::numeric_limits<Integer>::min();
        if (first > 0 && (second > high / first || second < low / first)) return std::nullopt;
        if (first < 0 && ((second > 0 && first < low / second) || (second < 0 && first < high / second)))
            return std::nullopt;
        return first * second;
    }
};

}
