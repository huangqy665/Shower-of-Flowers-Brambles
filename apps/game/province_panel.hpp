#pragma once

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "gui_query_publisher.hpp"
#include "gui_runtime.hpp"
#include "image_binding.hpp"
#include "package_content_digest.hpp"
#include "standalone_session.hpp"

namespace dillen::apps {

struct ProvinceFlagBinding
{
    presentation::gui::GuiResolvedWidget widget;
    std::string role;
    std::string tag;
    std::filesystem::path texturePath;
    std::uint64_t subjectId = 0;
    bool available = false;
};

class PlayerProvincePanel
{
    using Asset = presentation_contract::PresentationAsset;
    using Node = presentation_contract::PresentationAssetNode;
    using Widget = presentation::gui::GuiResolvedWidget;
    using Definition = presentation::gui::WidgetDefinition;
    using Context = presentation::gui::GuiLayoutContext;
    using Status = runtime::QueryEvaluationStatus;

public:
    static std::vector<host::StandaloneSourceLayerConfig> SourceLayers(const std::filesystem::path& gameRoot = "Dillen-Game")
    {
        return {
            {"player_province_native", gameRoot / "presentation/interface", 269, {}, "",
                {"province_view.dasset", "province_sprites.dasset", "packages/native_province.dpackage"}},
            {"player_province", gameRoot / "presentation/player_province", 270, {}, "",
                {"assets/province_bindings.dasset", "assets/building_definitions.dasset",
                    "assets/values.dasset", "assets/view.dasset",
                    "packages/player_province.dpackage"}}
        };
    }

    PlayerProvincePanel() = default;
    PlayerProvincePanel(const PlayerProvincePanel&) = delete;
    PlayerProvincePanel& operator=(const PlayerProvincePanel&) = delete;
    PlayerProvincePanel(PlayerProvincePanel&&) = delete;
    PlayerProvincePanel& operator=(PlayerProvincePanel&&) = delete;

    void SetData(presentation::gui::GuiDataRegistry& data)
    {
        if (data_ == &data) return;
        Close();
        data_ = &data;
    }

    void SetLocalizer(std::function<std::string(std::string_view)> localize) { localize_ = std::move(localize); }
    const presentation::gui::GuiDataRegistry& Data() const { return *data_; }
    const std::vector<ProvinceFlagBinding>& FlagBindings() const { return flags_; }
    const std::vector<PlayerImageBinding>& PictureBindings() const { return pictures_; }
    const std::filesystem::path& PicturePath() const { return picturePath_; }
    const std::string& TerrainSprite() const { return terrainSprite_; }
    const std::vector<std::string>& Gaps() const { return gaps_; }
    const std::string& Message() const { return message_; }
    bool IsOpen() const { return open_; }
    kernel::EntityId Selection() const { return selected_; }

    bool Bind(const presentation::gui::GuiInterpreter& interpreter, const std::vector<Asset>& assets,
        const kernel::FrozenRuntimeCatalog& catalog, std::string& message,
        const std::filesystem::path& gameRoot = "Dillen-Game")
    {
        Close();
        bound_ = false;
        interpreter_ = nullptr;
        view_ = {};
        std::vector<Asset> queries;
        for (const auto& asset : assets)
        {
            if (asset.canonicalName == "dillen.presentation.player_province.view")
            {
                if (!view_.canonicalName.empty()) { message = "duplicate province view declaration"; return false; }
                view_ = asset;
            }
            if (asset.kind == "gui_query_binding" && asset.canonicalName.rfind("dillen.presentation.player_province.", 0) == 0)
                queries.push_back(asset);
        }
        if (view_.kind != "native_province_panel" || queries.empty())
        { message = "province panel requires its view and TypedQuery declarations"; return false; }
        if (!window_.Bind(interpreter, Property("window")) || !building_.Bind(interpreter, Property("building_template"))
            || !core_.Bind(interpreter, Property("core_template")) || !adjacent_.Bind(interpreter, Property("adjacent_template")))
        { message = "native province_view/building_member/prov_claims_entry/adj_member layout is missing"; return false; }
        paths_.clear();
        definitions_.clear();
        Index(*window_.Definition(), "");
        for (const auto& path : {Property("title_path"), Property("close_path"), Property("cores_path"), Property("adjacent_path"), Property("picture_path")})
            if (!FindDefinition(path)) { message = "missing native province widget path: " + path; return false; }
        if (Property("picture_directory").empty() || Property("picture_prefix").empty()
            || Property("picture_extension") != ".dds" || Property("picture_fit") != "cover"
            || Property("terrain_query").empty() || Property("terrain_sprite_prefix").empty())
        { message = "province picture requires an explicit DDS source and native-slot cover policy"; return false; }
        for (const auto& node : view_.content)
        {
            const auto path = Value(node, node.key == "building" ? "column" : "path");
            if (!path.empty() && !FindDefinition(path))
            { message = "missing native province widget path: " + path; return false; }
            if ((node.key == "building" || node.key == "adjacency_type") && !interpreter.FindSprite(Value(node, "sprite")))
            { message = "missing native province sprite: " + Value(node, "sprite"); return false; }
        }
        if (!publisher_.Bind(queries, catalog, message)) return false;
        queryNames_.clear();
        for (const auto& asset : queries)
            for (const auto& query : asset.queries) queryNames_.push_back(query.name);
        root_ = gameRoot;
        interpreter_ = &interpreter;
        LoadAdjacencyTypes();
        bound_ = true;
        message.clear();
        return true;
    }

