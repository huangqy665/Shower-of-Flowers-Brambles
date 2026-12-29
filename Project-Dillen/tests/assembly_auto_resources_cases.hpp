#pragma once

#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>

#include "assembly_diplomacy_acceptance.hpp"
#include "authoritative_world.hpp"

namespace dillen::tests::assembly_auto_resources {

using assembly_diplomacy::Countries;
using assembly_diplomacy::Entity;
using assembly_diplomacy::Require;
using assembly_diplomacy::Save;
using assembly_diplomacy::Scenario;
using assembly_diplomacy::Value;
using Integer = std::int64_t;
using List = Value::List;
using Object = Value::Object;
using Setup = kernel::WorldTransaction;

inline const Object& Fields(const Value& value) { return std::get<Object>(value.data); }
inline Integer Number(const Value& value) { return std::get<Integer>(value.data); }
inline const std::string& Text(const Value& value) { return std::get<std::string>(value.data); }
inline Entity Region(const Value& value) { return Entity{std::get<kernel::MechanismReference>(value.data).value}; }

struct Cases
{
    const Scenario& state;
    const Scenario& daily;
    const Entity owner = state.countries.at("ENG");
    static constexpr auto convoys = "dillen.country.convoys";
    static constexpr auto production = "dillen.country.production";
    static constexpr auto supply = "dillen.country.supply";
    static constexpr auto province = "dillen.supply.province";
    static constexpr auto stocks = "dillen.country.stockpiles";
    static constexpr auto control = "dillen.country.controls_region";

    const List& Routes(Entity carrier) const { return std::get<List>(state.Field(carrier, convoys, "routes").data); }
    const List& Routes() const { return Routes(owner); }
    Integer Next() const { return Number(state.Field(owner, convoys, "next_id")); }
    Integer Free(const char* field) const { return Number(state.Field(owner, production, field)); }

    void Commit(Setup& setup) const
    {
        const auto result = state.engine.ApplyImmediate(setup, state.engine.Query().Tick());
        Require(static_cast<bool>(result), "resource fixture rejected at " + std::to_string(result.commandIndex));
    }

    void Switch(Entity carrier, bool enabled) const
    {
        auto inputs = Fields(state.Field(carrier, supply, "inputs"));
        inputs["auto_supply_convoys"] = Value(false);
        inputs["auto_maintain_convoys"] = Value(false);
        if (enabled) inputs.erase("auto_resource_convoys");
        else inputs["auto_resource_convoys"] = Value(false);
        Setup setup;
        state.TradeField(setup, carrier, supply, "inputs", Value(std::move(inputs)));
        Commit(setup);
    }

    void Switch(bool enabled) const { Switch(owner, enabled); }

    void Refresh(const char* status = "ready") const
    {
        daily.Apply("dillen.supply.convoys::refresh", owner, {});
        Require(state.Field(owner, supply, "auto_convoy_status") == Value(status)
            && Fields(state.Field(owner, supply, "auto_work")).at("phase") == Value("normal"),
            std::string("expected resource maintenance ") + status);
    }

    Entity Island(const Value& home) const
    {
        const auto& relations = state.engine.Query().Relations();
        std::map<std::uint64_t, std::size_t> sizes;
        for (const auto edge : relations.Outgoing(kernel::StableRelationTypeId(control), owner))
        {
            const auto* holding = relations.Find(edge);
            Require(holding != nullptr, "missing controlled province");
            if (state.Field(holding->target, province, "supply_area_known") == Value(true))
                ++sizes[Region(state.Field(holding->target, province, "supply_area")).value];
        }
        Entity result{};
        Integer distance = 0;
        for (const auto& route : Routes())
        {
            const auto& row = Fields(route);
            if (Fields(row.at("cargo")).at("supplies") != Value(true) || row.at("route_valid") != Value(true)) continue;
            const auto port = Region(row.at("destination"));
            if (sizes[port.value] != 1 || row.at("destination") == home || !state.Linked(owner, control, port)
                || state.Field(Region(row.at("origin")), province, "supply_area") != home
                || state.Field(port, province, "supply_area") != row.at("destination")
                || state.Field(port, province, "alias_initialized") != Value(true)
                || state.Field(port, province, "capital_alias") != Value(false)
                || state.Field(port, province, "pool_known") != Value(true)) continue;
            const auto& pool = Fields(state.Field(port, province, "amounts"));
            bool empty = true;
            for (const auto* good : {"crude_oil", "metal", "energy", "rare_materials"})
                if (pool.at(good) != Value(0.0)) empty = false;
            for (const auto& other : Routes())
                if (Fields(other).at("origin") == row.at("destination")) empty = false;
            if (!empty || Metal(pool) != 0 || (result.value && Number(row.at("path_length")) >= distance)) continue;
            result = port;
            distance = Number(row.at("path_length"));
        }
        Require(result.value != 0, "no empty single-province overseas port on a British supply line");
        return result;
    }

