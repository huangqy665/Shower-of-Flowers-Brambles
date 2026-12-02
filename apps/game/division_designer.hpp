#pragma once

#include "economy_panels.hpp"
#include "diplomacy_view.hpp"

namespace dillen::apps {

class DivisionDesigner
{
    using Session = host::StandaloneSession;
    using Country = kernel::EntityId;
    using Value = kernel::MechanismValue;
    using Data = presentation::gui::GuiDataRegistry;
    using Widget = presentation::gui::GuiResolvedWidget;
    using Label = presentation::gui::GuiTextCommand;
    using Event = presentation::gui::GuiActionEvent;
    using Definition = kernel::StaticDefinition;
    using Stats = std::map<std::string, double>;
    struct Unit {
        std::uint64_t id{};
        std::string key, name, group, counter, button, practical;
        std::filesystem::path photo;
        Stats stats;
        double priority{}, minimum{}, fraction{};
        std::optional<std::int64_t> remaining;
        bool available = false;
    };
    struct Slot { std::uint64_t id; std::string key; };
    struct Preset { std::string name; std::vector<std::string> units; };
    inline static constexpr const char* columns_[] = {"prio","str","org","cw","sa","ha","piercing","armored",
        "aa","def","tou","ad","sof","speed","sup","sc","fc","off","ic","mp","time"};
public:
    bool Open(PlayerFrontend& front, Session& session, Country player)
    {
        Close();
        committed_ = false;
        if (!session.IsReady() || !player) return false;
        const auto& gui = front.Interpreter();
        if (!designer_.Bind(gui, "division_designer") || !picker_.Bind(gui, "brigade_picker")
            || !gain_.Bind(gui, "on_complete_entry")) throw std::runtime_error("Missing native division designer windows");
        selectedList_.Bind(gui, "brigade_queue", "brigade_entry");
        pickerList_.Bind(gui, "queue", "brigade_entry_2");
        session_ = &session; runtime_ = &session.Runtime(); catalog_ = &session.Catalog(); player_ = player;
        for (const auto& asset : session.PresentationAssets())
            if (asset.canonicalName == "dillen.presentation.economy_panels.divisiondesigner_bindings")
            {
                const auto found = asset.properties.find("brigades_in_division");
                if (found == asset.properties.end()) break;
                const auto& value = found->second;
                int limit{};
                const auto parsed = std::from_chars(value.data(), value.data() + value.size(), limit);
                if (parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size() && limit >= 2) base_ = limit;
                break;
            }
        if (!Refresh(front, session, player)) return false;
        return true;
    }

    void Close()
    {
        session_ = nullptr; runtime_ = nullptr; catalog_ = nullptr; view_.reset(); resolver_.reset(); transaction_ = {};
        units_.clear(); byId_.clear(); design_.clear(); presets_.clear(); sortDirections_.clear();
        sort_ = "prio"; ascending_ = false; serial_ = 1; base_ = 0; maximum_ = 0; nextSlot_ = 1;
        preset_ = 0; dirty_ = true; error_.clear(); spent_.reset();
    }
    bool IsOpen() const { return session_ != nullptr; }
    bool TakeCommitted() { return std::exchange(committed_, false); }
    const std::string& LastError() const { return error_; }
    bool Scroll(int horizontal, int vertical, int steps)
    { return IsOpen() && (pickerList_.Scroll(horizontal, vertical, steps) || selectedList_.Scroll(horizontal, vertical, steps)); }

