#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

#include "authoring_parser.hpp"
#include "gui_data.hpp"
#include "masked_sprite.hpp"
#include "parser_cursor.hpp"

int main()
{
    namespace presentation = dillen::presentation;
    namespace gui = presentation::gui;
    const auto require = [](bool condition, const std::string& message) {
        if (!condition) throw std::runtime_error(message);
    };
    try
    {
        const std::filesystem::path root = "Dillen-Game/presentation";
        const auto assetPath = root.parent_path() / "assembly/bindings/flag/assets/flag.dasset";
        std::ifstream input(assetPath, std::ios::binary);
        require(static_cast<bool>(input), "flag declaration missing");
        const std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        dillen::parser::SourceBuffer source(1, "assets/flag.dasset", assetPath.string(), bytes);
        dillen::parser::DiagnosticBag diagnostics;
        dillen::parser::ParserCursor cursor(source, diagnostics);
        dillen::parser::ParseArtifact artifact;
        require(dillen::authoring::ParsePresentationAsset(cursor, artifact)
            && cursor.AtEnd() && !diagnostics.HasErrors(), "flag asset parse failed");
        const auto* document = artifact.As<dillen::authoring::PresentationAssetDocument>();
        require(document != nullptr, "flag asset has no document");
        const auto& asset = document->value;
        const auto& properties = asset.properties;
        require(asset.kind == "gui_query_binding", "flag binding kind changed");
        const auto& query = properties.at("flag_query");
        require(std::count_if(asset.queries.begin(), asset.queries.end(),
            [&](const auto& item) { return item.name == query; }) == 1, "image query missing or ambiguous");
        gui::GuiInterpreter interpreter;
        std::string message;
        require(interpreter.LoadFiles({root / "interface/topbar.gfx", root / "interface/topbar.gui"}, message), message);
        const auto* sprite = interpreter.FindSprite(properties.at("flag_sprite"));
        require(sprite != nullptr, "declared flag sprite missing");
        const auto frame = presentation::LoadMaskedSpriteImage(interpreter.ResolveAssetPath(sprite->textureFile, root));
        const auto mask = presentation::LoadMaskedSpriteImage(interpreter.ResolveAssetPath(sprite->maskFile, root));
        require(frame && mask && frame.width == 93 && frame.height == 64
            && mask.width == 93 && mask.height == 64, "native frame or mask geometry changed");
        gui::GuiDataRegistry data;
        auto context = data.MakeLayoutContext();
        context.hasRootClientRect = true;
        context.rootClientRect = {0, 0, 1600, 900};
        context.textureSize = [&](std::string_view name, int& width, int& height) {
            if (name != properties.at("flag_sprite")) return false;
            width = static_cast<int>(frame.width);
            height = static_cast<int>(frame.height);
            return true;
        };
        const auto widgets = interpreter.ResolveWindowLayout(properties.at("flag_window"), context);
        const auto widget = std::find_if(widgets.begin(), widgets.end(), [&](const auto& item) {
            return item.definition->name == properties.at("flag_widget");
        });
        require(widget != widgets.end() && widget->definition->spriteName == properties.at("flag_sprite")
            && widget->rect.width == 93 && widget->rect.height == 64,
            "declared image widget did not resolve");
        presentation::MaskedSpriteOptions options;
        require(presentation::LoadMaskedSpriteEffect(interpreter.ResolveAssetPath(sprite->effectFile, root),
            options.effect, message), message);
        options.rotationRadians = widget->definition->transform.rotationDegrees;
        for (const auto* tag : {"CHI", "JAP", "USA", "ENG", "FRA", "GER", "SOV"})
        {
            const auto image = presentation::LoadMaskedSpriteImage(root / properties.at("flag_directory")
                / (std::string(tag) + properties.at("flag_extension")));
            require(static_cast<bool>(image), image.message);
            const auto composite = presentation::ComposeMaskedSprite(frame, mask, image, options);
            require(composite && composite.width == 93 && composite.height == 64,
                std::string(tag) + ": image geometry differs from declaration");
        }
        require(!presentation::LoadMaskedSpriteImage(root / "absent.dds"), "missing image silently synthesized");
        std::cout << "Native topbar asset: passed (query declaration, native geometry, seven image sources)\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Native topbar asset: " << error.what() << '\n';
        return 1;
    }
}
