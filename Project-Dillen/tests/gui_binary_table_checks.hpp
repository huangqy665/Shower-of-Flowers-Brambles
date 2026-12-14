#pragma once

#include "gui_binary_table.hpp"
#include "package_content_digest.hpp"

namespace dillen::tests {

inline bool CheckGuiBinaryTable()
{
    using Node = presentation_contract::PresentationAssetNode;
    const auto scalar = [](std::string key, std::string value) { Node node; node.key = std::move(key); node.value = std::move(value); return node; };
    const auto field = [&](std::string name, std::string offset) { Node node; node.key = "field"; node.block = true; node.children = {scalar("name", name), scalar("offset", offset), scalar("type", "u32")}; return node; };
    std::string bytes;
    const auto word = [&](std::uint32_t value) {
        for (std::size_t byte = 0; byte < 4; ++byte) bytes.push_back(static_cast<char>((value >> (byte * 8)) & 255));
    };
    word(0); word(2); word(2); word(23); word(1); word(7);
    presentation_contract::PresentationAsset asset;
    asset.canonicalName = "tools.binary_table";
    asset.kind = "gui_binary_table";
    asset.properties = {{"name", "rows"}, {"source", "fixture"}, {"digest", kernel::ComputeContentDigest(bytes)},
        {"format", "counted_u32le_records"}, {"group_source", "selection"}, {"record_size", "8"},
        {"max_rows", "32"}, {"max_groups", "16"}, {"max_bytes", "1024"}};
    asset.content = {field("category", "0"), field("target", "4")};
    const auto read = [&](const std::string& path, std::size_t limit, std::string& output, std::string&) {
        if (path != "fixture" || bytes.size() > limit) return false;
        output = bytes;
        return true;
    };
    adapter::GuiBinaryTable table;
    presentation::gui::GuiDataRegistry data;
    std::string message;
    if (!table.Bind({asset}, read, message)) return false;
    data.Set("selection", std::int64_t{1});
    table.Publish(data);
    const auto* rows = data.FindList("rows");
    if (!rows || rows->items.size() != 2 || !data.ResolveBool("rows.available")
        || std::get<std::int64_t>(*rows->items.front().Find("category")) != 2
        || std::get<std::int64_t>(*rows->items.front().Find("target")) != 23) return false;
    const auto identity = rows->items.front().id, revision = rows->revision;
    table.Publish(data);
    if (data.FindList("rows")->revision != revision || data.FindList("rows")->items.front().id != identity) return false;
    data.Set("selection", std::int64_t{0});
    table.Publish(data);
    if (!data.ResolveBool("rows.available") || !data.FindList("rows")->items.empty()) return false;
    data.Set("selection", std::int64_t{3});
    table.Publish(data);
    if (data.ResolveBool("rows.available") || !data.FindList("rows")->items.empty()) return false;
    data.Set("selection", std::string{"1"});
    table.Publish(data);
    if (data.ResolveText("rows.status") != "fault") return false;
    auto invalid = asset;
    invalid.properties["digest"] = std::string(64, '0');
    if (table.Bind({invalid}, read, message)) return false;
    invalid = asset;
    invalid.properties["max_rows"] = "1";
    if (table.Bind({invalid}, read, message)) return false;
    bytes.pop_back();
    invalid = asset;
    invalid.properties["digest"] = kernel::ComputeContentDigest(bytes);
    if (table.Bind({invalid}, read, message)) return false;
    data.Set("selection", std::int64_t{1});
    table.Publish(data);
    return data.ResolveBool("rows.available") && data.FindList("rows")->items.size() == 2;
}

}
