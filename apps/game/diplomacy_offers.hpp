#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "kernel_runtime.hpp"
#include "localisation_csv.hpp"
#include "presentation_asset.hpp"
#include "query_evaluator.hpp"

namespace dillen::apps {

class DiplomacyOffers
{
public:
    enum class Action { Request, Accept, Reject, Sent, DeclareConquer, DissolveAlliance, RenounceAccess, Guarantee, DeclaredCommand };

    struct Row
    {
        std::uint64_t id = 0;
        Action action = Action::Request;
        kernel::EntityId peer, offer, war, channel, world, reverseChannel;
        kernel::EntityId guaranteeFaction, faction, pact, termsOffer;
        std::vector<kernel::EntityId> coGuarantors;
        std::string guaranteeKey;
        std::string kind, program, option, title, description, dialogText, reason;
        bool enabled = false;
    };

    struct PendingOffer
    {
        kernel::EntityId id, sender, recipient, war;
        std::string kind, senderTag, recipientTag, status;
        std::int64_t createdUnits = -1, answeredUnits = -1;
        std::uint64_t accept = 0, reject = 0, cancel = 0;
        bool canReply = false;
    };

    struct Dialog
    {
        std::string title, description, agreeTitle, declineTitle;
        kernel::EntityId player, target;
        std::uint64_t agree = 0, decline = 0;
        bool canAgree = false, canDecline = false, tradeDraft = false;
    };

    static constexpr std::uint64_t FirstRow = std::uint64_t{1} << 63;
    static constexpr char WhiteInbox[] = "diplomacy.white_peace.inbox";
    static constexpr bool IsOfferRow(std::uint64_t id) { return id >= FirstRow; }
    const std::vector<Row>& Rows() const { return rows_; }
    const std::vector<PendingOffer>& Pending() const { return pending_; }
    const auto& WhiteTerms() const { return whiteTerms_; }
    std::size_t MenuRank(const std::string& kind, bool receipt) const
    {
        const auto found = order_.find(kind);
        return receipt ? order_.size() + 1 : found != order_.end() ? found->second : order_.size();
    }

    const PendingOffer* FindPending(std::uint64_t id) const
    {
        const auto found = std::lower_bound(pending_.begin(), pending_.end(), id,
            [](const PendingOffer& offer, std::uint64_t key) { return offer.id.value < key; });
        return found != pending_.end() && found->id.value == id ? &*found : nullptr;
    }

    const PendingOffer* WhiteInboxItem(std::uint64_t id) const
    {
        const auto* offer = FindPending(id);
        return offer && offer->war && offer->recipient == player_ ? offer : nullptr;
    }

    const Row* FindRow(std::uint64_t id) const
    {
        const auto matches = [id](const Row& row) { return row.id == id; };
        const auto found = std::find_if(rows_.begin(), rows_.end(), matches);
        if (found != rows_.end()) return &*found;
        const auto other = std::find_if(replyOptions_.begin(), replyOptions_.end(), matches);
        return other == replyOptions_.end() ? nullptr : &*other;
    }

    std::optional<Dialog> Preview(std::uint64_t rowId) const
    {
        const auto* row = FindRow(rowId);
        if (!row || row->action == Action::Sent) return std::nullopt;
        Dialog dialog;
        dialog.player = player_;
        dialog.target = target_;
        dialog.title = row->offer || row->action == Action::Request ? requests_.at(row->kind).title : row->title;
        dialog.description = row->dialogText;
        dialog.tradeDraft = row->action == Action::Request && row->kind == tradeKind_;
        if (row->action == Action::Accept || row->action == Action::Reject)
        {
            const auto item = std::find_if(pending_.begin(), pending_.end(),
                [&](const PendingOffer& pending) { return pending.id == row->offer; });
            if (item == pending_.end()) return std::nullopt;
            const auto* accept = FindRow(item->accept);
            const auto* reject = FindRow(item->reject);
            if (!accept || !reject) return std::nullopt;
            dialog.agree = accept->id;
            dialog.decline = reject->id;
            dialog.agreeTitle = acceptTitle_;
            dialog.declineTitle = rejectTitle_;
            dialog.canAgree = accept->enabled;
            dialog.canDecline = reject->enabled;
        }
        else
        {
            dialog.agree = rowId;
            dialog.agreeTitle = row->action == Action::Request ? sendTitle_ : row->title;
            dialog.declineTitle = cancelTitle_;
            dialog.canAgree = row->enabled;
            dialog.canDecline = true;
        }
        return dialog;
    }