    bool Handle(const Event& event, PlayerFrontend& front, Session& session, Country player)
    {
        if (event.phase != presentation::gui::GuiActionPhase::Click || event.action.compare(0, 9, "division.") != 0) return false;
        if (event.action == "division.open") return Open(front, session, player);
        if (!IsOpen()) return false;
        if (event.action == "division.back") { Close(); return true; }
        if (!Refresh(front, session, player)) return true;
        if (event.action == "division.add" && event.sourceListName == "division.choices" && event.hasItemId)
        {
            const auto unit = byId_.find(event.itemId);
            if (unit == byId_.end() || !CanAdd(units_.at(unit->second))) return true;
            const auto& brigade = units_.at(unit->second);
            const auto at = std::find_if(design_.begin(), design_.end(), [&](const Slot& slot) {
                return units_.at(slot.key).priority < brigade.priority;
            });
            design_.insert(at, {nextSlot_++, brigade.key}); preset_ = 0; dirty_ = true;
        }
        else if (event.action == "division.remove" && event.sourceListName == "division.design" && event.hasItemId)
        {
            const auto at = std::find_if(design_.begin(), design_.end(), [&](const Slot& slot) { return slot.id == event.itemId; });
            if (at != design_.end()) { design_.erase(at); preset_ = 0; dirty_ = true; }
        }
        else if (event.action == "division.template")
        {
            for (std::size_t index = 0; index < presets_.size(); ++index)
                if (event.sourceWidgetName == "divdesign_button" + std::to_string(index + 1) && Fits(presets_[index].units))
                {
                    design_.clear();
                    for (const auto& key : presets_[index].units) design_.push_back({nextSlot_++, key});
                    preset_ = index + 1; selectedList_.ResetScroll(); dirty_ = true; break;
                }
        }
        else if (event.action == "division.sort")
        {
            for (const auto* column : columns_)
                if (event.sourceWidgetName == std::string("sort_") + column)
                {
                    sort_ = column; ascending_ = sortDirections_[sort_]; sortDirections_[sort_] = !ascending_;
                    pickerList_.ResetScroll(); break;
                }
        }
        else if (event.action == "division.serial_more" || event.action == "division.serial_less")
        {
            serial_ = std::clamp(serial_ + (event.action == "division.serial_more" ? 1 : -1), 1, 99);
            dirty_ = true;
        }
        else if (event.action == "division.order")
        {
            Preview();
            if (spent_)
            {
                const auto result = runtime_->ApplySemanticTransaction(transaction_, Arguments(), view_->Tick(), Policy());
                if (result && result.commit && result.commit->Changed()) { Close(); committed_ = true; }
                else { error_ = result.effects.message.empty() ? result.precondition.message : result.effects.message; dirty_ = true; }
            }
        }
        return true;
    }

    void Append(PlayerFrontend& front, Session& session, Country player)
    {
        if (!IsOpen() || !Refresh(front, session, player)) return;
        if (dirty_) Preview();
        Render(front);
    }

private:
    template<class Type> static const Type* As(const Value* value)
    { return value ? std::get_if<Type>(&value->data) : nullptr; }
    template<class Map> static const Value* Get(const Map& map, const std::string& key)
    { const auto at = map.find(key); return at == map.end() ? nullptr : &at->second; }
    static const Value* Member(const Value* value, const std::string& key)
    { const auto* object = As<Value::Object>(value); return object ? Get(*object, key) : nullptr; }
    static std::optional<double> Number(const Value* value)
    {
        if (const auto* decimal = As<double>(value); decimal && std::isfinite(*decimal)) return *decimal;
        if (const auto* integer = As<std::int64_t>(value)) return static_cast<double>(*integer);
        return {};
    }
    static bool Flag(const Value* value) { const auto* flag = As<bool>(value); return flag && *flag; }
    static std::string Text(const PlayerFrontend& front, const std::string& key)
    {
        auto text = front.localize ? front.localize(key) : std::string{};
        return text == key ? std::string{} : text;
    }
    const Value* Field(Country owner, const char* component, const char* name) const
    {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = catalog_->ResolveComponentFieldSlot(type, 1, name);
        return slot ? view_->Components().FindField(owner, type, *slot) : nullptr;
    }
    static const char* Stat(const std::string& column)
    {
        for (const auto& entry : production_builder_detail::columns) if (column == entry.widget) return entry.field;
        return "";
    }
    bool Refresh(PlayerFrontend& front, Session& session, Country player)
    {
        if (&session != session_ || !session.IsReady() || &session.Runtime() != runtime_ || &session.Catalog() != catalog_ || player != player_)
        { Close(); return false; }
        const auto snapshot = runtime_->AcquireQuerySnapshot();
        if (snapshot == view_) return true;
        if (view_ && snapshot->Publication() <= view_->Publication()) { Close(); return false; }
        view_ = snapshot;
        const auto* exile = As<bool>(Field(player_, "dillen.country.lifecycle", "government_in_exile"));
        if (!Flag(Field(player_, "dillen.country.lifecycle", "active")) || !exile || *exile) { Close(); return false; }
        Load(front);
        dirty_ = true;
        return true;
    }
    bool Fits(const std::vector<std::string>& keys) const
    {
        if (!maximum_ || keys.empty() || keys.size() > static_cast<std::size_t>(maximum_)) return false;
        std::map<std::string, std::int64_t> counts;
        for (const auto& key : keys)
        {
            const auto unit = units_.find(key);
            if (unit == units_.end() || !unit->second.available) return false;
            counts[key] += serial_;
            if (unit->second.remaining && counts[key] > *unit->second.remaining) return false;
        }
        return true;
    }
    std::vector<std::string> Keys() const
    {
        std::vector<std::string> result;
        for (const auto& slot : design_) result.push_back(slot.key);
        return result;
    }
    bool CanAdd(const Unit& unit) const
    { auto keys = Keys(); keys.push_back(unit.key); return Fits(keys); }

