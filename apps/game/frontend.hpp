#pragma once

#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

#include <SDL3/SDL.h>

#include "../event_test/font_backend.hpp"
#include "dds_image.hpp"
#include "gui_asset_catalog.hpp"
#include "gui_button_effect.hpp"
#include "gui_data.hpp"
#include "gui_draw_list.hpp"
#include "gui_renderer.hpp"
#include "gui_runtime.hpp"
#include "gui_text_layout.hpp"
#include "tga_image.hpp"
#include "masked_sprite.hpp"
#include "sdl_jpeg_sprite.hpp"
#include "image_binding.hpp"
#include "ui_viewport.hpp"

namespace dillen::apps {

struct PlayerMaskedSpriteBinding
{
    presentation::gui::GuiResolvedWidget widget;
    std::filesystem::path source;
};

class PlayerFrontend
{
public:
    struct StartFlagBinding
    {
        presentation::gui::GuiResolvedWidget widget;
        std::string tag;
    };
    const std::vector<StartFlagBinding>& StartFlagBindings() const { return startFlags_; }
    static constexpr int Width = 1600;
    static constexpr int Height = 900;
    bool ResizeViewport(int width, int height)
    {
        const auto next = PlayerUiViewport::Fit(width, height);
        const bool changed = next.width != viewport_.width || next.height != viewport_.height;
        viewport_ = next;
        return changed;
    }
    const PlayerUiViewport& Viewport() const { return viewport_; }
    presentation::gui::GuiDataRegistry data;
    std::function<void(const presentation::gui::GuiActionEvent&)> action;
    std::function<void()> cancelDrag;
    std::function<std::string(std::string_view)> localize;
    std::function<std::optional<std::string>(const presentation::gui::GuiResolvedWidget&)> listTooltip;

    void Load(const std::vector<presentation_contract::PresentationAsset>& assets, const std::string& repertoire)
    {
        std::string message;
        if (assets_.Load(assets, message) != presentation::GuiAssetCatalogStatus::Ok) throw std::runtime_error(message);
        std::set<std::string> styles;
        std::string resolvedText = repertoire;
        const auto* tooltipTemplate = assets_.Interpreter().FindTemplate("ToolTip");
        if (tooltipTemplate && !tooltipTemplate->font.empty()) styles.insert(tooltipTemplate->font);
        std::function<void(const presentation::gui::WidgetDefinition&)> collect = [&](const auto& node) {
            if (node.visibleWhen == "no") return;
            if (!node.font.empty() && (!node.text.empty() || !node.textSource.empty() || !node.localizationKey.empty())) styles.insert(node.font);
            if (!node.tooltipFont.empty()) styles.insert(node.tooltipFont);
            if (!node.tooltipLocalizationKey.empty() && localize) resolvedText += localize(node.tooltipLocalizationKey);
            else resolvedText += node.localizeTooltip && localize ? localize(node.tooltip) : node.tooltip;
            if (!node.localizationKey.empty() && localize) resolvedText += localize(node.localizationKey);
            else resolvedText += localize && (node.localized || node.textSource.empty()) ? localize(node.text) : node.text;
            for (const auto& child : node.children) collect(child);
        };
        const std::set<std::string> renderedWindows = {"topbar", "country_selection_panel", "menu",
            "DefaultConfirm", "DefaultDiplomacyDialog", "TradeDiplomacyDialog", "console_wnd", "console_entry_wnd", "EventWindow", "country_diplomacy", "diplomatic_decision_entry",
            "diplomatic_country_entry", "diplo_status_entry", "diploactionentry", "domesticpanel_relation_entry",
            "diplomacy_faction_sort_window", "faction_box_window", "faction_member_entry", "goal_overview_entry", "province_view", "building_member",
            "prov_claims_entry", "adj_member", "lobby", "bookmark_entry", "chat_entry_other"};
        for (const auto& definition : assets_.Interpreter().Windows())
            if (renderedWindows.count(definition.name)) collect(definition);
        linearFontPages_.clear();
        for (const auto& asset : assets)
            if (asset.kind == "map_text_layer")
            {
                const auto& style = asset.properties.at("font_style");
                styles.insert(style);
                const auto filter = asset.properties.find("font_filter");
                if (filter != asset.properties.end() && filter->second == "linear")
                {
                    const auto* font = assets_.Interpreter().FindBitmapFont(style);
                    if (!font) throw std::runtime_error("map font_filter requires a declared bitmap font: " + style);
                    linearFontPages_.insert(font->fontName);
                }
            }
        fontAssets_ = assets;
        styles_ = styles;
        repertoire_ = resolvedText;
        fonts_.Load(assets, assets_.Interpreter(), styles, repertoire_);
        tooltipCodepoints_.clear();
        for (std::size_t offset = 0; offset < repertoire_.size();)
            tooltipCodepoints_.insert(presentation::gui::DecodeGuiUtf8(repertoire_, offset));
        for (const auto& page : fonts_.Pages()) textures_[page.first] = {page.second.width, page.second.height, page.second.rgba};
        windows_.clear();
        startDefinitions_.clear();
        for (const auto* name : {"topbar", "country_selection_panel", "lobby", "menu", "DefaultConfirm", "DefaultDiplomacyDialog", "TradeDiplomacyDialog", "console_wnd"})
        {
            presentation::gui::GuiWindowRuntime window;
            if (!window.Bind(assets_.Interpreter(), name)) throw std::runtime_error(std::string("missing player window: ") + name);
            windows_.push_back(std::move(window));
        }
    }

