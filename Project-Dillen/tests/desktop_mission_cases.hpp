#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>

#include "mechanism_value.hpp"

namespace dillen::tests::desktop_scenario {

template<class Invoke>
void CheckStrategicResources(Invoke& invoke)
{
    using Value = kernel::MechanismValue;
    using Object = Value::Object;
    using List = Value::List;
    const auto number = [](std::int64_t amount) { return Value(amount); };
    const auto position = [](double horizontal) { return Value(Object{{"x", Value(horizontal)}, {"y", Value(0.0)}}); };
    const auto country = [&](const char* tag, const char* continent, const char* coast, bool member, double alignment) {
        return Object{{"tag", Value(tag)}, {"factions", Value(member ? List{Value("group")} : List{})},
            {"continents", Value(List{Value(continent)})}, {"previous", Value(Object{})}, {"basic", number(100)},
            {"owns", number(1)}, {"major", number(0)}, {"leads", Value(false)}, {"at_war", Value(false)},
            {"attackers", Value(List{})}, {"defenders", Value(List{})}, {"position", position(alignment)},
            {"bases", Value(List{Value(List{Value(List{Value(coast), Value("unlisted")})})})}};
    };
    auto receiver = country("receiver", "mainland", "west", true, 0.0);
    receiver.at("previous") = Value(Object{{"retained", Value(0.8)}});
    receiver.at("defenders") = Value(List{Value("enemy")});
    receiver.at("leads") = receiver.at("at_war") = Value(true);
    const auto deposit = [&](const char* key, const char* tag, double multiplier, int day = 42) {
        return Value(Object{{"resource", Value(key)}, {"controllers", Value(List{Value(tag)})},
            {"multiplier", Value(multiplier)}, {"day", number(day)}});
    };
    const auto collect = [&] {
        const Value frame(Object{{"day", number(42)}, {"regions", Value(List{Value("west"), Value("east")})},
            {"groups", Value(List{Value(Object{{"tag", Value("group")}, {"position", position(0.0)}})})},
            {"countries", Value(List{Value(receiver), Value(country("port", "island", "west", true, 0.0)),
                Value(country("far", "island", "east", true, 0.0)), Value(country("near", "mainland", "east", false, 99.999)),
                Value(country("limit", "mainland", "west", false, 100.0)), Value(country("enemy", "mainland", "west", true, 0.0))})},
            {"deposits", Value(List{deposit("overseas", "port", 0.999), deposit("overseas", "port", 0.5),
                deposit("unreachable", "far", 0.9), deposit("aligned", "near", 0.6), deposit("outside", "limit", 0.7),
                deposit("hostile", "enemy", 0.7), deposit("retained", "receiver", 0.3), deposit("home", "receiver", 1.0),
                deposit("stale", "receiver", 1.0, 41), deposit("uncontrolled", "absent", 1.0)})}});
        const auto updates = invoke("strategic_resources", frame, kernel::MechanismValueKind::List);
        for (const auto& entry : std::get<List>(updates.data))
        {
            const auto& row = std::get<Object>(entry.data);
            if (row.at("tag") == Value("receiver")) return row;
        }
        return Object{};
    };
    const Value stale(Object{{"stale", Value("missing_current_effective_deposit_multiplier")}});
    const Value own(Object{{"home", number(1000)}});
    const Value withPort(Object{{"overseas", number(999)}, {"home", number(1000)}, {"aligned", number(600)}});
    const auto small = collect();
    if (small.at("values") != Value(Object{{"home", number(1000)}, {"aligned", number(600)}}) || small.at("missing") != stale)
        throw std::runtime_error("prepared strategic resources: strict alignment and industrial bounds");
    receiver.at("basic") = number(101);
    if (collect().at("values") != withPort)
        throw std::runtime_error("prepared strategic resources: common coastline or highest efficiency");
    receiver.at("basic") = number(-1);
    receiver.at("major") = number(1);
    if (collect().at("values") != withPort)
        throw std::runtime_error("prepared strategic resources: major access");
    receiver.at("at_war") = Value(false);
    receiver.at("bases") = Value(List{});
    if (collect().at("values") != own)
        throw std::runtime_error("prepared strategic resources: missing port or peacetime outsider");
    receiver.at("owns") = number(0);
    if (!collect().empty())
        throw std::runtime_error("prepared strategic resources: landless recipient");
}

template<class Invoke>
void CheckAgentAndProductionPolicies(Invoke& invoke)
{
    using Value = kernel::MechanismValue;
    using Kind = kernel::MechanismValueKind;
    using Object = Value::Object;
    using List = Value::List;
    const auto number = [](std::int64_t amount) { return Value(amount); };
    const auto zero = number(0);
    const auto one = number(1);
    const auto term = [&](const char* key) {
        return Value(Object{{"key", Value(key)}, {"value", zero}});
    };
    const Value terms(List{term("native_half"), term("cooperation"), term("theatre_skill"),
        term("soft_bonus"), term("hard_bonus")});
    const auto formation = [&](int location, int attack, List pinned) {
        const Value brigade(Object{{"width", one}, {"strength", number(100)}, {"organisation", number(100)},
            {"softness", one}, {"soft", number(attack)}, {"hard", zero}, {"toughness", zero}, {"defensiveness", zero}});
        return Value(Object{{"location", number(location)}, {"count", one}, {"parts", Value(List{brigade})},
            {"terms", terms}, {"pinned", Value(std::move(pinned))}});
    };
    const auto trial = [&](int stance, List pinned, int odds, bool attack) {
        const Value frame(Object{{"stance", number(stance)}, {"defenders", one},
            {"ours", Value(List{formation(1, 15, std::move(pinned))})}, {"theirs", Value(List{formation(2, 10, {})})}});
        if (invoke("agents_odds", frame, Kind::Object) != Value(Object{{"ready", Value(true)}, {"odds", number(odds)}}))
            throw std::runtime_error("prepared mission policy: agents_odds stance=" + std::to_string(stance));
        if (invoke("agents_attack", frame, Kind::Boolean) != Value(attack))
            throw std::runtime_error("prepared mission policy: agents_attack stance=" + std::to_string(stance));
    };
    trial(3, {}, 1500, true);
    trial(2, {}, 1500, false);
    trial(4, {number(500)}, 750, false);

    const Value budgetFrame(Object{{"tag", Value("ENG")}, {"priority", zero}, {"major", Value(true)},
        {"at_war", Value(true)}, {"reinforcement_bonus", Value(false)}, {"ic", number(100)}, {"dissent", zero},
        {"consumer_milli", number(25000)}, {"production_milli", number(80000)}, {"upgrade_milli", number(50000)},
        {"reinforcement_milli", zero}, {"supplies_q15", number(20 * 32768)}, {"supplies", number(55000)},
        {"giving", Value(List{})}, {"lease_limit", zero}});
    const auto sliders = invoke("production_sliders", budgetFrame, Kind::Object);
    const auto& posted = std::get<Object>(sliders.data);
    const Value payable(Object{{"lend_lease_q15", zero}, {"consumer_goods_q15", number(8194)},
        {"production_q15", number(12285)}, {"supplies_q15", number(2)}, {"reinforcement_q15", number(2)},
        {"upgrade_q15", number(12285)}});
    if (posted.at("status") != Value("posted") || posted.at("ic_budget") != payable || posted.at("remainder_q15") != zero)
        throw std::runtime_error("prepared mission policy: production_sliders capped Q15 allocation");
}

template<class Invoke>
void CheckThreatAndRadar(Invoke& invoke)
{
    using Value = kernel::MechanismValue;
    using Kind = kernel::MechanismValueKind;
    using Object = Value::Object;
    using List = Value::List;
    const auto number = [](std::int64_t amount) { return Value(amount); };
    const auto object = [](Object fields) { return Value(std::move(fields)); };
    const auto list = [](List items) { return Value(std::move(items)); };
    const auto empty = list({});
    const auto zero = number(0);
    const auto one = number(1);
    if (invoke("threat_mission", object({{"level", number(10000)}, {"share", number(333)}}), Kind::Integer) != number(23))
        throw std::runtime_error("threat_mission: fixed point share");
    const auto groups = list({object({{"faction", Value("allies")}, {"order", one}, {"x", number(400)}, {"y", zero}}),
        object({{"faction", Value("axis")}, {"order", number(2)}, {"x", zero}, {"y", zero}})});
    const auto holder = [&](const char* tag, int owned, double resistance) {
        return object({{"tag", Value(tag)}, {"owned", number(owned)}, {"resistance", Value(resistance)},
            {"x", number(200)}, {"y", zero}, {"capital", number(3)}, {"factions", empty}});
    };
    const auto changed = [&](int amount, Value membership) {
        const auto origin = object({{"tag", Value("GER")}, {"x", zero}, {"y", zero}, {"capital", one},
            {"factions", std::move(membership)}});
        const auto countries = list({holder("GER", 1, 0), holder("ITA", 1, 0.1),
            holder("FRA", 1, 0), holder("BEL", 0, 0)});
        return invoke("threat_to_all", object({{"amount", number(amount)}, {"impact", zero}, {"source", origin},
            {"neighbours", list({Value("ITA")})}, {"observers", countries}, {"groups", groups}}), Kind::Object);
    };
    if (changed(1000, list({Value("axis")})) != object({{"ITA", number(900)}, {"FRA", number(50)}, {"BEL", number(1001)}})
        || changed(-1000, empty) != object({{"ITA", number(-450)}, {"FRA", number(-25)}, {"BEL", number(-500)}}))
        throw std::runtime_error("threat_to_all: sign, faction, tie, border, dead country or floor");
    const auto clock = object({{"seed", one}, {"position", one}, {"hour", number(30)}, {"tag", Value("ENG")}});
    const auto estimate = [&](double decoding, int station, bool occupied) {
        const auto controller = object({{"encryption", Value(0.1)}, {"technology", zero}});
        const auto radio = object({{"line", one}, {"column", one}, {"strength", one}});
        const auto site = object({{"id", one}, {"level", number(station)}});
        const auto network = object({{"decryption", Value(decoding)}, {"sites", list({site})}});
        const auto report = object({{"id", number(3)}, {"controllers", occupied ? list({controller}) : empty},
            {"transmitters", list({list({radio})})}});
        const auto sector = object({{"id", number(3)}, {"sea", zero}, {"sighted", zero}});
        const auto unit = object({{"strength", number(8000)}, {"sectors", list({sector})}});
        const auto observation = object({{"weights", list(List(9, zero))}, {"networks", list({network})},
            {"reports", list({report})}, {"units", list({unit})}, {"land", zero}, {"naval", zero}});
        const auto readings = object({{"tag", Value("FRA")}, {"own", list({number(1000)})},
            {"perceived", empty}, {"observations", list({observation})}});
        const auto result = invoke("government_mobilization_estimate",
            object({{"clock", clock}, {"factor_milli", zero}, {"readings", readings}}), Kind::Object);
        return std::get<Object>(result.data).at("perceived");
    };
    const auto hidden = estimate(0.0, 1, true);
    if (hidden == number(8) || estimate(0.1, 1, true) != number(8) || estimate(0.1, 1, false) != hidden
        || estimate(0.1, 2, false) != number(8))
        throw std::runtime_error("government_mobilization_estimate: encryption, radio strength or radar radius");
}

template<class Invoke>
void CheckSituationalPolicies(Invoke& invoke)
{
    CheckThreatAndRadar(invoke);
    using Value = kernel::MechanismValue;
    using Kind = kernel::MechanismValueKind;
    using Object = Value::Object;
    using List = Value::List;
    const auto number = [](std::int64_t amount) { return Value(amount); };
    const auto object = [](Object fields) { return Value(std::move(fields)); };
    const auto list = [](List items) { return Value(std::move(items)); };
    const auto test = [](bool passed, const char* entry) {
        if (!passed) throw std::runtime_error(std::string("prepared situational policy: ") + entry);
    };
    const auto call = [&](const char* entry, Object fields, Kind kind = Kind::Object) {
        return invoke(entry, object(std::move(fields)), kind);
    };
    const auto field = [](const Value& value, const char* key) { return std::get<Object>(value.data).at(key); };
    const auto empty = list({});
    const auto zero = number(0);
    const auto one = number(1);
    const auto here = [&](int id) {
        return object({{"raster_id", number(id)}, {"known", Value(true)}, {"width", number(5616)}});
    };
    const auto distance = [&](int first, int last) {
        const auto location = [&](int id) { return object({{"province", number(id)}, {"wrap", number(5616)}}); };
        return call("diplomacy_capital_distance", {{"home", location(first)}, {"away", location(last)}}, Kind::List);
    };
    test(distance(1, 3) == list({number(76)}) && distance(3, 1) == list({number(76)})
        && distance(739, 1928) == list({number(688)}) && distance(1, 1) == list({number(0)}) && distance(1, 0) == empty,
        "diplomacy_capital_distance");
    const auto reach = [&](int radius) {
        return call("land_command_reach", {{"origin", here(1)}, {"destination", here(3)},
            {"radius", number(radius)}}, Kind::Integer);
    };
    test(reach(76) == number(1000) && reach(38) == number(500) && reach(37) == zero, "land_command_reach");
    const auto unit = [&](int id) { return object({{"location", number(id)}, {"frontline", Value(true)}}); };
    List stack(5, unit(1));
    const auto penalty = [&]() {
        return call("land_stacking", {{"attackers", list(stack)}, {"defenders", list(List(4, unit(2)))}});
    };
    test(penalty() == object({{"attacker", number(100)}, {"defender", zero}}), "land_stacking");
    stack.back() = unit(3);
    test(penalty() == object({{"attacker", zero}, {"defender", zero}}), "land_stacking second direction");
    const auto landRegiment = [&](const char* id, double capacity, double present) {
        return object({{"id", Value(id)}, {"maximum", Value(capacity)}, {"strength", Value(present)},
                       {"organisation", number(30)}});
    };
    const auto firingLine = [&](List members, int shots, int armour) {
        return list({object({{"brigades", list(std::move(members))}, {"attack", number(1000)}, {"defence", number(1000)},
                             {"softness", one}, {"soft_attack", number(shots)}, {"hard_attack", zero},
                             {"toughness", number(3)}, {"defensiveness", number(3)}, {"piercing", zero},
                             {"armour", number(armour)}})});
    };
    const auto volleyLoss = [&](int strength, int organisation) {
        return object({{"strength", number(strength)}, {"organisation", number(organisation)}});
    };
    const auto returnVolley = call("land_volley", {{"seed", zero}, {"attacker", zero}, {"defender", zero},
        {"attackers", firingLine({landRegiment("left", 30, 30)}, 1, 0)},
        {"defenders", firingLine({landRegiment("right", 0.01, 0.01)}, 1, 0)}});
    test(returnVolley == object({{"shots", number(2)}, {"hits", number(2)},
        {"losses", object({{"left", volleyLoss(36, 164)}, {"right", volleyLoss(10, 164)}})}}),
        "land_volley simultaneous return fire and clamped damage");
    const auto armouredVolley = call("land_volley", {{"seed", number(42)}, {"attacker", Value(0.15)}, {"defender", zero},
        {"attackers", firingLine({landRegiment("tank", 30, 25)}, 8, 2)},
        {"defenders", firingLine({landRegiment("small", 10, 9), landRegiment("large", 30, 1)}, 0, 0)}});
    test(armouredVolley == object({{"shots", number(8)}, {"hits", number(5)},
        {"losses", object({{"small", volleyLoss(26, 559)}, {"large", volleyLoss(78, 559)}})}}),
        "land_volley strength share, tactic, soft dice and accumulated organisation");
    const auto casualtyLedger = [&](double pending, int skill, double experience, double modifier) {
        const auto part = object({{"strength", number(30)}, {"pending", Value(pending)}, {"maximum", number(30)},
            {"highest", list({number(30)})}, {"officers", number(100)}, {"manpower", Value(3.33)},
            {"experience", Value(experience)}, {"pride", Value(false)}});
        return call("land_casualties", {{"parts", list({part})}, {"skill", list({number(skill)})},
            {"ratio", list({one})}, {"technology", Value(0.15)}, {"strategic", Value(0.05)}, {"triggered", Value(modifier)}});
    };
    test(casualtyLedger(15.0, 0, 0.0, 0.0) == object({{"officers", number(37500)}, {"manpower", number(333)},
        {"removal", zero}, {"shatter", Value(false)}}), "land_casualties exact strength threshold");
    test(casualtyLedger(15.03, 0, 0.0, -0.25) == object({{"officers", number(37575)}, {"manpower", zero},
        {"removal", number(49900)}, {"shatter", Value(true)}}), "land_casualties shatter and trickleback floor");
    test(field(casualtyLedger(15.03, 1, 0.0, 0.0), "shatter") == Value(false)
        && field(casualtyLedger(15.03, 0, 1.0, 0.0), "shatter") == Value(false),
        "land_casualties leader and experience protection");
    const auto brigade = object({{"speeds", list({one})}, {"kinds", list({Value("infantry_brigade")})},
        {"fitness", list({object({{"strength", one}, {"maximum", one}})})}});
    const auto march = [&](int wars) {
        return call("agents_march", {{"origin", here(1)}, {"route", list({here(2), here(3)})},
            {"parts", list({brigade})}, {"adjacent", zero}, {"wars", number(wars)}}, Kind::String);
    };
    test(march(1) == Value("strategic_redeployment") && march(0) == Value("none"), "agents_march");
    const auto response = [&](int destination) {
        auto site = std::get<Object>(here(1).data);
        site.emplace("id", one);
        site.emplace("foreign", zero);
        const auto reserve = object({{"key", Value("reserve")}, {"route", list({number(destination)})}, {"free", one},
            {"places", list({one})}, {"count", one}, {"parts", list({brigade})}});
        return call("agents_response", {{"area", object({{"need", one}, {"ring", list({number(3)})}})},
            {"target", here(3)}, {"units", list({reserve})}, {"sites", list({object(std::move(site))})}});
    };
    test(response(1) == object({{"reserve", Value(true)}}) && response(3) == object({}), "agents_response");
    const auto offer = [&](const char* key, int created, int score) {
        return object({{"key", Value(key)}, {"created", number(created)}, {"scores", list({number(score)})}});
    };
    const auto trades = call("diplomacy_automated_trades", {{"offers", list({
        offer("later", 3, 100), offer("first", 1, 100), offer("same", 1, 100), offer("never", 0, 0)})}});
    const auto reply = [&](const char* key) { return field(field(trades, key), "reply"); };
    test(reply("first") == Value("accept") && reply("later") == Value("keep")
        && reply("same") == Value("keep") && reply("never") == Value("reject"), "diplomacy_automated_trades");
    const auto clock = object({{"seed", one}, {"position", one}, {"hour", number(30)}, {"tag", Value("ENG")}});
    const auto readings = object({{"tag", Value("FRA")}, {"own", list({number(4500)})},
        {"perceived", list({number(2250)})}, {"observations", list({object({{"units", empty}})})}});
    const auto advance = call("government_mobilization_advance", {{"clock", clock}, {"position", one},
        {"factor_milli", number(1000)}, {"readings", readings}});
    test(std::get<Object>(advance.data).count("snapshot") != 0, "government_mobilization_advance");
    test(invoke("government_mobilization_estimate", advance, Kind::Object)
        == object({{"tag", Value("FRA")}, {"own", Value(4.5)}, {"perceived", Value(2.25)}}),
        "government_mobilization_estimate");
    const auto releaseCandidate = [&](const char* tag, int unsafe) {
        return object({{"tag", Value(tag)}, {"continents", list({Value("europe")})}, {"unsafe", number(unsafe)}});
    };
    const auto approved = call("government_sovereignty", {{"actor", Value("FRA")}, {"action", Value("liberate")},
        {"candidates", list({releaseCandidate("BEL", 1), releaseCandidate("LUX", 0)})},
        {"attackers", empty}, {"defenders", empty}});
    test(approved == object({{"LUX", Value(true)}}), "government_sovereignty safe capital");
    const auto frontierCountry = [&](const char* tag, List enemies) {
        return object({{"tag", Value(tag)}, {"attackers", list(std::move(enemies))}, {"defenders", empty},
                       {"factions", empty}, {"masters", empty}});
    };
    const auto frontier = call("agents_theatre_frontiers", {{"actor", Value("FRA")},
        {"peers", list({frontierCountry("FRA", {Value("GER")}), frontierCountry("GER", {}), frontierCountry("BEL", {})})},
        {"neighbors", list({object({{"tag", Value("GER")}}), object({{"tag", Value("BEL")}})})},
        {"allies", list({Value("BEL")})}, {"fellows", empty}, {"partners", empty}, {"master_allies", empty},
        {"access", empty}, {"preparing", empty}});
    test(field(frontier, "at_war") == Value(true) && field(field(frontier, "worthy"), "GER") == Value(true)
        && field(field(frontier, "worthy"), "BEL") == Value(false), "agents_theatre_frontiers enemy and ally");
    const auto monthDue = [&](int hour) {
        const auto longMonth = number(31);
        const auto shortMonth = number(30);
        const auto holdings = object({{"first", object({{"units", zero}, {"month", number(12)}})},
                                     {"second", object({{"units", number(31 * 24)}, {"month", one}})}});
        return call("rebels_month_due", {{"holdings", holdings}, {"candidates", list({Value("second"), Value("first")})},
            {"delay", number(2)}, {"now", number(hour)}, {"units_per_day", number(24)},
            {"month_lengths", list({longMonth, number(28), longMonth, shortMonth, longMonth, shortMonth,
                                    longMonth, longMonth, shortMonth, longMonth, shortMonth, longMonth})}}, Kind::Boolean);
    };
    test(monthDue(62 * 24 - 1) == Value(false) && monthDue(62 * 24) == Value(true),
        "rebels_month_due earliest holding across year boundary");
    const auto deploy = [&](int site) {
        const auto area = object({{"branch", Value("land")}, {"places", list({one})}, {"best", list({number(site)})}});
        const auto order = object({{"id", Value("order")}, {"branch", Value("land")}, {"count", number(2)}});
        return call("production_deploy", {{"tag", Value("FRA")}, {"areas", list({area})}, {"waiting", list({order})},
            {"played", one}, {"targets", empty}, {"carriers", empty}, {"traversal", empty}});
    };
    const auto command = object({{"project", Value("order")}, {"province", one}, {"recipient", zero}, {"attach", Value(true)}});
    test(field(deploy(1), "commands") == list({command}) && field(deploy(2), "commands") == empty, "production_deploy");
    const auto candidateOfficer = [&](int skill) {
        return object({{"state", object({{"rank", one}, {"skill", number(skill)}})}, {"traits", empty}, {"service", empty}});
    };
    const auto appointment = [&](List officers) {
        const auto part = object({{"base", object({{"combat_width", one}})}, {"paid", object({})}});
        return call("production_commander", {{"kind", Value("land")}, {"tag", Value("FRA")},
            {"parts", list({part})}, {"traits", empty}, {"officers", list(std::move(officers))}});
    };
    test(appointment({candidateOfficer(1), candidateOfficer(3)}) == object({{"status", Value("ready")}, {"index", number(2)}})
        && field(appointment({}), "status") == Value("idle")
        && field(appointment({candidateOfficer(2), candidateOfficer(2)}), "status") == Value("missing_inputs"),
        "production_commander skill, vacancy and unresolved seniority");
    const auto declaration = [&](int last) {
        const auto facts = object({{"tag", Value("GER")}, {"owned", one}, {"kind", Value("country")},
            {"clear", Value(true)}, {"diplomat", Value(true)}, {"master_at_peace", zero}, {"overlords", empty},
            {"felt", one}, {"reverse", zero}, {"last", number(last)}, {"pact", empty}, {"masters", empty},
            {"allies", empty}, {"leaders", empty}});
        return call("strategy_declaration", {{"tag", Value("POL")}, {"masters", empty}, {"influence", one},
            {"minimum", zero}, {"maximum", zero}, {"factions", empty}, {"neutrality", zero}, {"neutrality_base", zero},
            {"hour", number(2400)}, {"day", number(24)}, {"as_of", number(100)}, {"facts", facts}}, Kind::String);
    };
    test(declaration(0) == Value("selectable") && declaration(1) == Value("blocked"), "strategy_declaration");
    const auto order = object({{"tag", Value("GER")}, {"decision", Value("")}});
    const auto peer = object({{"owned", one}, {"masters", empty}, {"blocked", list({Value(false)})}});
    const auto plans = list({object({{"order", order}, {"peers", list({peer})}}), object({{"peers", empty}})});
    test(call("strategy_recheck", {{"tag", Value("POL")}, {"factions", empty}, {"rows", plans}}, Kind::List)
        == list({object({{"targets", list({order})}})}), "strategy_recheck");
    const auto weather = call("weather_load", {{"remaining", number(12)}, {"sample", number(47)}});
    test(field(weather, "remaining") == zero && field(weather, "sample") == number(47)
        && field(weather, "addresses_ready") == Value(true) && field(weather, "cooldowns") == field(weather, "headings")
        && !std::get<List>(field(weather, "cooldowns").data).empty(), "weather_load");
}

template<class Invoke>
void CheckInvasionPolicies(Invoke&& invoke)
{
    using Value = kernel::MechanismValue;
    using Kind = kernel::MechanismValueKind;
    using Object = Value::Object;
    using List = Value::List;
    const auto number = [](std::int64_t amount) { return Value(amount); };
    const auto list = [](List items) { return Value(std::move(items)); };
    const auto read = [&](const char* entry, Object fields) {
        return invoke(entry, Value(std::move(fields)), Kind::Object);
    };
    const auto field = [](const Value& value, const char* key) { return std::get<Object>(value.data).at(key); };
    const auto zero = number(0);
    const auto one = number(1);
    const auto two = number(2);
    const auto empty = list({});
    const auto peer = [&](const char* tag, int id, const char* opponent) {
        return Value(Object{{"tag", Value(tag)}, {"position", number(id)}, {"capital", list({number(id)})},
            {"legal", list({number(id)})}, {"owns", one}, {"major", Value(id == 1)}, {"ic", number(100)},
            {"attackers", list({Value(opponent)})}, {"defenders", empty}, {"fellows", empty}, {"partners", empty},
            {"masters", empty}, {"factions", empty}, {"base", empty}, {"surrender", empty}, {"manpower", empty}});
    };
    const auto peers = read("invasion_participants", {{"actor", Value("ENG")}, {"allies", empty}, {"asked", empty},
        {"preparing", empty}, {"peers", list({peer("GER", 2, "ENG"), peer("ENG", 1, "GER")})}});
    const auto sector = [&](const char* tag, int id) {
        const auto port = Value(Object{{"owner", Value(tag)}, {"area", one}, {"level", number(3000)},
            {"outlet", number(13197)}, {"naval_raw", number(3000)}, {"capacity", number(15000)}});
        Object territory{{std::to_string(id), port}};
        if (id == 1) territory.emplace("6", Value(Object{{"owner", Value(tag)}, {"area", one}}));
        return read("invasion_sector", {{"tag", Value(tag)}, {"territory", Value(std::move(territory))},
            {"capital", list({number(id)})}, {"lent", empty}, {"regions", empty}, {"roster", Value(Object{})}, {"undeclared", empty}});
    };
    const auto project = [&](const char* brigade, double width) {
        const auto design = Value(Object{{"type", Value("land")}, {"source_key", Value(brigade)},
            {"combat_width", Value(width)}, {"softness", Value(1.0)}, {"maximum_speed", Value(4.0)},
            {"max_strength", Value(1.0)}, {"default_organisation", Value(30.0)},
            {"transport_weight", Value(1.0)}, {"supply_consumption", Value(0.25)}});
        const auto header = Value(Object{{"key", Value("division")}, {"position", Value("1")}, {"kind", Value("division")},
            {"locations", list({one})}, {"parents", list({Value("head")})}, {"lender", Value("FRA")},
            {"active", Value(false)}, {"skill", zero}, {"entries", zero}, {"count", two}});
        const auto head = Value(Object{{"key", Value("head")}, {"position", Value("2")}, {"kind", Value("theatre")},
            {"locations", list({one})}, {"parents", empty}, {"lender", Value("")}, {"active", Value(true)},
            {"skill", zero}, {"entries", zero}, {"count", zero}});
        const auto layout = read("ai_invasion_prepare", {{"actor", Value("ENG")}, {"types", list({design})},
            {"technologies", Value(Object{})}, {"units", list({header, head})}});
        const auto page = std::get<List>(field(layout, "pages").data).at(0);
        const auto part = Value(Object{{"type", Value(brigade)}, {"width", Value(width)}, {"strength", Value(0.9)},
            {"organisation", Value(27.0)}, {"levels", Value(Object{})}});
        const auto data = Value(Object{{"route", empty}, {"mission", Value("none")}, {"land_order", Value("none")},
            {"target", zero}, {"carriers", empty}, {"parts", list({part, part})}});
        const auto figures = [&](const char* tag, double ratio) {
            const auto modifiers = Value(Object{{"land_organisation", empty}, {"naval_organisation", empty},
                {"reserves_penalty_size", empty}});
            return Value(Object{{"tag", Value(tag)}, {"modifiers", modifiers}, {"penalty", empty},
                {"officers", list({Value(ratio)})}, {"unmobilized", zero}});
        };
        const auto projected = invoke("ai_invasion_units", Value(Object{{"actor", Value("ENG")},
            {"catalog", field(layout, "catalog")}, {"page", list({std::get<List>(page.data).at(0)})},
            {"data", list({data})}, {"countries", list({figures("ENG", 2.0), figures("FRA", 1.0)})}}), Kind::List);
        const auto& units = std::get<List>(projected.data);
        if (units.size() != 1 || field(units.front(), "owner") != Value("ENG")
            || field(units.front(), "organisation") != number(900) || field(units.front(), "canLand") != Value(width > 0)) {
            throw std::runtime_error("national invasion: host command, lender figures or landing clearance");
        }
        return units.front();
    };
    const auto division = project("marine_brigade", 1.0);
    const auto support = project("artillery_brigade", 0.0);
    const auto fleet = [&](const char* key, bool transport) {
        return Value(Object{{"key", Value(key)}, {"kind", Value("navy")}, {"location", one}, {"fit", Value(true)},
            {"base", one}, {"cargo", empty},
            {"moving", Value(false)}, {"order", Value("none")}, {"capacity", transport ? number(8) : zero},
            {"power", transport ? zero : number(3000)}, {"transports", transport ? one : zero},
            {"subs", zero}, {"carriers", zero}, {"capitals", transport ? zero : one}, {"passengers", zero}});
    };
    const auto roster = [&](int lift, List fleets) {
        return Value(Object{{"lift", number(lift)}, {"infantry", one}, {"fleets", list(std::move(fleets))},
            {"divisions", list({division})}});
    };
    const auto transport = fleet("transport", true);
    const auto escort = fleet("escort", false);
    const auto sectors = list({sector("ENG", 1), sector("GER", 2)});
    const auto need = list({Value(Object{{"id", one}, {"need", zero}})});
    const auto heads = list({Value(Object{{"key", Value("head")}, {"lift", Value(Object{{"regions", need}})}})});
    const auto perform = [&](const Value& prior, bool rank, const Value& units) {
        const auto frame = Value(Object{{"rank", Value(rank)}, {"prior", prior}, {"roster", units}, {"heads", heads},
            {"sectors", sectors}, {"participants", peers}, {"hour", number(24)}, {"year", number(1941)},
            {"position", one}, {"seed", zero}, {"player", Value("FRA")}, {"rebels", empty}});
        const auto requests = invoke("invasion_batches", frame, Kind::List);
        List charts;
        for (const auto& group : std::get<List>(requests.data)) {
            const auto origins = invoke("agents_sea_requests", group, Kind::Object);
            Object routes;
            const auto destinations = field(group, "targets");
            const auto& targets = std::get<List>(destinations.data);
            for (const auto& [key, request] : std::get<Object>(origins.data)) {
                auto row = invoke("invasion_route_row", request, Kind::String);
                const auto& text = std::get<std::string>(row.data);
                const auto links = invoke("agents_sea_links", request, Kind::Object);
                if (text.size() != targets.size() * 4) throw std::runtime_error("national invasion: route row width");
                for (std::size_t column = 0; column < targets.size(); ++column) {
                    const auto port = std::to_string(std::get<std::int64_t>(targets[column].data));
                    const auto token = text.substr(4 * column, 4);
                    const auto* distance = std::get<Object>(links.data).get(port);
                    if (distance ? token == "----" || std::stoll(token, nullptr, 16) != std::get<std::int64_t>(distance->data)
                                 : token != "----")
                        throw std::runtime_error("national invasion: route column does not match the sea graph");
                }
                routes.emplace(key, std::move(row));
            }
            charts.emplace_back(Object{{"routes", Value(std::move(routes))}, {"targets", destinations}});
        }
        return read("invasion_orders", {{"frame", frame}, {"charts", list(std::move(charts))}});
    };
    const auto both = roster(8, {transport, escort});
    const auto state = field(perform(Value(Object{}), true, both), "state");
    const auto planned = field(state, "plans");
    const auto& plans = std::get<List>(planned.data);
    const auto repeated = field(perform(state, true, both), "state");
    if (plans.size() != 1 || field(plans.front(), "objective") != two
        || field(plans.front(), "land") != list({Value("division")})
        || field(plans.front(), "fleets") != list({Value("transport"), Value("escort")})
        || field(state, "taken") != Value(Object{{"division", Value(true)}, {"transport", Value(true)}, {"escort", Value(true)}})
        || field(repeated, "plans") != planned || field(state, "replan") != Value(true)
        || field(repeated, "replan") != Value(false)
        || field(field(perform(Value(Object{}), true, roster(3, {transport})), "state"), "active") != Value(false)) {
        throw std::runtime_error("national invasion: landing score, escort, ownership or lift threshold");
    }
    const auto next = perform(state, false, both);
    const auto has = [&](const Value& result, const char* verb) {
        const auto actions = field(result, "orders");
        for (const auto& order : std::get<List>(actions.data)) {
            if (field(order, "action") == Value(verb)) return true;
        }
        return false;
    };
    const auto joined = perform(field(next, "state"), false, roster(8, {transport}));
    const auto lost = perform(field(next, "state"), false, roster(0, {}));
    if (!has(next, "join") || !has(next, "stage") || !has(joined, "load") || !has(lost, "release")
        || field(field(lost, "state"), "taken") != Value(Object{})
        || field(field(lost, "state"), "replan") != Value(true)
        || field(field(lost, "state"), "active") != Value(false)) {
        throw std::runtime_error("national invasion: stage, join, embark and release");
    }
    const auto single = field(joined, "state");
    const auto replace = [](const Value& value, const char* key, Value replacement) {
        auto fields = std::get<Object>(value.data);
        fields.insert_or_assign(key, std::move(replacement));
        return Value(std::move(fields));
    };
    const auto idle = roster(8, {transport});
    const auto unranked = replace(single, "ranked", empty);
    const auto cancelled = perform(unranked, false, idle);
    if (has(cancelled, "stage") || has(cancelled, "load") || !has(cancelled, "release")
        || !has(cancelled, "rebase") || field(field(cancelled, "state"), "taken") != Value(Object{})) {
        throw std::runtime_error("national invasion: pruned plan issued new work");
    }
    const auto foreign = replace(division, "owner", Value("FRA"));
    const auto departed = perform(single, false, replace(idle, "divisions", list({foreign})));
    if (has(departed, "load") || field(field(departed, "state"), "active") != Value(false)) {
        throw std::runtime_error("national invasion: lost host still commands the division");
    }
    const auto unsupported = replace(idle, "divisions", list({support}));
    if (field(field(perform(Value(Object{}), true, unsupported), "state"), "active") != Value(false)
        || has(perform(single, false, unsupported), "load")) {
        throw std::runtime_error("national invasion: support-only landing selected");
    }
    const auto loaded = replace(replace(transport, "passengers", one), "cargo", list({Value("division")}));
    const auto aboard = [&](const Value& passenger) { return replace(passenger, "carrier", Value("transport")); };
    const auto atPort = [&](List land) { return replace(roster(8, {loaded}), "divisions", list(std::move(land))); };
    const auto dropped = perform(unranked, false, atPort({aboard(division)}));
    const auto stranded = perform(single, false, atPort({aboard(support)}));
    for (const auto* result : {&dropped, &stranded}) {
        if (!has(*result, "unload") || has(*result, "invasion") || field(field(*result, "state"), "active") != Value(false)) {
            throw std::runtime_error("national invasion: cancelled cargo is still assigned");
        }
    }
    const auto plan = std::get<List>(field(single, "plans").data).at(0);
    const auto pair = replace(plan, "land", list({Value("division"), Value("late")}));
    const auto prior = replace(replace(single, "plans", list({pair})), "taken",
        replace(field(single, "taken"), "late", Value(true)));
    const auto combined = replace(replace(loaded, "passengers", two), "cargo", field(pair, "land"));
    const auto ready = replace(roster(8, {combined}), "divisions",
        list({aboard(support), aboard(replace(division, "key", Value("late")))}));
    const auto mixedLanding = perform(prior, false, ready);
    if (!has(mixedLanding, "invasion") || has(mixedLanding, "unload") || has(mixedLanding, "release")) {
        throw std::runtime_error("national invasion: mixed landing rejected despite an embarked fighter");
    }
    const auto late = replace(replace(replace(division, "key", Value("late")), "location", number(6)), "destination", number(6));
    const auto resolve = [&](const Value& proposal, const Value& accepted) {
        return read("invasion_departures", {{"state", field(proposal, "state")}, {"marches", field(proposal, "marches")},
            {"departures", field(proposal, "departures")}, {"accepted", accepted}});
    };
    const auto pending = perform(prior, false, atPort({aboard(division), late}));
    if (!has(pending, "march") || has(pending, "invasion")
        || field(field(field(pending, "marches"), "late"), "fleet") != Value("transport")) {
        throw std::runtime_error("national invasion: departure not bound to the proposed march");
    }
    const auto waiting = resolve(pending, list({Value("late")}));
    const auto sailing = resolve(pending, empty);
    if (field(waiting, "orders") != empty || field(waiting, "state") != field(pending, "state") || !has(sailing, "invasion")
        || std::get<List>(field(sailing, "orders").data).size() != 1 || field(field(sailing, "state"), "replan") != Value(true)) {
        throw std::runtime_error("national invasion: rejected march still tied up a loaded fleet");
    }
    const auto mixed = perform(prior, false, atPort({aboard(support), late}));
    const auto abandoned = resolve(mixed, empty);
    if (field(resolve(mixed, list({Value("late")})), "orders") != empty
        || !has(abandoned, "unload") || !has(abandoned, "release") || has(abandoned, "invasion")
        || field(field(abandoned, "state"), "taken") != Value(Object{})) {
        throw std::runtime_error("national invasion: support convoy needs an actual inbound fighter");
    }
}

template<class Invoke>
void CheckMissionPolicies(Invoke&& invoke, const kernel::MechanismValue::List& months)
{
    CheckStrategicResources(invoke);
    CheckAgentAndProductionPolicies(invoke);
    CheckSituationalPolicies(invoke);
    CheckInvasionPolicies(invoke);
    using Value = kernel::MechanismValue;
    using Kind = kernel::MechanismValueKind;
    using Object = Value::Object;
    using List = Value::List;
    const auto number = [](std::int64_t amount) { return Value(amount); };
    const auto object = [](Object fields) { return Value(std::move(fields)); };
    const auto list = [](List items) { return Value(std::move(items)); };
    const auto check = [](bool passed, const char* entry) {
        if (!passed) throw std::runtime_error(std::string("prepared mission policy: ") + entry);
    };
    const auto read = [&](const char* entry, Object fields) {
        return invoke(entry, object(std::move(fields)), Kind::Object);
    };
    const auto field = [](const Value& value, const char* key) {
        return std::get<Object>(value.data).at(key);
    };
    const auto gate = [&](const char* entry, Object accepted, Object rejected) {
        check(invoke(entry, object(std::move(accepted)), Kind::Boolean) == Value(true)
            && invoke(entry, object(std::move(rejected)), Kind::Boolean) == Value(false), entry);
    };
    const auto one = number(1);
    const auto zero = number(0);
    const auto full = number(100);
    const auto openingCountry = [&](const char* tag, int owned, Object history) {
        return object({{"tag", Value(tag)}, {"owns", number(owned)}, {"history", object(std::move(history))},
            {"allies", object({})}, {"opponents", object({})}, {"last_war", object({})},
            {"factions", list({})}, {"governments", list({})}});
    };
    const auto relations = read("opening_relations", {{"origin", zero}, {"countries", list({
        openingCountry("AAA", 1, {{"BBB", zero}}), openingCountry("BBB", 0, {}),
        openingCountry("CCC", 0, {{"BBB", number(-6)}})})}});
    check(field(field(relations, "AAA"), "BBB") == zero && field(field(relations, "AAA"), "CCC") == number(25000)
        && field(field(relations, "BBB"), "AAA") == zero && field(field(relations, "BBB"), "CCC") == zero
        && field(field(relations, "CCC"), "BBB") == number(-6000),
        "opening_relations: registered directions, explicit zero and unowned holder");
    gate("airsea_target_ids", {{"ids", list({one, number(2)})}}, {{"ids", list({one, one})}});
    gate("airsea_flight_allowed", {{"cloud", number(799)}}, {{"cloud", number(800)}});
    const auto area = [&](const char* shape, int target, int radius, int angle) {
        return Object{{"centre", one}, {"target", number(target)}, {"shape", Value(shape)}, {"radius", number(radius)},
            {"angle", number(angle)}, {"width", number(10)}};
    };
    gate("airsea_area_contains", area("cone", 3, 76, 90), area("cone", 3, 76, 0));
    gate("airsea_area_contains", area("circle", 2, 39, 0), area("circle", 2, 38, 0));
    const auto arrival = [&](int units) {
        return Object{{"target", one}, {"period", zero}, {"units", number(units)}, {"units_per_day", number(24)},
            {"months", Value(months)}, {"length", Value(31.001)}, {"progress", one}, {"speed", number(10)}};
    };
    gate("airsea_arrival_allowed", arrival(3), arrival(2));
    const auto row = [&](Object fields) { return list({object(std::move(fields))}); };
    const auto fit = [&](int organisation) {
        return Object{{"stance", one}, {"wings", row({{"strength", number(50)}, {"full", full},
            {"organisation", number(organisation)}, {"most", full}})}};
    };
    gate("airsea_fit", fit(30), fit(29));
    const auto worn = [&](int strength) {
        return Object{{"stance", one}, {"ships", row({{"strength", number(strength)}, {"full", full}})}};
    };
    gate("airsea_worn", worn(74), worn(75));
    gate("airsea_duty", {{"wings", row({{"organisation", Value(0.2)}})}},
        {{"wings", row({{"organisation", Value(0.199)}})}});
    const auto ships = row({{"strength", full}, {"organisation", full}, {"hull", one}, {"attack", one}, {"defence", one}});
    const auto contact = [&](const char* mode) {
        return Object{{"mode", Value(mode)}, {"stance", one}, {"ours", ships}, {"theirs", ships}};
    };
    gate("airsea_contact", contact("naval_intercept"), contact("naval_patrol"));
    {
        const auto readiness = [&](int strength, int organisation) {
            return object({{"strength", number(strength)}, {"full", full}, {"organisation", number(organisation)}, {"most", full}});
        };
        const auto formation = [&](const char* parts, List members) {
            return Object{{"stance", one}, {parts, list(std::move(members))}};
        };
        const auto intact = readiness(100, 60);
        const auto damaged = readiness(74, 0);
        gate("airsea_fit", formation("wings", {intact, readiness(0, 0)}), formation("wings", {}));
        gate("airsea_worn", formation("ships", {damaged, intact}), formation("ships", {damaged, intact, intact}));
        gate("airsea_duty", formation("wings", {readiness(100, 1), readiness(100, 0)}), formation("wings", {}));
        const auto submarine = object({{"strength", full}, {"organisation", full}, {"hull", one},
            {"attack", one}, {"defence", one}, {"sub", Value(true)}});
        const auto intercept = [&](List boats) {
            return Object{{"mode", Value("naval_intercept")}, {"ours", list(std::move(boats))}, {"theirs", ships}};
        };
        gate("airsea_contact", intercept({submarine, submarine, submarine}), intercept({submarine, submarine}));
    }
    const auto drop = [&](int organisation) {
        return Object{{"parts", row({{"allowed", Value(true)}, {"organisation", number(organisation)}, {"most", full}})}};
    };
    gate("airsea_drop_ready", drop(95), drop(94));
    const auto landing = [&](double strength) {
        return Object{{"parts", row({{"width", one}, {"strength", Value(strength)}, {"organisation", one}})}};
    };
    gate("airsea_can_land", landing(0.1), landing(0.099));
    {
        const auto heads = list({
            object({{"key", Value("west")}, {"site", one}, {"area", list({number(2)})}}),
            object({{"key", Value("east")}, {"site", number(2)}, {"area", list({number(3)})}})
        });
        const auto attach = read("agents_orphans", {{"heads", heads}, {"units", list({
            object({{"key", Value("nearest")}, {"site", one}}),
            object({{"key", Value("assigned")}, {"site", number(2)}}),
            object({{"key", Value("orphan")}, {"site", zero}})
        })}});
        check(attach == object({{"nearest", Value("west")}, {"assigned", Value("west")}}),
            "agents_orphans: theatre takes precedence over distance, no invented location");
        const auto districts = read("agents_service_districts", {{"heads", heads}, {"controlled", list({one, number(2), number(3)})}});
        check(districts == object({{"west", object({{"1", Value(true)}, {"2", Value(true)}})},
            {"east", object({{"3", Value(true)}})}}), "agents_service_districts: unique held areas, explicit plans precede HQ position");
    }
    const auto clear = row({{"source_id", one}, {"night", Value(false)}, {"temperature", zero},
        {"wind", zero}, {"cloud", zero}, {"precipitation", zero}});
    {
        const auto water = number(13197);
        const auto chart = read("agents_sea_chart", {{"id", water}, {"convoy", Value(false)}});
        check(field(chart, "1") == number(84) && field(chart, "2") == number(122) &&
            invoke("agents_sea_blocker", object({}), Kind::Integer) == number(1482), "agents_sea_chart: sea to port and blocker");
        {
            const auto outlet = object({{"id", water}});
            const auto ports = row({{"id", one}, {"edges", list({outlet, outlet})}});
            const auto ships = row({{"location", water}});
            const auto routes = row({{"path", list({outlet, outlet})}});
            const auto requests = invoke("agents_sea_batches", object({{"ports", ports},
                {"fleets", row({{"base", number(2)}, {"location", one}})}, {"raided", list({list({outlet})})},
                {"enemies", row({{"ships", ships}, {"convoys", routes}})}}), Kind::List);
            const auto& groups = std::get<List>(requests.data);
            check(groups.size() == 1, "agents_sea_batches: repeated observations share one chart");
            const auto origins = invoke("agents_sea_requests", groups.front(), Kind::Object);
            const auto request = field(origins, "13197");
            check(std::get<Object>(origins.data).size() == 1 && field(request, "limit") == number(2999)
                && field(request, "targets") == list({one, number(2)}), "agents_sea_requests: widest range, unique ports");
            const auto links = invoke("agents_sea_links", request, Kind::Object);
            check(links == object({{"1", field(chart, "1")}, {"2", field(chart, "2")}}),
                "agents_sea_links: preserve source distances, discard unrelated ports");
            List edges;
            for (int site = 10735; site < 10865; ++site) edges.push_back(object({{"id", number(site)}}));
            List observations = edges;
            observations.push_back(outlet);
            const auto dense = invoke("agents_sea_batches", object({{"enemies", list({})},
                {"ports", row({{"id", one}, {"edges", list(std::move(observations))}})}}), Kind::List);
            const auto& compact = std::get<List>(dense.data);
            check(compact.size() == 1 && field(compact.front(), "reverse") == Value(true),
                "agents_sea_batches: reversible chart starts at the smaller set");
            const auto fromPort = invoke("agents_sea_requests", compact.front(), Kind::Object);
            const auto portRequest = field(fromPort, "port:1");
            check(std::get<Object>(fromPort.data).size() == 1 && field(portRequest, "limit") == number(999)
                && std::get<List>(field(portRequest, "targets").data).size() == 131
                && field(invoke("agents_sea_links", portRequest, Kind::Object), "13197") == field(chart, "1"),
                "agents_sea_links: reversed port distances match directed charts");
            List coast;
            for (int site = 1; site <= 1000; ++site) coast.push_back(object({{"id", number(site)}}));
            const auto split = invoke("agents_sea_batches", object({{"enemies", list({})},
                {"heads", row({{"ports", list(std::move(coast))}})},
                {"ports", row({{"id", one}, {"edges", list(std::move(edges))}})}}), Kind::List);
            const auto& batches = std::get<List>(split.data);
            check(batches.size() == 3 && std::get<List>(field(batches[0], "origins").data).size() == 64
                && std::get<List>(field(batches[1], "origins").data).size() == 64
                && std::get<List>(field(batches[2], "origins").data).size() == 2, "agents_sea_batches: bounded origins");
        }
        const auto vessel = [&](const char* name, Value location, int strength, bool transport = false) {
            return Object{{"key", Value(name)}, {"base", one}, {"location", std::move(location)}, {"status", Value("idle")},
                {"mission", Value("none")}, {"order", Value("none")}, {"phase", Value("idle")}, {"enabled", Value(false)},
                {"cargo", zero}, {"count", one}, {"fighting", zero}, {"area", one}, {"commander", one},
                {"ships", row({{"strength", number(strength)}, {"full", full}, {"organisation", full}, {"most", full},
                    {"attack", one}, {"defence", one}, {"hull", one}, {"range", number(500)}, {"transport", Value(transport)}})}};
        };
        const auto home = object(vessel("screen", one, 100));
        const auto away = object(vessel("away", water, 100));
        const auto transport = object(vessel("troops", number(2), 100, true));
        const auto service = read("agents_fleet_service", {{"war", one}, {"embark", one}, {"fleets", list({away, transport})}});
        check(field(field(service, "away"), "kind") == Value("return") && std::get<Object>(service.data).size() == 1,
            "agents_fleet_service: return idle ship but preserve planned lift");
        const auto missions = [&](List units, List enemies, Value outlet, int stance, bool blocked,
                                  List raided = {}, List obstacles = {}) {
            const auto outletFrame = row({{"id", outlet}, {"distances", chart}});
            const auto ports = row({{"id", one}, {"level", number(4)}, {"load", one}, {"area", one}, {"edges", outletFrame}, {"sea", outlet}});
            const Object survey{{"war", one}, {"embark", zero}, {"stance", number(stance)},
                {"raided", list(std::move(raided))}, {"obstacles", list(std::move(obstacles))},
                {"ports", ports}, {"fleets", list(std::move(units))},
                {"enemies", row({{"convoys", list({})}, {"ships", list(std::move(enemies))}})},
                {"british", one}, {"blocker", number(blocked)}, {"position", one}, {"seed", zero}, {"hour", one}};
            const auto direct = read("agents_fleets", survey);
            if (outlet == water && std::get<List>(field(object(survey), "raided").data).empty()) {
                const auto requests = invoke("agents_sea_batches", object(survey), Kind::List);
                List charts;
                for (const auto& group : std::get<List>(requests.data)) {
                    const auto origins = invoke("agents_sea_requests", group, Kind::Object);
                    Object links;
                    for (const auto& [key, request] : std::get<Object>(origins.data)) {
                        links.emplace(key, invoke("agents_sea_links", request, Kind::Object));
                    }
                    charts.push_back(object(std::move(links)));
                }
                check(read("agents_fleets", {{"survey", object(survey)}, {"charts", list(std::move(charts))}}) == direct,
                    "agents_fleets: shared chart changed patrol or pursuit");
            }
            return direct;
        };
        const auto patrol = field(missions({home}, {}, water, 2, false), "screen");
        check(field(patrol, "kind") == Value("naval_patrol") && field(patrol, "hours") == number(168)
            && field(patrol, "area") == list({water}) && missions({home}, {}, number(10500), 2, true) == object({})
            && missions({object(vessel("damaged", one, 89))}, {}, water, 2, false) == object({}),
            "agents_fleets: patrol, Baltic ban and rest threshold");
        const List hotSpots{row({{"id", water}, {"distances", chart}})};
        const auto harbour = number(10593);
        {
            const auto submarine = [&](const char* key, int radius) {
                auto fleet = vessel(key, one, 100);
                fleet.at("ships") = row({{"strength", full}, {"full", full}, {"organisation", full}, {"most", full},
                    {"attack", one}, {"defence", one}, {"hull", one}, {"range", number(radius)}, {"sub", Value(true)}});
                return object(std::move(fleet));
            };
            const auto port = [&](int id) {
                return object({{"id", number(id)}, {"level", number(4)}, {"load", one}, {"area", one}, {"edges", list({})}});
            };
            const auto outer = object({{"id", harbour}, {"distances", object({{"2", number(50)}})}});
            const auto inner = object({{"id", water}, {"distances", object({{"1", number(84)}})}});
            const auto convoy = object({{"ships", one}, {"path", list({outer, outer, inner, outer, outer})}});
            const auto raiders = read("agents_fleets", {{"war", one}, {"embark", zero}, {"stance", number(2)},
                {"ports", list({port(1), port(2)})},
                {"fleets", list({submarine("first", 110), submarine("second", 110), submarine("short", 50)})},
                {"enemies", row({{"convoys", list({convoy})}, {"ships", list({})}})},
                {"position", one}, {"seed", zero}, {"hour", one}});
            for (const auto* key : {"first", "second"})
                check(field(field(raiders, key), "kind") == Value("naval_rebase")
                    && field(field(raiders, key), "province") == number(2),
                    "agents_fleets: count repeated convoy traffic when relocating submarines");
            check(std::get<Object>(raiders.data).size() == 2, "agents_fleets: port tonnage depends on exact fleet range");
        }
        const auto open = field(missions({home}, {}, harbour, 2, false, hotSpots), "screen");
        const auto closed = field(missions({home}, {}, harbour, 2, false, hotSpots, {number(4503)}), "screen");
        check(field(open, "province") == water && field(closed, "province") == harbour,
            "agents_fleets: prefer recent attacks except across closed straits");
        auto hostile = vessel("target", water, 100);
        hostile.emplace("distances", chart);
        hostile.emplace("owner", Value("hostile"));
        const auto intercept = field(missions({home}, {object(hostile)}, water, 0, false), "screen");
        check(field(intercept, "kind") == Value("naval_intercept") && field(intercept, "target") == Value("target")
            && field(intercept, "owner") == Value("hostile"),
            "agents_fleets: intercept even without patrol stance");
        const auto district = [&](const char* name, int port, int seat) {
            return object({{"key", Value(name)}, {"seat", number(seat)}, {"ports", row({{"id", number(port)}, {"level", one}})}});
        };
        const auto survey = [&](int seat) {
            return read("agents_sea_contacts", {
                {"heads", list({district("west", 1, 0), district("east", 2, seat)})},
                {"enemies", row({{"tag", Value("hostile")}, {"fleets", list({object(hostile)})}})}
            });
        };
        const auto report = object({{"hostile", object({{"target", Value(true)}})}});
        check(survey(0) == object({{"west", report}, {"east", object({})}})
            && survey(1) == object({{"west", object({})}, {"east", report}}),
            "agents_sea_contacts: one theatre per contact, capital-area score");
        auto escort = vessel("escort", water, 100);
        escort.at("enabled") = Value(true);
        escort.at("phase") = Value("cruise");
        escort.at("order") = Value("convoy_escort");
        const auto joined = missions({home, object(escort)}, {object(hostile)}, water, 0, false);
        check(field(field(joined, "screen"), "lead") == Value("escort")
            && field(field(joined, "escort"), "lead") == Value("escort"),
            "agents_fleets: offshore escort nearer than the port must lead pursuit");
        auto pursuit = vessel("screen", water, 100);
        pursuit.at("enabled") = Value(true);
        pursuit.at("phase") = Value("cruise");
        pursuit.at("order") = Value("naval_intercept");
        const auto recall = [&](bool tracking) {
            pursuit.insert_or_assign("tracking", Value(tracking));
            return read("agents_fleet_service", {{"war", one}, {"embark", zero}, {"fleets", list({object(pursuit)})}});
        };
        check(recall(true) == object({}) && field(field(recall(false), "screen"), "kind") == Value("return"),
            "agents_fleet_service: do not recall a live pursuit, return after loss of target");
        const auto ship = [&](const char* key, const char* type, int strength = 100, int range = 500) {
            return object({{"key", Value(key)}, {type, Value(true)}, {"strength", number(strength)}, {"full", full},
                {"organisation", full}, {"most", full}, {"attack", one}, {"defence", one}, {"hull", one},
                {"range", number(range)}});
        };
        const auto squadron = [&](const char* key, List ships, bool lent = false, int assigned = 0) {
            auto group = vessel(key, one, 100);
            group.at("count") = number(static_cast<std::int64_t>(ships.size()));
            group.at("ships") = list(std::move(ships));
            group.emplace("lent", Value(lent));
            group.emplace("assigned", number(assigned));
            return object(std::move(group));
        };
        const auto regroup = [&](List groups) {
            return read("agents_fleet_service", {{"war", one}, {"embark", zero}, {"reorganize", Value(true)},
                {"fleets", list(std::move(groups))}});
        };
        const auto repairs = regroup({squadron("dock", {ship("repair", "screen", 89), ship("ready", "screen", 90),
            ship("lift", "transport", 50), ship("hull", "transport", 49)})});
        check(field(field(repairs, "dock"), "groups") == list({list({Value("repair"), Value("hull")})}),
            "agents_fleet_service: separate all damaged ships together, strict transport and combat thresholds");
        const auto mix = regroup({squadron("mixed", {ship("submarine", "sub"), ship("carrierEscort", "screen"),
            ship("capital", "capital"), ship("landing", "transport")})});
        check(field(field(mix, "mixed"), "groups") == list({list({Value("submarine")}), list({Value("landing")})}),
            "agents_fleet_service: separate mixed submarines and transports individually");
        const auto submarines = squadron("subs", {ship("first", "sub")});
        const auto joinedSubs = regroup({submarines, squadron("foreign", {ship("lent", "sub")}, true),
            squadron("reserved", {ship("taken", "sub")}, false, 1), squadron("otherRange", {ship("far", "sub", 100, 501)}),
            squadron("sameRange", {ship("second", "sub")})});
        check(field(field(joinedSubs, "subs"), "partner") == Value("sameRange") && std::get<Object>(joinedSubs.data).size() == 1,
            "agents_fleet_service: one unrepeated join, no expeditionaries, reservations or unequal submarine ranges");
        check(invoke("agents_detachment_key", number(15), Kind::String) == Value("regroup.15"),
            "agents_detachment_key: stable ordinal independent of source country");
    }
    const auto weather = read("airsea_conditions", {{"target", one}, {"cells", clear}});
    check(field(weather, "air") == number(1000) && field(weather, "breakoff") == number(11)
        && read("airsea_conditions", {{"target", number(2)}, {"cells", clear}}) == object({}), "airsea_conditions");
    {
        const auto group = [&](const char* name, const char* type, double condition, const char* order = "none", int station = 1) {
            const auto part = [&](double steady) {
                return object({{"kind", Value(type)}, {"ready", Value(true)}, {"line", one}, {"column", one},
                    {"strength", full}, {"full", full}, {"organisation", Value(steady)}, {"most", full},
                    {"range", number(400)}, {"sea", one}, {"strategic", number(2)}});
            };
            return object({{"key", Value(name)}, {"order", Value(order)}, {"objective", one},
                {"carrier", zero}, {"home", one}, {"station", number(station)}, {"status", Value("idle")}, {"mission", Value("none")},
                {"engaged", zero}, {"bases", list({one})}, {"count", number(2)}, {"wings", list({part(100), part(condition)})}});
        };
        const auto assign = [&](List groups, int stance, int hour) {
            return read("agents_air", {{"groups", list(std::move(groups))}, {"stance", number(stance)}, {"war", Value(true)},
                {"hour", number(hour)}, {"month", number(3)}, {"area", one}, {"threatened", zero}});
        };
        const auto wing = [&](const char* key, const char* type, int attack = 2) {
            return object({{"kind", Value(type)}, {"key", Value(key)}, {"ready", Value(true)}, {"line", one},
                {"column", one}, {"strength", full}, {"full", full}, {"organisation", full}, {"most", full},
                {"range", number(400)}, {"sea", one}, {"strategic", number(attack)}});
        };
        const auto atBase = [&](const char* key, List wings) {
            auto flight = std::get<Object>(group(key, "cas", 100).data);
            flight.at("count") = number(static_cast<std::int64_t>(wings.size()));
            flight.at("wings") = list(std::move(wings));
            flight.emplace("cargo", zero);
            return object(std::move(flight));
        };
        const auto reorganize = [&](List groups) {
            return read("agents_air", {{"groups", list(std::move(groups))}, {"stance", number(2)}, {"war", one},
                {"regroup", Value(true)}, {"agrees", Value(true)}, {"hour", number(8)}, {"month", number(3)}, {"area", one}});
        };
        const auto detached = reorganize({atBase("mixed", {wing("bombers", "tactical_bomber"), wing("fighters", "interceptor")}),
            atBase("embarked", {wing("carrier", "cag"), wing("escorts", "interceptor")})});
        check(field(detached, "pending") == Value(true) && field(detached, "support") == list({}) &&
            field(detached, "regroup") == object({{"mixed", object({{"groups", list({list({Value("fighters")})})}})}}),
            "agents_air: split mixed wings in source order, skip carrier groups and withhold sorties until settled");
        const auto joins = reorganize({atBase("first", {wing("one", "interceptor")}),
            atBase("long", {wing("two", "interceptor", 51)}), atBase("second", {wing("three", "interceptor")})});
        check(field(field(field(joins, "regroup"), "first"), "partner") == Value("second"),
            "agents_air: prefer a compatible group, exclude long range wings");
        const auto independent = reorganize({atBase("cas", {wing("one", "cas")}),
            atBase("guns", {wing("two", "naval_bomber")}), atBase("lift", {wing("three", "transport_plane")})});
        check(field(independent, "pending") == Value(false) && field(independent, "regroup") == object({}),
            "agents_air: no mixed bomber family or mixed close support join");
        const auto jobs = assign({group("over", "cas", 49.9, "ground_attack"), group("edge", "cas", 50, "ground_attack"),
            group("tired", "cas", 74.9), group("ready", "cas", 75), group("watch", "interceptor", 37.5),
            group("rest", "interceptor", 37.4), group("grounded", "cas", 100, "none", 0)}, 2, 15);
        const auto array = [](const Value& sequence) { return std::get<List>(sequence.data); };
        check(field(jobs, "drop") == object({{"over", Value(true)}}) && field(jobs, "resting") == number(2)
            && field(jobs, "over") == object({{"1", number(2)}}) && array(field(jobs, "support")).size() == 1
            && field(array(field(jobs, "support")).at(0), "hours") == number(3)
            && field(array(field(jobs, "intercept")).at(0), "hours") == number(120), "agents_air: wing thresholds");
        check(field(assign({group("edge", "cas", 84.9)}, 1, 15), "resting") == one
            && array(field(assign({group("late", "cas", 100)}, 2, 16), "support")).empty(), "agents_air: sunset");
        const auto site = object({{"id", one}, {"cell", array(clear).at(0)}, {"invasion", Value(false)}});
        const auto missions = [&](const char* kind, const Value& groups, List sites, int over) {
            return array(invoke("agents_air_orders", object({{"kind", Value(kind)}, {"groups", groups},
                {"sites", list(std::move(sites))}, {"front", list({one})}, {"over", object({{"1", number(over)}})}}), Kind::List));
        };
        const auto support = field(assign({group("first", "cas", 100), group("second", "cas", 100)}, 2, 8), "support");
        const auto strike = missions("ground_attack", support, {site}, 1);
        check(strike.size() == 1 && field(strike.front(), "key") == Value("first")
            && missions("ground_attack", support, {site}, 2).empty(), "agents_air_orders: reserve each battle once");
        const auto patrol = missions("air_intercept", field(jobs, "intercept"), {site, site}, 0);
        check(patrol.size() == 1 && field(patrol.front(), "targets") == list({one}), "agents_air_orders: repeated site");
        const auto orders = [&](const char* kind, Object frame) {
            frame.emplace("kind", Value(kind));
            frame.emplace("groups", field(jobs, "intercept"));
            return array(invoke("agents_air_orders", object(std::move(frame)), Kind::List));
        };
        const auto coverage = orders("air_intercept", {{"own", list({number(7)})},
            {"allies", list({list({one, number(7)})})}, {"hostiles", list({list({number(2)})})}});
        check(coverage.size() == 1 && field(coverage.front(), "targets") == list({one, number(2), number(7)}),
            "agents_air_orders: reachable patrols in province order");
        const auto seaContact = [&](int sea, List route) {
            return object({{"id", one}, {"cell", array(clear).at(0)}, {"sea", number(sea)}, {"path", list(std::move(route))}});
        };
        const auto harbour = orders("naval_strike", {{"fleets", list({list({seaContact(0, {})})})}});
        const auto raid = orders("naval_strike", {{"fleets", list({list({seaContact(1, {number(7)}), seaContact(1, {number(7)})})})}});
        check(harbour.size() == 1 && field(harbour.front(), "kind") == Value("port_strike") &&
            raid.size() == 1 && field(raid.front(), "targets") == list({one, number(7)}),
            "agents_air_orders: fleet, next course and port fallback");
        const auto strategic = orders("strategic_bombing", {{"sites", list({site})}, {"nukes", Value(0.999)}});
        const auto special = orders("strategic_bombing", {{"sites", list({site})}, {"nukes", one}});
        const auto rear = orders("strategic_bombing", {{"behind", list({site})}, {"nukes", one}});
        check(strategic.size() == 1 && field(strategic.front(), "kind") == Value("strategic_bombing") &&
            special.size() == 1 && field(special.front(), "kind") == Value("nuclear") &&
            rear.size() == 1 && field(rear.front(), "kind") == Value("logistical_strike"),
            "agents_air_orders: industry, stock threshold and rear fallback");
        const auto landingSite = object({{"id", one}, {"cell", array(clear).at(0)}, {"invasion", Value(true)}});
        const auto invasionSupport = orders("ground_attack", {{"landings", list({landingSite})},
            {"sites", list({site})}, {"front", list({})}, {"over", object({{"1", number(2)}})}});
        check(invasionSupport.size() == 1 && field(invasionSupport.front(), "province") == one,
            "agents_air_orders: defended beach outside the standing battle list");
        const auto ports = read("agents_air_harbours", {{"id", one}});
        const auto airStep = [&](int hostile, int seen) {
            return invoke("air_route_step", object({{"origin", one}, {"destination", number(7)},
                {"hostile", number(hostile)}, {"seen", number(seen)}}), Kind::Decimal);
        };
        check(airStep(0, 0) == Value(10.6) && airStep(1, 0) == Value(11.66) && airStep(1, 1) == Value(21.2),
            "air_route_step: directed terrain segment and hostile intelligence");
        check(field(ports, "1") == zero && field(ports, "2") == number(206)
            && field(read("agents_air_harbours", {{"id", number(11)}}), "2081") == number(2000)
            && read("agents_air_harbours", {{"id", zero}}) == object({}), "agents_air_harbours: distance and cutoff");
        const auto station = [&](int id, int stationed) {
            return object({{"id", number(id)}, {"level", number(2000)}, {"load", number(stationed)}});
        };
        const auto sector = object({{"key", Value("head")}, {"area", list({})}, {"frontier", Value(false)},
            {"hot", list({})}, {"invasions", list({})}, {"objectives", list({})}});
        const auto rival = object({{"capital", number(7)}, {"connected", list({number(7), number(2081)})},
            {"stations", list({number(7), number(2081)})},
            {"industry", list({object({{"id", number(7)}, {"strategic", one}}),
                               object({{"id", number(2081)}, {"strategic", zero}})})},
            {"fleets", list({object({{"id", one}, {"count", number(3)}, {"key", Value("ships")}, {"distances", ports}})})}});
        const auto briefing = field(read("agents_air_briefing", {{"capital", one}, {"heads", list({sector})},
            {"hosts", list({})}, {"stations", list({station(1, 12), station(2, 0)})},
            {"ports", list({object({{"id", number(2)}, {"level", one}})})}, {"enemies", list({rival})}}), "head");
        const auto bases = field(briefing, "stations");
        check(field(briefing, "industry") == list({number(7)}) && field(briefing, "fleets") == object({{"ships", Value(true)}})
            && field(array(bases).at(0), "normal") == number(40), "agents_air_briefing: capital area and water route");
        const auto relocate = [&](List danger) {
            return read("agents_air", {{"groups", list({group("first", "cas", 100), group("other", "cag", 100)})},
                {"full", one}, {"war", one}, {"stations", bases}, {"marched", list(std::move(danger))},
                {"headquarters", one}, {"stance", number(2)}, {"hour", number(8)}, {"month", number(3)},
                {"area", one}, {"threatened", zero}});
        };
        check(field(relocate({}), "rebase") == object({{"first", number(2)}})
            && field(relocate({number(2)}), "rebase") == object({}), "agents_air: load, threatened base and carried wings");
    }
    const auto storm = read("airsea_conditions", {{"target", number(513)}, {"cells", row({
        {"source_id", number(513)}, {"night", Value(false)}, {"temperature", number(-5000)},
        {"wind", number(10000)}, {"cloud", number(800)}, {"precipitation", number(501)}})}});
    check(field(storm, "air") == number(325) && field(storm, "naval") == number(825)
        && field(storm, "spotting") == number(740) && field(storm, "reach") == number(750), "airsea_conditions storm");
    const auto command = read("airsea_command", {{"chain", list({})}});
    const auto masked = read("airsea_command", {{"chain", list({})}, {"ships", list({
        object({{"capital", Value(true)}}), object({{"capital", Value(true)}}), object({{"sub", Value(true)}}),
        object({{"transport", Value(true)}}), object({})})}});
    check(field(masked, "capital_defence") == number(834) && field(command, "capital_defence") == number(1000),
        "airsea_command: neither transports nor submarines screen capital ships");
    check(invoke("airsea_worth", object({{"parts", row({{"strength", Value(1.0)}, {"organisation", Value(50.0)},
        {"attack", Value(0.8)}, {"defence", Value(0.75)}})}}), Kind::Integer) == number(30000),
        "airsea_worth: both attack and defence affect combat share");
    const auto leaderBonus = [&](const char* kind, int rank, int skill, int count) {
        return invoke("airsea_command_bonus", object({{"kind", Value(kind)}, {"rank", number(rank)},
            {"skill", number(skill)}, {"count", number(count)}}), Kind::Decimal);
    };
    check(leaderBonus("navy", 0, 1, 6) == Value(0.05) && leaderBonus("navy", 0, 1, 7) == Value(0.0)
        && leaderBonus("navy", 2, 1, 12) == Value(0.05) && leaderBonus("navy", 4, 0, 30) == Value(0.0)
        && leaderBonus("air", 0, 2, 4) == Value(0.1) && leaderBonus("air", 5, 2, 5) == Value(0.0)
        && leaderBonus("air", 3, 2, 12) == Value(0.1) && leaderBonus("air", 3, 2, 13) == Value(0.0),
        "airsea_command_bonus: first tier without a current rank, exact command limits, positive skill");
    const auto skills = row({{"spotting_chance", Value(0.1)}, {"submarine_attack", Value(0.2)}});
    const auto commanded = read("airsea_command", {{"chain", row({{"leaders", list({skills})}})}});
    check(field(command, "spotting") == number(1000) && field(commanded, "spotting") == number(1100)
        && field(commanded, "submarine") == number(1200), "airsea_command");
    const auto watch = [&](int day) {
        return read("airsea_watch", {{"day", number(day)}, {"last_day", number(99)}, {"known", Value(false)},
            {"reports", row({{"level", number(8)}, {"expires_day", number(101)}})}});
    };
    check(field(watch(100), "steps") == number(8) && field(watch(101), "steps") == one, "airsea_watch");
    const auto spotted = [&](const char* threshold) {
        return read("airsea_watch", {{"day", number(100)}, {"last_day", number(-1)}, {threshold, Value(true)}});
    };
    check(field(spotted("level_2"), "presence") == number(1250)
        && field(spotted("level_6"), "steps") == number(2)
        && field(spotted("level_7"), "steps") == number(4)
        && field(spotted("level_8"), "steps") == number(8)
        && field(spotted("level_9"), "full") == Value(true), "airsea_watch: province intelligence");
    const auto exchange = [&](int strength) {
        const auto parts = row({{"key", Value("wing")}, {"model", Value("model")}, {"strength", number(strength)}, {"full", full}});
        return invoke("airsea_exchange", object({{"kind", Value("air")},
            {"reserve", row({{"key", Value("spare")}, {"model", Value("model")}, {"strength", full}, {"full", full}})},
            {"groups", row({{"key", Value("group")}, {"stance", one}, {"parts", parts}})}}), Kind::List);
    };
    check(exchange(49) == row({{"group", Value("group")}, {"worn", Value("wing")}, {"sound", Value("spare")}, {"group_end", Value(true)}})
        && exchange(50) == list({}), "airsea_exchange");
    {
        const auto vessel = [&](const char* key, int strength) {
            return row({{"key", Value(key)}, {"model", Value("destroyer")}, {"strength", number(strength)}, {"full", full}});
        };
        const auto fleets = list({
            object({{"key", Value("low")}, {"priority", zero}, {"stance", one}, {"parts", vessel("first", 40)}}),
            object({{"key", Value("high")}, {"priority", number(3)}, {"stance", one}, {"parts", vessel("second", 30)}})
        });
        check(invoke("airsea_exchange", object({{"kind", Value("navy")}, {"reserve", vessel("reserve", 100)},
            {"groups", fleets}}), Kind::List) == row({{"group", Value("high")}, {"worn", Value("second")},
            {"sound", Value("reserve")}, {"group_end", Value(true)}}), "airsea_exchange fleet priority");
    }
    check(read("airsea_drop_rules", {}) == object({{"delay", number(24)}, {"passenger", number(660)},
        {"plane", number(10)}, {"days", number(7)}}), "airsea_drop_rules");
    const auto hour = [&](int progress) {
        return read("airsea_landing_hour", {{"progress", number(progress)}, {"hostile", Value(true)},
            {"ships", row({{"speed", zero}, {"defence", zero}})}});
    };
    check(field(hour(63800), "complete") == Value(true) && field(hour(63799), "complete") == Value(false),
        "airsea_landing_hour");
    const auto modifiers = [&](int level) {
        return read("airsea_landing_modifiers", {{"kind", Value("paradrop")}, {"level_raw", number(level)},
            {"trait", zero}, {"fort_trait", zero}, {"parts", row({{"width", one}, {"strength", Value(0.1)},
            {"organisation", one}, {"amphibious", zero}, {"fort", zero}})}});
    };
    check(field(modifiers(1000), "efficiency") == number(440) && field(modifiers(999), "efficiency") == number(500),
        "airsea_landing_modifiers");
    {
        const auto restore = [&](int rate) {
            return read("airsea_repair", {{"rate", number(rate)},
                {"repairable", list({Value("industry"), Value("infra")})},
                {"levels", object({{"industry", number(3)}, {"infra", number(5)}, {"underground", one}})},
                {"buildings", object({{"industry", number(2999)}, {"infra", number(4120)}, {"underground", zero}})},
                {"maximum", object({{"metal", Value(1.0)}, {"energy", Value(2.5)}})},
                {"goods", object({{"metal", number(999)}, {"energy", number(1220)}})}});
        };
        const auto partial = restore(419);
        check(field(partial, "buildings") == object({{"industry", number(3000)}, {"infra", number(4161)}})
            && field(partial, "goods") == object({{"energy", number(1639)}})
            && field(partial, "infrastructure") == Value(true) && field(partial, "pending") == Value(true),
            "airsea_repair: same pre-repair rate, capped levels and no underground repair");
        const auto complete = restore(8800);
        check(field(complete, "goods") == object({}) && field(complete, "pending") == Value(false)
            && field(complete, "buildings") == object({{"industry", number(3000)}, {"infra", number(5000)}}),
            "airsea_repair: release the record after reaching the final limit");
    }
    {
        const auto scale = number(1000);
        const auto debit = invoke("resistance_level", object({{"strength", Value(0.501)}, {"scale", scale},
            {"cost", Value(0.5)}}), Kind::Decimal);
        check(debit == Value(0.001) && invoke("resistance_level", object({{"strength", debit}, {"scale", scale},
            {"growth", number(11)}, {"limit", one}}), Kind::Decimal) == Value(0.012),
            "resistance_level: preserve thousandths after debit and daily growth");
        check(invoke("resistance_growth", object({{"support", Value(1.5)}, {"support_scale", Value(0.01)},
            {"scale", scale}}), Kind::Decimal) == Value(0.015), "resistance_growth: support before truncation");
        const auto neighbor = [&](int id, bool eligible) {
            return object({{"id", number(id)}, {"eligible", number(eligible ? 1 : 0)}});
        };
        const auto destination = [&](int draw, bool local, bool land) {
            return read("resistance_target", {{"origin", number(5623)}, {"local_area", number(local ? 1 : 0)},
                {"draw", number(draw)}, {"neighbors", list({neighbor(11930, false), neighbor(5653, land),
                    neighbor(11229, false), neighbor(5640, land)})}});
        };
        check(field(destination(1, true, true), "province") == number(5653)
            && field(destination(2, true, true), "province") == number(5640)
            && field(destination(0, true, false), "province") == number(5623)
            && field(destination(0, false, false), "status") == Value("no_supply_area"),
            "resistance_target: random edge, map-order fallback, origin or no area");
        check(field(read("resistance_target", {{"origin", number(5623)}, {"local_area", one}, {"draw", zero},
            {"neighbors", list({neighbor(5640, true)})}}), "status") == Value("unresolved_edge"),
            "resistance_target: incomplete graph must not fabricate a rise");
        const auto movement = [&](const char* name, int order, int modifier) {
            return object({{"key", Value(name)}, {"order", number(order)}, {"unit", Value("partisan_brigade")}, {"independence", Value("none")},
                {"chance", row({{"factor", list({number(10)})}, {"modifier", list({
                    object({{"factor", list({zero})}, {"controlled_by", list({Value("owner")})}}),
                    object({{"factor", list({number(modifier)})}, {"has_building", list({Value("underground")})}})})}})}});
        };
        const auto rise = [&](bool held, int underground, double count) {
            return read("resistance_rising", {{"sponsor", Value("CHI")}, {"holder", Value(held ? "CHI" : "JAP")},
                {"owner", Value("CHI")}, {"province", number(5640)}, {"serial", one}, {"spawn", Value(count)},
                {"candidates", list({})}, {"levels", object({{"underground", number(underground)}})},
                {"types", list({movement("organized_partisans", 2, 10), movement("partisans", 1, 0)})}});
        };
        const auto organized = rise(false, 1, 0.2);
        check(field(organized, "kind") == Value("organized_partisans")
            && field(organized, "members") == list({Value("underground.CHI.1.1")})
            && field(organized, "priority") == number(100000)
            && field(rise(false, 0, 0.2), "kind") == Value("partisans")
            && field(rise(true, 1, 0.2), "status") == Value("no_rebel_type")
            && std::get<List>(field(rise(false, 1, 5.2), "members").data).size() == 4,
            "resistance_rising: owner, building, stable tie, zero score and size clamp");
        const auto strategy = [&](double strength, const char* previous, bool war, bool loan) {
            const Value home("CHI"), occupying("JAP");
            const auto part = object({{"kind", Value("regiment")}, {"strength", Value(30.0)}, {"organisation", Value(20.0)},
                {"paid", object({})}, {"service", object({{"soft_attack", Value(3.0)}})}, {"base", object({{"softness", one}})}});
            const auto guard = object({{"location", list({number(5623)})}, {"owners", list({occupying})},
                {"lenders", loan ? list({home}) : list({})}, {"parts", list({part})}});
            const auto hostile = object({{"tag", occupying}, {"defenders", war ? list({home}) : list({})}});
            const auto local = object({{"tag", home}, {"attackers", war ? list({occupying}) : list({})}});
            const auto network = object({{"id", number(5623)}, {"strength", Value(strength)}, {"mission", Value(previous)}});
            const auto held = object({{"id", number(5623)}, {"owners", list({home})}, {"supplied", one}});
            const auto free = object({{"id", number(5640)}, {"owners", list({home})}, {"holders", list({home})},
                {"rebels", zero}, {"supplied", one}});
            return read("resistance_orders", {{"actor", home}, {"holder", occupying}, {"limit", Value(0.5)},
                {"controlled", list({held})}, {"adjacent", list({free})}, {"peers", list({hostile, local})},
                {"networks", list({network})}, {"forces", list({guard})}});
        };
        check(field(strategy(0.49, "spread", false, false), "5623") == Value("build_up")
            && field(strategy(0.5, "spread", false, false), "5623") == Value("revolt")
            && field(strategy(0.49, "spread", true, false), "5623") == Value("revolt")
            && field(strategy(0.49, "spread", true, true), "5623") == Value("build_up")
            && strategy(0.49, "build_up", true, true) == object({}),
            "resistance_orders: readiness, hostile land front, expedition figures owner and unchanged orders");
        List district;
        const auto choose = [&] {
            return read("resistance_orders", {{"actor", Value("CHI")}, {"holder", Value("JAP")}, {"limit", Value(0.5)},
                {"controlled", list(district)}, {"adjacent", list({})}, {"peers", list({})}, {"forces", list({})},
                {"networks", list({object({{"id", number(5623)}, {"strength", zero}, {"mission", Value("revolt")}})})}});
        };
        const auto addSite = [&](int source, bool supplied) {
            district.push_back(object({{"id", number(source)}, {"owners", list({Value("CHI")})},
                {"supplied", supplied ? one : zero}}));
        };
        for (int source : {5623, 5640, 5653, 5622, 5665, 5652, 5639, 5686, 5675, 5664, 5621, 5638, 5651,
                           5695, 5703, 5685, 5663, 5674, 5542, 5573, 5598, 5599, 5597, 5637, 5650})
            addSite(source, true);
        addSite(5711, false);
        check(field(choose(), "5623") == Value("build_up"), "resistance_orders: supplied density at 1/25");
        district.pop_back();
        addSite(5711, true);
        check(field(choose(), "5623") == Value("spread"), "resistance_orders: supplied density at 1/26");
    }
    const auto bomber = [&](int detection) {
        return row({{"key", Value("first")}, {"kind", Value("wing")}, {"strength", full}, {"organisation", full},
            {"sea", number(12)}, {"efficiency", one}, {"night_adjustment", zero}, {"detection", number(detection)},
            {"soft", number(250)}, {"hard", zero}, {"strategic", one}});
    };
    const auto raid = [&](int detection) {
        const auto routes = row({{"id", one}, {"length", number(5)}, {"ships", one}, {"escorts", zero}});
        return read("airsea_raid", {{"seed", number(908)}, {"weather", weather}, {"command", command},
            {"kind", Value("air")}, {"parts", bomber(detection)}, {"transport", object({{"full", full},
            {"organisation", full}, {"hull", one}, {"air", zero}})},
            {"owners", row({{"tag", Value("ENG")}, {"efficiency", zero}, {"routes", routes}})}});
    };
    check(field(raid(50), "ships_lost") == one && raid(0) == object({}), "airsea_raid");
    {
        const auto vessel = [&](const char* key) {
            return object({{"key", Value(key)}, {"kind", Value("ship")}, {"strength", full}, {"full", full},
                {"organisation", full}, {"hull", one}, {"detection", number(50)}, {"attack", one},
                {"efficiency", one}, {"night_adjustment", zero}, {"priority", one}, {"distance", one}});
        };
        const auto convoy = [&](List raiders, int escorts) {
            const auto routes = row({{"id", one}, {"length", number(5)}, {"ships", one}, {"escorts", number(escorts)}});
            return read("airsea_raid", {{"seed", number(908)}, {"kind", Value("navy")}, {"weather", weather},
                {"parts", list(std::move(raiders))}, {"skill", zero}, {"choice", zero},
                {"transport", vessel("transport")}, {"escort", vessel("escort")},
                {"owners", row({{"tag", Value("ENG")}, {"efficiency", zero}, {"routes", routes}})}});
        };
        const auto raider = vessel("raider");
        const auto beaten = convoy({raider}, 2);
        check(convoy({}, 1) == object({}) && field(beaten, "beaten") == Value(true)
            && field(beaten, "ships_lost") == zero && field(beaten, "escorts_lost") == zero
            && field(beaten, "losses") == object({}), "airsea_raid outmatched");
        const auto fought = convoy({raider, vessel("support")}, 2);
        check(field(fought, "combat") == Value("naval_combat") && field(fought, "beaten") == Value(false)
            && field(fought, "fought") == Value(true) && field(fought, "rounds") == number(5)
            && field(fought, "convoy_strength_raw") == number(300000)
            && std::get<Object>(field(fought, "losses").data).size() == 2, "airsea_raid matched escorts");
    }
    const auto strike = [&](const Value& groups) {
        return read("airsea_bomb_hour", {{"seed", number(908)}, {"weather", weather}, {"command", command},
            {"order", Value("ground_attack")}, {"wings", bomber(50)}, {"levels", object({{"anti_air", zero},
            {"naval_base", zero}})}, {"provincial_aa", zero}, {"groups", groups}});
    };
    const auto defending = row({{"key", Value("second")}, {"kind", Value("regiment")}, {"strength", full},
        {"organisation", full}, {"air", zero}, {"softness", one}});
    const auto result = strike(row({{"kind", Value("division")}, {"based", zero}, {"fighting", zero}, {"parts", defending}}));
    const auto received = field(field(field(result, "losses"), "second"), "hits");
    check(field(result, "stacking") == number(-100), "airsea_bomb_hour includes the first wing");
    if (received != number(102))
        throw std::runtime_error("prepared mission policy: airsea_bomb_hour hits=" + std::to_string(std::get<std::int64_t>(received.data)));
    check(strike(list({})) == object({}), "airsea_bomb_hour empty");
    {
        const auto flight = [&](const char* key, int count, const char* order, bool joined = false, int seaAttack = 0) {
            const bool carrier = std::string(order) == "carrier_protection";
            List wings;
            for (int index = 1; index <= count; ++index)
                wings.push_back(object({{"key", Value(key + std::to_string(index))}, {"kind", Value("wing")},
                    {"strength", full}, {"organisation", full}, {"soft", number(12)}, {"hard", zero}, {"sea", number(seaAttack)},
                    {"strategic", one}, {"efficiency", one}, {"night_adjustment", zero}, {"cag", Value(carrier)}}));
            return object({{"key", Value(key)}, {"owner", Value("CHI")}, {"attackers", list({Value("JAP")})},
                {"defenders", list({})}, {"order", Value(order)}, {"joined", Value(joined)}, {"based", zero},
                {"weather", weather}, {"command", command}, {"wings", list(std::move(wings))},
                {"skill", number(10)}, {"naval_target_chance", zero}, {"observation", row({{"full", Value(true)}})}});
        };
        const auto army = [&](bool withdrawing) {
            return object({{"key", Value("army")}, {"kind", Value("division")}, {"owner", Value("JAP")},
                {"based", zero}, {"fighting", zero}, {"province_aa", one}, {"withdrawing", Value(withdrawing)},
                {"parts", row({{"key", Value("second")}, {"kind", Value("regiment")}, {"strength", full},
                    {"organisation", full}, {"air", number(30)}, {"softness", one}})}});
        };
        const auto battle = [&](List sorties, List groups, Object prior, bool sea = false) {
            return read("airsea_bomb_hour", {{"lead", Value("bomb")}, {"seed", number(908)},
                {"sorties", list(std::move(sorties))}, {"groups", list(std::move(groups))}, {"prior", object(std::move(prior))},
                {"is_sea", number(sea ? 1 : 0)}, {"provincial_aa", zero}, {"destruction_threshold", Value(0.1)},
                {"levels", object({{"anti_air", zero}, {"naval_base", zero}, {"infra", number(8)}, {"industry", number(5)}})},
                {"damage", object({{"infra", number(8000)}, {"industry", number(5000)}})},
                {"buildings", list({object({{"key", Value("infra")}, {"factor", one}, {"maximum", number(10)}}),
                    object({{"key", Value("industry")}, {"factor", one}}), object({{"key", Value("anti_air")}, {"factor", one}})})}});
        };
        const auto lead = flight("bomb", 4, "ground_attack");
        const auto support = flight("fighter", 2, "ground_attack");
        const auto target = army(false);
        check(battle({}, {target}, {}) == object({}) && battle({lead, lead}, {target}, {}) == object({})
            && battle({lead}, {army(true)}, {}) == object({}), "airsea_bomb_hour invalid or withdrawing formations");
        const auto merged = battle({lead, support}, {target}, {});
        check(merged == battle({support, lead}, {target}, {}) && field(merged, "combat") == Value("land_bombing")
            && field(merged, "stacking") == number(-600) && field(merged, "targets") == one
            && field(merged, "attackers") == object({{"bomb", Value("ground_attack")}, {"fighter", Value("ground_attack")}})
            && field(merged, "defenders") == object({{"army", Value(true)}}), "airsea_bomb_hour merged sorties");
        const auto regiment = field(field(merged, "losses"), "second");
        check(field(regiment, "hits") == number(14) && field(regiment, "strength") == number(291)
            && field(merged, "casualties") == object({{"attacker", number(1460)}, {"defender", number(29100)},
                {"sunk", object({})}}), "airsea_bomb_hour flak and manpower settlement");
        const Object prior{{"combat", field(merged, "combat")}, {"defenders", field(merged, "defenders")},
            {"hours", one}, {"surprise", Value(false)}};
        const auto ongoing = flight("bomb", 4, "ground_attack", true);
        const auto late = flight("late", 1, "interdiction");
        const auto reinforced = battle({ongoing, late}, {target}, prior);
        const auto vacated = battle({ongoing, late}, {army(true)}, prior);
        check(field(reinforced, "stacking") == number(-500) && field(field(reinforced, "attackers"), "late") == Value("interdiction")
            && field(vacated, "targets") == zero && field(vacated, "defenders") == object({})
            && field(vacated, "stacking") == number(-400), "airsea_bomb_hour reinforcement requires opposition");
        const auto strategic = battle({flight("bomb", 1, "strategic_bombing"), flight("next", 1, "strategic_bombing")}, {target}, {});
        check(field(strategic, "combat") == Value("ground_bombing") && field(strategic, "targets") == zero
            && field(strategic, "attackers") == object({{"bomb", Value("strategic_bombing")}})
            && std::get<std::int64_t>(field(field(strategic, "damage"), "industry").data) < 5000,
            "airsea_bomb_hour province alone admits no second group");
        const auto fleet = [&](double strength) {
            return object({{"key", Value("fleet")}, {"kind", Value("navy")}, {"owner", Value("JAP")},
                {"based", zero}, {"fighting", zero}, {"motion", Value("idle")}, {"busy", zero}, {"command", command},
                {"parts", row({{"key", Value("ship")}, {"kind", Value("ship")}, {"strength", Value(strength)},
                    {"organisation", full}, {"hull", one}, {"air", zero}, {"night_defence", zero}})}});
        };
        const List naval{flight("bomb", 1, "naval_strike"), flight("deck", 1, "carrier_protection")};
        const auto afloat = battle(naval, {fleet(0.1)}, {}, true);
        const auto sunk = battle(naval, {fleet(0.099)}, {}, true);
        check(field(afloat, "combat") == Value("naval_bombing") && field(afloat, "stacking") == number(-150)
            && field(afloat, "losses") == object({}) && field(field(afloat, "casualties"), "defender") == zero
            && field(field(sunk, "casualties"), "defender") == number(1000)
            && field(field(sunk, "casualties"), "sunk") == object({{"ship", Value(true)}}),
            "airsea_bomb_hour carrier stacking and least strength afloat");
        const auto navalRound = [&](int elapsed) {
            return battle({flight("bomb", 1, "naval_strike", true, 12)}, {fleet(0.1)},
                {{"combat", Value("naval_bombing")}, {"defenders", object({{"fleet", Value(true)}})},
                    {"hours", number(elapsed)}, {"surprise", Value(true)}}, true);
        };
        const auto hit = navalRound(2);
        const auto shipLoss = field(field(hit, "losses"), "ship");
        check(field(hit, "surprise") == Value(true) && field(navalRound(3), "surprise") == Value(false)
            && field(shipLoss, "hits") == one && field(shipLoss, "strength") == full
            && field(hit, "casualties") == field(sunk, "casualties"), "airsea_bomb_hour surprise expires and ship loss caps");
    }
    const auto corridor = [&](int id) {
        return invoke("airsea_pick_corridor", object({{"centre", one}, {"ids", list({one, number(id)})}}), Kind::List);
    };
    const auto selected = corridor(3);
    const auto& waypoints = std::get<List>(selected.data);
    check(waypoints.size() == 6 && waypoints.front() == number(7) && waypoints.back() == number(3)
        && corridor(999999) == list({}), "airsea_pick_corridor");
    const auto site = [&](int id, List links) {
        return object({{"id", number(id)}, {"listed", one}, {"links", list(std::move(links))}, {"transports", number(2)}});
    };
    const auto sites = list({site(1, {number(3), number(2)}), site(2, {one}), site(3, {number(2)})});
    const auto walk = invoke("airsea_area_order", object({{"sites", sites}, {"shape", Value("circle")}, {"centre", one}}), Kind::List);
    const auto step = [&](int slot, int after) { return object({{"slot", number(slot)}, {"after", number(after)}}); };
    check(walk == list({step(0, 2), step(2, 1), step(1, 0)}), "airsea_area_order");
    check(invoke("airsea_bomb_target", object({{"sites", sites}, {"walk", walk},
        {"order", Value("air_convoy_raid")}, {"location", one}}), Kind::Integer) == number(2), "airsea_bomb_target");
    {
        const auto bound = object({{"key", Value("same")}, {"id", one}, {"wings", number(2)}});
        const auto strategicSite = row({{"id", one}, {"enemy", one}, {"industry", number(5000)}, {"anti_air", zero},
            {"producing_raw", object({{"crude_oil", zero}, {"energy", zero}, {"rare_materials", zero}, {"metal", zero}})}});
        const auto slot = [&](int wings) {
            return invoke("airsea_bomb_target", object({{"order", Value("strategic_bombing")}, {"sites", strategicSite},
                {"bound", list({bound, bound})}, {"wings", number(wings)}}), Kind::Integer);
        };
        check(slot(1) == zero && slot(2) == number(-1), "airsea_bomb_target count each incoming group once");
    }

    {
        const auto province = number(513);
        check(read("land_weather_keys", {{"province", province}}) == object({{"page", Value("1")}, {"cell", Value("513")}}),
            "land_weather_keys page boundary");
        const auto terrain = Value("plains");
        const auto forecast = [&](int id) {
            return read("land_combat_weather", {{"province", province}, {"terrain", terrain}, {"winter_effects", Value(0.25)},
                {"cells", row({{"id", number(id)}, {"terrain", terrain}, {"night", Value(true)},
                    {"temperature", number(-3000)}, {"wind", zero}, {"precipitation", number(1000)}})}});
        };
        const auto cold = forecast(513);
        check(field(forecast(512), "available") == Value(false) && field(cold, "available") == Value(true)
            && field(cold, "rain") == number(25) && field(cold, "thermal") == number(150)
            && field(cold, "night") == number(-500) && field(cold, "resource") == Value("fur")
            && field(cold, "rate") == number(250), "land_combat_weather province and winter");
        const auto traits = row({{"offence_modifier", Value(0.2)}, {"night_attack", Value(-0.1)}});
        const auto chain = list({object({{"reach", number(1000)}, {"leaders", list({traits})}}),
            object({{"reach", number(500)}, {"leaders", list({})}})});
        const auto inherited = read("land_command_traits", {{"attacking", Value(true)}, {"chain", chain}, {"terrain", terrain}});
        check(field(inherited, "leader") == number(50) && field(inherited, "night_attack") == number(-25),
            "land_command_traits halve after reach");
        const auto origins = row({{"river", one}, {"sea", zero}, {"land_fort", number(2)},
            {"parts", row({{"width", one}, {"river", Value(0.1)}, {"fort", Value(0.04)}})}});
        const auto effects = read("land_command_effects", {{"attacking", Value(true)}, {"chain", chain},
            {"terrain", terrain}, {"origins", origins}, {"received", list({Value(0.5)})}, {"satisfaction", one}});
        check(field(effects, "supply") == number(-250) && field(effects, "river") == number(-500)
            && field(effects, "fort") == number(-200), "land_command_effects river fort supply");
    }
    {
        const auto opponents = list({list({list({one, number(3)})})});
        check(read("land_experience_enemy", {{"attack", opponents}, {"defence", list({})}})
            == object({{"intensity15", number(1312)}, {"organisation", number(4000)}}), "land_experience_enemy");
        check(read("land_experience_gain", {{"intensity15", zero}, {"roll", one}, {"land", one},
            {"trait", zero}, {"division", one}, {"leader", one}})
            == object({{"unit_milli", number(10)}, {"leader15", number(328)}}), "land_experience_gain fixed point");
        const auto promoted = [&](const Value& gain) {
            return read("land_leader_gain", {{"skill", zero}, {"max_skill", one}, {"experience", number(1000)},
                {"experience15", number(32768000)}, {"gain15", gain}});
        };
        check(field(promoted(zero), "skill") == zero && field(promoted(one), "skill") == one,
            "land_leader_gain strictly above threshold");
        const auto rule = row({{"combat", Value("naval_bombing")}, {"trait", Value("spotter")}, {"source_order", one},
            {"allowed_leader", list({Value("air")})}, {"hours_required", number(4)},
            {"trigger", object({{"is_attacker", Value(true)}, {"is_convoy", Value(false)}})}});
        const auto bank = [&](const Value& progress, bool convoy) {
            return read("commander_trait_count", {{"combat", Value("naval_bombing")}, {"kind", Value("air")},
                {"is_attacker", Value(true)}, {"is_convoy", Value(convoy)}, {"current_hour", number(7)},
                {"duration", number(2)}, {"traits", list({})}, {"progress", progress}, {"rules", rule}});
        };
        const auto partial = field(bank(object({}), false), "progress");
        const auto earned = bank(partial, false);
        check(partial == object({{"naval_bombing:spotter", number(50000)}})
            && field(bank(partial, true), "progress") == partial && field(earned, "duration") == zero
            && field(earned, "traits") == list({Value("spotter")}), "commander_trait_count bank only qualifying hours");
    }
    {
        const auto side = [&](bool attacking) {
            return object({{"is_attacker", Value(attacking)}, {"skill", number(attacking ? 1 : 2)},
                {"skill_advantage", number(attacking ? -1 : 1)}, {"aggressiveness", zero}});
        };
        const auto tactics = list({
            object({{"source_key", Value("attack")}, {"base", one}, {"attacker", Value(0.25)},
                {"trigger", object({{"is_attacker", Value(true)}})}, {"countered_by", Value("delay")}}),
            object({{"source_key", Value("delay")}, {"base", one}, {"defender", Value(0.1)},
                {"trigger", object({{"is_attacker", Value(false)}})}})
        });
        const auto pick = [&](int condition, int roll) {
            return read("land_tactics_pick", {{"attacker", side(true)}, {"defender", side(false)}, {"tactics", tactics},
                {"doctrines", row({{"effects", list({zero, one})}, {"attacker_level", zero}, {"defender_level", one}})},
                {"counter_advantage", number(500)}, {"aggression_impact", zero}, {"surprise_chance", number(250)},
                {"first_condition", zero}, {"first_roll", zero}, {"second_condition", number(condition)}, {"second_roll", number(roll)}});
        };
        const auto surprise = pick(249, -1);
        const auto normal = pick(250, 7);
        const auto resumed = read("land_tactics_pick", {{"pending", field(pick(250, -1), "pending")},
            {"second_condition", number(250)}, {"second_roll", number(7)}});
        check(field(surprise, "surprise_taken") == Value(true) && field(surprise, "defender_roll") == number(-1)
            && field(normal, "surprise_taken") == Value(false) && field(normal, "attacker_countered") == Value(true)
            && field(normal, "defender_weight") == number(3000) && field(normal, "attacker") == zero
            && field(normal, "defender") == full && normal == resumed, "land_tactics_pick surprise counter and resume");
    }
}

}
