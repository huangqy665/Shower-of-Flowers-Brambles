#pragma once

#include <algorithm>
#include <initializer_list>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "expedition_dialog.hpp"
#include "licence_orders.hpp"
#include "war_call_receipts.hpp"

namespace dillen::apps {

class ParameterReceipts
{
    using Entity = kernel::EntityId;
    using Session = host::StandaloneSession;
    using Front = PlayerFrontend;
    using Inspector = NativeWorldInspector;
public:
    enum class Source { Expedition, Licence, CallAlly };
    struct Row
    {
        Source source{};
        Entity id{}, sender{}, recipient{}, unit{};
        LicenceOrders::Terms terms{};
        std::string senderTag, recipientTag, status, label, title, body;
        bool incoming = false, canRespond = false, canAccept = false;
    };

    static std::vector<Row> Rows(const Front& front, const Session& session, Entity player)
    {
        std::vector<Row> result;
        if (!session.IsReady() || !player) return result;
        Inspector world(session);
        const auto describe = [&](Row& row, const char* label, const char* title) {
            row.senderTag = Tag(world,row.sender); row.recipientTag = Tag(world,row.recipient);
            row.incoming = row.recipient == player;
            row.label = Local(front,label); row.title = Local(front,title);
            return row.sender != row.recipient && (row.incoming || row.sender == player) && !row.senderTag.empty() && !row.recipientTag.empty();
        };
        for (const bool incoming : {false,true})
            for (const auto& offer : ExpeditionDialog::Receipts(session,player,incoming))
            {
                Row row;
                row.source = Source::Expedition; row.id = offer.id; row.sender = offer.lender; row.recipient = offer.host;
                row.unit = offer.unit; row.status = offer.status;
                if (!describe(row,"ICON_EXPEDITION","SENDEXPEDTITLE") || row.incoming != incoming) continue;
                row.body = ExpeditionText(front,world,row);
                if (incoming && row.status == "pending")
                {
                    row.canRespond = ExpeditionDialog::Test(session,"respond","trigger",player,{{"offer",row.id}});
                    row.canAccept = row.canRespond && ExpeditionDialog::Test(session,"respond","can_accept",player,{{"offer",row.id}});
                }
                result.push_back(std::move(row));
            }
        const auto appendCall = [&](const WarCallReceipts::Receipt& offer) {
            if (offer.status != "pending") return;
            Row row;
            row.source = Source::CallAlly; row.id = offer.id; row.sender = offer.sender; row.recipient = offer.recipient;
            row.status = offer.status;
            if (!describe(row,"CALLTITLE","CALLTITLE")) return;
            row.body = Format(front,"CALLREQDESC",{{"COUNTRY",Local(front,row.senderTag)},{"LIST",Local(front,Tag(world,offer.target))}});
            row.canRespond = row.incoming && offer.canRespond && (offer.canAccept || offer.canReject);
            row.canAccept = row.canRespond && offer.canAccept;
            result.push_back(std::move(row));
        };
        for (const auto& offer : WarCallReceipts::Inbox(session,player)) appendCall(offer);
        const auto& relations = session.Runtime().Query().Relations();
        for (const auto id : relations.Incoming(kernel::StableRelationTypeId("dillen.diplomacy.offer_sender"),player))
            if (const auto* edge = relations.Find(id))
                if (const auto offer = WarCallReceipts::Read(session,edge->source); offer && offer->sender == player) appendCall(*offer);
        const auto append = [&](const LicenceOrders::Receipt& offer, bool inbox) {
            Row row;
            row.source = Source::Licence; row.id = offer.id; row.sender = offer.buyer; row.recipient = offer.seller;
            row.terms = offer.terms; row.status = offer.status;
            if (!describe(row,"ICON_LICENCE","BUYLICENCETITLE")) return;
            const auto* design = session.StaticDefinitions().Find(row.terms.design);
            std::string unit;
            if (design && design->type == kernel::StableStaticDefinitionTypeId("dillen.unit.definition"))
                if (const auto key = design->fields.find("source_key"); key != design->fields.end()) unit = Local(front,String(&key->second));
            const auto cash = std::to_string(offer.feeMilli / 1000) + "." + std::to_string(1000 + offer.feeMilli % 1000).substr(1,row.incoming ? 2 : 1);
            row.body = row.incoming ? Format(front,"ASKBUYLICENCEREQDESC",{{"ACTOR",Local(front,row.senderTag)},{"TYPE",unit},
                {"NUM",std::to_string(row.terms.serial * row.terms.parallel)},{"CASH",cash}})
                : Format(front,"BUYLICENCENEWDESC",{{"RUNS",std::to_string(row.terms.parallel)},{"NUM",std::to_string(row.terms.serial)},{"TYPE",unit},{"PAY",cash}});
            if (inbox) LicenceOptions(session,row);
            result.push_back(std::move(row));
        };
        for (const auto& offer : LicenceOrders::Inbox(session,player)) append(offer,true);
        for (const auto id : session.Runtime().Query().Entities().FindByType(kernel::StableEntityTypeId("dillen.diplomacy.licence")))
            if (auto offer = LicenceOrders::Read(session,id); offer && (offer->buyer == player || (offer->seller == player && offer->status != "pending")))
                append(*offer,false);
        return result;
    }

