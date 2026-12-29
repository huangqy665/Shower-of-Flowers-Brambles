#pragma once

#include <algorithm>
#include <cstdint>
#include <exception>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "assembly_diplomacy_acceptance.hpp"

namespace dillen::tests::assembly_faction {

using assembly_diplomacy::Countries;
using assembly_diplomacy::Entity;
using assembly_diplomacy::Require;
using assembly_diplomacy::Save;
using assembly_diplomacy::Scenario;
using assembly_diplomacy::Value;
using Command = kernel::WorldCommand;
using Integer = std::int64_t;
using Object = Value::Object;
using Setup = kernel::WorldTransaction;

struct Cases
{
    const Scenario& state;
    const Entity leader = state.countries.at("SOV");
    const Entity enemy = state.countries.at("GER");
    const Entity china = state.countries.at("CHI");
    const Entity patron = state.countries.at("USA");
    const Entity subject = state.countries.at("PHI");
    static constexpr auto camp = "dillen.country.in_faction";
    static constexpr auto bond = "dillen.diplomacy.overlord";
    static constexpr auto alliance = "dillen.diplomacy.alliance";
    static constexpr auto admitted = "dillen.diplomacy.admitted_country";
    static constexpr auto attacker = "dillen.war.attacker";
    static constexpr auto defender = "dillen.war.defender";
    static constexpr auto warState = "dillen.war.state";
    static constexpr auto country = "dillen.diplomacy.faction::country";
    static constexpr auto invite = "dillen.diplomacy.faction::invite_faction";
    static constexpr auto join = "dillen.diplomacy.faction::join_faction";
    static constexpr auto reply = "dillen.diplomacy.faction::respond";
    static constexpr auto facts = "dillen.diplomacy.war_actions::pair_facts";
    static constexpr auto trade = "dillen.diplomacy.trade_terms";
    const Entity bloc = state.Target(leader, camp);

    Object Read(Entity owner, const char* type, const char* key) const
    {
        return std::get<Object>(state.Field(owner, type, key).data);
    }

    Integer Seat(Entity member) const
    {
        return std::get<Integer>(state.Field(member, "dillen.diplomacy.faction_seat", "generation").data);
    }

    Value Hour() const
    {
        return state.Field(state.world, "dillen.world.clock", "origin_units");
    }

    void Commit(Setup& setup) const
    {
        const auto result = state.engine.ApplyImmediate(setup, state.engine.Query().Tick());
        Require(static_cast<bool>(result), "faction setup rejected at command " + std::to_string(result.commandIndex));
    }

    Entity WarFixture(bool limitedDefence) const
    {
        const auto first = limitedDefence ? enemy : leader, second = limitedDefence ? leader : enemy;
        const auto definition = kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.war"), "dillen.war.runtime");
        const auto ordinal = std::get<Integer>(state.Field(state.world, "dillen.world.instance_sequence", "next").data) + 1;
        const auto conflict = kernel::StableEntityId(definition, static_cast<std::uint64_t>(ordinal));
        Setup setup;
        state.TradeField(setup, state.world, "dillen.world.instance_sequence", "next", Value(ordinal));
        setup.commands.push_back(Command::InstantiateEntity(definition, static_cast<std::uint64_t>(ordinal)));
        state.TradeField(setup, conflict, warState, "values", Value(Object{
            {"attacker_leader", Value(state.Reference(first))}, {"defender_leader", Value(state.Reference(second))},
            {"limited", Value(limitedDefence)}, {"start_units", Hour()}}));
        setup.commands.push_back(Command::AddRelation(kernel::StableRelationTypeId(attacker), conflict, first));
        setup.commands.push_back(Command::AddRelation(kernel::StableRelationTypeId(defender), conflict, second));
        const auto* politics = "dillen.country.political_values";
        for (const auto applicant : {china, patron, subject})
            state.TradeField(setup, applicant, politics, "alignment", state.Field(leader, politics, "alignment"));
        if (limitedDefence)
            state.TradeField(setup, state.countries.at("JAP"), politics, "alignment", state.Field(leader, politics, "alignment"));
        Commit(setup);
        state.Predicate(country, "leads", leader, {}, true);
        state.Predicate(facts, "at_war", leader, {enemy}, true);
        return conflict;
    }