    void OpenRenderer()
    {
        std::string message;
        if (!renderer_.Open(message)) throw std::runtime_error(message);
        for (const auto& item : textures_) Upload(item.first, item.second);
    }
    void CloseRenderer() { renderer_.Close(); }
    void ExtendText(const std::string& text)
    {
        const auto glyphText = presentation::gui::GuiTextGlyphRepertoire(text, Interpreter());
        repertoire_ += glyphText;
        ++textRevision_;
        fonts_.Load(fontAssets_, Interpreter(), styles_, repertoire_);
        for (std::size_t offset = 0; offset < glyphText.size();)
            tooltipCodepoints_.insert(presentation::gui::DecodeGuiUtf8(glyphText, offset));
        for (const auto& page : fonts_.Pages())
        {
            auto& texture = textures_[page.first];
            texture = {page.second.width, page.second.height, page.second.rgba};
            if (renderer_.IsOpen()) Upload(page.first, texture);
        }
    }
    void PrepareTooltipText(const std::string& style, const std::string& text)
    {
        const auto* native = Interpreter().FindTemplate("ToolTip");
        const auto font = style.empty() && native ? native->font : style;
        if (font.empty()) throw std::runtime_error("native tooltip has no declared font");
        const bool newStyle = styles_.insert(font).second;
        const auto glyphText = presentation::gui::GuiTextGlyphRepertoire(text, Interpreter());
        std::set<char32_t> added;
        std::string missing;
        for (std::size_t offset = 0; offset < glyphText.size();)
        {
            const auto begin = offset;
            const auto codepoint = presentation::gui::DecodeGuiUtf8(glyphText, offset);
            if (!tooltipCodepoints_.count(codepoint) && added.insert(codepoint).second)
                missing.append(glyphText, begin, offset - begin);
        }
        if (newStyle || !missing.empty()) ExtendText(missing);
    }
    const presentation::gui::GuiInterpreter& Interpreter() const { return assets_.Interpreter(); }
    void PreparePanelText(std::size_t first)
    {
        std::string missing;
        std::set<char32_t> added;
        bool newStyle = false;
        for (std::size_t index = first; index < extraText.size(); ++index)
        {
            const auto& command = extraText[index];
            if (command.text.empty()) continue;
            if (!command.font.empty()) newStyle |= styles_.insert(command.font).second;
            for (std::size_t offset = 0; offset < command.text.size();)
            {
                const auto begin = offset;
                const auto codepoint = presentation::gui::DecodeGuiUtf8(command.text, offset);
                if (!tooltipCodepoints_.count(codepoint) && added.insert(codepoint).second)
                    missing.append(command.text, begin, offset - begin);
            }
        }
        if (newStyle || !missing.empty()) ExtendText(missing);
    }
    const std::vector<presentation::gui::GuiResolvedWidget>& Widgets() const { return widgets_; }
    const presentation::gui::GuiRuntimeInputState& Input() const { return input_; }
    presentation::gui::GuiFontSource FontSource() { return fonts_.Source(); }
    std::uint64_t TextRevision() const { return textRevision_; }
    bool TooltipVisible() const { return tooltipVisible_; }
    std::string TooltipText() const { return tooltipVisible_ ? tooltipText_ : std::string{}; }
    std::vector<presentation::gui::GuiDrawQuad> mapQuads;
    std::vector<presentation::gui::GuiResolvedWidget> extraWidgets;
    std::vector<presentation::gui::GuiTextCommand> extraText;
    std::vector<presentation::gui::GuiResolvedWidget> modalWidgets;
    std::vector<presentation::gui::GuiTextCommand> modalText;
    std::vector<PlayerMaskedSpriteBinding> maskedSprites;
    std::vector<PlayerImageBinding> images;

    presentation::gui::GuiLayoutContext Context(const presentation::gui::GuiDataRegistry& values)
    {
        auto context = values.MakeLayoutContext();
        context.hasRootClientRect = true;
        context.rootClientRect = {0, 0, viewport_.width, viewport_.height};
        context.orientationUsesParentOrigin = true;
        context.localizeStaticText = true;
        context.localizationResolver = localize;
        context.textureSize = [this](auto name, int& width, int& height) { return TextureSize(name, width, height); };
        context.measureText = [this](const presentation::gui::GuiTextCommand& command) {
            return presentation::gui::MeasureHorizontalGuiText(command, Interpreter(), fonts_.Source());
        };
        return context;
    }

    void Layout()
    {
        widgets_.clear();
        interactive_.clear();
        commands_.clear();
        startFlags_.clear();
        const auto modal = data.ResolveBool("app.console") ? "console_wnd"
            : data.ResolveBool("app.overwrite") ? "DefaultConfirm"
            : data.ResolveBool("app.start_page") ? "lobby"
            : (data.ResolveBool("app.menu") || data.ResolveBool("app.save_page"))
                ? (data.ResolveBool("app.world") ? "menu" : "country_selection_panel")
            : data.ResolveBool("app.event_modal") ? "EventWindow"
            : data.ResolveBool("sharing.open") ? "ShareTechnologyDialog"
            : data.ResolveBool("exp.open") ? "ExpeditionDialog"
            : data.ResolveBool("dip.licence.open") ? "LicenceDialog"
            : data.ResolveBool("dip.war_choice.open") ? "DeclareWarDialog"
            : data.ResolveBool("dip.trade.open") ? "TradeDiplomacyDialog"
            : data.ResolveBool("dip.offer.open") ? "DefaultDiplomacyDialog" : "";
        for (const auto& window : windows_)
        {
            auto resolved = window.ResolveLayout(Context(data));
            auto text = window.BuildTextCommands(Context(data));
            if (window.Name() == "console_wnd") AppendConsoleEntries(resolved, text);
            if (window.Name() == "lobby") AppendStartEntries(resolved, text);
            const int layer = window.Name() == "console_wnd" ? 20000 : window.Name() == "DefaultConfirm" ? 15000
                : (window.Name() == "DefaultDiplomacyDialog" || window.Name() == "TradeDiplomacyDialog") ? 4500
                : window.Name() == "topbar" ? 0 : 10000;
            for (auto& widget : resolved) widget.zOrder += layer;
            for (auto& command : text) command.zOrder += layer;
            if (window.Name() == "TradeDiplomacyDialog") LayoutTradeControls(resolved, text);
            if (window.Name() == "DefaultDiplomacyDialog" || window.Name() == "TradeDiplomacyDialog")
                for (auto& widget : resolved)
                    if (widget.visible && widget.definition && (widget.definition->name == "LeftShield" || widget.definition->name == "RightShield"))
                    {
                        widget.listName = "dip.offer.flags";
                        startFlags_.push_back({widget, data.ResolveText(widget.definition->name == "LeftShield" ? "app.player" : "dip.offer.target_tag")});
                    }
            if (window.Name() == "lobby")
                for (auto& widget : resolved)
                {
                    if (!widget.visible || !widget.definition) continue;
                    if (widget.definition->name == "player_shield")
                    {
                        widget.listName = "start.selected_country";
                        startFlags_.push_back({widget, data.ResolveText("input.player")});
                    }
                    else if (widget.listName == "start.countries")
                    {
                        const auto* countries = data.FindList("start.countries");
                        if (countries && widget.listIndex >= 0 && static_cast<std::size_t>(widget.listIndex) < countries->items.size())
                        {
                            const auto* tag = countries->items[widget.listIndex].Find("tag");
                            if (tag) startFlags_.push_back({widget, presentation::gui::GuiDataValueToText(*tag)});
                        }
                    }
                }
            widgets_.insert(widgets_.end(), resolved.begin(), resolved.end());
            commands_.insert(commands_.end(), text.begin(), text.end());
            if (*modal && window.Name() == modal) interactive_ = resolved;
        }
        widgets_.insert(widgets_.end(), extraWidgets.begin(), extraWidgets.end());
        commands_.insert(commands_.end(), extraText.begin(), extraText.end());
        widgets_.insert(widgets_.end(), modalWidgets.begin(), modalWidgets.end());
        commands_.insert(commands_.end(), modalText.begin(), modalText.end());
        if (!*modal) interactive_ = widgets_;
        else if (std::string_view(modal) == "EventWindow" || std::string_view(modal) == "ExpeditionDialog" || std::string_view(modal) == "ShareTechnologyDialog"
            || std::string_view(modal) == "LicenceDialog" || std::string_view(modal) == "DeclareWarDialog") interactive_ = modalWidgets;
        const auto normalizeMasked = [this](auto& widgets) {
            for (auto& widget : widgets)
            {
                const auto* sprite = Interpreter().FindSprite(widget.spriteName);
                if (sprite && !sprite->maskFile.empty()) widget.transform.rotationDegrees *= -180.0f / 3.14159265358979323846f;
            }
        };
        normalizeMasked(widgets_);
        normalizeMasked(interactive_);
        const bool hadDrag = HasPressedDrag();
        router_.SynchronizeInput(interactive_, input_);
        if (hadDrag && !HasPressedDrag() && cancelDrag) cancelDrag();
        for (const auto& widget : interactive_)
            if (widget.definition && widget.definition->type == presentation::gui::WidgetType::EditBox && widget.visible
                && !input_.textEdits.count(presentation::gui::GuiInputWidgetKey(widget)))
                router_.SetEditText(interactive_, input_, widget, widget.definition->textSource.empty()
                    ? widget.definition->text : data.ResolveText(widget.definition->textSource));
        UpdateTooltip(SDL_GetTicks());
    }

