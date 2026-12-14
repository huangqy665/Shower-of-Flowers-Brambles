#pragma once

#include <iostream>
#include "gui_resource_publisher.hpp"

namespace dillen::tests {

inline bool CheckGuiResourceMetadata()
{
    using Node = presentation_contract::PresentationAssetNode;
    const auto scalar = [](std::string key, std::string value) { Node node; node.key = std::move(key); node.value = std::move(value); return node; };
    const auto block = [](std::string key, std::vector<Node> children) { Node node; node.key = std::move(key); node.block = true; node.children = std::move(children); return node; };
    presentation_contract::PresentationAsset asset;
    asset.canonicalName = "tools.resource_metadata";
    asset.kind = "gui_resource_binding";
    asset.content = {
        block("resource", {scalar("name", "icon"), block("candidate", {scalar("kind", "sprite"), scalar("value", "icon"), scalar("exact_frames", "21")})}),
        block("resource", {scalar("name", "button"), block("candidate", {scalar("kind", "sprite"), scalar("value", "button"), scalar("min_frames", "2")})}),
        block("resource", {scalar("name", "photo"), block("candidate", {scalar("kind", "texture"), scalar("source", "key"), scalar("prefix", "images/"), scalar("suffix", ".dds"), scalar("source_leaf", "yes")})}),
        block("resource", {scalar("name", "position"), block("candidate", {scalar("kind", "position"), scalar("value", "entry_position")})})};
    adapter::GuiResourcePublisher publisher;
    presentation::gui::GuiDataRegistry data;
    std::string message;
    if (!publisher.Bind({asset}, message)) { std::cerr << message << '\n'; return false; }
    data.Set("key", "valid_image");
    publisher.PublishWithMetadata(data, [](const auto& kind, const auto& name) -> std::optional<adapter::GuiResourcePublisher::Resource> {
        if (kind == "sprite") return adapter::GuiResourcePublisher::Resource{name, name == "icon" ? 21u : 2u, {}, {}};
        if (kind == "position") return adapter::GuiResourcePublisher::Resource{name, {}, 12.5, -4.0};
        return adapter::GuiResourcePublisher::Resource{name, {}, {}, {}};
    });
    if (!data.ResolveBool("icon.available") || data.ResolveNumber("icon.frames") != 21
        || !data.ResolveBool("button.available") || data.ResolveText("photo") != "images/valid_image.dds"
        || data.ResolveNumber("position.x") != 12.5 || data.ResolveNumber("position.y") != -4) return false;
    data.Set("key", "../escaped");
    int unsafeCalls = 0;
    publisher.PublishWithMetadata(data, [&](const auto& kind, const auto& name) -> std::optional<adapter::GuiResourcePublisher::Resource> {
        if (kind == "texture") ++unsafeCalls;
        if (kind == "sprite") return adapter::GuiResourcePublisher::Resource{name, 1u, {}, {}};
        return adapter::GuiResourcePublisher::Resource{name, {}, {}, {}};
    });
    if (unsafeCalls || data.ResolveBool("photo.available") || data.ResolveBool("icon.available")
        || data.ResolveBool("button.available") || data.ResolveBool("position.available")
        || data.Find("position.x") || data.Find("icon.frames")) return false;
    publisher.Publish(data, [](const auto&, const auto& name) -> std::optional<std::string> { return name; });
    if (data.ResolveBool("icon.available") || data.ResolveBool("position.available")) return false;
    auto invalid = asset;
    invalid.content.front().children.back().children.back().value = "0";
    if (publisher.Bind({invalid}, message)) return false;
    return true;
}

}
