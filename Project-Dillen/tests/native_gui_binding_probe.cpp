#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

#include "dds_image.hpp"
#include "gui_data.hpp"
#include "gui_condition_groups.hpp"
#include "gui_draw_list.hpp"
#include "gui_runtime.hpp"
#include "gui_text_layout.hpp"
#include "package_content_digest.hpp"
#include "syntax_parser.hpp"
#include "masked_sprite.hpp"
#include "image_binding.hpp"

namespace {

namespace gui = dillen::presentation::gui;

void Require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

void CheckMaskedSpriteComposition()
{
    namespace graphics = dillen::presentation;
    const std::filesystem::path root = "Dillen-Game/presentation";
    std::string message;
    graphics::MaskedSpriteOptions options;
    Require(graphics::LoadMaskedSpriteEffect(root / "gfx/FX/maskedflag.fx", options.effect, message), message);
    Require(static_cast<bool>(options.effect) && !options.effect.GreyDown(), "native masked FX was not validated");
    graphics::MaskedSpriteEffect greyEffect;
    Require(graphics::LoadMaskedSpriteEffect(root / "gfx/FX/maskedflag_greydown.fx", greyEffect, message), message);
    Require(greyEffect.GreyDown(), "greydown masked FX lost its distinct state semantics");
    std::ifstream input(root / "gfx/FX/maskedflag.fx", std::ios::binary);
    Require(static_cast<bool>(input), "native masked FX source missing");
    const std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    std::string unixSource;
    for (std::size_t index = 0; index < bytes.size(); ++index)
        if (bytes[index] != '\r' || index + 1 == bytes.size() || bytes[index + 1] != '\n')
            unixSource.push_back(bytes[index]);
    std::string windowsSource;
    for (const auto character : unixSource)
    {
        if (character == '\n') windowsSource.push_back('\r');
        windowsSource.push_back(character);
    }
    graphics::MaskedSpriteEffect compiled;
    Require(graphics::CompileMaskedSpriteEffect(unixSource, compiled, message)
        && compiled.digest == options.effect.digest, "LF masked FX changed validated semantics");
    Require(graphics::CompileMaskedSpriteEffect(windowsSource, compiled, message)
        && compiled.digest == options.effect.digest, "CRLF masked FX changed validated semantics");
    const auto assignment = unixSource.find("OutColor.a = MaskColor.a;");
    Require(assignment != std::string::npos, "native masked FX alpha assignment missing");
    unixSource.replace(assignment, std::string("OutColor.a = MaskColor.a;").size(), "OutColor.a = 1.0;");
    Require(!graphics::CompileMaskedSpriteEffect(unixSource, compiled, message) && !compiled
        && message.find("gui.masked_effect_unsupported") != std::string::npos,
        "altered masked FX was accepted or retained a previously valid effect");

    const auto solid = [](std::uint32_t width, std::uint32_t height, std::array<std::uint8_t, 4> colour) {
        graphics::MaskedSpriteImage image;
        image.width = width; image.height = height;
        image.rgba.resize(static_cast<std::size_t>(width) * height * 4);
        for (std::size_t offset = 0; offset < image.rgba.size(); offset += 4)
            std::copy(colour.begin(), colour.end(), image.rgba.begin() + offset);
        return image;
    };
    const auto pixel = [](const graphics::MaskedSpriteImage& image, std::uint32_t column, std::uint32_t row) {
        const auto offset = (static_cast<std::size_t>(row) * image.width + column) * 4;
        return std::array<std::uint8_t, 4>{image.rgba.at(offset), image.rgba.at(offset + 1),
            image.rgba.at(offset + 2), image.rgba.at(offset + 3)};
    };
    auto frame = solid(1, 1, {0, 0, 0, 0});
    const auto mask = solid(1, 1, {11, 22, 33, 128});
    const auto source = solid(1, 1, {180, 60, 30, 0});
    const auto cutout = graphics::ComposeMaskedSprite(frame, mask, source, options);
    Require(cutout && pixel(cutout, 0, 0) == std::array<std::uint8_t, 4>{180, 60, 30, 128},
        "masked sprite must use source RGB and mask alpha, ignoring source alpha and mask RGB");
    frame = solid(1, 1, {10, 200, 240, 128});
    const auto layered = graphics::ComposeMaskedSprite(frame, mask, source, options);
    Require(layered && pixel(layered, 0, 0) == std::array<std::uint8_t, 4>{67, 153, 170, 192},
        "frame must alpha-composite over the masked flag, not under it or replace its alpha");
    frame = solid(1, 1, {10, 200, 240, 255});
    auto stateOptions = options;
    stateOptions.state = gui::GuiVisualState::Over;
    const auto framedHover = graphics::ComposeMaskedSprite(frame, mask, source, stateOptions);
    Require(framedHover && framedHover.rgba == frame.rgba, "flag hover recoloured the opaque frame");
    stateOptions.effect = greyEffect;
    stateOptions.state = gui::GuiVisualState::Down;
    const auto grey = graphics::ComposeMaskedSprite(solid(1, 1, {0, 0, 0, 0}), mask, source, stateOptions);
    Require(grey && grey.rgba[0] == grey.rgba[1] && grey.rgba[1] == grey.rgba[2] && grey.rgba[3] == 128,
        "greydown state did not preserve the mask alpha while grayscaling the flag");

    const auto centered = graphics::ComposeMaskedSprite(solid(4, 4, {0, 0, 0, 0}),
        solid(2, 2, {255, 255, 255, 255}), source, options);
    Require(centered && centered.width == 4 && centered.height == 4 && centered.offsetX == 0 && centered.offsetY == 0,
        "smaller mask changed frame dimensions or layout origin");
    for (std::uint32_t row = 0; row < 4; ++row)
        for (std::uint32_t column = 0; column < 4; ++column)
            Require(pixel(centered, column, row) == (column >= 1 && column <= 2 && row >= 1 && row <= 2
                ? std::array<std::uint8_t, 4>{180, 60, 30, 255} : std::array<std::uint8_t, 4>{0, 0, 0, 0}),
                "smaller mask was stretched or not centered inside the frame");
    const auto expanded = graphics::ComposeMaskedSprite(solid(2, 2, {0, 200, 0, 255}),
        solid(4, 4, {255, 255, 255, 255}), source, options);
    Require(expanded && expanded.width == 4 && expanded.height == 4 && expanded.offsetX == -1 && expanded.offsetY == -1,
        "larger mask was cropped or its frame-relative offset was lost");
    for (std::uint32_t row = 0; row < 4; ++row)
        for (std::uint32_t column = 0; column < 4; ++column)
            Require(pixel(expanded, column, row) == (column >= 1 && column <= 2 && row >= 1 && row <= 2
                ? std::array<std::uint8_t, 4>{0, 200, 0, 255} : std::array<std::uint8_t, 4>{180, 60, 30, 255}),
                "smaller frame was stretched instead of centered over the larger mask");

    auto asymmetric = solid(3, 2, {0, 0, 0, 0});
    for (std::size_t index = 0; index < 6; ++index) asymmetric.rgba[index * 4] = static_cast<std::uint8_t>((index + 1) * 10);
    auto markedFrame = solid(3, 2, {0, 0, 0, 0});
    markedFrame.rgba[2] = 255; markedFrame.rgba[3] = 255;
    auto rotatedOptions = options;
    rotatedOptions.rotationRadians = -1.5708;
    const auto rotated = graphics::ComposeMaskedSprite(markedFrame, solid(3, 2, {0, 0, 0, 255}), asymmetric, rotatedOptions);
    Require(rotated && rotated.width == 2 && rotated.height == 3 && rotated.offsetX == 0.5 && rotated.offsetY == -0.5
        && rotated.rgba == std::vector<std::uint8_t>{40, 0, 0, 255, 0, 0, 255, 255,
            50, 0, 0, 255, 20, 0, 0, 255, 60, 0, 0, 255, 30, 0, 0, 255},
        "native -1.5708 radians must turn clockwise after Y-up projection, including the frame");
    rotatedOptions.rotationRadians = 1.5708;
    const auto counterclockwise = graphics::ComposeMaskedSprite(markedFrame, solid(3, 2, {0, 0, 0, 255}), asymmetric, rotatedOptions);
    Require(counterclockwise && counterclockwise.width == 2 && counterclockwise.height == 3
        && counterclockwise.rgba == std::vector<std::uint8_t>{30, 0, 0, 255, 60, 0, 0, 255,
            20, 0, 0, 255, 50, 0, 0, 255, 0, 0, 255, 255, 40, 0, 0, 255},
        "native positive quarter turn used screen-space instead of Y-up rotation");
    for (const double angle : {-1.5708, 1.5708, 3.141592653589793})
    {
        rotatedOptions.rotationRadians = angle;
        const auto unsupportedGeometry = graphics::ComposeMaskedSprite(markedFrame, mask, source, rotatedOptions);
        Require(!unsupportedGeometry && unsupportedGeometry.rgba.empty()
            && unsupportedGeometry.message == "gui.masked_rotation_unsupported: nonzero rotation requires equal frame and mask dimensions",
            "unequal frame/mask rotation guessed an unsupported shared pivot");
    }
    const auto missing = graphics::ComposeMaskedSprite(frame, mask, {}, options);
    Require(!missing && missing.rgba.empty() && missing.message.find("gui.masked_source_invalid") != std::string::npos,
        "missing explicit flag source drew a frame-only substitute");
    auto limited = options;
    limited.maxOutputPixels = 5;
    const auto overBudget = graphics::ComposeMaskedSprite(markedFrame, mask, source, limited);
    Require(!overBudget && overBudget.rgba.empty() && overBudget.message == "gui.masked_image_budget_exceeded",
        "masked sprite ignored its output pixel budget");
    auto unvalidated = options;
    unvalidated.effect = {};
    Require(!graphics::ComposeMaskedSprite(frame, mask, source, unvalidated), "masked sprite accepted an unvalidated shader");
    rotatedOptions.rotationRadians = 0.3;
    const auto unsupportedRotation = graphics::ComposeMaskedSprite(frame, mask, source, rotatedOptions);
    Require(!unsupportedRotation && unsupportedRotation.message.find("gui.masked_rotation_unsupported") != std::string::npos,
        "unsupported native rotation was silently rounded to a quarter turn");

    gui::GuiInterpreter interpreter;
    Require(interpreter.LoadFile(root / "interface/core.gfx", message), message);
    const auto nativeSource = graphics::LoadMaskedSpriteImage(interpreter.ResolveAssetPath("gfx/flags/CHI.tga", root));
    Require(static_cast<bool>(nativeSource), nativeSource.message);
    for (const auto* name : {"GFX_thinshield", "GFX_largeshield", "GFX_minishield"})
    {
        const auto* sprite = interpreter.FindSprite(name);
        Require(sprite && !sprite->maskFile.empty(), std::string("native masked sprite missing: ") + name);
        const auto nativeFrame = graphics::LoadMaskedSpriteImage(interpreter.ResolveTexture(name, root));
        const auto nativeMask = graphics::LoadMaskedSpriteImage(interpreter.ResolveAssetPath(sprite->maskFile, root));
        Require(static_cast<bool>(nativeFrame), nativeFrame.message);
        Require(static_cast<bool>(nativeMask), nativeMask.message);
        const bool thin = std::string_view(name) == "GFX_thinshield";
        const bool mini = std::string_view(name) == "GFX_minishield";
        Require(nativeFrame.width == (thin ? 66u : mini ? 32u : 128u) && nativeFrame.height == (thin ? 51u : mini ? 32u : 128u)
            && nativeMask.width == (thin ? 66u : mini ? 40u : 64u) && nativeMask.height == (thin ? 51u : mini ? 26u : 64u),
            std::string("native decoded frame/mask dimensions changed: ") + name);
        graphics::MaskedSpriteOptions nativeOptions;
        Require(graphics::LoadMaskedSpriteEffect(interpreter.ResolveAssetPath(sprite->effectFile, root), nativeOptions.effect, message), message);
        const auto composed = graphics::ComposeMaskedSprite(nativeFrame, nativeMask, nativeSource, nativeOptions);
        Require(composed && composed.width == std::max(nativeFrame.width, nativeMask.width)
            && composed.height == std::max(nativeFrame.height, nativeMask.height)
            && composed.offsetX == (mini ? -4.0 : 0.0) && composed.offsetY == 0.0,
            std::string("native decoded sprite failed composition: ") + name);
        nativeOptions.rotationRadians = -1.5708;
        const auto turned = graphics::ComposeMaskedSprite(nativeFrame, nativeMask, nativeSource, nativeOptions);
        if (!thin)
        {
            Require(!turned && turned.rgba.empty()
                && turned.message == "gui.masked_rotation_unsupported: nonzero rotation requires equal frame and mask dimensions",
                std::string("native unequal frame/mask rotation was silently accepted: ") + name);
            continue;
        }
        Require(turned && turned.width == composed.height && turned.height == composed.width
            && turned.offsetX == (static_cast<double>(nativeFrame.width) - turned.width) * 0.5
            && turned.offsetY == (static_cast<double>(nativeFrame.height) - turned.height) * 0.5,
            std::string("native decoded sprite lost rotated layout offsets: ") + name);
        for (std::uint32_t row = 0; row < composed.height; ++row)
            for (std::uint32_t column = 0; column < composed.width; ++column)
                Require(pixel(composed, column, row) == pixel(turned, composed.height - 1 - row, column),
                    std::string("native decoded flag/frame did not rotate clockwise after Y-up projection: ") + name);
    }
}

void CheckWidgetBindingPaths()
{
    gui::GuiInterpreter interpreter;
    std::string message;
    Require(interpreter.LoadSource("binding_paths.gui", R"(
        guiTypes = { windowType = { name = root size = { x = 600 y = 400 }
            textBoxType = { name = unique text = original }
            windowType = { name = primary position = { x = 10 y = 20 }
                guiButtonType = { name = exit position = { x = 3 y = 4 } size = { x = 50 y = 25 } }
            }
            windowType = { name = secondary guiButtonType = { name = exit } }
            windowType = { name = duplicate_parent guiButtonType = { name = exit } }
            windowType = { name = duplicate_parent guiButtonType = { name = other } }
            windowType = { name = duplicate_leaf
                guiButtonType = { name = exit } guiButtonType = { name = exit }
            }
        } }
    )", message), message);
    const auto originalWindowCount = interpreter.Windows().size();
    Require(interpreter.LoadSource("valid_binding_paths.gui", R"(
        guiBindings = { windowBinding = { name = root
            widgetBinding = { name = unique textSource = title tooltipSource = title.details }
            widgetBinding = { name = exit path = primary/exit onClick = chosen }
        } }
    )", message), message);
    const auto* root = interpreter.FindWindow("root");
    Require(root && root->children.size() == 6 && interpreter.Windows().size() == originalWindowCount,
        "path binding changed the native tree or registered extra windows");
    Require(root->children[0].textSource == "title" && root->children[0].tooltipSource == "title.details"
        && root->children[1].children[0].actions.onClick == "chosen"
        && root->children[2].children[0].actions.onClick.empty()
        && interpreter.FindWindow("primary")->children[0].actions.onClick.empty(),
        "path binding did not target only the original root subtree");
    Require(root->children[1].rect.x == 10 && root->children[1].rect.y == 20
        && root->children[1].children[0].rect.x == 3 && root->children[1].children[0].rect.y == 4
        && root->children[1].children[0].rect.width == 50 && root->children[1].children[0].rect.height == 25,
        "path binding changed original parent or child geometry");
    for (const auto* invalid : {
        "name = exit onClick = changed",
        "name = absent onClick = changed",
        "name = exit path = exit onClick = changed",
        "name = exit path = primary/absent onClick = changed",
        "name = wrong path = primary/exit onClick = changed",
        "path = primary/exit onClick = changed",
        "name = exit path = duplicate_parent/exit onClick = changed",
        "name = exit path = duplicate_leaf/exit onClick = changed",
        "name = exit path = PRIMARY/exit onClick = changed",
        "name = exit path = \"\" onClick = changed",
        "name = exit path = /primary/exit onClick = changed",
        "name = exit path = primary/exit/ onClick = changed",
        "name = exit path = primary//exit onClick = changed",
        "name = exit path = ./primary/exit onClick = changed",
        "name = exit path = primary/../primary/exit onClick = changed",
        "name = exit path = { primary/exit } onClick = changed",
        "name = exit path = primary/exit path = secondary/exit onClick = changed",
        "name = exit path = primary/exit position = { x = 99 y = 99 }"})
    {
        const std::string source = std::string(R"(guiBindings = {
            windowBinding = { name = root visibleWhen = changed
                widgetBinding = { name = unique textSource = changed }
                widgetBinding = { name = exit path = primary/exit onClick = changed }
            }
            windowBinding = { name = root widgetBinding = { )") + invalid + " } } }";
        Require(!interpreter.LoadSource("invalid_binding_path.gui", source, message) && !message.empty(),
            std::string("invalid or ambiguous path binding accepted: ") + invalid);
        Require(interpreter.FindWindow("root") == root && root->visibleWhen.empty()
            && root->children[0].textSource == "title" && root->children[1].children[0].actions.onClick == "chosen"
            && root->children[2].children[0].actions.onClick.empty()
            && interpreter.Windows().size() == originalWindowCount,
            "failed path binding partially committed this or an earlier window binding");
    }
    Require(interpreter.LoadFile("Dillen-Game/presentation/interface/temp_frontend.gui", message), message);
    Require(interpreter.LoadSource("native_root_path.gui", R"(
        guiBindings = { windowBinding = { name = country_selection_panel
            widgetBinding = { name = exit_button path = mainmenu_panel/exit_button onClick = native.quit }
        } }
    )", message), message);
    const auto* nativeRoot = interpreter.FindWindow("country_selection_panel");
    const auto nativeMenu = std::find_if(nativeRoot->children.begin(), nativeRoot->children.end(),
        [](const auto& child) { return child.name == "mainmenu_panel"; });
    Require(nativeMenu != nativeRoot->children.end(), "native main menu subtree is missing");
    const auto nativeExit = std::find_if(nativeMenu->children.begin(), nativeMenu->children.end(),
        [](const auto& child) { return child.name == "exit_button"; });
    Require(nativeExit != nativeMenu->children.end() && nativeExit->actions.onClick == "native.quit",
        "path binding missed the actual native main menu exit button");
}

void CheckSpriteSizingPolicies()
{
    gui::GuiInterpreter interpreter;
    std::string message;
    for (const auto* file : {"core.gfx", "eu3dialog.gfx", "province_interface.gfx"})
        Require(interpreter.LoadFile(std::string("Dillen-Game/presentation/interface/") + file, message), message);
    Require(interpreter.LoadSource("sprite_sizing.gui", R"(
        guiTypes = { windowType = { name = sizing size = { x = 500 y = 400 }
            iconType = { name = default_slot spriteType = GFX_event_no_image
                spriteSource = image spriteValuePrefix = GFX_provinceview_ }
            iconType = { name = declared_slot spriteType = GFX_event_no_image spriteSizing = declared
                spriteSource = image spriteValuePrefix = GFX_provinceview_ }
            iconType = { name = selected_slot spriteType = GFX_event_no_image spriteSizing = selected
                spriteSource = image spriteValuePrefix = GFX_provinceview_ }
            iconType = { name = source_only spriteSource = image spriteValuePrefix = GFX_provinceview_ }
            iconType = { name = authored_slot spriteType = GFX_event_no_image spriteSizing = selected
                spriteSource = image spriteValuePrefix = GFX_provinceview_ size = { x = 80 y = 40 } }
        } }
    )", message), message);
    gui::GuiLayoutContext context;
    std::string selected = "industry";
    int reads = 0;
    context.textResolver = [&](std::string_view source) {
        Require(source == "image", "sprite sizing changed the declared source");
        ++reads;
        return selected;
    };
    context.textureSize = [&](std::string_view name, int& width, int& height) {
        const auto image = dillen::presentation::LoadDds(
            interpreter.ResolveTexture(std::string(name), "Dillen-Game/presentation").string());
        Require(static_cast<bool>(image), image.message);
        width = static_cast<int>(image.width);
        height = static_cast<int>(image.height);
        return true;
    };
    const auto verify = [&](bool hasSelection) {
        reads = 0;
        const auto widgets = interpreter.ResolveWindowLayout("sizing", context);
        Require(reads == 5 && widgets.size() == 6, "sizing policy resolved dynamic sources more than once");
        for (const auto& widget : widgets)
        {
            const auto& definition = *widget.definition;
            if (definition.type == gui::WidgetType::Window) continue;
            int width = 224, height = 342;
            if (definition.name == "authored_slot") { width = 80; height = 40; }
            else if (hasSelection && (definition.name == "selected_slot" || definition.name == "source_only"))
            { width = 36; height = 24; }
            else if (!hasSelection && definition.name == "source_only") { width = 0; height = 0; }
            Require(widget.rect.width == width && widget.rect.height == height,
                "wrong intrinsic sizing policy for " + definition.name);
            Require(widget.spriteName == (hasSelection ? "GFX_provinceview_industry" : ""),
                "sizing policy changed selected sprite rendering or empty-source fallback");
        }
    };
    verify(true);
    for (const auto* invalid : {"unknown", "\"\"", "{ selected }"})
    {
        const auto source = std::string(R"(guiBindings = { windowBinding = { name = sizing
            widgetBinding = { name = default_slot spriteSizing = selected }
            widgetBinding = { name = declared_slot spriteSizing = )") + invalid + " } } }";
        Require(!interpreter.LoadSource("invalid_sprite_sizing.gui", source, message) && !message.empty(),
            "invalid sprite sizing policy was accepted");
        verify(true);
    }
    selected.clear();
    verify(false);
}

void CheckProvincePanelDeclarations()
{
    const auto read = [](const char* path) {
        std::ifstream input(path, std::ios::binary);
        Require(static_cast<bool>(input), std::string("missing province declaration: ") + path);
        return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    };
    const auto child = [](const dillen::syntax::Node& node, std::string_view key) -> const dillen::syntax::Node& {
        const dillen::syntax::Node* found = nullptr;
        for (const auto& entry : node.entries)
            if (entry.key && entry.key->text == key)
            {
                Require(!found && entry.value, "duplicate or empty province declaration field: " + std::string(key));
                found = entry.value.get();
            }
        Require(found != nullptr, "missing province declaration field: " + std::string(key));
        return *found;
    };
    const auto source = read("Dillen-Game/presentation/player_province/assets/view.dasset");
    const auto parsed = dillen::syntax::ParseStructuredText(source);
    Require(parsed.Succeeded(), "province view declaration is not valid structured text");
    const auto& properties = child(child(parsed.document.root, "presentation_asset"), "properties");
    Require(child(properties, "adjacent_template").scalar.text == "adj_member"
        && child(properties, "adjacent_path").scalar.text == "adj"
        && child(properties, "core_template").scalar.text == "prov_claims_entry"
        && child(properties, "cores_path").scalar.text == "claims",
        "province adjacency or core bindings no longer target their actual native slots");
    Require(child(properties, "adjacent_action").scalar.text == "province.select"
        && child(properties, "hide_controller_when_owner").scalar.text == "yes",
        "province selection action or duplicate-controller flag policy is missing");
    Require(child(properties, "picture_path").scalar.text == "terrain"
        && child(properties, "picture_directory").scalar.text == "gfx/interface/prov_pictures"
        && child(properties, "picture_prefix").scalar.text == "provimg_"
        && child(properties, "picture_extension").scalar.text == ".dds"
        && child(properties, "picture_fit").scalar.text == "cover"
        && child(properties, "terrain_query").scalar.text == "province.terrain"
        && child(properties, "terrain_sprite_prefix").scalar.text == "GFX_terrainimg_",
        "province picture must use its original slot and an explicit source-ID resource rule");
    const int filled = std::stoi(std::string(child(properties, "filled_level_frame").scalar.text));
    Require(child(properties, "empty_level_visible").scalar.text == "no",
        "unbuilt levels must hide the marker and expose the original empty slot");
    const auto marker = dillen::presentation::LoadDds("Dillen-Game/presentation/gfx/interface/prov_building_plupp.dds");
    Require(marker && marker.width == 48 && marker.height == 16 && filled == 1,
        "native level marker declaration or DDS frame layout changed");
    const auto green = [&](int frame) {
        const auto offset = (8 * marker.width + (frame - 1) * 16 + 8) * 4;
        return marker.rgba[offset + 1] > marker.rgba[offset] + 25
            && marker.rgba[offset + 1] > marker.rgba[offset + 2] + 25;
    };
    Require(green(filled), "built levels must retain the green native frame");
    const auto queriesSource = read("Dillen-Game/presentation/player_province/assets/values.dasset");
    const auto queriesParsed = dillen::syntax::ParseStructuredText(queriesSource);
    Require(queriesParsed.Succeeded(), "province queries are not valid structured text");
    const auto keyedContent = [](const auto& self, const dillen::syntax::Node& node) -> bool {
        for (const auto& entry : node.entries)
            if (!entry.key || !entry.value || !self(self, *entry.value)) return false;
        return true;
    };
    Require(keyedContent(keyedContent, queriesParsed.document.root),
        "presentation query content must contain keyed entries, never bare relation lists");
    const auto& queries = child(child(queriesParsed.document.root, "presentation_asset"), "queries");
    for (const auto* name : {"province.adjacent_borders", "province.adjacent_connections",
            "province.adjacent_border_surfaces", "province.adjacent_connection_surfaces"})
    {
        const bool surface = std::string_view(name).find("_surfaces") != std::string_view::npos;
        const bool border = std::string_view(name).find("_border") != std::string_view::npos;
        const dillen::syntax::Node* adjacent = nullptr;
        for (const auto& entry : queries.entries)
            if (entry.value && child(*entry.value, "name").scalar.text == name)
            {
                Require(!adjacent, "duplicate adjacency query identity");
                adjacent = entry.value.get();
            }
        Require(adjacent && child(*adjacent, "cardinality").scalar.text == "many"
            && child(*adjacent, "component_field").scalar.text == (surface ? "is_sea" : "source_id")
            && child(*adjacent, "missing").scalar.text == "fault",
            "adjacency must use authoritative source IDs and preserve missing-field faults");
        const auto& relation = child(child(child(*adjacent, "scope"), "steps"), "relation");
        Require(child(relation, "direction").scalar.text == "both", "adjacency lost reverse border endpoints");
        Require(child(relation, "type").scalar.text == (border
                ? "dillen.map.borders" : "dillen.map.connection"),
            "adjacency must use separate single-type queries for the authoritative relations");
    }
}

void CheckNativeProvincePictures()
{
    namespace graphics = dillen::presentation;
    const std::filesystem::path root = "Dillen-Game/presentation";
    std::vector<std::filesystem::path> photos;
    for (const auto& entry : std::filesystem::directory_iterator(root / "gfx/interface/prov_pictures"))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".dds") continue;
        const auto stem = entry.path().stem().string();
        Require(stem.rfind("provimg_", 0) == 0 && stem.size() > 8 && stem[8] != '0'
            && std::all_of(stem.begin() + 8, stem.end(), [](char digit) { return digit >= '0' && digit <= '9'; }),
            "province photo is not named by a positive source ID: " + entry.path().string());
        const auto image = dillen::presentation::LoadDds(entry.path().string());
        Require(image && image.width > 0 && image.height > 0,
            "province photo failed actual DDS decoding: " + entry.path().string() + ": " + image.message);
        photos.push_back(entry.path());
    }
    std::sort(photos.begin(), photos.end());
    Require(photos.size() >= 2, "new province pictures are missing");
    gui::GuiInterpreter interpreter;
    std::string message;
    Require(interpreter.LoadFile(root / "interface/province_interface.gfx", message), message);
    Require(interpreter.LoadFile(root / "interface/province_interface.gui", message), message);
    for (const auto* category : {"ocean", "mountain", "forest", "woods", "marsh", "plains", "urban", "hills", "jungle", "desert", "arctic"})
    {
        const auto sprite = std::string("GFX_terrainimg_") + category;
        Require(interpreter.FindSprite(sprite) != nullptr, "missing native terrain GFX: " + sprite);
        const auto path = interpreter.ResolveTexture(sprite, root);
        const auto image = dillen::presentation::LoadDds(path.string());
        Require(image && image.width == 256 && image.height == 152,
            "native terrain GFX must resolve to its real 256x152 texture: " + path.string());
        if (std::string_view(category) == "mountain")
            Require(path.filename() == "prov_terrain_mountains.dds", "terrain filename was guessed instead of resolved through GFX");
    }
    gui::GuiLayoutContext layout;
    layout.hasRootClientRect = true;
    layout.rootClientRect = {0, 0, 1600, 900};
    layout.orientationUsesParentOrigin = true;
    layout.textureSize = [&](std::string_view name, int& width, int& height) {
        if (name != "GFX_terrainimg_plains") return false;
        const auto image = dillen::presentation::LoadDds(interpreter.ResolveTexture(std::string(name), root).string());
        if (!image) return false;
        width = static_cast<int>(image.width); height = static_cast<int>(image.height);
        return true;
    };
    auto widgets = interpreter.ResolveWindowLayout("province_view", layout);
    const auto found = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
        return widget.definition && widget.definition->name == "terrain";
    });
    Require(found != widgets.end() && found->rect.width == 256 && found->rect.height == 152,
        "province photo lost the native GUI/GFX rectangle");
    auto picture = *found;
    picture.hasClipRect = true;
    picture.clipRect = {0, 500, 256, 200};
    gui::WidgetDefinition overlayDefinition;
    overlayDefinition.type = gui::WidgetType::ColorBox;
    gui::GuiResolvedWidget overlay;
    overlay.definition = &overlayDefinition;
    overlay.visible = true;
    overlay.rect = {0, 660, 256, 16};
    overlay.order = picture.order + 1;
    gui::GuiDrawListContext context;
    context.textureSize = layout.textureSize;
    std::size_t loads = 0;
    const auto load = [&](const auto& path, int& width, int& height) {
        ++loads;
        const auto image = dillen::presentation::LoadDds(path.string());
        Require(static_cast<bool>(image), image.message);
        width = static_cast<int>(image.width); height = static_cast<int>(image.height);
        return path.generic_string();
    };
    for (const auto& path : {photos.front(), photos.back()})
    {
        gui::GuiDrawListReport report;
        const auto quads = graphics::BuildImageDrawList(interpreter, gui::BuildGuiRenderQueue({picture, overlay}, {}),
            context, {{picture, path, "cover"}}, load, report);
        Require(report.unresolvedTexture == 0 && quads.size() == 2 && quads.front().texture == path.generic_string()
            && quads.back().texture.empty(), "dynamic photo must replace, not cover later native overlays");
        const auto& photo = quads.front();
        Require(photo.destination.x == picture.rect.x && photo.destination.y == picture.rect.y
            && photo.destination.width == 256 && photo.destination.height == 152
            && photo.source.width == 256 && photo.source.height == 152 && photo.source.y == 14
            && photo.hasClip && photo.clip.y == picture.clipRect.y,
            "256x180 photos must preserve aspect and fill the native slot without moving its clip or overlays");
    }
    picture.visible = false;
    gui::GuiDrawListReport hiddenReport;
    const auto hidden = graphics::BuildImageDrawList(interpreter, gui::BuildGuiRenderQueue({picture}, {}),
        context, {{picture, photos.front(), "cover"}}, load, hiddenReport);
    Require(hidden.empty() && loads == 2, "hidden photo must not load or reuse the previous selection");
    std::cout << "province pictures: " << photos.size() << " DDS decoded; native slot, crop, layers and hidden selection passed\n";
}