    bool Open(const presentation_contract::PresentationAsset& declaration,
        const presentation::LocalisationCsvCatalog& localisation, const runtime::KernelRuntime& runtime,
        kernel::EntityId player, kernel::EntityId target, const kernel::AlgorithmExecutionPolicy& policy,
        std::string& message)
    {
        Close();
        const auto property = [&](const std::string& key) -> std::string {
            const auto found = declaration.properties.find(key);
            return found == declaration.properties.end() ? std::string{} : found->second;
        };
        if (declaration.canonicalName != "dillen.presentation.diplomacy.offers"
            || declaration.kind != "gui_query_binding" || property("player_type").empty() || property("offer_type").empty())
        { message = "Missing diplomacy offers declaration"; return false; }
        const auto localize = [&](const std::string& key, std::string& out) {
            const auto* value = localisation.Find(property(key));
            if (!value || !value->valid || value->text.empty())
            { message = "Missing offer localisation: " + key; return false; }
            out = presentation::ExpandLocalisationNewlines(value->text);
            return true;
        };
        countryType_ = kernel::StableEntityTypeId(property("player_type"));
        worldType_ = kernel::StableEntityTypeId(property("world_type"));
        offerType_ = kernel::StableEntityTypeId(property("offer_type"));
        whiteType_ = kernel::StableEntityTypeId(property("white_peace_type"));
        warType_ = kernel::StableEntityTypeId(property("war_type"));
        warState_ = kernel::StableComponentTypeId(property("war_component"));
        channelType_ = kernel::StableEntityTypeId(property("dispatch_type"));
        channelState_ = kernel::StableComponentTypeId(property("dispatch_component"));
        tradeKind_ = property("trade_kind");
        tradeEdit_ = property("trade_edit");
        tradeSend_ = property("trade_send");
        tradePayload_ = kernel::StableComponentTypeId(property("trade_payload"));
        offerState_ = kernel::StableComponentTypeId(property("offer_component"));
        attacker_ = kernel::StableRelationTypeId(property("attacker_relation"));
        defender_ = kernel::StableRelationTypeId(property("defender_relation"));
        alliance_ = kernel::StableRelationTypeId(property("alliance_relation"));
        access_ = kernel::StableRelationTypeId(property("access_relation"));
        guarantee_ = kernel::StableRelationTypeId(property("guarantee_relation"));
        membership_ = kernel::StableRelationTypeId(property("membership_relation"));
        offeredFaction_ = kernel::StableRelationTypeId(property("offered_faction_relation"));
        factionIdentity_ = kernel::StableComponentTypeId(property("faction_identity"));
        factionType_ = kernel::StableEntityTypeId(property("faction_type"));
        pactType_ = kernel::StableEntityTypeId(property("pact_type"));
        pactState_ = kernel::StableComponentTypeId(property("pact_component"));
        pactActor_ = kernel::StableRelationTypeId(property("pact_actor_relation"));
        pactPeer_ = kernel::StableRelationTypeId(property("pact_recipient_relation"));
        guaranteeBook_ = kernel::StableComponentTypeId(property("guarantee_component"));
        sender_ = kernel::StableRelationTypeId(property("sender_relation"));
        recipient_ = kernel::StableRelationTypeId(property("recipient_relation"));
        eligiblePredicate_ = property("proposal_eligible_predicate");
        termsProgram_ = property("white_peace_terms_program");
        whiteRespond_ = property("white_peace_respond_program");
        if (!localize("white_peace_self", peaceSelf_) || !localize("white_peace_empty_terms", emptyPeaceTerms_)) return false;
        std::istringstream kinds(property("bilateral_proposals"));
        for (std::string kind; kinds >> kind;)
        {
            if (!requests_.try_emplace(kind).second || kind == "white_peace")
            { message = "Duplicate or reserved bilateral proposal: " + kind; return false; }
            requestOrder_.push_back(kind);
        }
        if (requestOrder_.empty() || eligiblePredicate_.empty())
        { message = "Missing bilateral proposal inventory"; return false; }
        requests_.try_emplace("white_peace");
        for (auto& [kind, request] : requests_)
        {
            request.program = property(kind + "_program");
            request.respond = property(kind + "_respond");
            if (!localize(kind + "_title", request.title) || !localize(kind + "_description", request.description)
                || !localize(kind + "_proposal", request.proposal) || !localize(kind + "_reply", request.reply))
                return false;
        }
        for (const std::string kind : {"dissolve_alliance", "renounce_access", "guarantee"})
        {
            auto& direct = direct_[kind];
            direct.program = property(kind + "_program");
            if (direct.program.empty() || !localize(kind + "_title", direct.title)
                || !localize(kind + "_description", direct.description) || !localize(kind + "_proposal", direct.proposal))
            { if (message.empty()) message = "Missing direct diplomacy action: " + kind; return false; }
        }
        std::istringstream singles(property("direct_commands"));
        for (std::string kind; singles >> kind;)
        {
            if (direct_.count(kind) || requests_.count(kind))
            { message = "Duplicate diplomacy action: " + kind; return false; }
            auto& entry = direct_[kind];
            entry.program = property(kind + "_program");
            if (entry.program.empty() || !localize(kind + "_title", entry.title) || !localize(kind + "_description", entry.description)
                || !localize(kind + "_proposal", entry.proposal)) return false;
            commandOrder_.push_back(kind);
        }
        const auto prepareListing = [&](const auto& actions) {
            for (const auto& [kind, action] : actions)
            {
                if (auto owner = property(kind + "_faction_owner"); !owner.empty())
                {
                    if (owner != "player" && owner != "recipient") { message = "Invalid faction role source: " + kind; return false; }
                    peerFaction_[kind] = owner == "recipient";
                }
                if (auto pact = property(kind + "_pact_kind"); !pact.empty()) pactKinds_[kind] = std::move(pact);
                if (auto choice = property(kind + "_choice_predicate"); !choice.empty()) choicePredicates_[kind] = std::move(choice);
                const auto selector = property(kind + "_list_program");
                const auto criterion = property(kind + "_list_predicate");
                if (selector.empty() && criterion.empty()) continue;
                const auto program = kernel::StableContextProgramId(selector);
                const auto predicate = kernel::StableContextPredicateId(program, criterion);
                const auto* compiled = runtime.Catalog().FindContextProgram(program);
                if (!compiled || !compiled->predicates.count(predicate) || compiled->subject.referenceType != countryType_.value
                    || compiled->subject.roles.size() != 1 || compiled->subject.roles.front().schema.referenceType != countryType_.value
                    || compiled->subject.roles.front().schema.name != "recipient")
                { message = "Invalid diplomacy row predicate: " + selector + "." + criterion; return false; }
                listings_.emplace(kind, std::make_pair(program, predicate));
            }
            return true;
        };
        if (!prepareListing(requests_) || !prepareListing(direct_)) return false;
        std::istringstream ordering(property("menu_order"));
        for (std::string kind; ordering >> kind;)
            if (!order_.emplace(kind, order_.size()).second) { message = "Duplicate diplomacy menu order: " + kind; return false; }
        guaranteeFactionPredicate_ = property("guarantee_faction_predicate");
        if (!localize("guarantee_faction_notice", guaranteeFactionNotice_) || !localize("guarantee_reverse", guaranteeReverse_)
            || !localize("guarantee_cost_pattern", guaranteeCost_)) return false;
        const auto costSlot = guaranteeCost_.find("$COST$");
        const auto fee = property("guarantee_fee");
        if (costSlot == std::string::npos || fee.empty() || guaranteeFactionPredicate_.empty())
        { message = "Incomplete guarantee confirmation"; return false; }
        guaranteeCost_.replace(costSlot, 6, fee);
        respondProgram_ = property("respond_program");
        acceptPredicate_ = property("accept_predicate");
        if (!localize("accept_title", acceptTitle_) || !localize("reject_title", rejectTitle_)
            || !localize("cancel_title", cancelTitle_) || !localize("sent_title", sentTitle_)
            || !localize("send_title", sendTitle_)) return false;
        for (const auto& query : declaration.queries)
        {
            auto [found, inserted] = queries_.try_emplace(query.name);
            if (!inserted) { message = "Duplicate offer query: " + query.name; return false; }
            if (!kernel::CompileQueryBinding(query.binding, runtime.Catalog(), found->second, message))
            { message = query.name + ": " + message; return false; }
        }
        for (const auto* name : {"country_tag", "offer_kind", "offer_status", "offer_created_units", "offer_answered_units",
            "incoming", "outgoing", "sender", "recipient"})
            if (!queries_.count(name)) { message = std::string("Missing offer query: ") + name; return false; }
        using Kind = kernel::MechanismValueKind;
        const auto whiteState = kernel::StableComponentTypeId(property("white_peace_component"));
        const std::pair<const char*, Kind> receiptFields[] = {{"sender", Kind::Reference}, {"receiver", Kind::Reference},
            {"war", Kind::Reference}, {"status", Kind::String}, {"created_units", Kind::Integer}, {"answered_units", Kind::Integer}};
        for (const auto& [field, kind] : receiptFields)
        {
            const auto name = std::string("white_peace_") + field;
            const auto found = queries_.find(name);
            const auto slot = runtime.Catalog().ResolveComponentFieldSlot(whiteState, 1, field);
            if (!slot || found == queries_.end() || found->second.entityPath.component != whiteState
                || found->second.entityPath.componentField != *slot || found->second.valueKind != kind)
            { message = "Invalid white peace receipt binding: " + name; return false; }
        }
        runtime_ = &runtime;
        localisation_ = &localisation;
        player_ = player;
        target_ = target;
        return Refresh(runtime, policy, message);
    }

