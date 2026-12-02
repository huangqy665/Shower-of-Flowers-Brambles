#pragma once

#include <set>
#include <stdexcept>

#include "../apps/game/diplomacy_action_rows.hpp"

namespace dillen::tests {

inline void CheckDiplomacyActionRows(const apps::DiplomacyPassage& passage, const apps::DiplomacyOffers& offers,
    kernel::EntityId player, kernel::EntityId selected, std::int64_t now)
{
    using Action = apps::DiplomacyOffers::Action;
    const auto check = [](bool passed, const char* message) { if (!passed) throw std::runtime_error(message); };
    const bool foreign = selected && selected != player;
    std::vector<apps::DiplomacyList::Row> displayed;
    apps::AppendPassageRows(displayed, passage);
    apps::AppendOfferRows(displayed, offers);
    check(passage.Rows().size() <= (foreign ? 1U : 0U), "passage must select at most one direction");
    std::set<std::pair<std::string, std::uint64_t>> ids;
    for (const auto& item : displayed)
        check(ids.emplace(item.keySpace, item.id).second, "duplicate diplomacy list key");
    for (const auto& row : offers.Rows())
    {
        check(row.title.find(" · ") == std::string::npos, "decorative text prepended to a localised diplomacy action");
        check(offers.FindRow(row.id) == &row && (!foreign || row.peer == selected), "action belongs to another selection");
        if (!row.offer) check(foreign && row.peer == selected, "country command without a foreign target");
        if (row.action == Action::DeclareConquer)
        {
            const auto draft = offers.Preview(row.id);
            check(row.world && !row.war && !row.offer && draft && draft->agree == row.id && !draft->decline && draft->canAgree == row.enabled,
                "declaration must confirm a direct command bound to a unique world");
        }
        if (row.enabled && (row.action == Action::DissolveAlliance || row.action == Action::RenounceAccess))
            check(row.world && row.channel && row.reverseChannel && row.channel != row.reverseChannel && !row.offer,
                "pact cancellation without both bound records");
        if (row.enabled && row.action == Action::Request && row.war)
            check(static_cast<bool>(row.channel), "selectable white peace without an eligible dispatch channel");
    }
    for (const auto& receipt : offers.Pending())
    {
        check(receipt.status == "pending" && receipt.answeredUnits == -1 && !receipt.cancel, "invalid pending receipt");
        check(std::count_if(offers.Rows().begin(), offers.Rows().end(), [&](const auto& row) {
            return row.offer == receipt.id;
        }) == 1, "a pending receipt must occupy exactly one visible row");
        const auto entry = std::find_if(displayed.begin(), displayed.end(), [&](const auto& item) {
            return item.data.ResolveText("dip.receipt.id") == std::to_string(receipt.id.value);
        });
        check(entry != displayed.end() && entry->data.ResolveText("dip.receipt.sender") == std::to_string(receipt.sender.value)
            && entry->data.ResolveText("dip.receipt.receiver") == std::to_string(receipt.recipient.value),
            "diplomacy receipt endpoints were not projected");
        if (receipt.sender == player)
        {
            const auto* sent = offers.FindRow(entry->id);
            check(!receipt.accept && !receipt.reject && sent && sent->action == Action::Sent && sent->program.empty()
                && !entry->data.ResolveBool("dip.enabled") && !offers.Preview(sent->id), "outbox exposed a command");
            continue;
        }
        const auto* agree = offers.FindRow(receipt.accept);
        const auto* decline = offers.FindRow(receipt.reject);
        check(receipt.recipient == player && agree && decline && agree->id != decline->id
            && agree->offer == receipt.id && decline->offer == receipt.id
            && agree->peer == receipt.sender && decline->peer == receipt.sender, "reply lost its frozen offer");
        const auto dialog = offers.Preview(receipt.accept);
        check(dialog && dialog->agree == agree->id && dialog->decline == decline->id && dialog->player == player
            && dialog->target == selected && dialog->canAgree == agree->enabled && dialog->canDecline == decline->enabled,
            "receipt choices were merged or rebound");
        check(entry->data.ResolveBool("dip.enabled") == (agree->enabled || decline->enabled), "timely refusal unreachable");
        if (receipt.war)
            check(entry->keySpace == apps::DiplomacyOffers::WhiteInbox && entry->id == receipt.id.value
                && agree->war == receipt.war && decline->war == receipt.war, "white peace replied to a different war");
        if (receipt.createdUnits < 0 || now < receipt.createdUnits || now - receipt.createdUnits > 96)
            check(!agree->enabled && !decline->enabled, "late or undated receipt can be answered");
        else
            check(decline->enabled, "timely addressed receipt cannot be refused");
    }
}

}