    bool Refresh(host::StandaloneSession& session, kernel::EntityId entity,
        const kernel::AlgorithmExecutionPolicy& policy = {})
    {
        const int retainedScroll = open_ && selected_ == entity ? adjacentScroll_ : 0;
        Close();
        if (!bound_ || !entity) { message_ = "province panel has no bound selection"; return false; }
        publisher_.Publish(session.Runtime().Query(), session.Catalog(),
            {{"province", {kernel::QuerySubjectKind::Entity, entity.value}}, {"world", {kernel::QuerySubjectKind::World, 0}}},
            *data_, policy);
        const auto* source = Result("province.source_id");
        const auto* identifier = source && *source && source->items.size() == 1
            ? std::get_if<std::int64_t>(&source->items.front().value.data) : nullptr;
        if (!identifier || *identifier <= 0)
        {
            const auto failure = source ? source->message : "province.source_id is not declared";
            Close();
            message_ = failure;
            return false;
        }
        selected_ = entity;
        adjacentScroll_ = retainedScroll;
        open_ = true;
        Set("province.view.open", true);
        Set("province.view.title", Localize(Property("name_prefix") + std::to_string(*identifier)));
        Set("province.view.buildable", false);
        for (const auto& node : view_.content)
        {
            if (node.key != "value") continue;
            const auto query = Value(node, "query");
            const auto* result = Result(query);
            Set(query + ".display", result && *result ? data_->ResolveText(query) : Property("missing_text"));
            if (!result || !*result) gaps_.push_back(query + ": " + (result ? result->message : "query is absent"));
        }
        owner_ = SubjectTag("province.owner");
        const auto country = SubjectTag("province.country_controller");
        const auto rebel = SubjectTag("province.rebel_controller");
        const auto* countryResult = Result("province.country_controller");
        const auto* rebelResult = Result("province.rebel_controller");
        if (country && rebel) gaps_.push_back("province has both a country and rebel controller; neither is selected for display");
        else if (country && rebelResult && rebelResult->status == Status::Empty) controller_ = country;
        else if (rebel && countryResult && countryResult->status == Status::Empty) controller_ = rebel;
        if (!owner_) gaps_.push_back("province ownership is unavailable; it is not inferred from control");
        if (!controller_) gaps_.push_back("province control is unavailable; it is not inferred from ownership");
        Set("province.view.owner", owner_ ? Localize(owner_->tag) : Property("missing_text"));
        Set("province.view.controller", controller_ ? Localize(controller_->tag) : Property("missing_text"));
        Set("province.view.owner_tag", owner_ ? owner_->tag : Property("missing_text"));
        Set("province.view.controller_tag", controller_ ? controller_->tag : Property("missing_text"));
        BuildBuildings();
        BuildAdjacent();
        const auto picture = root_ / "presentation" / Property("picture_directory")
            / (Property("picture_prefix") + std::to_string(*identifier) + Property("picture_extension"));
        std::error_code pictureError;
        if (std::filesystem::is_regular_file(picture, pictureError)) picturePath_ = picture;
        else
        {
            const auto* terrain = Result(Property("terrain_query"));
            const auto* category = terrain && *terrain && terrain->items.size() == 1
                ? std::get_if<std::string>(&terrain->items.front().value.data) : nullptr;
            if (category && !category->empty())
            {
                const auto sprite = Property("terrain_sprite_prefix") + *category;
                if (interpreter_->FindSprite(sprite))
                {
                    const auto texture = interpreter_->ResolveTexture(sprite, root_ / "presentation");
                    if (std::filesystem::is_regular_file(texture, pictureError))
                    {
                        picturePath_ = texture;
                        terrainSprite_ = sprite;
                    }
                    else gaps_.push_back("province.picture: missing GFX texture " + texture.generic_string());
                }
                else gaps_.push_back("province.picture: undeclared terrain sprite " + sprite);
            }
            else gaps_.push_back("province.picture: authoritative terrain is unavailable: "
                + (terrain ? terrain->message : Property("terrain_query")));
        }
        const auto* cores = Result("province.cores");
        if (!cores || (!*cores && cores->status != Status::Empty)) gaps_.push_back("province.cores: " + (cores ? cores->message : "query is absent"));
        gaps_.push_back(Property("building_command_gap"));
        gaps_.push_back("weather/intelligence/cooperation are not bound in this province panel; authored sample values are hidden");
        message_ = gaps_.empty() ? std::string{} : gaps_.front();
        return true;
    }

