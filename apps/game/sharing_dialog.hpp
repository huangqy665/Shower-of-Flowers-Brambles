#pragma once

#include <filesystem>
#include <iomanip>
#include <locale>
#include <sstream>
#include <utility>
#include <vector>

#include "frontend.hpp"
#include "diplomacy_view.hpp"
#include "sharing_knowledge.hpp"

namespace dillen::apps {

class DiplomacySharing
{
public:
    using Entity = kernel::EntityId;
    using Runtime = runtime::KernelRuntime;
    using Policy = kernel::AlgorithmExecutionPolicy;
    using Value = kernel::MechanismValue;
    struct Pair { Entity sender, recipient, world, outward, inward; };
    struct Theory { std::string key; double own, received; };
    struct Countries {
        std::string senderTag, recipientTag, senderName, recipientName;
        std::filesystem::path senderFlag, recipientFlag;
    };
    struct StopPrompt {
        Entity sender, recipient;
        Countries countries;
        std::vector<std::string> theories;
        std::string title, description;
    };
    static constexpr char Window[] = "ShareTechnologyDialog";
    static constexpr char List[] = "tech_list";

    static Pair Endpoints(const Runtime& runtime, Entity sender, Entity recipient)
    {
        Pair pair{sender, recipient, {}, {}, {}};
        const auto& world = runtime.Query();
        const auto& clocks = world.Entities().FindByType(kernel::StableEntityTypeId("dillen.world.state"));
        if (clocks.size() == 1) pair.world = clocks.front();
        if (!sender || !recipient || sender == recipient) return pair;
        const auto type = kernel::StableComponentTypeId("dillen.diplomacy.dispatch_window");
        const auto from = runtime.Catalog().ResolveComponentFieldSlot(type, 1, "sender");
        const auto to = runtime.Catalog().ResolveComponentFieldSlot(type, 1, "receiver");
        if (!from || !to) return pair;
        unsigned outward = 0, inward = 0;
        for (const auto channel : world.Entities().FindByType(kernel::StableEntityTypeId("dillen.diplomacy.dispatch_pair")))
        {
            const auto first = sharing::Country(world.Components().FindField(channel, type, *from));
            if (first != sender && first != recipient) continue;
            const auto second = sharing::Country(world.Components().FindField(channel, type, *to));
            if (first == sender && second == recipient) { pair.outward = channel; ++outward; }
            if (first == recipient && second == sender) { pair.inward = channel; ++inward; }
        }
        if (outward != 1) pair.outward = {};
        if (inward != 1) pair.inward = {};
        return pair;
    }

    static std::vector<Theory> Choices(const Runtime& runtime, Entity sender, Entity recipient)
    {
        std::vector<Theory> result;
        const auto* value = sharing::DefinitionField(runtime.Catalog(), "dillen.technology.category_group",
            "dillen.technology.categories.theoretical", "members");
        const auto* list = value ? std::get_if<Value::List>(&value->data) : nullptr;
        if (!list || list->empty()) throw std::runtime_error("Missing frozen theoretical category list");
        for (const auto& member : *list)
        {
            const auto* key = std::get_if<std::string>(&member.data);
            if (!key || key->empty()) throw std::runtime_error("Invalid theoretical category");
            const auto own = sharing::Own(runtime.Catalog(), runtime.Query(), sender, *key).value_or(0);
            const auto received = sharing::Read(runtime.Catalog(), runtime.Query(), recipient, *key).value_or(0);
            if (own > received) result.push_back({*key, own, received});
        }
        return result;
    }

    static Countries Identity(const PlayerFrontend& front, const Runtime& runtime, const Pair& pair)
    {
        Countries result;
        result.senderTag = Tag(runtime, pair.sender);
        result.recipientTag = Tag(runtime, pair.recipient);
        result.senderName = Text(front, result.senderTag);
        result.recipientName = Text(front, result.recipientTag);
        result.senderFlag = Flag(front, result.senderTag);
        result.recipientFlag = Flag(front, result.recipientTag);
        return result;
    }