    void Load(const PlayerFrontend& front);
    void Limits();
    void Preview();
    void Render(PlayerFrontend& front);
    runtime::SemanticEffectArguments Arguments() const
    {
        runtime::SemanticEffectArguments args;
        args.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, player_.value, {}};
        args.roles.resize(transaction_.effects.subject.roles.size());
        return args;
    }
    kernel::AlgorithmExecutionPolicy Policy() const
    {
        kernel::AlgorithmExecutionPolicy policy;
        constexpr std::uint32_t workPerSlot = 131072;
        const auto slots = std::min<std::size_t>(design_.size(), std::numeric_limits<std::uint32_t>::max() / workPerSlot - 2);
        policy.instructionBudget = workPerSlot * (static_cast<std::uint32_t>(slots) + 2);
        return policy;
    }
    Session* session_{};
    runtime::KernelRuntime* runtime_{};
    const kernel::FrozenRuntimeCatalog* catalog_{};
    runtime::WorldQuerySnapshotHandle view_;
    Country player_{};
    std::shared_ptr<kernel::AlgorithmSemanticResolutionCache> resolver_;
    kernel::AlgorithmSemanticContextTransaction transaction_;
    presentation::gui::GuiWindowRuntime designer_, picker_, gain_;
    DiplomacyList selectedList_, pickerList_;
    std::map<std::string, Unit> units_;
    std::map<std::uint64_t, std::string> byId_;
    std::vector<Slot> design_;
    std::vector<Preset> presets_;
    std::map<std::string, bool> sortDirections_;
    std::size_t preset_{};
    std::uint64_t nextSlot_{1};
    int serial_ = 1, base_{}, maximum_{};
    std::string sort_ = "prio", error_;
    std::optional<double> spent_;
    bool ascending_{}, dirty_ = true, committed_{};
};