    bool Refresh(const runtime::KernelRuntime& runtime, const kernel::AlgorithmExecutionPolicy& policy,
        std::string& message)
    {
        message.clear();
        const auto snapshot = runtime.AcquireQuerySnapshot();
        const auto isCountry = [&](kernel::EntityId id) {
            const auto* entity = snapshot->Entities().Find(id);
            return entity && entity->type == countryType_;
        };
        if (runtime_ != &runtime || !snapshot || !isCountry(player_) || (target_ && !isCountry(target_)))
        { Close(); message = "Reopen offers for the current world and country"; return false; }

        std::map<kernel::EntityId, PendingOffer> offers;
        whiteTerms_.clear();
        if (!ReadPending(runtime, *snapshot, policy, offers, message)) { Close(); return false; }
        const auto key = [](const Row& row) {
            return std::make_tuple(row.action, row.peer, row.offer, row.kind, row.war, row.channel, row.world,
                row.reverseChannel, row.guaranteeKey, row.guaranteeFaction, row.coGuarantors, row.faction, row.pact, row.termsOffer);
        };
        using Key = decltype(key(Row{}));
        std::map<Key, std::uint64_t> previous;
        for (const auto& row : rows_) previous.emplace(key(row), row.id);
        for (const auto& row : replyOptions_) previous.emplace(key(row), row.id);
        std::vector<Row> rows, replyOptions;
        const auto append = [&](Row row) -> std::uint64_t {
            const auto listing = !row.offer ? listings_.find(row.kind) : listings_.end();
            if (listing != listings_.end())
            {
                const auto& [program, predicate] = listing->second;
                if (runtime.QueryContextPredicate(program, predicate, Arguments({{"recipient", countryType_, row.peer}}), policy).outcome
                    != kernel::AlgorithmSemanticPredicateOutcome::Match) return 0;
            }
            if (!PrepareDeclaredRoles(row, runtime.Catalog(), *snapshot, message)) return 0;
            BindDialogText(row, runtime.Catalog(), *snapshot);
            if (const auto choice = choicePredicates_.find(row.kind); choice != choicePredicates_.end() && !row.offer)
            {
                const auto program = kernel::StableContextProgramId(row.program);
                if (runtime.QueryContextPredicate(program, kernel::StableContextPredicateId(program, choice->second), Arguments(Roles(row)), policy).outcome
                    != kernel::AlgorithmSemanticPredicateOutcome::Match) return 0;
            }
            if (row.action != Action::Sent) Check(row, runtime, policy);
            if (row.termsOffer && !row.enabled) return 0;
            if (row.action == Action::Request && row.kind == tradeKind_ && ExistingTradeDraft(runtime)) row.enabled = true;
            if (row.action == Action::Guarantee) row.dialogText += "\n" + guaranteeCost_;
            if (!row.enabled)
            {
                if (row.action == Action::DeclareConquer && listing == listings_.end()) return 0;
                if (row.action == Action::Request && listing == listings_.end() && !row.war)
                {
                    const auto program = kernel::StableContextProgramId(row.program);
                    if (runtime.QueryContextPredicate(program, kernel::StableContextPredicateId(program, eligiblePredicate_),
                        Arguments(Roles(row)), policy).outcome != kernel::AlgorithmSemanticPredicateOutcome::Match) return 0;
                }
            }
            const auto found = previous.find(key(row));
            if (found != previous.end()) row.id = found->second;
            else if (nextId_ != std::numeric_limits<std::uint64_t>::max()) row.id = nextId_++;
            else { message = "Offer action identity space exhausted"; return 0; }
            rows.push_back(std::move(row));
            return rows.back().id;
        };
        if (target_ && target_ != player_)
        {
            runtime::AlgorithmExecutionBudget budget(policy);
            const auto tag = runtime::EvaluateQueryBinding(queries_.at("country_tag"), *snapshot, runtime.Catalog(),
                {kernel::QuerySubjectKind::Entity, target_.value}, budget);
            const auto* text = tag && tag.items.size() == 1 ? std::get_if<std::string>(&tag.items.front().value.data) : nullptr;
            if (!text || text->empty() || *text == "---")
            { Close(); message = "Missing target identity: " + tag.message; return false; }
            for (auto row : DirectActions(runtime.Catalog(), *snapshot, *text))
            {
                append(std::move(row));
                if (!message.empty()) { Close(); return false; }
            }
            for (const auto& kind : requestOrder_)
            {
                const auto& request = requests_.at(kind);
                Row row;
                row.peer = target_;
                row.kind = kind;
                row.program = request.program;
                row.title = request.title;
                row.description = request.description;
                row.dialogText = DialogText(request.proposal, *text);
                append(std::move(row));
                if (!message.empty()) { Close(); return false; }
            }
            for (auto row : WhiteProposals(runtime, *snapshot, policy, *text))
            {
                append(std::move(row));
                if (!message.empty()) { Close(); return false; }
            }
        }
        std::vector<PendingOffer> pending;
        for (auto& [id, offer] : offers)
        {
            const bool incoming = offer.recipient == player_;
            const auto peer = incoming ? offer.sender : offer.recipient;
            if (target_ && target_ != player_ && target_ != peer) continue;
            const auto& request = requests_.at(offer.kind);
            if (!incoming)
            {
                Row sent;
                sent.action = Action::Sent;
                sent.peer = peer;
                sent.offer = id;
                sent.war = offer.war;
                sent.kind = offer.kind;
                sent.reason = sentTitle_;
                sent.title = request.title;
                sent.description = sentTitle_;
                if (!append(std::move(sent))) { Close(); return false; }
                pending.push_back(std::move(offer));
                continue;
            }
            const auto command = [&](Action action, std::string option) {
                Row row;
                row.action = action;
                row.offer = id;
                row.war = offer.war;
                row.peer = peer;
                row.kind = offer.kind;
                row.program = offer.war ? whiteRespond_ : request.respond.empty() ? respondProgram_ : request.respond;
                row.option = std::move(option);
                row.title = request.title;
                row.dialogText = DialogText(request.reply, offer.senderTag, static_cast<bool>(offer.war));
                row.description = row.dialogText;
                const auto handle = append(std::move(row));
                if (handle && rows.back().enabled) offer.canReply = true;
                return handle;
            };
            offer.accept = command(Action::Accept, "accept");
            offer.reject = command(Action::Reject, "reject");
            if (!offer.accept || !offer.reject) { Close(); return false; }
            auto& accept = rows[rows.size() - 2];
            if (!offer.war && !accept.enabled && rows.back().enabled) std::swap(accept, rows.back());
            replyOptions.push_back(std::move(rows.back()));
            rows.pop_back();
            pending.push_back(std::move(offer));
        }
        std::stable_sort(rows.begin(), rows.end(), [&](const Row& left, const Row& right) {
            return MenuRank(left.kind, static_cast<bool>(left.offer)) < MenuRank(right.kind, static_cast<bool>(right.offer));
        });
        rows_ = std::move(rows);
        replyOptions_ = std::move(replyOptions);
        pending_ = std::move(pending);
        return true;
    }

    bool Execute(std::uint64_t rowId, runtime::KernelRuntime& runtime, kernel::EntityId player,
        kernel::EntityId target, const kernel::AlgorithmExecutionPolicy& policy, std::string& message)
    {
        if (runtime_ != &runtime || player != player_ || target != target_)
        { message = "Offer selection has changed"; return false; }
        if (!FindRow(rowId)) { message = "Unknown or stale offer action"; return false; }
        if (!Refresh(runtime, policy, message)) return false;
        const auto* found = FindRow(rowId);
        if (!found) { message = "This offer action is no longer pending or selected"; return false; }
        if (!found->enabled) { message = found->reason; return false; }
        const Row row = *found;
        std::int64_t issuedAt = -1;
        if (row.action == Action::Guarantee)
        {
            const auto* field = Field(runtime.Catalog(), runtime.Query(), row.channel, channelState_, "verified_units");
            const auto* hour = field ? std::get_if<std::int64_t>(&field->data) : nullptr;
            if (!hour || *hour < 0) { message = row.program + ": missing dispatch time"; return false; }
            issuedAt = *hour;
        }
        const bool reverseAccess = row.action == Action::RenounceAccess && Linked(runtime.Query(), access_, row.peer, player);
        const bool accessOffer = row.kind == "request_access" || row.kind == "offer_access";
        const auto issuer = row.action == Action::Request ? player : row.peer;
        const auto addressee = row.action == Action::Request ? row.peer : player;
        const auto holder = row.kind == "request_access" ? issuer : addressee;
        const auto grantor = row.kind == "request_access" ? addressee : issuer;
        const bool hadAccess = accessOffer && Linked(runtime.Query(), access_, holder, grantor);
        const bool hadReverse = accessOffer && Linked(runtime.Query(), access_, grantor, holder);
        const auto program = kernel::StableContextProgramId(row.program);
        const auto result = runtime.ApplyContextProgram(program, Entry(program, row), Arguments(Roles(row)),
            runtime.Query().Tick(), policy);
        if (!result || !result.commit || !result.commit->Changed())
        {
            message = !result.effects.message.empty() ? result.effects.message : result.precondition.message;
            if (message.empty()) message = "Offer command did not change the world: " + row.program;
            return false;
        }
        if (!Refresh(runtime, policy, message))
        { message = "Offer command committed; cannot verify result: " + message; return false; }
        if (accessOffer)
        {
            const bool accepted = row.action == Action::Accept;
            if ((accepted && hadAccess) || Linked(runtime.Query(), access_, holder, grantor) != (accepted || hadAccess)
                || Linked(runtime.Query(), access_, grantor, holder) != hadReverse)
            { message = row.program + ": committed; unexpected military access change"; return false; }
        }
        if (row.action == Action::DeclareConquer)
        {
            const auto& snapshot = runtime.Query();
            for (const auto& change : result.commit->changes)
                if (const auto* created = std::get_if<kernel::EntityCreatedChange>(&change);
                    created && IsConquest(runtime.Catalog(), snapshot, created->entity, row.peer))
                { message = row.title; return true; }
            message = row.program + ": committed; no matching new conquest war";
            return false;
        }
        if (row.action == Action::Guarantee)
        {
            const auto confirmed = [&](kernel::EntityId issuer, bool viaFaction) {
                return HasGuaranteeTerm(runtime.Catalog(), runtime.Query(), row, issuer, issuedAt, viaFaction);
            };
            if (!confirmed(player, false) || !std::all_of(row.coGuarantors.begin(), row.coGuarantors.end(),
                [&](kernel::EntityId member) { return confirmed(member, true); }))
            { message = row.program + ": committed; guarantee edge or dated receipt does not match"; return false; }
            message = row.title;
            return true;
        }
        if (row.action == Action::DissolveAlliance || row.action == Action::RenounceAccess)
        {
            const bool alliance = row.action == Action::DissolveAlliance;
            if (Linked(runtime.Query(), alliance ? alliance_ : access_, player, row.peer)
                || (alliance && Linked(runtime.Query(), alliance_, row.peer, player))
                || (!alliance && Linked(runtime.Query(), access_, row.peer, player) != reverseAccess))
            { message = row.program + ": committed; unexpected pact direction"; return false; }
            message = row.title;
            return true;
        }
        if (row.action == Action::DeclaredCommand) { message = row.title; return true; }
        if (row.action == Action::Request)
        {
            for (const auto& change : result.commit->changes)
                if (const auto* created = std::get_if<kernel::EntityCreatedChange>(&change))
                    for (const auto& offer : pending_)
                        if (offer.id == created->entity && offer.sender == player && offer.recipient == row.peer
                            && offer.kind == row.kind && offer.war == row.war)
                        { message = row.title; return true; }
            message = row.program + ": committed; missing pending offer";
            return false;
        }
        if (std::any_of(pending_.begin(), pending_.end(), [&](const auto& offer) { return offer.id == row.offer; }))
        { message = row.program + ": committed; offer #" + std::to_string(row.offer.value) + " still pending"; return false; }
        if (row.action == Action::Accept || row.action == Action::Reject)
        {
            runtime::AlgorithmExecutionBudget budget(policy);
            const auto expected = row.action == Action::Accept ? "accepted" : "rejected";
            bool verified = false;
            if (row.war)
            {
                PendingOffer receipt;
                const auto snapshot = runtime.AcquireQuerySnapshot();
                if (!snapshot) { message = "No published snapshot for the white peace receipt"; return false; }
                if (!ReadWhiteReceipt(runtime.Catalog(), *snapshot, budget, row.offer, false, receipt, message))
                    return false;
                verified = receipt.status == expected && receipt.sender == row.peer && receipt.recipient == player && receipt.war == row.war;
            }
            else
            {
                PendingOffer receipt;
                if (!ReadOrdinaryReceipt(runtime, runtime.Query(), budget, row.offer, receipt, message)) return false;
                verified = receipt.kind == row.kind && receipt.status == expected && receipt.sender == row.peer && receipt.recipient == player;
            }
            if (!verified)
            { message = row.program + ": unverified " + row.option + " #" + std::to_string(row.offer.value); return false; }
        }
        message = row.title;
        return true;
    }