    void Controller(Entity port, Entity holder) const
    {
        const auto type = kernel::StableRelationTypeId(control);
        const auto& edges = state.engine.Query().Relations().Incoming(type, port);
        Require(edges.size() == 1, "ambiguous island control");
        Setup setup;
        setup.commands.push_back(kernel::WorldCommand::RemoveRelation(edges.front()));
        setup.commands.push_back(kernel::WorldCommand::AddRelation(type, holder, port));
        Commit(setup);
    }

    static Integer Metal(const Object& pool)
    {
        const auto amount = std::get<double>(pool.at("metal").data);
        Require(std::isfinite(amount) && amount >= 0.0 && amount < 1e12, "invalid convoy metal balance");
        const auto cents = std::llround(amount * 100.0);
        const auto* residues = pool.get("trade_remainders_milli");
        const auto* extra = residues ? Fields(*residues).get("metal") : nullptr;
        const auto remainder = extra ? Number(*extra) : Integer{0};
        Require(static_cast<double>(cents) / 100.0 == amount && remainder >= 0 && remainder < 10,
            "unrepresentable convoy metal balance");
        return cents * 10 + remainder;
    }

    static void SetMetal(Object& pool, Integer raw)
    {
        Require(raw >= 0, "unfunded convoy fixture");
        auto residues = pool.count("trade_remainders_milli") ? Fields(pool.at("trade_remainders_milli")) : Object{};
        residues["metal"] = Value(raw % 10);
        pool["trade_remainders_milli"] = Value(std::move(residues));
        pool.at("metal") = Value(static_cast<double>(raw / 10) / 100.0);
    }

    Entity HomePort(Entity holder) const
    {
        const auto seat = state.Target(holder, "dillen.country.acting_capital");
        const auto& home = state.Field(seat, province, "supply_area");
        for (const auto& route : std::get<List>(state.Field(holder, convoys, "routes").data))
        {
            const auto& row = Fields(route);
            const auto port = Region(row.at("origin"));
            if (row.at("route_valid") == Value(true) && state.Linked(holder, control, port)
                && state.Field(port, province, "connected") == Value(true)
                && state.Field(port, province, "supply_area_known") == Value(true)
                && state.Field(port, province, "supply_area") == home
                && state.Field(port, province, "capital_alias") == Value(false)) return port;
        }
        throw std::runtime_error("no connected French home harbour on an existing route");
    }

    using RouteKey = std::pair<std::string, Integer>;

    struct Pool
    {
        bool national;
        Object before;
        Integer change = 0;
    };

    struct Ledger
    {
        std::map<RouteKey, Object> routes;
        std::map<Entity, Pool> pools;
    };

    static bool CarriesMetal(const Object& row)
    {
        const auto& cargo = Fields(row.at("cargo"));
        return cargo.at("metal") == Value(true) && cargo.at("money") == Value(false)
            && !(row.count("is_trade") && row.at("is_trade") == Value(true))
            && !(row.count("is_lend_lease") && row.at("is_lend_lease") == Value(true));
    }

