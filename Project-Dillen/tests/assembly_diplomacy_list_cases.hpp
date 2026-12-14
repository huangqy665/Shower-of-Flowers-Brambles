#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "gui_list_publisher.hpp"
#include "gui_query_publisher.hpp"
#include "standalone_session.hpp"

namespace dillen::tests::assembly_diplomacy_list {

namespace gui = presentation::gui;
using Asset = presentation_contract::PresentationAsset;
using Value = kernel::MechanismValue;
using List = Value::List;
using Object = Value::Object;

inline bool Fail(std::string& message, const std::string& detail)
{
    message = "diplomacy lists: " + detail;
    return false;
}

inline bool FieldIs(const gui::GuiListItem& row, const char* key, const gui::GuiDataValue& expected)
{
    const auto* field = row.Find(key);
    return field && *field == expected;
}

inline bool CheckTrees(const adapter::GuiListPublisher& lists, std::string& message)
{
    gui::GuiDataRegistry data;
    gui::GuiListModel parents, collapsed;
    const char* modes[] = {"send", "return", "reclaim"};
    std::uint64_t base = 0;
    for (const auto* mode : modes)
    {
        base += 100;
        gui::GuiListModel units;
        const auto add = [&](unsigned id, const char* key, unsigned parent) {
            gui::GuiListItem row{base + id, {}, {}};
            if (key) row.fields["exp.key"] = std::string(key);
            units.items.push_back(std::move(row));
            if (parent) parents.items.push_back({base + id, {}, {{"exp.parent", std::to_string(base + parent)}}});
        };
        add(4, "Unit 10", 50);
        add(5, "Unit 02", 50);
        add(29, "Unit 2", 50);
        add(1, nullptr, 50);
        add(50, "HQ", 0);
        add(8, "Unit 1", 19);
        add(19, "Unit 2", 50);
        data.SetList(std::string("diplomacy.expedition.") + mode, std::move(units));
        collapsed.items.push_back({base + 19, {}, {}});
    }
    data.SetList("diplomacy.expedition.parents", std::move(parents));
    for (const bool folded : {false, true})
    {
        data.SetList("diplomacy.expedition.collapsed", folded ? collapsed : gui::GuiListModel{});
        if (!lists.Publish(data, message)) return false;
        base = 0;
        for (const auto* mode : modes)
        {
            base += 100;
            const auto view = std::string("diplomacy.expedition.") + mode + ".tree";
            const auto* rows = data.FindList(view);
            const std::vector<unsigned> expected = folded ? std::vector<unsigned>{50, 19, 29, 5, 4, 1}
                                                         : std::vector<unsigned>{50, 19, 8, 29, 5, 4, 1};
            if (!rows || rows->size() != expected.size()) return Fail(message, view + ": wrong tree membership");
            for (std::size_t index = 0; index < expected.size(); ++index)
            {
                const auto id = expected[index];
                const auto& row = rows->items[index];
                if (row.id != base + id || !FieldIs(row, "depth", std::int64_t{id == 50 ? 0 : id == 8 ? 2 : 1}))
                    return Fail(message, view + ": expected ID " + std::to_string(base + id)
                        + " at " + std::to_string(index) + ", got " + std::to_string(row.id));
            }
        }
    }
    return true;
}

inline void AddTypedFeed(Asset& feeds, const char* list, const char* input, const char* rowKey)
{
    kernel::QueryBindingDefinition query;
    query.subject = kernel::QuerySubjectKind::World;
    query.terminal = kernel::QueryTerminalKind::Expression;
    query.cardinality = kernel::QueryCardinality::ExactlyOne;
    kernel::MechanismFieldSchema parameter;
    parameter.name = input;
    parameter.kind = kernel::MechanismValueKind::List;
    parameter.required = true;
    query.inputs.push_back(std::move(parameter));
    query.expression.emplace();
    query.expression->root = 0;
    auto& echo = query.expression->nodes.emplace_back();
    echo.kind = kernel::AlgorithmSemanticExpressionKind::InputParameter;
    echo.fieldName = input;
    feeds.queries.push_back({list, {}, std::move(query)});
    feeds.content.push_back({"projection", {}, true, {
        {"query", list, false, {}, {}}, {"rows", "list", false, {}, {}}, {"row_key", rowKey, false, {}, {}}}, {}});
}

inline bool CheckOutgoingCallView(const adapter::GuiListPublisher& lists, std::string& message)
{
    gui::GuiDataRegistry data;
    gui::GuiListModel calls;
    const auto add = [&](std::uint64_t id, const char* edge) {
        calls.items.push_back({id, {}, {{"dip.rank", std::int64_t{37}}, {"dip.receipt.group", std::int64_t{3}},
            {"dip.receipt.time_order", std::int64_t{0}}, {"dip.receipt.edge_order", std::string(edge)}}});
    };
    add(21, "100"); add(43, "10"); add(62, "2");
    data.SetList("diplomacy.actions", std::move(calls));
    if (!lists.Publish(data, message)) return false;
    const auto* rows = data.FindList("diploaction_list");
    if (!rows || rows->size() != 3 || rows->items[0].id != 62 || rows->items[1].id != 43 || rows->items[2].id != 21)
        return Fail(message, "outgoing call view did not follow sender-edge order 2,10,100");
    return true;
}

inline bool CheckMenu(const host::StandaloneSession& session, const Asset& menu,
    const adapter::GuiListPublisher& lists, std::string& message)
{
    Asset feeds;
    feeds.canonicalName = "dillen.test.diplomacy.list_inputs";
    feeds.kind = "gui_query_binding";
    AddTypedFeed(feeds, "diplomacy.receipts.alliance", "fixture_alliance", "receipt");
    AddTypedFeed(feeds, "diplomacy.receipts.trade", "fixture_trade", "receipt");
    AddTypedFeed(feeds, "diplomacy.receipts.expedition", "fixture_expeditions", "dip.receipt.id");
    AddTypedFeed(feeds, "diplomacy.receipts.call_ally", "fixture_calls", "dip.receipt.id");
    AddTypedFeed(feeds, "diplomacy.receipts.licence", "fixture_licences", "receipt");
    AddTypedFeed(feeds, "diplomacy.white_peace.proposals", "fixture_wars", "war");
    AddTypedFeed(feeds, "diplomacy.trade.cancellable", "fixture_routes", "offer");
    adapter::GuiQueryPublisher queries;
    if (!queries.Bind({menu, feeds}, session.Catalog(), message)) return false;
    gui::GuiDataRegistry data;
    for (const auto& node : menu.content)
        if (node.key == "input")
            for (const auto& child : node.children)
                if (child.key == "list") data.SetList(child.value, {});

    const auto& world = session.Runtime().Query();
    const auto countryType = kernel::StableEntityTypeId("dillen.country");
    const auto country = [&](const char* tag) {
        const auto definition = kernel::StableEntityDefinitionId(countryType, std::string("dillen.country.") + tag);
        const auto& matches = world.Entities().FindByDefinition(definition);
        return matches.size() == 1 ? matches.front() : kernel::EntityId{};
    };
    const auto actor = country("GER"), peer = country("FRA"), other = country("ENG");
    if (!actor || !peer || !other) return Fail(message, "missing unique GER/FRA/ENG fixture countries");
    const auto entity = [](const char* type, std::uint64_t id) {
        return Value(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity, kernel::StableEntityTypeId(type).value, id});
    };
    const auto receipt = [&](const char* kind, std::uint64_t id, kernel::EntityId sender, kernel::EntityId receiver,
                             std::int64_t created) {
        const auto offer = entity("dillen.diplomacy.offer", id);
        return Value(Object{{"receipt", offer}, {"dip.receipt.id", offer}, {"dip.receipt.kind", Value(kind)},
            {"dip.receipt.sender", entity("dillen.country", sender.value)}, {"dip.receipt.receiver", entity("dillen.country", receiver.value)},
            {"dip.receipt.created_units", Value(created)}, {"dip.receipt.answered_units", Value(std::int64_t{-1})},
            {"dip.receipt.status", Value("pending")}, {"dip.can_respond", Value(receiver == actor)}, {"dip.can_accept", Value(false)}});
    };
    const auto expedition = [&](std::uint64_t id, bool incoming, std::int64_t created, const char* status = "pending") {
        return Value(Object{{"dip.receipt.id", entity("dillen.diplomacy.expedition_offer", id)},
            {"sender", entity("dillen.country", incoming ? peer.value : actor.value)},
            {"recipient", entity("dillen.country", incoming ? actor.value : peer.value)},
            {"unit", entity("dillen.force.node", 1000 + id)}, {"dip.receipt.created_units", Value(created)},
            {"dip.receipt.status", Value(status)}, {"exp.description_key", Value("SENDEXPEDDESC")},
            {"dip.receipt.sender_tag", Value(incoming ? "FRA" : "GER")}, {"dip.receipt.receiver_tag", Value(incoming ? "GER" : "FRA")},
            {"dip.can_respond", Value(incoming)}, {"dip.can_accept", Value(incoming)}});
    };
    const auto call = [&](std::uint64_t id, std::int64_t created) {
        return Value(Object{{"dip.receipt.id", entity("dillen.diplomacy.offer", id)}, {"dip.receipt.status", Value("pending")},
            {"dip.receipt.sender", entity("dillen.country", peer.value)}, {"dip.receipt.receiver", entity("dillen.country", actor.value)},
            {"dip.receipt.created_units", Value(created)}, {"dip.can_respond", Value(true)}, {"war", entity("dillen.war", 508)},
            {"target", entity("dillen.country", other.value)}, {"dialog_until", Value(created + 96)}, {"automatic", Value(false)}, {"value", Value(true)}});
    };
    const auto licence = [&](std::uint64_t id, bool incoming, std::int64_t created) {
        const auto design = Value(kernel::MechanismReference{kernel::MechanismReferenceKind::StaticDefinition,
            kernel::StableStaticDefinitionTypeId("dillen.unit.definition").value, 101});
        return Value(Object{{"receipt", entity("dillen.diplomacy.licence", id)}, {"design", design},
            {"buyer", entity("dillen.country", incoming ? peer.value : actor.value)}, {"seller", entity("dillen.country", incoming ? actor.value : peer.value)},
            {"dip.receipt.sender_tag", Value(incoming ? "FRA" : "GER")}, {"dip.receipt.receiver_tag", Value(incoming ? "GER" : "FRA")},
            {"licence.serial", Value(std::int64_t{1})}, {"licence.parallel", Value(std::int64_t{1})}, {"licence.money_milli", Value(std::int64_t{1000})},
            {"licence.created_units", Value(created)}, {"licence.status", Value("pending")}, {"licence.description_key", Value("BUYLICENCETITLE")},
            {"licence.can_reject", Value(incoming)}});
    };
    constexpr std::uint64_t large = 9007199254740992ULL;
    const auto incoming = receipt("trade", large, peer, actor, 10), waiting = receipt("trade", 7, actor, peer, 900);
    const auto alliance = receipt("alliance", large + 1, peer, actor, 500), unrelated = receipt("alliance", 77, other, actor, 300);
    Object inputs{{"fixture_alliance", Value(List{alliance, unrelated})}, {"fixture_trade", Value(List{incoming, waiting})},
        {"fixture_expeditions", Value(List{expedition(3, true, 999), expedition(491, false, 2), expedition(711, false, 25),
            expedition(6, true, 500, "accepted"), expedition(410, false, 25)})},
        {"fixture_calls", Value(List{call(71, 3), call(91, 40)})},
        {"fixture_licences", Value(List{licence(24, false, 50), licence(82, true, 90), licence(52, true, 10)})},
        {"fixture_wars", Value(List{Value(Object{{"war", entity("dillen.war", 508)}, {"dip.enabled", Value(true)}})})},
        {"fixture_routes", Value(List{Value(Object{{"offer", entity("dillen.diplomacy.offer", 509)}, {"dip.enabled", Value(true)}})})}};
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 50000000;
    std::map<std::string, runtime::QuerySubject> subjects{{"player", {kernel::QuerySubjectKind::Entity, actor.value}},
        {"selected", {kernel::QuerySubjectKind::Entity, peer.value}}};
    struct Expected { std::uint64_t id; const char* source; std::int64_t rank; bool enabled; };
    const char* exp = "diplomacy.receipts.expedition";
    const char* calls = "diplomacy.receipts.call_ally";
    const char* licences = "diplomacy.receipts.licence";
    const char* trade = "diplomacy.receipts.trade";
    const char* pact = "diplomacy.receipts.alliance";
    std::map<std::string, std::uint64_t> stableMenuIds;
    const auto check = [&](const char* label, bool shareVisible, bool shareEnabled, bool stopVisible, bool stopEnabled, bool selected) {
        const auto fail = [&](const std::string& detail) { return Fail(message, std::string(label) + ": " + detail); };
        data.Set("selected.available", selected);
        data.Set("diplomacy.sharing.menu.share_visible", shareVisible);
        data.Set("diplomacy.sharing.menu.share_enabled", shareEnabled);
        data.Set("diplomacy.sharing.menu.stop_visible", stopVisible);
        data.Set("diplomacy.sharing.menu.stop_enabled", stopEnabled);
        queries.Publish(world, session.Catalog(), subjects, data, policy, inputs);
        for (const auto* key : {"diplomacy.menu.choices", "diplomacy.menu.ordinary", "diplomacy.actions"})
        {
            const auto result = queries.Results().find(key);
            if (result == queries.Results().end()) return fail(std::string("missing Query ") + key);
            if (!result->second && (selected || result->second.status != runtime::QueryEvaluationStatus::Empty))
                return fail(std::string(key) + ": " + result->second.message);
        }
        if (!lists.Publish(data, message)) return false;
        const auto* rows = data.FindList("diploaction_list");
        if (!rows) return fail("no diploaction_list");
        std::vector<Expected> expected;
        if (selected) expected = {{508, "diplomacy.white_peace.proposals", 9, true}, {509, "diplomacy.trade.cancellable", 32, true},
            {410, exp, 37, false}, {711, exp, 37, false}, {491, exp, 37, false}, {3, exp, 37, true},
            {91, calls, 37, true}, {71, calls, 37, true}, {52, licences, 37, true}, {82, licences, 37, true}, {24, licences, 37, false}};
        expected.push_back({7, trade, 38, false});
        if (!selected) expected.push_back({77, pact, 38, true});
        expected.push_back({large, trade, 38, true});
        expected.push_back({large + 1, pact, 38, true});
        std::size_t matched = 0;
        unsigned shareCount = 0, stopCount = 0;
        std::int64_t lastRank = 0;
        for (const auto& row : rows->items)
        {
            const auto* rank = std::get_if<std::int64_t>(row.Find("dip.rank"));
            const auto* kind = std::get_if<std::string>(row.Find("dip.kind"));
            if (!row.id || !kind || !rank || *rank < lastRank) return fail("missing identity, kind or ordered rank at " + std::to_string(row.id));
            lastRank = *rank;
            if (FieldIs(row, "dip.source_list", std::string("diplomacy.menu.choices")))
            {
                if (!selected) return fail("direct menu row with no selected country");
                const auto known = stableMenuIds.emplace(*kind, row.id);
                if (known.first->second != row.id) return fail(*kind + ": row ID changed on republish");
                if (*kind != "share_technology" && *kind != "stop_sharing") continue;
                const bool share = *kind == "share_technology";
                ++(share ? shareCount : stopCount);
                if (*rank != (share ? 7 : 8) || !FieldIs(row, "dip.source_id", *rank)
                    || !FieldIs(row, "dip.enabled", share ? shareEnabled : stopEnabled))
                    return fail(*kind + ": wrong rank or enabled flag");
                continue;
            }
            if (matched == expected.size()) return fail("unexpected row " + std::to_string(row.id));
            const auto& wanted = expected[matched++];
            if (row.id != wanted.id || *rank != wanted.rank || !FieldIs(row, "dip.source_list", std::string(wanted.source))
                || !FieldIs(row, "dip.source_id", std::to_string(wanted.id)) || !FieldIs(row, "dip.enabled", wanted.enabled))
                return fail("expected " + std::string(wanted.source) + "/" + std::to_string(wanted.id) + ", got " + std::to_string(row.id));
            if (row.id == 7 && !FieldIs(row, "dip.description_key", std::string("TS_WAITING"))) return fail("outgoing receipt is not waiting");
            if (row.id == large && !FieldIs(row, "dip.can_accept", false)) return fail("reject-only inbox incorrectly permits accept");
        }
        if (matched != expected.size() || shareCount != static_cast<unsigned>(shareVisible) || stopCount != static_cast<unsigned>(stopVisible))
            return fail("missing receipt or wrong visible sharing rows");
        return true;
    };
    if (!check("share visible but disabled", true, false, false, true, true)) return false;
    inputs["fixture_alliance"] = Value(List{unrelated, alliance});
    inputs["fixture_trade"] = Value(List{waiting, incoming});
    if (!check("stop visible but disabled", false, true, true, false, true)
        || !check("enabled sharing rows", true, true, true, true, true)) return false;
    subjects.erase("selected");
    inputs["fixture_wars"] = Value(List{});
    inputs["fixture_routes"] = Value(List{});
    return check("no target retains ordinary receipts", false, false, false, false, false);
}

}

namespace dillen::tests {

inline bool CheckDiplomacyListCases(const host::StandaloneSession& session, std::string& message)
{
    using namespace assembly_diplomacy_list;
    const Asset* menus = nullptr;
    const Asset* views = nullptr;
    for (const auto& asset : session.PresentationAssets())
    {
        if (asset.canonicalName == "dillen.assembly.diplomacy.menu") menus = &asset;
        if (asset.canonicalName == "dillen.assembly.diplomacy.lists") views = &asset;
    }
    if (!menus || !views) return Fail(message, "missing frozen diplomacy menu or list asset");
    adapter::GuiListPublisher lists;
    return lists.Bind({*views}, message) && CheckTrees(lists, message)
        && CheckOutgoingCallView(lists, message) && CheckMenu(session, *menus, lists, message);
}

}