inline void DivisionDesigner::Load(const PlayerFrontend& front)
{
    const auto* tag = As<std::string>(Field(player_, "dillen.country.identity", "source_tag"));
    const auto* levels = Field(player_, "dillen.country.projects", "levels");
    const auto* sources = Field(player_, "dillen.country.technology", "source_levels");
    const bool current = Flag(Field(player_, "dillen.country.technology", "catalog_ready")) && sources && levels && *sources == *levels;
    const bool initialized = Flag(Field(player_, "dillen.country.projects", "technology_initialized"));
    const auto unitType = kernel::StableStaticDefinitionTypeId("dillen.unit.definition");
    const auto techType = kernel::StableStaticDefinitionTypeId("dillen.technology.definition");
    const auto& gui = front.Interpreter();
    std::set<std::string> unlocked;
    std::vector<const Definition*> techs;
    for (const auto& definition : session_->StaticDefinitions().All())
        if (definition.type == techType) techs.push_back(&definition);
    std::sort(techs.begin(), techs.end(), [](const auto* first, const auto* second) {
        return std::tie(first->source.virtualPath, first->source.line, first->source.column, first->canonicalName)
            < std::tie(second->source.virtualPath, second->source.line, second->source.column, second->canonicalName);
    });
    double bonus = 0;
    for (const auto* tech : techs)
    {
        const auto* key = As<std::string>(Get(tech->fields, "source_key"));
        const auto* level = key ? As<std::int64_t>(Member(levels, *key)) : nullptr;
        if (!level || *level <= 0) continue;
        bonus += Number(Get(tech->fields, "division_size")).value_or(0) * *level;
        if (const auto* adds = As<Value::List>(Get(tech->fields, "activate_unit")))
            for (const auto& entry : *adds) if (const auto* name = As<std::string>(&entry)) unlocked.insert(*name);
    }
    auto capBonus = current ? Number(Member(Field(player_, "dillen.country.technology", "scalars"), "division_size"))
        : initialized ? std::optional<double>{bonus} : std::nullopt;
    if (current && capBonus) *capBonus /= 10000.0;
    maximum_ = base_ && capBonus && *capBonus >= -base_ && *capBonus < std::numeric_limits<int>::max() - base_
        ? static_cast<int>(base_ + *capBonus) : 0;
    units_.clear(); byId_.clear(); presets_.clear();
    for (const auto& definition : session_->StaticDefinitions().All())
    {
        if (definition.type != unitType) continue;
        const auto& fields = definition.fields;
        const auto* domain = As<std::string>(Get(fields, "type"));
        const auto* key = As<std::string>(Get(fields, "source_key"));
        if (!domain || *domain != "land" || !key) continue;
        auto& unit = units_[*key];
        unit.key = *key; unit.id = definition.id.value; byId_[unit.id] = *key;
        unit.name = Text(front, *key);
        const auto* buildable = As<bool>(Get(fields, "is_buildable"));
        const auto* active = As<bool>(Get(fields, "active"));
        const auto* tags = As<Value::List>(Get(fields, "usable_by"));
        const bool usable = !tags || tags->empty() || (tag && std::any_of(tags->begin(), tags->end(), [&](const auto& entry) {
            const auto* allowed = As<std::string>(&entry); return allowed && *allowed == *tag;
        }));
        unit.available = usable && (!buildable || *buildable) && (!active || *active || (current
            ? Flag(Member(Field(player_, "dillen.country.technology", "active_units"), *key)) : unlocked.count(*key) != 0));
        unit.priority = Number(Get(fields, "priority")).value_or(0);
        unit.minimum = Number(Get(fields, "minimum_of_type")).value_or(0);
        unit.fraction = Number(Get(fields, "max_percentage_of_type")).value_or(0);
        unit.group = *key;
        if (Number(Get(fields, "combat_width")).value_or(0) > 0 && *key != "hq_brigade")
        {
            if (Number(Get(fields, "softness")).value_or(0) < 0.5) unit.group = "armor_brigade";
            else if (!Flag(Get(fields, "can_paradrop")) && *key != "bergsjaeger_brigade" && *key != "marine_brigade")
                unit.group = "infantry_brigade";
        }
        for (const auto* column : columns_)
        {
            const std::string name = column;
            if (name == "mp" || name == "ic" || name == "time") continue;
            if (auto value = Number(Get(fields, Stat(name)))) unit.stats[Stat(name)] = *value;
        }
        if (const auto value = Number(Get(fields, "completion_size"))) unit.stats["completion_size"] = *value;
        if (const auto* practical = As<std::string>(Get(fields, "on_completion"));
            practical && production_builder_detail::HasSprite(gui, "icon_" + *practical)) unit.practical = "icon_" + *practical;
        if (production_builder_detail::HasSprite(gui, "GFX_counter_" + *key)) unit.counter = "GFX_counter_" + *key;
        unit.button = "GFX_divdesigner_listbutton";
        if (const auto* group = As<std::string>(Get(fields, "unit_group")))
        {
            constexpr const char* groups[] = {"infantry_unit_type","armor_unit_type","artillery_unit_type","direct_fire_unit_type","support_unit_type"};
            for (std::size_t index = 0; index < std::size(groups); ++index)
                if (*group == groups[index])
                {
                    const auto sprite = unit.button + std::to_string(index + 1);
                    if (gui.FindSprite(sprite)) unit.button = sprite;
                }
        }
        const auto path = gui.ResolveAssetPath(std::filesystem::path("gfx/models") / (*key + "_0.tga"), "Dillen-Game/presentation");
        std::error_code issue;
        if (std::filesystem::is_regular_file(path, issue)) unit.photo = path;
    }
    for (const auto* tech : techs)
    {
        const auto* key = As<std::string>(Get(tech->fields, "source_key"));
        const auto* level = key ? As<std::int64_t>(Member(levels, *key)) : nullptr;
        for (const auto& [field, value] : tech->fields)
        {
            const auto unit = units_.find(field);
            const auto* blocks = As<Value::List>(&value);
            if (unit == units_.end() || !blocks) continue;
            for (const auto& block : *blocks)
                if (const auto* modifiers = As<Value::Object>(&block))
                    for (const auto& [stat, change] : *modifiers)
                    {
                        const auto amount = Number(&change);
                        auto found = unit->second.stats.find(stat);
                        if (found == unit->second.stats.end() || !amount || !*amount) continue;
                        if (!level && !initialized) unit->second.stats.erase(found);
                        else if (level) found->second += production_builder_detail::Multiply(*amount, static_cast<double>(*level));
                    }
        }
    }
    Limits();
    const auto* country = tag ? session_->StaticDefinitions().Find(kernel::StableStaticDefinitionTypeId("dillen.country.definition"),
        "dillen.country." + *tag) : nullptr;
    const auto* templates = country ? As<Value::List>(Get(country->fields, "default_templates")) : nullptr;
    if (templates) for (const auto& entry : *templates)
    {
        if (presets_.size() == 12) break;
        auto& preset = presets_.emplace_back();
        const auto* name = As<std::string>(Member(&entry, "name"));
        const auto* list = As<Value::List>(Member(&entry, "units"));
        if (!name || !list) continue;
        preset.name = Text(front, *name);
        for (const auto& member : *list)
        {
            const auto* key = As<std::string>(&member);
            if (!key) { preset.units.clear(); break; }
            preset.units.push_back(*key);
        }
    }
}