    void Close()
    {
        runtime_ = nullptr;
        localisation_ = nullptr;
        player_ = target_ = {};
        queries_.clear();
        requests_.clear();
        requestOrder_.clear();
        commandOrder_.clear();
        listings_.clear();
        peerFaction_.clear();
        pactKinds_.clear();
        choicePredicates_.clear();
        order_.clear();
        direct_.clear();
        pending_.clear();
        rows_.clear();
        replyOptions_.clear();
        whiteTerms_.clear();
    }

    static constexpr std::array<const char*, 6> TradeGoods = {"crude_oil", "fuel", "supplies", "metal", "rare_materials", "energy"};
    struct TradeReading
    {
        std::array<int, 6> places{};
        double quantityPerStep = 0;
        bool canSend = false;
    };

    kernel::EntityId ExistingTradeDraft(const runtime::KernelRuntime& runtime) const
    {
        if (!target_ || !player_ || tradeKind_.empty()) return {};
        const auto& snapshot = runtime.Query();
        const auto& graph = snapshot.Relations();
        kernel::EntityId result;
        for (const auto id : graph.Incoming(sender_, player_))
        {
            const auto* edge = graph.Find(id);
            if (!edge || !Linked(snapshot, recipient_, edge->source, target_)) continue;
            const auto* kind = Field(runtime.Catalog(), snapshot, edge->source, offerState_, "kind");
            const auto* status = Field(runtime.Catalog(), snapshot, edge->source, offerState_, "status");
            if (!kind || !status || std::get_if<std::string>(&kind->data) == nullptr
                || std::get<std::string>(kind->data) != tradeKind_ || std::get_if<std::string>(&status->data) == nullptr
                || std::get<std::string>(status->data) != "draft") continue;
            if (result) return {};
            result = edge->source;
        }
        return result;
    }

    bool BeginTrade(runtime::KernelRuntime& runtime, const kernel::AlgorithmExecutionPolicy& policy)
    {
        if (!requests_.count(tradeKind_) || runtime_ != &runtime) return false;
        if (ExistingTradeDraft(runtime)) return true;
        const auto program = kernel::StableContextProgramId(requests_.at(tradeKind_).program);
        const auto committed = runtime.ApplyContextProgram(program, {}, Arguments({{"recipient", countryType_, target_}}), runtime.Query().Tick(), policy);
        return committed && committed.commit && committed.commit->Changed() && ExistingTradeDraft(runtime);
    }

    std::optional<TradeReading> ReadTrade(const runtime::KernelRuntime& runtime, const kernel::AlgorithmExecutionPolicy& policy) const
    {
        const auto draft = ExistingTradeDraft(runtime);
        if (!draft) return {};
        const auto* value = Field(runtime.Catalog(), runtime.Query(), draft, tradePayload_, "slider_places");
        const auto* rate = Field(runtime.Catalog(), runtime.Query(), draft, tradePayload_, "quantity_per_step");
        const auto* places = value ? std::get_if<kernel::MechanismValue::Object>(&value->data) : nullptr;
        const auto* scale = rate ? std::get_if<double>(&rate->data) : nullptr;
        if (!places || !scale || !(*scale > 0)) return {};
        TradeReading reading;
        reading.quantityPerStep = *scale;
        for (std::size_t index = 0; index < TradeGoods.size(); ++index)
        {
            const auto found = places->find(TradeGoods[index]);
            const auto* place = found == places->end() ? nullptr : std::get_if<std::int64_t>(&found->second.data);
            if (!place || *place < 0 || *place > 1000) return {};
            reading.places[index] = static_cast<int>(*place);
        }
        reading.canSend = runtime.CheckContextProgram(kernel::StableContextProgramId(tradeSend_),
            Arguments({{"recipient", countryType_, target_}, {"offer", offerType_, draft}}), policy).outcome == kernel::AlgorithmSemanticPredicateOutcome::Match;
        return reading;
    }

    bool EditTrade(runtime::KernelRuntime& runtime, const kernel::AlgorithmExecutionPolicy& policy, std::size_t index, int place)
    {
        const auto reading = ReadTrade(runtime, policy);
        const auto draft = ExistingTradeDraft(runtime);
        if (!reading || !draft || index >= TradeGoods.size() || place < 0 || place > 1000) return false;
        const auto program = kernel::StableContextProgramId(tradeEdit_);
        const auto arguments = Arguments({{"offer", offerType_, draft}});
        int delta = place - reading->places[index];
        while (delta)
        {
            const int magnitude = std::abs(delta);
            const int step = magnitude >= 100 ? 100 : magnitude >= 10 ? 10 : 1;
            const auto option = std::string(TradeGoods[index]) + (delta > 0 ? "_buy" : "_sell") + (step == 1 ? "" : "_" + std::to_string(step));
            const auto result = runtime.ApplyContextProgram(program, kernel::StableContextEntryId(program, option), arguments, runtime.Query().Tick(), policy);
            if (!result || !result.commit || !result.commit->Changed()) return false;
            delta += delta > 0 ? -step : step;
        }
        return true;
    }

    bool FinishTrade(runtime::KernelRuntime& runtime, const kernel::AlgorithmExecutionPolicy& policy, bool send)
    {
        const auto draft = ExistingTradeDraft(runtime);
        if (!draft) return !send;
        const auto program = kernel::StableContextProgramId(send ? tradeSend_ : tradeEdit_);
        const auto entry = send ? std::optional<kernel::ContextEntryId>{} : kernel::StableContextEntryId(program, "discard");
        const auto arguments = send ? Arguments({{"recipient", countryType_, target_}, {"offer", offerType_, draft}})
                                    : Arguments({{"offer", offerType_, draft}});
        auto result = runtime.ApplyContextProgram(program, entry, arguments, runtime.Query().Tick(), policy);
        if (!result || !result.commit || !result.commit->Changed()) return false;
        const auto* status = Field(runtime.Catalog(), runtime.Query(), draft, offerState_, "status");
        return status && std::get_if<std::string>(&status->data) && std::get<std::string>(status->data) == (send ? "pending" : "discarded");
    }

private:
    struct Request { std::string program, title, description, proposal, reply, respond; };

