#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "gui_interpreter.hpp"
#include "gui_render_queue.hpp"

namespace dillen::presentation::gui {

struct GuiRuntimeInputState;

enum class GuiVisualState { Up, Over, Down, Disabled };
enum class GuiSampler { TextureDefault, PointWrap, LinearWrap, PointClamp };

struct GuiColourEffect
{
    std::array<float, 4> additive{};
    std::array<float, 3> grayscaleWeights{};
    bool grayscale = false;
    GuiSampler sampler = GuiSampler::TextureDefault;

    void ApplyGrayscale()
    {
        grayscale = true;
        grayscaleWeights = {0.212671f, 0.715160f, 0.072169f};
    }

    bool operator==(const GuiColourEffect& other) const
    {
        return additive == other.additive && grayscaleWeights == other.grayscaleWeights
            && grayscale == other.grayscale && sampler == other.sampler;
    }
};

// The interface, reduced to a list of rectangles -- for the GUI interpreter.
//
// This is the same idea `presentation/overlay.hpp` states for the control-tree
// panel, and deliberately NOT the same type. OverlayQuad lives in
// dillen::presentation, which links the Kernel, the World and FreeType; using
// it here would give the interpreter those dependencies and undo the one
// property its own target exists to keep. Two quad types is a real cost and
// this is what it buys: the whole "which rectangles" decision stays reachable
// from a probe with no world, no catalog and no GPU in the process.
//
// What a quad carries that OverlayQuad does not, and why each is needed rather
// than nice:
//
//   * a source rect independent of the destination. OverlayQuad reuses one
//     size for both, which is right for a glyph and wrong for a sprite: every
//     scale mode and every nine-slice patch is precisely a case where the two
//     differ.
//   * a texture name. The font path has exactly one atlas; the GUI corpus
//     names 1,646 sprite textures across 51 .gfx files, so the quad has to say
//     which one it samples.
//   * a clip rect. A resolved widget may be clipped by an ancestor, and a
//     backend that clipped by redrawing would get a different answer than one
//     that used a scissor.
//
// Text is NOT turned into quads here. Glyph placement needs a font atlas,
// which lives in dillen::presentation for the same reason OverlayQuad does, so
// this list carries sprite geometry and the interpreter's own
// GuiTextCommand list is drawn alongside it by whoever has the atlas.

enum class GuiScaleMode
{
    // The source fills the destination, aspect ignored.
    Stretch,
    // The source is fitted inside the destination, aspect kept, centred.
    Contain,
    // No scaling at all: the smaller of the two is centred in the larger, and
    // a source bigger than the destination is cropped from its middle.
    Center
};

// `scaleMode` is authored text, and the corpus spells the same intent several
// ways. Unrecognised values fall back to Stretch, which is what the original
// renderer did -- a sprite drawn at the wrong aspect is a visible bug, a
// sprite not drawn at all looks like missing content.
GuiScaleMode ResolveScaleMode(std::string_view value);

// Splits `total` between two margins that may not both fit.
//
// Lifted out of the D3D9 host unchanged, because it is arithmetic and not
// graphics. When the two requested margins exceed the space, both are scaled
// down proportionally and the second takes the remainder, so the pair always
// sums to exactly `total` and no rounding gap opens between the patches of a
// nine-slice.
void FitSlicePair(
    int total,
    int requestedFirst,
    int requestedSecond,
    int& first,
    int& second
);

// The destination a source of the given size occupies inside `target` when the
// aspect ratio is preserved and the result centred.
GuiRect ContainRect(
    const GuiRect& target,
    int sourceWidth,
    int sourceHeight
);

// One (source, destination) pair of a nine-slice, up to nine of them. Patches
// that would have no area are omitted rather than emitted empty.
struct GuiSlicePatch
{
    GuiRect source;
    GuiRect destination;
};

std::vector<GuiSlicePatch> SliceNine(
    const GuiRect& sourceFrame,
    const GuiRect& target,
    const GuiNineSliceInsets& insets
);

struct GuiDrawQuad
{
    // Where it goes, in viewport pixels.
    GuiRect destination;
    // Where it samples, in texels of `texture`. Zero area means the quad is a
    // flat fill of `colour` and `texture` is empty.
    GuiRect source;
    // The sprite resource name, as the .gfx declared it. Empty for a fill.
    // Resolving this to an uploaded texture is the backend's job; nothing
    // here opens a file.
    std::string texture;
    // 0xAABBGGRR, the byte order presentation's overlay path already uses, so
    // a backend that can upload one can upload the other.
    std::uint32_t colour = 0xFFFFFFFFu;
    GuiRect clip;
    bool hasClip = false;
    // Carried through from the render queue so a backend can draw the list in
    // order with no sorting of its own, and a probe can check that order.
    int zOrder = 0;
    std::size_t order = 0;
    GuiColourEffect effect;
};

struct GuiDrawListContext
{
    // How big is the decoded image behind a sprite resource?
    //
    // The interpreter knows the sprite declaration -- its frame count, layout
    // and animation -- but a frame's rect in texels needs the page's real
    // dimensions, and only whoever decoded it knows those. Asking rather than
    // assuming is the same seam the five resolvers on GuiLayoutContext are.
    // Returning false means the sprite could not be resolved, and the widget
    // is skipped rather than drawn from a guessed size.
    std::function<bool(std::string_view name, int& width, int& height)>
        textureSize;
    // Drives frame selection for animated sprites.
    std::uint64_t animationTimeMilliseconds = 0;
    const GuiRuntimeInputState* inputState = nullptr;
    std::function<bool(const SpriteResource&, GuiVisualState, GuiColourEffect&)> spriteEffect;
    std::function<std::string(const std::string& file, int& width, int& height)> textureFile;
};

// Turns an ordered render queue into quads.
//
// Covers the sprite-bearing commands: Image, Button, WindowFrame and ColorBox.
// Text is a separate list (see the note at the top). ProgressBar, ScrollBar,
// IndexedMap and Custom are NOT emitted -- each is a widget with its own
// geometry and its own file in the D3D9 host, and lumping them in here as
// plain sprites would draw something plausible and wrong. They are skipped,
// and `GuiDrawListReport::skipped` counts them so a caller can tell "not
// implemented yet" from "nothing to draw".
struct GuiDrawListReport
{
    std::size_t quads = 0;
    // Commands whose widget type this builder does not emit yet.
    std::size_t unsupportedType = 0;
    // Commands naming a sprite the context could not size.
    std::size_t unresolvedTexture = 0;
    std::size_t unresolvedEffect = 0;
    std::size_t invalidChartData = 0;
};

std::vector<GuiDrawQuad> BuildGuiDrawList(
    const GuiInterpreter& interpreter,
    const std::vector<GuiRenderCommand>& commands,
    const GuiDrawListContext& context,
    GuiDrawListReport& report
);

}
