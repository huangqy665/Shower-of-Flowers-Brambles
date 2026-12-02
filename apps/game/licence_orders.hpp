#pragma once

#include "licence_catalogue.hpp"
#include "research_readings.hpp"

namespace dillen::apps {

class LicenceOrders
{
    using Session = host::StandaloneSession;
    using Entity = kernel::EntityId;
    using Value = kernel::MechanismValue;
    static constexpr auto type_ = "dillen.diplomacy.licence";
    static constexpr auto component_ = "dillen.diplomacy.licence_terms";
    static constexpr auto library_ = "game.diplomacy.licence";
    static runtime::SemanticEffectArguments Roles(Entity actor, const char* roleType, Entity target)
    {
        runtime::SemanticEffectArguments result;
        result.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, actor.value, {}};
        result.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
            kernel::StableEntityTypeId(roleType).value, target.value}});
        return result;
    }
    template<class Type> static const Type* As(const Value* value)
    { return value ? std::get_if<Type>(&value->data) : nullptr; }
public:
    struct Terms { kernel::StaticDefinitionId design; std::int64_t serial = 1, parallel = 1, moneyMilli = 0; };
    struct Receipt { Entity id, buyer, seller; Terms terms; std::string status; std::int64_t feeMilli = 0, debtMilli = 0, created = -1; };
    static bool CanOpen(const Session& session, Entity buyer, Entity seller)
    {
        if (!session.IsReady() || !buyer || !seller || buyer == seller) return false;
        const auto program = kernel::StableContextProgramId("dillen.diplomacy.licence.purchase::order");
        return session.Runtime().QueryContextPredicate(program, kernel::StableContextPredicateId(program, "eligible"),
            Roles(buyer, "dillen.country", seller), LicenceCatalogue::Policy()).outcome == kernel::AlgorithmSemanticPredicateOutcome::Match;
    }
    static std::optional<Receipt> Read(const Session& session, Entity id)
    {
        const auto view = session.Runtime().AcquireQuerySnapshot();
        const auto field = [&](const char* key) { return LicenceCatalogue::Field(session, *view, id, component_, key); };
        const auto* status = As<std::string>(field("status"));
        const auto* buyer = As<kernel::MechanismReference>(field("buyer"));
        const auto* seller = As<kernel::MechanismReference>(field("seller"));
        const auto* design = As<kernel::MechanismReference>(field("design"));
        const auto* serial = As<std::int64_t>(field("serial"));
        const auto* parallel = As<std::int64_t>(field("parallel"));
        const auto* price = As<std::int64_t>(field("money_milli"));
        const auto* fee = As<std::int64_t>(field("fee_milli"));
        const auto* debt = As<std::int64_t>(field("debt_milli"));
        const auto* created = As<std::int64_t>(field("created_units"));
        if (!status || !buyer || !seller || !design || !serial || !parallel || !price || !fee || !debt || !created || *created < 0
            || *serial < 1 || *serial > 99 || *parallel < 1 || *parallel > 99 || *price < 0
            || *price > std::numeric_limits<std::int64_t>::max() / (*serial * *parallel) || *fee != *price * *serial * *parallel) return {};
        return Receipt{id, Entity{buyer->value}, Entity{seller->value}, {kernel::StaticDefinitionId{design->value}, *serial, *parallel, *price},
            *status, *fee, *debt, *created};
    }
    static std::optional<bool> StaysOpen(const Session& session, const Receipt& receipt)
    {
        if (receipt.status != "pending") return false;
        const auto view = session.Runtime().AcquireQuerySnapshot();
        const auto& graph = view->Relations();
        const auto opponents = [&](const char* ours, const char* theirs) {
            for (const auto id : graph.Incoming(kernel::StableRelationTypeId(ours),receipt.buyer))
                if (const auto* war = graph.Find(id))
                    for (const auto other : graph.Outgoing(kernel::StableRelationTypeId(theirs),war->source))
                        if (const auto* peer = graph.Find(other); peer && peer->target == receipt.seller) return true;
            return false;
        };
        if (opponents("dillen.war.attacker","dillen.war.defender") || opponents("dillen.war.defender","dillen.war.attacker")) return false;
        research::Clock clock;
        clock.ReadFrom(session,view->Tick(),[&](Entity id, const char* key){ return LicenceCatalogue::Field(session,*view,id,"dillen.world.clock",key); });
        kernel::CalendarDate date;
        std::string issue;
        if (!clock.now || clock.calendar.monthLengths.empty() || !clock.calendar.Decode(receipt.created,date,issue)) return {};
        const auto days = date.day - 1;
        for (int step = 0; step < 2; ++step)
            if (++date.month > clock.calendar.monthLengths.size()) { date.month = 1; ++date.year; }
        date.day = 1;
        std::uint64_t first{};
        if (!clock.calendar.Encode(date,first,issue) || days > (std::numeric_limits<std::uint64_t>::max()-first)/clock.calendar.unitsPerDay) return {};
        return *clock.now <= first + days * clock.calendar.unitsPerDay;
    }
    static std::optional<std::int64_t> DebtPrincipalMilli(const Session& session, Entity debtor, Entity creditor)
    {
        std::int64_t total = 0;
        for (const auto id : session.Runtime().Query().Entities().FindByType(kernel::StableEntityTypeId(type_)))
            if (const auto note = Read(session,id); note && note->buyer == debtor && note->seller == creditor && note->status == "accepted")
            {
                if (note->debtMilli < 0 || note->debtMilli > std::numeric_limits<std::int64_t>::max() - total) return {};
                total += note->debtMilli;
            }
        return total;
    }
    static std::vector<Receipt> Inbox(const Session& session, Entity seller)
    {
        std::vector<Receipt> result;
        const auto view = session.Runtime().AcquireQuerySnapshot();
        for (const auto id : view->Entities().FindByType(kernel::StableEntityTypeId(type_)))
            if (auto receipt = Read(session, id); receipt && receipt->seller == seller && receipt->status == "pending")
                result.push_back(std::move(*receipt));
        return result;
    }
    static std::optional<Entity> Send(PlayerFrontend& ui, Session& session, Entity buyer, Entity seller, const Terms& terms)
    {
        if (!CanOpen(session, buyer, seller) || terms.serial < 1 || terms.serial > 99 || terms.parallel < 1 || terms.parallel > 99
            || terms.moneyMilli < 0 || terms.moneyMilli > std::numeric_limits<std::int64_t>::max() / (terms.serial * terms.parallel)) return {};
        LicenceCatalogue catalogue;
        catalogue.Refresh(ui, session, buyer, seller);
        const auto* row = catalogue.Find(terms.design);
        if (!row || !catalogue.cash || terms.moneyMilli > std::max<std::int64_t>(0, *catalogue.cash)) return {};
        const auto* model = session.FindNativeEffectCommand(library_, "model_price");
        const auto* runs = session.FindNativeEffectCommand(library_, "runs_post");
        if (!model || !runs || !model->effect || !runs->effect || !model->context || runs->context != model->context) return {};
        kernel::AlgorithmSemanticEffectBlock sequence;
        sequence.scope.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
        sequence.sourceSpan = sequence.scope.sourceSpan = model->effect->body.sourceSpan;
        const auto append = [&](const authoring::NativeEffectCommand& command, Value first, Value second) {
            sequence.sequence.push_back({kernel::AlgorithmSemanticEffectBlock::StepKind::Block,sequence.blocks.size()});
            auto& block = sequence.blocks.emplace_back();
            block.scope.root = kernel::AlgorithmSemanticScopeRootKind::Current;
            block.sourceSpan = block.scope.sourceSpan = command.effect->body.sourceSpan;
            block.templateCall = std::make_shared<kernel::AlgorithmSemanticTemplateCall>();
            block.templateCall->definition = command.effect;
            for (const auto& argument : {first, second})
            {
                auto& expression = block.templateCall->arguments.emplace_back();
                expression.root = 0;
                auto& literal = expression.nodes.emplace_back();
                literal.constant = argument;
                literal.sourceSpan = block.sourceSpan;
            }
        };
        append(*model, Value(row->key), Value(terms.moneyMilli));
        append(*runs, Value(terms.serial), Value(terms.parallel));
        kernel::AlgorithmSemanticContextTransaction transaction;
        kernel::AlgorithmSemanticBuildReport report;
        if (!kernel::ResolveContextSemanticTransaction(model->context->precondition, sequence, model->context->subject, session.Catalog(), transaction, report)
            || session.Runtime().AcquireQuerySnapshot() != catalogue.publication) return {};
        const auto type = kernel::StableEntityTypeId(type_);
        const auto& before = catalogue.publication->Entities().FindByType(type);
        if (!session.Runtime().ApplySemanticTransaction(transaction, Roles(buyer,"dillen.country",seller), session.World().Tick(), LicenceCatalogue::Policy())) return {};
        for (const auto& item : Inbox(session, seller))
            if (item.buyer == buyer && item.terms.design == terms.design && item.terms.serial == terms.serial
                && item.terms.parallel == terms.parallel && item.terms.moneyMilli == terms.moneyMilli
                && std::find(before.begin(),before.end(),item.id) == before.end()) return item.id;
        return {};
    }
    static std::optional<Receipt> Answer(Session& session, Entity seller, Entity id, bool accept)
    {
        const auto quote = Read(session,id);
        if (!quote || quote->seller != seller || quote->status != "pending") return {};
        if (accept)
        {
            const auto valid = StaysOpen(session,*quote);
            if (!valid) return {};
            accept = *valid;
        }
        const auto program = kernel::StableContextProgramId("dillen.diplomacy.licence.reply::respond");
        if (!session.Runtime().ApplyContextProgram(program,kernel::StableContextEntryId(program,accept ? "accept" : "reject"),
            Roles(seller,type_,id),session.World().Tick(),LicenceCatalogue::Policy())) return {};
        const auto receipt = Read(session,id);
        return receipt && (receipt->status == "accepted" || receipt->status == "rejected") ? receipt : std::nullopt;
    }
    static void ExpireInvalid(Session& session, Entity seller)
    {
        for (const auto& pending : Inbox(session,seller))
            if (const auto valid = StaysOpen(session,pending); valid && !*valid) Answer(session,seller,pending.id,false);
    }
};

}
