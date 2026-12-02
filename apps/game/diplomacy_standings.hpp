#pragma once

#include <map>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "query_evaluator.hpp"
#include "semantic_algorithm_executor.hpp"
#include "world_query_snapshot.hpp"

namespace dillen::apps {

class DiplomacyStandings
{
public:
    std::optional<int> WholeTowards(kernel::EntityId target) const
    {
        const auto found = values_.find(target);
        if (found == values_.end()) return std::nullopt;
        return static_cast<int>(found->second);
    }

    template<class Query>
    bool Read(const world::EntityRecord& observer, runtime::SemanticQueryContext context,
        const Query& read, std::string& error)
    {
        values_.clear();
        const auto countryId = [&](const kernel::MechanismReference* ref) -> kernel::EntityId {
            if (!ref || ref->kind != kernel::MechanismReferenceKind::Entity || ref->type != observer.type.value) return {};
            const auto* country = context.query.Entities().Find(kernel::EntityId{ref->value});
            return country && country->type == observer.type ? country->id : kernel::EntityId{};
        };
        const auto publish = [&](kernel::EntityId target, const double* value) {
            if (!value || !(*value >= -200.0 && *value <= 200.0))
            { error = "Invalid directed diplomatic standing"; return false; }
            values_.emplace(target, *value);
            return true;
        };
        runtime::QueryEvaluationResult senders, field;
        if (!read("pair_senders", {}, senders)) return false;
        std::map<kernel::EntityId, kernel::EntityId> pairs;
        for (const auto& item : senders.items)
        {
            if (countryId(std::get_if<kernel::MechanismReference>(&item.value.data)) != observer.id) continue;
            const kernel::EntityId pair{item.subject.id};
            if (!read("pair_receiver", pair, field)) return false;
            if (field.items.empty()) continue;
            const auto target = countryId(std::get_if<kernel::MechanismReference>(&field.items.front().value.data));
            if (!target) continue;
            const auto [entry, unique] = pairs.emplace(target, pair);
            if (!unique) entry->second = {};
        }
        for (const auto& [target, pair] : pairs)
        {
            if (!pair) continue;
            if (!read("current_standing", pair, field)) return false;
            if (!field.items.empty() && !publish(target, std::get_if<double>(&field.items.front().value.data))) return false;
        }

        runtime::QueryEvaluationResult opening;
        if (!read("opening_relations", observer.id, opening)) return false;
        if (opening.items.empty()) return true;
        const auto* rows = std::get_if<kernel::MechanismValue::Object>(&opening.items.front().value.data);
        if (!rows) { error = "Invalid opening_relation projection"; return false; }
        const auto program = kernel::StableContextProgramId("dillen.diplomacy.opening_evidence::pair");
        const auto bound = kernel::StableContextPredicateId(program, "bound");
        const auto found = kernel::StableContextPredicateId(program, "relation_found");
        const auto interval = kernel::StableStaticDefinitionTypeId("dillen.diplomacy.history_interval");
        context.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            observer.type.value, observer.id.value, {}};
        for (const auto& [tag, row] : *rows)
        {
            const auto* record = std::get_if<kernel::MechanismValue::Object>(&row.data);
            if (!record) continue;
            const auto* state = Member<std::string>(*record, "state");
            if (!state || *state != "found") continue;
            const auto* receiver = Member<kernel::MechanismReference>(*record, "target");
            const auto target = countryId(receiver);
            if (!target || values_.count(target)) continue;
            const auto channel = pairs.find(target);
            if (channel != pairs.end() && !channel->second) continue;
            const auto* source = Member<kernel::MechanismReference>(*record, "source");
            if (!source || source->kind != kernel::MechanismReferenceKind::StaticDefinition || source->type != interval.value) continue;
            const auto* definition = context.catalog.FindStaticDefinition(kernel::StaticDefinitionId{source->value});
            if (!definition || definition->type != interval) continue;
            if (!read("country_tag", target, field)) return false;
            const auto* actualTag = field.items.empty() ? nullptr : std::get_if<std::string>(&field.items.front().value.data);
            if (!actualTag || *actualTag != tag) continue;
            context.roles = {std::vector<kernel::MechanismReference>{*receiver}};
            bool confirmed = true;
            for (const auto predicate : {bound, found})
            {
                const auto proof = runtime::EvaluateContextProgramPredicate(program, predicate, context);
                if (proof.budgetExceeded || proof.outcome == kernel::AlgorithmSemanticPredicateOutcome::Fault)
                { error = "Opening relation evidence: " + proof.message; return false; }
                if (proof.outcome != kernel::AlgorithmSemanticPredicateOutcome::Match) { confirmed = false; break; }
            }
            if (confirmed && !publish(target, Member<double>(*record, "value"))) return false;
        }
        return true;
    }

private:
    template<class Value>
    static const Value* Member(const kernel::MechanismValue::Object& record, const char* key)
    {
        const auto field = record.find(key);
        return field == record.end() ? nullptr : std::get_if<Value>(&field->second.data);
    }

    std::map<kernel::EntityId, double> values_;
};

}