    static bool Respond(Session& session, Entity player, const Row& shown, bool accept)
    {
        if (!session.IsReady() || !player || !shown.id || !shown.incoming || player != shown.recipient || shown.sender == player
            || shown.status != "pending" || !shown.canRespond || (accept && !shown.canAccept)) return false;
        Inspector world(session);
        if (shown.senderTag.empty() || shown.recipientTag.empty() || Tag(world,shown.sender) != shown.senderTag || Tag(world,player) != shown.recipientTag) return false;
        if (shown.source == Source::Expedition)
        {
            for (const auto& offer : ExpeditionDialog::Receipts(session,player,true))
                if (offer.id == shown.id && offer.lender == shown.sender && offer.host == player && offer.unit == shown.unit && offer.status == "pending")
                    return ExpeditionDialog::Reply(session,player,offer.id,accept);
            return false;
        }
        if (shown.source != Source::Licence) return false;
        for (const auto& offer : LicenceOrders::Inbox(session,player))
            if (offer.id == shown.id && offer.buyer == shown.sender && offer.seller == player && offer.terms.design == shown.terms.design
                && offer.terms.parallel == shown.terms.parallel && offer.terms.serial == shown.terms.serial && offer.terms.moneyMilli == shown.terms.moneyMilli)
            {
                Row current = shown; LicenceOptions(session,current);
                if (!current.canRespond || (accept && !current.canAccept)) return false;
                const auto answered = LicenceOrders::Answer(session,player,offer.id,accept);
                return answered && answered->id == shown.id && answered->buyer == shown.sender && answered->seller == player
                    && answered->status == (accept ? "accepted" : "rejected");
            }
        return false;
    }
private:
    static std::string String(const kernel::MechanismValue* value)
    { const auto* name = value ? std::get_if<std::string>(&value->data) : nullptr; return name ? *name : std::string{}; }
    static std::string Tag(const Inspector& world, Entity country)
    { return String(world.Field(country,"dillen.country.identity","source_tag")); }
    static std::string Local(const Front& front, const std::string& key)
    { if (key.empty() || !front.localize) return {}; const auto value = front.localize(key); return value == key ? std::string{} : value; }
    static std::string Format(const Front& front, const char* key, std::initializer_list<std::pair<std::string,std::string>> values)
    {
        const auto source = Local(front,key);
        std::string result;
        for (std::size_t pos = 0; pos < source.size();)
        {
            const auto begin = source.find('$',pos);
            if (begin == std::string::npos) { result.append(source,pos); break; }
            const auto end = source.find('$',begin+1);
            if (end == std::string::npos) return {};
            const auto token = source.substr(begin+1,end-begin-1);
            const auto value = std::find_if(values.begin(),values.end(),[&](const auto& item) { return item.first == token; });
            if (value == values.end() || value->second.empty()) return {};
            result.append(source,pos,begin-pos).append(value->second); pos = end+1;
        }
        return result;
    }
    static std::string ExpeditionText(const Front& front, const Inspector& world, const Row& row)
    {
        const auto recipient = Local(front,row.recipientTag), sender = Local(front,row.senderTag);
        const auto name = String(world.Member(world.Field(row.unit,"dillen.force.node","values"),"name"));
        if (row.status == "accepted" || row.status == "rejected")
            return Format(front,row.status == "accepted" ? (row.incoming ? "EXPOTHER_LOG" : "OUREXPACC_LOG") : "OUREXPDEC_LOG",
                {{"ACTOR",sender},{"RECIPIENT",recipient},{"RECPIENT",recipient},{"UNIT",name}});
        if (row.status != "pending") return Local(front,"SENDEXPEDDESC");
        const auto kind = [&](Entity unit) { return String(world.Field(unit,"dillen.force.node","kind")); };
        const auto category = kind(row.unit);
        const bool navy = category == "navy", air = category == "air";
        auto places = world.Related(row.unit,"dillen.force.location");
        const auto* place = places.size() == 1 ? world.Field(places.front(),"dillen.map.geography","source_id") : nullptr;
        const auto* province = place ? std::get_if<std::int64_t>(&place->data) : nullptr;
        std::vector<Entity> pending{row.unit}; std::set<Entity> units;
        while (!pending.empty())
        {
            const auto current = pending.back(); pending.pop_back();
            if (!units.insert(current).second) return {};
            for (const auto child : world.Related(current,"dillen.force.parent",true))
            {
                const auto type = kind(child);
                if (type == "regiment" || type == "wing" || type == "ship") continue;
                if (type != "division" && type != "corps" && type != "army" && type != "armygroup" && type != "air" && type != "navy") return {};
                pending.push_back(child);
            }
        }
        const auto body = Format(front,row.incoming ? "ASKEXPEDITIONREQDESC" : navy ? "EXPEDNEWDESC_NAVY" : air ? "EXPEDNEWDESC_AIR" : "EXPEDNEWDESC_ARMY",
            {{"ACTOR",sender},{"UNIT",name},{"NUM",std::to_string(units.size())},{"TYPE",Local(front,navy ? "EXP_SHIP" : air ? "EXP_SQUADRON" : "EXP_DIVISION")},
             {"PROV",province ? Local(front,"PROV"+std::to_string(*province)) : std::string{}}});
        if (row.incoming) return body;
        const auto head = Format(front,"SENDEXPEDNEWDESC",{{"RECIPIENT",recipient}});
        return head.empty() || body.empty() ? head : head+" "+body;
    }
    static void LicenceOptions(const Session& session, Row& row)
    {
        row.canAccept = row.canRespond = false;
        const auto program = kernel::StableContextProgramId("dillen.diplomacy.licence.reply::respond");
        const auto* compiled = session.Catalog().FindContextProgram(program);
        if (!compiled) return;
        runtime::SemanticEffectArguments args;
        args.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,kernel::StableEntityTypeId("dillen.country").value,row.recipient.value,{}};
        args.roles.emplace_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,kernel::StableEntityTypeId("dillen.diplomacy.licence").value,row.id.value}});
        const auto policy = LicenceCatalogue::Policy();
        if (session.Runtime().CheckContextProgram(program,args,policy).outcome != kernel::AlgorithmSemanticPredicateOutcome::Match) return;
        const auto component = kernel::StableComponentTypeId("dillen.diplomacy.licence_terms");
        const auto slot = session.Catalog().ResolveComponentFieldSlot(component,1,"status");
        if (!slot) return;
        const auto accept = kernel::StableContextEntryId(program,"accept"), reject = kernel::StableContextEntryId(program,"reject");
        for (const auto& entry : compiled->entries)
            if (entry.id == accept || entry.id == reject)
            {
                runtime::AlgorithmExecutionBudget budget(policy);
                const auto preview = runtime::LowerSemanticContextEffects(entry.transaction.effects,
                    {session.World(),session.Catalog(),budget,session.World().Tick(),args.subject,args.roles});
                if (!preview) continue;
                for (auto cmd = preview.commands.rbegin(); cmd != preview.commands.rend(); ++cmd)
                    if (const auto* write = std::get_if<kernel::ComponentSetFieldCommand>(&cmd->payload);
                        write && write->owner == row.id && write->component == component && write->field == *slot)
                    {
                        const auto status = String(&write->value.Read());
                        if (entry.id == accept) row.canAccept = status == "accepted";
                        else row.canRespond = status == "rejected";
                        break;
                    }
            }
    }
};

}