    std::string CountryName(const std::string& tag) const
    {
        const auto* value = localisation_->Find(tag);
        return value && value->valid && !value->text.empty() ? value->text : tag;
    }

    void BindDialogText(Row& row, const kernel::FrozenRuntimeCatalog& catalog, const runtime::WorldQuerySnapshot& snapshot) const
    {
        if (row.dialogText.find('$') == std::string::npos) return;
        const auto replace = [&](const char* key, const std::string& value) {
            if (value.empty()) return;
            const auto slot = "$" + std::string(key) + "$";
            for (auto at = row.dialogText.find(slot); at != std::string::npos; at = row.dialogText.find(slot, at + value.size()))
                row.dialogText.replace(at, slot.size(), value);
        };
        const auto text = [&](const std::string& key) {
            const auto* found = localisation_->Find(key);
            return found && found->valid ? presentation::ExpandLocalisationNewlines(found->text) : std::string{};
        };
        auto faction = row.faction;
        if (!faction && row.offer && peerFaction_.count(row.kind))
        {
            const auto& links = snapshot.Relations().Outgoing(offeredFaction_, row.offer);
            const auto* link = links.size() == 1 ? snapshot.Relations().Find(links.front()) : nullptr;
            if (link) faction = link->target;
        }
        if (faction)
        {
            const auto* identity = Field(catalog, snapshot, faction, factionIdentity_, "identifier");
            const auto* identifier = identity ? std::get_if<std::string>(&identity->data) : nullptr;
            if (identifier) replace("FACTION", text(*identifier));
        }
        if ((row.offer && row.kind == tradeKind_) || row.termsOffer)
        {
            const auto block = [&](const char* name) -> std::string {
                const auto* value = Field(catalog, snapshot, row.termsOffer ? row.termsOffer : row.offer, tradePayload_, name);
                const auto* goods = value ? std::get_if<kernel::MechanismValue::Object>(&value->data) : nullptr;
                if (!goods) return {};
                const std::pair<const char*, const char*> keys[] = {{"supplies","SUPPLIES_IRO"},{"fuel","FUEL_IRO"},{"money","MONEY_IRO"},
                    {"crude_oil","CRUDE_OIL_IRO"},{"metal","METAL_IRO"},{"energy","ENERGY_IRO"},{"rare_materials","RAREMAT_IRO"}};
                std::ostringstream result;
                for (const auto& [good, key] : keys)
                {
                    const auto entry = goods->find(good);
                    const auto* amount = entry == goods->end() ? nullptr : std::get_if<double>(&entry->second.data);
                    if (!amount) return {};
                    if (*amount <= 0) continue;
                    if (result.tellp() > 0) result << ", ";
                    result << std::fixed << std::setprecision(2) << *amount << ' ' << text(key);
                }
                return result.tellp() > 0 ? result.str() : text("TRADE_NOTHING");
            };
            const auto from = block("trade_from"), to = block("trade_to");
            replace("FROM", from); replace("TO", to);
            replace("SELL", from); replace("BUY", to);
        }
        if (row.dialogText.find('$') != std::string::npos)
        {
            const auto request = requests_.find(row.kind);
            const auto direct = direct_.find(row.kind);
            const auto& fallback = request != requests_.end() ? request->second.description :
                direct != direct_.end() ? direct->second.description : row.title;
            row.dialogText = fallback.find('$') == std::string::npos ? fallback : row.title;
        }
        if (row.action == Action::Accept || row.action == Action::Reject) row.description = row.dialogText;
    }

    std::string DialogText(const std::string& pattern, const std::string& tag, bool whitePeace = false) const
    {
        const auto country = CountryName(tag);
        std::string result;
        std::size_t offset = 0;
        while (offset < pattern.size())
        {
            const auto open = pattern.find('$', offset);
            if (open == std::string::npos) { result.append(pattern, offset); break; }
            result.append(pattern, offset, open - offset);
            const auto close = pattern.find('$', open + 1);
            if (close == std::string::npos) { result.append(pattern, open); break; }
            const auto key = pattern.substr(open + 1, close - open - 1);
            if (key == "COUNTRY" || key == "ACTOR" || key == "RECIPIENT") result += country;
            else if (whitePeace && key == "SELF") result += peaceSelf_;
            else if (whitePeace && key == "RESULT") result += emptyPeaceTerms_;
            else result.append(pattern, open, close - open + 1);
            offset = close + 1;
        }
        return result;
    }

    static const kernel::MechanismValue* Field(const kernel::FrozenRuntimeCatalog& catalog,
        const runtime::WorldQuerySnapshot& snapshot, kernel::EntityId owner, kernel::ComponentTypeId component,
        const char* name)
    {
        const auto slot = catalog.ResolveComponentFieldSlot(component, 1, name);
        return slot ? snapshot.Components().FindField(owner, component, *slot) : nullptr;
    }

    static kernel::EntityId Endpoint(const kernel::FrozenRuntimeCatalog& catalog, const runtime::WorldQuerySnapshot& snapshot,
        kernel::EntityId owner, kernel::ComponentTypeId component, const char* name, kernel::EntityTypeId type)
    {
        const auto* field = Field(catalog, snapshot, owner, component, name);
        const auto* ref = field ? std::get_if<kernel::MechanismReference>(&field->data) : nullptr;
        if (!ref || ref->kind != kernel::MechanismReferenceKind::Entity || ref->type != type.value) return {};
        const kernel::EntityId id{ref->value};
        const auto* entity = snapshot.Entities().Find(id);
        return entity && entity->type == type ? id : kernel::EntityId{};
    }

    static bool Linked(const runtime::WorldQuerySnapshot& snapshot, kernel::RelationTypeId relation,
        kernel::EntityId from, kernel::EntityId to)
    {
        for (const auto id : snapshot.Relations().Outgoing(relation, from))
            if (const auto* edge = snapshot.Relations().Find(id); edge && edge->target == to) return true;
        return false;
    }

    bool HasGuaranteeTerm(const kernel::FrozenRuntimeCatalog& catalog, const runtime::WorldQuerySnapshot& snapshot,
        const Row& row, kernel::EntityId issuer, std::int64_t start, bool viaFaction) const
    {
        if (!Linked(snapshot, guarantee_, issuer, row.peer) || Linked(snapshot, guarantee_, row.peer, issuer)) return false;
        using Object = kernel::MechanismValue::Object;
        const auto* field = Field(catalog, snapshot, issuer, guaranteeBook_, "terms");
        const auto* terms = field ? std::get_if<Object>(&field->data) : nullptr;
        if (!terms) return false;
        const auto entry = terms->find(row.guaranteeKey);
        const auto* record = entry == terms->end() ? nullptr : std::get_if<Object>(&entry->second.data);
        if (!record) return false;
        const auto party = [&](const char* name, kernel::EntityId expected) {
            const auto at = record->find(name);
            const auto* ref = at == record->end() ? nullptr : std::get_if<kernel::MechanismReference>(&at->second.data);
            return ref && ref->kind == kernel::MechanismReferenceKind::Entity && ref->type == countryType_.value
                && ref->value == expected.value;
        };
        const auto date = record->find("start_units"), copy = record->find("via_faction");
        const auto* hour = date == record->end() ? nullptr : std::get_if<std::int64_t>(&date->second.data);
        const auto* flag = copy == record->end() ? nullptr : std::get_if<bool>(&copy->second.data);
        return hour && *hour == start && flag && *flag == viaFaction && party("sponsor", player_) && party("recipient", row.peer);
    }