    void Close()
    {
        for (const auto& name : queryNames_)
            for (const auto& suffix : {"", ".status", ".message", ".available"})
            { data_->Remove(name + suffix); data_->RemoveList(name + suffix); }
        for (const auto& key : viewKeys_) { data_->Remove(key); data_->RemoveList(key); }
        viewKeys_.clear();
        open_ = false;
        selected_ = {};
        owner_.reset();
        controller_.reset();
        buildings_.clear();
        flags_.clear();
        pictures_.clear();
        picturePath_.clear();
        terrainSprite_.clear();
        gaps_.clear();
        message_.clear();
        adjacentScroll_ = 0;
        adjacentMaximumScroll_ = 0;
        adjacentViewport_ = {};
    }

    bool ScrollAt(int horizontal, int vertical, int rows)
    {
        if (!open_ || rows == 0 || horizontal < adjacentViewport_.x || vertical < adjacentViewport_.y
            || horizontal >= adjacentViewport_.x + adjacentViewport_.width
            || vertical >= adjacentViewport_.y + adjacentViewport_.height) return false;
        adjacentScroll_ = static_cast<int>(std::clamp<std::int64_t>(
            static_cast<std::int64_t>(adjacentScroll_) + rows, 0, adjacentMaximumScroll_));
        return true;
    }

    bool HandleAction(const presentation::gui::GuiActionEvent& event)
    {
        if (!open_ || event.phase != presentation::gui::GuiActionPhase::Click
            || event.action != Property("close_action") || !event.widget) return false;
        const auto found = definitions_.find("root/" + Property("close_path"));
        if (found == definitions_.end() || event.widget->definition != &found->second) return false;
        Close();
        return true;
    }

    std::optional<kernel::EntityId> AdjacentSelection(const presentation::gui::GuiActionEvent& event) const
    {
        if (!open_ || event.phase != presentation::gui::GuiActionPhase::Click
            || event.action != Property("adjacent_action") || !event.widget
            || !event.widget->visible || !event.widget->enabled
            || event.widget->listName != "province.view.adjacent"
            || !event.hasItemId || event.itemId != event.widget->listItemId) return std::nullopt;
        const auto definition = definitions_.find("adjacent/" + std::to_string(event.itemId) + "/" + Property("adjacent_text"));
        if (definition == definitions_.end() || event.widget->definition != &definition->second) return std::nullopt;
        const auto* rows = data_->FindList("province.view.adjacent");
        if (!rows || std::none_of(rows->items.begin(), rows->items.end(),
                [&](const auto& row) { return row.id == event.itemId; })) return std::nullopt;
        for (const auto* name : {"province.adjacent_borders", "province.adjacent_connections"})
        {
            const auto* result = Result(name);
            if (!result || !*result) continue;
            for (const auto& item : result->items)
            {
                const auto* source = std::get_if<std::int64_t>(&item.value.data);
                if (item.subject.kind == kernel::AlgorithmSemanticScopeSubjectKind::Entity
                    && item.subject.id == event.itemId && item.subject.id != 0 && source && *source > 0)
                    return kernel::EntityId{item.subject.id};
            }
        }
        return std::nullopt;
    }

