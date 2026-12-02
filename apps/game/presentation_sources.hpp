#pragma once

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

#include "authoring_parser.hpp"
#include "parser_cursor.hpp"
#include "standalone_session.hpp"
#include "decision_panel.hpp"
#include "province_panel.hpp"
#include "player_panel_tabs.hpp"

namespace dillen::apps {

inline std::vector<host::StandaloneSourceLayerConfig> PlayerPresentationSources()
{
    std::vector<host::StandaloneSourceLayerConfig> sources = {
        {"player_interface", "Dillen-Game/presentation/interface", 230, {}, "",
            {"core.dasset", "eu3dialog.dasset", "eventwindow.dasset", "packages/native_events.dpackage"}},
        {"player_topbar", "Dillen-Game/presentation/interface", 235, {}, "",
            {"topbar.dasset", "topbar_sprites.dasset", "outliner_sprites.dasset", "alerts.dasset", "alert_sprites.dasset", "packages/native_topbar.dpackage"}},
        {"player_native_menus", "Dillen-Game/presentation/interface", 237, {}, "",
            {"frontend.dasset", "frontend_sprites.dasset", "menubar.dasset", "menubar_sprites.dasset",
                "core_windows.dasset", "dialog_windows.dasset", "console_sprites.dasset", "packages/native_menus.dpackage"}},
        {"player_events", "Dillen-Game/presentation/events", 240, {}, "", {}},
        {"player_fonts", "Dillen-Game/presentation/fonts", 250, {}, "", {}},
        {"player_frontend", "Dillen-Game/presentation/player", 260, {}, "", {}}
    };
    sources.push_back({"player_native_lobby", "Dillen-Game/presentation/interface", 238, {}, "",
        {"lobby.dasset", "packages/native_player_start.dpackage"}});
    sources.push_back({"player_start", "Dillen-Game/presentation/player_start", 265, {}, "", {}});
    sources.push_back({"player_flag", "Dillen-Game/presentation/player_topbar", 267, {}, "", {}});
    for (auto& layer : PlayerDecisionSourceLayers()) sources.push_back(std::move(layer));
    sources.push_back({"player_map_labels", "Dillen-Game/presentation/map_labels", 280, {}, "", {}});
    for (auto& layer : PlayerProvincePanel::SourceLayers()) sources.push_back(std::move(layer));
    for (auto& layer : PlayerPanelTabs::SourceLayers()) sources.push_back(std::move(layer));
    return sources;
}

inline std::vector<presentation_contract::PresentationAsset> LoadPlayerPresentation()
{
    authoring::AuthoringSession frontend({});
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    parser::Resolver resolver;
    if (!frontend.Register(templates, parsers, resolver)) throw std::runtime_error("presentation frontend registration failed");
    templates.Freeze();
    parsers.Freeze();
    parser::FileCatalog catalog;
    parser::SourceLayerId nextId = 1;
    for (const auto& layer : PlayerPresentationSources())
        if (!catalog.AddLayer({nextId++, layer.name, layer.root, layer.priority, layer.replacePaths, layer.virtualPrefix, layer.includePatterns}))
            throw std::runtime_error("duplicate presentation source: " + layer.name);
    parser::DiagnosticBag diagnostics;
    parser::ParseWorkspace workspace;
    if (!catalog.Build(templates, diagnostics) || !catalog.Parse(parsers, workspace, diagnostics))
    {
        std::string message = "player presentation parse failed";
        for (const auto& diagnostic : diagnostics.All())
        {
            std::string path;
            for (const auto& file : workspace.files)
                if (file.source.Id() == diagnostic.span.begin.source) path = std::string(file.source.VirtualPath());
            message += "\n" + parser::FormatDiagnostic(diagnostic, path);
        }
        throw std::runtime_error(message);
    }
    std::vector<presentation_contract::PresentationAsset> result;
    for (const auto& file : workspace.files)
    {
        const auto* document = file.result.artifact.As<authoring::PresentationAssetDocument>();
        if (!document) continue;
        auto asset = document->value;
        asset.source = {file.catalog.sourceLayerName, std::string(file.source.VirtualPath()), file.catalog.physicalPath.parent_path().string()};
        result.push_back(std::move(asset));
    }
    return result;
}

}
