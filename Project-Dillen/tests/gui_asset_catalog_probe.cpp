#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "gui_asset_catalog.hpp"
#include "package_content_digest.hpp"

namespace {

namespace fs = std::filesystem;
using namespace dillen;

int failures = 0;

void Check(bool condition, const std::string& message)
{
    if (!condition)
    {
        std::cerr << "gui asset catalog: " << message << '\n';
        ++failures;
    }
}

void Write(const fs::path& path, const std::string& bytes)
{
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

presentation_contract::PresentationAsset Source(
    const fs::path& root,
    const std::string& name,
    const std::string& file,
    const std::string& bytes,
    int order,
    const std::string& entry = {}
)
{
    presentation_contract::PresentationAsset asset;
    asset.canonicalName = name;
    asset.kind = "gui_source";
    asset.assetPath = file;
    asset.assetDigest = kernel::ComputeContentDigest(bytes);
    asset.properties["format"] = "clausewitz_gui_v1";
    asset.properties["load_order"] = std::to_string(order);
    if (!entry.empty())
    {
        asset.properties["entry_window"] = entry;
    }
    asset.source.physicalDirectory = root.string();
    return asset;
}

}

int main()
{
    const auto unique = std::chrono::steady_clock::now()
        .time_since_epoch().count();
    const fs::path root = fs::temp_directory_path()
        / ("dillen_gui_asset_catalog_" + std::to_string(unique));
    fs::create_directories(root / "directory");

    const std::string base =
        "spriteTypes = { spriteType = { name = GFX_layered "
        "texturefile = base.dds noOfFrames = 1 } }\n"
        "guiData = { value = { name = test.setting type = integer value = 2 } }\n";
    const std::string overrideSource =
        "spriteTypes = { spriteType = { name = GFX_layered "
        "texturefile = override.dds noOfFrames = 1 } }\n"
        "guiData = { value = { name = test.setting type = integer value = 7 } }\n";
    const std::string window =
        "guiTypes = { windowType = { name = packaged_window "
        "position = { x = 0 y = 0 } size = { x = 40 y = 30 } "
        "orientation = UPPER_LEFT } }\n";
    Write(root / "base.gfx", base);
    Write(root / "override.gfx", overrideSource);
    Write(root / "window.gui", window);

    // Deliberately shuffled input: load_order, then canonical name, is the
    // source of truth. The container and filesystem order are irrelevant.
    std::vector<presentation_contract::PresentationAsset> assets = {
        Source(root, "probe.window", "window.gui", window, 30,
            "packaged_window"),
        Source(root, "probe.override", "override.gfx", overrideSource, 20),
        Source(root, "probe.base", "base.gfx", base, 10)
    };
    presentation::GuiAssetCatalog catalog;
    std::string message;
    Check(
        catalog.Load(assets, message)
            == presentation::GuiAssetCatalogStatus::Ok,
        "ordered Package sources did not load: " + message);
    const presentation::gui::SpriteResource* sprite =
        catalog.Interpreter().FindSprite("GFX_layered");
    Check(sprite != nullptr && sprite->textureFile == "override.dds",
        "the later explicit source did not override the base declaration");
    Check(catalog.DefaultWindow() == "packaged_window",
        "the Package entry window was not retained");
    Check(catalog.LoadedSources().size() == 3u
            && catalog.LoadedSources()[0] == "probe.base"
            && catalog.LoadedSources()[1] == "probe.override",
        "sources were not recorded in deterministic Package order");

    auto local = catalog.CreateDataStore();
    presentation_contract::PresentationAsset map;
    map.kind = "desktop_map";
    map.properties["secondary_icon_when.sample"] = "test.setting == 7 && !test.blocked";
    const auto conditions = catalog.PrepareBindingConditions({map});
    const auto* iconCondition = conditions->Find(map.properties.at("secondary_icon_when.sample"));
    Check(iconCondition && iconCondition->Evaluate(*local.Registry()),
        "qualified icon condition was not prepared with the map");
    Check(local.Registry()->ResolveNumber("test.setting") == 7, "ordered guiData defaults were not loaded");
    local.Registry()->Set("test.setting", 12);
    Check(iconCondition && !iconCondition->Evaluate(*local.Registry()),
        "prepared icon condition did not read the current GUI state");
    Check(catalog.CreateDataStore().Registry()->ResolveNumber("test.setting") == 7,
        "a local write leaked into another instance or the frozen GUI defaults");
    const std::string bad = "guiData = { value = { name = test.setting type = integer value = invalid } }";
    Write(root / "bad.gui", bad);
    auto badAssets = assets;
    badAssets.push_back(Source(root, "probe.bad", "bad.gui", bad, 40));
    Check(catalog.Load(badAssets, message) == presentation::GuiAssetCatalogStatus::ParseFailed
            && message.find("bad.gui") != std::string::npos
            && catalog.CreateDataStore().Registry()->ResolveNumber("test.setting") == 7,
        "malformed guiData overwrote previously loaded defaults or lost its source");

    // A failed reload is atomic: the last valid catalog remains usable.
    assets[1].assetDigest.assign(64, '0');
    Check(
        catalog.Load(assets, message)
            == presentation::GuiAssetCatalogStatus::DigestMismatch,
        "a tampered GUI payload was accepted");
    sprite = catalog.Interpreter().FindSprite("GFX_layered");
    Check(sprite != nullptr && sprite->textureFile == "override.dds",
        "a failed reload damaged the previous catalog");

    // The compatibility directory entry point is deterministic too. Its
    // lexical path order is explicit and therefore testable.
    Write(root / "directory" / "10_base.gfx", base);
    Write(root / "directory" / "20_override.gfx", overrideSource);
    presentation::gui::GuiInterpreter directoryInterpreter;
    message.clear();
    Check(directoryInterpreter.LoadDirectory(root / "directory", message),
        "the deterministic directory loader failed: " + message);
    sprite = directoryInterpreter.FindSprite("GFX_layered");
    Check(sprite != nullptr && sprite->textureFile == "override.dds",
        "directory precedence did not follow lexical relative paths");
    Check(directoryInterpreter.Documents().size() == 2u
            && directoryInterpreter.Documents()[0].path.filename()
                == "10_base.gfx"
            && directoryInterpreter.Documents()[1].path.filename()
                == "20_override.gfx",
        "directory documents were not retained in stable order");

    // An explicitly ordered batch is atomic. A malformed later source must
    // not leak declarations from an earlier source or damage prior state.
    const std::string transient = R"(
spriteTypes = {
    spriteType = {
        name = "GFX_transient"
        texturefile = "transient.dds"
    }
}
)";
    Write(root / "directory" / "30_transient.gfx", transient);
    Write(root / "directory" / "40_broken.gfx", "spriteTypes = {");
    message.clear();
    Check(!directoryInterpreter.LoadFiles({
            root / "directory" / "30_transient.gfx",
            root / "directory" / "40_broken.gfx"
        }, message),
        "a partially malformed GUI source batch reported success");
    Check(directoryInterpreter.FindSprite("GFX_transient") == nullptr,
        "a failed GUI source batch leaked an earlier declaration");
    sprite = directoryInterpreter.FindSprite("GFX_layered");
    Check(sprite != nullptr && sprite->textureFile == "override.dds",
        "a failed GUI source batch damaged prior committed state");

    std::error_code cleanupError;
    fs::remove_all(root, cleanupError);
    if (failures != 0)
    {
        std::cerr << "gui asset catalog: " << failures << " failure(s)\n";
        return 1;
    }
    std::cout << "gui asset catalog: passed (stable directory and Package "
                 "ordering, digest gate, atomic reload)\n";
    return 0;
}
