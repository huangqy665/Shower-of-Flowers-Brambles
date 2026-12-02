#pragma once

#include <map>
#include <set>

#include "sharing_dialog.hpp"

namespace dillen::apps {

struct SharingFoundation {
    std::size_t theories = 0, registers = 0, outgoing = 0, incoming = 0, verifiedBudgets = 0, unknownBudgets = 0;
};

inline SharingFoundation CheckTechnologySharingFoundation(const runtime::KernelRuntime& runtime, bool afterDaily = false)
{
    using Value = sharing::Value;
    using Entity = kernel::EntityId;
    const auto require = [](bool ok, const std::string& why) {
        if (!ok) throw std::runtime_error("Technology sharing register: " + why);
    };
    const auto& catalog = runtime.Catalog();
    const auto& world = runtime.Query();
    const auto* members = sharing::DefinitionField(catalog, "dillen.technology.category_group",
        "dillen.technology.categories.theoretical", "members");
    const auto* list = members ? std::get_if<Value::List>(&members->data) : nullptr;
    require(list && !list->empty(), "no theoretical group");
    const auto registered = [&](const std::string& key) {
        return catalog.FindContextProgram(kernel::StableContextProgramId("dillen.diplomacy.sharing::" + key)) != nullptr;
    };
    require(registered("rows") && registered("stop") && registered("daily"), "missing menu, stop or daily program");
    std::set<std::string> keys;
    for (const auto& member : *list)
    {
        const auto& key = std::get<std::string>(member.data);
        require(keys.insert(key).second && registered("start_" + key), key);
    }
    const auto* cost = sharing::DefinitionField(catalog, "dillen.country.political_pools.rules",
        "dillen.country.political_pools.native", "share_technology_cost_milli");
    const auto* price = cost ? std::get_if<std::int64_t>(&cost->data) : nullptr;
    require(price && *price >= 0, "missing leadership cost");
    std::map<std::pair<Entity, std::string>, Entity> forward, reverse;
    SharingFoundation result;
    result.theories = keys.size();
    for (const auto owner : world.Entities().FindByType(kernel::StableEntityTypeId("dillen.country")))
    {
        const auto* book = sharing::Register(catalog, world, owner);
        if (const auto* records = sharing::Member(book, "records"))
        {
            ++result.registers;
            const auto& outgoing = std::get<Value::List>(records->data);
            for (const auto& record : outgoing)
            {
                const auto receiver = sharing::Country(sharing::Member(&record, "receiver"));
                const auto* item = sharing::Member(&record, "category");
                require(receiver && receiver != owner && item, "invalid outgoing endpoint/category");
                const auto& key = std::get<std::string>(item->data);
                require(keys.count(key) && forward.emplace(std::make_pair(receiver, key), owner).second, "duplicate or non-theory " + key);
            }
            if (afterDaily)
            {
                const auto* lead = sharing::Field(catalog, world, owner, "dillen.country.political_leadership", "leadership");
                const auto* gross = sharing::Member(lead, "gross_milli");
                const auto* status = sharing::Member(lead, "gross_status");
                const auto* day = sharing::Member(lead, "day");
                const auto* dated = sharing::Member(book, "day");
                if (gross && status && std::get<std::string>(status->data) == "complete" && day && dated && *day == *dated)
                {
                    const auto* net = sharing::Member(lead, "net_milli");
                    const auto* drain = sharing::Member(lead, "sharing_cost_milli");
                    const auto* receipt = sharing::Member(lead, "sharing_records");
                    const auto charged = static_cast<std::int64_t>(outgoing.size()) * *price;
                    require(net && drain && receipt && *receipt == *records && std::get<std::int64_t>(drain->data) == charged
                        && std::get<std::int64_t>(net->data) == std::get<std::int64_t>(gross->data) - charged
                        && (outgoing.empty() || std::get<std::int64_t>(net->data) >= 1000), "settled leadership receipt");
                    ++result.verifiedBudgets;
                }
                else ++result.unknownBudgets;
            }
        }
        if (const auto* providers = sharing::Member(book, "providers"))
            for (const auto& [key, record] : std::get<Value::Object>(providers->data))
            {
                const auto sender = sharing::Country(sharing::Member(&record, "sender"));
                require(sender && sender != owner && keys.count(key), "invalid incoming provider/category " + key);
                reverse.emplace(std::make_pair(owner, key), sender);
                const auto own = sharing::Own(catalog, world, owner, key);
                require(sharing::Read(catalog, world, owner, key) == std::max(own.value_or(0.0),
                    sharing::Own(catalog, world, sender, key).value_or(0.0))
                    && own == sharing::Own(catalog, world, owner, key), "read-through " + key);
            }
    }
    require(forward == reverse, "forward and reverse records differ");
    result.outgoing = forward.size(); result.incoming = reverse.size();
    return result;
}

inline void CheckTechnologySharingWindow(PlayerFrontend& front, runtime::KernelRuntime& runtime,
    const kernel::AlgorithmExecutionPolicy& policy, kernel::EntityId sender = {}, kernel::EntityId recipient = {})
{
    const auto require = [](bool ok, const std::string& why) {
        if (!ok) throw std::runtime_error("ShareTechnologyDialog: " + why);
    };
    const auto local = [&](const std::string& key) {
        const auto text = front.localize ? front.localize(key) : std::string{};
        require(!text.empty() && text != key, "missing localisation " + key);
        return text;
    };
    CheckTechnologySharingFoundation(runtime);
    const auto* theories = sharing::DefinitionField(runtime.Catalog(), "dillen.technology.category_group",
        "dillen.technology.categories.theoretical", "members");
    const auto* ordered = theories ? std::get_if<sharing::Value::List>(&theories->data) : nullptr;
    require(ordered && !ordered->empty(), "missing frozen theory group");
    for (const auto& category : *ordered)
    {
        const auto& key = std::get<std::string>(category.data);
        local(key);
        const auto icon = "icon_" + key;
        require(front.Interpreter().FindSprite(icon) != nullptr, icon);
        require(std::filesystem::is_regular_file(front.Interpreter().ResolveTexture(icon, "Dillen-Game/presentation")), icon + " texture");
        require(runtime.Catalog().FindContextProgram(kernel::StableContextProgramId("dillen.diplomacy.sharing::start_" + key)) != nullptr, key + " program");
    }
    DiplomacySharing dialog;
    DiplomacySharing::Pair pair{};
    const auto open = [&](kernel::EntityId first, kernel::EntityId second) {
        pair = DiplomacySharing::Endpoints(runtime, first, second);
        return dialog.Open(front, runtime, pair, policy);
    };
    if (sender || recipient) require(sender && recipient && open(sender, recipient), "specified pair cannot start a share now");
    else
    {
        const auto& world = runtime.Query();
        const auto& relations = world.Relations();
        const auto alliance = kernel::StableRelationTypeId("dillen.diplomacy.alliance");
        const auto faction = kernel::StableRelationTypeId("dillen.country.in_faction");
        for (const auto country : world.Entities().FindByType(kernel::StableEntityTypeId("dillen.country")))
        {
            std::set<kernel::EntityId> peers;
            for (const auto id : relations.Outgoing(alliance, country))
                if (const auto* edge = relations.Find(id)) peers.insert(edge->target);
            for (const auto id : relations.Incoming(alliance, country))
                if (const auto* edge = relations.Find(id)) peers.insert(edge->source);
            for (const auto id : relations.Outgoing(faction, country))
                if (const auto* membership = relations.Find(id))
                    for (const auto member : relations.Incoming(faction, membership->target))
                        if (const auto* edge = relations.Find(member)) peers.insert(edge->source);
            for (const auto peer : peers) if (peer != country && open(country, peer)) break;
            if (dialog.IsOpen()) break;
        }
        require(dialog.IsOpen(), "no eligible allied/faction pair with a theory, influence and free diplomat");
    }
    const auto menu = DiplomacySharing::Menu(front, runtime, pair, policy);
    require(menu && menu->data.ResolveText("dip.kind") == "share_technology"
        && menu->data.ResolveText("dip.action") == local("SHARE_TECHTITLE") && menu->data.ResolveBool("dip.enabled"), "native front row");
    struct Restore {
        PlayerFrontend& front;
        decltype(front.modalWidgets) widgets;
        decltype(front.modalText) text;
        decltype(front.maskedSprites) flags;
        ~Restore() { front.modalWidgets.swap(widgets); front.modalText.swap(text); front.maskedSprites.swap(flags); }
    } restore{front, {}, {}, {}};
    front.modalWidgets.swap(restore.widgets);
    front.modalText.swap(restore.text);
    front.maskedSprites.swap(restore.flags);
    const auto draw = [&]() {
        front.modalWidgets.clear(); front.modalText.clear(); front.maskedSprites.clear();
        dialog.Append(front);
    };
    const auto widget = [&](const char* name, std::uint64_t row = 0) -> const presentation::gui::GuiResolvedWidget& {
        for (const auto& item : front.modalWidgets)
            if (item.visible && item.definition && item.definition->name == name && item.listItemId == row) return item;
        throw std::runtime_error(std::string("ShareTechnologyDialog: missing widget ") + name);
    };
    const auto label = [&](const char* name, std::uint64_t row = 0) {
        for (const auto& item : front.modalText)
            if (item.definition && item.definition->name == name && item.listItemId == row) return item.text;
        throw std::runtime_error(std::string("ShareTechnologyDialog: missing text ") + name);
    };
    const auto click = [&](const char* action, std::uint64_t row) {
        presentation::gui::GuiActionEvent event;
        event.action = action; event.hasItemId = row != 0; event.itemId = row; event.sourceListName = row ? DiplomacySharing::List : "";
        std::string error;
        require(dialog.Handle(event, runtime, pair.sender, pair.recipient, policy, error) && error.empty(), action);
    };
    draw();
    require(label("Title") == local("SHARE_TECHTITLE") && label("Description") == local("TS_NO_SELECTED"), "initial text");
    require(!widget("AgreeButton").enabled && widget("DeclineButton").enabled, "initial button state");
    const auto shieldSprite = [&](const char* name) {
        const auto& node = widget(name);
        return node.spriteName.empty() ? node.definition->spriteName : node.spriteName;
    };
    require(shieldSprite("LeftShield") == "GFX_thinshield" && shieldSprite("RightShield") == "GFX_thinshield"
        && front.maskedSprites.size() == 2, "native shields with both national flags");
    const auto& countries = dialog.ShownCountries();
    for (const auto& flag : front.maskedSprites)
    {
        const auto left = flag.widget.definition->name == "LeftShield";
        require(flag.source == (left ? countries.senderFlag : countries.recipientFlag)
            && flag.source.stem().string() == (left ? countries.senderTag : countries.recipientTag), "flag/tag endpoint");
    }
    const auto& theory = dialog.Theories().front();
    require(widget("select_frame", 1).definition->actions.onClick == "sharing.select"
        && widget("tech_icon", 1).spriteName == "icon_" + theory.key && label("info", 1) == local(theory.key), "first theory identity");
    require(label("our_ability", 1) == std::to_string(static_cast<std::int64_t>(theory.own))
        && label("their_ability", 1) == std::to_string(static_cast<std::int64_t>(theory.received)), "own/effective values");
    click("sharing.select", 1); draw();
    const auto matchesDescription = [&](const std::string& key) {
        auto expected = local("TS_SELECTED");
        const auto replace = [&](const std::string& slot, const std::string& value) {
            const auto at = expected.find(slot);
            require(at != std::string::npos, "TS_SELECTED missing " + slot);
            expected.replace(at, slot.size(), value);
        };
        const auto* price = sharing::DefinitionField(runtime.Catalog(), "dillen.country.political_pools.rules",
            "dillen.country.political_pools.native", "share_technology_cost_milli");
        std::ostringstream leadership;
        leadership.imbue(std::locale::classic());
        leadership << std::fixed << std::setprecision(1) << std::get<std::int64_t>(price->data) / 1000.0;
        replace("$TECH$", local(key)); replace("$COUNTRY$", countries.recipientName);
        replace("$COST$", "1.0"); replace("$LEADERSHIP$", leadership.str());
        return label("Description") == expected;
    };
    require(widget("AgreeButton").enabled && widget("select_frame", 1).sourcedFrame == 2
        && matchesDescription(theory.key), "selected theory description");
    std::uint64_t selected = 1;
    if (dialog.Theories().size() > 1)
    {
        selected = 2; click("sharing.select", selected); draw();
        require(widget("select_frame", 1).sourcedFrame == 1 && widget("select_frame", selected).sourcedFrame == 2
            && matchesDescription(dialog.Theories()[1].key), "change of selected theory");
    }
    click("sharing.select", selected); draw();
    require(!widget("AgreeButton").enabled && label("Description") == local("TS_NO_SELECTED"), "unselect");
    click("sharing.decline", 0);
    require(!dialog.IsOpen(), "decline did not close");
}

}
