#pragma once

#include <algorithm>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "diplomacy_standings.hpp"
#include "localisation_csv.hpp"
#include "query_evaluator.hpp"
#include "standalone_session.hpp"

namespace dillen::apps {

class DiplomacyDetails
{
public:
    struct Relation
    {
        kernel::EntityId country;
        std::string tag;
        std::vector<std::string> factKeys;
    };

    struct Goal
    {
        kernel::EntityId war, actor, receiver;
        std::string actorTag, receiverTag, casusBelli;
    };

    struct Reading
    {
        DiplomacyStandings standings;
        std::map<kernel::EntityId, std::string> relationCountries;
        std::vector<Relation> relations;
        std::vector<Goal> goalsByUs, goalsAtUs;
        std::vector<kernel::EntityId> warsWithoutGoalRecord;
        std::optional<std::string> government;
        std::optional<std::string> rulingPartyKey;

        std::optional<std::string> RulingPartyName(const presentation::LocalisationCsvCatalog& localisation) const
        {
            const auto* entry = rulingPartyKey ? localisation.Find(*rulingPartyKey) : nullptr;
            if (!entry || !entry->valid || entry->text.find_first_not_of(" \t\r\n") == std::string::npos)
                return std::nullopt;
            return presentation::ExpandLocalisationNewlines(entry->text);
        }
    };

    bool Bind(const host::StandaloneSession& session, std::string& error)
    {
        catalog_ = nullptr;
        queries_.clear();
        error.clear();
        if (!session.IsReady()) { error = "Diplomacy details require a ready world"; return false; }
        const auto& assets = session.PresentationAssets();
        const auto asset = std::find_if(assets.begin(), assets.end(), [](const auto& entry) {
            return entry.canonicalName == "dillen.presentation.diplomacy.details" && entry.kind == "gui_query_binding";
        });
        if (asset == assets.end()) { error = "Missing dillen.presentation.diplomacy.details"; return false; }
        for (const auto& query : asset->queries)
        {
            auto [slot, inserted] = queries_.try_emplace(query.name);
            if (!inserted) { error = "Duplicate details query: " + query.name; return false; }
            if (!kernel::CompileQueryBinding(query.binding, session.Catalog(), slot->second, error))
            { error = query.name + ": " + error; return false; }
        }
        catalog_ = &session.Catalog();
        return true;
    }