inline void DivisionDesigner::Limits()
{
    bool limited = false;
    for (auto& [key, unit] : units_)
    {
        if (!units_.count(unit.group)) unit.group = key;
        if (unit.minimum >= 1 || unit.fraction > 0) { unit.remaining = 0; limited = true; }
    }
    if (!limited) return;
    std::map<std::string, std::int64_t> grouped, owned;
    const auto& relations = view_->Relations();
    for (const auto link : relations.Outgoing(kernel::StableRelationTypeId("dillen.country.force_node"), player_))
    {
        const auto* edge = relations.Find(link);
        const auto* kind = edge ? As<std::string>(Field(edge->target, "dillen.force.node", "kind")) : nullptr;
        if (!kind) return;
        if (*kind != "regiment") continue;
        const auto* ref = As<kernel::MechanismReference>(Member(Field(edge->target, "dillen.force.node", "values"), "type"));
        const auto* definition = ref ? session_->StaticDefinitions().Resolve(*ref) : nullptr;
        const auto* key = definition ? As<std::string>(Get(definition->fields, "source_key")) : nullptr;
        if (!key || !units_.count(*key)) return;
        ++grouped[units_.at(*key).group]; ++owned[*key];
    }
    for (const auto* field : {"production","completed"})
    {
        const auto* list = As<Value::List>(Field(player_, "dillen.country.projects", field));
        if (!list) return;
        for (const auto& entry : *list)
        {
            const auto* kind = As<std::string>(Member(&entry, "kind"));
            if (!kind || *kind != "military") continue;
            const auto* state = As<std::string>(Member(&entry, "state"));
            if (std::string_view(field) == "completed" && (!state || *state != "ready_military")) continue;
            const auto* parts = As<Value::List>(Member(&entry, "parts"));
            const auto* count = As<std::int64_t>(Member(&entry, "remaining"));
            if (!parts || parts->empty() || !count || *count < 0) return;
            for (const auto& part : *parts)
            {
                const auto* key = As<std::string>(Member(&part, "key"));
                if (!key || *count > std::numeric_limits<std::int64_t>::max() - owned[*key]) return;
                owned[*key] += *count;
            }
        }
    }
    for (auto& [key, unit] : units_) if (unit.remaining)
    {
        const auto cap = std::floor(std::max(unit.minimum, production_builder_detail::Multiply(unit.fraction,
            static_cast<double>(grouped[unit.group]))));
        if (cap >= 0 && cap < static_cast<double>(std::numeric_limits<std::int64_t>::max()))
            unit.remaining = std::max<std::int64_t>(0, static_cast<std::int64_t>(cap) - owned[key]);
    }
}

