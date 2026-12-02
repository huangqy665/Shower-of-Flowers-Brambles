#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "../native_world_inspector.hpp"
#include "../native_world_session.hpp"
#include "frontend.hpp"

namespace dillen::apps {

class ExpeditionDialog
{
    using Entity = kernel::EntityId;
    using Session = host::StandaloneSession;
    using Value = kernel::MechanismValue;
    using Inspector = NativeWorldInspector;
    using Data = presentation::gui::GuiDataRegistry;
    using Rect = presentation::gui::GuiRect;
    using Event = presentation::gui::GuiActionEvent;
    struct Node
    {
        std::string key, kind, name, province, lender, counter;
        Entity parent;
        std::vector<Entity> children;
        unsigned parts = 0;
        bool recalled = false;
    };
    template<class Type> static const Type* As(const Value* value)
    { return value ? std::get_if<Type>(&value->data) : nullptr; }
    static std::string String(const Value* value)
    { const auto* text = As<std::string>(value); return text ? *text : std::string{}; }
    static std::string Local(const PlayerFrontend& front, const std::string& key)
    { if (key.empty()) return {}; const auto text = front.localize(key); return text == key ? std::string{} : text; }
    static bool Formation(const std::string& kind)
    { return kind == "theatre" || kind == "armygroup" || kind == "army" || kind == "corps" || kind == "division" || kind == "air" || kind == "navy"; }
    static bool Part(const std::string& kind) { return kind == "regiment" || kind == "ship" || kind == "wing"; }
    static bool NaturalLess(const std::string& left, const std::string& right)
    {
        const auto digit = [](char ch) { return ch >= '0' && ch <= '9'; };
        std::size_t first = 0, second = 0;
        while (first < left.size() && second < right.size())
        {
            if (digit(left[first]) && digit(right[second]))
            {
                auto endFirst = first, endSecond = second;
                while (endFirst < left.size() && digit(left[endFirst])) ++endFirst;
                while (endSecond < right.size() && digit(right[endSecond])) ++endSecond;
                if (endFirst - first != endSecond - second) return endFirst - first < endSecond - second;
                const auto cmp = left.compare(first, endFirst - first, right, second, endSecond - second);
                if (cmp) return cmp < 0;
                first = endFirst; second = endSecond;
            }
            else if (left[first] != right[second]) return left[first] < right[second];
            else { ++first; ++second; }
        }
        return first == left.size() && second != right.size();
    }
    static std::string Tag(const Inspector& source, Entity country)
    { return String(source.Field(country, "dillen.country.identity", "source_tag")); }
    static kernel::AlgorithmExecutionPolicy Policy()
    { kernel::AlgorithmExecutionPolicy policy; policy.instructionBudget = 1000000; return policy; }
    static runtime::SemanticEffectArguments Arguments(const kernel::CompiledContextProgram& def, Entity actor,
        const std::map<std::string,Entity>& roles)
    {
        runtime::SemanticEffectArguments args;
        args.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, actor.value, {}};
        for (const auto& role : def.subject.roles)
        {
            args.roles.emplace_back();
            const auto value = roles.find(role.schema.name);
            if (value != roles.end() && value->second && role.schema.referenceType)
                args.roles.back() = std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity, *role.schema.referenceType, value->second.value}};
        }
        return args;
    }
    static auto Program(const std::string& command) { return kernel::StableContextProgramId("dillen.diplomacy.expedition::" + command); }
    static std::string Caption(const std::string& key)
    { return key == "send" ? "SENDEXPED" : key == "return" ? "RESENDEXPED" : "RETRIEVEEXPED"; }
    static std::string Mode(const std::string& action)
    { return action == "send_expedition" ? "send" : action == "return_expedition" ? "return" : action == "recall_expedition" ? "reclaim" : std::string{}; }
    static void Fill(std::string& text, const std::string& token, const std::string& value)
    {
        const auto mark = "$" + token + "$";
        for (std::size_t at = 0; (at = text.find(mark, at)) != std::string::npos; at += value.size()) text.replace(at, mark.size(), value);
    }
    static std::string Forecast(const Session& session, const Inspector& source, const PlayerFrontend& front, bool reclaim)
    {
        const auto binding = NativeWorldClockBinding();
        const auto* ref = As<kernel::MechanismReference>(source.Field(binding.entity, "dillen.world.clock", binding.calendarField));
        const auto* calendar = ref ? session.StaticDefinitions().Resolve(*ref) : nullptr;
        const auto* rules = session.StaticDefinitions().Find(kernel::StableStaticDefinitionTypeId("dillen.diplomacy.expedition_rules"), "dillen.diplomacy.expedition_rules.native");
        const auto get = [](const kernel::StaticDefinition* def, const std::string& name) -> const Value* {
            if (!def) return nullptr;
            const auto value = def->fields.find(name); return value == def->fields.end() ? nullptr : &value->second;
        };
        const auto* days = As<std::int64_t>(get(rules, reclaim ? "reclaim_display_days" : "return_days"));
        const auto* perDay = As<std::int64_t>(get(calendar, binding.unitsPerDayField));
        const auto* perTick = As<std::int64_t>(get(calendar, binding.unitsPerTickField));
        const auto* months = As<Value::List>(get(calendar, binding.monthLengthsField));
        if (!days || *days < 0 || !perDay || *perDay <= 0 || !perTick || *perTick <= 0 || !months) return {};
        host::WorldClockReading reading;
        std::string issue;
        if (!host::ReadWorldClock(session.Runtime(), binding, reading, issue)) return {};
        kernel::FixedCalendar clock;
        clock.unitsPerDay = *perDay; clock.unitsPerTick = *perTick;
        for (const auto& month : *months)
        {
            const auto* length = As<std::int64_t>(&month);
            if (!length || *length <= 0) return {};
            clock.monthLengths.push_back(*length);
        }
        std::uint64_t units;
        kernel::CalendarDate date;
        if (!clock.Encode(reading.date, units, issue) || static_cast<std::uint64_t>(*days) > (std::numeric_limits<std::uint64_t>::max() - units) / clock.unitsPerDay
            || !clock.Decode(units + *days * clock.unitsPerDay, date, issue) || date.month < 1 || date.month > 12) return {};
        static constexpr const char* names[]{"January","February","March","April","May","June","July","August","September","October","November","December"};
        const auto month = Local(front, names[date.month - 1]);
        return month.empty() ? std::string{} : " " + std::to_string(date.unit) + ":00, " + std::to_string(date.day) + " " + month + ", " + std::to_string(date.year);
    }
