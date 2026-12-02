#pragma once

#include "war_statistics_panel.hpp"

namespace dillen::apps {

struct WarStatisticsExpectation
{
    std::string tab = "naval";
    int duration = 1;
    std::optional<kernel::EntityId> receiptOwner;
    std::map<std::string, std::string> exactText;
};

template<class Capture>
void CheckWarStatisticsPanel(PlayerFrontend& ui, const host::StandaloneSession& session, kernel::EntityId player,
    Capture&& capture, const WarStatisticsExpectation& expected = {})
{
    namespace gui = presentation::gui;
    using Id = kernel::EntityId;
    constexpr auto list = "listbox_countries";
    const auto require = [](bool condition, const std::string& what) {
        if (!condition) throw std::runtime_error("War statistics check: " + what);
    };
    const auto before = session.Runtime().AcquireQuerySnapshot();
    require(before && before->IsPublished(), "no published world");
    const war_statistics::Reading reading{session, *before};
    require(reading.Is(player, kernel::StableEntityTypeId("dillen.country")), "invalid player");
    const auto& assets = session.PresentationAssets();
    const auto asset = std::find_if(assets.begin(), assets.end(), [](const auto& entry) {
        return entry.canonicalName == "dillen.presentation.war_statistics.controls";
    });
    require(asset != assets.end(), "display asset missing");
    const auto widget = [&](const std::string& name, Id item = {}) -> const gui::GuiResolvedWidget* {
        for (const auto& node : ui.Widgets())
            if (node.visible && node.definition && node.definition->name == name &&
                (!item || (node.listName == list && node.listItemId == item.value))) return &node;
        return nullptr;
    };
    const auto click = [&](const std::string& name, Id item = {}) {
        ui.Layout();
        const auto* target = widget(name, item);
        require(target && target->enabled && !target->definition->actions.onClick.empty(), "no enabled button: " + name);
        auto rect = target->rect;
        if (target->hasClipRect)
        {
            const auto& clip = target->clipRect;
            const int right = std::min(rect.x + rect.width, clip.x + clip.width), bottom = std::min(rect.y + rect.height, clip.y + clip.height);
            rect.x = std::max(rect.x, clip.x); rect.y = std::max(rect.y, clip.y);
            rect.width = right - rect.x; rect.height = bottom - rect.y;
        }
        require(rect.width > 0 && rect.height > 0, "button clipped: " + name);
        const int horizontal = rect.x + rect.width / 2, vertical = rect.y + rect.height / 2;
        const auto* definition = target->definition;
        ui.Press(horizontal, vertical);
        const auto& pressed = ui.Input().pressedSnapshot;
        const bool matched = pressed.definition == definition && (!item || pressed.listItemId == item.value);
        ui.Release(horizontal, vertical);
        require(matched, "real pointer hit a different widget: " + name);
        ui.Layout();
    };
    const auto label = [&](const std::string& name, Id item = {}) -> const gui::GuiTextCommand* {
        for (const auto& text : ui.extraText)
            if (text.definition && (text.definition->name == name || text.listName == name) &&
                (!item || text.listItemId == item.value)) return &text;
        return nullptr;
    };
    const auto frame = [&](const std::string& name, int expectedFrame, Id item = {}) {
        const auto* node = widget(name, item);
        require(node && node->sourcedFrame == expectedFrame, "incorrect frame: " + name);
    };
    const auto checkReceipt = [&](const std::string& domain) {
        const auto* note = label("swm.receipt");
        if (!note) return;
        const Id source{note->listItemId};
        const war_statistics::Clock clock(reading);
        std::string text;
        const auto fill = [&](std::string token, const std::string& value) {
            const auto at = text.find(token);
            require(at != std::string::npos, "missing token in receipt asset: " + token);
            text.replace(at, token.size(), value);
        };
        if (domain == "naval")
        {
            constexpr auto component = "dillen.country.convoys";
            const auto* raid = war_statistics::As<war_statistics::Value::Object>(reading.Get(source, component, "last_settlement"));
            const auto field = [&](const char* name) { return war_statistics::Member(raid, name); };
            const auto* status = war_statistics::As<std::string>(field("state"));
            const auto* sequence = war_statistics::As<std::int64_t>(field("sequence"));
            const auto* watermark = war_statistics::As<std::int64_t>(reading.Get(source, component, "last_settlement_sequence"));
            const auto* date = war_statistics::As<std::int64_t>(field("units"));
            const auto* ships = war_statistics::As<std::int64_t>(field("ships_lost")), *escorts = war_statistics::As<std::int64_t>(field("escorts_lost"));
            const auto* tag = war_statistics::As<std::string>(reading.Get(source, "dillen.country.identity", "source_tag"));
            require(status && *status == "committed" && sequence && watermark && *watermark == *sequence && date && ships && escorts && tag,
                "naval display lacks its committed country settlement");
            text = asset->properties.at("convoy_receipt");
            fill("$VICTIM$", war_statistics::Local(ui, *tag)); fill("$DATE$", clock.Date(*date));
            fill("$SHIPS$", std::to_string(*ships)); fill("$ESCORTS$", std::to_string(*escorts));
            if (*ships == 0) { text += asset->properties.at("convoy_transport_delta"); fill("$DELTA$", "0"); }
            if (const auto impact = war_statistics::RecordedRaidImpact(reading, source, *sequence, *date))
            { text += asset->properties.at("convoy_impact"); fill("$IMPACT$", war_statistics::Number(*impact)); }
        }
        else
        {
            constexpr auto component = "dillen.battle.resolution";
            const auto* state = war_statistics::As<std::string>(reading.Get(source, component, "record_state"));
            const auto* date = war_statistics::As<std::int64_t>(reading.Get(source, component, "record_completed_units"));
            const auto* attacker = war_statistics::As<double>(reading.Get(source, component, "attacker_actual_loss"));
            const auto* defender = war_statistics::As<double>(reading.Get(source, component, "defender_actual_loss"));
            require(domain == "land" && state && *state == "complete" && date && attacker && defender, "not a completed land record");
            text = asset->properties.at("land_receipt");
            fill("$DATE$", clock.Date(*date)); fill("$ATT$", war_statistics::Number(*attacker)); fill("$DEF$", war_statistics::Number(*defender));
        }
        require(note->text == text, "display disagrees with the published receipt quantities or units");
    };
    const auto sides = [&](Id war, const char* relation) {
        std::set<Id> countries;
        const auto& edges = before->Relations();
        for (const auto link : edges.Outgoing(kernel::StableRelationTypeId(relation), war))
            if (const auto* edge = edges.Find(link); edge && reading.Is(edge->target, kernel::StableEntityTypeId("dillen.country")))
                countries.insert(edge->target);
        return countries;
    };
    std::set<Id> liveOpponents;
    for (const auto war : before->Entities().FindByType(kernel::StableEntityTypeId("dillen.war")))
    {
        const auto attackers = sides(war, "dillen.war.attacker"), defenders = sides(war, "dillen.war.defender");
        if (attackers.count(player) == defenders.count(player)) continue;
        const auto& own = attackers.count(player) ? attackers : defenders;
        for (const auto enemy : attackers.count(player) ? defenders : attackers)
            if (!own.count(enemy)) liveOpponents.insert(enemy);
    }
    const auto checkRows = [&](const std::string& selection) {
        std::set<Id> shown;
        for (const auto& node : ui.Widgets())
        {
            if (!node.visible || !node.definition || node.listName != list || node.definition->type != gui::WidgetType::Checkbox) continue;
            const Id enemy{node.listItemId};
            const bool live = liveOpponents.count(enemy) != 0;
            require(enemy != player && shown.insert(enemy).second, "self or duplicate country row");
            require(node.definition->name == (live ? "background_button_present" : "background_button_past"), "row disagrees with war membership");
            require(node.sourcedFrame == ((selection == "all" || (selection == "present" && live)) ? 2 : 1), "wrong row selection");
            const auto* tag = war_statistics::As<std::string>(reading.Get(enemy, "dillen.country.identity", "source_tag"));
            const auto* country = label("country", enemy), *begin = label("date_begin", enemy), *end = label("date_end", enemy);
            require(country && (!tag || country->text == war_statistics::Local(ui, *tag)) && begin && end, "missing country or record dates");
            require(!begin->text.empty() && !end->text.empty() && begin->text.find("$DATE$") == std::string::npos &&
                end->text.find("$DATE$") == std::string::npos, "unresolved native date label");
            if (live) require(end->text.find(war_statistics::Local(ui, "SWM_RECORDS_TODAY")) != std::string::npos, "live record does not end today");
        }
        require(liveOpponents.empty() || !shown.empty(), "live opponents but no native rows");
        return shown;
    };
    ui.Layout();
    const auto* opener = widget("swm_open");
    require(opener && opener->definition->actions.onClick == WarStatisticsPanel::Action &&
        opener->definition->spriteName == "GFX_topbarbutton_swm", "incorrect topbar opener");
    if (widget("swm_window")) click("swm_open");
    click("swm_open");
    require(widget("swm_window") && widget(list), "native SWM root or list missing");
    click("select_all");
    const auto shown = checkRows("all");
    if (!shown.empty())
    {
        const auto enemy = *shown.begin();
        const auto name = liveOpponents.count(enemy) ? "background_button_present" : "background_button_past";
        click(name, enemy);
        frame(name, 1, enemy);
        click(name, enemy);
    }
    click("select_none");
    checkRows("none");
    click("tab_naval");
    const auto* empty = label("our_defender_avg_ic");
    require(empty && empty->text.find(asset->properties.at("missing_value")) != std::string::npos &&
        !widget("comparator_our") && !label("swm.receipt"), "empty selection manufactured a total, comparison or receipt");
    click("select_present");
    checkRows("present");
    for (int duration = 1; duration <= 3; ++duration)
    {
        click("duration_" + std::to_string(duration));
        for (int button = 1; button <= 3; ++button) frame("duration_" + std::to_string(button), duration == button ? 1 : 2);
    }
    click("duration_1");
    click("select_all");
    for (const std::string domain : {"naval", "air", "land"})
    {
        click("tab_" + domain);
        for (const std::string section : {"naval", "air", "land"})
        {
            require((widget("sub_" + section) != nullptr) == (section == domain), "incorrect native section");
            frame("tab_" + section, section == domain ? 2 : 1);
        }
        int charts = 0;
        for (const auto& node : ui.Widgets())
            if (node.visible && node.definition && node.definition->name.rfind("linechart_", 0) == 0)
            {
                ++charts;
                const auto& tip = node.definition->tooltipSource;
                require(node.rect.width == 154 && node.rect.height == 88 && !tip.empty() && !ui.data.ResolveText(tip).empty()
                    && ui.data.ResolveText(tip) == war_statistics::Local(ui, tip), "native chart bounds or tooltip missing");
            }
        require(charts == (domain == "naval" ? 6 : 4), "incorrect number of charts: " + domain);
        checkReceipt(domain);
        capture("war-statistics-checked-" + domain);
    }
    require(expected.duration >= 1 && expected.duration <= 3, "invalid expected duration");
    click("tab_" + expected.tab);
    click("duration_" + std::to_string(expected.duration));
    checkReceipt(expected.tab);
    if (expected.receiptOwner) require(label("swm.receipt", *expected.receiptOwner), "expected real settlement/battle not shown");
    for (const auto& [name, value] : expected.exactText)
        require(label(name) && label(name)->text == value, "wrong measured text: " + name);
    if (expected.receiptOwner || !expected.exactText.empty()) capture("war-statistics-checked-measurement");
    click("close_button");
    require(!widget("swm_window"), "native close failed");
    click("swm_open");
    require(widget("sub_" + expected.tab), "view not retained on reopen");
    frame("duration_" + std::to_string(expected.duration), 1);
    click("swm_open");
    require(!widget("swm_window"), "topbar toggle failed");
    const auto after = session.Runtime().AcquireQuerySnapshot();
    require(after && before->Publication() == after->Publication() && before->Tick() == after->Tick() &&
        before->Revision() == after->Revision(), "display changed the authoritative world");
}

}