    bool Contains(int horizontal, int vertical) const
    {
        if (data.ResolveBool("dip.offer.open") || data.ResolveBool("dip.trade.open") || data.ResolveBool("sharing.open") || data.ResolveBool("exp.open")
            || data.ResolveBool("dip.licence.open") || data.ResolveBool("dip.war_choice.open")) return true;
        if (data.ResolveBool("app.menu") || data.ResolveBool("app.save_page") || data.ResolveBool("app.console") || data.ResolveBool("app.overwrite") || data.ResolveBool("app.event_modal")) return true;
        return std::any_of(widgets_.begin(), widgets_.end(), [&](const auto& item) {
            return item.visible && item.opacity > 0.0f && item.definition && item.definition->type != presentation::gui::WidgetType::Window
                && presentation::gui::PointInsideTransformedWidget(item, horizontal, vertical)
                && (!item.hasClipRect || (horizontal >= item.clipRect.x && horizontal < item.clipRect.x + item.clipRect.width
                    && vertical >= item.clipRect.y && vertical < item.clipRect.y + item.clipRect.height));
        });
    }

    void Move(int horizontal, int vertical)
    {
        tooltipMouseX_ = horizontal; tooltipMouseY_ = vertical; tooltipMouseKnown_ = true;
        Dispatch(router_.ProcessMove(interactive_, input_, horizontal, vertical));
        if (HasPressedDrag() && (horizontal != input_.dragLastMouseX || vertical != input_.dragLastMouseY))
            Dispatch(router_.ProcessDragMove(interactive_, input_, horizontal, vertical));
        UpdateTooltip(SDL_GetTicks());
    }
    void Press(int horizontal, int vertical)
    {
        tooltipVisible_ = false; tooltipKey_.clear();
        Dispatch(router_.ProcessPress(interactive_, input_, horizontal, vertical));
    }
    void Release(int horizontal, int vertical)
    {
        Dispatch(router_.ProcessRelease(interactive_, input_, horizontal, vertical));
        tooltipMouseX_ = horizontal; tooltipMouseY_ = vertical; tooltipMouseKnown_ = true;
        UpdateTooltip(SDL_GetTicks());
    }
    void ResetInput()
    {
        if (HasPressedDrag() && cancelDrag) cancelDrag();
        router_.ResetInput(input_);
        tooltipMouseKnown_ = false; tooltipVisible_ = false; tooltipKey_.clear(); tooltipText_.clear();
    }
    void SecondaryButton(int horizontal, int vertical, bool pressed)
    {
        Dispatch(router_.ProcessSecondaryButton(interactive_, input_, horizontal, vertical, pressed));
    }
    bool WantsText() const { return router_.WantsTextInput(input_); }
    bool HasPressedDrag() const { return !input_.pressedKey.empty() && input_.pressedSnapshot.definition && input_.pressedSnapshot.definition->draggable; }

    void Focus(std::string_view name)
    {
        const auto found = std::find_if(interactive_.begin(), interactive_.end(), [&](const auto& widget) {
            return widget.definition && widget.definition->name == name && widget.visible && widget.enabled;
        });
        router_.SetFocus(interactive_, input_, found == interactive_.end() ? nullptr : &*found);
    }

    void ClearEdit(std::string_view name)
    {
        for (const auto& widget : interactive_)
            if (widget.definition && widget.definition->name == name)
                router_.SetEditText(interactive_, input_, widget, "");
    }

    presentation::gui::GuiKeyboardResult Keyboard(const SDL_Event& event)
    {
        namespace gui = presentation::gui;
        gui::GuiKeyboardResult result;
        if (event.type == SDL_EVENT_TEXT_INPUT) result = router_.ProcessTextInput(interactive_, input_, event.text.text);
        else if (event.type == SDL_EVENT_TEXT_EDITING)
            result = router_.ProcessTextEditing(interactive_, input_, event.edit.text, event.edit.start, event.edit.length);
        else if (event.type == SDL_EVENT_KEY_DOWN)
        {
            gui::GuiKeyEvent key;
            key.shift = (event.key.mod & SDL_KMOD_SHIFT) != 0;
            key.control = (event.key.mod & SDL_KMOD_CTRL) != 0;
            key.alt = (event.key.mod & SDL_KMOD_ALT) != 0;
            key.repeat = event.key.repeat;
            switch (event.key.key)
            {
            case SDLK_LEFT: key.key = gui::GuiKey::Left; break;
            case SDLK_RIGHT: key.key = gui::GuiKey::Right; break;
            case SDLK_HOME: key.key = gui::GuiKey::Home; break;
            case SDLK_END: key.key = gui::GuiKey::End; break;
            case SDLK_BACKSPACE: key.key = gui::GuiKey::Backspace; break;
            case SDLK_DELETE: key.key = gui::GuiKey::Delete; break;
            case SDLK_TAB: key.key = gui::GuiKey::Tab; break;
            case SDLK_RETURN: key.key = gui::GuiKey::Enter; break;
            case SDLK_ESCAPE: key.key = gui::GuiKey::Escape; break;
            case SDLK_SPACE: key.key = gui::GuiKey::Space; break;
            case SDLK_A: if (key.control) key.key = gui::GuiKey::SelectAll; break;
            default: break;
            }
            result = router_.ProcessKey(interactive_, input_, key);
        }
        if (result.textChanged)
            for (const auto& widget : widgets_)
                if (presentation::gui::GuiInputWidgetKey(widget) == result.widgetKey && widget.definition)
                    data.Set(widget.definition->textSource, result.text);
        Dispatch(result.actions);
        return result;
    }

    void SyncTextInput(SDL_Window* window)
    {
        if (WantsText())
        {
            if (!SDL_TextInputActive(window)) SDL_StartTextInput(window);
            int width = Width, height = Height;
            SDL_GetWindowSize(window, &width, &height);
            for (const auto& widget : widgets_)
                if (presentation::gui::GuiInputWidgetKey(widget) == input_.focusedKey)
                {
                    const auto viewport = PlayerUiViewport::Fit(width, height);
                    SDL_Rect area{viewport.Pixel(widget.rect.x), viewport.Pixel(widget.rect.y),
                        viewport.Pixel(widget.rect.width), viewport.Pixel(widget.rect.height)};
                    SDL_SetTextInputArea(window, &area, 0);
                    break;
                }
        }
        else if (SDL_TextInputActive(window)) SDL_StopTextInput(window);
    }

