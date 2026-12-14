#pragma once

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

#include "frozen_runtime_catalog.hpp"
#include "query_evaluator.hpp"
#include "standalone_session.hpp"
#include "static_definition.hpp"

namespace dillen::tests {

template<class Compile, class Evaluate>
bool CheckLicenceProjectionCases(const host::StandaloneSession& session, Compile&& compile,
                                 Evaluate&& evaluate, std::string& message)
{
    using Value = kernel::MechanismValue;
    using Object = Value::Object;
    using List = Value::List;
    using Integer = std::int64_t;
    using Status = runtime::QueryEvaluationStatus;

    kernel::CompiledQueryBinding power;
    if (!compile("diplomacy.licence.checked_power", power)) return false;
    const auto unitType = kernel::StableStaticDefinitionTypeId("dillen.unit.definition");
    const auto candidate = [&](const char* key, Object& row) {
        const auto name = std::string("dillen.unit.") + key;
        const auto id = kernel::StableStaticDefinitionId(unitType, name);
        const auto* unit = session.Catalog().FindStaticDefinition(id);
        if (!unit || unit->type != unitType) { message = "licence fixture missing catalog unit: " + name; return false; }
        row = {{"design", Value(kernel::MakeStaticDefinitionReference(unitType, id))}, {"licence.key", Value(key)},
               {"licence.domain", Value("air")}, {"licence.buyer_unlocked", Value(Integer{0})}};
        return true;
    };
    Object interceptor, multiRole;
    if (!candidate("interceptor", interceptor) || !candidate("multi_role", multiRole)) return false;
    Object unlocked = interceptor;
    unlocked["licence.buyer_unlocked"] = Value(Integer{1});

    struct Technology {
        const char* key;
        const char* path;
        std::initializer_list<double> changes;
        Integer sellerLevel = 1;
        std::optional<Integer> buyerLevel = std::nullopt;
    };
    const auto design = [](const Object& row, double base, std::initializer_list<Technology> technologies) {
        List sources;
        Object seller, buyer;
        for (const auto& tech : technologies)
        {
            List changes;
            for (double delta : tech.changes) changes.emplace_back(Object{{"air_attack", Value(delta)}});
            sources.emplace_back(Object{{"key", Value(tech.key)}, {"path", Value(tech.path)},
                {"line", Value(Integer{1})}, {"column", Value(Integer{1})}, {"changes", Value(std::move(changes))}});
            seller.emplace(tech.key, Value(tech.sellerLevel));
            if (tech.buyerLevel) buyer.emplace(tech.key, Value(*tech.buyerLevel));
        }
        List sides{Value(Object{{"side", Value("seller")}, {"levels", Value(std::move(seller))}})};
        if (!buyer.empty()) sides.emplace_back(Object{{"side", Value("buyer")}, {"levels", Value(std::move(buyer))}});
        return Value(Object{{"candidate", Value(row)}, {"bases", Value(Object{{"air_attack", Value(base)}})},
                            {"technologies", Value(std::move(sources))}, {"sides", Value(std::move(sides))}});
    };

    struct Expected { const Object& candidate; Integer seller; Integer buyer = 0; };
    const auto check = [&](const char* label, List designs, std::initializer_list<Expected> expected) {
        const Object inputs{{"designs", Value(std::move(designs))}};
        const auto result = [&] {
            if constexpr (std::is_invocable_v<Evaluate&, const kernel::CompiledQueryBinding&, const Object&, std::uint32_t>)
                return evaluate(power, inputs, std::uint32_t{1000000});
            else return evaluate(power, inputs);
        }();
        const bool empty = expected.size() == 0;
        const std::string prefix = std::string("diplomacy.licence.checked_power/") + label + ": ";
        if (result.status != (empty ? Status::Empty : Status::Ok) || result.items.size() != expected.size())
        {
            message = prefix + "expected " + (empty ? "Empty" : "Ok") + " with " + std::to_string(expected.size())
                + " rows; got status=" + std::to_string(static_cast<int>(result.status))
                + ", rows=" + std::to_string(result.items.size()) + "; " + result.message;
            return false;
        }
        for (const auto& wanted : expected)
        {
            Object fields = wanted.candidate;
            fields["licence.seller_power"] = Value(wanted.seller);
            fields["licence.buyer_power"] = Value(wanted.buyer);
            const Value row(std::move(fields));
            if (std::none_of(result.items.begin(), result.items.end(), [&](const auto& item) { return item.value == row; }))
            {
                message = prefix + "missing expected " + std::get<std::string>(wanted.candidate.at("licence.key").data)
                    + " row with seller=" + std::to_string(wanted.seller) + ", buyer=" + std::to_string(wanted.buyer);
                return false;
            }
        }
        return true;
    };

    return check("ordinary_and_locked_buyer",
        {design(unlocked, 1.0, {{"t", "a", {0.25}, 2, 1}}), design(multiRole, 1.0, {{"t", "a", {0.25}, 2, -1}})},
        {{unlocked, 2000, 1750}, {multiRole, 2000}})
        && check("inclusive_signed_milli_bounds",
            {design(interceptor, 100000.0, {{"t", "a", {-100000.0, 100000.0009}}}),
             design(multiRole, -100000.0009, {{"t", "a", {100000.0, -100000.0009}}})},
            {{interceptor, 100000500}, {multiRole, -99999500}})
        && check("base_one_milli_outside",
            {design(interceptor, 100000.001, {}), design(multiRole, -100000.001, {})}, {})
        && check("oversized_added_despite_valid_total",
            {design(interceptor, -100000.0, {{"t", "a", {50000.0005}, 2}}),
             design(multiRole, 100000.0, {{"t", "a", {-100000.001}}})}, {})
        && check("invalid_prefix_despite_valid_final",
            {design(interceptor, 99999.0, {{"t", "a", {2.0, -2.0}}}),
             design(multiRole, -99999.0, {{"t", "a", {-2.0, 2.0}}})}, {})
        && check("source_order_rejects_first_design_only",
            {design(interceptor, 99999.0, {{"alpha", "b", {-2.0}}, {"zeta", "a", {2.0}}}),
             design(multiRole, 99999.0, {{"alpha", "b", {2.0}}, {"zeta", "a", {-2.0}}})},
            {{multiRole, 99999500}})
        && check("negative_level_even_without_changes",
            {design(multiRole, 1.0, {{"t", "a", {}, -1}}), design(unlocked, 1.0, {{"t", "a", {0.25}, 2, -1}})}, {})
        && check("representable_outliers_before_scaling",
            {design(interceptor, 1.0e12, {}), design(multiRole, 0.0, {{"t", "a", {-1.0e12}}})}, {});
}

}
