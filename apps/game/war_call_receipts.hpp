#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "standalone_session.hpp"

namespace dillen::apps {

class WarCallReceipts
{
    using Entity = kernel::EntityId;
    using Session = host::StandaloneSession;
    using Snapshot = runtime::WorldQuerySnapshot;
    using Catalog = kernel::FrozenRuntimeCatalog;

    static constexpr auto offerType = "dillen.diplomacy.offer";
    static constexpr auto countryType = "dillen.country";
    static constexpr auto state = "dillen.diplomacy.offer_state";
    static constexpr auto call = "dillen.diplomacy.war_call";
    static constexpr auto senderEdge = "dillen.diplomacy.offer_sender";
    static constexpr auto recipientEdge = "dillen.diplomacy.offer_recipient";

public:
    struct Receipt
    {
        Entity id{}, sender{}, recipient{}, war{}, target{};
        std::string status;
        std::int64_t createdUnits = -1, dialogUntil = -1, answeredUnits = -1;
        bool automatic = false, value = false;
        bool canRespond = false, canAccept = false, canReject = false;
    };

    static std::optional<Receipt> Read(const Session& session, Entity offer)
    {
        if (!session.IsReady() || !offer) return {};
        const auto view = session.Runtime().AcquireQuerySnapshot();
        return view ? ReadFrom(session.Catalog(), *view, offer) : std::nullopt;
    }

    static std::vector<Receipt> Inbox(const Session& session, Entity recipient)
    {
        std::vector<Receipt> inbox;
        if (!session.IsReady() || !recipient) return inbox;
        const auto view = session.Runtime().AcquireQuerySnapshot();
        if (!view || !IsType(*view, recipient, countryType)) return inbox;
        const auto& graph = view->Relations();
        for (const auto edge : graph.Incoming(kernel::StableRelationTypeId(recipientEdge), recipient))
            if (const auto* link = graph.Find(edge))
                if (auto row = ReadFrom(session.Catalog(), *view, link->source);
                    row && row->recipient == recipient && row->status == "pending")
                    inbox.push_back(std::move(*row));
        std::sort(inbox.begin(), inbox.end(), [](const Receipt& first, const Receipt& second) {
            return first.createdUnits != second.createdUnits ? first.createdUnits > second.createdUnits : first.id < second.id;
        });
        return inbox;
    }

    static std::optional<Receipt> Respond(Session& session, Entity recipient, Entity offer, bool accept)
    {
        return RespondTo(session, recipient, offer, accept, nullptr);
    }

    static std::optional<Receipt> Respond(Session& session, Entity recipient, const Receipt& shown, bool accept)
    {
        return RespondTo(session, recipient, shown.id, accept, &shown);
    }

private:
    static kernel::ContextProgramId Program()
    { return kernel::StableContextProgramId("dillen.diplomacy.war_actions::respond_call"); }

    static kernel::AlgorithmExecutionPolicy Policy()
    {
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 131072;
        return policy;
    }