inline void DivisionDesigner::Preview()
{
    dirty_ = false; spent_.reset(); transaction_ = {}; error_.clear();
    if (design_.size() < 2 || !Fits(Keys())) return;
    const auto* draft = As<Value::Object>(Field(player_, "dillen.country.production", "composite_draft"));
    if (!draft || !draft->empty()) { error_ = "Missing or occupied authoritative composite draft"; return; }
    const auto* begin = session_->FindNativeEffectCommand("game.production", "begin_composite");
    const auto* append = session_->FindNativeEffectCommand("game.production", "append_composite");
    const auto* queue = session_->FindNativeEffectCommand("game.production", "queue_composite");
    if (!begin || !begin->context || !append || !queue || append->context != begin->context || queue->context != begin->context)
    { error_ = "Unselected or incompatible game.production begin_composite / append_composite / queue_composite"; return; }
    kernel::AlgorithmSemanticEffectBlock sequence;
    sequence.scope.root = kernel::AlgorithmSemanticScopeRootKind::Subject;
    const auto call = [&](const authoring::NativeEffectCommand& command, Value argument) {
        if (!command.effect || command.effect->parameterTypes.size() != 1
            || command.effect->parameterTypes.front() != argument.Kind()) return false;
        sequence.sequence.push_back({kernel::AlgorithmSemanticEffectBlock::StepKind::Block, sequence.blocks.size()});
        auto& invocation = sequence.blocks.emplace_back();
        invocation.scope.root = kernel::AlgorithmSemanticScopeRootKind::Current;
        invocation.sourceSpan = invocation.scope.sourceSpan = command.effect->body.sourceSpan;
        invocation.templateCall = std::make_shared<kernel::AlgorithmSemanticTemplateCall>();
        invocation.templateCall->definition = command.effect;
        auto& expression = invocation.templateCall->arguments.emplace_back();
        expression.root = 0;
        auto& literal = expression.nodes.emplace_back();
        literal.constant = std::move(argument); literal.sourceSpan = invocation.sourceSpan;
        return true;
    };
    if (!call(*begin, Value(static_cast<std::int64_t>(serial_)))) { error_ = "Invalid begin_composite signature"; return; }
    sequence.sourceSpan = sequence.scope.sourceSpan = begin->effect->body.sourceSpan;
    for (const auto& slot : design_) if (!call(*append, Value(slot.key))) { error_ = "Invalid append_composite signature"; return; }
    if (!call(*queue, Value(true))) { error_ = "Invalid queue_composite signature"; return; }
    if (!resolver_) resolver_ = kernel::CreateAlgorithmSemanticResolutionCache();
    kernel::AlgorithmSemanticBuildReport report;
    if (!kernel::ResolveContextSemanticTransaction(begin->context->precondition, sequence, begin->context->subject,
        *catalog_, transaction_, report, resolver_.get()))
    { error_ = report.issues.empty() ? "Unresolved composite transaction" : report.issues.front().message; return; }
    const auto args = Arguments();
    const auto policy = Policy();
    runtime::AlgorithmExecutionBudget budget(policy);
    runtime::SemanticQueryContext query{*view_, view_->Mechanisms(), *catalog_, budget};
    query.subject = args.subject; query.roles = args.roles;
    if (runtime::EvaluateSemanticPredicate(transaction_.Precondition(), query).outcome != kernel::AlgorithmSemanticPredicateOutcome::Match)
    { error_ = "Composite precondition rejected"; return; }
    const auto proposed = runtime::LowerSemanticContextEffects(transaction_.effects,
        {session_->World(), *catalog_, budget, view_->Tick(), args.subject, args.roles});
    if (!proposed) { error_ = proposed.message; return; }
    const auto finalWrite = [&](const char* component, const char* field) -> const Value* {
        const auto type = kernel::StableComponentTypeId(component);
        const auto slot = catalog_->ResolveComponentFieldSlot(type, 1, field);
        if (slot) for (auto at = proposed.commands.rbegin(); at != proposed.commands.rend(); ++at)
            if (const auto* set = std::get_if<kernel::ComponentSetFieldCommand>(&at->payload);
                set && set->owner == player_ && set->component == type && set->field == *slot) return &set->value.Read();
        return nullptr;
    };
    const auto* before = As<Value::List>(Field(player_, "dillen.country.projects", "production"));
    const auto* after = As<Value::List>(finalWrite("dillen.country.projects", "production"));
    const auto* cleared = As<Value::Object>(finalWrite("dillen.country.production", "composite_draft"));
    error_ = "Composite preview did not produce one paid land formation";
    if (!before || !after || after->size() != before->size() + 1 || !std::equal(before->begin(), before->end(), after->begin())
        || !cleared || !cleared->empty()) return;
    const auto& line = after->back();
    const auto* parts = As<Value::List>(Member(&line, "parts"));
    const auto* kind = As<std::string>(Member(&line, "kind"));
    const auto* runs = As<std::int64_t>(Member(&line, "remaining"));
    const auto* reserve = As<bool>(Member(&line, "reserve"));
    if (!parts || parts->size() != design_.size() || !kind || *kind != "military" || !runs || *runs != serial_ || !reserve || *reserve) return;
    for (std::size_t index = 0; index < parts->size(); ++index)
    {
        const auto& part = (*parts)[index];
        const auto* key = As<std::string>(Member(&part, "key"));
        const auto* def = As<kernel::MechanismReference>(Member(&part, "definition"));
        if (!key || *key != design_[index].key || !def || def->kind != kernel::MechanismReferenceKind::StaticDefinition
            || def->type != kernel::StableStaticDefinitionTypeId("dillen.unit.definition").value
            || def->value != units_.at(*key).id || !As<Value::Object>(Member(&part, "component_levels"))) return;
    }
    const auto balance = Number(Member(Field(player_, "dillen.country.stockpiles", "amounts"), "manpower"));
    const auto projected = Number(Member(finalWrite("dillen.country.stockpiles", "amounts"), "manpower"));
    if (!balance || !projected || *projected < 0 || *projected > *balance) return;
    spent_ = production_builder_detail::Stored(*balance - *projected);
    error_.clear();
}