    static std::optional<DiplomacyList::Row> Menu(const PlayerFrontend& front, const Runtime& runtime,
        const Pair& pair, const Policy& policy)
    {
        if (!Partners(runtime, pair, policy)) return {};
        const bool stop = !Shared(runtime, pair).empty();
        const auto choices = stop ? std::vector<Theory>{} : Choices(runtime, pair.sender, pair.recipient);
        if (!stop && choices.empty()) return {};
        const auto command = stop ? std::string("stop") : "start_" + choices.front().key;
        DiplomacyList::Row row{Program(stop ? "stop" : "rows").value, {}};
        row.data.Set("dip.kind", stop ? "stop_sharing" : "share_technology");
        row.data.Set("dip.action", Text(front, stop ? "CANCEL_SHARE_TECHTITLE" : "SHARE_TECHTITLE"));
        row.data.Set("dip.enabled", Allowed(runtime, command, pair, policy));
        row.data.Set("dip.description", Text(front, stop ? "CANCEL_SHARE_TECH_DESC" : "SHARE_TECH_DESC"));
        return row;
    }

    static std::optional<StopPrompt> PrepareStop(const PlayerFrontend& front, const Runtime& runtime,
        const Pair& pair, const Policy& policy)
    {
        if (!Allowed(runtime, "stop", pair, policy)) return {};
        auto theories = Shared(runtime, pair);
        if (theories.empty()) return {};
        StopPrompt prompt{pair.sender, pair.recipient, Identity(front, runtime, pair), std::move(theories),
            Text(front, "CANCEL_SHARE_TECHTITLE"), Text(front, "CANCEL_SHARE_TECH_INFO")};
        Fill(prompt.description, "TECH", Text(front, prompt.theories.front()));
        Fill(prompt.description, "COUNTRY", prompt.countries.recipientName);
        return prompt;
    }

    static bool ConfirmStop(Runtime& runtime, const StopPrompt& consent, Entity sender, Entity recipient,
        const Policy& policy, std::string& error)
    {
        if (consent.sender != sender || consent.recipient != recipient || consent.theories.empty())
        { error = "Technology sharing confirmation no longer matches the selected countries"; return false; }
        const auto pair = Endpoints(runtime, sender, recipient);
        if (Shared(runtime, pair) != consent.theories)
        { error = "Technology sharing changed since confirmation"; return false; }
        return Apply(runtime, "stop", pair, policy, error);
    }

    static bool Daily(Runtime& runtime, Entity sender, Entity world, const Policy& policy, std::string& error)
    { return Apply(runtime, "daily", Pair{sender, {}, world, {}, {}}, policy, error); }

    bool Open(const PlayerFrontend& front, const Runtime& runtime, const Pair& pair, const Policy& policy)
    {
        Close();
        if (!Partners(runtime, pair, policy) || !Shared(runtime, pair).empty()) return false;
        auto choices = Choices(runtime, pair.sender, pair.recipient);
        if (choices.empty() || !Allowed(runtime, "start_" + choices.front().key, pair, policy)) return false;
        if (!window_.Bind(front.Interpreter(), Window)) throw std::runtime_error("Missing ShareTechnologyDialog");
        list_.Bind(front.Interpreter(), List, "share_tech_category_entry");
        const auto* price = sharing::DefinitionField(runtime.Catalog(), "dillen.country.political_pools.rules",
            "dillen.country.political_pools.native", "share_technology_cost_milli");
        const auto* milli = price ? std::get_if<std::int64_t>(&price->data) : nullptr;
        if (!milli || *milli < 0) throw std::runtime_error("Missing native sharing leadership price");
        leadership_ = OnePlace(*milli / 1000.0);
        pair_ = pair;
        choices_ = std::move(choices);
        countries_ = Identity(front, runtime, pair);
        open_ = true;
        return true;
    }

    void Close() { open_ = false; chosen_ = 0; choices_.clear(); }
    bool IsOpen() const { return open_; }
    const Countries& ShownCountries() const { return countries_; }
    const std::vector<Theory>& Theories() const { return choices_; }
    bool Scroll(int horizontal, int vertical, int steps) { return open_ && list_.Scroll(horizontal, vertical, steps); }

