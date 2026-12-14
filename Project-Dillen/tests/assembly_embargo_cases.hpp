#pragma once

#include "query_evaluator.hpp"

namespace dillen::tests {

inline auto AssemblyEmbargoCases()
{
    using Value = dillen::kernel::MechanismValue;
    using Object = Value::Object;
    using List = Value::List;
    using Status = dillen::runtime::QueryEvaluationStatus;
    using Integer = std::int64_t;
    struct Case {
        const char* name;
        Object inputs;
        Status status;
        std::optional<Object> spread;
        std::uint32_t instructionBudget;
    };

    const auto number = [](Integer value) { return Value(value); };
    const auto numbers = [](std::initializer_list<Integer> values) {
        List result;
        for (auto value : values) result.emplace_back(value);
        return Value(std::move(result));
    };
    const auto rate = [&](Integer resistance, Integer alignment) {
        return Value(Object{{"resistance_milli", number(resistance)}, {"alignment_factor_milli", number(alignment)}});
    };
    const auto party = [&](const char* key, std::initializer_list<Integer> nodes, List rates = {}) {
        return Value(Object{{"key", Value(key)}, {"nodes", numbers(nodes)}, {"rates", Value(std::move(rates))}});
    };
    const auto frame = [&](Value graph, std::initializer_list<Integer> unassigned, List parties,
                           Integer impact = 0, bool hasGroup = true) {
        return Object{{"graph", std::move(graph)}, {"start", number(1)}, {"exclude", Value("AAA")},
                      {"impact_milli", number(impact)}, {"has_faction_group", Value(hasGroup)},
                      {"unassigned", numbers(unassigned)}, {"partitions", Value(std::move(parties))}};
    };
    const auto replace = [](Object input, const char* key, Value value) {
        input[key] = std::move(value);
        return input;
    };
    const auto omit = [](Object input, const char* key) { input.erase(key); return input; };
    const auto check = [](const char* name, Object input, Status status, std::optional<Object> spread = std::nullopt,
                          std::uint32_t budget = 1000000) {
        return Case{name, Object{{"snapshot", Value(std::move(input))}}, status, std::move(spread), budget};
    };

    const auto graph = numbers({1,0, 1,2,2,3, 4,1,4, 1,1,5, 1,1,6, 1,1,4, 1,1,1, 1,0});
    const auto reversed = numbers({1,0, 1,2,3,2, 4,1,4, 1,1,5, 1,1,6, 1,1,4, 1,1,1, 1,0});
    const auto graphCase = [&](Value geometry, List firstRates, Integer impact = 0, bool hasGroup = true) {
        return frame(std::move(geometry), {2,3,5}, {party("AAA", {1}), party("BBB", {4}, std::move(firstRates)),
                     party("CCC", {6}, {rate(0,500)}), party("DDD", {7})}, impact, hasGroup);
    };
    const auto spread = [&](Integer first, Integer second) {
        return Object{{"BBB", number(first)}, {"CCC", number(second)}, {"DDD", number(0)}};
    };
    const auto direct = numbers({1,0, 1,1,2, 1,0});
    const auto pair = [&](List rates, Integer impact = 0) {
        return frame(direct, {}, {party("AAA", {1}), party("BBB", {2}, std::move(rates))}, impact);
    };
    const auto base = graphCase(graph, {rate(500,1000)});
    const auto oneHop = pair({rate(0,1000)});

    return std::vector<Case>{
        check("one_hop", oneHop, Status::Ok, Object{{"BBB", number(870)}}),
        check("fifo", base, Status::Ok, spread(175,110)),
        check("ordered_neighbours", graphCase(reversed, {rate(500,1000)}), Status::Ok, spread(175,240)),
        check("first_mark_blocks_then_shorter_path_reopens", graphCase(graph, {rate(1000,1000)}), Status::Ok, spread(0,240)),
        check("unaffiliated_floor_and_truncation", graphCase(graph, {rate(500,1000)}, 0, false), Status::Ok, spread(12,12)),
        check("negative_weight_toward_zero", graphCase(graph, {rate(500,-1)}, 4000), Status::Ok, spread(-2,2110)),
        check("zero_budget_ignores_absent_rates", graphCase(graph, {}, -1000), Status::Ok, spread(0,0)),
        check("only_feared_is_one_empty_map", frame(numbers({1,0, 1,0}), {}, {party("AAA", {1})}), Status::Ok, Object{}),
        check("positive_boundary", pair({rate(0,1000000)}, 999130), Status::Ok, Object{{"BBB", number(1000000000)}}),
        check("negative_boundary", pair({rate(2000,1000000)}, 999130), Status::Ok, Object{{"BBB", number(-1000000000)}}),

        check("absent_impact", omit(oneHop, "impact_milli"), Status::Empty),
        check("absent_faction_evidence", omit(oneHop, "has_faction_group"), Status::Empty),
        check("impact_out_of_range", replace(oneHop, "impact_milli", number(-1000001)), Status::Empty),
        check("capital_out_of_range", replace(oneHop, "start", number(3)), Status::Empty),
        check("unknown_feared", replace(oneHop, "exclude", Value("ZZZ")), Status::Empty),
        check("duplicate_tag", frame(direct, {}, {party("AAA",{1}), party("AAA",{2})}), Status::Empty),
        check("placeholder_tag", frame(direct, {}, {party("AAA",{1}), party("---",{2})}), Status::Empty),
        check("blank_tag", frame(direct, {}, {party("AAA",{1}), party("",{2})}), Status::Empty),
        check("reachable_rate_missing", pair({}), Status::Empty),
        check("late_missing_rate_discards_first_country", frame(graph, {2,3,5}, {party("AAA",{1}),
              party("BBB",{4},{rate(500,1000)}), party("CCC",{6}), party("DDD",{7})}), Status::Empty),
        check("missing_rate_member", pair({Value(Object{{"resistance_milli", number(0)}})}), Status::Empty),
        check("ambiguous_rates", pair({rate(0,1000),rate(0,1000)}), Status::Empty),
        check("resistance_out_of_range", pair({rate(1000001,1000)}), Status::Empty),
        check("alignment_out_of_range", pair({rate(0,-2)}), Status::Empty),
        check("positive_result_overflow", pair({rate(0,1000000)}, 999131), Status::Empty),
        check("negative_result_overflow", pair({rate(2000,1000000)}, 999131), Status::Empty),
        check("uncovered_is_not_vacant", frame(direct, {}, {party("AAA",{1}), party("BBB",{})}), Status::Empty),
        check("known_vacancy", frame(direct, {2}, {party("AAA",{1}), party("BBB",{})}), Status::Ok, Object{{"BBB", number(0)}}),

        check("bad_edge", replace(oneHop, "graph", numbers({1,0, 1,1,3, 1,0})), Status::Fault),
        check("packed_graph_also_checks_unreachable_edges", frame(numbers({1,0, 1,1,2, 1,0, 1,1,9}), {},
              {party("AAA",{1}), party("BBB",{2},{rate(0,1000)}), party("DDD",{3})}), Status::Fault),
        check("bad_step", replace(oneHop, "graph", numbers({1,0, 1,1,2, 0,0})), Status::Fault),
        check("missing_adjacency_count", replace(oneHop, "graph", numbers({1,0, 1,1,2, 1})), Status::Fault),
        check("two_controllers", frame(direct, {}, {party("AAA",{1,2}), party("BBB",{2})}), Status::Fault),
        check("instruction_budget", base, Status::BudgetExceeded, std::nullopt, 1),
        check("retry_after_failure", base, Status::Ok, spread(175,110))
    };
}

}
