#pragma once

#include <algorithm>
#include <array>
#include <filesystem>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "frontend.hpp"
#include "diplomacy_view.hpp"
#include "native_source_layout.hpp"
#include "standalone_session.hpp"
#include "war_call_receipts.hpp"

namespace dillen::apps {

class WarChoiceDialog
{
public:
    using Session = host::StandaloneSession;
    using Entity = kernel::EntityId;
    enum class Mode { War, LimitedWar, WarGoal, CallAlly };
    struct MenuRow { Mode mode; const char* titleKey; bool enabled; const char* kind; };
    static constexpr auto OpenKey = "dip.war_choice.open";
private:
    using View = runtime::WorldQuerySnapshot;
    using Value = kernel::MechanismValue;
    using Args = runtime::SemanticEffectArguments;
    using Event = presentation::gui::GuiActionEvent;
    using Key = std::tuple<kernel::StaticDefinitionId,Entity,Entity>;
    struct Spec { Mode mode; const char* menu; const char* title; const char* program; };
    inline static constexpr std::array<Spec,4> specs_{{
        {Mode::War,"declare_war","WARTITLE","declare_war"},
        {Mode::LimitedWar,"declare_limited_war","LIMWARTITLE","declare_limited_war"},
        {Mode::WarGoal,"add_war_goal","WARGOALTITLE","add_selected_goal"},
        {Mode::CallAlly,"call_ally","CALLTITLE","call_ally"}}};
    struct Roles { Entity actor, recipient, war, target, world, outward, inward; };
    struct Choice { Key key; std::string source; int frame; bool selectable; };
    struct WarSide { Entity war, enemy; };
    static const Spec& SpecFor(Mode mode) { return specs_.at(static_cast<std::size_t>(mode)); }
    static auto Program(const std::string& name) { return kernel::StableContextProgramId("dillen.diplomacy.war_actions::" + name); }
    static const Value* Field(const Session& session, const View& view, Entity id, const char* component, const char* field)
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(type,1,field);
        return slot ? view.Components().FindField(id,type,*slot) : nullptr;
    }
    template<class Type> static const Type* As(const Value* value) { return value ? std::get_if<Type>(&value->data) : nullptr; }
    static std::string Tag(const Session& session, const View& view, Entity country)
    {
        const auto* tag = As<std::string>(Field(session,view,country,"dillen.country.identity","source_tag"));
        return tag ? *tag : std::string{};
    }
    static std::string Text(const PlayerFrontend& front,const std::string& key)
    {
        if (!front.localize || key.empty()) return {};
        const auto value = front.localize(key);
        return value == key ? std::string{} : value;
    }
    static void Fill(std::string& text, const std::string& key, const std::string& value)
    {
        const auto token = "$" + key + "$";
        for (auto pos = text.find(token); pos != std::string::npos; pos = text.find(token,pos+value.size()))
            text.replace(pos,token.size(),value);
    }
    static std::string CallCost(const Session& session)
    {
        for (const auto& document : session.NativeSources()) if (document && document->bindingName == "game.diplomacy.war_actions")
            for (const auto& item : document->interactions) if (item.identity == "call_ally")
                for (const auto& field : item.fields)
                {
                    const auto* effect = field.entry;
                    if (!effect || !effect->key || effect->key->text != "effect" || !effect->value) continue;
                    for (const auto& operation : effect->value->entries)
                        if (operation.key && operation.key->text == "spend_influence" && operation.value && operation.value->kind == syntax::NodeKind::Scalar)
                        {
                            const std::string value(operation.value->scalar.text);
                            const auto dot = value.find('.');
                            const auto whole = value.substr(0,dot);
                            const auto fraction = dot == std::string::npos ? std::string{} : value.substr(dot+1);
                            if (whole.empty() || whole.find_first_not_of("0123456789") != std::string::npos
                                || fraction.find_first_not_of("0123456789") != std::string::npos) return {};
                            return whole + "." + (fraction + "00").substr(0,2);
                        }
                }
        return {};
    }
    static std::filesystem::path Flag(const PlayerFrontend& front,const std::string& tag)
    {
        if (tag.size()!=3 || tag.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789")!=std::string::npos) return {};
        const auto path = front.Interpreter().ResolveAssetPath("gfx/flags/" + tag + ".tga","Dillen-Game/presentation");
        std::error_code error;
        return std::filesystem::is_regular_file(path,error) ? path : std::filesystem::path{};
    }
    static kernel::AlgorithmExecutionPolicy Policy()
    {
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 131072;
        return policy;
    }
    static Roles Endpoints(const Session& session, const View& view, Entity actor, Entity peer)
    {
        Roles roles{actor,peer,{},{},{},{},{}};
        const auto& worlds = view.Entities().FindByType(kernel::StableEntityTypeId("dillen.world.state"));
        if (worlds.size()==1) roles.world = worlds.front();
        const auto dispatch = kernel::StableComponentTypeId("dillen.diplomacy.dispatch_window");
        const auto from = session.Catalog().ResolveComponentFieldSlot(dispatch,1,"sender");
        const auto to = session.Catalog().ResolveComponentFieldSlot(dispatch,1,"receiver");
        if (!from || !to) return roles;
        const auto countryType = kernel::StableEntityTypeId("dillen.country").value;
        unsigned outgoing = 0, incoming = 0;
        for (const auto pair : view.Entities().FindByType(kernel::StableEntityTypeId("dillen.diplomacy.dispatch_pair")))
        {
            const auto* first = As<kernel::MechanismReference>(view.Components().FindField(pair,dispatch,*from));
            const auto* second = As<kernel::MechanismReference>(view.Components().FindField(pair,dispatch,*to));
            if (!first || !second || first->kind != kernel::MechanismReferenceKind::Entity || second->kind != first->kind
                || first->type != countryType || second->type != countryType) continue;
            if (first->value == actor.value && second->value == peer.value) { ++outgoing; roles.outward = pair; }
            if (first->value == peer.value && second->value == actor.value) { ++incoming; roles.inward = pair; }
        }
        if (outgoing != 1) roles.outward = {};
        if (incoming != 1) roles.inward = {};
        return roles;
    }
    static std::optional<Args> Arguments(const Session& session,kernel::ContextProgramId program,const Roles& roles)
    {
        const auto* context = session.Catalog().FindContextProgram(program);
        if (!context || !roles.actor) return {};
        Args args;
        args.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value,roles.actor.value,{}};
        for (const auto& bound : context->subject.roles)
        {
            const auto& name = bound.schema.name;
            Entity entity;
            const char* type = "dillen.country";
            if (name == "recipient") entity = roles.recipient;
            else if (name == "target") entity = roles.target;
            else if (name == "war") { entity = roles.war; type = "dillen.war"; }
            else if (name == "world") { entity = roles.world; type = "dillen.world.state"; }
            else if (name == "outward" || name == "inward") { entity = name == "outward" ? roles.outward : roles.inward; type = "dillen.diplomacy.dispatch_pair"; }
            else return {};
            const auto typeId = kernel::StableEntityTypeId(type).value;
            if (!entity || bound.schema.referenceKind != kernel::MechanismReferenceKind::Entity || bound.schema.referenceType != typeId) return {};
            args.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,typeId,entity.value}});
        }
        return args;
    }
    static bool Test(const Session& session,kernel::ContextProgramId program,const std::string& name,const Roles& roles)
    {
        const auto* context = session.Catalog().FindContextProgram(program);
        const auto pred = kernel::StableContextPredicateId(program,name);
        if (!context || !context->predicates.count(pred)) return false;
        const auto args = Arguments(session,program,roles);
        return args && session.Runtime().QueryContextPredicate(program,pred,*args,Policy()).outcome == kernel::AlgorithmSemanticPredicateOutcome::Match;
    }
    static bool Listed(const Session& session,const Roles& roles,Mode mode)
    { return Test(session,kernel::StableContextProgramId("dillen.diplomacy.treaty::rows"),SpecFor(mode).menu,roles); }
    static std::vector<WarSide> Opponents(const View& view,Entity actor)
    {
        std::vector<WarSide> rows;
        std::set<std::pair<Entity,Entity>> unique;
        const auto& graph = view.Relations();
        for (const bool attacks : {true,false})
        {
            const auto ours = kernel::StableRelationTypeId(attacks ? "dillen.war.attacker" : "dillen.war.defender");
            const auto theirs = kernel::StableRelationTypeId(attacks ? "dillen.war.defender" : "dillen.war.attacker");
            for (const auto id : graph.Incoming(ours,actor))
                if (const auto* side = graph.Find(id))
                    for (const auto opposite : graph.Outgoing(theirs,side->source))
                        if (const auto* enemy = graph.Find(opposite); enemy && unique.emplace(side->source,enemy->target).second)
                            rows.push_back({side->source,enemy->target});
        }
        return rows;
    }
    static bool Entry(const kernel::CompiledContextProgram& program,const std::string& key)
    {
        const auto id = kernel::StableContextEntryId(program.id,key);
        return std::any_of(program.entries.begin(),program.entries.end(),[id](const auto& entry){return entry.id == id;});
    }
    static std::string ReplyText(const PlayerFrontend& front,const Session& session,const View& view,const WarCallReceipts::Receipt& call)
    {
        const auto neighbors = [&](Entity entity,const char* relation,bool outgoing,bool incoming) {
            std::vector<Entity> result;
            const auto& graph = view.Relations();
            const auto type = kernel::StableRelationTypeId(relation);
            for (const bool forward : {true,false})
            {
                if (!(forward ? outgoing : incoming)) continue;
                for (const auto id : forward ? graph.Outgoing(type,entity) : graph.Incoming(type,entity))
                    if (const auto* edge = graph.Find(id))
                    {
                        const auto other = forward ? edge->target : edge->source;
                        if (std::find(result.begin(),result.end(),other) == result.end()) result.push_back(other);
                    }
            }
            return result;
        };
        const auto contains = [](const auto& members,Entity country){return std::find(members.begin(),members.end(),country) != members.end();};
        const auto name = [&](Entity country) {
            const auto tag = Tag(session,view,country), localized = Text(front,tag);
            return localized.empty() ? tag : localized;
        };
        const auto names = [&](const auto& members) {
            std::string list;
            for (const auto member : members)
            {
                const auto country = name(member);
                if (!country.empty()) { if (!list.empty()) list += ", "; list += country; }
            }
            return list;
        };
        const auto defenders = neighbors(call.war,"dillen.war.defender",true,false);
        const bool defends = contains(defenders,call.sender);
        auto description = Text(front,"CALLREQDESC");
        Fill(description,"COUNTRY",name(call.sender));
        Fill(description,"LIST",names(defends ? neighbors(call.war,"dillen.war.attacker",true,false) : defenders));
        if (!defends) description += Text(front,"WCRD_ATT");
        else if (contains(neighbors(call.sender,"dillen.diplomacy.alliance",true,true),call.recipient)) description += Text(front,"WCRD_DEF");
        else if (contains(neighbors(call.sender,"dillen.diplomacy.overlord",true,false),call.recipient)) description += Text(front,"WCRD_VAS");
        else if (contains(neighbors(call.sender,"dillen.diplomacy.guarantee",false,true),call.recipient)) description += Text(front,"WCRD_GUA");
        else
        {
            auto warning = Text(front,"WCRD_WARNING");
            Fill(warning,"WHO",name(call.target)); description += warning;
        }
        const auto warn = [&](const char* key,const std::vector<Entity>& countries) {
            if (countries.empty()) return;
            auto warning = Text(front,key);
            Fill(warning,"ENEMY",name(call.target)); Fill(warning,"COUNTRY",names(countries)); description += warning;
        };
        const auto allies = neighbors(call.target,"dillen.diplomacy.alliance",true,true);
        warn("CW_WARNALLIES2",allies);
        if (!defends)
        {
            warn("CW_WARNGUARANTEED2",neighbors(call.target,"dillen.diplomacy.guarantee",false,true));
            const auto master = neighbors(call.target,"dillen.diplomacy.overlord",true,false);
            if (master.size() == 1 && !contains(allies,master.front())) warn("CW_WARNOVERLORD2",master);
        }
        return description;
    }
    static std::vector<Choice> Choices(const Session& session,const View& view,Roles roles,Mode mode)
    {
        std::vector<Choice> rows;
        const auto action = Program(SpecFor(mode).program);
        const auto* command = session.Catalog().FindContextProgram(action);
        if (!command) return rows;
        if (mode == Mode::CallAlly)
        {
            const auto choice = Program("call_choice");
            for (const auto& side : Opponents(view,roles.actor))
            {
                roles.war = side.war; roles.target = side.enemy;
                if (Test(session,choice,"choice",roles))
                    rows.push_back({Key{kernel::StaticDefinitionId{},side.war,side.enemy},Tag(session,view,side.enemy),0,Test(session,choice,"selectable",roles)});
            }
            return rows;
        }
        std::vector<Entity> wars;
        if (mode == Mode::WarGoal)
            for (const auto& side : Opponents(view,roles.actor)) { if (side.enemy == roles.recipient) wars.push_back(side.war); }
        if (mode != Mode::WarGoal) wars.push_back({});
        const auto candidates = Program(mode == Mode::WarGoal ? "goal_choices" : "choices");
        const auto cbType = kernel::StableStaticDefinitionTypeId("dillen.cb_type.definition");
        for (const auto& cb : session.StaticDefinitions().All())
        {
            if (cb.type != cbType) continue;
            const auto field = cb.fields.find("source_key"), icon = cb.fields.find("sprite_index");
            if (field == cb.fields.end() || icon == cb.fields.end()) continue;
            const auto* key = As<std::string>(&field->second);
            const auto* frame = As<std::int64_t>(&icon->second);
            if (!key || !frame || !Entry(*command,*key) || !Test(session,candidates,*key,roles)) continue;
            for (const auto war : wars)
            {
                roles.war = war;
                if (wars.size() > 1 && !Test(session,action,"can_" + *key,roles)) continue;
                rows.push_back({Key{cb.id,war,Entity{}},*key,*frame > 0 && *frame <= std::numeric_limits<int>::max() ? static_cast<int>(*frame) : 0,true});
            }
        }
        std::stable_sort(rows.begin(),rows.end(),[&](const auto& left,const auto& right){
            const auto& first = session.StaticDefinitions().Find(std::get<0>(left.key))->source;
            const auto& second = session.StaticDefinitions().Find(std::get<0>(right.key))->source;
            return std::tie(first.virtualPath,first.line,first.column) < std::tie(second.virtualPath,second.line,second.column);
        });
        return rows;
    }
    static bool Admits(const Session& session,Mode mode,Roles roles,const Choice& choice)
    {
        if (!choice.selectable) return false;
        roles.war = std::get<1>(choice.key); roles.target = std::get<2>(choice.key);
        const auto program = Program(SpecFor(mode).program);
        return Test(session,program,mode == Mode::CallAlly ? "choice" : "can_" + choice.source,roles)
            && Test(session,program,"trigger",roles);
    }
    Session* session_ = nullptr;
    Entity actor_{},peer_{};
    Mode mode_ = Mode::War;
    runtime::WorldQuerySnapshotHandle snapshot_;
    Roles roles_{};
    std::vector<Choice> rows_;
    std::map<Key,std::uint64_t> ids_;
    std::optional<Key> selected_;
    std::optional<bool> canAgree_;
    std::optional<WarCallReceipts::Receipt> receipt_;
    std::string callCost_;
    bool confirmCall_ = false, committed_ = false;
    presentation::gui::GuiWindowRuntime goalWindow_,callWindow_;
    DiplomacyList goals_,enemies_;
    const Choice* Selected() const
    {
        for (const auto& row : rows_) if (selected_ && row.key == *selected_) return &row;
        return nullptr;
    }
    void Refresh()
    {
        const auto view = session_->Runtime().AcquireQuerySnapshot();
        if (snapshot_ == view) return;
        canAgree_.reset();
        snapshot_ = view;
        roles_ = Endpoints(*session_,*view,actor_,peer_);
        rows_ = Listed(*session_,roles_,mode_) ? Choices(*session_,*view,roles_,mode_) : std::vector<Choice>{};
        for (const auto& row : rows_) ids_.try_emplace(row.key,ids_.size()+1);
        if (const auto* picked = Selected(); !picked || !picked->selectable) { selected_.reset(); confirmCall_ = false; }
    }
    bool RefreshReceipt(PlayerFrontend& front)
    {
        const auto view = session_->Runtime().AcquireQuerySnapshot();
        if (view == snapshot_) return true;
        const auto live = WarCallReceipts::Read(*session_,receipt_->id);
        if (!live || !live->canRespond || live->status != "pending" || live->recipient != peer_ || live->sender != actor_
            || live->war != receipt_->war || live->target != receipt_->target || live->createdUnits != receipt_->createdUnits
            || live->dialogUntil != receipt_->dialogUntil || live->automatic != receipt_->automatic || live->value != receipt_->value
            || session_->Runtime().AcquireQuerySnapshot() != view)
        { Close(front); return false; }
        receipt_->canAccept = live->canAccept; receipt_->canReject = live->canReject;
        snapshot_ = view;
        return true;
    }