    void Draw(int width, int height)
    {
        namespace gui = presentation::gui;
        gui::GuiDrawListContext context;
        context.textureSize = [this](auto name, int& horizontal, int& vertical) { return TextureSize(name, horizontal, vertical); };
        context.inputState = &input_;
        context.textureFile = [this](const std::string& file, int& textureWidth, int& textureHeight) {
            const auto key = "texture-file:" + file;
            return TextureSize(key, textureWidth, textureHeight, file) ? key : std::string{};
        };
        context.spriteEffect = [this](const auto& resource, auto state, auto& output) {
            auto found = effects_.find(resource.effectFile);
            if (found == effects_.end())
            {
                presentation::GuiButtonStateEffect effect;
                std::string message;
                const auto path = Interpreter().ResolveAssetPath(resource.effectFile, "Dillen-Game/presentation");
                if (!presentation::LoadGuiButtonStateEffect(path, effect, message)) throw std::runtime_error(message);
                found = effects_.emplace(resource.effectFile, std::move(effect)).first;
            }
            output = found->second.Sample(state);
            return true;
        };
        gui::GuiDrawListReport report;
        const auto queue = gui::BuildGuiRenderQueue(widgets_, {});
        images.erase(std::remove_if(images.begin(), images.end(), [this](const auto& binding) {
            return binding.widget.visible && binding.widget.definition && binding.widget.definition->name == "photo"
                && binding.source.parent_path().filename() == "portraits" && !MaskedImage(binding.source, true);
        }), images.end());
        auto quads = BuildPlayerImageDrawList(Interpreter(), queue, context, images,
            [this](const auto& path, int& horizontal, int& vertical) {
                const auto key = "image:" + path.generic_string();
                const auto& image = MaskedImage(path);
                auto found = textures_.find(key);
                if (found == textures_.end())
                {
                    found = textures_.emplace(key, Texture{static_cast<int>(image.width), static_cast<int>(image.height), image.rgba}).first;
                    if (renderer_.IsOpen()) Upload(key, found->second);
                }
                horizontal = found->second.width;
                vertical = found->second.height;
                return key;
            }, report);
        AppendMaskedSprites(quads);
        if (report.unresolvedTexture || report.unresolvedEffect)
        {
            std::string message = "unresolved native GUI texture or effect";
            for (const auto& command : queue)
            {
                gui::GuiDrawListReport issue;
                gui::BuildGuiDrawList(Interpreter(), {command}, context, issue);
                if ((issue.unresolvedTexture || issue.unresolvedEffect) && command.widget && command.widget->definition)
                    message += "\n" + command.widget->definition->name + ": " + command.widget->definition->spriteName;
            }
            throw std::runtime_error(message);
        }
        auto text = commands_;
        for (const auto& widget : widgets_)
        {
            if (!widget.visible || !widget.definition || widget.definition->type != gui::WidgetType::Button) continue;
            const auto& definition = *widget.definition;
            if (std::any_of(text.begin(), text.end(), [&](const auto& command) {
                    return command.definition == widget.definition && command.rect.x == widget.rect.x && command.rect.y == widget.rect.y;
                })) continue;
            gui::GuiTextCommand command;
            command.definition = widget.definition;
            command.text = definition.textSource.empty() ? definition.text : data.ResolveText(definition.textSource);
            if (!definition.localizationKey.empty() && localize) command.text = localize(definition.localizationKey);
            else if ((definition.localized || definition.textSource.empty()) && localize) command.text = localize(command.text);
            if (command.text.empty()) continue;
            command.rect = widget.rect;
            command.clipRect = widget.clipRect;
            command.hasClipRect = widget.hasClipRect;
            command.font = definition.font;
            command.fontSize = definition.fontSize;
            command.alignment = definition.alignment == "left" ? gui::GuiTextAlignment::Left
                : definition.alignment == "right" ? gui::GuiTextAlignment::Right : gui::GuiTextAlignment::Center;
            std::copy_n(definition.textColor, 3, command.color);
            command.zOrder = widget.zOrder;
            command.wrap = definition.wrap;
            command.lineSpacing = definition.lineSpacing;
            text.push_back(std::move(command));
        }
        text.erase(std::remove_if(text.begin(), text.end(), [](const auto& command) {
            return command.definition && command.definition->type == gui::WidgetType::EditBox;
        }), text.end());
        const auto fontSource = fonts_.Source();
        for (const auto& visual : gui::BuildGuiTextEditVisuals(interactive_, input_, Context(data)))
        {
            text.push_back(visual.command);
            if (!visual.focused) continue;
            std::string face, style = visual.command.font;
            gui::GuiFontFace metrics;
            bool resolved = false;
            if (const auto* font = Interpreter().FindBitmapFont(style))
                resolved = fontSource.face(font->fontName, face, metrics);
            else if (const auto* outline = Interpreter().FindOutlineFont(style))
                resolved = fontSource.outlineFace(*outline, face, metrics);
            else resolved = fontSource.face(style, face, metrics);
            if (!resolved) continue;
            const auto measured = [&](std::size_t characters) {
                std::size_t offset = 0;
                for (std::size_t index = 0; index < characters && offset < visual.command.text.size(); ++index)
                    gui::DecodeGuiUtf8(visual.command.text, offset);
                return gui::MeasureGuiText(visual.command.text.substr(0, offset), face, fontSource);
            };
            const auto& area = visual.command.rect;
            const int startX = area.x + visual.command.definition->textBorderX;
            const int startY = area.y + (area.height - metrics.lineHeight) / 2;
            const auto rectangle = [&](int left, int top, int extent, int height, std::uint32_t colour) {
                gui::GuiDrawQuad quad;
                quad.destination = {left, top, extent, height};
                quad.colour = colour;
                quad.zOrder = visual.command.zOrder;
                quad.clip = visual.command.clipRect; quad.hasClip = true;
                quads.push_back(std::move(quad));
            };
            if (visual.selectionLengthCodepoints)
            {
                const int left = measured(visual.selectionStartCodepoint);
                rectangle(startX + left, startY, measured(visual.selectionStartCodepoint + visual.selectionLengthCodepoints) - left,
                    metrics.lineHeight, 0x805C98DCu);
            }
            if (visual.preeditLengthCodepoints)
            {
                const int left = measured(visual.preeditStartCodepoint);
                rectangle(startX + left, startY + metrics.lineHeight - 1,
                    measured(visual.preeditStartCodepoint + visual.preeditLengthCodepoints) - left, 1, 0xFFFFFFFFu);
            }
            rectangle(startX + measured(visual.caretCodepoint), startY, 1, metrics.lineHeight, 0xFFFFFFFFu);
        }
        gui::GuiTextLayoutReport textReport;
        auto textQuads = gui::BuildGuiTextQuads(text, Interpreter(), fonts_.Source(), textReport);
        if (textReport.unresolvedFont) throw std::runtime_error("unresolved native GUI font");
        quads.insert(quads.end(), textQuads.begin(), textQuads.end());
        quads.insert(quads.end(), mapQuads.begin(), mapQuads.end());
        AppendTooltip(quads, SDL_GetTicks());
        std::stable_sort(quads.begin(), quads.end(), [](const auto& first, const auto& second) { return first.zOrder < second.zOrder; });
        const auto scale = [&](gui::GuiRect& rect) {
            const int right = viewport_.Pixel(rect.x + rect.width);
            const int bottom = viewport_.Pixel(rect.y + rect.height);
            rect.x = viewport_.Pixel(rect.x);
            rect.y = viewport_.Pixel(rect.y);
            rect.width = right - rect.x;
            rect.height = bottom - rect.y;
        };
        for (auto& quad : quads) { scale(quad.destination); if (quad.hasClip) scale(quad.clip); }
        auto vertices = gui::BuildGuiVertices(quads, context.textureSize);
        presentation::gl::GuiRenderer::DrawReport drawn;
        renderer_.Draw(vertices, width, height, drawn);
        if (drawn.skippedBatches) throw std::runtime_error("GUI texture upload missing");
    }

private:
    void LayoutTradeControls(std::vector<presentation::gui::GuiResolvedWidget>& widgets,
        std::vector<presentation::gui::GuiTextCommand>& text)
    {
        for (const auto& bar : widgets)
        {
            if (!bar.visible || !bar.definition || bar.definition->sliderName.empty()) continue;
            const auto child = [&](const std::string& name) -> presentation::gui::GuiResolvedWidget* {
                for (const auto& declared : bar.definition->children)
                    if (declared.name == name)
                        for (auto& widget : widgets) if (widget.definition == &declared) return &widget;
                return nullptr;
            };
            auto* thumb = child(bar.definition->sliderName);
            auto* track = child(bar.definition->trackName);
            auto* less = child("landslider_upButton");
            auto* more = child("landslider_downButton");
            if (!thumb || !track || !less || !more) continue;
            const auto move = [&](auto& widget, int x, int y) {
                for (auto& label : text) if (label.definition == widget.definition)
                { label.rect.x += x - widget.rect.x; label.rect.y += y - widget.rect.y; }
                widget.rect.x = x;
                widget.rect.y = y;
            };
            move(*less, bar.rect.x, bar.rect.y);
            move(*more, bar.rect.x + bar.rect.width - more->rect.width, bar.rect.y);
            const int trackStart = bar.rect.x + less->rect.width;
            track->rect.width = std::max(thumb->rect.width, more->rect.x - trackStart);
            move(*track, trackStart, bar.rect.y + (bar.rect.height - track->rect.height) / 2);
            const auto prefix = thumb->definition->actions.onDrag.rfind('.');
            if (prefix == std::string::npos) continue;
            const auto key = thumb->definition->actions.onDrag.substr(prefix + 1);
            const auto fraction = std::clamp(data.ResolveNumber("dip.trade." + key + ".fraction"), 0.0, 1.0);
            const int travel = track->rect.width - thumb->rect.width;
            data.Set("dip.trade." + key + ".start", trackStart + thumb->rect.width / 2);
            data.Set("dip.trade." + key + ".travel", travel);
            move(*thumb, trackStart + static_cast<int>(std::lround(fraction * travel)), bar.rect.y + (bar.rect.height - thumb->rect.height) / 2);
            thumb->zOrder = std::max(thumb->zOrder, track->zOrder + 1);
        }
    }
    PlayerUiViewport viewport_;
    std::set<char32_t> tooltipCodepoints_;
    std::set<std::string> linearFontPages_;
    bool tooltipMouseKnown_ = false, tooltipVisible_ = false;
    int tooltipMouseX_ = 0, tooltipMouseY_ = 0, tooltipDelay_ = 0;
    std::uint64_t tooltipSince_ = 0;
    std::string tooltipKey_, tooltipText_;
    presentation::gui::WidgetDefinition tooltipStyle_;