public:
    struct Receipt
    {
        kernel::EntityId id, lender, host, unit;
        std::string status;
        std::int64_t createdUnits = -1, resolvedUnits = -1;
    };
    static bool Test(const Session& session, const std::string& command, const std::string& predicate, Entity actor,
        const std::map<std::string,Entity>& roles)
    {
        if (!actor || !session.IsReady()) return false;
        const auto id = Program(command);
        const auto* def = session.Catalog().FindContextProgram(id);
        return def && session.Runtime().QueryContextPredicate(id, kernel::StableContextPredicateId(id, predicate), Arguments(*def, actor, roles), Policy()).outcome
            == kernel::AlgorithmSemanticPredicateOutcome::Match;
    }
    static bool Submit(Session& session, const std::string& command, Entity actor, const std::map<std::string,Entity>& roles, const std::string& entry = {})
    {
        if (command == "respond" ? (entry != "accept" && entry != "reject")
            : (!entry.empty() || (command != "send" && command != "return" && command != "reclaim"))) return false;
        if (!Test(session, command, entry == "accept" ? "can_accept" : "trigger", actor, roles)) return false;
        const auto id = Program(command);
        const auto* def = session.Catalog().FindContextProgram(id);
        std::optional<kernel::ContextEntryId> option;
        if (!entry.empty()) option = kernel::StableContextEntryId(id, entry);
        const auto result = session.Runtime().ApplyContextProgram(id, option, Arguments(*def, actor, roles), session.World().Tick(), Policy());
        return result && result.commit && result.commit->Changed();
    }
    static bool Issue(Session& session, const std::string& command, Entity actor, Entity recipient, Entity unit)
    { return Submit(session, command, actor, {{"recipient",recipient},{"unit",unit}}); }
    static bool Reply(Session& session, Entity receiver, Entity offer, bool accept)
    { return Submit(session, "respond", receiver, {{"offer",offer}}, accept ? "accept" : "reject"); }
    static std::vector<Receipt> Receipts(const Session& session, Entity country, bool incoming)
    {
        std::vector<Receipt> result;
        if (!session.IsReady() || !country) return result;
        Inspector source(session);
        for (const auto id : source.Related(country, incoming ? "dillen.diplomacy.expedition_host" : "dillen.diplomacy.expedition_lender", true))
        {
            const auto field = [&](const char* key) { return source.Field(id,"dillen.diplomacy.expedition_state",key); };
            if (String(field("kind")) != "send") continue;
            const auto lenders = source.Related(id, "dillen.diplomacy.expedition_lender");
            const auto hosts = source.Related(id, "dillen.diplomacy.expedition_host");
            const auto units = source.Related(id, "dillen.diplomacy.expedition_unit");
            const auto* created = As<std::int64_t>(field("created_units"));
            const auto* resolved = As<std::int64_t>(field("resolved_units"));
            if (lenders.size() == 1 && hosts.size() == 1 && units.size() == 1 && created && resolved)
                result.push_back({id,lenders.front(),hosts.front(),units.front(),String(field("status")),*created,*resolved});
        }
        std::sort(result.begin(), result.end(), [](const Receipt& first, const Receipt& second) {
            return first.createdUnits != second.createdUnits ? first.createdUnits > second.createdUnits : first.id < second.id;
        });
        return result;
    }
    static std::vector<kernel::EntityId> Inbox(const Session& session, Entity receiver)
    {
        std::vector<Entity> pending;
        if (!receiver || !session.IsReady()) return pending;
        Inspector source(session);
        for (const auto offer : source.Related(receiver, "dillen.diplomacy.expedition_host", true))
            if (Test(session, "respond", "trigger", receiver, {{"offer",offer}})) pending.push_back(offer);
        return pending;
    }
    bool Open(PlayerFrontend& front, const Session& session, Entity player, Entity peer, const std::string& menuAction)
    {
        const auto mode = Mode(menuAction);
        if (mode.empty() || !Test(session, "rows", mode == "send" ? "send" : mode == "return" ? "give_back" : "retrieve", player, {{"recipient",peer}})
            || !front.Interpreter().FindWindow("ExpeditionDialog") || !front.Interpreter().FindWindow("expedition_entry")) return false;
        Close(front);
        session_ = &session; runtime_ = &session.Runtime(); actor_ = player; peer_ = peer; mode_ = mode;
        front.data.Set("exp.open", true);
        return true;
    }
    void Close(PlayerFrontend& front) { *this = {}; front.data.Set("exp.open", false); }
    bool IsOpen() const { return session_ != nullptr; }
    Entity Selected() const { return selected_; }
    bool Scroll(int horizontal, int vertical, int steps)
    {
        if (!IsOpen() || horizontal < clip_.x || vertical < clip_.y || horizontal >= clip_.x + clip_.width || vertical >= clip_.y + clip_.height) return false;
        scroll_ = static_cast<int>(std::clamp<std::int64_t>(scroll_ - static_cast<std::int64_t>(steps) * step_, 0, maxScroll_));
        return true;
    }
    bool Handle(PlayerFrontend& front, Session& session, Entity player, const Event& event)
    {
        if (!IsOpen() || event.action.compare(0, 4, "exp.") != 0) return false;
        if (event.action == "exp.decline" || &session != session_ || player != actor_ || !session.IsReady() || runtime_ != &session.Runtime())
        { Close(front); return true; }
        if (event.action == "exp.army" || event.action == "exp.air" || event.action == "exp.navy")
        { tab_ = event.action.substr(4); scroll_ = 0; return true; }
        if (view_.lock() != session.Runtime().AcquireQuerySnapshot()) return true;
        const Entity item{event.itemId};
        if (event.action == "exp.agree")
        {
            if (selected_ && !fleetCleared_ && Issue(session, mode_, actor_, peer_, selected_)) Close(front);
            else if (fleetCleared_) Close(front);
            return true;
        }
        if (!event.hasItemId || event.sourceListName != "unitlist_list" || !visible_.count(item)) return true;
        const auto& node = nodes_.at(item);
        if (event.action == "exp.expand" && !node.children.empty())
        { if (!opened_.erase(item)) opened_.insert(item); }
        if (event.action == "exp.select" && node.kind != "theatre")
        {
            if (selected_ == item && !fleetCleared_)
            { if (node.kind == "navy") fleetCleared_ = true; else selected_ = {}; }
            else { selected_ = item; fleetCleared_ = false; }
        }
        return true;
    }
    void Append(PlayerFrontend& front, const Session& session, Entity player);
