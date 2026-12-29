#include "gui_asset_catalog.hpp"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <set>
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

    using SourceKey = std::tuple<std::string, std::string, std::string, std::string>;
    using Key = std::vector<SourceKey>;
    Key key;
    key.reserve(sources.size());
    for (const auto& source : sources)
    {
        const auto& asset = *source.asset;
        const auto entry = asset.properties.find("entry_window");
        const auto path = std::filesystem::path(asset.source.physicalDirectory) / asset.assetPath;
        key.emplace_back(asset.canonicalName, path.u8string(), asset.assetDigest,
            entry == asset.properties.end() ? std::string{} : entry->second);
    }
    static std::mutex mutex;
    static std::map<Key, std::weak_ptr<const Data>> prepared;
    const std::lock_guard<std::mutex> guard(mutex);
    for (auto item = prepared.begin(); item != prepared.end();)
        if (item->second.expired()) item = prepared.erase(item);
        else ++item;
    const auto existing = prepared.find(key);
    const auto shared = existing == prepared.end() ? nullptr : existing->second.lock();
    auto candidate = shared ? nullptr : std::make_shared<Data>();
    std::set<std::string> entries;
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
        if (shared) continue;
        std::string parseError;
        if (!candidate->interpreter.AppendSource(path, bytes, parseError))
        {
            message = asset.canonicalName + ": " + parseError;
            return GuiAssetCatalogStatus::ParseFailed;
        }
        candidate->loadedSources.push_back(asset.canonicalName);
        const auto entry = asset.properties.find("entry_window");
        if (entry != asset.properties.end() && !entry->second.empty()
            && entries.insert(entry->second).second)
        {
            candidate->entryWindows.push_back(entry->second);
        }
    }

    if (shared)
    {
        data_ = shared;
        message.clear();
        return GuiAssetCatalogStatus::Ok;
    }
    for (const std::string& entry : candidate->entryWindows)
    {
        if (!candidate->interpreter.FindWindow(entry))
        {
            message = "GUI entry window '" + entry
                + "' was declared but not defined by the ordered sources";
            return GuiAssetCatalogStatus::EntryWindowMissing;
        }
    }

    const auto& documents = candidate->interpreter.Documents();
    if (!gui::CompileGuiDataDefaults(documents, candidate->defaults, message))
        return GuiAssetCatalogStatus::ParseFailed;
    candidate->interpreter.PrepareLayouts();
    auto conditions = std::make_shared<gui::GuiConditions>();
    std::vector<const gui::WidgetDefinition*> widgets;
    for (const auto& window : candidate->interpreter.Windows())
    {
        if (!window.defaultLayout) conditions->Prepare(window.layoutVariant);
        widgets.push_back(&window);
    }
    for (const auto& entry : candidate->interpreter.Templates()) widgets.push_back(&entry.second);
    while (!widgets.empty())
    {
        const auto* widget = widgets.back();
        widgets.pop_back();
        conditions->Prepare(widget->visibleWhen);
        conditions->Prepare(widget->enabledWhen);
        for (const auto& child : widget->children) widgets.push_back(&child);
    }
    candidate->defaults.PrepareListConditions(*conditions);
    candidate->defaults.SetConditions(std::move(conditions));
    for (const auto& document : documents)
        for (const auto& section : document.root.fields)
            if (section.value.block)
                for (const auto& entry : section.value.block->fields)
                    if (entry.value.block)
                        for (const auto& field : entry.value.block->fields)
                            if (field.name == "name" && !field.value.scalar.empty())
                                candidate->graphics[{section.name, entry.name, field.value.scalar}] = entry.value.block.get();
    prepared[std::move(key)] = candidate;
    data_ = std::move(candidate);
    message.clear();
    return GuiAssetCatalogStatus::Ok;
}

std::shared_ptr<const gui::GuiConditions> GuiAssetCatalog::PrepareBindingConditions(
    const std::vector<presentation_contract::PresentationAsset>& assets) const
{
    auto predicates = std::make_shared<gui::GuiConditions>(Conditions());
    std::vector<const presentation_contract::PresentationAssetNode*> pending;
    for (const auto& asset : assets)
    {
        const bool hasContent = asset.kind == "desktop_view" || asset.kind == "gui_action_binding";
        if (!hasContent && asset.kind != "desktop_map" && asset.kind != "desktop_map_brush") continue;
        if (hasContent)
            for (const auto& node : asset.content) pending.push_back(&node);
        while (!pending.empty())
        {
            const auto& node = *pending.back();
            pending.pop_back();
            if (node.block)
            {
                for (const auto& child : node.children) pending.push_back(&child);
            }
            else if (node.key == "when" || node.key == "accept_when" || node.key == "preload_when" || node.key == "condition")
                predicates->Prepare(node.value);
        }
        for (const auto& [key, value] : asset.properties)
            if (key == "when" || (key.size() >= 5 && key.compare(key.size() - 5, 5, "_when") == 0)
                || (asset.kind == "desktop_map" && key.find("_when.") != std::string::npos))
                predicates->Prepare(value);
    }
    return predicates;
}

gui::GuiDeclarativeDataStore GuiAssetCatalog::CreateDataStore() const
{
    gui::GuiDeclarativeDataStore local;
    *local.Registry() = data_->defaults;
    return local;
}

const gui::GuiObject* GuiAssetCatalog::FindGraphic(std::string_view group, std::string_view type, std::string_view name) const
{
    const auto found = data_->graphics.find({group, type, name});
    return found == data_->graphics.end() ? nullptr : found->second;
}

}
