#pragma once

#include "licence_orders.hpp"

namespace dillen::apps {

inline void CheckLicenceSettlement(PlayerFrontend& ui, host::StandaloneSession& session,
    kernel::EntityId buyer, kernel::EntityId seller, bool accept)
{
    using Value = kernel::MechanismValue;
    using Entity = kernel::EntityId;
    const auto require = [](bool ok, const char* reason) { if (!ok) throw std::runtime_error(std::string("licence: ") + reason); };
    const auto member = [](const Value* value, const std::string& key) -> const Value* {
        const auto* object = value ? std::get_if<Value::Object>(&value->data) : nullptr;
        if (!object) return nullptr;
        const auto found = object->find(key);
        return found != object->end() ? &found->second : nullptr;
    };
    const auto numeric = [](const Value* value) -> std::optional<std::int64_t> {
        if (const auto* amount = value ? std::get_if<double>(&value->data) : nullptr) return LicenceCatalogue::Milli(*amount);
        return {};
    };
    const auto field = [&](const auto& view, Entity owner, const char* component, const char* name) {
        return LicenceCatalogue::Field(session,*view,owner,component,name);
    };
    const auto amount = [&](const auto& view, Entity country, const char* key) {
        return numeric(member(field(view,country,"dillen.country.stockpiles","amounts"),key));
    };
    const auto queue = [&](const auto& view, Entity country) -> const Value::List& {
        const auto* state = field(view,country,"dillen.country.projects","production");
        const auto* list = state ? std::get_if<Value::List>(&state->data) : nullptr;
        require(list != nullptr,"missing production queue");
        return *list;
    };
    const auto before = session.Runtime().AcquireQuerySnapshot();
    require(LicenceOrders::CanOpen(session,buyer,seller),"needs an eligible peacetime pair");
    LicenceCatalogue types;
    types.Refresh(ui,session,buyer,seller);
    const auto chosen = std::find_if(types.rows.begin(),types.rows.end(),[&](const auto& row) {
        return row.manpower && *row.manpower > 0 && types.men && *row.manpower <= *types.men / 4 && !row.model.empty();
    });
    require(chosen != types.rows.end() && types.cash && *types.cash >= 4,"no affordable real 2-by-2 design at this bookmark");
    const auto price = std::min<std::int64_t>(1000,*types.cash / 4);
    const auto ticket = LicenceOrders::Send(ui,session,buyer,seller,{chosen->id,2,2,price});
    require(ticket.has_value(),"native atomic request was not posted");
    const auto pending = session.Runtime().AcquireQuerySnapshot();
    require(queue(pending,buyer) == queue(before,buyer) && queue(pending,seller) == queue(before,seller)
        && amount(before,buyer,"money") == amount(pending,buyer,"money") && amount(before,buyer,"manpower") == amount(pending,buyer,"manpower"),
        "request paid a fee or queued construction before a reply");
    const auto sent = LicenceOrders::Read(session,*ticket);
    require(sent && sent->buyer == buyer && sent->seller == seller && sent->status == "pending" && sent->terms.design == chosen->id
        && sent->terms.serial == 2 && sent->terms.parallel == 2 && sent->feeMilli == price * 4,"wrong persisted licence terms");
    require(!LicenceOrders::Answer(session,buyer,*ticket,true) && session.Runtime().AcquireQuerySnapshot() == pending,
        "buyer was allowed to answer its own request");
    const auto result = LicenceOrders::Answer(session,seller,*ticket,accept);
    require(result && result->status == (accept ? "accepted" : "rejected"),"wrong terminal status");
    const auto after = session.Runtime().AcquireQuerySnapshot();
    require(!LicenceOrders::Answer(session,seller,*ticket,accept) && session.Runtime().AcquireQuerySnapshot() == after,"replayed a settled licence");
    require(queue(after,seller) == queue(before,seller),"wrote construction into the seller's queue");
    if (!accept)
    {
        require(queue(after,buyer) == queue(before,buyer) && amount(after,buyer,"money") == amount(before,buyer,"money")
            && amount(after,seller,"money") == amount(before,seller,"money") && amount(after,buyer,"manpower") == amount(before,buyer,"manpower"),
            "rejection changed money, men or buyer construction");
        return;
    }
    const auto& lines = queue(after,buyer);
    const auto& previous = queue(before,buyer);
    require(lines.size() == previous.size() + 2 && std::equal(previous.begin(),previous.end(),lines.begin()),"parallel orders not appended as two separate lines");
    std::set<std::int64_t> ids;
    const auto* definition = session.StaticDefinitions().Find(chosen->id);
    const auto& branch = std::get<std::string>(definition->fields.at("type").data);
    const auto* sellerLevels = field(after,seller,"dillen.country.projects","levels");
    const auto* buyerLevels = field(before,buyer,"dillen.country.projects","levels");
    const auto* currentBuyerLevels = field(after,buyer,"dillen.country.projects","levels");
    require(buyerLevels && currentBuyerLevels && *buyerLevels == *currentBuyerLevels,"licence unlocked technology for the buyer");
    for (std::size_t index = previous.size(); index < lines.size(); ++index)
    {
        const auto& line = lines[index];
        const auto match = [&](const char* key, const Value& expected) { const auto* actual = member(&line,key); return actual && *actual == expected; };
        const auto* partList = member(&line,"parts");
        const auto* parts = partList ? std::get_if<Value::List>(&partList->data) : nullptr;
        const auto* lineId = member(&line,"id");
        require(lineId && std::holds_alternative<std::int64_t>(lineId->data) && ids.insert(std::get<std::int64_t>(lineId->data)).second
            && match("kind",Value("military")) && match("key",Value(chosen->key)) && match("state",Value("queued"))
            && match("remaining",Value(std::int64_t{2})) && match("reserve",Value(branch == "land"))
            && parts && parts->size() == 1,"line lacks native type, reserve, ID or serial");
        const auto* part = &parts->front();
        const auto* model = member(part,"definition");
        const auto* ref = model ? std::get_if<kernel::MechanismReference>(&model->data) : nullptr;
        require(ref && session.StaticDefinitions().Resolve(*ref) == definition,"part points to a different unit definition");
        const auto* levels = member(part,"component_levels");
        require(levels && std::holds_alternative<Value::Object>(levels->data),"missing paid seller design");
        for (const auto& tech : session.StaticDefinitions().All())
            if (tech.type == kernel::StableStaticDefinitionTypeId("dillen.technology.definition") && tech.fields.count(chosen->key))
            {
                const auto& key = std::get<std::string>(tech.fields.at("source_key").data);
                require(member(levels,key) && member(sellerLevels,key) && *member(levels,key) == *member(sellerLevels,key),"part does not carry the seller's component level");
            }
    }
    const auto beforeMen = amount(before,buyer,"manpower"), afterMen = amount(after,buyer,"manpower");
    require(beforeMen && afterMen && *beforeMen - *afterMen == *chosen->manpower * 4,"buyer did not pay the real four-unit manpower");
    const auto priorCash = amount(before,buyer,"money"), finalCash = amount(after,buyer,"money");
    const auto sellerCash = amount(before,seller,"money"), paid = amount(after,seller,"money");
    require(priorCash && finalCash && sellerCash && paid && result->debtMilli >= 0
        && *priorCash - *finalCash == 4 * price - result->debtMilli && *paid - *sellerCash == *priorCash - *finalCash,"licence fee not accounted for");
}

}
