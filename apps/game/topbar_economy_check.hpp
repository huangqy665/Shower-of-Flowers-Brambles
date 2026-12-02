#pragma once

#include <cmath>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <variant>

#include "../native_world_inspector.hpp"
#include "fixed_point.hpp"
#include "gui_data.hpp"

namespace dillen::apps {

class TopbarEconomyCheck
{
    using Value = NativeWorldInspector::Value;
    using Data = presentation::gui::GuiDataRegistry;

    static std::optional<double> Numeric(const Value* value)
    {
        if (!value) return {};
        if (const auto* decimal = std::get_if<double>(&value->data)) return *decimal;
        if (const auto* integer = std::get_if<std::int64_t>(&value->data)) return static_cast<double>(*integer);
        return {};
    }

    static std::string Fixed(double value, int precision)
    {
        std::ostringstream result;
        result.imbue(std::locale::classic());
        result << std::fixed << std::setprecision(precision) << value;
        return result.str();
    }

    static std::string CutRaw(std::int64_t raw, int places)
    {
        const int scale = places == 0 ? 1 : places == 1 ? 10 : 100;
        return Fixed(static_cast<double>(raw / (1000 / scale)) / scale, places);
    }

    static double StoredRatio(double numerator, double denominator)
    {
        const auto left = kernel::DecimalToInternal(numerator), right = kernel::DecimalToInternal(denominator);
        double stored = 0;
        if (left && right)
        {
            const auto quotient = kernel::FixedDivide(left.scaled, right.scaled);
            if (quotient && kernel::InternalToStorage(quotient.scaled, stored)) return stored;
        }
        throw std::runtime_error("invalid economy decimal projection");
    }

public:
    static std::string Validate(const NativeWorldInspector& inspector, kernel::EntityId country,
        const Data& data, const std::string& tag)
    {
        std::string monthlyProof;
        const auto check = [&](bool passed, const std::string& reason) {
            if (!passed) throw std::runtime_error("topbar economy " + tag + ": " + reason + monthlyProof);
        };
        const auto field = [&](const char* name) { return inspector.Field(country, "dillen.country.daily", name); };
        const auto* receipt = field("economy_readings");
        const auto member = [&](const char* name) { return inspector.Member(receipt, name); };
        const auto raw = [&](const char* name) -> std::int64_t {
            const auto* entry = member(name);
            const auto* number = entry ? std::get_if<std::int64_t>(&entry->data) : nullptr;
            check(number != nullptr, std::string("missing integer evidence: ") + name);
            return *number;
        };
        check(inspector.Text(inspector.Field(country, "dillen.country.identity", "source_tag")) == tag
            && data.ResolveText("app.player") == tag, "wrong country published");
        check(inspector.Text(member("source")) == "native_economy_receipts" && member("missing"),
            "no economy receipt; check opening programs");
        check(data.ResolveBool("player.economy_calendar_day.available")
            && data.ResolveNumber("player.economy_calendar_day") == raw("day"), "stale economy receipt");
        const auto* sources = field("economy_sources");
        check(Numeric(inspector.Member(sources, "day")) == Numeric(member("day")), "owner modifier phase missing or stale");
        if (member("reinforcement_unit_gaps"))
            check((raw("reinforcement_unit_gaps") == 0) == (member("manpower_need") != nullptr), "NEED readiness");
        const bool hasMonthly = member("manpower_annual_raw") != nullptr;
        check((member("manpower_monthly_raw") != nullptr) == hasMonthly && (member("manpower_monthly") != nullptr) == hasMonthly,
            "annual, raw monthly and decimal monthly readiness differ");
        check(data.Find("player.manpower_monthly_raw.available") && data.ResolveBool("player.manpower_monthly_raw.available") == hasMonthly,
            "raw MONTHLY query readiness");
        const auto* journal = field("production_spending");
        const auto ledgerInteger = [&](const Value* object, const std::string& key) -> std::int64_t {
            const auto* entry = inspector.Member(object, key);
            const auto* number = entry ? std::get_if<std::int64_t>(&entry->data) : nullptr;
            check(number != nullptr, std::string("missing ledger integer: ") + key);
            return *number;
        };
        if (Numeric(inspector.Member(journal, "day")) == Numeric(member("day"))
            && inspector.Member(journal, "reinforcement_used_raw"))
            check(member("manpower_used") != nullptr, "current reinforcement spending lost");
        if (inspector.Text(field("capacity_known")) == "yes" && Numeric(field("available_ic")) == 0.0)
            check(Numeric(member("ic_wasted")) == 0.0, "verified zero capacity must waste zero");

        struct Binding { const char* reading; const char* token; const char* query; const char* gate; };
        const Binding bindings[] = {
            {"manpower", "NEED", "manpower_need", nullptr}, {"manpower", "USED", "manpower_used", nullptr},
            {"manpower", "MONTHLY", "manpower_monthly", nullptr}, {"manpower", "BASE", "manpower_base", nullptr},
            {"dissent", "CHANGE", "dissent_change", nullptr}, {"ic", "WASTED", "ic_wasted", nullptr},
            {"ic", "BASE", "ic_base", "base_ic_known"}, {"ic", "AVAILABLE", "ic_available", "capacity_known"}
        };
        std::size_t known = 0;
        std::ostringstream detail;
        for (const auto& binding : bindings)
        {
            const std::string name = binding.query, query = "player." + name;
            const std::string tooltip = std::string("topbar.") + binding.reading + ".tooltip";
            const std::string token = tooltip + "." + binding.token;
            const auto* authority = binding.gate
                ? (inspector.Text(field(binding.gate)) == "yes" ? field(name == "ic_base" ? "base_ic" : "available_ic") : nullptr)
                : member(binding.query);
            const auto number = Numeric(authority);
            const auto* gap = binding.gate ? nullptr : inspector.Member(member("missing"), binding.query);
            if (!binding.gate) check(number.has_value() != (gap != nullptr), name + " lacks a value or an explicit gap");
            if (binding.gate && inspector.Text(field(binding.gate)) == "yes") check(number.has_value(), name + " ready without value");
            const bool available = number.has_value();
            const char* rawKey = name == "manpower_need" ? "manpower_need_raw" : name == "manpower_used" ? "manpower_used_raw"
                : name == "dissent_change" ? "dissent_change_q15" : nullptr;
            if (rawKey)
            {
                const std::string rawQuery = std::string("player.") + rawKey;
                check((member(rawKey) != nullptr) == available && data.Find(rawQuery + ".available")
                    && data.ResolveBool(rawQuery + ".available") == available, rawQuery + " readiness");
                if (available)
                {
                    const auto* item = data.Find(rawQuery);
                    const auto* fromQuery = item ? std::get_if<std::int64_t>(item) : nullptr;
                    check(fromQuery && *fromQuery == raw(rawKey), rawQuery + " differs from exact receipt");
                }
            }
            const auto status = data.ResolveText(query + ".status");
            check(status == "ok" || (!available && (status == "empty" || status == "missing")), query + ": " + status);
            check(data.Find(query + ".available") && data.ResolveBool(query + ".available") == available, query + " availability");
            check(data.Find(token + ".available") && data.ResolveBool(token + ".available") == available, token + " availability");
            const auto shown = data.ResolveText(token), full = data.ResolveText(tooltip);
            check(!shown.empty() && full.find(shown) != std::string::npos
                && full.find('$') == std::string::npos, token + " not rendered through native CSV");
            detail << ' ' << binding.reading << '.' << binding.token << '=';
            if (!available)
            {
                check(shown == "—", token + " substituted a number for missing evidence");
                detail << "unknown(" << (binding.gate ? std::string(binding.gate) : inspector.Text(gap)) << ')';
                continue;
            }
            ++known;
            const double value = *number;
            check(std::isfinite(value) && data.ResolveNumber(query) == value, query + " differs from world");
            std::string expected;
            if (name == "manpower_need" || name == "manpower_used")
            {
                const auto amount = raw(rawKey);
                expected = CutRaw(amount, member("manpower_need_raw") && raw("manpower_need_raw") >= 10000 ? 1 : 2);
                check(amount >= 0 && value == StoredRatio(static_cast<double>(amount), 1000),
                    name + ": raw=" + std::to_string(amount) + " decimal=" + Fixed(value, 2));
                if (name == "manpower_need") check(raw("reinforcement_unit_gaps") == 0, "partial roster published as NEED");
                else
                {
                    const auto source = inspector.Text(member("manpower_used_source"));
                    if (source == "applied_day_ledger")
                    {
                        const auto* ledger = field("production_spending");
                        check(Numeric(inspector.Member(ledger, "day")) == Numeric(member("day"))
                            && ledgerInteger(ledger, "reinforcement_used_raw") == amount, "USED is not today's raw manpower spending");
                        if (inspector.Text(inspector.Member(ledger, "source")) == "bookmark_zero_budget_preview")
                            check(amount == 0 && ledgerInteger(ledger, "reinforcement_spent_raw") == 0,
                                "zero-budget opening reinforcement was charged");
                    }
                    else check(amount == 0 && source == "zero_reinforcement_allocation", "USED lacks spending or a zero proof");
                }
            }
            else if (name == "manpower_monthly")
            {
                const auto annual = raw("manpower_annual_raw"), monthly = raw("manpower_monthly_raw");
                const auto gaps = raw("manpower_province_gaps"), expectedMonthly = annual / 12;
                const auto* published = data.Find("player.manpower_monthly_raw");
                const auto* publishedRaw = published ? std::get_if<std::int64_t>(published) : nullptr;
                monthlyProof = " [annual_raw=" + std::to_string(annual) + " expected_monthly_raw=" + std::to_string(expectedMonthly)
                    + " monthly_raw=" + std::to_string(monthly) + " query_raw=" + (publishedRaw ? std::to_string(*publishedRaw) : "missing")
                    + " decimal=" + Fixed(value, 2) + " province_gaps=" + std::to_string(gaps) + "]";
                check(gaps == 0 && monthly == expectedMonthly, "MONTHLY is not a twelfth of complete annual manpower");
                check(publishedRaw && *publishedRaw == monthly, "raw MONTHLY query differs from receipt");
                const auto cents = monthly / 10 + (monthly % 10 >= 5) - (monthly % 10 <= -5);
                check(value == cents / 100.0, "decimal MONTHLY is not the storage projection of its thousandths");
                expected = CutRaw(monthly, 1);
            }
            else if (name == "manpower_base")
            {
                const auto maximum = raw("manpower_max_raw"), modifier = raw("manpower_modifier_raw"), technology = raw("manpower_tech_raw");
                const auto fullModifier = Numeric(inspector.Member(sources, "global_manpower_modifier"));
                const auto gain = Numeric(inspector.Member(inspector.Field(country, "dillen.country.technology", "scalars"), "manpower_gain"));
                check(fullModifier.has_value() && gain.has_value(), "BASE has no country modifier or technology");
                const double factor = (1.0 + *fullModifier) + *gain;
                const auto* ceiling = inspector.Member(field("manpower_ceiling"), "raw");
                check(ceiling && std::get_if<std::int64_t>(&ceiling->data) && std::get<std::int64_t>(ceiling->data) == maximum
                    && maximum >= 1000 && modifier == std::llround(*fullModifier * 1000) && technology == std::llround(*gain * 1000)
                    && factor != 0, "BASE raw inputs disagree with the ceiling, modifier or technology");
                const auto baseProjection = StoredRatio(StoredRatio(static_cast<double>(maximum), 2000), factor);
                check(value == baseProjection, "BASE decimal: expected " + Fixed(baseProjection, 2) + ", got " + Fixed(value, 2)
                    + " max_raw=" + std::to_string(maximum) + " modifier_raw=" + std::to_string(modifier) + " tech_raw=" + std::to_string(technology));
                const auto single = [](std::int64_t amount) { return static_cast<float>(static_cast<float>(amount) / 1000.0); };
                const float divisor = (single(modifier) + 1.0f) + single(technology);
                check(divisor != 0.0f, "manpower display divisor is zero");
                expected = Fixed(static_cast<float>(static_cast<double>(single(maximum) * 0.5f) / divisor), 3);
            }
            else if (name == "dissent_change")
            {
                const auto demand = raw("dissent_demand_milli"), share = raw("consumer_goods_q15");
                const auto delta = demand * 32768 / 1000 - share + raw("dissent_modifier_raw") * 32768 / 1000;
                check(demand >= 10 && demand <= 990 && share >= 0 && share <= 32768 && raw(rawKey) == delta
                    && StoredRatio(static_cast<double>(delta), 32768) == value,
                    "CHANGE: expected_q15=" + std::to_string(delta) + " raw_q15=" + std::to_string(raw(rawKey)) + " decimal=" + Fixed(value, 2));
                expected = std::string(delta > 0 ? "§R" : delta < 0 ? "§G" : "§Y") + Fixed(delta / 32768.0, 2) + "§W";
            }
            else if (name == "ic_wasted")
                expected = std::to_string(member("wasted_min_raw") ? raw("wasted_min_raw") / 1000 : 0);
            else expected = Fixed(std::trunc(value), 0);
            check(shown == expected, token + ": expected " + expected + ", got " + shown);
            detail << shown;
        }
        if (member("wasted_min_raw") || member("wasted_max_raw"))
        {
            const auto lower = raw("wasted_min_raw"), upper = raw("wasted_max_raw");
            const auto wasted = Numeric(member("ic_wasted"));
            check(lower >= 0 && lower <= upper && (lower / 1000 == upper / 1000) == wasted.has_value()
                && (!wasted || *wasted == lower / 1000), "WASTED is not uniquely determined by spending");
            const auto* initial = inspector.Field(country, "dillen.country.startup_supplies", "allocation");
            const auto* live = inspector.Field(country, "dillen.country.supply", "allocation");
            const auto* playerBudget = inspector.Member(live, "ic_budget");
            const auto* anchor = inspector.Field(country, "dillen.country.startup_production", "anchor");
            const auto* seeds = inspector.Member(inspector.Member(anchor, "budget_seed"), "ic");
            const auto share = [&](const std::string& category) -> std::int64_t {
                const auto key = category + "_q15";
                if (playerBudget)
                {
                    const auto* entry = inspector.Member(playerBudget, key);
                    const auto* units = entry ? std::get_if<std::int64_t>(&entry->data) : nullptr;
                    check(units && *units >= 0 && *units <= 32768, "invalid committed IC share: " + category);
                    return *units;
                }
                auto amount = Numeric(inspector.Member(initial, key));
                if (category == "production" && inspector.Member(seeds, key))
                {
                    const auto current = Numeric(inspector.Field(country, "dillen.country.projects", "production_share"));
                    if (amount && current && *current >= 0 && *current <= 1 && *current != StoredRatio(*amount, 32768))
                        amount = std::floor(*current * 32768);
                }
                if (Numeric(inspector.Member(live, "day")) == Numeric(member("day")) && inspector.Member(live, key))
                    amount = Numeric(inspector.Member(live, key));
                check(amount && *amount >= 0 && *amount <= 32768, "missing actual slider: " + category);
                return static_cast<std::int64_t>(*amount);
            };
            const auto capacity = Numeric(field("available_ic"));
            check(capacity && *capacity > 0, "spending bounds without positive IC");
            const auto ic = static_cast<std::int64_t>(*capacity), consumer = share("consumer_goods");
            std::int64_t low = consumer * ic * 1000 / 32768 - (consumer * 1000 / 32768) * ic, high = low;
            for (const std::string category : {"production", "reinforcement", "upgrade"})
            {
                const auto given = share(category) * ic * 1000 / 32768;
                std::optional<double> spent;
                if (Numeric(inspector.Member(journal, "day")) == Numeric(member("day")))
                    spent = Numeric(inspector.Member(journal, category + "_spent_raw"));
                if (!spent && category == "upgrade"
                    && Numeric(inspector.Field(country, "dillen.country.modernization", "budget_day")) == Numeric(member("day"))
                    && inspector.Text(inspector.Field(country, "dillen.country.modernization", "allocation_source")) != "uninitialized")
                    spent = Numeric(inspector.Field(country, "dillen.country.modernization", "spent_raw"));
                if (!spent && category == "reinforcement" && Numeric(inspector.Member(journal, "day")) == Numeric(member("day"))
                    && inspector.Member(journal, "no_reinforcement_work")
                    && Numeric(inspector.Member(journal, "reinforcement_used_raw")) == 0.0) spent = 0;
                if (spent)
                {
                    check(*spent >= 0, "negative " + category + " spending");
                    const auto unused = given - static_cast<std::int64_t>(*spent);
                    if (unused > 0) { low += unused; high += unused; }
                }
                else high += given;
            }
            check(low == lower && high == upper, "WASTED: expected raw bounds " + std::to_string(low) + ".." + std::to_string(high)
                + ", receipt " + std::to_string(lower) + ".." + std::to_string(upper));
        }
        else if (member("ic_wasted"))
            check(inspector.Text(field("capacity_known")) == "yes" && Numeric(field("available_ic")) == 0.0
                && Numeric(member("ic_wasted")) == 0.0, "WASTED has no spending or zero-IC proof");
        const auto* settlement = field("economy_settlement");
        const auto today = raw("day");
        for (const std::string name : {"manpower", "dissent"})
        {
            const auto* actual = name == "manpower"
                ? inspector.Member(inspector.Field(country, "dillen.country.stockpiles", "amounts"), "manpower")
                : inspector.Field(country, "dillen.country.sentiment", "dissent");
            const auto balance = Numeric(actual);
            const auto query = "player." + name;
            check(data.ResolveBool(query + ".available") == balance.has_value()
                && (!balance || data.ResolveNumber(query) == *balance), query + " does not read the world balance");
            const auto* stamp = inspector.Member(settlement, name + "_attempt_day");
            if (!stamp || ledgerInteger(settlement, name + "_attempt_day") != today)
            {
                check(inspector.Text(inspector.Field(country, "dillen.country.lifecycle", "active")) != "yes"
                    || Numeric(field("day_updates")) == 0.0, name + " daily settlement not attempted");
                continue;
            }
            const char* rateKey = name == "manpower" ? "manpower_monthly_raw" : "dissent_change_q15";
            const auto status = inspector.Text(inspector.Member(settlement, name + "_status"));
            if (status != "applied")
            {
                check((!member(rateKey) || !balance || *balance < 0)
                    && status == (name == "manpower" ? "missing_monthly_rate_or_stock" : "missing_consumer_delta_or_sentiment"),
                    name + " settlement missing despite evidence");
                continue;
            }
            const auto before = ledgerInteger(settlement, name + "_before_raw"), after = ledgerInteger(settlement, name + "_after_raw");
            const auto rate = raw(rateKey);
            std::int64_t change = 0;
            if (name == "manpower")
            {
                const auto days = ledgerInteger(settlement, "manpower_days_in_month");
                check(days > 0, "no calendar month length");
                change = rate > 0 ? rate / days : 0;
            }
            else
            {
                const auto product = rate * 1000;
                change = product / 32768 - (product % 32768 < 0);
            }
            const auto posted = Numeric(inspector.Member(settlement, name + "_posted"));
            check(ledgerInteger(settlement, name + "_day") == today && ledgerInteger(settlement, name + "_rate_raw") == rate
                && ledgerInteger(settlement, name + "_delta_raw") == change && before >= 0
                && after == (before + change > 0 ? before + change : 0)
                && posted && *posted == StoredRatio(static_cast<double>(after), 1000), name + " daily posting disagrees with raw evidence");
            detail << ' ' << name << ".posted_raw=" << before << (change < 0 ? "" : "+") << change << "->" << after;
        }
        return "PLAYER_TOPBAR_ECONOMY " + tag + " known=" + std::to_string(known) + "/8 incomplete="
            + (known == 8 ? "no" : "yes") + detail.str() + monthlyProof;
    }
};

}
