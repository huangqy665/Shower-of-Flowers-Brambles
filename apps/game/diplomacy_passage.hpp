#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kernel_runtime.hpp"
#include "localisation_csv.hpp"
#include "presentation_asset.hpp"

namespace dillen::apps {

class DiplomacyPassage
{
public:
    struct Row
    {
        std::uint64_t id = 0;
        std::string program;
        std::string title;
        std::string description;
        bool grantsAccess = false;
        bool enabled = false;
        std::string reason;
    };

    bool Open(const presentation_contract::PresentationAsset& declaration,
        const presentation::LocalisationCsvCatalog& localisation, const runtime::KernelRuntime& runtime,
        kernel::EntityId player, kernel::EntityId target, const kernel::AlgorithmExecutionPolicy& policy,
        std::string& message)
    {
        Close();
        const auto property = [&](const std::string& key) {
            const auto found = declaration.properties.find(key);
            return found != declaration.properties.end() ? found->second : std::string{};
        };
        const auto countryType = property("player_type");
        const auto relation = property("passage_relation");
        if (declaration.kind != "gui_source" || countryType.empty() || relation.empty())
        { message = "Missing passage panel declaration or player_type"; return false; }
        const auto localize = [&](const std::string& propertyName, std::string& output) {
            const auto key = property(propertyName);
            const auto* entry = localisation.Find(key);
            if (key.empty() || !entry || !entry->valid || entry->text.empty())
            { message = "Missing or invalid localisation for " + propertyName + ": " + key; return false; }
            output = presentation::ExpandLocalisationNewlines(entry->text);
            return true;
        };
        for (const std::string verb : {"grant", "revoke"})
        {
            Row row;
            const auto prefix = "passage_" + verb;
            row.program = property(prefix + "_program");
            const auto* program = runtime.Catalog().FindContextProgram(kernel::StableContextProgramId(row.program));
            if (row.program.empty() || !program || program->subject.kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity
                || program->subject.referenceType != kernel::StableEntityTypeId(countryType).value || program->subject.roles.size() != 1
                || program->entries.size() != 1 || program->entries.front().id)
            { message = "Invalid or unregistered passage command for " + prefix + ": " + row.program; return false; }
            const auto& role = program->subject.roles.front().schema;
            if (role.name != "recipient" || role.referenceKind != kernel::MechanismReferenceKind::Entity
                || role.referenceType != program->subject.referenceType || role.minimumCount != 1 || role.maximumCount != 1)
            { message = "Invalid passage recipient: " + row.program; return false; }
            if (!localize(prefix + "_title", row.title) || !localize(prefix + "_description", row.description))
                return false;
            row.grantsAccess = verb == "grant";
            (row.grantsAccess ? grant_ : revoke_) = std::move(row);
        }
        runtime_ = &runtime;
        countryType_ = kernel::StableEntityTypeId(countryType);
        relation_ = kernel::StableRelationTypeId(relation);
        player_ = player;
        target_ = target;
        return Refresh(runtime, policy, message);
    }

    const std::vector<Row>& Rows() const { return rows_; }

    bool Refresh(const runtime::KernelRuntime& runtime, const kernel::AlgorithmExecutionPolicy& policy,
        std::string& message)
    {
        message.clear();
        const auto& query = runtime.Query();
        const auto* player = query.Entities().Find(player_);
        const auto* target = query.Entities().Find(target_);
        if (runtime_ != &runtime || !player || player->type != countryType_
            || (target_ && (!target || target->type != countryType_)))
        { Close(); message = "Reopen passage for the current world, player and selected country"; return false; }
        if (!target_ || target_ == player_) { rows_.clear(); return true; }
        Row row = HasAccess(query, target_, player_) ? revoke_ : grant_;
        const auto eligibility = runtime.CheckContextProgram(kernel::StableContextProgramId(row.program), Arguments(), policy);
        if (eligibility.outcome != kernel::AlgorithmSemanticPredicateOutcome::Match) { rows_.clear(); return true; }
        if (!rows_.empty() && rows_.front().program == row.program) return true;
        if (nextId_ >= (std::uint64_t{1} << 63)) { Close(); message = "Passage row identity space exhausted"; return false; }
        row.id = nextId_++;
        row.enabled = true;
        rows_.clear();
        rows_.push_back(std::move(row));
        return true;
    }

    bool Submit(std::uint64_t rowId, runtime::KernelRuntime& runtime, kernel::EntityId player,
        kernel::EntityId target, const kernel::AlgorithmExecutionPolicy& policy, std::string& message)
    {
        if (runtime_ != &runtime || player != player_ || target != target_)
        { message = "Passage selection has changed"; return false; }
        if (!Refresh(runtime, policy, message)) return false;
        if (rows_.empty() || rows_.front().id != rowId) { message = "Unknown or stale passage row"; return false; }
        const auto row = rows_.front();
        const bool retained = HasAccess(runtime.Query(), player, target);
        const auto result = runtime.ApplyContextProgram(kernel::StableContextProgramId(row.program), std::nullopt,
            Arguments(), runtime.Query().Tick(), policy);
        if (!result)
        {
            message = !result.effects.message.empty() ? result.effects.message : result.precondition.message;
            if (message.empty()) message = "Passage command rejected: " + row.program;
            return false;
        }
        if (!Refresh(runtime, policy, message)) return false;
        if (!result.commit || !result.commit->Changed() || HasAccess(runtime.Query(), target, player) != row.grantsAccess
            || HasAccess(runtime.Query(), player, target) != retained)
        { message = "军事通行权未按请求改变。"; return false; }
        message = row.title;
        return true;
    }

    bool Execute(std::uint64_t rowId, runtime::KernelRuntime& runtime, kernel::EntityId player,
        kernel::EntityId target, const kernel::AlgorithmExecutionPolicy& policy, std::string& message)
    {
        return Submit(rowId, runtime, player, target, policy, message);
    }

    void Close()
    {
        rows_.clear();
        runtime_ = nullptr;
        countryType_ = {};
        player_ = {};
        target_ = {};
    }

private:
    runtime::SemanticEffectArguments Arguments() const
    {
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{
            kernel::AlgorithmSemanticScopeSubjectKind::Entity, countryType_.value, player_.value, {}};
        arguments.roles.push_back(std::vector<kernel::MechanismReference>{{
            kernel::MechanismReferenceKind::Entity, countryType_.value, target_.value}});
        return arguments;
    }

    bool HasAccess(const runtime::WorldQuerySnapshot& query, kernel::EntityId holder, kernel::EntityId grantor) const
    {
        const auto& relations = query.Relations();
        for (const auto id : relations.Outgoing(relation_, holder))
            if (const auto* edge = relations.Find(id); edge && edge->target == grantor) return true;
        return false;
    }

    const runtime::KernelRuntime* runtime_ = nullptr;
    kernel::EntityTypeId countryType_;
    kernel::RelationTypeId relation_;
    kernel::EntityId player_;
    kernel::EntityId target_;
    std::uint64_t nextId_ = 1;
    Row grant_, revoke_;
    std::vector<Row> rows_;
};

}
