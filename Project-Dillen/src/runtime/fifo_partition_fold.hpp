#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "mechanism_value.hpp"

namespace dillen::runtime {

template<class TakeWork>
std::optional<kernel::MechanismValue> FifoPartitionFold(const kernel::MechanismValue& graph,
    const kernel::MechanismValue& parameters, TakeWork takeWork, bool& incomplete)
{
    incomplete = false;
    using Value = kernel::MechanismValue;
    using Number = std::int64_t;
    constexpr auto high = std::numeric_limits<Number>::max();
    constexpr auto low = std::numeric_limits<Number>::min();
    const auto member = [](const Value& object, const char* key) -> const Value* {
        const auto* entries = std::get_if<Value::Object>(&object.data);
        if (!entries) return nullptr;
        const auto found = entries->find(key);
        return found == entries->end() ? nullptr : &found->second;
    };
    const auto number = [&](const Value& object, const char* key) -> const Number* {
        const auto* value = member(object, key);
        return value ? std::get_if<Number>(&value->data) : nullptr;
    };
    const auto product = [](Number left, Number right) -> std::optional<Number> {
        if (left > 0 && ((right > 0 && left > high / right) || (right < 0 && right < low / left)))
            return {};
        if (left < 0 && ((right > 0 && left < low / right) || (right < 0 && left < high / right)))
            return {};
        return left * right;
    };
    const auto* packed = std::get_if<Value::List>(&graph.data);
    const auto* start = number(parameters, "start");
    const auto* budget = number(parameters, "budget");
    const auto* minimum = number(parameters, "minimum");
    const auto* cost = number(parameters, "loss");
    const auto* scale = number(parameters, "divisor");
    const auto* limit = number(parameters, "limit");
    const auto* excluded = member(parameters, "exclude");
    const auto* partitions = member(parameters, "partitions");
    const auto* omit = excluded ? std::get_if<std::string>(&excluded->data) : nullptr;
    const auto* groups = partitions ? std::get_if<Value::List>(&partitions->data) : nullptr;
    if (!packed || !start || !budget || !minimum || !cost || *cost < 0 || !scale || *scale <= 0
        || !limit || *limit <= 0 || !omit || !groups || !takeWork(packed->size()) || !takeWork(groups->size()))
        return {};
    struct Node { Number cost; std::size_t begin, end; };
    std::vector<Node> nodes;
    std::vector<std::size_t> edges;
    for (std::size_t cursor = 0; cursor < packed->size(); )
    {
        if (packed->size() - cursor < 2) return {};
        const auto* step = std::get_if<Number>(&(*packed)[cursor++].data);
        const auto* count = std::get_if<Number>(&(*packed)[cursor++].data);
        if (!step || *step <= 0 || !count || *count < 0
            || static_cast<std::uint64_t>(*count) > packed->size() - cursor) return {};
        const auto begin = edges.size();
        for (Number index = 0; index < *count; ++index)
        {
            const auto* end = std::get_if<Number>(&(*packed)[cursor++].data);
            if (!end || *end < 0 || static_cast<std::uint64_t>(*end) > packed->size()) return {};
            edges.emplace_back(static_cast<std::size_t>(*end));
        }
        nodes.push_back({*step, begin, edges.size()});
    }
    if (*start < 0 || static_cast<std::uint64_t>(*start) >= nodes.size()
        || std::any_of(edges.begin(), edges.end(), [&](auto index) { return index >= nodes.size(); })) return {};
    struct Partition { const std::string* key; const Value* rates; bool marked; };
    std::vector<Partition> labels;
    std::vector<std::size_t> owners(nodes.size(), groups->size());
    Value::Object output;
    bool foundExcluded = false;
    for (const auto& entry : *groups)
    {
        const auto* key = member(entry, "key");
        const auto* ids = member(entry, "nodes");
        const auto* name = key ? std::get_if<std::string>(&key->data) : nullptr;
        const auto* list = ids ? std::get_if<Value::List>(&ids->data) : nullptr;
        if (!name || name->empty() || !list || !takeWork(list->size())) return {};
        const bool skip = *name == *omit;
        if (skip ? foundExcluded : !output.emplace(*name, Value(Number{0})).second) return {};
        if (skip) foundExcluded = true;
        for (const auto& item : *list)
        {
            const auto* index = std::get_if<Number>(&item.data);
            if (!index || *index < 0 || static_cast<std::uint64_t>(*index) >= nodes.size()
                || owners[static_cast<std::size_t>(*index)] != groups->size()) return {};
            owners[static_cast<std::size_t>(*index)] = labels.size();
        }
        labels.push_back({name, member(entry, "rates"), skip});
    }
    if (!foundExcluded) return {};
    const auto* neutral = member(parameters, "unassigned");
    const auto* unassigned = neutral ? std::get_if<Value::List>(&neutral->data) : nullptr;
    const auto* sentinel = number(parameters, "sentinel");
    if (!unassigned || !sentinel || *sentinel < 0 || static_cast<std::uint64_t>(*sentinel) >= nodes.size()
        || !takeWork(unassigned->size()) || !takeWork(nodes.size())) return {};
    std::vector<bool> vacant(nodes.size(), false);
    vacant[static_cast<std::size_t>(*sentinel)] = true;
    for (const auto& item : *unassigned)
    {
        const auto* index = std::get_if<Number>(&item.data);
        if (!index || *index < 0 || static_cast<std::uint64_t>(*index) >= nodes.size()
            || vacant[static_cast<std::size_t>(*index)]) return {};
        vacant[static_cast<std::size_t>(*index)] = true;
    }
    for (std::size_t index = 0; index < nodes.size(); ++index)
    {
        if (vacant[index] && owners[index] != groups->size()) return {};
        if (!vacant[index] && owners[index] == groups->size()) { incomplete = true; return {}; }
    }
    std::vector<Number> distances(nodes.size(), *limit);
    std::deque<std::size_t> pending{static_cast<std::size_t>(*start)};
    distances[pending.front()] = 0;
    while (!pending.empty())
    {
        const auto current = pending.front();
        pending.pop_front();
        const auto& row = nodes[current];
        if (!takeWork(1 + row.end - row.begin)) return {};
        for (auto index = row.begin; index < row.end; ++index)
        {
            const auto next = edges[index];
            if (distances[current] > high - nodes[next].cost) return {};
            const auto far = distances[current] + nodes[next].cost;
            if (distances[next] <= far) continue;
            distances[next] = far;
            const auto loss = product(*cost, far);
            if (!loss || *budget < low + *loss) return {};
            auto left = std::max(*minimum, *budget - *loss);
            const auto label = owners[next];
            if (left > 0 && label != labels.size() && !labels[label].marked)
            {
                auto& group = labels[label];
                const auto* rates = group.rates ? std::get_if<Value::List>(&group.rates->data) : nullptr;
                if (!rates || rates->size() != 1) { incomplete = true; return {}; }
                const auto* pass = number((*rates)[0], "pass");
                const auto* weight = number((*rates)[0], "weight");
                if (!pass || !weight) return {};
                const auto adjusted = product(left, *pass);
                if (!adjusted) return {};
                left = *adjusted / *scale;
                const auto weighted = product(left, *weight);
                if (!weighted) return {};
                output[*group.key] = Value(*weighted / *scale);
                group.marked = true;
            }
            if (left > 0) pending.push_back(next);
        }
    }
    return Value(std::move(output));
}

}