    static runtime::SemanticEffectArguments Arguments(const Receipt& row)
    {
        runtime::SemanticEffectArguments args;
        args.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId(countryType).value, row.recipient.value, {}};
        args.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
            kernel::StableEntityTypeId(offerType).value, row.id.value}});
        return args;
    }

    static bool IsType(const Snapshot& view, Entity id, const char* type)
    {
        const auto* entity = view.Entities().Find(id);
        return entity && entity->type == kernel::StableEntityTypeId(type);
    }

    static Entity Party(const Snapshot& view, Entity offer, const char* relation)
    {
        const auto& graph = view.Relations();
        const auto& edges = graph.Outgoing(kernel::StableRelationTypeId(relation), offer);
        const auto* link = edges.size() == 1 ? graph.Find(edges.front()) : nullptr;
        return link && IsType(view, link->target, countryType) ? link->target : Entity{};
    }

    template<class Type>
    static const Type* Field(const Catalog& catalog, const Snapshot& view, Entity id, const char* component, const char* name)
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = catalog.ResolveComponentFieldSlot(type, 1, name);
        const auto* field = slot ? view.Components().FindField(id, type, *slot) : nullptr;
        return field ? std::get_if<Type>(&field->data) : nullptr;
    }

    static Entity Target(const Catalog& catalog, const Snapshot& view, Entity offer, const char* field, const char* type)
    {
        const auto* ref = Field<kernel::MechanismReference>(catalog, view, offer, call, field);
        if (!ref || ref->kind != kernel::MechanismReferenceKind::Entity || ref->type != kernel::StableEntityTypeId(type).value) return {};
        const Entity entity{ref->value};
        return IsType(view, entity, type) ? entity : Entity{};
    }

    static std::optional<Receipt> ReadFrom(const Catalog& catalog, const Snapshot& view, Entity offer)
    {
        if (!IsType(view, offer, offerType)) return {};
        const auto* kind = Field<std::string>(catalog, view, offer, state, "kind");
        if (!kind || *kind != "call_ally") return {};
        Receipt row;
        row.id = offer;
        row.sender = Party(view, offer, senderEdge);
        row.recipient = Party(view, offer, recipientEdge);
        row.war = Target(catalog, view, offer, "conflict", "dillen.war");
        row.target = Target(catalog, view, offer, "versus", countryType);
        const auto* status = Field<std::string>(catalog, view, offer, state, "status");
        const auto* created = Field<std::int64_t>(catalog, view, offer, state, "created_units");
        const auto* answered = Field<std::int64_t>(catalog, view, offer, state, "answered_units");
        const auto* deadline = Field<std::int64_t>(catalog, view, offer, call, "dialog_until");
        const auto* automatic = Field<bool>(catalog, view, offer, call, "automatic");
        const auto* value = Field<bool>(catalog, view, offer, call, "value");
        if (!row.sender || !row.recipient || !row.war || !row.target || row.sender == row.recipient ||
            row.sender == row.target || row.recipient == row.target || !status || !created || !answered ||
            !deadline || !automatic || !value) return {};
        row.status = *status;
        row.createdUnits = *created;
        row.answeredUnits = *answered;
        row.dialogUntil = *deadline;
        row.automatic = *automatic;
        row.value = *value;
        if (row.status != "pending") return row;
        const auto program = Program();
        const auto* compiled = catalog.FindContextProgram(program);
        if (!compiled || compiled->subject.kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity ||
            compiled->subject.referenceType != kernel::StableEntityTypeId(countryType).value ||
            compiled->subject.roles.size() != 1) return row;
        const auto& role = compiled->subject.roles.front().schema;
        if (role.name != "offer" || role.referenceKind != kernel::MechanismReferenceKind::Entity ||
            role.referenceType != kernel::StableEntityTypeId(offerType).value ||
            role.minimumCount != 1 || role.maximumCount != 1) return row;
        const auto args = Arguments(row);
        const auto matches = [&](const char* name) {
            const auto predicate = kernel::StableContextPredicateId(program, name);
            if (!compiled->predicates.count(predicate)) return false;
            runtime::AlgorithmExecutionBudget budget(Policy());
            runtime::SemanticQueryContext context{view, view.Mechanisms(), catalog, budget};
            context.subject = args.subject;
            context.roles = args.roles;
            return runtime::EvaluateContextProgramPredicate(program, predicate, context).outcome ==
                kernel::AlgorithmSemanticPredicateOutcome::Match;
        };
        const auto hasEntry = [&](const char* name) {
            const auto id = kernel::StableContextEntryId(program, name);
            return std::any_of(compiled->entries.begin(), compiled->entries.end(),
                [id](const auto& entry) { return entry.id == id; });
        };
        row.canRespond = matches("trigger");
        row.canAccept = row.canRespond && hasEntry("accept") && matches("can_accept");
        row.canReject = row.canRespond && hasEntry("reject") && matches("can_reject");
        return row;
    }

    static bool SameInvitation(const Receipt& first, const Receipt& second)
    {
        return first.id == second.id && first.sender == second.sender && first.recipient == second.recipient &&
            first.war == second.war && first.target == second.target && first.createdUnits == second.createdUnits &&
            first.dialogUntil == second.dialogUntil && first.automatic == second.automatic && first.value == second.value;
    }

    static std::optional<Receipt> RespondTo(Session& session, Entity recipient, Entity offer, bool accept, const Receipt* shown)
    {
        if (!session.IsReady() || !recipient || !offer || (shown && shown->status != "pending")) return {};
        const auto view = session.Runtime().AcquireQuerySnapshot();
        if (!view) return {};
        const auto current = ReadFrom(session.Catalog(), *view, offer);
        if (!current || current->recipient != recipient || !(accept ? current->canAccept : current->canReject) ||
            (shown && !SameInvitation(*shown, *current)) || session.Runtime().AcquireQuerySnapshot() != view) return {};
        const auto program = Program();
        const auto entry = kernel::StableContextEntryId(program, accept ? "accept" : "reject");
        const auto result = session.Runtime().ApplyContextProgram(program, entry, Arguments(*current), session.World().Tick(), Policy());
        if (!result || !result.commit || !result.commit->Changed()) return {};
        const auto reply = Read(session, offer);
        if (!reply || !SameInvitation(*current, *reply) || reply->status != (accept ? "accepted" : "rejected")) return {};
        return reply;
    }
};

}
