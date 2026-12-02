#pragma once

#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "gui_text_layout.hpp"
#include "text_atlas.hpp"

struct FontPage
{
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
    dillen::presentation::gui::GuiFontFace metrics;
    std::unique_ptr<dillen::presentation::TextAtlas> bitmap;
    std::map<char32_t, dillen::presentation::gui::GuiGlyphBox> glyphs;
};

class FontBackend
{
public:
    void Load(const std::vector<dillen::presentation_contract::PresentationAsset>& assets,
        const dillen::presentation::gui::GuiInterpreter& interpreter,
        const std::set<std::string>& styles, std::string_view extraText = {});
    dillen::presentation::gui::GuiFontSource Source();
    const std::map<std::string, FontPage>& Pages() const { return pages_; }

private:
    std::map<std::string, FontPage> pages_;
};
