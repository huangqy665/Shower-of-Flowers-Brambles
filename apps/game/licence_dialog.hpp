#pragma once

#include "diplomacy_view.hpp"
#include "licence_orders.hpp"

namespace dillen::apps {

class DiplomacyLicenceDialog
{
    using Session = host::StandaloneSession;
    using Entity = kernel::EntityId;
    using Gui = presentation::gui::GuiWindowRuntime;
    using Event = presentation::gui::GuiActionEvent;
    using Phase = presentation::gui::GuiActionPhase;
    using Value = kernel::MechanismValue;
    static constexpr auto OpenKey = "dip.licence.open";
    Session* session_ = nullptr;
    Entity buyer_{}, seller_{}, offer_{};
    LicenceOrders::Terms terms_{};
    LicenceCatalogue catalogue_;
    std::map<std::uint64_t,bool> grey_;
    Gui window_;
    DiplomacyList list_;
    int place_ = 500, trackStart_ = 0, travel_ = 0, thumbWidth_ = 0;
    bool short_ = false;
    static std::string Text(const PlayerFrontend& ui, const std::string& key)
    {
        if (key.empty() || !ui.localize) return {};
        const auto result = ui.localize(key);
        return key == result ? std::string{} : result;
    }
    static std::string Fixed(std::int64_t milli, int places)
    {
        return std::to_string(milli / 1000) + "." + std::to_string(1000 + milli % 1000).substr(1,places);
    }
    static void Fill(std::string& text, const std::string& key, const std::string& value)
    {
        const auto slot = "$" + key + "$";
        for (auto at = text.find(slot); at != std::string::npos; at = text.find(slot, at + value.size())) text.replace(at,slot.size(),value);
    }
    std::string Tag(Entity id) const
    {
        const auto* value = LicenceCatalogue::Field(*session_,*session_->Runtime().AcquireQuerySnapshot(),id,"dillen.country.identity","source_tag");
        const auto* name = value ? std::get_if<std::string>(&value->data) : nullptr;
        return name ? *name : std::string{};
    }
    static std::filesystem::path Flag(const PlayerFrontend& front, const std::string& tag)
    {
        if (tag.size() != 3 || tag.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != std::string::npos) return {};
        const auto path = front.Interpreter().ResolveAssetPath("gfx/flags/" + tag + ".tga","Dillen-Game/presentation");
        std::error_code error;
        return std::filesystem::is_regular_file(path,error) ? path : std::filesystem::path{};
    }
    bool OnDebt() const
    {
        const auto view = session_->Runtime().AcquireQuerySnapshot();
        const auto& graph = view->Relations();
        if (graph.Incoming(kernel::StableRelationTypeId("dillen.war.attacker"),buyer_).empty()
            && graph.Incoming(kernel::StableRelationTypeId("dillen.war.defender"),buyer_).empty()) return false;
        for (const auto edge : graph.Outgoing(kernel::StableRelationTypeId("dillen.diplomacy.debt_permission"),buyer_))
            if (const auto* link = graph.Find(edge); link && link->target == seller_) return true;
        return false;
    }
    void ReadTerms(PlayerFrontend& front)
    {
        if (offer_) return;
        if (catalogue_.publication != session_->Runtime().AcquireQuerySnapshot())
        {
            catalogue_.Refresh(front,*session_,buyer_,seller_);
            if (!catalogue_.Find(terms_.design)) { terms_.design = {}; short_ = false; }
        }
        const auto cash = std::max<std::int64_t>(0,catalogue_.cash.value_or(0));
        terms_.moneyMilli = cash / 1000 * place_ + (cash % 1000 * place_) / 1000;
        for (const auto& row : catalogue_.rows)
        {
            const auto units = terms_.serial * terms_.parallel;
            auto& grey = grey_[row.id.value];
            if (!row.manpower || !catalogue_.men || *row.manpower > std::numeric_limits<std::int64_t>::max() / units) grey = true;
            else if (*row.manpower * units != *catalogue_.men) grey = *row.manpower * units > *catalogue_.men;
            if (terms_.design == row.id) short_ = grey;
        }
    }
    bool CanSend() const
    {
        return terms_.design && !short_ && catalogue_.cash && terms_.moneyMilli <= std::numeric_limits<std::int64_t>::max() / (terms_.serial * terms_.parallel);
    }
public:
    bool IsOpen() const { return session_ != nullptr; }
    Entity LastOffer() const { return last_; }
    bool Open(PlayerFrontend& front, Session& session, Entity buyer, Entity seller)
    {
        if (!LicenceOrders::CanOpen(session,buyer,seller) || !front.Interpreter().FindWindow("prod_share_entry")
            || !window_.Bind(front.Interpreter(),"LicenceDialog")) return false;
        list_.Bind(front.Interpreter(),"tech_list","prod_share_entry");
        session_ = &session; buyer_ = buyer; seller_ = seller; offer_ = {}; last_ = {};
        catalogue_ = {}; terms_ = {}; grey_.clear(); place_ = 500; short_ = false;
        front.data.Set(OpenKey,true);
        ReadTerms(front);
        return true;
    }
    bool OpenReply(PlayerFrontend& front, Session& session, Entity seller, Entity id)
    {
        const auto quote = LicenceOrders::Read(session,id);
        if (!quote || quote->seller != seller || !LicenceOrders::StaysOpen(session,*quote).value_or(false)
            || !window_.Bind(front.Interpreter(),"LicenceReplyDialog")) return false;
        session_ = &session; buyer_ = quote->buyer; seller_ = seller; offer_ = id; last_ = {}; terms_ = quote->terms;
        front.data.Set(OpenKey,true);
        return true;
    }
    void Close(PlayerFrontend& front) { session_ = nullptr; offer_ = {}; catalogue_ = {}; grey_.clear(); front.data.Set(OpenKey,false); }
    bool Escape(PlayerFrontend& front)
    {
        if (!IsOpen()) return false;
        if (offer_ && !LicenceOrders::Answer(*session_,seller_,offer_,false)) return false;
        Close(front);
        return true;
    }
    bool Scroll(int x, int y, int delta) { return IsOpen() && !offer_ && list_.Scroll(x,y,delta); }
    void Append(PlayerFrontend& front)
    {
        if (!session_) return;
        if (offer_)
        {
            const auto live = LicenceOrders::Read(*session_,offer_);
            if (!live || live->status != "pending" || live->seller != seller_) { Close(front); return; }
            const auto valid = LicenceOrders::StaysOpen(*session_,*live);
            if (!valid.value_or(false)) { Close(front); return; }
        }
        ReadTerms(front);
        const auto left = Flag(front,Tag(buyer_)), right = Flag(front,Tag(seller_));
        presentation::gui::GuiDataRegistry data;
        data.Set("licence.left",!left.empty()); data.Set("licence.right",!right.empty());
        data.Set("licence.title",Text(front,"BUYLICENCETITLE")); data.Set("licence.agree",Text(front,"ACCEPT")); data.Set("licence.decline",Text(front,"DECLINE"));
        data.Set("licence.can_agree",bool(offer_) || CanSend()); data.Set("licence.debt",OnDebt());
        data.Set("licence.serial",std::to_string(terms_.serial)); data.Set("licence.parallel",std::to_string(terms_.parallel));
        data.Set("licence.serial_minus",terms_.serial > 1); data.Set("licence.serial_plus",terms_.serial < 99);
        data.Set("licence.paralell_minus",terms_.parallel > 1); data.Set("licence.paralell_plus",terms_.parallel < 99);
        auto desc = Text(front,offer_ ? "ASKBUYLICENCEREQDESC" : terms_.design ? "BUYLICENCENEWDESC" : "BUYLICENCENONE");
        if (terms_.design)
        {
            const auto* type = session_->StaticDefinitions().Find(terms_.design);
            const std::string* unit = nullptr;
            if (type)
                if (const auto field = type->fields.find("source_key"); field != type->fields.end())
                    unit = std::get_if<std::string>(&field->second.data);
            const auto count = terms_.serial * terms_.parallel;
            if (!unit || terms_.moneyMilli > std::numeric_limits<std::int64_t>::max() / count) desc.clear();
            else
            {
                Fill(desc,"TYPE",Text(front,*unit)); Fill(desc,"ACTOR",Text(front,Tag(buyer_)));
                Fill(desc,"NUM",std::to_string(offer_ ? count : terms_.serial)); Fill(desc,"RUNS",std::to_string(terms_.parallel));
                Fill(desc,offer_ ? "CASH" : "PAY",Fixed(terms_.moneyMilli * count,offer_ ? 2 : 1));
            }
        }
        data.Set("licence.description",desc);
        auto context = front.Context(data);
        if (!offer_)
            if (const auto* anchor = front.Interpreter().FindPosition("diplo_request_pos"))
            {
                context.windowOffsetX += context.rootClientRect.width / 2 + anchor->x - window_.Definition()->rect.x;
                context.windowOffsetY += context.rootClientRect.height / 2 + anchor->y - window_.Definition()->rect.y;
            }
        auto widgets = window_.ResolveLayout(context);
        auto labels = window_.BuildTextCommands(context);
        if (!offer_)
        {
            std::vector<DiplomacyList::Row> choices;
            for (const auto& row : catalogue_.rows)
            {
                auto& entry = choices.emplace_back(DiplomacyList::Row{row.id.value,{}});
                entry.data.Set("licence.model",row.model); entry.data.Set("licence.counter",row.counter);
                entry.data.Set("licence.has_counter",!row.counter.empty()); entry.data.Set("licence.can_select",!grey_.at(row.id.value));
                auto tip = Text(front,row.key);
                if (row.manpower && grey_.at(row.id.value)) { tip = Text(front,"BUYLICENCE_MPCOST"); Fill(tip,"COST",Fixed(*row.manpower,1)); }
                entry.data.Set("licence.tip",tip);
            }
            list_.Append(widgets,labels,choices,[&](const auto& values){ return front.Context(values); });
            const auto find = [&](std::string_view name) -> presentation::gui::GuiResolvedWidget* {
                for (auto& widget : widgets) if (widget.definition && widget.definition->name == name) return &widget;
                return nullptr;
            };
            auto* bar = find("money_slider"); auto* track = find("landslider_TrackButton"); auto* thumb = find("landslider_SliderButton");
            auto* less = find("landslider_upButton"); auto* more = find("landslider_downButton");
            if (bar && track && thumb && less && more)
            {
                less->rect.x = bar->rect.x; more->rect.x = bar->rect.x + bar->rect.width - more->rect.width;
                trackStart_ = track->rect.x = less->rect.x + less->rect.width; thumbWidth_ = thumb->rect.width;
                track->rect.width = std::max(thumbWidth_,more->rect.x - trackStart_); travel_ = track->rect.width - thumbWidth_;
                thumb->rect.x = trackStart_ + static_cast<int>((travel_ * place_ + 500) / 1000);
                for (auto* part : {less,more,track,thumb}) part->rect.y = bar->rect.y + (bar->rect.height - part->rect.height) / 2;
                thumb->zOrder = std::max(thumb->zOrder,track->zOrder + 1);
                if (thumb < track) std::iter_swap(thumb,track);
            }
        }
        for (auto& widget : widgets)
        {
            widget.zOrder += 16000; widget.order = front.modalWidgets.size();
            if (widget.visible && widget.definition)
            {
                const auto& name = widget.definition->name;
                if (name == "select_frame") widget.sourcedFrame = widget.listItemId == terms_.design.value ? 2 : 1;
                if (name == "LeftShield" && !left.empty()) front.maskedSprites.push_back({widget,left});
                if (name == "RightShield" && !right.empty()) front.maskedSprites.push_back({widget,right});
            }
            front.modalWidgets.push_back(std::move(widget));
        }
        for (auto& label : labels) { label.zOrder += 16000; front.modalText.push_back(std::move(label)); }
    }
    bool Handle(const Event& event, PlayerFrontend& front)
    {
        if (!session_ || event.action.compare(0,18,"diplomacy.licence.") != 0) return false;
        const auto op = event.action.substr(18);
        if (op == "price" && !offer_ && travel_ > 0 && (event.sourceWidgetName == "landslider_SliderButton" || event.sourceWidgetName == "landslider_TrackButton"))
        {
            const auto found = event.parameters.find("dragx");
            if (found != event.parameters.end())
            {
                int pointer{};
                const auto parsed = std::from_chars(found->second.data(),found->second.data() + found->second.size(),pointer);
                if (parsed.ec == std::errc{} && parsed.ptr == found->second.data() + found->second.size())
                    place_ = std::clamp(static_cast<int>(std::lround((pointer - trackStart_ - thumbWidth_ / 2) * 1000.0 / travel_)),0,1000);
            }
            return true;
        }
        if (event.phase != Phase::Click) return true;
        if (op == "decline" && event.sourceWidgetName == "DeclineButton") return Escape(front);
        if (op == "agree" && event.sourceWidgetName == "AgreeButton")
        {
            if (offer_) { if (LicenceOrders::Answer(*session_,seller_,offer_,true)) Close(front); }
            else
            {
                ReadTerms(front);
                if (CanSend()) if (const auto sent = LicenceOrders::Send(front,*session_,buyer_,seller_,terms_)) { last_ = *sent; Close(front); }
            }
            return true;
        }
        if (offer_) return true;
        if (op == "select" && event.sourceWidgetName == "select_frame" && event.hasItemId && event.sourceListName == "tech_list")
        {
            const kernel::StaticDefinitionId id{event.itemId};
            if (catalogue_.Find(id) && !grey_.at(id.value)) { terms_.design = id; short_ = false; }
        }
        else if (op == "serial_plus" && event.sourceWidgetName == op && terms_.serial < 99) ++terms_.serial;
        else if (op == "serial_minus" && event.sourceWidgetName == op && terms_.serial > 1) --terms_.serial;
        else if (op == "paralell_plus" && event.sourceWidgetName == op && terms_.parallel < 99) ++terms_.parallel;
        else if (op == "paralell_minus" && event.sourceWidgetName == op && terms_.parallel > 1) --terms_.parallel;
        else if (op == "price_less" && event.sourceWidgetName == "landslider_upButton" && place_ > 0) --place_;
        else if (op == "price_more" && event.sourceWidgetName == "landslider_downButton" && place_ < 1000) ++place_;
        return true;
    }
private:
    Entity last_{};
};

}