    void Append(PlayerFrontend& front)
    {
        if (!open_) return;
        presentation::gui::GuiDataRegistry data;
        data.Set("sharing.chosen", chosen_ != 0);
        data.Set("sharing.left", !countries_.senderFlag.empty());
        data.Set("sharing.right", !countries_.recipientFlag.empty());
        data.Set("sharing.description", Description(front));
        auto context = front.Context(data);
        auto widgets = window_.ResolveLayout(context);
        auto labels = window_.BuildTextCommands(context);
        std::vector<DiplomacyList::Row> rows;
        for (const auto& theory : choices_)
        {
            rows.push_back({rows.size() + 1, {}});
            auto& item = rows.back().data;
            const auto icon = "icon_" + theory.key;
            item.Set("sharing.theory", Text(front, theory.key));
            item.Set("sharing.ours", std::to_string(static_cast<std::int64_t>(theory.own)));
            item.Set("sharing.theirs", std::to_string(static_cast<std::int64_t>(theory.received)));
            item.Set("sharing.has_icon", front.Interpreter().FindSprite(icon) != nullptr);
            item.Set("sharing.icon", icon);
        }
        list_.Append(widgets, labels, rows, [&](const auto& values) { return front.Context(values); });
        for (auto& widget : widgets)
        {
            widget.zOrder += 16000;
            widget.order = front.modalWidgets.size();
            const auto& name = widget.definition->name;
            if (widget.visible && name == "LeftShield") front.maskedSprites.push_back({widget, countries_.senderFlag});
            if (widget.visible && name == "RightShield") front.maskedSprites.push_back({widget, countries_.recipientFlag});
            if (name == "select_frame") widget.sourcedFrame = widget.listItemId == chosen_ ? 2 : 1;
            front.modalWidgets.push_back(std::move(widget));
        }
        for (auto& label : labels)
        {
            const auto& name = label.definition->name;
            if (name == "our_ability" || name == "their_ability")
            {
                label.color[0] = name == "their_ability" ? 1.0f : 0.0f;
                label.color[1] = name == "our_ability" ? 1.0f : 0.0f;
                label.color[2] = 0.0f;
            }
            label.zOrder += 16000;
            front.PrepareTooltipText(label.font, label.text);
            front.modalText.push_back(std::move(label));
        }
    }

    bool Handle(const presentation::gui::GuiActionEvent& event, Runtime& runtime, Entity sender, Entity recipient,
        const Policy& policy, std::string& error)
    {
        if (!open_ || event.phase != presentation::gui::GuiActionPhase::Click) return false;
        if (event.action != "sharing.decline" && event.action != "sharing.select" && event.action != "sharing.accept")
            return false;
        if (event.action == "sharing.decline" || sender != pair_.sender || recipient != pair_.recipient) { Close(); return true; }
        if (event.action == "sharing.select")
        {
            if (event.sourceListName == List && event.hasItemId && event.itemId && event.itemId <= choices_.size())
                chosen_ = chosen_ == event.itemId ? 0 : event.itemId;
            return true;
        }
        if (chosen_)
        {
            const auto pair = Endpoints(runtime, sender, recipient);
            if (!Shared(runtime, pair).empty()) error = "Technology sharing changed since selection";
            else if (Apply(runtime, "start_" + choices_[chosen_ - 1].key, pair, policy, error))
                Close();
        }
        return true;
    }

private:
    static kernel::ContextProgramId Program(const std::string& action)
    { return kernel::StableContextProgramId("dillen.diplomacy.sharing::" + action); }