    double Standing(Entity entrant) const
    {
        const auto view = state.Standing(entrant, enemy);
        Require(view.count("value"), "missing entrant's opening relation with GER");
        return std::get<double>(view.at("value").data);
    }

    void Inherited(Entity letter, Entity entrant, Entity conflict, bool attacking, double before) const
    {
        Require(state.Target(entrant, camp) == bloc && state.Linked(letter, admitted, entrant)
            && Seat(entrant) > Seat(leader) && state.Linked(conflict, attacking ? attacker : defender, entrant)
            && !state.Linked(conflict, attacking ? defender : attacker, entrant), "wrong seat, receipt or war side");
        state.Predicate(country, "leads", entrant, {}, false);
        state.Predicate(facts, "at_war", entrant, {enemy}, true);
        const auto hit = Value((std::max)(-200.0, before - 100.0));
        const auto tag = std::get<std::string>(state.Field(entrant, "dillen.country.identity", "source_tag").data);
        const auto* record = "dillen.diplomacy.war_record";
        Require(state.Standing(entrant, enemy).at("value") == hit && state.Standing(enemy, entrant).at("value") == hit
            && Read(entrant, record, "last_war").at("GER") == Hour() && Read(enemy, record, "last_war").at(tag) == Hour(),
            "inherited war did not post one mirrored relation hit and both enemy dates");
    }

    void BrokenReceipt(Entity order, Entity letter) const
    {
        const auto saved = state.Checkpoint();
        const auto& edges = state.engine.Query().Relations().Outgoing(
            kernel::StableRelationTypeId("dillen.diplomacy.economic_route"), order);
        Require(edges.size() == 1, "expected one signed trade route");
        Setup broken;
        broken.commands.push_back(Command::RemoveRelation(edges.front()));
        Commit(broken);
        state.Predicate(facts, "pair_routes_known", china, {enemy}, false);
        state.Predicate(reply, "can_accept", china, {letter}, false);
        const auto before = state.Checkpoint();
        const auto program = kernel::StableContextProgramId(reply);
        const auto attempt = state.engine.ApplyContextProgram(program, kernel::StableContextEntryId(program, "accept"),
            state.Arguments(china, {letter}), state.engine.Query().Tick(), state.commandPolicy);
        Require(attempt.status == runtime::SemanticTransactionStatus::EffectsRejected
            && attempt.effects.message.find("required Trigger is not satisfied") != std::string::npos
            && state.Checkpoint() == before, "broken trade receipt allowed partial admission: " + attempt.effects.message);
        state.Reload(saved);
    }