    std::vector<Widget> ResolveWidgets(const Context& environment)
    {
        flags_.clear();
        pictures_.clear();
        if (!open_ || !bound_) return {};
        const auto context = LayoutContext(environment);
        auto widgets = window_.ResolveLayout(context);
        const auto original = widgets;
        widgets.erase(std::remove_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
            const auto found = paths_.find(widget.definition);
            return found == paths_.end() || Hidden(found->second);
        }), widgets.end());
        for (auto& widget : widgets)
        {
            const auto path = paths_.at(widget.definition);
            auto& definition = Project(widget, "root/" + path);
            definition.actions = {};
            if (path == Property("picture_path")) widget.visible = widget.visible && !picturePath_.empty();
            if (definition.type == presentation::gui::WidgetType::Button) widget.enabled = false;
            if (path == Property("title_path")) definition.textSource = "province.view.title";
            if (path == Property("adjacent_path"))
                definition.tooltip = Property("adjacent_label");
            if (path == Property("close_path"))
            {
                definition.actions.onClick = Property("close_action");
                widget.enabled = true;
            }
            for (const auto& node : view_.content)
            {
                if (Value(node, "path") != path) continue;
                if (node.key == "value")
                {
                    definition.textSource = Value(node, "query") + ".display";
                    definition.tooltip = Value(node, "query") + ": " + data_->ResolveText(Value(node, "query") + ".status");
                }
                if (node.key == "flag")
                {
                    const auto role = Value(node, "role");
                    AddFlag(widget, definition, role, role == "owner" ? owner_ : controller_);
                }
            }
        }
        const auto container = [&](const std::string& path) -> const Widget* {
            const auto* definition = FindDefinition(path);
            const auto found = std::find_if(original.begin(), original.end(), [&](const auto& widget) { return widget.definition == definition; });
            return found == original.end() ? nullptr : &*found;
        };
        auto templateContext = context;
        templateContext.windowOffsetX = 0;
        templateContext.windowOffsetY = 0;
        templateContext.rootClientRect.x = 0;
        templateContext.rootClientRect.y = 0;
        if (const auto* adjacent = container(Property("adjacent_path")))
            AppendAdjacent(widgets, templateContext, *adjacent);
        std::map<std::string, std::size_t> columnRows;
        for (const auto& row : buildings_)
        {
            const auto* viewport = container(row.column);
            if (!viewport) continue;
            auto rowContext = templateContext;
            rowContext.textResolver = [source = Property("building_sprite_source"), sprite = row.sprite,
                fallback = templateContext.textResolver](std::string_view key) {
                return key == source ? sprite : fallback ? fallback(key) : std::string{};
            };
            const int rowHeight = std::max(1, building_.Definition()->rect.height);
            const int rowY = viewport->rect.y + static_cast<int>(columnRows[row.column]++) * rowHeight;
            for (auto widget : building_.ResolveLayout(rowContext))
            {
                if (!widget.definition || widget.definition->type == presentation::gui::WidgetType::Window) continue;
                widget.rect.x += viewport->rect.x;
                widget.rect.y += rowY;
                widget.clipRect = viewport->rect;
                widget.hasClipRect = true;
                widget.listName = row.column;
                widget.listItemId = row.id;
                widget.listIndex = static_cast<int>(columnRows[row.column] - 1);
                auto& definition = Project(widget, "building/" + std::to_string(row.id) + "/" + widget.definition->name);
                definition.actions = {};
                definition.tooltip = row.label + ": " + row.display + "\n" + Property("building_command_gap");
                if (definition.type == presentation::gui::WidgetType::Button) widget.enabled = false;
                if (definition.name.rfind("plupp_", 0) == 0)
                {
                    int index = -1;
                    const auto number = std::string_view(definition.name).substr(6);
                    const auto parsed = std::from_chars(number.data(), number.data() + number.size(), index);
                    widget.visible = widget.visible && row.level.has_value() && parsed.ec == std::errc()
                        && parsed.ptr == number.data() + number.size() && index >= 0;
                    if (widget.visible)
                    {
                        const bool filled = *row.level > index;
                        widget.visible = filled || Property("empty_level_visible") == "yes";
                        if (widget.visible) definition.frame = IntProperty(filled ? "filled_level_frame" : "empty_level_frame");
                    }
                }
                widgets.push_back(std::move(widget));
            }
        }
        const auto* claims = container(Property("cores_path"));
        const auto* coreRows = data_->FindList("province.cores");
        if (claims && coreRows && !coreRows->empty())
        {
            const auto members = core_.ResolveLayout(templateContext);
            const int width = std::max(1, core_.Definition()->rect.width);
            const int step = coreRows->size() > 1
                ? std::min(width, std::max(0, claims->rect.width - width) / static_cast<int>(coreRows->size() - 1)) : 0;
            for (std::size_t index = 0; index < coreRows->size(); ++index)
            {
                const auto& row = coreRows->items[index];
                const auto* value = row.Find("value");
                const auto* tag = value ? std::get_if<std::string>(value) : nullptr;
                if (!tag) continue;
                for (auto widget : members)
                {
                    if (!widget.definition || widget.definition->type == presentation::gui::WidgetType::Window) continue;
                    widget.rect.x += claims->rect.x + static_cast<int>(index) * step;
                    widget.rect.y += claims->rect.y;
                    widget.hasClipRect = true;
                    widget.clipRect = claims->rect;
                    widget.listName = "province.cores";
                    widget.listItemId = row.id;
                    widget.listIndex = static_cast<int>(index);
                    auto& definition = Project(widget, "core/" + std::to_string(row.id) + "/" + widget.definition->name);
                    definition.actions = {};
                    AddFlag(widget, definition, "core", Tag{row.id, *tag});
                    widgets.push_back(std::move(widget));
                }
            }
        }
        for (std::size_t index = 0; index < widgets.size(); ++index) widgets[index].order = index;
        const auto pictureDefinition = definitions_.find("root/" + Property("picture_path"));
        for (const auto& widget : widgets)
            if (widget.visible && pictureDefinition != definitions_.end() && widget.definition == &pictureDefinition->second)
                pictures_.push_back({widget, picturePath_, Property("picture_fit")});
        for (auto& flag : flags_)
        {
            const auto found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
                return widget.definition == flag.widget.definition;
            });
            if (found != widgets.end()) flag.widget = *found;
        }
        return widgets;
    }

    std::vector<presentation::gui::GuiTextCommand> BuildTextCommands(const Context& environment)
    {
        std::vector<presentation::gui::GuiTextCommand> output;
        const auto widgets = ResolveWidgets(environment);
        const auto context = LayoutContext(environment);
        for (const auto& widget : widgets)
        {
            if (!widget.definition || !widget.visible || widget.definition->type != presentation::gui::WidgetType::Text) continue;
            const auto& definition = *widget.definition;
            presentation::gui::GuiTextCommand command;
            command.definition = widget.definition;
            command.listName = widget.listName;
            command.listItemId = widget.listItemId;
            command.listIndex = widget.listIndex;
            command.rect = widget.rect;
            command.text = definition.textSource.empty() ? definition.text : data_->ResolveText(definition.textSource);
            if ((definition.localized || (context.localizeStaticText && definition.textSource.empty())) && context.localizationResolver)
                command.text = context.localizationResolver(command.text);
            command.font = definition.font;
            command.fontSize = definition.fontSize;
            if (definition.alignment == "center" || definition.alignment == "centre") command.alignment = presentation::gui::GuiTextAlignment::Center;
            else if (definition.alignment == "right") command.alignment = presentation::gui::GuiTextAlignment::Right;
            std::copy_n(definition.textColor, 3, command.color);
            command.wrap = definition.wrap;
            command.lineSpacing = definition.lineSpacing;
            command.zOrder = widget.zOrder;
            command.hasClipRect = widget.hasClipRect;
            command.clipRect = widget.clipRect;
            output.push_back(std::move(command));
        }
        return output;
    }

