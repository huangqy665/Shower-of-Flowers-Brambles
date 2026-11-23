#pragma once

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

#include "gui_draw_list.hpp"

namespace dillen::apps {

struct PlayerImageBinding
{
    presentation::gui::GuiResolvedWidget widget;
    std::filesystem::path source;
    std::string fit;
};

inline std::vector<presentation::gui::GuiDrawQuad> BuildPlayerImageDrawList(
    const presentation::gui::GuiInterpreter& interpreter,
    std::vector<presentation::gui::GuiRenderCommand> queue,
    const presentation::gui::GuiDrawListContext& context,
    const std::vector<PlayerImageBinding>& bindings,
    const std::function<std::string(const std::filesystem::path&, int&, int&)>& load,
    presentation::gui::GuiDrawListReport& report)
{
    namespace gui = presentation::gui;
    for (std::size_t index = 0; index < queue.size(); ++index) queue[index].order = index;
    auto quads = gui::BuildGuiDrawList(interpreter, queue, context, report);
    for (const auto& binding : bindings)
    {
        if (!binding.widget.definition || !binding.widget.visible || binding.source.empty()) continue;
        const auto command = std::find_if(queue.begin(), queue.end(), [&](const auto& candidate) {
            const auto* widget = candidate.widget;
            return candidate.type == gui::GuiRenderCommandType::Image && widget
                && widget->definition == binding.widget.definition
                && widget->listName == binding.widget.listName && widget->listItemId == binding.widget.listItemId
                && widget->listIndex == binding.widget.listIndex;
        });
        if (command == queue.end()) continue;
        if (std::count_if(quads.begin(), quads.end(), [&](const auto& quad) { return quad.order == command->order; }) != 1)
            throw std::runtime_error("image binding requires one native image quad");
        auto& quad = *std::find_if(quads.begin(), quads.end(), [&](const auto& item) { return item.order == command->order; });
        int width = 0, height = 0;
        const auto texture = load(binding.source, width, height);
        if (texture.empty() || width <= 0 || height <= 0 || quad.destination.width <= 0 || quad.destination.height <= 0)
            throw std::runtime_error("image binding has no valid texture or native rectangle: " + binding.source.string());
        quad.texture = texture;
        quad.source = {0, 0, width, height};
        if (binding.fit == "cover")
        {
            const double scale = std::max(static_cast<double>(quad.destination.width) / width,
                static_cast<double>(quad.destination.height) / height);
            quad.source.width = std::clamp(static_cast<int>(std::lround(quad.destination.width / scale)), 1, width);
            quad.source.height = std::clamp(static_cast<int>(std::lround(quad.destination.height / scale)), 1, height);
            quad.source.x = (width - quad.source.width) / 2;
            quad.source.y = (height - quad.source.height) / 2;
        }
        else if (binding.fit == "contain") quad.destination = gui::ContainRect(quad.destination, width, height);
        else if (binding.fit != "stretch") throw std::runtime_error("unsupported image fit: " + binding.fit);
    }
    return quads;
}

}
