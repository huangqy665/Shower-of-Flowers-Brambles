#include "gui_asset_catalog.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>

#include "package_content_digest.hpp"

namespace dillen::presentation {

namespace {

constexpr std::string_view kGuiSourceKind = "gui_source";
constexpr std::string_view kGuiSourceFormat = "clausewitz_gui_v1";

struct OrderedGuiSource
{
    const presentation_contract::PresentationAsset* asset = nullptr;
    std::int64_t order = 0;
};

bool ReadOrder(
    const presentation_contract::PresentationAsset& asset,
    std::int64_t& order,
    std::string& message
)
{
    const auto found = asset.properties.find("load_order");
    if (found == asset.properties.end())
    {
        order = 0;
        return true;
    }
    const std::string& text = found->second;
    const auto result = std::from_chars(
        text.data(), text.data() + text.size(), order);
    if (text.empty() || result.ec != std::errc()
        || result.ptr != text.data() + text.size())
    {
        message = asset.canonicalName
            + ": gui_source load_order must be a whole number";
        return false;
    }
    return true;
}

bool ReadFile(const std::filesystem::path& path, std::string& bytes)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
    {
        return false;
    }
    bytes.assign(
        std::istreambuf_iterator<char>(stream),
        std::istreambuf_iterator<char>());
    return stream.good() || stream.eof();
}

}

GuiAssetCatalogStatus GuiAssetCatalog::Load(
    const std::vector<presentation_contract::PresentationAsset>& assets,
    std::string& message
)
{
    std::vector<OrderedGuiSource> sources;
    for (const presentation_contract::PresentationAsset& asset : assets)
    {
        if (asset.kind != kGuiSourceKind)
        {
            continue;
        }
        const auto format = asset.properties.find("format");
        if (format == asset.properties.end()
            || format->second != kGuiSourceFormat)
        {
            message = asset.canonicalName
                + ": gui_source format must be clausewitz_gui_v1";
            return GuiAssetCatalogStatus::DeclarationInvalid;
        }
        if (asset.assetPath.empty() || asset.assetDigest.empty()
            || asset.source.physicalDirectory.empty())
        {
            message = asset.canonicalName
                + ": gui_source needs a Package-local payload and digest";
            return GuiAssetCatalogStatus::DeclarationInvalid;
        }
        OrderedGuiSource source;
        source.asset = &asset;
        if (!ReadOrder(asset, source.order, message))
        {
            return GuiAssetCatalogStatus::DeclarationInvalid;
        }
        sources.push_back(source);
    }
    if (sources.empty())
    {
        message = "no gui_source Presentation Assets were declared";
        return GuiAssetCatalogStatus::NoSources;
    }

    std::sort(
        sources.begin(),
        sources.end(),
        [](const OrderedGuiSource& first, const OrderedGuiSource& second)
        {
            if (first.order != second.order)
            {
                return first.order < second.order;
            }
            return first.asset->canonicalName
                < second.asset->canonicalName;
        });

    gui::GuiInterpreter candidate;
    std::vector<std::string> candidateEntries;
    std::vector<std::string> candidateSources;
    for (const OrderedGuiSource& source : sources)
    {
        const presentation_contract::PresentationAsset& asset = *source.asset;
        const std::filesystem::path path =
            std::filesystem::path(asset.source.physicalDirectory)
                / asset.assetPath;
        std::string bytes;
        if (!ReadFile(path, bytes))
        {
            message = asset.canonicalName + ": cannot read GUI source "
                + path.string();
            return GuiAssetCatalogStatus::SourceMissing;
        }
        const std::string digest = kernel::ComputeContentDigest(bytes);
        if (digest != asset.assetDigest)
        {
            message = asset.canonicalName + ": GUI source digest " + digest
                + " does not match the declared " + asset.assetDigest;
            return GuiAssetCatalogStatus::DigestMismatch;
        }
        std::string parseError;
        if (!candidate.LoadSource(path, bytes, parseError))
        {
            message = asset.canonicalName + ": " + parseError;
            return GuiAssetCatalogStatus::ParseFailed;
        }
        candidateSources.push_back(asset.canonicalName);
        const auto entry = asset.properties.find("entry_window");
        if (entry != asset.properties.end() && !entry->second.empty()
            && std::find(candidateEntries.begin(), candidateEntries.end(),
                entry->second) == candidateEntries.end())
        {
            candidateEntries.push_back(entry->second);
        }
    }

    for (const std::string& entry : candidateEntries)
    {
        if (candidate.FindWindow(entry) == nullptr)
        {
            message = "GUI entry window '" + entry
                + "' was declared but not defined by the ordered sources";
            return GuiAssetCatalogStatus::EntryWindowMissing;
        }
    }

    gui::GuiDataRegistry defaults;
    if (!gui::CompileGuiDataDefaults(candidate.Documents(), defaults, message))
        return GuiAssetCatalogStatus::ParseFailed;
    defaults_ = std::move(defaults);
    interpreter_ = std::move(candidate);
    entryWindows_ = std::move(candidateEntries);
    loadedSources_ = std::move(candidateSources);
    message.clear();
    return GuiAssetCatalogStatus::Ok;
}

gui::GuiDeclarativeDataStore GuiAssetCatalog::CreateDataStore() const
{
    gui::GuiDeclarativeDataStore local;
    *local.Registry() = defaults_;
    return local;
}

}