    void ExitByEvent(Entity conflict, Entity civil) const
    {
        Require(Seat(china) > 0, "expected a runtime seat before the coup");
        auto args = state.Arguments(china, {state.world, leader});
        args.inputs.emplace("channel", Value("on_coup_success"));
        const auto action = kernel::StableContextProgramId("dillen.events.actions::country");
        const auto queued = state.engine.ApplyContextProgram(action, std::nullopt, args, state.engine.Query().Tick(), state.commandPolicy);
        Require(static_cast<bool>(queued), "coup on-action: " + queued.precondition.message + queued.effects.message);
        state.Reload(state.Checkpoint());
        const auto event = kernel::StableContextProgramId("dillen.events::5057");
        const auto* program = state.engine.Catalog().FindContextProgram(event);
        const auto calls = state.engine.PendingContextCalls();
        const auto matches = [&](const auto& call) {
            return call.program == event && call.arguments.subject && call.arguments.subject->id == china.value;
        };
        Require(program && program->entries.size() == 1 && std::count_if(calls.begin(), calls.end(), matches) == 1,
            "expected one real coup option for CHI");
        const auto call = std::find_if(calls.begin(), calls.end(), matches);
        const auto exit = state.engine.ApplyContextCall(call->sequence, program->entries.front().id, state.commandPolicy);
        Require(static_cast<bool>(exit), "coup exit: " + exit.precondition.message + exit.effects.message);
        state.Reload(state.Checkpoint());
        state.Predicate(country, "unaffiliated", china, {}, true);
        state.Predicate(facts, "at_war", china, {enemy}, false);
        state.Predicate(facts, "at_war", china, {state.countries.at("CHC")}, true);
        Require(Seat(china) == 0, "coup left a detached faction seat after reload");
        Require(!state.Linked(conflict, attacker, china) && state.Linked(conflict, attacker, leader)
            && state.Linked(civil, attacker, china) && state.Field(china, "dillen.country.government", "identifier")
                == state.Field(leader, "dillen.country.government", "identifier"), "exit affected the wrong war or lost FROM");
        std::cout << "ASSEMBLY_FACTION_EXIT event=5057 led=left other=kept detached_generation=" << Seat(china) << std::endl;
    }

    void Invitation(Entity civil) const
    {
        state.Prepare({"CHI"}, "GER", 0.0);
        Setup inventory;
        state.PrepareTradeStocks(inventory, enemy, china);
        Commit(inventory);
        const auto fleet = [&] {
            return std::get<Integer>(state.Field(china, "dillen.country.production", "convoys").data);
        };
        const auto spare = fleet();
        state.Apply("dillen.diplomacy.economic::begin_trade", china, {enemy});
        const auto order = state.Receipt(china, enemy, "trade", "draft");
        state.Apply("dillen.diplomacy.economic::edit_trade", china, {order}, "metal_buy_10");
        state.Apply("dillen.diplomacy.economic::propose_trade", china, {enemy, order});
        state.Reply(china, enemy, order, "dillen.diplomacy.economic::respond_trade", true);
        const auto route = state.Target(order, "dillen.diplomacy.economic_route");
        const auto convoy = Read(route, trade, "convoy"), ledger = Read(route, trade, "ledger");
        Require(state.Field(route, trade, "active") == Value(true) && convoy.at("owner") == Value(state.Reference(china))
            && fleet() < spare && fleet() + std::get<Integer>(convoy.at("ships").data) == spare,
            "expected an active sea contract before admission");
        state.Apply("dillen.diplomacy.faction::start_influence", enemy, {china, state.Target(enemy, camp)});
        const auto* modifier = "dillen.diplomacy.faction_modifier";
        const auto pact = state.Target(china, modifier);
        const auto* pactState = "dillen.diplomacy.faction_pact_state";
        Require(state.Target(pact, "dillen.diplomacy.faction_pact_actor") == enemy
            && state.Field(pact, pactState, "ended_units") == Value(Integer{-1}), "missing German influence");
        const auto conflict = WarFixture(false);
        const auto before = Standing(china);
        state.Apply(invite, leader, {china, bloc});
        const auto letter = state.Receipt(leader, china, "invite_faction", "pending");
        Require(state.Target(letter, "dillen.diplomacy.offered_faction") == bloc && !state.Linked(china, camp, bloc),
            "invitation did not freeze the faction");
        BrokenReceipt(order, letter);
        state.Predicate(facts, "pair_routes_known", china, {enemy}, true);
        state.Predicate("dillen.diplomacy.faction::pair_war_set", "inheritance_known", china, {enemy}, true);
        state.Reply(leader, china, letter, reply, true);
        state.Reload(state.Checkpoint());
        Inherited(letter, china, conflict, true, before);
        state.Pair(china, state.countries.at("CDB"), alliance, true, true);
        Require(state.Field(route, trade, "active") == Value(false) && state.Field(route, trade, "last_result") == Value("pair_war")
            && Read(route, trade, "convoy").empty() && Read(route, trade, "ledger") == ledger && fleet() == spare
            && !state.Linked(china, modifier, pact) && state.Field(pact, pactState, "ended_units") == Hour(),
            "enemy trade, ships, ledger or influence not settled at war entry");
        std::cout << "ASSEMBLY_FACTION_INVITE trade=closed ships=returned influence=ended broken_receipt=blocked" << std::endl;
        ExitByEvent(conflict, civil);
    }