    void Isolate(Entity carrier) const
    {
        Switch(carrier, false);
        const auto routes = Routes(carrier);
        const auto free = [&](const char* field) { return Number(state.Field(carrier, production, field)); };
        for (const auto& entry : routes)
        {
            const auto& row = Fields(entry);
            if (!row.count("automatic_kind") || row.at("automatic_kind") != Value("resource")
                || !CarriesMetal(row) || !Number(row.at("ships"))) continue;
            const auto from = Region(row.at("origin")), to = Region(row.at("destination"));
            const auto balance = Fields(state.Field(from, province, "amounts"));
            const auto national = Fields(state.Field(carrier, stocks, "amounts"));
            const auto count = Routes(carrier).size();
            const auto ships = free("convoys"), escorts = free("escorts");
            state.Apply("dillen.country.convoys::cancel", carrier, {from, to});
            Require(Routes(carrier).size() + 1 == count && free("convoys") == ships + Number(row.at("ships"))
                && free("escorts") == escorts + Number(row.at("escorts"))
                && Fields(state.Field(from, province, "amounts")) == balance
                && Fields(state.Field(carrier, stocks, "amounts")) == national, "isolation changed cargo or fleet");
        }
    }

    Ledger BeforeSailing(bool isolated) const
    {
        Ledger book;
        const auto capture = [&](Entity account, bool national) {
            book.pools.try_emplace(account, Pool{national, Fields(state.Field(account, national ? stocks : province, "amounts"))});
        };
        for (const auto& [tag, carrier] : state.countries)
            for (const auto& entry : Routes(carrier))
            {
                const auto& row = Fields(entry);
                if (!CarriesMetal(row) || (isolated && (carrier != owner || Number(row.at("ships")) == 0))) continue;
                Require(book.routes.emplace(RouteKey{tag, Number(row.at("id"))}, row).second, "duplicate metal line");
                capture(carrier, true);
                for (const auto* field : {"origin", "destination"})
                {
                    const auto port = Region(row.at(field));
                    if (state.Field(port, province, "capital_alias") == Value(false)) capture(port, false);
                    const auto& relations = state.engine.Query().Relations();
                    const auto& edges = relations.Incoming(kernel::StableRelationTypeId(control), port);
                    Require(edges.size() == 1 && relations.Find(edges.front()), "missing resource port controller");
                    capture(relations.Find(edges.front())->source, true);
                }
            }
        if (isolated) Require(book.routes.size() == 2 && book.pools.size() == 5, "expected two lines and five pools");
        return book;
    }

