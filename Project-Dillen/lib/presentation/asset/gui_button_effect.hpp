#pragma once

#include <filesystem>
#include <string>
#include <string_view>

#include "gui_draw_list.hpp"

namespace dillen::presentation {

struct GuiButtonStateEffect
{
    gui::GuiSampler sampler = gui::GuiSampler::PointWrap;
    gui::GuiColourEffect Sample(gui::GuiVisualState state) const;
};

bool LoadGuiButtonStateEffect(const std::filesystem::path& path,
    GuiButtonStateEffect& effect, std::string& message);

bool CompileGuiButtonStateEffect(std::string_view source,
    GuiButtonStateEffect& effect, std::string& message);

}