private:
    void Rebuild(const Session& session, const Inspector& source, PlayerFrontend& front);
    bool Offered(const Node& node) const
    { return mode_ == "send" ? node.lender.empty() : !lender_.empty() && node.lender == lender_ && !node.recalled; }
    std::vector<std::pair<Entity,int>> Rows() const;
    const Session* session_ = nullptr;
    const runtime::KernelRuntime* runtime_ = nullptr;
    std::weak_ptr<const runtime::WorldQuerySnapshot> view_;
    std::uint64_t publication_ = 0;
    Entity actor_{}, peer_{}, selected_{};
    std::string mode_, tab_ = "army", lender_, forecast_;
    std::map<Entity,Node> nodes_;
    std::vector<Entity> ordered_;
    std::set<Entity> opened_, visible_;
    Rect clip_{};
    int scroll_ = 0, step_ = 1, maxScroll_ = 0;
    bool fleetCleared_ = false;
};

inline void ExpeditionDialog::Rebuild(const Session& session, const Inspector& source, PlayerFrontend& front)
{
    nodes_.clear(); ordered_.clear();
    const auto holder = mode_ == "reclaim" ? peer_ : actor_;
    lender_ = Tag(source, mode_ == "reclaim" ? actor_ : peer_);
    const auto nodeField = [&](Entity id, const char* field) { return source.Field(id, "dillen.force.node", field); };
    for (const auto entity : source.Related(holder, "dillen.country.force_node"))
    {
        const auto kind = String(nodeField(entity, "kind"));
        if (!Formation(kind)) continue;
        auto& node = nodes_[entity];
        node.kind = kind; node.key = String(nodeField(entity, "key"));
        const auto* values = nodeField(entity, "values");
        node.name = String(source.Member(values, "name"));
        node.lender = String(source.Member(values, "expeditionary_owner"));
        node.recalled = source.Member(values, "expeditionary_due_units") != nullptr;
        auto parents = source.Related(entity, "dillen.force.parent");
        if (parents.size() == 1 && Formation(String(nodeField(parents.front(), "kind")))) node.parent = parents.front();
        auto locations = source.Related(entity, "dillen.force.location");
        if (locations.size() == 1)
            if (const auto* id = As<std::int64_t>(source.Field(locations.front(), "dillen.map.geography", "source_id")))
                node.province = Local(front, "PROV" + std::to_string(*id));
        auto children = source.Related(entity, "dillen.force.parent", true);
        std::sort(children.begin(), children.end(), [&](Entity first, Entity second) {
            return NaturalLess(String(nodeField(first,"key")), String(nodeField(second,"key")));
        });
        for (const auto child : children)
        {
            const auto childKind = String(nodeField(child, "kind"));
            if (Formation(childKind)) node.children.push_back(child);
            if (!Part(childKind) || node.parts++ != 0) continue;
            const auto* ref = As<kernel::MechanismReference>(source.Member(nodeField(child, "values"), "type"));
            const auto* model = ref ? session.StaticDefinitions().Resolve(*ref) : nullptr;
            if (!model) continue;
            const auto key = model->fields.find("source_key");
            if (key == model->fields.end()) continue;
            const auto sprite = "GFX_counter_" + String(&key->second);
            if (front.Interpreter().FindSprite(sprite)) node.counter = sprite;
        }
        ordered_.push_back(entity);
    }
    std::sort(ordered_.begin(), ordered_.end(), [&](Entity first, Entity second) {
        if (nodes_.at(first).key == nodes_.at(second).key) return first < second;
        return NaturalLess(nodes_.at(first).key, nodes_.at(second).key);
    });
    if (selected_ && (!nodes_.count(selected_) || !Offered(nodes_.at(selected_)))) { selected_ = {}; fleetCleared_ = false; }
    forecast_ = mode_ == "send" ? std::string{} : Forecast(session, source, front, mode_ == "reclaim");
}