    void DependencyOrder() const
    {
        const auto japan = state.countries.at("JAP"), siam = state.countries.at("SIA");
        const auto axis = state.Target(enemy, camp);
        const auto* politics = "dillen.country.political_values";
        const auto* release = "dillen.assembly.sovereignty::release";
        state.Prepare({"JAP"}, "SOV", 0.0);
        Setup alignment;
        state.TradeField(alignment, japan, politics, "alignment", state.Field(enemy, politics, "alignment"));
        Commit(alignment);
        state.Apply(invite, enemy, {japan, axis});
        state.Reply(enemy, japan, state.Receipt(enemy, japan, "invite_faction", "pending"), reply, true);
        const auto conflict = WarFixture(false);
        Require(state.Target(japan, camp) == axis && !state.Linked(conflict, defender, japan)
            && !state.Linked(siam, camp, axis), "expected JAP in GER's faction but not its war, SIA outside");
        state.Predicate(country, "leads", enemy, {}, true);
        state.Predicate(facts, "at_war", japan, {leader}, false);
        const auto before = state.Standing(siam, leader), reverse = state.Standing(leader, siam);
        const auto hit = Value((std::max)(-200.0, std::get<double>(before.at("value").data) - 100.0));
        const auto prepared = state.Checkpoint();
        const auto* window = "dillen.diplomacy.dispatch_window";
        Setup missing;
        for (const auto& [entity, record] : state.engine.Query().Entities().All())
        {
            if (record.type != kernel::StableEntityTypeId("dillen.diplomacy.dispatch_pair")
                || state.Field(entity, window, "sender") != Value(state.Reference(siam))
                || state.Field(entity, window, "receiver") != Value(state.Reference(leader))) continue;
            auto incomplete = before;
            incomplete.erase("value");
            state.TradeField(missing, entity, window, "standing", Value(std::move(incomplete)));
        }
        Require(missing.commands.size() == 1, "expected exactly one SIA to SOV standing");
        Commit(missing);
        state.Predicate(release, "make_safe", japan, {siam}, false);
        state.Predicate(release, "bond_safe", japan, {siam}, true);
        state.Reload(prepared);

        const auto verify = [&](bool patronJoined, bool subjectJoined) {
            state.Reload(state.Checkpoint());
            const auto terms = std::get<Object>(Read(siam, politics, "values").at("puppet_terms").data);
            Require(state.Target(siam, bond) == japan && state.Target(siam, camp) == axis && Seat(siam) > Seat(japan)
                && terms.at("overlord") == Value(state.Reference(japan)) && terms.at("start_units") == Hour()
                && state.Standing(japan, siam).at("value") == Value(200.0)
                && state.Standing(siam, japan).at("value") == Value(200.0), "wrong Siamese bond, seat or terms");
            Require(state.Linked(conflict, defender, japan) == patronJoined
                && state.Linked(conflict, defender, siam) == subjectJoined && !state.Linked(conflict, attacker, siam),
                "Make/Tie swept the wrong side or ignored the time of the bond");
            state.Predicate(facts, "at_war", siam, {leader}, subjectJoined);
            Require(state.Standing(siam, leader).at("value") == (subjectJoined ? hit : before.at("value"))
                && state.Standing(leader, siam).at("value") == (subjectJoined ? hit : reverse.at("value")),
                "unexpected SIA/SOV relation hit after entry");
        };
        state.Predicate(release, "make_safe", japan, {siam}, true);
        state.Apply("dillen.events::2702", japan, {siam, japan, state.world}, "$index:0");
        verify(false, true);
        state.Pair(siam, japan, alliance, true, true);

        const auto* capital = "dillen.country.capital_region";
        const auto* control = "dillen.country.controls_region";
        for (const bool participating : {false, true})
        {
            state.Reload(prepared);
            if (participating) state.Apply("dillen.war.commands::join_defender", conflict, {japan});
            const auto home = state.Target(siam, capital);
            state.Apply("dillen.country.seats::move", siam, {state.Target(japan, capital)});
            Setup transfer;
            state.TradeField(transfer, siam, "dillen.country.lifecycle", "government_in_exile", Value(true));
            const auto& relations = state.engine.Query().Relations();
            const auto type = kernel::StableRelationTypeId(control);
            const auto& holders = relations.Incoming(type, home);
            Require(holders.size() == 1 && state.Linked(siam, control, home), "expected Siamese capital control");
            transfer.commands.push_back(Command::RemoveRelation(holders.front()));
            transfer.commands.push_back(Command::AddRelation(type, japan, home));
            Commit(transfer);
            state.Apply("dillen.assembly.sovereignty::liberate", japan, {siam});
            verify(participating, participating);
            Require(state.Linked(siam, control, home) && state.Target(siam, "dillen.country.acting_capital") == home
                && state.Field(siam, "dillen.country.lifecycle", "government_in_exile") == Value(false),
                "liberation failed to restore Siamese government and capital");
        }
        std::cout << "ASSEMBLY_FACTION_DEPENDENCY event=2702 make=joined tie_neutral=skipped tie_participant=joined missing=blocked" << std::endl;
    }