public:
    static std::optional<Mode> ModeForKind(std::string_view kind)
    {
        for (const auto& spec : specs_) if (kind == spec.menu) return spec.mode;
        return {};
    }
    static std::vector<MenuRow> Menu(const Session& session,Entity actor,Entity peer)
    {
        std::vector<MenuRow> menu;
        if (!session.IsReady() || !actor || !peer || actor == peer) return menu;
        const auto view = session.Runtime().AcquireQuerySnapshot();
        Roles roles{actor,peer,{},{},{},{},{}};
        for (const auto& spec : specs_) if (Listed(session,roles,spec.mode))
        {
            if (spec.mode == Mode::WarGoal) roles = Endpoints(session,*view,actor,peer);
            const auto choices = Choices(session,*view,roles,spec.mode);
            menu.push_back({spec.mode,spec.title,std::any_of(choices.begin(),choices.end(),[](const auto& row){return row.selectable;}),spec.menu});
        }
        return menu;
    }
    bool Open(PlayerFrontend& front,Session& session,Entity actor,Entity peer,Mode mode)
    {
        if (IsOpen() || !session.IsReady() || !actor || !peer || actor == peer
            || !goalWindow_.Bind(front.Interpreter(),"DeclareWarDialog")
            || (mode == Mode::CallAlly && !callWindow_.Bind(front.Interpreter(),"WarCallRequestDialog"))) return false;
        const bool calls = mode == Mode::CallAlly;
        if (!front.Interpreter().FindWindow(calls ? "wargoal_country_item" : "wargoal_item")) return false;
        (calls ? enemies_ : goals_).Bind(front.Interpreter(),calls ? "country_list" : "wargoal_list",calls ? "wargoal_country_item" : "wargoal_item");
        session_ = &session; actor_ = actor; peer_ = peer; mode_ = mode; committed_ = false;
        callCost_ = calls ? CallCost(session) : std::string{};
        Refresh();
        if (std::none_of(rows_.begin(),rows_.end(),[](const auto& row){return row.selectable;})) { Close(front); return false; }
        front.data.Set(OpenKey,true);
        return true;
    }
    bool OpenReceipt(PlayerFrontend& front,Session& session,Entity recipient,Entity id)
    {
        if (IsOpen() || !session.IsReady() || !recipient || !id) return false;
        const auto view = session.Runtime().AcquireQuerySnapshot();
        auto shown = WarCallReceipts::Read(session,id);
        if (!view || !shown || shown->recipient != recipient || shown->status != "pending" || !shown->canRespond
            || session.Runtime().AcquireQuerySnapshot() != view || !callWindow_.Bind(front.Interpreter(),"WarCallRequestDialog")) return false;
        session_ = &session; actor_ = shown->sender; peer_ = recipient; mode_ = Mode::CallAlly; committed_ = false;
        receipt_ = std::move(shown); snapshot_ = view;
        front.data.Set(OpenKey,true);
        return true;
    }
    bool IsOpen() const { return session_ != nullptr; }
    bool LastCommitted() const { return committed_; }
    void Close(PlayerFrontend& front)
    {
        session_ = nullptr; snapshot_.reset(); rows_.clear(); ids_.clear(); selected_.reset(); canAgree_.reset(); receipt_.reset(); confirmCall_ = false;
        front.data.Set(OpenKey,false);
    }
    bool Escape(PlayerFrontend& front)
    {
        if (!IsOpen()) return false;
        if (!receipt_ && confirmCall_) { confirmCall_ = false; selected_.reset(); canAgree_.reset(); }
        else Close(front);
        return true;
    }
    bool Scroll(int horizontal,int vertical,int delta)
    { return IsOpen() && !receipt_ && !confirmCall_ && (mode_ == Mode::CallAlly ? enemies_ : goals_).Scroll(horizontal,vertical,delta); }
    void Append(PlayerFrontend& front)
    {
        if (!IsOpen()) return;
        if (receipt_) { if (!RefreshReceipt(front)) return; }
        else Refresh();
        const auto* picked = Selected();
        const bool calls = mode_ == Mode::CallAlly;
        const bool request = confirmCall_ || receipt_.has_value();
        const auto& window = request ? callWindow_ : goalWindow_;
        const auto actorTag = Tag(*session_,*snapshot_,actor_), peerTag = Tag(*session_,*snapshot_,peer_);
        const auto actor = Text(front,actorTag), peer = Text(front,peerTag);
        const auto left = Flag(front,actorTag), right = Flag(front,peerTag);
        std::string description,tip;
        if (receipt_) description = ReplyText(front,*session_,*snapshot_,*receipt_);
        else if (calls && picked)
        {
            description = Text(front,"CALLNEWDESC"); Fill(description,"COUNTRY",peer);
            if (!callCost_.empty())
            {
                auto cost = Text(front,"DIP_INFLUENCECOST");
                if (!cost.empty()) { Fill(cost,"COST",callCost_); if (!description.empty()) description += "\n"; description += cost; }
            }
            tip = Text(front,"CALLREQDESC"); Fill(tip,"COUNTRY",peer); Fill(tip,"LIST",Text(front,picked->source));
        }
        else if (picked)
        {
            description = Text(front,picked->source + "_setup");
            Fill(description,"ACTOR",actor); Fill(description,"RECIPIENT",peer);
            if (description.find("$THIRD$") != std::string::npos || description.find("$STATE$") != std::string::npos) description.clear();
        }
        auto& data = front.data;
        data.Set("war_choice.title",Text(front,SpecFor(mode_).title)); data.Set("war_choice.description",description);
        data.Set("war_choice.tip",tip);
        data.Set("war_choice.left",!left.empty()); data.Set("war_choice.right",!right.empty());
        data.Set("war_choice.goals",!calls); data.Set("war_choice.enemies",calls && !request);
        data.Set("war_choice.agree",Text(front,request ? "ACCEPT" : "PW_I_DO"));
        data.Set("war_choice.decline",Text(front,request ? "DECLINE" : "PW_RUN_AWAY"));
        if (!receipt_ && !canAgree_) canAgree_ = picked && (!calls || confirmCall_) && Admits(*session_,mode_,roles_,*picked);
        data.Set("war_choice.can_agree",receipt_ ? receipt_->canAccept : *canAgree_);
        auto context = front.Context(data);
        if (const auto* pos = front.Interpreter().FindPosition("diplo_request_pos"))
        {
            context.windowOffsetX += context.rootClientRect.width / 2 + pos->x - window.Definition()->rect.x;
            context.windowOffsetY += context.rootClientRect.height / 2 + pos->y - window.Definition()->rect.y;
        }
        auto widgets = window.ResolveLayout(context);
        auto labels = window.BuildTextCommands(context);
        if (!request)
        {
            const auto* icons = front.Interpreter().FindSprite("GFX_diplo_wargoal_icons");
            std::vector<DiplomacyList::Row> rows;
            for (const auto& row : rows_)
            {
                auto& line = rows.emplace_back(DiplomacyList::Row{ids_.at(row.key),{}});
                line.data.Set("war_choice.name",Text(front,row.source));
                line.data.Set("war_choice.frame",row.frame);
                line.data.Set("war_choice.has_icon",icons && row.frame > 0 && row.frame <= icons->frameCount);
                std::string rowTip;
                if (calls) { rowTip = Text(front,"CALLREQDESC"); Fill(rowTip,"COUNTRY",peer); Fill(rowTip,"LIST",Text(front,row.source)); }
                line.data.Set("war_choice.row_tip",rowTip);
                line.data.Set("war_choice.selectable",row.selectable);
            }
            (calls ? enemies_ : goals_).Append(widgets,labels,rows,[&](const auto& values){return front.Context(values);});
        }
        for (auto& widget : widgets)
        {
            widget.zOrder += 16000; widget.order = front.modalWidgets.size();
            if (widget.visible && widget.definition)
            {
                if (receipt_ && widget.definition->name == "DeclineButton") widget.enabled = widget.enabled && receipt_->canReject;
                if (widget.definition->name == "LeftShield" && !left.empty()) front.maskedSprites.push_back({widget,left});
                if (widget.definition->name == "RightShield" && !right.empty()) front.maskedSprites.push_back({widget,right});
            }
            front.modalWidgets.push_back(std::move(widget));
        }
        for (auto& label : labels) { label.zOrder += 16000; front.modalText.push_back(std::move(label)); }
    }
    bool Handle(const Event& event,PlayerFrontend& front)
    {
        if (!IsOpen() || event.action.compare(0,21,"diplomacy.war_choice.") != 0) return false;
        if (event.phase != presentation::gui::GuiActionPhase::Click) return true;
        const auto op = event.action.substr(21);
        if (receipt_)
        {
            const bool accept = op == "agree" && event.sourceWidgetName == "AgreeButton";
            const bool reject = op == "close" && event.sourceWidgetName == "DeclineButton";
            if (event.sourceListName.empty() && !event.hasItemId && ((accept && receipt_->canAccept) || (reject && receipt_->canReject))
                && WarCallReceipts::Respond(*session_,peer_,*receipt_,accept))
            { committed_ = true; Close(front); }
            return true;
        }
        const auto published = snapshot_;
        Refresh();
        if (op == "close" && (event.sourceWidgetName == "DeclineButton" || event.sourceWidgetName == "cancel_select")) return Escape(front);
        if (published != snapshot_) return true;
        const bool calls = mode_ == Mode::CallAlly;
        if (!confirmCall_ && op == (calls ? "enemy" : "goal") && event.hasItemId && event.sourceListIndex >= 0
            && event.sourceListName == (calls ? "country_list" : "wargoal_list") && event.sourceWidgetName == (calls ? "select_country" : "select_goal")
            && static_cast<std::size_t>(event.sourceListIndex) < rows_.size())
        {
            const auto& row = rows_[event.sourceListIndex];
            if (row.selectable && ids_.at(row.key) == event.itemId) { selected_ = row.key; confirmCall_ = calls; canAgree_.reset(); }
            return true;
        }
        const auto* picked = Selected();
        if (op == "agree" && event.sourceWidgetName == "AgreeButton" && event.sourceListName.empty() && !event.hasItemId
            && picked && (!calls || confirmCall_) && Admits(*session_,mode_,roles_,*picked))
        {
            auto live = roles_;
            live.war = std::get<1>(picked->key); live.target = std::get<2>(picked->key);
            const auto program = Program(SpecFor(mode_).program);
            if (const auto args = Arguments(*session_,program,live))
            {
                const auto entry = calls ? std::optional<kernel::ContextEntryId>{} : std::optional<kernel::ContextEntryId>{kernel::StableContextEntryId(program,picked->source)};
                if (session_->Runtime().ApplyContextProgram(program,entry,*args,session_->World().Tick(),Policy()))
                { committed_ = true; Close(front); }
            }
        }
        return true;
    }
};

}