    std::map<Entity, Integer> Reconcile(Ledger& book, Integer day, Integer outward, Integer homeward, bool isolated) const
    {
        std::map<RouteKey, Integer> credits, debits, expectedDebits;
        const auto subject = state.countries.at("FRA");
        std::map<Entity, Integer> returns{{owner, 0}, {subject, 0}};
        bool declarationOrder = true;
        const auto branch = isolated ? "isolated" : "full";
        const auto sourceId = [&](Entity port) { return Number(state.Field(port, "dillen.map.geography", "source_id")); };
        for (const auto& [accountTag, account] : state.countries)
            for (const auto& entry : std::get<List>(state.Field(account, convoys, "daily_transfers").data))
            {
                const auto& row = Fields(entry);
                const RouteKey key{Text(row.at("owner")), Number(row.at("route_id"))};
                if (isolated && account != owner && account != subject && !book.routes.count(key)) continue;
                const auto& delivery = Fields(row.at("daily"));
                const auto& posting = Fields(delivery.at("posting"));
                const auto& raw = Fields(posting.at("milli"));
                const auto label = key.first + "#" + std::to_string(key.second);
                const auto metal = Number(raw.at("metal"));
                Require(Number(raw.at("money")) == 0 && delivery.at("money") == Value(0.0), label + " shipped money");
                const auto found = book.routes.find(key);
                if (found == book.routes.end())
                {
                    Require(metal == 0 && delivery.at("metal") == Value(0.0), label + " metal outside manifest");
                    continue;
                }
                const auto& route = found->second;
                const auto from = Region(route.at("origin")), to = Region(route.at("destination"));
                const auto loader = state.countries.at(Text(row.at("loader")));
                const auto receiver = state.countries.at(Text(row.at("receiver")));
                const auto inbound = std::get<bool>(posting.at("inbound").data);
                const auto outbound = std::get<bool>(posting.at("outbound").data);
                const bool fixture = key.first == "ENG" && (key.second == outward || key.second == homeward);
                std::cout << "ASSEMBLY_RESOURCE_POST branch=" << branch << " day=" << Number(row.at("last_day"))
                        << " route=" << label << " account=" << accountTag << " in=" << inbound << " out=" << outbound
                        << " ships=" << Number(route.at("ships")) << "/" << Number(route.at("required_ships"))
                        << " source=" << Text(row.at("loader")) << ":" << sourceId(from) << ":" << Text(row.at("source_pool_kind"))
                        << " target=" << Text(row.at("receiver")) << ":" << sourceId(to) << ":" << Text(row.at("destination_pool_kind"))
                        << " metal_milli=" << metal << " money_milli=" << Number(raw.at("money"))
                        << " oil_milli=" << Number(raw.at("crude_oil")) << " energy_milli=" << Number(raw.at("energy"))
                        << " rare_milli=" << Number(raw.at("rare_materials")) << std::endl;
                Require(row.at("status") == Value("settled") && Number(row.at("last_day")) == day
                    && Number(state.Field(account, convoys, "last_day")) == day && Number(route.at("ships")) > 0
                    && state.Linked(loader, control, from) && state.Linked(receiver, control, to)
                    && metal >= 0 && delivery.at("metal") == Value(static_cast<double>(metal / 10) / 100.0)
                    && (inbound || outbound), label + " invalid shipping evidence");
                const auto capital = state.Target(loader, "dillen.country.acting_capital");
                const bool national = state.Field(from, province, "supply_area") == state.Field(capital, province, "supply_area");
                const bool toNation = !national || state.Field(to, province, "capital_alias") == Value(true);
                Require(row.at("source_pool_kind") == Value(national ? "nation" : "local")
                    && row.at("destination_pool_kind") == Value(toNation ? "nation" : "local")
                    && outbound == (national && account == loader) && inbound == (account == receiver),
                    label + " wrong pool or posting side");
                if (outbound) Require(debits.emplace(key, metal).second, label + " duplicate debit");
                if (!inbound) continue;
                Require(credits.emplace(key, metal).second, label + " duplicate receipt");
                if (national) expectedDebits.emplace(key, metal);
                book.pools.at(national ? loader : from).change -= metal;
                book.pools.at(toNation ? receiver : to).change += metal;
                if (!fixture && (receiver == owner || receiver == subject))
                {
                    Require(!isolated && !national && loader == receiver && key.first == accountTag,
                        label + " unexpected competing metal line");
                    if (receiver == subject && (!debits.count({"ENG", outward}) || !credits.count({"ENG", homeward})))
                        declarationOrder = false;
                    returns[receiver] += metal;
                }
            }
        Require(debits == expectedDebits, "unmatched national debit or duplicate cross-border transfer");
        for (const auto& [tag, carrier] : state.countries)
            for (const auto& entry : Routes(carrier))
            {
                const auto& row = Fields(entry);
                if (isolated && carrier != owner && carrier != subject) continue;
                if (!CarriesMetal(row) || row.at("status") != Value("settled") || Number(row.at("last_day")) != day) continue;
                const RouteKey key{tag, Number(row.at("id"))};
                Require(credits.count(key) && credits.at(key) == Number(Fields(row.at("daily_milli")).at("metal")),
                    tag + " missing or inconsistent metal receipt #" + std::to_string(key.second));
            }
        Integer net = 0;
        for (const auto& [entity, pool] : book.pools)
        {
            const auto& after = Fields(state.Field(entity, pool.national ? stocks : province, "amounts"));
            const auto before = Metal(pool.before), actual = Metal(after);
            const auto label = pool.national ? Text(state.Field(entity, "dillen.country.identity", "source_tag"))
                : std::to_string(sourceId(entity));
            if (pool.change || actual != before + pool.change)
                std::cout << "ASSEMBLY_RESOURCE_POOL branch=" << branch << " pool=" << label << " before=" << before
                    << " change=" << pool.change << " actual=" << actual
                    << " money_before=" << (pool.before.count("money") ? std::to_string(std::get<double>(pool.before.at("money").data)) : "absent")
                    << " money_after=" << (after.count("money") ? std::to_string(std::get<double>(after.at("money").data)) : "absent")
                    << std::endl;
            Require(actual == before + pool.change, label + " unexplained metal balance");
            for (const auto* item : {"money", "money_remainder_milli"})
                Require(pool.before.count(item) == after.count(item) && (!after.count(item) || pool.before.at(item) == after.at(item)),
                    label + " resource sailing changed money");
            net += actual - before;
        }
        Require(net == 0, "metal not conserved across convoy pools");
        Require(declarationOrder, "French resource returns preceded British sailing");
        if (!isolated) Require(returns[owner] > 0 && returns[subject] > 0, "missing opening British or French metal returns");
        std::cout << "ASSEMBLY_RESOURCE_LEDGER branch=" << branch << " receipts=" << credits.size()
            << " pools=" << book.pools.size() << " ENG_return=" << returns[owner] << " FRA_return=" << returns[subject]
            << " net_milli=" << net << std::endl;
        return returns;
    }