    void TreatyFixture(Setup& setup, Entity sender, Entity other) const
    {
        const auto* guarantees = "dillen.diplomacy.guarantee_book";
        for (const auto* relation : {"dillen.diplomacy.military_access", "dillen.diplomacy.debt_permission",
                 "dillen.diplomacy.guarantee"})
            if (!state.Linked(sender, relation, other))
                setup.commands.push_back(Command::AddRelation(kernel::StableRelationTypeId(relation), sender, other));
        auto book = Read(sender, guarantees, "terms");
        const auto tag = std::get<std::string>(state.Field(other, "dillen.country.identity", "source_tag").data);
        if (!book.count(tag))
        {
            book[tag] = Value(Object{{"sponsor", Value(state.Reference(sender))}, {"recipient", Value(state.Reference(other))},
                {"start_units", Hour()}, {"via_faction", Value(false)}});
            state.TradeField(setup, sender, guarantees, "terms", Value(std::move(book)));
        }
    }

    void NamedRelease(Entity conflict) const
    {
        state.Apply("dillen.war.commands::join_defender", conflict, {patron});
        state.Apply("dillen.war.commands::join_defender", conflict, {subject});
        const auto* capitulate = "dillen.diplomacy.settlement::capitulate";
        state.Predicate(capitulate, "trigger", patron, {enemy, conflict}, false);
        const auto cbType = kernel::StableStaticDefinitionTypeId("dillen.cb_type.definition");
        const auto cb = kernel::StableStaticDefinitionId(cbType, "dillen.cb_type.conquer");
        Require(state.engine.Catalog().FindStaticDefinition(cb) != nullptr, "missing mounted conquer goal");
        const auto named = Value(Object{{"actor", Value(state.Reference(enemy))}, {"receiver", Value(state.Reference(subject))},
            {"casus_belli", Value("conquer")}, {"definition", Value(kernel::MakeStaticDefinitionReference(cbType, cb))},
            {"added_units", Hour()}});
        auto terms = Read(conflict, warState, "values");
        terms["added_goals"] = Value(Value::List{named});
        Setup setup;
        state.TradeField(setup, conflict, warState, "values", Value(std::move(terms)));
        state.TradeField(setup, patron, "dillen.country.daily", "surrender_known", Value(true));
        state.TradeField(setup, patron, "dillen.country.daily", "surrender_progress", Value(100.0));
        TreatyFixture(setup, patron, subject);
        TreatyFixture(setup, subject, patron);
        Commit(setup);
        state.Reload(state.Checkpoint());
        state.Pair(subject, patron, bond, true, false);
        state.Pair(subject, patron, alliance, true, true);
        state.Predicate("dillen.diplomacy.settlement::goal", "filed", subject, {enemy, conflict, enemy}, true);
        state.Apply(capitulate, patron, {enemy, conflict});
        state.Reload(state.Checkpoint());
        for (const auto* relation : {bond, alliance, "dillen.diplomacy.military_access", "dillen.diplomacy.debt_permission",
                 "dillen.diplomacy.guarantee"})
            state.Pair(subject, patron, relation, false, false);
        Require(!Read(subject, "dillen.diplomacy.guarantee_book", "terms").count("USA")
            && !Read(patron, "dillen.diplomacy.guarantee_book", "terms").count("PHI")
            && !state.Linked(conflict, defender, patron) && state.Linked(conflict, defender, subject)
            && Read(conflict, warState, "values").at("added_goals") == Value(Value::List{named}),
            "named release left treaty terms, removed the subject from war or lost its goal");
        state.Predicate(facts, "at_war", subject, {enemy}, true);
        state.Predicate(facts, "at_war", patron, {enemy}, false);
        state.Pair(state.countries.at("JPN"), patron, bond, true, false);
        state.Pair(state.countries.at("MON"), leader, bond, true, false);
        state.Pair(state.countries.at("MON"), leader, alliance, true, true);
        state.Apply(capitulate, patron, {enemy, conflict}, nullptr, false);
        std::cout << "ASSEMBLY_FACTION_RELEASE subject=PHI bond=cleared treaties=cleared war=retained goal=retained" << std::endl;
    }

