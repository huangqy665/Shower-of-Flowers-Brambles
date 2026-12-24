#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "gui_action_bridge.hpp"
#include "gui_asset_catalog.hpp"
#include "gui_resource_publisher.hpp"
#include "gui_backend.hpp"
#include "gui_runtime.hpp"
#include "gui_text_layout.hpp"

namespace dillen::desktop {

struct DesktopLabel
{
    int x, y;
    std::string_view text;
};

struct DesktopGlyphRun
{
    std::string texture;
    presentation::gui::GuiFontFace metrics;
    std::vector<presentation::gui::GuiGlyphBox> glyphs;
    int space = 0;
};

struct DesktopOrientedGlyph
{
    std::string texture;
    presentation::gui::GuiRect source;
    double centreX, centreY;
    float degrees, scaleX, scaleY;
};

struct DesktopCaption
{
    std::string text, font;
    int left = 0, baseline = 0;
    double height = 0, maxWidth = 0;
    bool clockwise = false;
    bool centred = false;

    bool operator==(const DesktopCaption& other) const
    {
        return left == other.left && baseline == other.baseline && height == other.height && maxWidth == other.maxWidth
            && clockwise == other.clockwise && centred == other.centred && text == other.text && font == other.font;
    }
};

struct DesktopImage
{
    std::string path;
    int left, top, width, height;
    std::uint32_t colour = 0xFFFFFFFFu;
    std::string mask;
    int frame = 0, frames = 1;
    bool greenBlueMask = false;
    std::vector<DesktopCaption> captions;
    float rotationDegrees = 0;

    bool operator==(const DesktopImage& other) const
    {
        return left == other.left && top == other.top && width == other.width && height == other.height && path == other.path
            && colour == other.colour && mask == other.mask && frame == other.frame && frames == other.frames
            && greenBlueMask == other.greenBlueMask && captions == other.captions && rotationDegrees == other.rotationDegrees;
    }
};

struct DesktopGuiInput
{
    int mouseX = -1, mouseY = -1;
    bool pressed = false, released = false, leftDragged = false;
    bool secondaryPressed = false, secondaryReleased = false;
    double wheel = 0;
    std::vector<presentation::gui::GuiKeyEvent> keysPressed;
    std::vector<std::string> textInput;
    bool hasPreedit = false;
    std::string preedit;
    int preeditStart = 0, preeditLength = 0;
};

class DesktopGui
{
public:
    DesktopGui();
    ~DesktopGui();
    DesktopGui(const DesktopGui&) = delete;
    DesktopGui& operator=(const DesktopGui&) = delete;

    bool Open(const presentation::GuiAssetCatalog& catalog,
        const std::vector<presentation_contract::PresentationAsset>& assets,
        const std::filesystem::path& contentRoot, std::string& message,
        presentation::gui::GuiBackend& backend);
    void Close();
    bool Preload(const std::vector<std::string>& windows, std::string& message);
    void SetImages(std::vector<DesktopImage> images);
    DesktopGlyphRun BitmapRun(const std::string& style, const std::string& text);
    void SetOrientedGlyphs(std::vector<DesktopOrientedGlyph> glyphs);
    void SetLabels(const std::vector<DesktopLabel>& labels, const std::string& font, const std::string& fallbackFont,
        int pixels, int padding, int maxLabels, int placeholderX, int placeholderY, double opacity);
    bool NeedsRedraw(int width, int height, std::uint64_t revision) const;
    bool Draw(const std::vector<std::string>& windows, const presentation::gui::GuiLayoutContext& context,
        int width, int height, std::string& message, std::uint64_t revision = 0);
    std::size_t MapVertexCount() const;
    std::uint64_t CoverRevision() const;
    void VisitCovers(const std::function<void(presentation::gui::GuiRect, bool wheelOnly)>& visit) const;
    bool Input(const DesktopGuiInput& input,
        const std::function<void(const presentation::gui::GuiActionContext&)>& dispatch);
    bool WantsTextInput() const;
    presentation::gui::GuiRect TextInputRect() const;
    std::string TooltipText() const;
    const presentation::gui::GuiObject* FindGraphic(std::string_view group, std::string_view type, std::string_view name) const;
    bool Locate(std::string_view window, std::string_view widget, std::string_view list,
        int index, int& x, int& y) const;
    std::optional<adapter::GuiResourcePublisher::Resource> ResourceMetadata(
        std::string_view kind, std::string_view name) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