void CheckNativeAdjacentSprites()
{
    std::ifstream input("Dillen-Game/presentation/player_province/assets/view.dasset", std::ios::binary);
    const std::string source{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    const auto parsed = dillen::syntax::ParseStructuredText(source);
    Require(parsed.Succeeded(), "native adjacency view declaration is invalid");
    const auto child = [](const dillen::syntax::Node& node, std::string_view key) -> const dillen::syntax::Node& {
        const dillen::syntax::Node* found = nullptr;
        for (const auto& entry : node.entries)
            if (entry.key && entry.key->text == key)
            {
                Require(!found && entry.value, "duplicate or missing adjacency declaration value");
                found = entry.value.get();
            }
        Require(found != nullptr, "missing adjacency declaration: " + std::string(key));
        return *found;
    };
    const auto& asset = child(parsed.document.root, "presentation_asset");
    const auto& properties = child(asset, "properties");
    Require(child(properties, "adjacent_sprite_source").scalar.text == "item.adjacent_sprite"
        && child(properties, "adjacency_source_format").scalar.text == "counted_adjacency_le32_v1",
        "adjacency source or native sprite binding contract changed");
    const auto path = std::filesystem::path("Dillen-Game") / child(properties, "adjacency_source").scalar.text;
    std::ifstream cache(path, std::ios::binary);
    Require(static_cast<bool>(cache), "declared adjacency type source is missing");
    const std::string bytes{std::istreambuf_iterator<char>(cache), std::istreambuf_iterator<char>()};
    Require(dillen::kernel::ComputeContentDigest(bytes) == child(properties, "adjacency_source_digest").scalar.text,
        "adjacency source bytes no longer match the declared type-source digest");
    const auto& content = child(asset, "content");
    struct Kind { const char* code; const char* surface; const char* sprite; const char* texture; const char* title; };
    const Kind kinds[] = {
        {"0", "land", "GFX_provinceview_passable", "adj_open.dds", "PV_PASSABLE"},
        {"0", "sea", "GFX_provinceview_ocean", "adj_ocean.dds", "PV_OCEAN"},
        {"1", "", "GFX_provinceview_strait", "adj_strait.dds", "PV_STRAIT"},
        {"2", "", "GFX_provinceview_river", "adj_river.dds", "PV_RIVER"},
        {"3", "", "GFX_provinceview_impassable", "adj_impassable.dds", ""}
    };
    gui::GuiInterpreter interpreter;
    std::string message;
    Require(interpreter.LoadFile("Dillen-Game/presentation/interface/province_interface.gfx", message), message);
    Require(interpreter.LoadFile("Dillen-Game/presentation/interface/province_interface.gui", message), message);
    Require(interpreter.LoadFile("Dillen-Game/presentation/player_province/assets/province_bindings.gui", message), message);
    gui::GuiWindowRuntime runtime;
    Require(runtime.Bind(interpreter, "adj_member"), "native adjacency row is missing");
    Require(runtime.Definition()->rect.width == 64 && runtime.Definition()->rect.height == 16,
        "adjacency row geometry changed");
    gui::GuiLayoutContext context;
    std::string selected;
    int sourceReads = 0;
    context.textResolver = [&](std::string_view key) {
        Require(key == "item.adjacent_sprite", "adjacency icon reads an undeclared source");
        ++sourceReads;
        return selected;
    };
    context.textureSize = [&](std::string_view name, int& width, int& height) {
        const auto image = dillen::presentation::LoadDds(interpreter.ResolveTexture(std::string(name), "Dillen-Game/presentation").string());
        Require(static_cast<bool>(image), image.message);
        width = static_cast<int>(image.width);
        height = static_cast<int>(image.height);
        return true;
    };
    const auto icon = [](const auto& widgets) -> const gui::GuiResolvedWidget& {
        const auto found = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
            return widget.definition && widget.definition->name == "adj_icon";
        });
        Require(found != widgets.end(), "native adjacency icon disappeared");
        return *found;
    };
    for (const auto& kind : kinds)
    {
        const dillen::syntax::Node* descriptor = nullptr;
        for (const auto& entry : content.entries)
        {
            if (!entry.key || entry.key->text != "adjacency_type" || !entry.value
                || child(*entry.value, "value").scalar.text != kind.code) continue;
            if (std::string_view(kind.surface).size() && child(*entry.value, "surface").scalar.text != kind.surface) continue;
            Require(!descriptor, "ambiguous adjacency type mapping");
            descriptor = entry.value.get();
        }
        Require(descriptor && child(*descriptor, "sprite").scalar.text == kind.sprite,
            "native adjacency type maps to the wrong sprite");
        if (std::string_view(kind.title).size())
            Require(child(*descriptor, "title").scalar.text == kind.title
                && child(*descriptor, "description").scalar.text == std::string(kind.title) + "_DESC",
                "adjacency tooltip lost its original CSV keys");
        selected = kind.sprite;
        sourceReads = 0;
        const auto widgets = runtime.ResolveLayout(context);
        const auto& resolved = icon(widgets);
        Require(sourceReads == 1 && resolved.spriteName == selected
            && resolved.rect.x == -3 && resolved.rect.y == -3 && resolved.rect.width == 24 && resolved.rect.height == 24,
            "adjacency sprite changed native geometry or was resolved more than once");
        Require(interpreter.ResolveTexture(selected, "Dillen-Game/presentation").filename() == kind.texture,
            "adjacency sprite no longer points to its original DDS");
        const auto text = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
            return widget.definition && widget.definition->name == "adj_text";
        });
        Require(text != widgets.end() && text->rect.x == 20 && text->rect.y == 3
            && text->rect.width == 55 && text->rect.height == 16,
            "adjacency click label moved from the native slot");
    }
    selected.clear();
    const auto missing = runtime.ResolveLayout(context);
    auto hidden = icon(missing);
    Require(hidden.spriteName.empty(), "missing adjacency type retained the previous row's sprite");
    hidden.visible = false;
    const std::vector<gui::GuiResolvedWidget> hiddenWidgets{hidden};
    Require(gui::BuildGuiRenderQueue(hiddenWidgets, {}).empty(),
        "an unavailable adjacency type must not display the native passable placeholder");
}