    bool IsConquest(const kernel::FrozenRuntimeCatalog& catalog, const runtime::WorldQuerySnapshot& snapshot,
        kernel::EntityId war, kernel::EntityId defender) const
    {
        const auto* entity = snapshot.Entities().Find(war);
        if (!entity || entity->type != warType_ || snapshot.Relations().Outgoing(attacker_, war).size() != 1
            || snapshot.Relations().Outgoing(defender_, war).size() != 1 || !Linked(snapshot, attacker_, war, player_)
            || !Linked(snapshot, defender_, war, defender)) return false;
        const auto* values = Field(catalog, snapshot, war, warState_, "values");
        const auto* object = values ? std::get_if<kernel::MechanismValue::Object>(&values->data) : nullptr;
        if (!object) return false;
        const auto goal = object->find("goal");
        const auto* text = goal == object->end() ? nullptr : std::get_if<std::string>(&goal->second.data);
        const auto party = [&](const char* name, kernel::EntityId expected) {
            const auto member = object->find(name);
            const auto* ref = member == object->end() ? nullptr : std::get_if<kernel::MechanismReference>(&member->second.data);
            return ref && ref->kind == kernel::MechanismReferenceKind::Entity
                && ref->type == countryType_.value && ref->value == expected.value;
        };
        return text && *text == "conquer" && party("attacker", player_) && party("defender", defender);
    }

    kernel::EntityId UniqueChannel(const kernel::FrozenRuntimeCatalog& catalog, const runtime::WorldQuerySnapshot& snapshot,
        kernel::EntityId from, kernel::EntityId to) const
    {
        kernel::EntityId channel;
        for (const auto id : snapshot.Entities().FindByType(channelType_))
            if (Endpoint(catalog, snapshot, id, channelState_, "sender", countryType_) == from
                && Endpoint(catalog, snapshot, id, channelState_, "receiver", countryType_) == to)
            {
                if (channel) return {};
                channel = id;
            }
        return channel;
    }

    std::vector<Row> DirectActions(const kernel::FrozenRuntimeCatalog& catalog, const runtime::WorldQuerySnapshot& snapshot,
        const std::string& targetTag) const
    {
        const auto direct = [&](Action action, const char* kind) {
            Row row;
            const auto& declaration = direct_.at(kind);
            row.action = action;
            row.kind = kind;
            row.peer = target_;
            row.program = declaration.program;
            row.title = declaration.title;
            row.description = DialogText(declaration.description, targetTag);
            row.dialogText = DialogText(declaration.proposal, targetTag);
            return row;
        };
        const auto& worlds = snapshot.Entities().FindByType(worldType_);
        if (worlds.size() != 1) return {};
        std::vector<Row> rows;
        const bool allied = Linked(snapshot, alliance_, player_, target_) || Linked(snapshot, alliance_, target_, player_);
        const bool access = Linked(snapshot, access_, player_, target_);
        const auto outward = UniqueChannel(catalog, snapshot, player_, target_);
        for (const auto& kind : commandOrder_)
        {
            auto row = direct(Action::DeclaredCommand, kind.c_str());
            const auto* action = catalog.FindContextProgram(kernel::StableContextProgramId(row.program));
            if (action && std::any_of(action->subject.roles.begin(), action->subject.roles.end(),
                [](const auto& role) { return role.schema.name == "war"; }))
            {
                std::set<kernel::EntityId> seen;
                for (const auto side : {attacker_, defender_})
                    for (const auto id : snapshot.Relations().Incoming(side, player_))
                        if (const auto* edge = snapshot.Relations().Find(id); edge && Linked(snapshot, side == attacker_ ? defender_ : attacker_, edge->source, target_) && seen.insert(edge->source).second)
                        { row.war = edge->source; rows.push_back(row); }
            }
            else if (action && std::any_of(action->subject.roles.begin(), action->subject.roles.end(),
                [](const auto& role) { return role.schema.name == "offer"; }))
            {
                for (const auto side : {sender_, recipient_})
                    for (const auto id : snapshot.Relations().Incoming(side, player_))
                        if (const auto* edge = snapshot.Relations().Find(id); edge && Linked(snapshot, side == sender_ ? recipient_ : sender_, edge->source, target_))
                        { row.termsOffer = edge->source; rows.push_back(row); }
            }
            else rows.push_back(std::move(row));
        }
        if (!Linked(snapshot, guarantee_, player_, target_))
        {
            auto row = direct(Action::Guarantee, "guarantee");
            row.world = worlds.front();
            row.channel = outward;
            row.guaranteeKey = targetTag;
            row.dialogText = DialogText(direct_.at("guarantee").proposal, targetTag);
            if (Linked(snapshot, guarantee_, target_, player_)) row.description = guaranteeReverse_;
            rows.push_back(std::move(row));
        }
        if (allied || access)
        {
            const auto inward = UniqueChannel(catalog, snapshot, target_, player_);
            const auto add = [&](Action action, const char* kind) {
                auto row = direct(action, kind);
                if (!catalog.FindContextProgram(kernel::StableContextProgramId(row.program))) return;
                row.world = worlds.front();
                row.channel = outward;
                row.reverseChannel = inward;
                rows.push_back(std::move(row));
            };
            if (allied) add(Action::DissolveAlliance, "dissolve_alliance");
            if (access) add(Action::RenounceAccess, "renounce_access");
        }
        return rows;
    }

    template<class Value>
    bool ReceiptField(const char* name, const kernel::FrozenRuntimeCatalog& catalog, const runtime::WorldQuerySnapshot& snapshot,
        runtime::AlgorithmExecutionBudget& budget, kernel::EntityTypeId type, kernel::EntityId id, Value& output, std::string& message) const
    {
        const auto result = runtime::EvaluateQueryBinding(queries_.at(name), snapshot, catalog,
            {kernel::QuerySubjectKind::Entity, id.value}, budget);
        if (result && result.items.size() == 1)
        {
            const auto& item = result.items.front();
            const auto* value = std::get_if<Value>(&item.value.data);
            if (item.subject.id == id.value && item.subject.type == type.value && value)
            { output = *value; return true; }
        }
        message = std::string(name) + ": invalid receipt #" + std::to_string(id.value) + ": " + result.message;
        return false;
    }

    static bool AnswerTimeValid(const PendingOffer& offer)
    {
        return offer.createdUnits >= 0 && offer.answeredUnits >= offer.createdUnits
            && offer.answeredUnits - offer.createdUnits <= 96;
    }

    bool ReadOrdinaryReceipt(const runtime::KernelRuntime& runtime, const runtime::WorldQuerySnapshot& snapshot,
        runtime::AlgorithmExecutionBudget& budget, kernel::EntityId id, PendingOffer& offer, std::string& message) const
    {
        offer.id = id;
        const auto read = [&](const char* name, auto& value) {
            return ReceiptField(name, runtime.Catalog(), snapshot, budget, offerType_, id, value, message);
        };
        if (!read("offer_kind", offer.kind) || !read("offer_status", offer.status) || !read("offer_created_units", offer.createdUnits)
            || !read("offer_answered_units", offer.answeredUnits)) return false;
        if (offer.status == "pending" ? offer.answeredUnits != -1 : !AnswerTimeValid(offer))
        { message = "Inconsistent ordinary offer receipt #" + std::to_string(id.value); return false; }
        const auto party = [&](const char* name, kernel::EntityId& country, std::string& tag) {
            const auto result = runtime::EvaluateQueryBinding(queries_.at(name), snapshot, runtime.Catalog(),
                {kernel::QuerySubjectKind::Entity, id.value}, budget);
            if (result && result.items.size() == 1)
            {
                const auto& item = result.items.front();
                const auto* value = std::get_if<std::string>(&item.value.data);
                if (item.subject.type == countryType_.value && value && !value->empty() && *value != "---")
                { country = kernel::EntityId{item.subject.id}; tag = *value; return true; }
            }
            message = std::string("Invalid offer ") + name + ": " + result.message;
            return false;
        };
        return party("sender", offer.sender, offer.senderTag) && party("recipient", offer.recipient, offer.recipientTag);
    }