    static runtime::SemanticEffectArguments Args(const Runtime& runtime, kernel::ContextProgramId id, const Pair& pair)
    {
        const auto* program = runtime.Catalog().FindContextProgram(id);
        if (!program) throw std::runtime_error("Missing technology sharing context program");
        runtime::SemanticEffectArguments args;
        args.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, pair.sender.value, {}};
        for (const auto& role : program->subject.roles)
        {
            const auto& name = role.schema.name;
            const auto entity = name == "recipient" ? pair.recipient : name == "world" ? pair.world
                : name == "outward" ? pair.outward : name == "inward" ? pair.inward : Entity{};
            const auto type = name == "recipient" ? "dillen.country" : name == "world" ? "dillen.world.state" : "dillen.diplomacy.dispatch_pair";
            if (entity) args.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
                kernel::StableEntityTypeId(type).value, entity.value}});
            else args.roles.push_back(std::nullopt);
        }
        return args;
    }

    static bool Partners(const Runtime& runtime, const Pair& pair, const Policy& policy)
    {
        if (!pair.sender || !pair.recipient || pair.sender == pair.recipient) return false;
        const auto id = Program("rows");
        return runtime.QueryContextPredicate(id, kernel::StableContextPredicateId(id, "partners"), Args(runtime, id, pair), policy).outcome
            == kernel::AlgorithmSemanticPredicateOutcome::Match;
    }

    static bool Allowed(const Runtime& runtime, const std::string& cmd, const Pair& pair, const Policy& policy)
    {
        if (!pair.world) return false;
        const auto id = Program(cmd);
        return runtime.CheckContextProgram(id, Args(runtime, id, pair), policy).outcome == kernel::AlgorithmSemanticPredicateOutcome::Match;
    }

    static bool Apply(Runtime& runtime, const std::string& cmd, const Pair& pair, const Policy& policy, std::string& error)
    {
        const auto id = Program(cmd);
        const auto result = runtime.ApplyContextProgram(id, {}, Args(runtime, id, pair), runtime.Query().Tick(), policy);
        if (result && result.commit && (cmd == "daily" || result.commit->Changed())) return true;
        error = cmd + ": " + (result.effects.message.empty() ? result.precondition.message : result.effects.message);
        return false;
    }

    static std::vector<std::string> Shared(const Runtime& runtime, const Pair& pair)
    {
        const auto* value = sharing::Member(sharing::Register(runtime.Catalog(), runtime.Query(), pair.sender), "records");
        std::vector<std::string> result;
        if (!value) return result;
        for (const auto& record : std::get<Value::List>(value->data))
            if (sharing::Country(sharing::Member(&record, "receiver")) == pair.recipient)
            {
                const auto* category = sharing::Member(&record, "category");
                if (!category) throw std::runtime_error("Missing outgoing sharing category");
                result.push_back(std::get<std::string>(category->data));
            }
        return result;
    }

    static std::string Tag(const Runtime& runtime, Entity country)
    {
        const auto* value = sharing::Field(runtime.Catalog(), runtime.Query(), country, "dillen.country.identity", "source_tag");
        return value ? std::get<std::string>(value->data) : std::string{};
    }

    static std::filesystem::path Flag(const PlayerFrontend& front, const std::string& tag)
    {
        if (tag.size() != 3 || tag.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != std::string::npos) return {};
        const auto path = front.Interpreter().ResolveAssetPath("gfx/flags/" + tag + ".tga", "Dillen-Game/presentation");
        std::error_code error;
        return std::filesystem::is_regular_file(path, error) ? path : std::filesystem::path{};
    }

    static std::string Text(const PlayerFrontend& front, const std::string& key)
    { return front.localize && !key.empty() ? front.localize(key) : std::string{}; }

    static void Fill(std::string& text, const std::string& key, const std::string& replacement)
    {
        const auto slot = "$" + key + "$";
        for (auto at = text.find(slot); at != std::string::npos; at = text.find(slot, at + replacement.size()))
            text.replace(at, slot.size(), replacement);
    }

    static std::string OnePlace(double amount)
    {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::fixed << std::setprecision(1) << amount;
        return out.str();
    }

    std::string Description(const PlayerFrontend& front) const
    {
        if (!chosen_) return Text(front, "TS_NO_SELECTED");
        auto description = Text(front, "TS_SELECTED");
        Fill(description, "TECH", Text(front, choices_[chosen_ - 1].key));
        Fill(description, "COUNTRY", countries_.recipientName);
        Fill(description, "COST", OnePlace(1.0));
        Fill(description, "LEADERSHIP", leadership_);
        return description;
    }

    Pair pair_{};
    bool open_ = false;
    std::size_t chosen_ = 0;
    std::vector<Theory> choices_;
    presentation::gui::GuiWindowRuntime window_;
    DiplomacyList list_;
    Countries countries_;
    std::string leadership_;
};

using SharingDialog = DiplomacySharing;

}