    bool Read(const host::StandaloneSession& session, kernel::EntityId selected,
        const kernel::AlgorithmExecutionPolicy& policy, Reading& out, std::string& error, bool includeRelationList = true) const
    {
        out = {};
        error.clear();
        if (!session.IsReady() || catalog_ != &session.Catalog())
        { error = "Bind diplomacy details to the current world"; return false; }
        const auto snapshot = session.Runtime().AcquireQuerySnapshot();
        const auto* country = snapshot->Entities().Find(selected);
        if (!country || country->type != kernel::StableEntityTypeId("dillen.country"))
        { error = "Diplomacy details require a selected country"; return false; }

        runtime::AlgorithmExecutionBudget budget(policy);
        const auto read = [&](const char* suffix, kernel::EntityId subject, runtime::QueryEvaluationResult& result) {
            const auto name = std::string("diplomacy.details.") + suffix;
            const auto found = queries_.find(name);
            if (found == queries_.end()) { error = "Missing details query: " + name; return false; }
            result = runtime::EvaluateQueryBinding(found->second, *snapshot, *catalog_,
                {subject ? kernel::QuerySubjectKind::Entity : kernel::QuerySubjectKind::World, subject.value}, budget);
            if (result || result.status == runtime::QueryEvaluationStatus::Empty) return true;
            error = name + ": " + result.message;
            return false;
        };
        Reading next;
        runtime::QueryEvaluationResult result;
        if (!read("ruling_ideology", selected, result)) return false;
        if (!result.items.empty())
        {
            const auto* ideology = std::get_if<std::string>(&result.items.front().value.data);
            if (!ideology || ideology->empty()) { error = "Invalid ideology definition source_key"; return false; }
            runtime::QueryEvaluationResult countryTag;
            if (!read("country_tag", selected, countryTag)) return false;
            if (!countryTag.items.empty())
            {
                const auto* tag = std::get_if<std::string>(&countryTag.items.front().value.data);
                if (!tag) { error = "Invalid country source_tag"; return false; }
                if (!tag->empty() && *tag != "---") next.rulingPartyKey = *ideology + "_" + *tag;
            }
        }
        if (!read("government", selected, result)) return false;
        if (!result.items.empty())
        {
            const auto* key = std::get_if<std::string>(&result.items.front().value.data);
            if (!key) { error = "Invalid government identifier"; return false; }
            if (!key->empty()) next.government = *key;
        }

        using Countries = std::map<kernel::EntityId, std::string>;
        const auto countries = [&](const char* suffix, kernel::EntityId subject, Countries& members) {
            runtime::QueryEvaluationResult tags;
            if (!read(suffix, subject, tags)) return false;
            for (const auto& item : tags.items)
            {
                const auto* tag = std::get_if<std::string>(&item.value.data);
                if (!tag || tag->empty() || *tag == "---" || item.subject.type != country->type.value)
                { error = std::string(suffix) + ": missing country identity"; return false; }
                members.emplace(kernel::EntityId{item.subject.id}, *tag);
            }
            return true;
        };
        if (!next.standings.Read(*country, {*snapshot, snapshot->Mechanisms(), *catalog_, budget}, read, error)) return false;
        if (includeRelationList && !countries("landed_countries", {}, next.relationCountries)) return false;
        next.relationCountries.erase(selected);
        std::map<kernel::EntityId, Relation> relations;
        const auto addFact = [&](const Countries& members, const char* key) {
            for (const auto& [entity, tag] : members)
            {
                if (entity == selected) continue;
                auto& row = relations.try_emplace(entity, Relation{entity, tag, {}}).first->second;
                if (std::find(row.factKeys.begin(), row.factKeys.end(), key) == row.factKeys.end())
                    row.factKeys.emplace_back(key);
            }
        };
        for (const auto& [query, key] : {std::pair{"allies", "ALLIEDWITH"}, {"overlords", "AMVASSAL"},
                 {"subjects", "LEADVASSAL"}, {"access_from", "CD_HASACCESS"}, {"access_to", "CD_GIVESACCESS"}})
        {
            Countries members;
            if (!countries(query, selected, members)) return false;
            addFact(members, key);
        }

        std::map<kernel::EntityId, kernel::MechanismValue> wars;
        for (const auto* query : {"wars_as_attacker", "wars_as_defender"})
        {
            if (!read(query, selected, result)) return false;
            for (auto& item : result.items)
                wars.try_emplace(kernel::EntityId{item.subject.id}, std::move(item.value));
        }
        for (const auto& [war, state] : wars)
        {
            Countries attackers, defenders;
            if (!countries("attackers", war, attackers) || !countries("defenders", war, defenders)) return false;
            if (attackers.empty() || defenders.empty()) continue;
            if (attackers.count(selected) == defenders.count(selected))
            { error = "Ambiguous war side for selected country"; return false; }
            addFact(attackers.count(selected) ? defenders : attackers, "ATWARWITH");

            const auto* values = std::get_if<kernel::MechanismValue::Object>(&state.data);
            if (!values) { error = "Invalid war state"; return false; }
            const auto* actor = Member<kernel::MechanismReference>(*values, "attacker");
            const auto* receiver = Member<kernel::MechanismReference>(*values, "defender");
            const auto* goal = Member<std::string>(*values, "goal");
            const auto validCountry = [&](const auto* ref) {
                return ref && ref->kind == kernel::MechanismReferenceKind::Entity && ref->type == country->type.value;
            };
            if (!validCountry(actor) || !validCountry(receiver) || !goal || goal->empty())
            { next.warsWithoutGoalRecord.push_back(war); continue; }
            const kernel::EntityId from{actor->value}, to{receiver->value};
            if (!attackers.count(from) || !defenders.count(to)) continue;
            Goal row{war, from, to, attackers.at(from), defenders.at(to), *goal};
            if (selected == from) next.goalsByUs.push_back(std::move(row));
            else if (selected == to) next.goalsAtUs.push_back(std::move(row));
        }
        for (auto& entry : relations) next.relations.push_back(std::move(entry.second));
        out = std::move(next);
        return true;
    }

private:
    template<class Value>
    static const Value* Member(const kernel::MechanismValue::Object& object, const char* key)
    {
        const auto found = object.find(key);
        return found == object.end() ? nullptr : std::get_if<Value>(&found->second.data);
    }

    const kernel::FrozenRuntimeCatalog* catalog_ = nullptr;
    std::map<std::string, kernel::CompiledQueryBinding> queries_;
};

}