    bool ReadWhiteReceipt(const kernel::FrozenRuntimeCatalog& catalog, const runtime::WorldQuerySnapshot& snapshot,
        runtime::AlgorithmExecutionBudget& budget, kernel::EntityId id, bool pendingOnly, PendingOffer& offer, std::string& message) const
    {
        offer.id = id;
        offer.kind = "white_peace";
        const auto read = [&](const char* name, auto& output) {
            return ReceiptField(name, catalog, snapshot, budget, whiteType_, id, output, message);
        };
        if (!read("white_peace_status", offer.status)) return false;
        if (pendingOnly && offer.status != "pending") return true;
        const auto endpoint = [&](const char* name, kernel::EntityTypeId type, kernel::EntityId& output) {
            kernel::MechanismReference reference;
            if (!read(name, reference)) return false;
            const kernel::EntityId target{reference.value};
            const auto* entity = snapshot.Entities().Find(target);
            if (!entity || entity->type != type || reference.kind != kernel::MechanismReferenceKind::Entity || reference.type != type.value)
            { message = std::string(name) + ": invalid endpoint on receipt #" + std::to_string(id.value); return false; }
            output = target;
            return true;
        };
        if (!endpoint("white_peace_sender", countryType_, offer.sender) || !endpoint("white_peace_receiver", countryType_, offer.recipient))
            return false;
        if (pendingOnly && !SelectedReceipt(offer)) return true;
        if (!endpoint("white_peace_war", warType_, offer.war) || !read("white_peace_created_units", offer.createdUnits)
            || !read("white_peace_answered_units", offer.answeredUnits)) return false;
        if (offer.sender == offer.recipient || (offer.status == "pending" ? offer.answeredUnits != -1 : !AnswerTimeValid(offer)))
        { message = "Inconsistent white peace receipt #" + std::to_string(id.value); return false; }
        return true;
    }

    bool SelectedReceipt(const PendingOffer& offer) const
    {
        if (offer.sender != player_ && offer.recipient != player_) return false;
        return !target_ || target_ == player_ || target_ == (offer.sender == player_ ? offer.recipient : offer.sender);
    }

    std::vector<Row> WhiteProposals(const runtime::KernelRuntime& runtime, const runtime::WorldQuerySnapshot& snapshot,
        const kernel::AlgorithmExecutionPolicy& policy, const std::string& tag)
    {
        const auto& catalog = runtime.Catalog();
        const auto& relations = snapshot.Relations();
        const auto terms = kernel::StableContextProgramId(termsProgram_);
        const auto eligible = kernel::StableContextPredicateId(terms, "eligible");
        std::vector<kernel::EntityId> wars;
        for (const auto side : {attacker_, defender_})
            for (const auto id : relations.Incoming(side, player_))
            {
                const auto* edge = relations.Find(id);
                if (!edge) continue;
                const auto war = edge->source;
                const auto* entity = snapshot.Entities().Find(war);
                const auto& opponents = relations.Outgoing(side == attacker_ ? defender_ : attacker_, war);
                if (!entity || entity->type != warType_ || whiteTerms_.count(war)) continue;
                if (std::none_of(opponents.begin(), opponents.end(), [&](const auto other) {
                    const auto* opponent = relations.Find(other);
                    return opponent && opponent->target == target_;
                })) continue;
                const auto outcome = runtime.QueryContextPredicate(terms, eligible,
                    Arguments({{"recipient", countryType_, target_}, {"war", warType_, war}}), policy).outcome;
                whiteTerms_.emplace(war, outcome);
                if (outcome == kernel::AlgorithmSemanticPredicateOutcome::Match) wars.push_back(war);
            }
        if (wars.empty()) return {};
        const auto channel = UniqueChannel(catalog, snapshot, player_, target_);
        const auto& white = requests_.at("white_peace");
        std::vector<Row> result;
        for (const auto war : wars)
        {
            Row row;
            row.kind = "white_peace";
            row.peer = target_; row.war = war; row.channel = channel;
            row.program = white.program;
            row.title = white.title;
            row.description = white.description;
            row.dialogText = DialogText(white.proposal, tag, true);
            result.push_back(std::move(row));
        }
        return result;
    }

    bool ReadPending(const runtime::KernelRuntime& runtime, const runtime::WorldQuerySnapshot& snapshot,
        const kernel::AlgorithmExecutionPolicy& policy, std::map<kernel::EntityId, PendingOffer>& offers,
        std::string& message) const
    {
        runtime::AlgorithmExecutionBudget budget(policy);
        const auto read = [&](const char* name, kernel::EntityId subject) {
            return runtime::EvaluateQueryBinding(queries_.at(name), snapshot, runtime.Catalog(),
                {kernel::QuerySubjectKind::Entity, subject.value}, budget);
        };
        for (const bool incoming : {true, false})
        {
            const auto result = read(incoming ? "incoming" : "outgoing", player_);
            if (!result && result.status != runtime::QueryEvaluationStatus::Empty)
            { message = "Pending offer query failed: " + result.message; return false; }
            for (const auto& item : result.items)
            {
                const auto* kind = std::get_if<std::string>(&item.value.data);
                if (item.subject.type != offerType_.value || !kind) { message = "Invalid pending offer entity or kind"; return false; }
                if (*kind == "white_peace" || !requests_.count(*kind)) continue;
                PendingOffer offer;
                offer.id = kernel::EntityId{item.subject.id};
                if (target_ && target_ != player_ && !Linked(snapshot, incoming ? sender_ : recipient_, offer.id, target_)) continue;
                if (!ReadOrdinaryReceipt(runtime, snapshot, budget, offer.id, offer, message)) return false;
                if (offer.kind != *kind || offer.status != "pending" || offer.sender == offer.recipient || (incoming ? offer.recipient : offer.sender) != player_
                    || !offers.emplace(offer.id, offer).second)
                { message = "Invalid player or duplicate entity in pending offers"; return false; }
            }
        }
        const auto& catalog = runtime.Catalog();
        for (const auto id : snapshot.Entities().FindByType(whiteType_))
        {
            PendingOffer offer;
            if (!ReadWhiteReceipt(catalog, snapshot, budget, id, true, offer, message)) return false;
            if (offer.status != "pending" || !SelectedReceipt(offer)) continue;
            const auto tag = [&](kernel::EntityId country, std::string& out) {
                const auto result = read("country_tag", country);
                const auto* value = result && result.items.size() == 1 ? std::get_if<std::string>(&result.items.front().value.data) : nullptr;
                if (!value || value->empty() || *value == "---") return false;
                out = *value;
                return true;
            };
            if (!tag(offer.sender, offer.senderTag) || !tag(offer.recipient, offer.recipientTag))
            { message = "Missing white peace country identity"; return false; }
            offers.emplace(id, std::move(offer));
        }
        return true;
    }

    struct Role { std::string name; kernel::EntityTypeId type; kernel::EntityId id; };

    bool PrepareDeclaredRoles(Row& row, const kernel::FrozenRuntimeCatalog& catalog, const runtime::WorldQuerySnapshot& snapshot,
        std::string& message) const
    {
        if (row.action == Action::Sent || row.kind == "white_peace") return true;
        if (row.action != Action::DeclaredCommand && (!requests_.count(row.kind) || requests_.at(row.kind).respond.empty())) return true;
        const auto* compiled = catalog.FindContextProgram(kernel::StableContextProgramId(row.program));
        if (!compiled) { message = "Unregistered diplomacy command: " + row.program; return false; }
        for (const auto& declared : compiled->subject.roles)
        {
            const auto& name = declared.schema.name;
            if (name == "world")
            {
                const auto& ids = snapshot.Entities().FindByType(worldType_);
                if (ids.size() == 1) row.world = ids.front();
            }
            else if (name == "outward" || name == "channel") row.channel = UniqueChannel(catalog, snapshot, player_, row.peer);
            else if (name == "inward") row.reverseChannel = UniqueChannel(catalog, snapshot, row.peer, player_);
            else if (name == "faction")
            {
                const auto source = peerFaction_.find(row.kind);
                if (source == peerFaction_.end()) { message = "Missing faction role source: " + row.kind; return false; }
                const auto& ids = snapshot.Relations().Outgoing(membership_, source->second ? row.peer : player_);
                const auto* link = ids.size() == 1 ? snapshot.Relations().Find(ids.front()) : nullptr;
                if (link) row.faction = link->target;
            }
            else if (name == "pact")
            {
                const auto kind = pactKinds_.find(row.kind);
                if (kind == pactKinds_.end()) { message = "Missing pact role selector: " + row.kind; return false; }
                for (const auto id : snapshot.Relations().Incoming(pactActor_, player_))
                    if (const auto* edge = snapshot.Relations().Find(id); edge && Linked(snapshot, pactPeer_, edge->source, row.peer))
                    {
                        const auto* value = Field(catalog, snapshot, edge->source, pactState_, "kind");
                        const auto* end = Field(catalog, snapshot, edge->source, pactState_, "ended_units");
                        if (value && end && std::get_if<std::string>(&value->data) && std::get<std::string>(value->data) == kind->second
                            && std::get_if<std::int64_t>(&end->data) && std::get<std::int64_t>(end->data) == -1)
                        {
                            if (row.pact) { row.pact = {}; break; }
                            row.pact = edge->source;
                        }
                    }
            }
            else if (name == "war") continue;
            else if (name != "recipient" && name != "target" && name != "sender" && name != "offer")
            { message = "Unbound diplomacy role: " + row.program + "." + name; return false; }
        }
        return true;
    }