    void Petition(Entity conflict, Entity civil) const
    {
        const auto* sweep = "dillen.diplomacy.faction::inherited_wars";
        const auto inactive = state.countries.at("JPN");
        state.Apply("dillen.war.commands::join_attacker", civil, {leader});
        Require(Read(civil, warState, "values").at("limited") == Value(true)
            && state.Linked(civil, attacker, leader) && state.Linked(conflict, defender, leader),
            "expected the leader on opposite sides of two limited wars");
        state.Apply(invite, leader, {subject, bloc}, nullptr, false);
        const auto before = state.Checkpoint();
        state.Apply(join, subject, {leader, bloc});
        const auto alone = state.Receipt(subject, leader, "join_faction", "pending");
        state.Reply(subject, leader, alone, reply, true);
        Require(state.Target(subject, camp) == bloc && !state.Linked(conflict, defender, subject)
            && !state.Linked(civil, attacker, subject) && !state.Linked(patron, camp, bloc),
            "puppet inherited a war without its overlord");
        state.Pair(subject, patron, alliance, true, true);
        std::cout << "ASSEMBLY_FACTION_SOLO subject=PHI neutral_patron=USA war=skipped" << std::endl;
        state.Reload(before);
        state.Pair(inactive, patron, bond, true, false);
        Require(state.Field(inactive, "dillen.country.lifecycle", "active") == Value(false),
            "expected the historical inactive US dependency JPN");
        state.Apply(join, patron, {leader, bloc});
        const auto family = state.Receipt(patron, leader, "join_faction", "pending");
        state.Predicate(reply, "trigger", leader, {family}, true);
        state.Predicate(sweep, "known", patron, {leader, patron}, true);
        state.Predicate(sweep, "known", subject, {leader, patron}, true);
        state.Predicate(sweep, "known", inactive, {leader, patron}, false);
        state.Predicate(reply, "can_accept", leader, {family}, false);
        state.Apply("dillen.war.commands::leave", conflict, {enemy});
        state.Predicate(sweep, "known", inactive, {leader, patron}, true);
        state.Reply(patron, leader, family, reply, true);
        state.Reload(state.Checkpoint());
        for (const auto entrant : {patron, subject, inactive})
            Require(state.Target(entrant, camp) == bloc && state.Linked(family, admitted, entrant)
                && !state.Linked(civil, attacker, entrant), "family did not follow after the defensive war ended");
        state.Pair(subject, patron, bond, true, false);
        state.Pair(subject, patron, alliance, false, false);
        state.Pair(inactive, patron, bond, true, false);
        Require(state.Field(inactive, "dillen.country.lifecycle", "active") == Value(false),
            "admission activated a landless dependency");
        std::cout << "ASSEMBLY_FACTION_FAMILY patron=USA subjects=PHI,JPN inactive_war=blocked same_offer=accepted" << std::endl;

        state.Reload(before);
        const auto japan = state.countries.at("JAP"), manchuria = state.countries.at("MAN"), jidong = state.countries.at("CJD");
        state.Pair(manchuria, japan, bond, true, false);
        state.Pair(jidong, japan, bond, true, false);
        const auto japanStanding = Standing(japan), manchuriaStanding = Standing(manchuria), jidongStanding = Standing(jidong);
        state.Apply(join, japan, {leader, bloc});
        const auto letter = state.Receipt(japan, leader, "join_faction", "pending");
        const auto pending = state.Checkpoint();
        state.Reply(japan, leader, letter, reply, false);
        for (const auto entrant : {japan, manchuria, jidong})
            Require(!state.Linked(entrant, camp, bloc) && !state.Linked(conflict, defender, entrant),
                "declined application moved the family");
        state.Reload(pending);
        state.Reply(japan, leader, letter, reply, true);
        state.Reload(state.Checkpoint());
        Inherited(letter, japan, conflict, false, japanStanding);
        Inherited(letter, manchuria, conflict, false, manchuriaStanding);
        Inherited(letter, jidong, conflict, false, jidongStanding);
        Require(Seat(manchuria) > Seat(japan) && Seat(jidong) > Seat(japan)
            && !state.Linked(civil, attacker, japan) && !state.Linked(civil, attacker, manchuria)
            && !state.Linked(civil, attacker, jidong), "limited attack inherited or seat order reversed");
        state.Pair(manchuria, japan, bond, true, false);
        state.Pair(jidong, japan, bond, true, false);
        state.Predicate(country, "leads", leader, {}, true);
        state.Apply(reply, leader, {letter}, "accept", false);
        std::cout << "ASSEMBLY_FACTION_PETITION patron=JAP subjects=MAN,CJD limited_attack=skipped limited_defence=joined" << std::endl;
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const Scenario state{session.Runtime(), policy, countries, Entity{worldId}, commandPolicy};
    const char* stage = "invitation";
    bool passed = false;
    try
    {
        state.Reload(opening);
        const Cases cases{state};
        const auto civil = state.History();
        cases.Invitation(civil);
        stage = "petition";
        state.Reload(opening);
        state.Prepare({"USA", "PHI", "JAP"}, "GER", 0.0);
        state.Pair(cases.subject, cases.patron, Cases::bond, true, false);
        state.Pair(cases.subject, cases.patron, Cases::alliance, true, true);
        const auto conflict = cases.WarFixture(true);
        const auto prepared = state.Checkpoint();
        cases.Petition(conflict, civil);
        stage = "named_release";
        state.Reload(prepared);
        cases.NamedRelease(conflict);
        stage = "dependency_order";
        state.Reload(opening);
        cases.DependencyOrder();
        passed = true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_FACTION_FAILED " << stage << " " << error.what() << std::endl;
    }
    try
    {
        state.Reload(opening);
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_FACTION_RESTORE_FAILED " << error.what() << std::endl;
        return false;
    }
    if (passed) std::cout << "ASSEMBLY_FACTION war_fixture=controlled invite=ok petition=ok release=ok restored=yes" << std::endl;
    return passed;
}

}