inline void DivisionDesigner::Render(PlayerFrontend& front)
{
    using namespace presentation::gui;
    using production_builder_detail::Figure;
    Data root;
    root.Set("division.size", static_cast<std::uint64_t>(design_.size()));
    root.Set("division.allowed", maximum_ ? std::to_string(maximum_) : std::string{});
    root.Set("division.serial", serial_); root.Set("division.parallel", 1);
    root.Set("division.can_increase", serial_ < 99); root.Set("division.can_decrease", serial_ > 1);
    root.Set("division.can_order", spent_.has_value());
    root.Set("division.manpower", Figure("mp", spent_));
    const auto photo = design_.empty() ? std::filesystem::path{} : units_.at(design_.front().key).photo;
    root.Set("division.has_photo", !photo.empty());
    const auto* templateSprite = front.Interpreter().FindSprite("GFX_divdesign_button");
    for (std::size_t index = 0; index < presets_.size(); ++index)
    {
        const auto prefix = "division.template." + std::to_string(index + 1);
        const auto& preset = presets_[index];
        root.Set(prefix + ".show", !preset.name.empty() && !preset.units.empty());
        root.Set(prefix + ".enabled", Fits(preset.units));
        root.Set(prefix + ".name", preset.name);
        root.Set(prefix + ".frame", preset_ == index + 1 && templateSprite && templateSprite->frameCount >= 2 ? 2 : 1);
    }
    const auto value = [&](const Unit& unit, const std::string& column) -> std::optional<double> {
        const auto found = unit.stats.find(Stat(column));
        if (found == unit.stats.end() || !std::isfinite(found->second)) return {};
        return found->second;
    };
    const auto sizeSprite = front.Interpreter().FindSprite("GFX_counter_size");
    const auto fill = [&](Data& row, const Unit& unit) {
        row.Set("division.unit_name", unit.name); row.Set("division.list_button", unit.button);
        row.Set("division.has_counter", !unit.counter.empty()); row.Set("division.counter", unit.counter);
        row.Set("division.has_size", sizeSprite && sizeSprite->frameCount >= 1); row.Set("division.counter_frame", 1);
    };
    std::vector<const Unit*> choices;
    for (const auto& [key, unit] : units_)
        if (unit.available && (!unit.remaining || *unit.remaining > 0)) choices.push_back(&unit);
    std::stable_sort(choices.begin(), choices.end(), [&](const Unit* left, const Unit* right) {
        const auto first = value(*left, sort_), second = value(*right, sort_);
        if (!first || !second) return first.has_value() && !second.has_value();
        return ascending_ ? *first < *second : *first > *second;
    });
    std::vector<DiplomacyList::Row> pickerRows, designRows;
    for (const auto* unit : choices)
    {
        auto& row = pickerRows.emplace_back(DiplomacyList::Row{unit->id, {}, "division.choices"});
        fill(row.data, *unit); row.data.Set("division.can_add", CanAdd(*unit));
        for (const auto* column : columns_)
        {
            const auto number = value(*unit, column);
            if (!number) continue;
            row.data.Set(std::string("division.stat.") + column, Figure(column, number));
            root.Set(std::string("division.sort.") + column, true);
        }
    }
    for (const auto& slot : design_)
    {
        auto& row = designRows.emplace_back(DiplomacyList::Row{slot.id, {}, "division.design"});
        fill(row.data, units_.at(slot.key));
    }
    for (const std::string column : {"str","org","cw","sa","ha","piercing","armored","aa","def","tou","ad","sof","speed","sup","sc","fc"})
    {
        std::optional<double> total = 0.0;
        for (const auto& slot : design_)
        {
            const auto part = value(units_.at(slot.key), column);
            if (!part) { total.reset(); break; }
            if (column == "speed") *total = slot.id == design_.front().id ? *part : std::min(*total, *part);
            else if (column == "armored" || column == "piercing") *total = std::max(*total, *part);
            else *total += *part;
        }
        if (total && !design_.empty() && (column == "org" || column == "sof")) *total /= design_.size();
        auto figure = Figure(column, total);
        if (total && column == "speed" && std::trunc(*total) != *total) figure = Figure("ic", total);
        if (total && column == "str" && *total >= 10 && *total < 1000)
        {
            auto men = std::to_string(static_cast<std::int64_t>(std::trunc(*total * 100)));
            men.insert(men.size() - 3, ","); figure = std::move(men);
        }
        root.Set("division.total." + column, std::move(figure));
    }
    const auto contextFor = [&](const Data& data) { return front.Context(data); };
    const auto context = contextFor(root);
    auto widgets = designer_.ResolveLayout(context);
    auto labels = designer_.BuildTextCommands(context);
    selectedList_.Append(widgets, labels, designRows, contextFor);
    const auto box = std::find_if(widgets.begin(), widgets.end(), [](const Widget& widget) {
        return widget.visible && widget.definition && widget.definition->name == "on_complete_box";
    });
    if (box != widgets.end())
    {
        const auto anchor = *box;
        const int step = gain_.Definition()->rect.width + anchor.definition->spacing;
        for (std::size_t index = 0; index < design_.size(); ++index)
        {
            const auto& slot = design_[index];
            const auto& unit = units_.at(slot.key);
            if (unit.practical.empty()) continue;
            Data data;
            data.Set("division.has_practical", true); data.Set("division.practical", unit.practical);
            const auto impact = unit.stats.find("completion_size");
            if (impact != unit.stats.end() && std::isfinite(impact->second))
            {
                std::ostringstream out;
                out.imbue(std::locale::classic());
                out << std::fixed << std::setprecision(3) << impact->second;
                auto number = out.str();
                while (!number.empty() && number.back() == '0') number.pop_back();
                if (!number.empty() && number.back() == '.') number.pop_back();
                data.Set("division.impact", (impact->second < 0 ? "" : "+") + number);
            }
            auto rowContext = contextFor(data);
            rowContext.rootClientRect = anchor.rect;
            rowContext.windowOffsetX += static_cast<int>(index) * step;
            const auto place = [&](auto& item) {
                item.listName = "on_complete_box"; item.listItemId = slot.id; item.listIndex = static_cast<int>(index);
                item.zOrder += anchor.zOrder + 1; item.opacity *= anchor.opacity;
            };
            for (auto widget : gain_.ResolveLayout(rowContext))
                if (widget.visible) { place(widget); widgets.push_back(std::move(widget)); }
            for (auto label : gain_.BuildTextCommands(rowContext)) { place(label); labels.push_back(std::move(label)); }
        }
    }
    const auto publish = [&](std::vector<Widget>& items, std::vector<Label>& text, int layer) {
        for (auto& widget : items)
        {
            if (!widget.visible || !widget.definition) continue;
            const auto& definition = *widget.definition;
            widget.zOrder += layer; widget.order = front.extraWidgets.size();
            if (definition.name == "selected_photo" && !photo.empty()) front.images.push_back({widget, photo, "stretch"});
            if (definition.type == WidgetType::Button && definition.actions.onClick == "division.template")
            {
                Label label;
                label.definition = widget.definition; label.rect = widget.rect;
                label.text = root.ResolveText(definition.textSource); label.font = definition.font; label.fontSize = definition.fontSize;
                label.alignment = GuiTextAlignment::Center; std::copy_n(definition.textColor, 3, label.color);
                label.opacity = widget.opacity; label.clipRect = widget.clipRect; label.hasClipRect = widget.hasClipRect;
                label.zOrder = widget.zOrder; front.extraText.push_back(std::move(label));
            }
            front.extraWidgets.push_back(std::move(widget));
        }
        for (auto& label : text) { label.zOrder += layer; front.extraText.push_back(std::move(label)); }
    };
    auto pickerWidgets = picker_.ResolveLayout(context);
    auto pickerText = picker_.BuildTextCommands(context);
    for (auto& list : pickerWidgets)
    {
        if (!list.visible || !list.definition || list.definition->name != "queue") continue;
        for (const auto& footer : widgets)
        {
            if (!footer.visible || !footer.definition || footer.definition->actions.onClick != "division.back") continue;
            if (footer.rect.x < list.rect.x + list.rect.width && list.rect.x < footer.rect.x + footer.rect.width)
                list.rect.height = std::clamp(footer.rect.y - list.rect.y, 0, list.rect.height);
        }
    }
    publish(widgets, labels, 4000);
    pickerList_.Append(pickerWidgets, pickerText, pickerRows, contextFor);
    publish(pickerWidgets, pickerText, 4001);
}

}
