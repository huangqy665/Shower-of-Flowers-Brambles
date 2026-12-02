#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

#include <SDL3/SDL.h>

#include "frontend.hpp"
#include "research_panel_check.hpp"
#include "runtime_persistence.hpp"
#include "../native_world_inspector.hpp"

namespace dillen::apps {

struct PanelSliderCheckOptions
{
    int productionRow = -1;
    int leadershipRow = -1;
};

namespace panel_slider_check_detail {

using Widget = presentation::gui::GuiResolvedWidget;
using Rect = presentation::gui::GuiRect;
using Value = kernel::MechanismValue;
constexpr std::int64_t scale = 32768;

constexpr std::int64_t ScreenLockBit(std::size_t row) { return std::int64_t{1} << row; }

inline void Require(bool passed, const std::string& why)
{
    if (!passed) throw std::runtime_error("panel slider check: " + why);
}

inline std::int64_t Integer(const Value* value, const char* key)
{
    const auto* number = value ? std::get_if<std::int64_t>(&value->data) : nullptr;
    Require(number != nullptr, std::string("missing authority integer: ") + key);
    return *number;
}

struct Ic
{
    std::array<std::int64_t, 6> shares{};
    std::int64_t locks = 0, aidLimit = 0;
    bool edited = false;
    bool operator==(const Ic& other) const
    {
        return std::tie(shares, locks, aidLimit, edited) == std::tie(other.shares, other.locks, other.aidLimit, other.edited);
    }
};

inline Ic ReadIc(const host::StandaloneSession& session, kernel::EntityId player)
{
    NativeWorldInspector world(session);
    const auto* live = world.Field(player, "dillen.country.supply", "allocation");
    const auto* edited = world.Member(live, "ic_budget");
    const auto* seed = world.Field(player, "dillen.country.startup_supplies", "allocation");
    const auto* liveDay = world.Member(live, "day");
    const auto* day = world.Member(world.Field(player, "dillen.country.daily", "economy_readings"), "day");
    const bool sameDay = liveDay && day && Integer(liveDay, "allocation.day") == Integer(day, "economy_readings.day");
    static constexpr std::array<const char*, 6> screenKeys{
        "upgrade_q15", "reinforcement_q15", "supplies_q15", "production_q15", "consumer_goods_q15", "lend_lease_q15"};
    Ic result;
    result.edited = edited != nullptr;
    bool usedSeed = false;
    for (std::size_t row = 0; row < screenKeys.size(); ++row)
    {
        const auto* key = screenKeys[row];
        const auto* liveShare = world.Member(live, key);
        const auto* effective = edited ? world.Member(edited, key) : (sameDay && liveShare ? liveShare : world.Member(seed, key));
        usedSeed |= !edited && !(sameDay && liveShare);
        result.shares[row] = Integer(effective, key);
        Require(result.shares[row] >= 0 && result.shares[row] <= scale, std::string("invalid IC share: ") + key);
        if (edited) Require(Integer(liveShare, key) == result.shares[row], std::string("IC projection disagrees: ") + key);
    }
    if (usedSeed)
    {
        const auto worlds = world.Entities("dillen.world.state");
        Require(worlds.size() == 1 && world.Text(world.Member(seed, "source")) == "native_0065B50A_to_0065B620"
            && Integer(world.Member(seed, "valid_at_units"), "IC seed stamp")
                == Integer(world.Field(worlds.front(), "dillen.world.clock", "origin_units"), "world origin"),
            "IC fallback is not this world's authoritative opening allocation");
    }
    if (const auto* mask = world.Member(live, "ic_slider_locks")) result.locks = Integer(mask, "ic_slider_locks");
    if (const auto* limit = world.Member(live, "lend_lease_limit_q15")) result.aidLimit = Integer(limit, "lend_lease_limit_q15");
    const auto sum = std::accumulate(result.shares.begin(), result.shares.end(), std::int64_t{});
    Require(result.locks >= 0 && result.locks < 64 && result.aidLimit >= 0 && result.aidLimit <= scale && sum <= scale,
        "invalid IC locks, lend-lease ceiling or Q15 sum");
    if (edited) Require(Integer(world.Member(live, "remainder_q15"), "remainder_q15") == scale - sum, "incorrect IC remainder");
    return result;
}

struct Authority
{
    Ic ic;
    ResearchPanelCheck::Allocation leadership;
};

inline void Unchanged(const Authority& before, const Authority& after, const std::string& stage, bool readOnly)
{
    Require(before.ic == after.ic, stage + ": IC authority changed unexpectedly");
    ResearchPanelCheck::SameAllocation(before.leadership, after.leadership, stage);
    if (readOnly) Require(before.leadership.publication == after.leadership.publication, stage + ": read-only action published world state");
}

struct Point { int x, y; };

inline Rect Intersection(Rect first, Rect second)
{
    const int left = std::max(first.x, second.x), top = std::max(first.y, second.y);
    return {left, top, std::max(0, std::min(first.x + first.width, second.x + second.width) - left),
        std::max(0, std::min(first.y + first.height, second.y + second.height) - top)};
}

inline Rect Visible(const Widget& widget, const PlayerFrontend& front)
{
    auto rect = Intersection(widget.rect, {0, 0, front.Viewport().width, front.Viewport().height});
    return widget.hasClipRect ? Intersection(rect, widget.clipRect) : rect;
}

inline Widget Find(const PlayerFrontend& front, std::string_view name, std::string_view list = {}, int row = -1,
    std::string_view action = {})
{
    const Widget* found = nullptr;
    for (const auto& item : front.Widgets())
    {
        if (!item.visible || !item.definition || item.definition->name != name || item.listName != list || item.listIndex != row
            || (!action.empty() && item.definition->actions.onClick != action)) continue;
        Require(!found, "ambiguous " + std::string(list) + "/" + std::string(name) + " row " + std::to_string(row));
        found = &item;
    }
    Require(found != nullptr, "missing " + std::string(list) + "/" + std::string(name) + " row " + std::to_string(row));
    return *found;
}

struct Row
{
    Widget thumb, track;
    int Travel() const { return track.rect.width - thumb.rect.width; }
};

inline Row ReadRow(const PlayerFrontend& front, bool production, int index)
{
    const auto list = production ? "production_ic" : "country_leadership_sliders";
    const auto bar = Find(front, "actual_slider", list, index);
    const auto id = static_cast<std::uint64_t>(production ? 6 - index : index + 1);
    Row row{Find(front, bar.definition->sliderName, list, index), Find(front, bar.definition->trackName, list, index)};
    Require(bar.listItemId == id && row.thumb.listItemId == id && row.track.listItemId == id
        && row.thumb.definition->draggable && row.thumb.definition->dragTrackName == row.track.definition->name
        && row.Travel() > 0, std::string(list) + " handle/track identity or travel, row " + std::to_string(index));
    return row;
}

struct Stroke
{
    int row = -1;
    double originalFraction = 0;
    Point start{}, target{};
};

inline Stroke Choose(const PlayerFrontend& front, bool production, int requested, const Ic& ic, std::optional<double> target)
{
    const int count = production ? 6 : 4;
    Require(requested >= -1 && requested < count, "invalid requested screen row");
    Stroke best;
    int distance = 0;
    for (int index = 0; index < count; ++index)
    {
        const int slot = (index + 1) % count;
        const auto row = ReadRow(front, production, slot);
        if ((requested != -1 && slot != requested) || !row.thumb.enabled || (production && (ic.locks & ScreenLockBit(slot)))) continue;
        const auto track = Visible(row.track, front), grab = Intersection(Visible(row.thumb, front), track);
        if (grab.width <= 0 || grab.height <= 0) continue;
        const Point start{grab.x + grab.width / 2, grab.y + grab.height / 2};
        const int zero = row.track.rect.x + start.x - row.thumb.rect.x, travel = row.Travel();
        std::int64_t low = 0, high = scale;
        if (production)
        {
            for (int other = 0; other < count; ++other)
                if (ic.locks & ScreenLockBit(other)) high -= ic.shares[other];
            low = high;
            for (int other = 0; other < count; ++other)
                if (other != slot && !(ic.locks & ScreenLockBit(other))) low -= other == 5 ? ic.aidLimit : scale;
            low = std::max<std::int64_t>(0, low);
            if (slot == 5) high = std::min(high, ic.aidLimit);
        }
        const int left = std::max(track.x, zero + static_cast<int>(std::ceil(travel * (double(low) / scale))));
        const int right = std::min(track.x + track.width - 1, zero + static_cast<int>(std::floor(travel * (double(high) / scale))));
        if (left > right) continue;
        const int end = target ? std::clamp(zero + static_cast<int>(std::lround(travel * *target)), left, right)
            : (start.x - left > right - start.x ? left : right);
        if (std::abs(end - start.x) <= distance) continue;
        distance = std::abs(end - start.x);
        best = {slot, double(row.thumb.rect.x - row.track.rect.x) / travel, start, {end, start.y}};
    }
    Require(best.row >= 0, std::string(production ? "production" : "leadership") + ": no adjustable visible row");
    return best;
}

}

template<class Event, class Layout>
void CheckPlayerPanelSliders(SDL_Window* window, PlayerFrontend& front, host::StandaloneSession& session,
    kernel::EntityId player, Event event, Layout layout, PanelSliderCheckOptions options = {})
{
    using namespace panel_slider_check_detail;
    Require(window && session.IsReady() && player && front.Input().pressedKey.empty(), "expected an idle, playable player window");
    const auto windowId = SDL_GetWindowID(window);
    Uint64 lastPointerTimestamp = 0;
    const auto pointer = [&](SDL_EventType type, Point point, Uint8 button = SDL_BUTTON_LEFT) {
        int width = 0, height = 0;
        Require(windowId && SDL_GetWindowSize(window, &width, &height) && width > 0 && height > 0, "SDL window size unavailable");
        const auto factor = PlayerUiViewport::Fit(width, height).scale;
        const float horizontal = static_cast<float>(point.x * factor), vertical = static_cast<float>(point.y * factor);
        SDL_Event input{};
        input.type = type;
        if (type == SDL_EVENT_MOUSE_MOTION)
        {
            input.motion.windowID = windowId; input.motion.state = SDL_BUTTON_MASK(button);
            input.motion.x = horizontal; input.motion.y = vertical;
        }
        else
        {
            input.button.windowID = windowId; input.button.button = button; input.button.clicks = 1;
            input.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            input.button.x = horizontal; input.button.y = vertical;
        }
        const Uint64 timestamp = std::max(SDL_GetTicksNS(), lastPointerTimestamp + 1);
        lastPointerTimestamp = timestamp;
        input.common.timestamp = timestamp;
        Require(SDL_PushEvent(&input), std::string("SDL_PushEvent: ") + SDL_GetError());
        SDL_Event next{};
        do
        {
            Require(SDL_PeepEvents(&next, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST) == 1, "queued SDL input was not delivered");
            event(next);
        } while (next.type != static_cast<Uint32>(type) || next.common.timestamp != timestamp
            || (type == SDL_EVENT_MOUSE_MOTION ? next.motion.windowID != windowId
                : next.button.windowID != windowId || next.button.button != button));
        layout();
    };
    const auto click = [&](const Widget& widget) {
        const auto rect = Visible(widget, front);
        Require(widget.enabled && rect.width > 0 && rect.height > 0, "panel navigation button unavailable");
        const Point center{rect.x + rect.width / 2, rect.y + rect.height / 2};
        pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, center);
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, center);
    };
    const auto authority = [&] {
        Authority state{ReadIc(session, player), ResearchPanelCheck::ReadAllocation(session, player)};
        Require(std::all_of(state.leadership.shares.begin(), state.leadership.shares.end(),
            [](auto share) { return share >= 0 && share <= scale; }), "leadership share outside Q15");
        return state;
    };
    const auto stamp = [&] { return std::make_tuple(session.World().Tick(), session.World().Revision(), session.Runtime().Commands().Size()); };
    const auto exercise = [&](bool production, int requested, std::optional<double> target) {
        const auto list = production ? "production_ic" : "country_leadership_sliders";
        if (std::none_of(front.Widgets().begin(), front.Widgets().end(), [&](const auto& item) { return item.visible && item.listName == list; }))
            click(Find(front, production ? "topbarbutton_prod" : "topbarbutton_tech"));
        const auto before = authority();
        const auto initialStamp = stamp();
        const auto stroke = Choose(front, production, requested, before.ic, target);
        const auto original = ReadRow(front, production, stroke.row);
        const auto label = std::string(list) + "[" + std::to_string(stroke.row) + "]: ";
        const auto unchanged = [&] {
            Require(stamp() == initialStamp, label + "preview/click changed the world or queued a command");
            Unchanged(before, authority(), label + "preview", true);
        };
        const auto press = [&] {
            const auto* top = presentation::gui::HitTestGuiWidgets(front.Widgets(), stroke.start.x, stroke.start.y);
            const auto topName = top && top->definition ? top->definition->name : std::string("none");
            pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, stroke.start);
            const auto& hit = front.Input().pressedSnapshot;
            Require(front.HasPressedDrag() && !front.Input().dragging && hit.definition == original.thumb.definition
                && hit.listName == list && hit.listIndex == stroke.row && hit.listItemId == original.thumb.listItemId,
                label + "SDL press did not hit this row's native handle at " + std::to_string(stroke.start.x) + "," + std::to_string(stroke.start.y)
                    + " top=" + topName + " captured=" + (hit.definition ? hit.definition->name : std::string("none"))
                    + " list=" + hit.listName + " index=" + std::to_string(hit.listIndex));
            unchanged();
        };
        if (!target)
        {
            press();
            pointer(SDL_EVENT_MOUSE_BUTTON_UP, stroke.start);
            Require(front.Input().pressedKey.empty() && ReadRow(front, production, stroke.row).thumb.rect.x == original.thumb.rect.x,
                label + "stationary click retained capture or moved the handle");
            unchanged();
        }
        press();
        const Point halfway{stroke.start.x + (stroke.target.x - stroke.start.x) / 2, stroke.start.y};
        if (halfway.x != stroke.start.x)
        {
            pointer(SDL_EVENT_MOUSE_MOTION, halfway);
            Require(front.Input().dragging, label + "first motion did not start a drag");
            unchanged();
        }
        pointer(SDL_EVENT_MOUSE_MOTION, stroke.target);
        const auto preview = ReadRow(front, production, stroke.row);
        const int direction = stroke.target.x > stroke.start.x ? 1 : -1;
        Require(front.Input().dragging && (preview.thumb.rect.x - original.thumb.rect.x) * direction > 0,
            label + "captured motion did not preview the requested row");
        unchanged();
        pointer(SDL_EVENT_MOUSE_BUTTON_UP, stroke.target);
        const auto after = authority();
        Require(front.Input().pressedKey.empty() && session.World().Revision() != std::get<1>(initialStamp)
            && session.World().Tick() == std::get<0>(initialStamp) && session.Runtime().Commands().Size() == std::get<2>(initialStamp),
            label + "release failed to commit synchronously in the paused world");
        const auto released = ReadRow(front, production, stroke.row);
        Require(std::abs(released.thumb.rect.x - preview.thumb.rect.x) <= 1, label + "commit did not preserve the preview");
        if (production)
        {
            ResearchPanelCheck::SameAllocation(before.leadership, after.leadership, label + "IC commit");
            Require(after.leadership.publication == before.leadership.publication + 1, label + "IC commit did not publish once");
            Require(after.ic.edited && after.ic.locks == before.ic.locks && after.ic.aidLimit == before.ic.aidLimit
                && (after.ic.shares[stroke.row] - before.ic.shares[stroke.row]) * direction > 0, label + "wrong committed IC share or locks");
            for (std::size_t index = 0; index < after.ic.shares.size(); ++index)
                if (before.ic.locks & ScreenLockBit(index)) Require(after.ic.shares[index] == before.ic.shares[index], label + "changed a locked IC row");
            const auto offset = std::lround(released.Travel() * (double(after.ic.shares[stroke.row]) / scale));
            Require(std::abs(released.thumb.rect.x - released.track.rect.x - offset) <= 1, label + "IC handle disagrees with authority");
        }
        else
        {
            Require(before.ic == after.ic, label + "leadership wrote IC");
            const double fraction = double(original.thumb.rect.x - original.track.rect.x + stroke.target.x - stroke.start.x) / original.Travel();
            ResearchPanelCheck::AllocationAfter(before.leadership, after.leadership, stroke.row, std::round(fraction * 1e6) / 1e6);
            Require(after.leadership.shares[stroke.row] != before.leadership.shares[stroke.row], label + "leadership share did not change");
        }
        return stroke;
    };
    const auto checkIcLock = [&](int index) {
        const auto bit = ScreenLockBit(index);
        auto expected = authority();
        const auto label = "production_ic[" + std::to_string(index) + "] right click: ";
        Require(!(expected.ic.locks & bit), label + "expected an initially unlocked row");
        for (const bool locking : {true, false})
        {
            const auto row = ReadRow(front, true, index);
            const auto& button = locking ? row.thumb : row.track;
            const auto key = presentation::gui::GuiInputWidgetKey(button);
            const auto rect = Visible(button, front);
            Require(button.enabled && button.definition->actions.onRightClick == "economy.ic_lock"
                && rect.width > 0 && rect.height > 0, label + "native lock binding unavailable");
            std::optional<Point> point;
            const int vertical = rect.y + rect.height / 2;
            for (int offset = 0; offset < rect.width && !point; ++offset)
            {
                const int horizontal = rect.x + (rect.width / 2 + offset) % rect.width;
                if (!locking && presentation::gui::PointInsideTransformedWidget(row.thumb, horizontal, vertical)) continue;
                const auto* hit = presentation::gui::HitTestGuiWidgets(front.Widgets(), horizontal, vertical);
                if (hit && presentation::gui::GuiInputWidgetKey(*hit) == key) point = Point{horizontal, vertical};
            }
            Require(point.has_value(), label + "no exposed hit point on " + button.definition->name);
            const auto before = stamp();
            pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, *point, SDL_BUTTON_RIGHT);
            Require(front.Input().secondaryPressedKey == key && front.Input().pressedKey.empty() && stamp() == before,
                label + "press missed the row key or changed the world before release");
            Unchanged(expected, authority(), label + "press", true);
            pointer(SDL_EVENT_MOUSE_BUTTON_UP, *point, SDL_BUTTON_RIGHT);
            expected.ic.locks ^= bit;
            const auto after = authority();
            Require(after.ic.locks == expected.ic.locks, label + "expected lock mask " + std::to_string(expected.ic.locks)
                + ", got " + std::to_string(after.ic.locks));
            Unchanged(expected, after, label + "release", false);
            Require(after.leadership.publication == expected.leadership.publication + 1, label + "lock change did not publish once");
            expected = after;
            Require(front.Input().secondaryPressedKey.empty() && front.Input().pressedKey.empty()
                && session.World().Tick() == std::get<0>(before) && session.Runtime().Commands().Size() == std::get<2>(before)
                && ReadRow(front, true, index).thumb.enabled == !locking, label + "release left stale input or handle state");
        }
    };
    try
    {
        layout();
        const auto production = exercise(true, options.productionRow, std::nullopt);
        checkIcLock(production.row);
        const auto leadership = exercise(false, options.leadershipRow, std::nullopt);
        const auto saved = authority();
        persistence::RuntimePersistenceService storage;
        std::vector<std::uint8_t> bytes;
        const auto written = storage.Save(session.Runtime(), bytes);
        Require(written && !bytes.empty(), "combined save failed: " + written.message);
        exercise(false, leadership.row, leadership.originalFraction);
        exercise(true, production.row, production.originalFraction);
        click(Find(front, "close_button", {}, -1, "economy.close"));
        const auto different = authority();
        Require(different.ic.shares != saved.ic.shares && different.leadership.shares != saved.leadership.shares,
            "reload would not distinguish the saved budgets from the live ones");
        const auto loaded = storage.Load(session.Runtime(), bytes);
        Require(static_cast<bool>(loaded), "combined reload failed: " + loaded.message);
        Unchanged(saved, authority(), "combined reload", false);
        layout();
    }
    catch (...)
    {
        front.ResetInput();
        SDL_CaptureMouse(false);
        throw;
    }
}

}