    void UpdateTooltip(std::uint64_t now)
    {
        namespace gui = presentation::gui;
        tooltipVisible_ = false;
        if (!tooltipMouseKnown_ || !input_.pressedKey.empty() || input_.dragging)
        {
            tooltipKey_.clear(); tooltipText_.clear();
            return;
        }
        auto hoverWidgets = interactive_;
        for (auto& widget : hoverWidgets)
            if (widget.definition && (!widget.definition->tooltip.empty()
                || !widget.definition->tooltipSource.empty()
                || !widget.definition->tooltipLocalizationKey.empty())) widget.enabled = true;
        const auto* target = gui::HitTestGuiHoverWidgets(hoverWidgets, tooltipMouseX_, tooltipMouseY_);
        if (!target || !target->definition)
        {
            tooltipKey_.clear(); tooltipText_.clear();
            return;
        }
        const auto& source = *target->definition;
        const auto key = gui::GuiInputWidgetKey(*target);
        auto text = source.tooltipSource.empty() ? source.tooltip : data.ResolveText(source.tooltipSource);
        if (!source.tooltipLocalizationKey.empty())
            text = localize ? localize(source.tooltipLocalizationKey) : source.tooltipLocalizationKey;
        else if (source.localizeTooltip && localize) text = localize(text);
        if (listTooltip && !target->listName.empty() && !source.tooltipSource.empty())
            if (auto fromRow = listTooltip(*target)) text = std::move(*fromRow);
        if (key != tooltipKey_ || text != tooltipText_)
        {
            tooltipKey_ = key; tooltipText_ = text; tooltipSince_ = now;
        }
        const auto* native = Interpreter().FindTemplate("ToolTip");
        if (!native) throw std::runtime_error("native ToolTip template is missing");
        tooltipStyle_ = *native;
        tooltipStyle_.spriteName = source.tooltipSpriteName.empty() ? native->name : source.tooltipSpriteName;
        if (!source.tooltipFont.empty()) tooltipStyle_.font = source.tooltipFont;
        if (source.tooltipRect.width > 0) tooltipStyle_.rect.width = source.tooltipRect.width;
        if (source.tooltipRect.height > 0) tooltipStyle_.rect.height = source.tooltipRect.height;
        tooltipStyle_.rect.x = source.tooltipRect.x;
        tooltipStyle_.rect.y = source.tooltipRect.y;
        if (source.tooltipPadding > 0)
            tooltipStyle_.textBorderX = tooltipStyle_.textBorderY = source.tooltipPadding;
        if (source.tooltipNineSlice.Enabled()) tooltipStyle_.nineSlice = source.tooltipNineSlice;
        if (!source.tooltipScaleMode.empty()) tooltipStyle_.scaleMode = source.tooltipScaleMode;
        tooltipStyle_.wrap = source.tooltipWrap;
        tooltipStyle_.lineSpacing = source.tooltipLineSpacing;
        tooltipDelay_ = std::max(0, source.tooltipDelayMilliseconds);
        PrepareTooltipText(tooltipStyle_.font, tooltipText_);
        tooltipVisible_ = !tooltipText_.empty() && now >= tooltipSince_
            && now - tooltipSince_ >= static_cast<std::uint64_t>(tooltipDelay_);
    }