    void Deliveries(Entity port, Entity end, const Object& cargo, const char*& stage) const
    {
        stage = "cross-border ports";
        const auto subject = state.countries.at("FRA");
        const auto departure = HomePort(subject);
        const auto bond = kernel::StableRelationTypeId("dillen.diplomacy.overlord");
        Require(state.engine.Query().Relations().Outgoing(bond, subject).empty()
            && state.Field(end, province, "capital_alias") == Value(false), "unsuitable convoy endpoints");
        Switch(false);
        auto manifest = cargo;
        for (const auto* good : {"crude_oil", "energy", "rare_materials"}) manifest.at(good) = Value(false);
        const auto order = [&](Entity from, Entity to) {
            const auto id = Next();
            Setup request;
            state.TradeField(request, owner, convoys, "cargo", Value(manifest));
            state.TradeField(request, owner, convoys, "request_ships", Value(Integer{1}));
            state.TradeField(request, owner, convoys, "request_escorts", Value(Integer{0}));
            Commit(request);
            state.Apply("dillen.country.convoys::create", owner, {from, to});
            state.Apply("dillen.country.convoys::allocate", owner, {from, to});
            const auto& row = Fields(Routes().back());
            Require(Number(row.at("id")) == id && Number(row.at("ships")) > 0
                && row.at("ships") == row.at("required_ships") && row.at("cargo") == Value(manifest),
                "expected fully allocated resource route");
            return id;
        };
        Controller(departure, owner);
        const auto outward = order(departure, end);
        const auto homeward = order(port, departure);
        Controller(departure, subject);

        stage = "cross-border stockpiles";
        auto british = Fields(state.Field(owner, stocks, "amounts"));
        auto french = Fields(state.Field(subject, stocks, "amounts"));
        const auto britishBefore = Metal(british), frenchBefore = Metal(french);
        const auto total = britishBefore + frenchBefore;
        constexpr Integer reserve = 1000000, surplus = 1018, returning = 1000;
        SetMetal(french, reserve + surplus);
        SetMetal(british, total - reserve - surplus);
        const auto landing = Metal(Fields(state.Field(end, province, "amounts")));
        const auto transit = Metal(Fields(state.Field(departure, province, "amounts")));
        Require(Metal(Fields(state.Field(port, province, "amounts"))) == returning, "island cargo missing");
        Setup setup;
        setup.commands.push_back(kernel::WorldCommand::AddRelation(bond, subject, owner));
        state.TradeField(setup, owner, stocks, "amounts", Value(british));
        state.TradeField(setup, subject, stocks, "amounts", Value(french));
        Commit(setup);
        Require(Metal(british) + Metal(french) == total && Fields(state.Field(owner, stocks, "amounts")) == british
            && Fields(state.Field(subject, stocks, "amounts")) == french, "unbalanced starting stockpiles");
        std::cout << "ASSEMBLY_RESOURCE_FUNDING ENG_before=" << britishBefore << " FRA_before=" << frenchBefore
            << " ENG_start=" << Metal(british) << " FRA_start=" << Metal(french) << " reserve=" << reserve
            << " island_from_ENG=" << returning << " outward=" << outward << " homeward=" << homeward << std::endl;
        Require(Number(state.Field(owner, "dillen.country.identity", "registry_position"))
            < Number(state.Field(subject, "dillen.country.identity", "registry_position")), "unexpected ENG/FRA declaration order");
        const auto commissioned = state.Checkpoint();
        const auto sail = [&](bool isolated) {
            const auto branch = isolated ? "isolated" : "full";
            stage = isolated ? "isolated five-pool daily" : "full convoy daily";
            auto book = BeforeSailing(isolated);
            daily.Apply("dillen.supply.network::daily", state.world, {});
            stage = isolated ? "isolated delivery and reload" : "full delivery and reload";
            state.Reload(state.Checkpoint());
            const auto day = Number(state.Field(state.world, "dillen.supply.world", "last_network_day"));
            const auto returns = Reconcile(book, day, outward, homeward, isolated);
            const auto balance = [&](Entity account, const char* type, Integer expected, const char* label) {
                const auto actual = Metal(Fields(state.Field(account, type, "amounts")));
                std::cout << "ASSEMBLY_CROSS_BORDER account=" << label << " expected=" << expected
                          << " actual=" << actual << " branch=" << branch << std::endl;
                return actual == expected;
            };
            const bool ownerOk = balance(owner, stocks, Metal(british) + returns.at(owner), "owner");
            const bool subjectOk = balance(subject, stocks, reserve + returning + returns.at(subject), "subject");
            const bool landed = balance(end, province, landing + surplus, "landing");
            const bool departed = balance(departure, province, transit, "transit");
            const bool emptied = balance(port, province, 0, "island");
            Require(ownerOk && subjectOk && landed && departed && emptied,
                "wrong national or local debit/credit, puppet reserve or millesimal carry");
            const auto check = [&](Entity account, Integer id, bool incoming, bool outgoing) {
                Require(day >= 0 && Number(state.Field(account, convoys, "last_day")) == day, "convoy book date");
                Integer count = 0;
                for (const auto& entry : std::get<List>(state.Field(account, convoys, "daily_transfers").data))
                {
                    const auto& row = Fields(entry);
                    if (row.at("owner") != Value("ENG") || Number(row.at("route_id")) != id) continue;
                    const auto& delivered = Fields(row.at("daily"));
                    const auto& posting = Fields(delivered.at("posting"));
                    const auto& milli = Fields(posting.at("milli"));
                    for (const auto* good : {"money", "crude_oil", "energy", "rare_materials", "supplies", "fuel"})
                        Require(Number(milli.at(good)) == 0 && delivered.at(good) == Value(0.0), "unmanifested goods");
                    Require(row.at("status") == Value("settled") && Number(row.at("last_day")) == day
                        && row.at("loader") == Value(id == outward ? "FRA" : "ENG")
                        && row.at("receiver") == Value(id == outward ? "ENG" : "FRA")
                        && row.at("source_pool_kind") == Value(id == outward ? "nation" : "local")
                        && row.at("destination_pool_kind") == Value(id == outward ? "local" : "nation")
                        && posting.at("inbound") == Value(incoming) && posting.at("outbound") == Value(outgoing)
                        && Number(milli.at("metal")) == (id == outward ? surplus : returning),
                        "wrong cross-border convoy posting");
                    ++count;
                }
                Require(count == (incoming || outgoing ? 1 : 0), "missing, duplicate or carrier-only convoy posting");
            };
            check(subject, outward, false, true);
            check(owner, outward, true, false);
            check(subject, homeward, true, false);
            check(owner, homeward, false, false);
            std::cout << "ASSEMBLY_RESOURCE_BRANCH branch=" << branch << " accounts=ok reload=ok" << std::endl;
        };
        std::string fullFailure;
        try { sail(false); }
        catch (const std::exception& error)
        {
            fullFailure = std::string(stage) + ": " + error.what();
            std::cerr << "ASSEMBLY_RESOURCE_BRANCH_FAILED " << fullFailure << std::endl;
        }
        stage = "isolate automatic resource returns";
        state.Reload(commissioned);
        Isolate(owner);
        Isolate(subject);
        sail(true);
        stage = "full convoy verification";
        Require(fullFailure.empty(), fullFailure);
        std::cout << "ASSEMBLY_RESOURCE_DELIVERY carrier=ENG subject=FRA home_milli=" << surplus
            << " overseas_milli=" << returning << " accounts=ok reload=ok full=ok isolated=ok" << std::endl;
    }