private:
    struct Tag { std::uint64_t id = 0; std::string tag; };
    struct BuildingRow
    {
        std::uint64_t id = 0;
        std::string column, sprite, label, display;
        std::optional<std::int64_t> level;
    };
    presentation::gui::GuiDataRegistry ownedData_;
    presentation::gui::GuiDataRegistry* data_ = &ownedData_;
    const presentation::gui::GuiInterpreter* interpreter_ = nullptr;
    adapter::GuiQueryPublisher publisher_;
    presentation::gui::GuiWindowRuntime window_, building_, core_, adjacent_;
    Asset view_;
    std::filesystem::path root_;
    std::function<std::string(std::string_view)> localize_;
    std::map<const Definition*, std::string> paths_;
    std::map<std::string, Definition> definitions_;
    std::vector<std::string> queryNames_, viewKeys_, gaps_;
    std::vector<BuildingRow> buildings_;
    std::vector<ProvinceFlagBinding> flags_;
    std::vector<PlayerImageBinding> pictures_;
    std::filesystem::path picturePath_;
    std::string terrainSprite_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> adjacencyTypes_;
    std::string adjacencySourceError_;
    std::optional<Tag> owner_, controller_;
    kernel::EntityId selected_;
    bool bound_ = false, open_ = false;
    presentation::gui::GuiRect adjacentViewport_;
    int adjacentScroll_ = 0, adjacentMaximumScroll_ = 0;
    std::string message_;

    static std::string Value(const Node& node, const std::string& name)
    {
        const auto found = std::find_if(node.children.begin(), node.children.end(), [&](const auto& child) { return child.key == name; });
        return found == node.children.end() ? std::string{} : found->value;
    }
    std::string Property(const std::string& name) const
    {
        const auto found = view_.properties.find(name);
        return found == view_.properties.end() ? std::string{} : found->second;
    }
    int IntProperty(const std::string& name) const
    {
        const auto text = Property(name);
        int number = 1;
        std::from_chars(text.data(), text.data() + text.size(), number);
        return number;
    }
    std::string Localize(const std::string& key) const
    {
        const auto translated = localize_ ? localize_(key) : std::string{};
        return translated.empty() ? key : translated;
    }
    template<class ValueType> void Set(const std::string& name, ValueType value)
    {
        data_->Set(name, std::move(value));
        viewKeys_.push_back(name);
    }
    Context LayoutContext(const Context& environment) const
    {
        auto context = data_->MakeLayoutContext();
        context.textureSize = environment.textureSize;
        context.rootClientRect = environment.rootClientRect;
        context.hasRootClientRect = environment.hasRootClientRect;
        context.windowOffsetX = environment.windowOffsetX;
        context.windowOffsetY = environment.windowOffsetY;
        context.orientationUsesParentOrigin = environment.orientationUsesParentOrigin;
        context.localizeStaticText = environment.localizeStaticText;
        context.localizationResolver = localize_ ? localize_ : environment.localizationResolver;
        return context;
    }
    void Index(const Definition& definition, const std::string& path)
    {
        paths_[&definition] = path;
        for (const auto& child : definition.children) Index(child, path.empty() ? child.name : path + "/" + child.name);
    }
    const Definition* FindDefinition(const std::string& path) const
    {
        const auto found = std::find_if(paths_.begin(), paths_.end(), [&](const auto& entry) { return entry.second == path; });
        return found == paths_.end() ? nullptr : found->first;
    }
    bool Hidden(const std::string& path) const
    {
        for (const auto& node : view_.content)
        {
            if (node.key == "hidden")
            {
                const auto hidden = Value(node, "path");
                if (path == hidden || path.rfind(hidden + "/", 0) == 0) return true;
            }
        }
        return false;
    }
    void AppendAdjacent(std::vector<Widget>& output, const Context& context, const Widget& container)
    {
        adjacentViewport_ = container.rect;
        const auto* rows = data_->FindList("province.view.adjacent");
        if (!rows) return;
        const int step = std::max(1, adjacent_.Definition()->rect.height + container.definition->spacing);
        const int visibleRows = std::max(1, container.rect.height / step);
        adjacentMaximumScroll_ = std::max(0, static_cast<int>(rows->size()) - visibleRows);
        adjacentScroll_ = std::clamp(adjacentScroll_, 0, adjacentMaximumScroll_);
        for (std::size_t index = 0; index < rows->size(); ++index)
        {
            const auto& row = rows->items[index];
            const auto* spriteValue = row.Find("sprite");
            const auto* sprite = spriteValue ? std::get_if<std::string>(spriteValue) : nullptr;
            const auto* tooltipValue = row.Find("tooltip");
            const auto* tooltip = tooltipValue ? std::get_if<std::string>(tooltipValue) : nullptr;
            auto rowContext = context;
            rowContext.textResolver = [key = Property("adjacent_sprite_source"), selected = sprite ? *sprite : std::string{}, fallback = context.textResolver](std::string_view source) {
                return source == key ? selected : fallback ? fallback(source) : std::string{};
            };
            const auto prototype = adjacent_.ResolveLayout(rowContext);
            for (auto widget : prototype)
            {
                if (!widget.definition || widget.definition->type == presentation::gui::WidgetType::Window) continue;
                widget.rect.x += container.rect.x;
                widget.rect.y += container.rect.y + (static_cast<int>(index) - adjacentScroll_) * step;
                widget.visible = widget.visible && container.visible
                    && (widget.definition->name != Property("adjacent_icon") || (sprite && !sprite->empty()))
                    && widget.rect.y + widget.rect.height > container.rect.y
                    && widget.rect.y < container.rect.y + container.rect.height;
                widget.hasClipRect = true;
                widget.clipRect = container.rect;
                widget.listName = "province.view.adjacent";
                widget.listItemId = row.id;
                widget.listIndex = static_cast<int>(index);
                auto& definition = Project(widget, "adjacent/" + std::to_string(row.id) + "/" + widget.definition->name);
                definition.actions = {};
                if (definition.name == Property("adjacent_text"))
                {
                    definition.textSource = "province.view.adjacent." + std::to_string(row.id) + ".name";
                    definition.actions.onClick = Property("adjacent_action");
                }
                definition.tooltip = tooltip ? *tooltip : row.text;
                definition.tooltipSource.clear();
                definition.tooltipLocalizationKey.clear();
                definition.localizeTooltip = false;
                output.push_back(std::move(widget));
            }
        }
    }
    Definition& Project(Widget& widget, const std::string& key)
    {
        auto& definition = definitions_[key];
        definition = *widget.definition;
        widget.definition = &definition;
        return definition;
    }
    const runtime::QueryEvaluationResult* Result(const std::string& name) const
    {
        const auto found = publisher_.Results().find(name);
        return found == publisher_.Results().end() ? nullptr : &found->second;
    }
    std::optional<Tag> SubjectTag(const std::string& query) const
    {
        const auto* result = Result(query);
        if (!result || !*result || result->items.size() != 1) return std::nullopt;
        const auto* tag = std::get_if<std::string>(&result->items.front().value.data);
        return tag && !tag->empty() ? std::optional<Tag>(Tag{result->items.front().subject.id, *tag}) : std::nullopt;
    }
    void AddFlag(Widget& widget, Definition& definition, const std::string& role, const std::optional<Tag>& tag)
    {
        definition.tooltip = Property(role + "_label") + ": "
            + (tag ? Localize(tag->tag) + " (" + tag->tag + ")" : Property("missing_text"));
        ProvinceFlagBinding flag;
        flag.role = role;
        if (tag)
        {
            flag.tag = tag->tag;
            flag.subjectId = tag->id;
            if (tag->tag.find_first_of("/\\.") == std::string::npos)
            {
                flag.texturePath = root_ / "presentation" / Property("flag_directory") / (tag->tag + Property("flag_extension"));
                flag.available = std::filesystem::is_regular_file(flag.texturePath);
            }
            if (!flag.available)
            {
                const auto gap = "missing native flag texture: " + tag->tag;
                if (std::find(gaps_.begin(), gaps_.end(), gap) == gaps_.end()) gaps_.push_back(gap);
            }
        }
        const bool duplicateController = role == "controller" && Property("hide_controller_when_owner") == "yes"
            && owner_ && tag && owner_->id == tag->id;
        definition.actions = {};
        widget.visible = widget.visible && flag.available && !duplicateController;
        widget.enabled = widget.visible;
        flag.widget = widget;
        flags_.push_back(std::move(flag));
    }

    void LoadAdjacencyTypes()
    {
        adjacencyTypes_.clear();
        adjacencySourceError_.clear();
        const auto relative = std::filesystem::path(Property("adjacency_source"));
        if (Property("adjacency_source_format") != "counted_adjacency_le32_v1"
            || relative.empty() || relative.has_root_path()
            || std::any_of(relative.begin(), relative.end(), [](const auto& part) { return part == ".."; }))
        { adjacencySourceError_ = "invalid declared adjacency type source"; return; }
        const auto fail = [&](const std::string& reason) {
            adjacencySourceError_ = relative.generic_string() + ": " + reason;
        };
        std::error_code error;
        const auto size = std::filesystem::file_size(root_ / relative, error);
        if (error || size < 4 || size > 32 * 1024 * 1024)
        { fail("missing or invalid adjacency payload size"); return; }
        std::ifstream input(root_ / relative, std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        if (bytes.size() != size || Property("adjacency_source_digest").size() != 64
            || kernel::ComputeContentDigest(bytes) != Property("adjacency_source_digest"))
        { fail("adjacency payload digest mismatch"); return; }
        const auto word = [&](std::size_t offset) {
            std::uint32_t value = 0;
            for (std::size_t byte = 0; byte < 4; ++byte)
                value |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset + byte])) << (8 * byte);
            return value;
        };
        decltype(adjacencyTypes_) candidate;
        std::size_t offset = 0;
        std::uint32_t source = 0;
        while (offset < bytes.size())
        {
            if (bytes.size() - offset < 4) { fail("truncated province count at byte " + std::to_string(offset)); return; }
            const auto count = word(offset);
            offset += 4;
            if (count > (bytes.size() - offset) / 20)
            { fail("truncated adjacency records at byte " + std::to_string(offset)); return; }
            for (std::uint32_t index = 0; index < count; ++index, offset += 20)
            {
                const auto type = word(offset);
                const auto target = word(offset + 4);
                if (source == 0 || target == 0) continue;
                const auto [existing, inserted] = candidate.emplace(std::make_pair(source, target), type);
                if (!inserted && existing->second != type)
                { fail("conflicting edge types at byte " + std::to_string(offset)); return; }
            }
            ++source;
        }
        adjacencyTypes_ = std::move(candidate);
    }
    void BuildAdjacent()
    {
        data_->RemoveList("province.view.adjacent");
        presentation::gui::GuiListModel model;
        std::vector<std::pair<std::int64_t, std::uint64_t>> ordered;
        std::map<std::uint64_t, std::int64_t> unique;
        bool valid = true;
        for (const auto* name : {"province.adjacent_borders", "province.adjacent_connections"})
        {
            const auto* result = Result(name);
            if (!result || (!*result && result->status != Status::Empty))
            {
                gaps_.push_back(std::string(name) + ": " + (result ? result->message : "query is absent"));
                valid = false;
                continue;
            }
            for (const auto& item : result->items)
            {
                const auto* source = std::get_if<std::int64_t>(&item.value.data);
                if (!source || *source <= 0 || item.subject.kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity || item.subject.id == 0)
                { gaps_.push_back("adjacent province lacks a valid source ID; no name-derived identity substituted"); valid = false; continue; }
                const auto [existing, inserted] = unique.emplace(item.subject.id, *source);
                if (!inserted && existing->second != *source)
                { gaps_.push_back("adjacent province has conflicting authoritative source IDs"); valid = false; }
            }
        }
        if (!valid) return;
        std::map<std::uint64_t, std::optional<bool>> surfaces;
        for (const auto* name : {"province.adjacent_border_surfaces", "province.adjacent_connection_surfaces"})
        {
            const auto* result = Result(name);
            if (!result || (!*result && result->status != Status::Empty))
            {
                gaps_.push_back(std::string(name) + ": " + (result ? result->message : "query is absent"));
                continue;
            }
            for (const auto& item : result->items)
            {
                const auto* sea = std::get_if<std::int64_t>(&item.value.data);
                if (item.subject.kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity || !item.subject.id) continue;
                const std::optional<bool> surface = sea && (*sea == 0 || *sea == 1)
                    ? std::optional<bool>(*sea == 1) : std::nullopt;
                const auto [existing, inserted] = surfaces.emplace(item.subject.id, surface);
                if (!inserted && existing->second != surface) existing->second.reset();
            }
        }
        const auto* selectedSource = Result("province.source_id");
        const auto* origin = selectedSource && *selectedSource && selectedSource->items.size() == 1
            ? std::get_if<std::int64_t>(&selectedSource->items.front().value.data) : nullptr;
        if (!adjacencySourceError_.empty()) gaps_.push_back(adjacencySourceError_);
        for (const auto& [entity, source] : unique) ordered.emplace_back(source, entity);
        std::sort(ordered.begin(), ordered.end());
        for (const auto& [source, entity] : ordered)
        {
            presentation::gui::GuiListItem row;
            row.id = entity;
            row.text = Localize(Property("name_prefix") + std::to_string(source));
            row.fields["source_id"] = source;
            row.fields["name"] = row.text;
            const Node* descriptor = nullptr;
            if (origin && *origin > 0 && *origin <= UINT32_MAX && source <= UINT32_MAX)
            {
                const auto edge = adjacencyTypes_.find({static_cast<std::uint32_t>(*origin), static_cast<std::uint32_t>(source)});
                if (edge != adjacencyTypes_.end())
                {
                    const auto surface = surfaces.find(entity);
                    for (const auto& node : view_.content)
                    {
                        if (node.key != "adjacency_type" || Value(node, "value") != std::to_string(edge->second)) continue;
                        const auto kind = Value(node, "surface");
                        if (!kind.empty() && (surface == surfaces.end() || !surface->second
                            || kind != (*surface->second ? "sea" : "land"))) continue;
                        descriptor = &node;
                        break;
                    }
                }
            }
            std::string tooltip = row.text;
            if (descriptor)
            {
                row.fields["sprite"] = Value(*descriptor, "sprite");
                for (const auto* field : {"title", "description"})
                {
                    const auto key = Value(*descriptor, field);
                    if (key.empty()) continue;
                    auto text = Localize(key);
                    for (std::size_t position = 0; (position = text.find("\\n", position)) != std::string::npos; ++position)
                        text.replace(position, 2, "\n");
                    tooltip += "\n" + text;
                }
            }
            else
            {
                row.fields["sprite"] = std::string{};
                tooltip += "\n" + Property("adjacent_type_gap");
                gaps_.push_back("adjacent type unavailable: " + std::to_string(origin ? *origin : 0) + " -> " + std::to_string(source));
            }
            row.fields["type_available"] = descriptor != nullptr;
            row.fields["tooltip"] = std::move(tooltip);
            Set("province.view.adjacent." + std::to_string(entity) + ".name", row.text);
            model.items.push_back(std::move(row));
        }
        data_->SetList("province.view.adjacent", std::move(model));
        viewKeys_.push_back("province.view.adjacent");
    }
    void BuildBuildings()
    {
        presentation::gui::GuiListModel model;
        const auto* definitions = data_->FindList("province.building_keys");
        const auto* result = Result("province.levels");
        const auto* levels = result && *result && result->items.size() == 1
            ? std::get_if<kernel::MechanismValue::Object>(&result->items.front().value.data) : nullptr;
        if (!definitions) { gaps_.push_back("building static identities are unavailable"); return; }
        for (const auto& node : view_.content)
        {
            if (node.key != "building") continue;
            const auto key = Value(node, "key");
            const auto identity = std::find_if(definitions->items.begin(), definitions->items.end(), [&](const auto& item) {
                const auto* value = item.Find("value");
                const auto* name = value ? std::get_if<std::string>(value) : nullptr;
                return name && *name == key;
            });
            if (identity == definitions->items.end()) { gaps_.push_back("missing building definition: " + key); continue; }
            BuildingRow row;
            row.id = identity->id;
            row.column = Value(node, "column");
            row.sprite = Value(node, "sprite");
            row.label = Localize(key);
            row.display = Property("missing_text");
            if (levels)
            {
                const auto found = levels->find(key);
                if (found != levels->end())
                    if (const auto* level = std::get_if<std::int64_t>(&found->second.data))
                    { row.level = *level; row.display = std::to_string(*level); }
            }
            if (!row.level) gaps_.push_back("missing building level: " + key + "; no UI zero substituted");
            if (row.level && (*row.level < 0 || *row.level > 10)) gaps_.push_back("building level outside ten-marker visual range: " + key + "=" + row.display);
            presentation::gui::GuiListItem item;
            item.id = row.id;
            item.text = row.label;
            item.fields["key"] = key;
            item.fields["name"] = row.label;
            item.fields["available"] = row.level.has_value();
            item.fields["display"] = row.display;
            item.fields["enabled"] = false;
            if (row.level) item.fields["level"] = *row.level;
            model.items.push_back(std::move(item));
            buildings_.push_back(std::move(row));
        }
        data_->SetList("province.view.buildings", std::move(model));
        viewKeys_.push_back("province.view.buildings");
    }
};

}