    void AppendTooltip(std::vector<presentation::gui::GuiDrawQuad>& quads, std::uint64_t now)
    {
        namespace gui = presentation::gui;
        tooltipVisible_ = tooltipMouseKnown_ && !tooltipKey_.empty() && !tooltipText_.empty()
            && input_.pressedKey.empty() && !input_.dragging && now >= tooltipSince_
            && now - tooltipSince_ >= static_cast<std::uint64_t>(tooltipDelay_);
        if (!tooltipVisible_) return;
        gui::GuiRect rect = tooltipStyle_.rect;
        rect.width = std::clamp(rect.width, 1, viewport_.width);
        rect.height = std::clamp(rect.height, 1, viewport_.height);
        rect.x = std::clamp(tooltipMouseX_ + tooltipStyle_.textBorderX + rect.x, 0, viewport_.width - rect.width);
        rect.y = std::clamp(tooltipMouseY_ + tooltipStyle_.textBorderY + rect.y, 0, viewport_.height - rect.height);
        int layer = 0;
        for (const auto& quad : quads) layer = std::max(layer, quad.zOrder);
        if (layer >= std::numeric_limits<int>::max() - 2) throw std::runtime_error("tooltip layer exceeds GUI range");
        auto background = tooltipStyle_;
        background.type = gui::WidgetType::Image;
        gui::GuiResolvedWidget widget;
        widget.definition = &background;
        widget.spriteName = background.spriteName;
        widget.rect = rect;
        widget.zOrder = layer + 1;
        widget.clipRect = {0, 0, viewport_.width, viewport_.height};
        widget.hasClipRect = true;
        gui::GuiDrawListContext context;
        context.textureSize = [this](auto name, int& width, int& height) { return TextureSize(name, width, height); };
        gui::GuiTextCommand text;
        text.definition = &tooltipStyle_;
        text.rect = rect;
        text.clipRect = rect;
        text.hasClipRect = true;
        text.text = tooltipText_;
        text.font = tooltipStyle_.font;
        text.fontSize = tooltipStyle_.fontSize;
        text.wrap = tooltipStyle_.wrap;
        text.lineSpacing = tooltipStyle_.lineSpacing;
        text.zOrder = layer + 2;
        std::copy_n(tooltipStyle_.textColor, 3, text.color);
        gui::GuiTextLayoutReport textReport;
        auto textQuads = gui::BuildGuiTextQuads({text}, Interpreter(), fonts_.Source(), textReport);
        if (textReport.unresolvedFont || textReport.missingGlyphs)
            throw std::runtime_error("native tooltip font/glyph unavailable: " + text.font);
        int right = rect.x + 2 * tooltipStyle_.textBorderX;
        int bottom = rect.y + 2 * tooltipStyle_.textBorderY;
        for (const auto& glyph : textQuads)
        {
            right = std::max(right, glyph.destination.x + glyph.destination.width + tooltipStyle_.textBorderX);
            bottom = std::max(bottom, glyph.destination.y + glyph.destination.height + tooltipStyle_.textBorderY);
        }
        const auto previous = rect;
        rect.width = std::clamp(right - rect.x, 1, rect.width);
        rect.height = std::clamp(bottom - rect.y, 1, rect.height);
        rect.x = std::clamp(tooltipMouseX_ + tooltipStyle_.textBorderX + tooltipStyle_.rect.x, 0, viewport_.width - rect.width);
        rect.y = std::clamp(tooltipMouseY_ + tooltipStyle_.textBorderY + tooltipStyle_.rect.y, 0, viewport_.height - rect.height);
        for (auto& glyph : textQuads)
        {
            glyph.destination.x += rect.x - previous.x;
            glyph.destination.y += rect.y - previous.y;
            glyph.clip = rect;
        }
        widget.rect = rect;
        const std::vector<gui::GuiResolvedWidget> widgets{widget};
        gui::GuiDrawListReport spriteReport;
        auto backgroundQuads = gui::BuildGuiDrawList(Interpreter(), gui::BuildGuiRenderQueue(widgets, {}), context, spriteReport);
        if (spriteReport.unresolvedTexture || spriteReport.unresolvedEffect)
            throw std::runtime_error("native tooltip background could not be resolved: " + background.spriteName);
        quads.insert(quads.end(), backgroundQuads.begin(), backgroundQuads.end());
        quads.insert(quads.end(), textQuads.begin(), textQuads.end());
    }
    void AppendMaskedSprites(std::vector<presentation::gui::GuiDrawQuad>& quads)
    {
        namespace gui = presentation::gui;
        for (const auto& binding : maskedSprites)
        {
            const auto& widget = binding.widget;
            if (!widget.visible || !widget.definition || binding.source.empty()) continue;
            const auto& definition = *widget.definition;
            const auto spriteName = widget.spriteName.empty() ? definition.spriteName : widget.spriteName;
            const auto* sprite = Interpreter().FindSprite(spriteName);
            if (!sprite || sprite->maskFile.empty()) throw std::runtime_error("masked sprite declaration missing: " + spriteName);
            auto state = widget.enabled ? gui::GuiVisualState::Up : gui::GuiVisualState::Disabled;
            const auto matches = [&](const gui::GuiResolvedWidget& other) {
                return other.definition == widget.definition
                    && other.listName == widget.listName && other.listItemId == widget.listItemId
                    && other.listIndex == widget.listIndex;
            };
            if (widget.enabled && !input_.hoveredKey.empty() && matches(input_.hoveredSnapshot))
                state = !input_.pressedKey.empty() && matches(input_.pressedSnapshot)
                    ? gui::GuiVisualState::Down : gui::GuiVisualState::Over;
            const auto compositeKey = "masked:" + spriteName + ":" + binding.source.generic_string()
                + ":" + std::to_string(static_cast<int>(state)) + ":" + std::to_string(definition.transform.rotationDegrees);
            auto cached = maskedComposites_.find(compositeKey);
            if (cached == maskedComposites_.end())
            {
                auto effect = maskedEffects_.find(sprite->effectFile);
                if (effect == maskedEffects_.end())
                {
                    MaskedSpriteEffect compiled;
                    std::string message;
                    if (!LoadMaskedSpriteEffect(Interpreter().ResolveAssetPath(sprite->effectFile, "Dillen-Game/presentation"), compiled, message))
                        throw std::runtime_error(message);
                    effect = maskedEffects_.emplace(sprite->effectFile, std::move(compiled)).first;
                }
                const auto& frame = MaskedImage(Interpreter().ResolveAssetPath(sprite->textureFile, "Dillen-Game/presentation"));
                const auto& mask = MaskedImage(Interpreter().ResolveAssetPath(sprite->maskFile, "Dillen-Game/presentation"));
                const auto& source = MaskedImage(binding.source);
                MaskedSpriteOptions options;
                options.effect = effect->second;
                options.state = state;
                options.rotationRadians = definition.transform.rotationDegrees;
                auto composite = ComposeMaskedSprite(frame, mask, source, options);
                if (!composite) throw std::runtime_error(spriteName + ": " + composite.message);
                const MaskedComposite metrics{static_cast<int>(composite.width), static_cast<int>(composite.height),
                    static_cast<int>(frame.width), static_cast<int>(frame.height), composite.offsetX, composite.offsetY};
                auto texture = textures_.emplace(compositeKey,
                    Texture{metrics.width, metrics.height, std::move(composite.rgba)}).first;
                if (renderer_.IsOpen()) Upload(compositeKey, texture->second);
                cached = maskedComposites_.emplace(compositeKey, metrics).first;
            }
            const auto& metrics = cached->second;
            const double scale = definition.scaleFactor > 0.0f ? definition.scaleFactor : 1.0;
            const double horizontal = (widget.rect.width > 0 ? static_cast<double>(widget.rect.width) / metrics.frameWidth : 1.0) * scale;
            const double vertical = (widget.rect.height > 0 ? static_cast<double>(widget.rect.height) / metrics.frameHeight : 1.0) * scale;
            gui::GuiDrawQuad quad;
            quad.texture = compositeKey;
            quad.source = {0, 0, metrics.width, metrics.height};
            quad.destination = {widget.rect.x + static_cast<int>(std::lround(metrics.offsetX * horizontal)),
                widget.rect.y + static_cast<int>(std::lround(metrics.offsetY * vertical)),
                static_cast<int>(std::lround(metrics.width * horizontal)), static_cast<int>(std::lround(metrics.height * vertical))};
            const auto opacity = widget.opacity * (widget.enabled ? 1.0f : definition.disabledOpacity);
            const auto alpha = static_cast<std::uint32_t>(std::lround(std::clamp(opacity, 0.0f, 1.0f) * 255.0f));
            quad.colour = 0x00FFFFFFu | (alpha << 24);
            quad.zOrder = widget.zOrder;
            quad.clip = widget.clipRect;
            quad.hasClip = widget.hasClipRect;
            quads.push_back(std::move(quad));
        }
    }