    void Run(const char*& stage) const
    {
        stage = "select island";
        Switch(true);
        Refresh();
        const auto home = state.Field(state.Target(owner, "dillen.country.acting_capital"), province, "supply_area");
        const auto port = Island(home);
        const auto start = Value(state.Reference(port));
        const auto original = Routes();
        const auto next = Next();
        const auto freeShips = Free("convoys"), freeEscorts = Free("escorts");
        const auto national = Fields(state.Field(owner, stocks, "amounts"));
        const auto local = Fields(state.Field(port, province, "amounts"));
        const auto metal = Metal(national);
        Require(metal >= 1000 && Metal(local) == 0, "British stockpile cannot fund empty port");
        auto loaded = local, remaining = national;
        loaded.at("metal") = Value(1.0);
        SetMetal(remaining, metal - 1000);
        Require(Metal(remaining) + Metal(loaded) == metal, "unbalanced island funding");
        const auto balance = [&](const Object& capital, const Object& harbour) {
            Setup setup;
            state.TradeField(setup, owner, stocks, "amounts", Value(capital));
            state.TradeField(setup, port, province, "amounts", Value(harbour));
            Commit(setup);
        };
        const auto merge = [&] {
            Setup setup;
            state.TradeField(setup, port, province, "supply_area", home);
            Commit(setup);
        };
        stage = "switch and incomplete pool";
        Switch(false);
        balance(remaining, loaded);
        Refresh();
        Require(Routes() == original && Next() == next, "resource creation despite disabled switch");
        Switch(true);
        auto incomplete = loaded;
        incomplete.erase("rare_materials");
        balance(remaining, incomplete);
        Refresh("partial_missing");
        const auto& missing = Fields(state.Field(owner, supply, "auto_convoy_missing"));
        Require(std::get<List>(missing.at("missing_resource_pool").data) == List{start}
            && Routes() == original && Next() == next, "incomplete pool treated as known");
        balance(remaining, loaded);
        const auto funded = state.Checkpoint();

        stage = "create and reload";
        Refresh();
        Require(Routes().size() == original.size() + 1 && Next() == next + 1, "expected one resource convoy");
        const auto row = Fields(Routes().back());
        const auto end = Region(row.at("destination"));
        const auto& cargo = Fields(row.at("cargo"));
        Require(Number(row.at("id")) == next && row.at("automatic_kind") == Value("resource")
            && row.at("origin") == start && state.Field(end, province, "supply_area") == home
            && row.at("route_valid") == Value(true) && Number(row.at("path_length")) >= 2
            && Number(row.at("required_ships")) > 0 && Number(row.at("ships")) == 0 && Number(row.at("escorts")) == 0
            && Fields(state.Field(port, province, "amounts")) == loaded && Fields(state.Field(owner, stocks, "amounts")) == remaining,
            "wrong endpoints, provenance, allocation or premature cargo transfer");
        for (const auto* good : {"crude_oil", "metal", "energy", "rare_materials"})
            Require(cargo.at(good) == Value(true), std::string("missing cargo ") + good);
        for (const auto* good : {"supplies", "fuel", "money"})
            Require(cargo.at(good) == Value(false), std::string("unexpected cargo ") + good);
        const auto created = Routes();
        state.Reload(state.Checkpoint());
        Refresh();
        Require(Routes() == created && Next() == next + 1, "repeated departure after reload");
        balance(national, local);
        Refresh();
        Require(Routes() == created && Next() == next + 1, "empty pool retired a valid route");

        stage = "allocate and refund";
        Setup request;
        state.TradeField(request, owner, convoys, "request_ships", Value(Integer{1}));
        state.TradeField(request, owner, convoys, "request_escorts", Value(Integer{1}));
        Commit(request);
        state.Apply("dillen.country.convoys::allocate", owner, {port, end});
        const auto assigned = Fields(Routes().back());
        Require(Number(assigned.at("ships")) > 0 && Number(assigned.at("escorts")) == 1
            && Free("convoys") + Number(assigned.at("ships")) == freeShips && Free("escorts") + 1 == freeEscorts,
            "resource allocation did not debit fleet");
        const auto allocated = state.Checkpoint();
        const auto refunded = [&] {
            Refresh();
            Require(Routes() == original && Next() == next + 1 && Free("convoys") == freeShips
                && Free("escorts") == freeEscorts, "automatic cancellation or fleet refund failed");
        };
        Switch(false);
        merge();
        Refresh();
        Require(Fields(Routes().back()) == assigned, "disabled automation removed assigned line");
        Switch(true);
        refunded();
        refunded();

        stage = "friendly and hostile control";
        state.Reload(allocated);
        Controller(port, state.countries.at("FRA"));
        Refresh();
        Require(Fields(Routes().back()) == assigned, "friendly control retired convoy");
        Controller(port, state.countries.at("GER"));
        refunded();

        state.Reload(funded);
        Deliveries(port, end, cargo, stage);

        stage = "manual departure";
        state.Reload(funded);
        Setup order;
        state.TradeField(order, owner, convoys, "cargo", Value(cargo));
        Commit(order);
        state.Apply("dillen.country.convoys::create", owner, {port, end});
        const auto manual = Routes();
        Require(manual.size() == original.size() + 1 && !Fields(manual.back()).count("automatic_kind")
            && Fields(manual.back()).at("cargo") == Value(cargo), "manual convoy provenance");
        Refresh();
        Require(Routes() == manual && Next() == next + 1, "duplicate automatic departure beside manual line");
        merge();
        Refresh();
        Require(Routes() == manual && Next() == next + 1 && Free("convoys") == freeShips
            && Free("escorts") == freeEscorts, "manual line altered by automatic cancellation");
        std::cout << "ASSEMBLY_AUTO_RESOURCES ENG port=" << port.value << " home_port=" << end.value
            << " ships=" << Number(assigned.at("ships")) << " escorts=1 refund=ok manual=kept" << std::endl;
    }
};

inline bool Check(host::StandaloneSession& session, const Countries& countries, std::uint64_t worldId,
    const kernel::AlgorithmExecutionPolicy& policy, const kernel::AlgorithmExecutionPolicy& commandPolicy, const Save& opening)
{
    const char* stage = "opening";
    try
    {
        world::AuthoritativeWorld branch;
        runtime::KernelRuntime sandbox(branch, session.Runtime().Catalog(), runtime::WorldEventRetention::DispatchOnly);
        const Scenario state{sandbox, policy, countries, Entity{worldId}, commandPolicy};
        const auto& catalog = sandbox.Catalog();
        const auto* definition = catalog.FindDefinition(kernel::StableMechanismDefinitionId(
            kernel::StableMechanismTypeId("dillen.world.daily"), "dillen.world.daily.default"));
        Require(definition && definition->algorithm == kernel::StableAlgorithmId("dillen.world.daily_update"), "daily definition");
        const auto* algorithm = catalog.FindAlgorithm(definition->algorithm, definition->algorithmVersion);
        Require(algorithm != nullptr, "daily execution policy");
        const Scenario daily{sandbox, policy, countries, state.world, algorithm->executionPolicy};
        state.Reload(opening);
        Cases{state, daily}.Run(stage);
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_AUTO_RESOURCES_FAILED " << stage << " " << error.what() << std::endl;
        return false;
    }
}

}
