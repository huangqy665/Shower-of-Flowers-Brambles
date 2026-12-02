#pragma once

#include "economy_panels.hpp"

namespace dillen::apps {

inline bool CheckProductionIcRules()
{
    using Budget = ProductionIcBudget;
    const Budget::Slots opening{0, 8192, 8192, 8192, 4096, 4096};
    Budget group;
    if (!group.Load(100000, opening, 0, 0) || !group.Move(2, 55000)
        || group.amounts != Budget::Slots{0, 17500, 55000, 17500, 5000, 5000}) return false;
    if (!group.Load(100000, opening, 1 << Budget::ScreenRow(3), 0) || !group.Move(2, 90000)
        || group.amounts[2] != 75000 || group.amounts[3] != 25000 || group.Encode()[3] != opening[3]
        || group.Move(3, 0) || Budget::Sum(group.amounts) != group.total) return false;
    if (!group.Load(100000, opening, 63 ^ (1 << Budget::ScreenRow(2)), 0) || group.Move(2, 0)) return false;
    if (!group.Load(0, opening, 0, 0) || group.Move(2, 1000) || group.Encode() != opening) return false;
    if (!group.Load(123000, Budget::Slots{512, 8000, 8000, 8000, 4000, 4253}, 0, 0)
        || group.amounts[0] != 0 || Budget::Sum(group.amounts) != group.total || group.Move(0, 10000)) return false;
    for (int slot = 0; slot < Budget::count; ++slot)
        for (const auto requested : {std::int64_t{-1}, std::int64_t{74567}, std::int64_t{300000}})
        {
            group.Move(slot, requested);
            const auto stored = group.Encode();
            if (!Budget::Valid(stored) || Budget::scale - Budget::Sum(stored) >= Budget::count
                || Budget::Sum(group.amounts) != group.total) return false;
        }
    return !group.Load(1000, Budget::Slots{0, 0, 0, 0, 1, 32768}, 0, 0)
        && !group.Load(1000, Budget::Slots{0, 0, 0, -1, 0, 32768}, 0, 0);
}

struct ProductionIcReceipt
{
    ProductionIcBudget::Slots shares{};
    std::int64_t remainder = 0, locks = 0;
    bool operator==(const ProductionIcReceipt& other) const
    { return shares == other.shares && remainder == other.remainder && locks == other.locks; }
};

inline bool CheckProductionIcLayout(const PlayerFrontend& frontend, bool expectThumb, std::string& issue)
{
    using Widget = presentation::gui::GuiResolvedWidget;
    const auto widget = [&](const char* name, int row) -> const Widget* {
        for (const auto& item : frontend.Widgets())
            if (item.visible && item.definition && item.definition->name == name
                && (row < 0 || (item.listName == "production_ic" && item.listIndex == row
                    && item.listItemId == static_cast<std::uint64_t>(ProductionIcBudget::count - row)))) return &item;
        return nullptr;
    };
    issue.clear();
    const auto* panel = widget("country_production", -1);
    if (!panel) { issue = "Production window is not visible"; return false; }
    for (int row = 0; row < ProductionIcBudget::count; ++row)
    {
        const auto* bar = widget("actual_slider", row);
        const auto* track = widget("ds_TrackButton", row);
        const auto* thumb = widget("ds_SliderButton", row);
        const auto* less = widget("ds_upButton", row);
        const auto* more = widget("ds_downButton", row);
        const auto hasText = [&](const char* name, const char* source) {
            return std::any_of(frontend.extraText.begin(), frontend.extraText.end(), [&](const auto& label) {
                return label.listName == "production_ic" && label.listIndex == row && label.definition
                    && label.definition->name == name && label.definition->textSource == source && !label.text.empty();
            });
        };
        if (!bar || !track || !less || !more || (expectThumb && !thumb)
            || bar->rect.x != panel->rect.x + 847 || bar->rect.y != panel->rect.y + 146 + 55 * row
            || bar->rect.width != 180 || less->rect.width != 16 || more->rect.width != 16
            || track->rect.x != less->rect.x + 16 || track->rect.width != 148 || track->rect.x + 148 != more->rect.x
            || (thumb && (thumb->rect.width != 24 || thumb->rect.x < track->rect.x || thumb->rect.x > track->rect.x + 124))
            || !hasText("title", "economy.ic_title") || !hasText("value", "economy.ic_amount") || !hasText("need", "economy.ic_need"))
        { issue = "Native IC geometry, identity or text binding differs at row " + std::to_string(row); return false; }
    }
    return true;
}

inline std::optional<ProductionIcReceipt> ReadProductionIcReceipt(const host::StandaloneSession& session, kernel::EntityId player)
{
    using Budget = ProductionIcBudget;
    using Value = kernel::MechanismValue;
    if (!session.IsReady()) return {};
    const auto snapshot = session.Runtime().AcquireQuerySnapshot();
    const auto field = [&](const char* component, const char* name) -> const Value* {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, name);
        return slot ? snapshot->Components().FindField(player, type, *slot) : nullptr;
    };
    const auto member = [](const Value* value, const char* name) -> const Value* {
        const auto* object = value ? std::get_if<Value::Object>(&value->data) : nullptr;
        if (!object) return nullptr;
        const auto found = object->find(name);
        return found == object->end() ? nullptr : &found->second;
    };
    const auto number = [](const Value* value) -> std::optional<std::int64_t> {
        if (value) if (const auto* integer = std::get_if<std::int64_t>(&value->data)) return *integer;
        return {};
    };
    const auto* live = field("dillen.country.supply", "allocation");
    const auto* budget = member(live, "ic_budget");
    ProductionIcReceipt result;
    for (int slot = 0; slot < Budget::count; ++slot)
    {
        const auto share = number(member(budget, Budget::keys[slot]));
        if (!share || number(member(live, Budget::keys[slot])) != share) return {};
        result.shares[slot] = *share;
    }
    const auto residual = number(member(live, "remainder_q15"));
    if (!Budget::Valid(result.shares) || !residual || *residual != Budget::scale - Budget::Sum(result.shares)) return {};
    result.remainder = *residual;
    if (const auto* value = member(live, "ic_slider_locks"))
    {
        const auto mask = number(value);
        if (!mask || *mask < 0 || *mask >= 64) return {};
        result.locks = *mask;
    }
    for (int slot : {2, 3})
    {
        const auto* value = slot == 2 ? field("dillen.country.projects", "production_share") : member(live, "supplies_share");
        const auto* decimal = value ? std::get_if<double>(&value->data) : nullptr;
        if (!decimal || production_ic_detail::ProjectedShare(result.shares[slot]) != *decimal) return {};
    }
    return result;
}

}