    std::vector<Role> Roles(const Row& row) const
    {
        if (row.action == Action::DeclaredCommand || (row.kind != "white_peace" && requests_.count(row.kind) && !requests_.at(row.kind).respond.empty()))
        {
            std::vector<Role> roles;
            const auto* compiled = runtime_->Catalog().FindContextProgram(kernel::StableContextProgramId(row.program));
            if (!compiled) return roles;
            for (const auto& declared : compiled->subject.roles)
            {
                const auto& name = declared.schema.name;
                if (name == "world") roles.push_back({name, worldType_, row.world});
                else if (name == "outward" || name == "channel") roles.push_back({name, channelType_, row.channel});
                else if (name == "inward") roles.push_back({name, channelType_, row.reverseChannel});
                else if (name == "offer") roles.push_back({name, offerType_, row.termsOffer ? row.termsOffer : row.offer});
                else if (name == "faction") roles.push_back({name, factionType_, row.faction});
                else if (name == "pact") roles.push_back({name, pactType_, row.pact});
                else if (name == "war") roles.push_back({name, warType_, row.war});
                else roles.push_back({name, countryType_, row.peer});
            }
            return roles;
        }
        if (row.action == Action::DeclareConquer)
            return {{"action_recipient", countryType_, row.peer}, {"world", worldType_, row.world}};
        if (row.action == Action::Guarantee)
            return {{"recipient", countryType_, row.peer}, {"world", worldType_, row.world}, {"outward", channelType_, row.channel}};
        if (row.action == Action::DissolveAlliance || row.action == Action::RenounceAccess)
            return {{"recipient", countryType_, row.peer}, {"world", worldType_, row.world},
                {"outward", channelType_, row.channel}, {"inward", channelType_, row.reverseChannel}};
        if (row.war && row.offer)
            return {{"sender", countryType_, row.peer}, {"war", warType_, row.war}, {"offer", whiteType_, row.offer}};
        if (row.war)
            return {{"recipient", countryType_, row.peer}, {"war", warType_, row.war}, {"channel", channelType_, row.channel}};
        if (row.offer) return {{"offer", offerType_, row.offer}};
        return {{"recipient", countryType_, row.peer}};
    }

    runtime::SemanticEffectArguments Arguments(const std::vector<Role>& roles) const
    {
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{
            kernel::AlgorithmSemanticScopeSubjectKind::Entity, countryType_.value, player_.value, {}};
        for (const auto& role : roles)
            arguments.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
                role.type.value, role.id.value}});
        return arguments;
    }

    static std::optional<kernel::ContextEntryId> Entry(kernel::ContextProgramId program, const Row& row)
    {
        if (row.option.empty()) return std::nullopt;
        return kernel::StableContextEntryId(program, row.option);
    }

    void Check(Row& row, const runtime::KernelRuntime& runtime, const kernel::AlgorithmExecutionPolicy& policy) const
    {
        const auto program = kernel::StableContextProgramId(row.program);
        const auto* compiled = runtime.Catalog().FindContextProgram(program);
        if (!compiled)
        {
            row.reason = row.program + ": unregistered";
            return;
        }
        const auto roles = Roles(row);
        const auto& subject = compiled->subject;
        if (subject.kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity
            || subject.referenceType != countryType_.value || subject.roles.size() != roles.size())
        { row.reason = row.program + ": subject/role mismatch"; return; }
        for (std::size_t index = 0; index < roles.size(); ++index)
        {
            const auto& role = subject.roles[index].schema;
            if (!roles[index].id) { row.reason = row.program + ": missing or ambiguous " + roles[index].name; return; }
            if (role.name != roles[index].name || role.referenceKind != kernel::MechanismReferenceKind::Entity
                || role.referenceType != roles[index].type.value || role.minimumCount != 1 || role.maximumCount != 1)
            { row.reason = row.program + ": role mismatch: " + roles[index].name; return; }
        }
        const auto entry = Entry(program, row);
        if ((!entry && compiled->entries.size() != 1)
            || std::none_of(compiled->entries.begin(), compiled->entries.end(),
                [&](const auto& candidate) { return candidate.id == entry.value_or(kernel::ContextEntryId{}); }))
        { row.reason = row.program + ": entry mismatch: " + row.option; return; }
        const auto arguments = Arguments(roles);
        if (row.action == Action::Guarantee)
        {
            const auto result = runtime.QueryContextPredicate(program,
                kernel::StableContextPredicateId(program, guaranteeFactionPredicate_), arguments, policy);
            using Outcome = kernel::AlgorithmSemanticPredicateOutcome;
            if (result.outcome == Outcome::Match)
            {
                const auto& graph = runtime.Query().Relations();
                const auto& factions = graph.Outgoing(membership_, player_);
                const auto* edge = factions.size() == 1 ? graph.Find(factions.front()) : nullptr;
                if (!edge) { row.reason = row.program + ": ambiguous guarantee faction"; return; }
                row.guaranteeFaction = edge->target;
                for (const auto id : graph.Incoming(membership_, row.guaranteeFaction))
                    if (const auto* member = graph.Find(id); member && member->source != player_)
                        row.coGuarantors.push_back(member->source);
                std::sort(row.coGuarantors.begin(), row.coGuarantors.end());
                row.dialogText += "\n" + guaranteeFactionNotice_;
            }
            else if (result.outcome != Outcome::NoMatch)
            { row.reason = row.program + ": cannot verify faction guarantee rule"; return; }
        }
        auto result = runtime.CheckContextProgram(program, arguments, policy);
        if (row.action == Action::Accept && result.outcome == kernel::AlgorithmSemanticPredicateOutcome::Match)
            result = runtime.QueryContextPredicate(program, kernel::StableContextPredicateId(program, acceptPredicate_),
                arguments, policy);
        row.enabled = result.outcome == kernel::AlgorithmSemanticPredicateOutcome::Match;
        if (!row.enabled) row.reason = result.message.empty() ? row.program + ": precondition not met" : result.message;
    }

    const runtime::KernelRuntime* runtime_ = nullptr;
    const presentation::LocalisationCsvCatalog* localisation_ = nullptr;
    std::string peaceSelf_, emptyPeaceTerms_;
    kernel::EntityId player_, target_;
    kernel::EntityTypeId countryType_, offerType_;
    kernel::EntityTypeId whiteType_, warType_, channelType_, worldType_;
    kernel::ComponentTypeId channelState_, warState_, guaranteeBook_;
    kernel::ComponentTypeId offerState_, tradePayload_;
    std::string tradeKind_, tradeEdit_, tradeSend_;
    kernel::EntityTypeId factionType_, pactType_;
    kernel::ComponentTypeId pactState_;
    kernel::RelationTypeId pactActor_, pactPeer_;
    kernel::RelationTypeId offeredFaction_;
    kernel::ComponentTypeId factionIdentity_;
    std::map<std::string, bool> peerFaction_;
    std::map<std::string, std::string> pactKinds_, choicePredicates_;
    kernel::RelationTypeId attacker_, defender_, alliance_, access_, guarantee_, membership_, sender_, recipient_;
    std::string guaranteeFactionPredicate_, guaranteeFactionNotice_, guaranteeReverse_, guaranteeCost_;
    std::string termsProgram_, whiteRespond_, eligiblePredicate_;
    std::map<std::string, kernel::CompiledQueryBinding> queries_;
    std::map<std::string, Request> requests_, direct_;
    std::vector<std::string> requestOrder_, commandOrder_;
    std::map<std::string, std::pair<kernel::ContextProgramId, kernel::ContextPredicateId>> listings_;
    std::map<std::string, std::size_t> order_;
    std::string respondProgram_, acceptPredicate_, acceptTitle_, rejectTitle_, cancelTitle_, sentTitle_, sendTitle_;
    std::vector<PendingOffer> pending_;
    std::vector<Row> rows_, replyOptions_;
    std::map<kernel::EntityId, kernel::AlgorithmSemanticPredicateOutcome> whiteTerms_;
    std::uint64_t nextId_ = FirstRow;
};

}
