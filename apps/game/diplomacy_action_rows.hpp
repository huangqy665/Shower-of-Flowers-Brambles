#pragma once

#include "diplomacy_offers.hpp"
#include "diplomacy_passage.hpp"
#include "diplomacy_view.hpp"

namespace dillen::apps {

inline void AppendPassageRows(std::vector<DiplomacyList::Row>& actions, const DiplomacyPassage& passage)
{
    for (const auto& row : passage.Rows())
    {
        if (row.grantsAccess) continue;
        actions.push_back({row.id, {}});
        auto& data = actions.back().data;
        data.Set("dip.kind", "revoke_access");
        data.Set("dip.action", row.title);
        data.Set("dip.enabled", row.enabled);
        data.Set("dip.description", row.description);
    }
}

inline void AppendOfferRows(std::vector<DiplomacyList::Row>& actions, const DiplomacyOffers& offers)
{
    for (const auto& row : offers.Rows())
    {
        const auto* receipt = row.offer ? offers.FindPending(row.offer.value) : nullptr;
        const bool whiteInbox = receipt && receipt->war && row.action == DiplomacyOffers::Action::Accept;
        actions.push_back({whiteInbox ? receipt->id.value : row.id, {}, whiteInbox ? DiplomacyOffers::WhiteInbox : ""});
        auto& data = actions.back().data;
        data.Set("dip.kind", row.kind);
        data.Set("dip.action", row.title);
        data.Set("dip.enabled", whiteInbox ? receipt->canReply : row.enabled);
        data.Set("dip.description", row.description);
        if (!receipt) continue;
        data.Set("dip.receipt.id", std::to_string(receipt->id.value));
        data.Set("dip.receipt.sender", std::to_string(receipt->sender.value));
        data.Set("dip.receipt.receiver", std::to_string(receipt->recipient.value));
        if (receipt->war) data.Set("dip.receipt.war", std::to_string(receipt->war.value));
        data.Set("dip.receipt.kind", receipt->kind);
        data.Set("dip.receipt.status", receipt->status);
        data.Set("dip.receipt.created_units", receipt->createdUnits);
        data.Set("dip.receipt.answered_units", receipt->answeredUnits);
    }
    std::stable_sort(actions.begin(), actions.end(), [&](const auto& first, const auto& second) {
        const auto rank = [&](const auto& item) {
            return offers.MenuRank(item.data.ResolveText("dip.kind"), !item.data.ResolveText("dip.receipt.id").empty());
        };
        return rank(first) < rank(second);
    });
}

}