inline std::vector<std::pair<ExpeditionDialog::Entity,int>> ExpeditionDialog::Rows() const
{
    std::vector<std::pair<Entity,int>> rows;
    std::set<Entity> seen;
    const auto append = [&](const auto& self, Entity entity, int depth) -> void {
        const auto found = nodes_.find(entity);
        if (found == nodes_.end() || seen.count(entity)) return;
        const auto& node = found->second;
        if (!Offered(node) || (node.kind == "air" ? tab_ != "air" : node.kind == "navy" ? tab_ != "navy" : tab_ != "army")) return;
        if (!depth && node.parent)
        {
            const auto parent = nodes_.find(node.parent);
            if (mode_ == "send" ? tab_ == "army" : parent != nodes_.end() && parent->second.lender == lender_) return;
        }
        seen.insert(entity);
        rows.emplace_back(entity, depth);
        if (tab_ == "army" && opened_.count(entity))
            for (const auto child : node.children) self(self, child, depth + 1);
    };
    for (const auto entity : ordered_) append(append, entity, 0);
    return rows;
}

inline void ExpeditionDialog::Append(PlayerFrontend& front, const Session& session, Entity player)
{
    if (!IsOpen()) return;
    if (&session != session_ || !session.IsReady() || &session.Runtime() != runtime_ || actor_ != player)
    { Close(front); return; }
    if (front.data.ResolveBool("app.console") || front.data.ResolveBool("app.overwrite") || front.data.ResolveBool("app.start_page")
        || front.data.ResolveBool("app.menu") || front.data.ResolveBool("app.save_page") || front.data.ResolveBool("app.event_modal")) return;
    const auto snapshot = session.Runtime().AcquireQuerySnapshot();
    if (!snapshot || snapshot->Publication() < publication_
        || (publication_ && snapshot->Publication() == publication_ && (view_.owner_before(snapshot) || snapshot.owner_before(view_))))
    { Close(front); return; }
    Inspector source(session);
    if (view_.lock() != snapshot)
    {
        view_ = snapshot; publication_ = snapshot->Publication();
        Rebuild(session, source, front);
    }
    const auto& gui = front.Interpreter();
    const auto rows = Rows();
    visible_.clear();
    std::set<Entity> under;
    const auto countTree = [&](const auto& self, Entity entity) -> void {
        if (!nodes_.count(entity) || !under.insert(entity).second) return;
        for (const auto child : nodes_.at(entity).children) self(self, child);
    };
    if (selected_ && !fleetCleared_) countTree(countTree, selected_);
    Data data;
    data.Set("exp.title", Local(front, Caption(mode_)));
    const bool canAgree = selected_ && (fleetCleared_ || Test(session, mode_, "trigger", actor_, {{"recipient",peer_},{"unit",selected_}}));
    data.Set("exp.can_agree", canAgree);
    const auto recipient = Local(front, Tag(source, mode_ == "reclaim" ? actor_ : peer_));
    auto description = Local(front, mode_ == "send" ? "SENDEXPEDNEWDESC" : "RETRIEVEEXPEDNEWDESC");
    if (recipient.empty() || (mode_ != "send" && forecast_.empty())) description.clear();
    Fill(description, "RECIPIENT", recipient); Fill(description, "DATE", forecast_);
    if (selected_ && !under.empty())
    {
        const auto& node = nodes_.at(selected_);
        auto detail = Local(front, node.kind == "air" ? "EXPEDNEWDESC_AIR" : node.kind == "navy" ? "EXPEDNEWDESC_NAVY" : "EXPEDNEWDESC_ARMY");
        if (!node.name.empty() && !node.province.empty() && !detail.empty())
        {
            Fill(detail, "UNIT", node.name); Fill(detail, "NUM", std::to_string(under.size())); Fill(detail, "PROV", node.province);
            description += (description.empty() ? "" : " ") + detail;
        }
    }
    data.Set("exp.description", description);
    auto context = front.Context(data);
    auto widgets = gui.ResolveWindowLayout("ExpeditionDialog", context);
    auto labels = gui.BuildTextCommands("ExpeditionDialog", context);
    const auto slot = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) { return widget.definition && widget.definition->name == "unitlist_list"; });
    if (slot == widgets.end()) { Close(front); return; }
    auto intersect = [](Rect first, Rect second) {
        const auto left = std::max(first.x, second.x), top = std::max(first.y, second.y);
        return Rect{left, top, std::max(0,std::min(first.x+first.width,second.x+second.width)-left),
            std::max(0,std::min(first.y+first.height,second.y+second.height)-top)};
    };
    const auto viewport = context.rootClientRect;
    clip_ = intersect(slot->rect, slot->hasClipRect ? intersect(slot->clipRect, viewport) : viewport);
    const auto origin = slot->rect;
    const auto border = slot->definition->textBorderX;
    const auto borderTop = slot->definition->textBorderY;
    const auto spacing = slot->definition->spacing;
    const auto* prototype = gui.FindWindow("expedition_entry");
    if (!prototype || prototype->rect.height <= 0) { Close(front); return; }
    step_ = prototype->rect.height + spacing;
    if (step_ <= 0 || rows.size() > static_cast<std::size_t>(std::numeric_limits<int>::max() / step_)) { Close(front); return; }
    maxScroll_ = std::max(0, static_cast<int>(rows.size()) * step_ - spacing + 2 * borderTop - origin.height);
    scroll_ = std::clamp(scroll_, 0, maxScroll_);
    constexpr int layer = 12000;
    for (auto& widget : widgets)
    {
        widget.zOrder += layer;
        if (!widget.definition || !widget.visible) continue;
        if (widget.definition->name == "LeftShield" || widget.definition->name == "RightShield")
        {
            const auto tag = Tag(source, widget.definition->name == "LeftShield" ? actor_ : peer_);
            const auto path = gui.ResolveAssetPath("gfx/flags/" + tag + ".tga", "Dillen-Game/presentation");
            std::error_code error;
            if (!tag.empty() && std::filesystem::is_regular_file(path, error)) front.maskedSprites.push_back({widget,path});
        }
    }
    for (auto& label : labels) label.zOrder += layer;
    for (std::size_t index = 0; index < rows.size(); ++index)
    {
        const auto [entity, depth] = rows[index];
        const auto& node = nodes_.at(entity);
        const auto delta = borderTop + static_cast<int>(index) * step_ - scroll_;
        if (origin.y + delta + prototype->rect.height <= clip_.y || origin.y + delta >= clip_.y + clip_.height) continue;
        visible_.insert(entity);
        Data row;
        row.Set("exp.name", node.name); row.Set("exp.location", node.province);
        row.Set("exp.selectable", node.kind != "theatre"); row.Set("exp.expandable", tab_ != "army" || !node.children.empty());
        row.Set("exp.has_counter", !node.counter.empty()); row.Set("exp.counter", node.counter);
        row.Set("exp.check_frame", under.count(entity) ? 2 : 1);
        row.Set("exp.size", node.kind == "theatre" ? 6 : node.kind == "armygroup" ? 5 : node.kind == "army" ? 4 : node.kind == "corps" ? 3
            : node.kind == "navy" || (node.kind == "division" && node.parts != 1) ? 2 : 1);
        auto localContext = front.Context(row);
        localContext.rootClientRect = origin; localContext.windowOffsetX += border + 10 * depth; localContext.windowOffsetY += delta;
        const auto place = [&](auto& item) {
            item.listName = "unitlist_list"; item.listItemId = entity.value; item.listIndex = static_cast<int>(index);
            item.zOrder += layer + 32; item.clipRect = item.hasClipRect ? intersect(item.clipRect, clip_) : clip_; item.hasClipRect = true;
        };
        for (auto widget : gui.ResolveWindowLayout("expedition_entry", localContext))
        { place(widget); widget.order = widgets.size(); widgets.push_back(std::move(widget)); }
        for (auto label : gui.BuildTextCommands("expedition_entry", localContext))
        { place(label); labels.push_back(std::move(label)); }
    }
    std::map<std::string,std::string> glyphs;
    for (const auto& label : labels) if (!label.font.empty() && !label.text.empty()) glyphs[label.font] += label.text;
    for (const auto& [font,text] : glyphs) front.PrepareTooltipText(font,text);
    front.modalWidgets.insert(front.modalWidgets.end(), widgets.begin(), widgets.end());
    front.modalText.insert(front.modalText.end(), labels.begin(), labels.end());
}

}