void CheckNativeBuildingSprites()
{
    gui::GuiInterpreter interpreter;
    std::string message;
    Require(interpreter.LoadFile("Dillen-Game/presentation/interface/province_interface.gfx", message), message);
    Require(interpreter.LoadFile("Dillen-Game/presentation/interface/province_interface.gui", message), message);
    Require(interpreter.LoadFile("Dillen-Game/presentation/player_province/assets/province_bindings.gui", message), message);
    gui::GuiWindowRuntime runtime;
    Require(runtime.Bind(interpreter, "building_member"), "native building template is missing");
    Require(runtime.Definition()->rect.width == 64 && runtime.Definition()->rect.height == 22,
        "building binding changed native row geometry");
    gui::GuiLayoutContext context;
    std::string selected;
    int sourceReads = 0;
    context.textResolver = [&](std::string_view key) {
        Require(key == "item.sprite", "building template did not use its declared sprite source");
        ++sourceReads;
        return selected;
    };
    context.textureSize = [&](std::string_view name, int& width, int& height) {
        const auto path = interpreter.ResolveTexture(std::string(name), "Dillen-Game/presentation");
        const auto image = dillen::presentation::LoadDds(path.string());
        Require(static_cast<bool>(image), image.message);
        width = static_cast<int>(image.width);
        height = static_cast<int>(image.height);
        return true;
    };
    const auto icon = [](const std::vector<gui::GuiResolvedWidget>& widgets) -> const gui::GuiResolvedWidget& {
        const auto found = std::find_if(widgets.begin(), widgets.end(),
            [](const auto& widget) { return widget.definition->name == "building_icon"; });
        Require(found != widgets.end(), "native building icon disappeared");
        return *found;
    };
    gui::GuiDrawListContext drawContext;
    drawContext.textureSize = context.textureSize;
    for (const auto* key : {"industry", "infra", "land_fort", "coastal_fort", "anti_air",
        "air_base", "naval_base", "radar_station", "nuclear_reactor", "rocket_test"})
    {
        selected = std::string("GFX_provinceview_") + key;
        sourceReads = 0;
        const auto widgets = runtime.ResolveLayout(context);
        const auto& building = icon(widgets);
        Require(sourceReads == 1 && building.spriteName == selected
            && building.rect.width == 36 && building.rect.height == 24,
            "dynamic building sprite retained the 64x64 placeholder size or was resolved twice");
        Require(building.definition->spriteName == "GFX_provinceview_supply"
            && building.definition->rect.width == 0 && building.definition->rect.height == 0,
            "dynamic sizing rewrote the original building sprite or authored geometry");
        gui::GuiDrawListReport report;
        const auto quads = gui::BuildGuiDrawList(interpreter, gui::BuildGuiRenderQueue(widgets, {}), drawContext, report);
        const auto drawn = std::find_if(quads.begin(), quads.end(),
            [&](const auto& quad) { return quad.texture == selected; });
        Require(report.unresolvedTexture == 0 && drawn != quads.end()
            && drawn->source.width == 36 && drawn->source.height == 24
            && drawn->destination.width == building.rect.width && drawn->destination.height == building.rect.height,
            "native building draw size and hit geometry disagree");
        int visibleMarkers = 0;
        for (int index = 0; index < 10; ++index)
        {
            const auto name = "plupp_" + std::to_string(index);
            const auto marker = std::find_if(widgets.begin(), widgets.end(),
                [&](const auto& widget) { return widget.definition->name == name; });
            Require(marker != widgets.end() && marker->rect.width == 16 && marker->rect.height == 16
                && marker->rect.x == 31 + 8 * index && marker->rect.y == 4,
                "native level marker frame size or eight-pixel spacing changed");
            auto definition = *marker->definition;
            const bool filledLevel = index < 3;
            definition.frame = 1;
            auto projected = *marker;
            projected.definition = &definition;
            projected.visible = projected.visible && filledLevel;
            const std::vector<gui::GuiResolvedWidget> projectedWidgets{projected};
            const auto markerQuads = gui::BuildGuiDrawList(interpreter,
                gui::BuildGuiRenderQueue(projectedWidgets, {}), drawContext, report);
            if (!filledLevel)
            {
                Require(!projected.visible && markerQuads.empty(),
                    "unbuilt level marker must be hidden rather than draw a gray or orange frame");
                continue;
            }
            ++visibleMarkers;
            Require(projected.visible && markerQuads.size() == 1 && markerQuads.front().source.x == 0
                && markerQuads.front().source.y == 0 && markerQuads.front().source.width == 16
                && markerQuads.front().source.height == 16 && markerQuads.front().destination.width == 16
                && markerQuads.front().destination.height == 16,
                "built level marker must retain green frame 1 and native geometry");
        }
        Require(visibleMarkers == 3, "a level-three building must show only its first three level markers");
    }
    selected.clear();
    sourceReads = 0;
    const auto fallbackWidgets = runtime.ResolveLayout(context);
    Require(sourceReads == 1 && icon(fallbackWidgets).spriteName.empty()
        && icon(fallbackWidgets).rect.width == 64 && icon(fallbackWidgets).rect.height == 64,
        "empty sprite source reused a previous row or lost the native fallback");
    Require(interpreter.LoadSource("building_prefix_binding.gui", R"(
        guiBindings = { windowBinding = { name = building_member
            widgetBinding = { name = building_icon spriteValuePrefix = GFX_provinceview_ }
        } }
    )", message), message);
    selected = "industry";
    sourceReads = 0;
    const auto prefixedWidgets = runtime.ResolveLayout(context);
    Require(sourceReads == 1 && icon(prefixedWidgets).spriteName == "GFX_provinceview_industry"
        && icon(prefixedWidgets).rect.width == 36 && icon(prefixedWidgets).rect.height == 24,
        "sprite prefix was applied only after intrinsic layout sizing");
    selected.clear();
    const auto emptyPrefixWidgets = runtime.ResolveLayout(context);
    Require(icon(emptyPrefixWidgets).spriteName.empty() && icon(emptyPrefixWidgets).rect.width == 64,
        "empty dynamic value became a prefix-only sprite instead of the native fallback");
    auto noResolver = context;
    noResolver.textResolver = {};
    const auto unresolvedWidgets = runtime.ResolveLayout(noResolver);
    Require(icon(unresolvedWidgets).spriteName.empty() && icon(unresolvedWidgets).rect.width == 64,
        "missing text resolver changed native sprite fallback sizing");
}

void CheckNativeOrientationAndText()
{
    gui::GuiInterpreter interpreter;
    const auto requireRect = [](const gui::GuiRect& actual, const gui::GuiRect& expected, const std::string& message) {
        Require(actual.x == expected.x && actual.y == expected.y
            && actual.width == expected.width && actual.height == expected.height, message);
    };
    struct OrientationCase { const char* name; int nativeX; int nativeY; int legacyX; int legacyY; };
    const OrientationCase orientations[] = {
        {"UPPER_LEFT", 65, 180, 65, 180}, {"UPPER_RIGHT", 865, 180, 855, 180},
        {"LOWER_LEFT", 65, 780, 65, 760}, {"LOWER_RIGHT", 865, 780, 855, 760},
        {"CENTER", 465, 480, 425, 450}, {"CENTRE", 465, 480, 425, 450},
        {"CENTER_UP", 465, 180, 425, 180}, {"CENTER_DOWN", 465, 780, 425, 760},
        {"CENTER_LEFT", 65, 480, 65, 450}, {"CENTER_RIGHT", 865, 480, 855, 450}
    };
    gui::WidgetDefinition child;
    child.rect = {-35, -20, 80, 60};
    for (const auto& orientation : orientations)
    {
        child.orientation = orientation.name;
        requireRect(interpreter.ResolveChildRect({100, 200, 800, 600}, child, true),
            {orientation.nativeX, orientation.nativeY, 80, 60},
            std::string("native anchor offset changed: ") + orientation.name);
        requireRect(interpreter.ResolveChildRect({100, 200, 800, 600}, child),
            {orientation.legacyX, orientation.legacyY, 80, 60},
            std::string("default legacy orientation changed: ") + orientation.name);
    }
    std::string message;
    Require(interpreter.LoadSource("native_anchor_regression.gui", R"(
        spriteTypes = {
            spriteType = { name = backdrop texturefile = backdrop.dds }
            spriteType = { name = framed texturefile = framed.dds noOfFrames = 2 }
        }
        guiTypes = {
            windowType = { name = centered position = { x = -256 y = -206 }
                size = { x = 512 y = 512 } orientation = CENTER }
            windowType = { name = bottom_right position = { x = -140 y = -90 }
                size = { x = 100 y = 60 } orientation = LOWER_RIGHT }
            windowType = { name = fullscreen fullScreen = yes size = { x = 320 y = 960 }
                iconType = { name = background position = { x = -800 y = -600 }
                    orientation = CENTER spriteType = backdrop }
                iconType = { name = right_icon position = { x = -120 y = 24 }
                    orientation = UPPER_RIGHT spriteType = framed }
            }
            windowType = { name = localized size = { x = 300 y = 200 }
                textBoxType = { name = static_label text = STATIC_KEY }
                textBoxType = { name = dynamic_label textSource = payload }
                textBoxType = { name = explicit_label textSource = payload localized = yes }
                textBoxType = { name = keyed_label text = ignored localizationKey = EXPLICIT_KEY }
                windowType = { name = static_row size = { x = 100 y = 20 }
                    textBoxType = { name = static_caption text = STATIC_KEY size = { x = 100 y = 20 } } }
                windowType = { name = dynamic_row size = { x = 100 y = 20 }
                    textBoxType = { name = dynamic_caption textSource = item.caption size = { x = 100 y = 20 } } }
                listboxType = { name = static_rows size = { x = 100 y = 60 } itemTemplate = static_row dataSource = items }
                listboxType = { name = dynamic_rows size = { x = 100 y = 60 } itemTemplate = dynamic_row dataSource = items }
            }
        }
    )", message), message);
    gui::GuiLayoutContext native;
    Require(!native.orientationUsesParentOrigin && !native.localizeStaticText, "native host flags changed legacy defaults");
    native.hasRootClientRect = true;
    native.rootClientRect = {100, 200, 1600, 900};
    native.windowOffsetX = 7;
    native.windowOffsetY = 9;
    requireRect(interpreter.ResolveRootRect("centered", native), {-249, -197, 512, 512},
        "legacy root placement changed without opt-in");
    native.orientationUsesParentOrigin = true;
    requireRect(interpreter.ResolveRootRect("centered", native), {651, 453, 512, 512},
        "native centered root subtracts its size twice or loses drag offsets");
    requireRect(interpreter.ResolveRootRect("bottom_right", native), {1567, 1019, 100, 60},
        "native lower-right root interprets negative offsets as insets");
    requireRect(interpreter.ResolveRootRect("fullscreen", native), {100, 200, 1600, 900},
        "fullscreen root no longer uses the actual client rectangle");
    auto withoutClient = native;
    withoutClient.hasRootClientRect = false;
    requireRect(interpreter.ResolveRootRect("centered", withoutClient), {-249, -197, 512, 512},
        "native root invented a parent rectangle when none was supplied");
    native.textureSize = [](std::string_view name, int& width, int& height) {
        if (name == "backdrop") { width = 1600; height = 1200; return true; }
        if (name == "framed") { width = 240; height = 90; return true; }
        return false;
    };
    const auto checkSprites = [&](const gui::GuiLayoutContext& context, int backgroundX, int backgroundY, int rightX) {
        const auto widgets = interpreter.ResolveWindowLayout("fullscreen", context);
        const auto background = std::find_if(widgets.begin(), widgets.end(),
            [](const auto& widget) { return widget.definition->name == "background"; });
        const auto right = std::find_if(widgets.begin(), widgets.end(),
            [](const auto& widget) { return widget.definition->name == "right_icon"; });
        Require(background != widgets.end() && right != widgets.end(), "native auto-sized sprites disappeared");
        requireRect(background->rect, {backgroundX, backgroundY, 1600, 1200},
            "auto-sized centered background reapplied the wrong anchor rule");
        requireRect(right->rect, {rightX, 224, 120, 90}, "frame size inference changed the right anchor offset");
        Require(background->definition->rect.width == 0 && background->definition->rect.x == -800
            && right->definition->rect.width == 0 && right->definition->rect.x == -120,
            "size inference rewrote native sprite geometry");
    };
    checkSprites(native, 100, 50, 1580);
    auto legacy = native;
    legacy.orientationUsesParentOrigin = false;
    checkSprites(legacy, -700, -550, 1700);

    gui::GuiDataRegistry data;
    data.Set("payload", "DYNAMIC_KEY");
    gui::GuiListModel items;
    gui::GuiListItem item;
    item.id = 37;
    item.fields["caption"] = std::string("DYNAMIC_KEY");
    items.items.push_back(std::move(item));
    data.SetList("items", std::move(items));
    auto textContext = data.MakeLayoutContext();
    textContext.localizationResolver = [](std::string_view key) { return "translated:" + std::string(key); };
    for (const bool nativeText : {false, true})
    {
        textContext.localizeStaticText = nativeText;
        const auto labels = interpreter.BuildTextCommands("localized", textContext);
        const auto expectText = [&](std::string_view name, std::string_view text) {
            const auto label = std::find_if(labels.begin(), labels.end(),
                [&](const auto& command) { return command.definition->name == name; });
            Require(label != labels.end() && label->text == text, "wrong localization for " + std::string(name));
        };
        expectText("static_label", nativeText ? "translated:STATIC_KEY" : "STATIC_KEY");
        expectText("dynamic_label", "DYNAMIC_KEY");
        expectText("explicit_label", "translated:DYNAMIC_KEY");
        expectText("keyed_label", "translated:EXPLICIT_KEY");
        const auto staticRows = interpreter.BuildListTextCommands("localized", "static_rows", textContext);
        const auto dynamicRows = interpreter.BuildListTextCommands("localized", "dynamic_rows", textContext);
        Require(staticRows.size() == 1 && staticRows.front().listItemId == 37
            && staticRows.front().text == (nativeText ? "translated:STATIC_KEY" : "STATIC_KEY"),
            "static row text did not respect the localization opt-in");
        Require(dynamicRows.size() == 1 && dynamicRows.front().listItemId == 37
            && dynamicRows.front().text == "DYNAMIC_KEY", "dynamic item text was automatically localized");
    }
}

}

int main()
{
    try
    {
        CheckWidgetBindingPaths();
        CheckMaskedSpriteComposition();
        CheckSpriteSizingPolicies();
        CheckProvincePanelDeclarations();
        CheckNativeProvincePictures();
        CheckNativeAdjacentSprites();
        CheckNativeOrientationAndText();
        CheckNativeBuildingSprites();
        gui::GuiInterpreter interpreter;
        std::string message;
        for (const auto* file : {"core.gfx", "eu3dialog.gfx", "eventwindow.gui"})
            Require(interpreter.LoadFile(std::string("Dillen-Game/presentation/interface/") + file, message), message);
        Require(interpreter.LoadFile("Dillen-Game/presentation/events/assets/event_binding.gui", message), message);
        const auto* window = interpreter.FindWindow("EventWindow");
        const auto* row = interpreter.FindTemplate("EventOptionButton", "temp_chi");
        Require(window && window->rect.x == 112 && window->rect.y == 84
            && window->rect.width == 820 && window->rect.height == 680, "native window geometry changed");
        Require(row && row->rect.x == 406 && row->rect.y == 609 && row->font == "Arial12_black"
            && row->text == "I Do." && row->spriteName == "GFX_button_standard_511"
            && row->alignment == "center", "native button template or caption alignment was discarded");
        gui::GuiDataRegistry data;
        data.Set("event.open", true);
        data.Set("event.ready", true);
        data.Set("event.interactive", true);
        data.Set("event.fields.title", "title_key");
        data.Set("event.fields.picture", "Bzura");
        gui::GuiListModel choices;
        for (int index = 0; index < 6; ++index)
        {
            gui::GuiListItem item;
            item.id = 100 + index;
            item.fields["fields.name"] = std::string("choice_") + std::to_string(index);
            choices.items.push_back(std::move(item));
        }
        data.SetList("event.options", choices);
        auto context = data.MakeLayoutContext();
        gui::GuiConditionGroups groups;
        Require(groups.LoadFile("Dillen-Game/common/event_temp.txt", message), message);
        Require(groups.Matches("temp_chi", "CHI") && groups.Matches("temp_jap", "JAP")
            && groups.Matches("temp_chc", "CHC") && groups.Matches("temp_chc", "PRC")
            && groups.Matches("temp_chi", "CSD") && !groups.Matches("temp_chi", "JAP")
            && !groups.Matches("temp_jap", "jap"), "declared groups or case-sensitive tags were not preserved");
        context.conditionEvaluator = [&](std::string_view condition) {
            return groups.Contains(condition) ? groups.Matches(condition, "CHI") : data.ResolveBool(condition);
        };
        context.localizationResolver = [](std::string_view key) {
            return key == "choice_0" ? std::string("山雨欲来.....") : "localized:" + std::string(key);
        };
        context.textureSize = [&](std::string_view name, int& width, int& height) {
            const auto path = interpreter.ResolveTexture(std::string(name), "Dillen-Game/presentation");
            Require(path.extension() == ".dds", "native TGA resource did not resolve to its actual DDS payload");
            const auto image = dillen::presentation::LoadDds(path.string());
            Require(static_cast<bool>(image), image.message);
            width = static_cast<int>(image.width);
            height = static_cast<int>(image.height);
            return true;
        };
        gui::GuiWindowRuntime runtime;
        Require(runtime.Bind(interpreter, "EventWindow"), "native window is not bindable");
        Require(interpreter.ValidateWindowSprites("EventWindow", context, message), message);
        const auto nativeWidgets = runtime.ResolveLayout(context);
        const auto picture = std::find_if(nativeWidgets.begin(), nativeWidgets.end(),
            [](const auto& widget) { return widget.definition->name == "event_images"; });
        const auto description = std::find_if(nativeWidgets.begin(), nativeWidgets.end(),
            [](const auto& widget) { return widget.definition->name == "Description"; });
        Require(picture != nativeWidgets.end() && picture->rect.width == 224 && picture->rect.height == 342,
            "dynamic picture dimensions changed the declared native picture slot");
        Require(description != nativeWidgets.end() && description->rect.width == 310 && description->rect.height == 435,
            "native maxWidth/maxHeight text-box geometry was ignored");
        const auto layout = runtime.BuildListRuntimeLayout("event_options", choices, {}, {}, context);
        Require(layout.items.size() == 6 && layout.rowStep == 30 && layout.viewport.x == 518
            && layout.viewport.y == 693 && layout.viewport.width == 250 && layout.viewport.height == 71,
            "native position resource or texture dimensions were replaced");
        Require(layout.items[0].rect.width == 250 && layout.items[0].rect.height == 28
            && layout.items[1].rect.y - layout.items[0].rect.y == 30, "button geometry and hit geometry disagree");
        const auto labels = runtime.BuildListTextCommands("event_options", context);
        Require(labels.size() == 6 && labels.front().font == "Arial12_black"
            && labels.front().text == "山雨欲来....." && labels.front().alignment == gui::GuiTextAlignment::Center,
            "root button labels lost native font, binding or centering");
        gui::GuiFontSource captionSource;
        captionSource.face = [](std::string_view, std::string& face, gui::GuiFontFace& metrics) {
            face = "caption_face";
            metrics = {16, 12};
            return true;
        };
        const gui::GuiGlyphBox captionGlyph{0, 0, 4, 8, 0, 8, 5};
        captionSource.glyph = [&](std::string_view, char32_t) { return &captionGlyph; };
        gui::GuiTextLayoutReport captionReport;
        const auto captionQuads = gui::BuildGuiTextQuads({labels.front()}, interpreter, captionSource, captionReport);
        Require(captionReport.unresolvedFont == 0 && captionReport.missingGlyphs == 0 && captionQuads.size() == 9
            && captionQuads.front().destination.x == labels.front().rect.x + (250 - 45) / 2
            && captionQuads.front().destination.y == labels.front().rect.y + (28 - 16) / 2 + 12 - 8,
            "short localized native caption is not centered in the actual button rectangle");
        auto japaneseContext = context;
        japaneseContext.conditionEvaluator = [&](std::string_view condition) {
            return groups.Contains(condition) ? groups.Matches(condition, "JAP") : data.ResolveBool(condition);
        };
        const auto* japanese = interpreter.FindWindow("EventWindow", japaneseContext);
        const auto japaneseWidgets = runtime.ResolveLayout(japaneseContext);
        const auto japanesePicture = std::find_if(japaneseWidgets.begin(), japaneseWidgets.end(), [](const auto& widget) {
            return widget.definition->name == "event_images";
        });
        const auto japaneseTitle = std::find_if(japaneseWidgets.begin(), japaneseWidgets.end(), [](const auto& widget) {
            return widget.definition->name == "Title";
        });
        Require(japanese && japanese->layoutVariant == "temp_jap"
            && japanesePicture != japaneseWidgets.end() && japanesePicture->rect.x == 500
            && japanesePicture->rect.width == 256 && japanesePicture->rect.height == 398
            && japaneseTitle != japaneseWidgets.end() && japaneseTitle->rect.x == 754 && japaneseTitle->rect.width == 48
            && japaneseTitle->definition->writingMode == "vertical_rl",
            "Japanese template did not select its own picture and vertical title layout");
        const auto japaneseList = runtime.BuildListRuntimeLayout("event_options", choices, {}, {}, japaneseContext);
        Require(japaneseList.viewport.x == 176 && japaneseList.viewport.y == 686 && japaneseList.rowStep == 30,
            "conditional templates mixed their option prototype or position resources");
        auto communistContext = context;
        communistContext.conditionEvaluator = [&](std::string_view condition) {
            return groups.Contains(condition) ? groups.Matches(condition, "CHC") : data.ResolveBool(condition);
        };
        const auto* communist = interpreter.FindWindow("EventWindow", communistContext);
        const auto communistWidgets = runtime.ResolveLayout(communistContext);
        const auto communistWidget = [&](std::string_view name) {
            return std::find_if(communistWidgets.begin(), communistWidgets.end(), [&](const auto& widget) {
                return widget.definition->name == name;
            });
        };
        const auto communistBackground = communistWidget("Background");
        const auto communistPicture = communistWidget("event_images");
        const auto communistTitle = communistWidget("Title");
        const auto communistDescription = communistWidget("Description");
        Require(communist && communist->layoutVariant == "temp_chc"
            && communistBackground != communistWidgets.end() && communistBackground->definition->spriteName == "GFX_bg_event_chc"
            && communistPicture != communistWidgets.end() && communistPicture->rect.x == 144 && communistPicture->rect.y == 126
            && communistPicture->rect.width == 269 && communistPicture->rect.height == 290
            && communistTitle != communistWidgets.end() && communistTitle->rect.x == 410 && communistTitle->rect.width == 64
            && communistTitle->definition->writingMode == "vertical_rl"
            && communistDescription != communistWidgets.end() && communistDescription->rect.x == 144
            && communistDescription->rect.y == 418 && communistDescription->rect.width == 328
            && communistDescription->rect.height == 258,
            "CHC template did not use its own background, upper picture/title and lower body frames");
        const auto communistList = runtime.BuildListRuntimeLayout("event_options", choices, {}, {}, communistContext);
        Require(communistList.viewport.x == 184 && communistList.viewport.y == 686 && communistList.rowStep == 30,
            "CHC options mixed their prototype or position resource with another template");
        int backgroundWidth = 0;
        int backgroundHeight = 0;
        Require(context.textureSize("GFX_bg_event_chc", backgroundWidth, backgroundHeight)
            && backgroundWidth == 820 && backgroundHeight == 680, "CHC background did not resolve to its actual DDS");
        Require(context.textureSize("GFX_bg_event_generic", backgroundWidth, backgroundHeight)
            && backgroundWidth == 464 && backgroundHeight == 556, "generic background did not reuse the existing paper DDS");
        data.Set("event.fields.tag", "JAP");
        for (const auto* playerTag : {"USA", "GER", "SOV", "ENG", "FRA", "UNLISTED"})
        {
            auto fallbackContext = context;
            fallbackContext.conditionEvaluator = [&](std::string_view condition) {
                Require(condition != "temp_generic", "default identity was evaluated as a country group");
                return groups.Contains(condition) ? groups.Matches(condition, playerTag) : data.ResolveBool(condition);
            };
            const auto* fallback = interpreter.FindWindow("EventWindow", fallbackContext);
            Require(fallback && fallback->defaultLayout && fallback->layoutVariant == "temp_generic"
                && fallback->rect.width == 464 && fallback->rect.height == 556,
                "player without a declared layout did not select the explicit default independently of event tag");
            Require(interpreter.ValidateWindowSprites("EventWindow", fallbackContext, message), message);
            const auto fallbackWidgets = runtime.ResolveLayout(fallbackContext);
            const auto fallbackPicture = std::find_if(fallbackWidgets.begin(), fallbackWidgets.end(), [](const auto& widget) {
                return widget.definition->name == "event_images";
            });
            const auto fallbackDescription = std::find_if(fallbackWidgets.begin(), fallbackWidgets.end(), [](const auto& widget) {
                return widget.definition->name == "Description";
            });
            Require(fallbackPicture != fallbackWidgets.end() && fallbackPicture->rect.width == 392
                && fallbackPicture->rect.height == 156 && fallbackDescription != fallbackWidgets.end()
                && fallbackDescription->rect.width == 392 && fallbackDescription->rect.height == 220,
                "generic template inherited a dedicated layout");
            const auto fallbackList = runtime.BuildListRuntimeLayout("event_options", choices, {}, {}, fallbackContext);
            const auto fallbackLabels = runtime.BuildListTextCommands("event_options", fallbackContext);
            Require(fallbackList.items.size() == 6 && fallbackList.rowStep == 30
                && fallbackList.viewport.x == 219 && fallbackList.viewport.y == 566
                && fallbackList.viewport.width == 250 && fallbackList.viewport.height == 74
                && fallbackLabels.size() == 6 && fallbackLabels.front().text == "山雨欲来....."
                && fallbackLabels.front().alignment == gui::GuiTextAlignment::Center,
                "generic choices lost their own geometry, centering or existing binding");
            gui::GuiListRuntimeState fallbackScroll;
            fallbackScroll.scrollOffset = 10000;
            const auto fallbackScrolled = runtime.BuildListRuntimeLayout("event_options", choices, fallbackScroll, {}, fallbackContext);
            Require(fallbackScrolled.items.back().visible && fallbackScrolled.items.back().itemId == 105
                && fallbackScrolled.scrollOffset == 104, "generic choices did not scroll with stable identities");
        }
        data.Set("event.fields.tag", "USA");
        Require(interpreter.FindWindow("EventWindow", japaneseContext) == japanese && !japanese->defaultLayout,
            "event tag overrode the player's dedicated template");
        data.Set("event.fields.tag", "");
        auto missingContext = context;
        missingContext.conditionEvaluator = [](std::string_view) { return false; };
        const auto* explicitDefault = interpreter.FindWindow("EventWindow", missingContext);
        Require(explicitDefault && explicitDefault->defaultLayout && explicitDefault->layoutVariant == "temp_generic",
            "unmatched player silently selected the first dedicated template");
        missingContext.conditionEvaluator = [](std::string_view) { return true; };
        Require(runtime.ResolveLayout(missingContext).empty(), "overlapping template conditions silently selected one variant");
        Require(!interpreter.ValidateWindowSprites("EventWindow", missingContext, message),
            "ambiguous dedicated templates fell back during sprite validation");
        auto invalidTextureContext = japaneseContext;
        invalidTextureContext.textureSize = [&](std::string_view name, int& width, int& height) {
            if (name == "GFX_bg_event_jap") return false;
            return context.textureSize(name, width, height);
        };
        Require(interpreter.FindWindow("EventWindow", invalidTextureContext) == japanese
            && !interpreter.ValidateWindowSprites("EventWindow", invalidTextureContext, message)
            && message.find("temp_jap::EventWindow/Background") != std::string::npos,
            "a broken dedicated texture was silently replaced by the default");
        invalidTextureContext.conditionEvaluator = [](std::string_view) { return false; };
        invalidTextureContext.textureSize = [](std::string_view, int&, int&) { return false; };
        Require(!interpreter.ValidateWindowSprites("EventWindow", invalidTextureContext, message)
            && message.find("temp_generic::EventWindow/Background") != std::string::npos,
            "a broken default texture silently selected a dedicated layout");
        Require(!groups.LoadSource("bad_groups.txt", "same = { A } same = { B }", message)
            && groups.Matches("temp_chi", "CHI"), "failed group loading replaced the active declarations");
        Require(!groups.LoadSource("bad_groups.txt", "a != { A }", message), "non-assignment group declaration was accepted");
        Require(!groups.LoadSource("bad_groups.txt", "a = { tag = A }", message), "a nested assignment became a tag value");
        gui::GuiListRuntimeState scrolling;
        scrolling.scrollOffset = 10000;
        const auto scrolled = runtime.BuildListRuntimeLayout("event_options", choices, scrolling, {}, context);
        Require(scrolled.items.back().visible && scrolled.items.back().itemId == 105
            && scrolled.scrollOffset == 107, "native choices did not scroll with stable identities");
        const auto title = std::find_if(window->children.begin(), window->children.end(),
            [](const auto& child) { return child.name == "Title"; });
        Require(title != window->children.end(), "native title is missing");
        Require(!interpreter.LoadSource("bad_binding.gui", R"(
            guiBindings = { windowBinding = { name = EventWindow
                widgetBinding = { name = Title textSource = changed position = { x = 0 y = 0 } }
            } }
        )", message), "binding was allowed to override native geometry");
        Require(title->textSource == "event.fields.title", "failed binding partially changed an existing window");
        Require(!interpreter.LoadSource("duplicate_binding.gui", R"(
            guiBindings = { windowBinding = { name = EventWindow
                repeatBinding = { name = another_list template = EventOptionButton
                    stepPosition = event_option_offset dataSource = event.options }
            } }
        )", message), "duplicate template instances were accepted");

        gui::GuiInterpreter generic;
        Require(!generic.LoadSource("missing_condition.gui", "bg_event_temp = { guiTypes = {} }", message),
            "conditional template without visible was accepted");
        for (const auto* invalidDefault : {
            "bg_event_temp = { default = yes guiTypes = {} }",
            "bg_event_temp = { name = fallback default = yes visible = other guiTypes = {} }",
            "bg_event_temp = { name = fallback default = maybe guiTypes = {} }",
            "bg_event_temp = { name = fallback default = yes default = yes guiTypes = {} }",
            "bg_event_temp = { name = fallback default = yes guiTypes = {} }"})
            Require(!generic.LoadSource("invalid_default.gui", invalidDefault, message),
                "ambiguous, unnamed or empty default declaration was accepted");
        Require(generic.LoadSource("template_selection.gui", R"(
            bg_event_temp = { name = fallback default = yes guiTypes = {
                windowType = { name = selection iconType = { name = Background spriteType = good } }
            } }
            bg_event_temp = { visible = dedicated guiTypes = {
                windowType = { name = selection iconType = { name = Background spriteType = undefined } }
            } }
            spriteTypes = { spriteType = { name = good texturefile = sample.dds } }
        )", message), message);
        gui::GuiLayoutContext selectionContext;
        selectionContext.conditionEvaluator = [](std::string_view condition) { return condition == "dedicated"; };
        selectionContext.textureSize = [](std::string_view, int& width, int& height) { width = 40; height = 20; return true; };
        const auto* dedicated = generic.FindWindow("selection", selectionContext);
        Require(dedicated && dedicated->layoutVariant == "dedicated" && !dedicated->defaultLayout
            && !generic.ValidateWindowSprites("selection", selectionContext, message),
            "default declaration order or undefined dedicated GFX bypassed strict selection");
        selectionContext.conditionEvaluator = [](std::string_view) { return false; };
        Require(generic.FindWindow("selection", selectionContext)->defaultLayout
            && generic.ValidateWindowSprites("selection", selectionContext, message), message);
        const auto workingTextureSize = selectionContext.textureSize;
        selectionContext.textureSize = {};
        Require(!generic.ValidateWindowSprites("selection", selectionContext, message),
            "sprite validation succeeded without a decoder");
        selectionContext.textureSize = [](std::string_view, int& width, int& height) { width = 0; height = 20; return true; };
        Require(!generic.ValidateWindowSprites("selection", selectionContext, message),
            "sprite validation accepted invalid decoded dimensions");
        selectionContext.textureSize = workingTextureSize;
        const auto originalWindowCount = generic.Windows().size();
        for (const auto* invalidVariant : {
            "bg_event_temp = { name = another default = yes guiTypes = { windowType = { name = selection } } }",
            "bg_event_temp = { visible = dedicated guiTypes = { windowType = { name = selection } } }",
            "guiTypes = { windowType = { name = selection } }"})
            Require(!generic.LoadSource("duplicate_variant.gui", invalidVariant, message)
                && generic.Windows().size() == originalWindowCount
                && generic.FindWindow("selection", selectionContext)->defaultLayout,
                "failed variant registration modified existing default selection");
        gui::GuiInterpreter noDefault;
        Require(noDefault.LoadSource("no_default.gui", R"(
            bg_event_temp = { visible = dedicated guiTypes = { windowType = { name = selection } } }
        )", message), message);
        Require(noDefault.FindWindow("selection", selectionContext) == nullptr,
            "an implicit default was synthesized without a declaration");
        Require(generic.LoadSource("generic.gui", R"(
            guiTypes = {
                windowType = { name = independent position = { x = 10 y = 20 } size = { x = 300 y = 200 }
                    iconType = { name = anchored spriteType = art orientation = UPPER_RIGHT } }
                guiButtonType = { name = prototype position = { x = 0 y = 100 } buttonFont = a_style buttonText = caption quadTextureSprite = art }
                guiButtonType = { name = left_caption alignment = left buttonText = caption }
                positionType = { name = step position = { x = 15 y = 25 } }
            }
            spriteTypes = { spriteType = { name = art texturefile = sample.dds } }
            guiBindings = { windowBinding = { name = independent
                repeatBinding = { name = rows template = prototype stepPosition = step dataSource = items textSource = item.label }
            } }
        )", message), message);
        Require(generic.FindTemplate("prototype")->alignment == "center"
            && generic.FindTemplate("left_caption")->alignment == "left",
            "button default centering overrides explicit alignment");
        gui::GuiLayoutContext genericContext;
        genericContext.textureSize = [](std::string_view, int& width, int& height) { width = 40; height = 20; return true; };
        const auto widgets = generic.ResolveWindowLayout("independent", genericContext);
        const auto anchored = std::find_if(widgets.begin(), widgets.end(),
            [](const auto& widget) { return widget.definition->name == "anchored"; });
        Require(anchored != widgets.end() && anchored->rect.x == 270 && anchored->rect.width == 40,
            "intrinsic texture dimensions were inferred after anchoring");
        const auto* font = interpreter.FindOutlineFont("Arial14_black");
        Require(font && font->fontName == "NSimSun" && font->height == 13 && font->charset == "GB2312",
            "native outline font declaration was discarded");
        gui::GuiFontSource source;
        bool sawDeclaration = false;
        source.outlineFace = [&](const auto& declaration, std::string& face, gui::GuiFontFace& metrics) {
            sawDeclaration = declaration.height == 13 && declaration.charset == "GB2312";
            face = "resolved_outline";
            metrics = {13, 10};
            return true;
        };
        const gui::GuiGlyphBox glyph{0, 0, 4, 8, 0, 8, 5};
        source.glyph = [&](std::string_view, char32_t) { return &glyph; };
        gui::GuiTextCommand command;
        command.definition = &*title;
        command.font = "Arial14_black";
        command.rect = {0, 0, 40, 20};
        command.text = "A";
        gui::GuiTextLayoutReport report;
        const auto quads = gui::BuildGuiTextQuads({command}, interpreter, source, report);
        Require(sawDeclaration && report.unresolvedFont == 0 && quads.size() == 1
            && (quads.front().colour & 0x00ffffffu) == 0, "outline provider lost native height, charset or colour");
        std::cout << "native GUI binding: passed (native layout, templates, actual DDS sizes, labels, scrolling, strict binding, outline styles)\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "native GUI binding: " << error.what() << '\n';
        return 1;
    }
}