    const MaskedSpriteImage& MaskedImage(const std::filesystem::path& path, bool optionalPortrait = false)
    {
        auto found = maskedImages_.find(path);
        if (found == maskedImages_.end())
        {
            found = maskedImages_.emplace(path, LoadMaskedSpriteImage(path, DecodeSdlSpriteJpeg)).first;
            if (!found->second && optionalPortrait)
                std::cerr << "PLAYER_PORTRAIT_UNAVAILABLE " << found->second.message << '\n';
        }
        if (!found->second && !optionalPortrait) throw std::runtime_error(found->second.message);
        return found->second;
    }

    std::vector<StartFlagBinding> startFlags_;
    std::map<std::pair<std::string, std::uint64_t>, presentation::gui::WidgetDefinition> startDefinitions_;

    void AppendStartEntries(std::vector<presentation::gui::GuiResolvedWidget>& widgets,
        std::vector<presentation::gui::GuiTextCommand>& commands)
    {
        namespace gui = presentation::gui;
        if (!data.ResolveBool("app.start_page")) return;
        const auto description = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
            return widget.visible && widget.definition && widget.definition->name == "chatlog";
        });
        if (description == widgets.end() || !Interpreter().FindWindow("chat_entry_other"))
            throw std::runtime_error("native bookmark description requires chatlog and chat_entry_other");
        auto descriptionContext = Context(data);
        descriptionContext.windowOffsetX = description->rect.x;
        descriptionContext.windowOffsetY = description->rect.y;
        auto descriptionText = Interpreter().BuildTextCommands("chat_entry_other", descriptionContext);
        for (auto& command : descriptionText)
        {
            command.rect.height = std::max(0, description->rect.y + description->rect.height - command.rect.y);
            command.clipRect = description->rect;
            command.hasClipRect = true;
            command.zOrder += description->zOrder;
            command.wrap = true;
            commands.push_back(std::move(command));
        }
        const auto found = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
            return widget.visible && widget.definition && widget.definition->name == "bookmarks_list";
        });
        if (found == widgets.end()) throw std::runtime_error("native lobby bookmarks_list missing");
        const auto list = *found;
        const auto* model = data.FindList("start.bookmarks");
        const auto* entry = Interpreter().FindWindow("bookmark_entry");
        if (!entry || entry->rect.height <= 0 || !model) throw std::runtime_error("native bookmark entry/model missing");
        const int border = std::max(0, list.definition->textBorderX);
        const int spacing = std::max(0, list.definition->spacing);
        const int step = entry->rect.height + spacing;
        const gui::GuiRect rowClip{list.rect.x + border, list.rect.y + border,
            std::max(entry->rect.width, list.rect.width - 2 * border),
            std::max(0, list.rect.height - 2 * border)};
        for (std::size_t index = 0; index < model->items.size(); ++index)
        {
            if (index >= static_cast<std::size_t>(rowClip.height / step))
                throw std::runtime_error("native bookmark list requires scrolling for this content; no entries may be silently omitted");
            const auto& item = model->items[index];
            const auto* icon = item.Find("icon");
            if (!icon || gui::GuiDataValueToText(*icon).empty())
                throw std::runtime_error("native bookmark model is missing its declared icon: item.icon");
            const auto* source = item.Find("source");
            const auto* date = item.Find("date");
            const bool selectedBookmark = source && date
                && gui::GuiDataValueToText(*source) == data.ResolveText("start.source")
                && gui::GuiDataValueToText(*date) == data.ResolveText("input.date");
            auto context = Context(data);
            context.windowOffsetX = rowClip.x;
            context.windowOffsetY = rowClip.y + spacing + static_cast<int>(index) * step;
            context.textResolver = [&, original = context.textResolver](std::string_view key) {
                if (key.substr(0, 5) == "item.")
                {
                    const auto* value = item.Find(key.substr(5));
                    return value ? gui::GuiDataValueToText(*value) : std::string{};
                }
                return original ? original(key) : std::string{};
            };
            auto row = Interpreter().ResolveWindowLayout(entry->name, context);
            auto text = Interpreter().BuildTextCommands(entry->name, context);
            for (auto& widget : row)
            {
                if (widget.definition && widget.definition->name == "bookmark")
                {
                    const auto* sprite = Interpreter().FindSprite(widget.spriteName);
                    if (!sprite || sprite->frameCount != 2)
                        throw std::runtime_error("native bookmark icon requires normal/selected frames: " + widget.spriteName);
                    auto& definition = startDefinitions_[{"start.bookmarks", item.id}];
                    definition = *widget.definition;
                    definition.spriteName = widget.spriteName;
                    definition.frame = selectedBookmark ? 2 : 1;
                    widget.definition = &definition;
                }
                widget.listName = "start.bookmarks";
                widget.listIndex = static_cast<int>(index);
                widget.listItemId = item.id;
                widget.enabled = widget.enabled && list.enabled;
                widget.zOrder += list.zOrder;
                widget.hasClipRect = true;
                widget.clipRect = rowClip;
                widgets.push_back(std::move(widget));
            }
            for (auto& command : text)
            {
                command.zOrder += list.zOrder;
                command.hasClipRect = true;
                command.clipRect = rowClip;
                commands.push_back(std::move(command));
            }
        }
        const auto* countries = data.FindList("start.countries");
        const auto* shield = Interpreter().FindTemplate("shield");
        const auto* position = Interpreter().FindPosition("shield_position");
        const auto* offset = Interpreter().FindPosition("shield_offset");
        const auto selected = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
            return widget.visible && widget.definition && widget.definition->name == "player_shield";
        });
        if (!countries || !shield || !position || !offset || selected == widgets.end())
            throw std::runtime_error("native lobby shield template/anchors missing");
        const auto nativeShield = *selected;
        const int count = static_cast<int>(countries->items.size());
        for (int index = 0; index < count; ++index)
        {
            auto& definition = startDefinitions_[{"start.countries", countries->items[index].id}];
            definition = *shield;
            definition.actions.onClick = "app.start_country";
            gui::GuiResolvedWidget widget = nativeShield;
            widget.definition = &definition;
            widget.transform = definition.transform;
            widget.rect.x = viewport_.width / 2 + position->x + (index - count / 2) * offset->x + definition.rect.x;
            widget.rect.y = viewport_.height + position->y + index * offset->y + definition.rect.y;
            widget.enabled = data.ResolveBool("app.idle");
            widget.listName = "start.countries";
            widget.listIndex = index;
            widget.listItemId = countries->items[index].id;
            widget.order = widgets.size();
            widget.hasClipRect = false;
            widgets.push_back(std::move(widget));
        }
    }

    void AppendConsoleEntries(std::vector<presentation::gui::GuiResolvedWidget>& widgets,
        std::vector<presentation::gui::GuiTextCommand>& commands)
    {
        namespace gui = presentation::gui;
        const auto found = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
            return widget.visible && widget.definition && widget.definition->name == "console_list";
        });
        if (found == widgets.end()) return;
        const auto list = *found;
        const auto* model = data.FindList(list.definition->dataSource.empty() ? "console.lines" : list.definition->dataSource);
        if (!model || model->items.empty()) return;
        auto context = Context(data);
        const auto* entry = Interpreter().FindWindow("console_entry_wnd", context);
        if (!entry || entry->rect.height <= 0)
            throw std::runtime_error("native console_entry_wnd is missing or has no row height");
        const auto intersect = [](const gui::GuiRect& first, const gui::GuiRect& second) {
            const int left = std::max(first.x, second.x), top = std::max(first.y, second.y);
            return gui::GuiRect{left, top, std::max(0, std::min(first.x + first.width, second.x + second.width) - left),
                std::max(0, std::min(first.y + first.height, second.y + second.height) - top)};
        };
        const auto viewport = list.hasClipRect ? intersect(list.rect, list.clipRect) : list.rect;
        if (viewport.width <= 0 || viewport.height <= 0) return;
        const std::int64_t spacing = std::max(0, list.definition->spacing);
        const std::int64_t step = static_cast<std::int64_t>(entry->rect.height) + spacing;
        if (step > std::numeric_limits<int>::max()
            || model->items.size() > static_cast<std::size_t>(std::numeric_limits<int>::max() / step))
            throw std::runtime_error("native console list exceeds its coordinate range");
        const std::int64_t contentHeight = static_cast<std::int64_t>(model->items.size()) * step - spacing;
        const std::int64_t scroll = std::max<std::int64_t>(0, contentHeight - list.rect.height);
        const auto first = static_cast<std::size_t>(scroll / step);
        for (std::size_t index = first; index < model->items.size(); ++index)
        {
            const auto& item = model->items[index];
            const auto top = static_cast<int>(list.rect.y + static_cast<std::int64_t>(index) * step - scroll);
            if (top >= viewport.y + viewport.height) break;
            auto rowContext = context;
            rowContext.windowOffsetX = list.rect.x;
            rowContext.windowOffsetY = top;
            rowContext.textResolver = [&, original = context.textResolver](std::string_view key) {
                if (key == "item.text")
                {
                    const auto* value = item.Find("text");
                    return value ? gui::GuiDataValueToText(*value) : item.text;
                }
                constexpr std::string_view prefix = "item.fields.";
                if (key.substr(0, prefix.size()) == prefix)
                {
                    const auto* value = item.Find(key.substr(prefix.size()));
                    return value ? gui::GuiDataValueToText(*value) : std::string{};
                }
                return original ? original(key) : std::string{};
            };
            auto rowWidgets = Interpreter().ResolveWindowLayout(entry->name, rowContext);
            auto rowText = Interpreter().BuildTextCommands(entry->name, rowContext);
            for (auto& widget : rowWidgets)
            {
                widget.clipRect = widget.hasClipRect ? intersect(widget.clipRect, viewport) : viewport;
                widget.hasClipRect = true;
                const auto visible = intersect(widget.rect, widget.clipRect);
                widget.visible = widget.visible && visible.width > 0 && visible.height > 0;
                widget.enabled = widget.enabled && list.enabled;
                widget.zOrder += list.zOrder;
                widget.listName = list.definition->name;
                widget.listIndex = static_cast<int>(index);
                widget.listItemId = item.id;
                widgets.push_back(std::move(widget));
            }
            for (auto& command : rowText)
            {
                command.clipRect = command.hasClipRect ? intersect(command.clipRect, viewport) : viewport;
                command.hasClipRect = true;
                command.zOrder += list.zOrder;
                command.listName = list.definition->name;
                command.listIndex = static_cast<int>(index);
                command.listItemId = item.id;
                commands.push_back(std::move(command));
            }
        }
    }

    struct Texture { int width; int height; std::vector<std::uint8_t> rgba; };
    void Dispatch(const std::vector<presentation::gui::GuiActionEvent>& events)
    {
        using Phase = presentation::gui::GuiActionPhase;
        for (const auto& event : events)
            if (action && (event.phase == Phase::Click || event.phase == Phase::DragStart
                || event.phase == Phase::Drag || event.phase == Phase::DragEnd)) action(event);
    }
    void Upload(const std::string& name, const Texture& texture)
    {
        std::string message;
        if (!renderer_.UploadTexture(name, texture.width, texture.height, texture.rgba, message, linearFontPages_.count(name) != 0)) throw std::runtime_error(message);
    }
    bool TextureSize(std::string_view name, int& width, int& height, const std::string& textureFile = {})
    {
        const std::string key(name);
        auto found = textures_.find(key);
        if (found == textures_.end())
        {
            auto path = textureFile.empty() ? Interpreter().ResolveTexture(key, "Dillen-Game/presentation")
                : Interpreter().ResolveAssetPath(textureFile, "Dillen-Game/presentation");
            if (path.empty()) return false;
            Texture texture;
            if (path.extension() == ".tga" || path.extension() == ".TGA")
            {
                auto image = presentation::LoadTga(path.string());
                if (!image) throw std::runtime_error(path.string() + ": " + image.message);
                texture = {static_cast<int>(image.width), static_cast<int>(image.height), std::move(image.rgba)};
            }
            else
            {
                auto image = presentation::LoadDds(path.string());
                if (!image) throw std::runtime_error(path.string() + ": " + image.message);
                texture = {static_cast<int>(image.width), static_cast<int>(image.height), std::move(image.rgba)};
            }
            found = textures_.emplace(key, std::move(texture)).first;
            if (renderer_.IsOpen()) Upload(key, found->second);
        }
        width = found->second.width;
        height = found->second.height;
        return true;
    }
    presentation::GuiAssetCatalog assets_;
    std::vector<presentation_contract::PresentationAsset> fontAssets_;
    std::set<std::string> styles_;
    std::string repertoire_;
    std::uint64_t textRevision_ = 0;
    FontBackend fonts_;
    presentation::gl::GuiRenderer renderer_;
    std::map<std::string, Texture> textures_;
    std::map<std::string, presentation::GuiButtonStateEffect> effects_;
    struct MaskedComposite { int width, height, frameWidth, frameHeight; double offsetX, offsetY; };
    std::map<std::string, MaskedComposite> maskedComposites_;
    std::map<std::filesystem::path, MaskedSpriteImage> maskedImages_;
    std::map<std::string, MaskedSpriteEffect> maskedEffects_;
    std::vector<presentation::gui::GuiWindowRuntime> windows_;
    presentation::gui::GuiRuntimeInputState input_;
    presentation::gui::GuiEventRouter router_;
    std::vector<presentation::gui::GuiResolvedWidget> widgets_;
    std::vector<presentation::gui::GuiResolvedWidget> interactive_;
    std::vector<presentation::gui::GuiTextCommand> commands_;
};

}
