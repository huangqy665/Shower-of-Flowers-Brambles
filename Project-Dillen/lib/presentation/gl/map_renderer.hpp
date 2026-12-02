#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "map_entity_index.hpp"
#include "map_index_raster.hpp"
#include "map_view.hpp"
#include "overlay.hpp"

namespace dillen::presentation::gl {

enum class MapLineKind
{
    ProvinceBoundary,
    RegionBoundary,
    CountryBoundary,
    River
};

// The map renderer: a window, an OpenGL 3.3 core context, one indexed map
// surface and presentation-only line passes.
//
// Everything that can be got wrong without a GPU has already been got wrong
// somewhere else and fixed there. The morph, the camera, the projection table
// and the index raster are all covered by probes that run headless in the
// standard suite. What is left here is genuinely a backend: create a context,
// upload the map assets, draw the indexed surface and its vector edges, and
// read a pick result back when requested.
//
// HOW IT DRAWS 14187 PROVINCES AT NO PER-PROVINCE COST
//
// It does not draw provinces. It draws one tessellated lat/lon grid, and the
// fragment shader turns (u,v) into a colour from three immutable views:
//
//   * an R16UI identity texture -- the source province identity;
//   * an R16UI presentation-surface texture produced by MapBoundaryTopology;
//   * an RGBA8 palette, 128x128, indexed by that number.
//
// So the per-frame cost is O(screen pixels) and the per-province cost is one
// palette texel, refreshed only when the projection changes. A million-province
// map would cost the same to draw.
//
// The index texture is NEAREST with no mipmaps, and that is not a quality
// setting. Interpolating two province indices produces a third index that
// belongs to an unrelated province on the other side of the map. There is no
// filtering that is meaningful on identity data.

struct MapRendererOptions
{
    std::string title = "Dillen Map";
    std::uint32_t windowWidth = 1280;
    std::uint32_t windowHeight = 720;
    // Grid tessellation. 512x256 quads is smooth on a sphere and costs a
    // quarter of a million triangles, which is nothing next to the pixels.
    std::uint32_t gridColumns = 512;
    std::uint32_t gridRows = 256;
    // Off by default so a smoke test can create a context, upload, draw one
    // frame and exit without anyone watching.
    bool visible = true;
    // A visible window that cannot be resized is a window that has decided
    // what size the player's screen is. The offscreen targets are rebuilt to
    // match, which is the part that has to exist for this to be more than a
    // flag.
    bool resizable = true;
    // Whether MapPointAt may read the (u,v) attachment back to the CPU.
    //
    // Off by default: the shipped viewer anchors its zoom on the PROVINCE
    // under the cursor, which comes from the id attachment and a centroid
    // table. The attachment itself remains internal because vector map edges
    // use it to reject geometry from the hidden side of the globe; this flag
    // controls only the synchronous CPU readback API.
    //
    // It stays available because it is the only exact answer to "what map
    // point is this pixel" -- inverting the morph at an arbitrary bend is not
    // possible -- and the renderer's own gates use it to check that the wrap
    // puts the camera's longitude under the middle of the screen. A diagnostic
    // with a stated purpose, rather than a target nobody could account for.
    bool mapPointReadback = false;
};

// One frame of input, already reduced to what a map viewer asks about.
//
// SDL does not leave this module. An application that had to include SDL to
// read a mouse position would be an application that has to be built against
// the platform backend, and then "delete the renderer" stops being a
// mechanical removal.
struct MapInput
{
    bool quit = false;
    // Window coordinates, origin top left -- the same space the control layout
    // works in, so a hit test needs no conversion.
    std::int32_t mouseX = 0;
    std::int32_t mouseY = 0;
    // Went down during this frame, not "is held". A viewer wants edges.
    bool pressed = false;
    // Went up during this frame. GUI routing needs the matching edge so a
    // press can become release/click rather than remaining held forever.
    bool released = false;
    // The pointer moved while the left button was held during this frame.
    // Kept separate from map drag, which deliberately uses middle/right.
    bool leftDragged = false;
    // Notches this frame; positive is away from the viewer.
    double wheel = 0.0;
    // Held keys, as a direction rather than a key name.
    std::int32_t panX = 0;
    std::int32_t panY = 0;
    // Held: flattens towards a plane or curves towards a sphere.
    std::int32_t bend = 0;
    // A curvature the viewer asked for outright, or a negative number for "no
    // preference". Held keys move the value; these jump to it, which is what
    // makes the plane reachable without knowing it is 170 frames away.
    double bendPreset = -1.0;
    // A map mode the viewer asked for, by position, or -1 for "no change".
    //
    // On its own keys rather than sharing the number row with bendPreset: two
    // meanings on one key is a viewer that cannot offer both, and which one
    // wins would be decided by whichever branch happened to run first.
    std::int32_t modeSelect = -1;
    // Pressed this frame.
    bool step = false;
    // Edge, pressed this frame: cycle the terrain layer. On its own key for
    // the reason modeSelect is -- one key, one meaning.
    bool cycleTerrain = false;
    // The window changed size this frame; `viewportWidth` and
    // `viewportHeight` are the new one. A caller has to re-lay out anything
    // it positioned against the old size.
    bool resized = false;
    std::uint32_t viewportWidth = 0;
    std::uint32_t viewportHeight = 0;
    // Movement in pixels while the middle (or right) button is held. Turning a
    // globe by dragging it is the only interaction here that a person expects
    // to already work, so it is not left to the arrow keys.
    std::int32_t dragX = 0;
    std::int32_t dragY = 0;
};

enum class MapRendererStatus
{
    Ok,
    SdlInitFailed,
    WindowFailed,
    ContextFailed,
    ExtensionMissing,
    ShaderFailed,
    RasterInvalid
};

class MapRenderer
{
public:
    MapRenderer() = default;
    ~MapRenderer();
    MapRenderer(const MapRenderer&) = delete;
    MapRenderer& operator=(const MapRenderer&) = delete;

    MapRendererStatus Open(
        const MapRendererOptions& options,
        const MapIndexRaster& raster,
        std::string& message
    );
    void Close();
    bool IsOpen() const noexcept { return window_ != nullptr; }

    // RGBA8 per province index, row 0 reserved. Uploaded as a square texture;
    // the shader reconstructs the coordinate from PaletteSide().
    // Texels a palette upload must contain: PaletteSide() squared. Sized from
    // the map's province count at Open, so a caller fills what the map needs
    // rather than a constant that used to cap the world at 16383 regions.
    std::uint32_t PaletteSide() const noexcept;
    std::size_t PaletteSize() const noexcept;

    void SetPalette(const std::vector<std::uint32_t>& palette);
    void SetPatternPalette(const std::vector<std::uint32_t>& palette, const std::vector<std::uint32_t>& secondary,
        const std::vector<std::uint8_t>& mask, std::uint32_t width, std::uint32_t height, float period);

    // map/source/fx/hoi3/terrain_2_0.fx's province lookup state. Three bytes
    // per palette
    // slot: R is visibility, G is additive fog and B is winter strength.
    // Boundary coverage selects identities without interpolating their IDs.
    void SetProvinceEnvironment(
        const std::vector<std::uint8_t>& environmentRgb
    );

    // map/source/fx/hoi3/water.fx's spatial visibility field. Water samples
    // this scalar
    // through the original four-offset linear resolve; dimensions are
    // independent of the province raster (the original uses 1024x512).
    void SetMapVisibilityRaster(
        const std::vector<std::uint8_t>& visibility,
        std::uint32_t width,
        std::uint32_t height
    );

    // The colour of the polar caps -- the surface that closes the sphere where
    // the raster does not reach.
    //
    // Passed in rather than chosen here. A raster whose aspect is not 1:2
    // covers a band of latitude, so wrapping it leaves a hole at each pole;
    // the cap fills it and writes index 0, so picking there resolves to no
    // Entity rather than to whichever province the edge row happened to hold.
    // What colour that surface should be is the Package's business.
    void SetPolarFill(float red, float green, float blue, float alpha = 1.0f);

    // The per-pixel terrain layer, composited under the province colour.
    // `categories` is one byte per pixel -- a position in `colours`, or 255
    // for a pixel no terrain kind claimed -- in the index raster's row order;
    // `colours` are 0x00RRGGBB, at most 32. Sets the layer up; SetTerrainMix
    // decides how much of it shows (0 = province colour, 1 = terrain colour).
    void SetTerrainRaster(
        const std::vector<std::uint8_t>& categories,
        std::uint32_t width,
        std::uint32_t height,
        const std::vector<std::uint32_t>& colours
    );
    void SetTerrainMix(float mix);

    // Visual edges and the fill surface come from one presentation-only CPU
    // MapBoundaryTopology. Picking uses the dominant side of that coverage;
    // province IDs themselves are never filtered.
    void SetProvinceBorderStyle(
        float red,
        float green,
        float blue,
        float alpha,
        std::uint32_t widthPixels
    );

    // Styling for categorical boundary layers. Width is used by the uniform
    // fallback; an authored topology atlas carries its own exact coverage.
    // All hierarchy levels are classified on the CPU and composited once in
    // the map material, so shared nodes never accumulate independent caps.
    // Zero width or alpha disables only that layer.
    void SetMapLineStyle(
        MapLineKind kind,
        float red,
        float green,
        float blue,
        float alpha,
        float widthPixels
    );

    // Optional outer stroke for any map-line layer. `widthPixels` is measured
    // in source-raster pixels and added on each side of the main stroke; zero
    // width or alpha disables it.
    void SetMapLineOutlineStyle(
        MapLineKind kind,
        float red,
        float green,
        float blue,
        float alpha,
        float widthPixels
    );

    // One group id per dense province index. A boundary is emitted only where
    // two non-zero, different groups meet; sea and inland-water pixels are
    // removed before extraction. Both layers are generic projections: a
    // ruleset decides what its region and country-like partitions mean.
    void SetRegionBoundaryGroups(
        const std::vector<std::uint16_t>& groupsByProvinceIndex
    );
    void SetCountryBoundaryGroups(
        const std::vector<std::uint16_t>& groupsByProvinceIndex
    );

    // Compatibility name for the former single higher-order layer. It now
    // addresses CountryBoundary; new callers should state the layer they mean.
    void SetBoundaryGroups(
        const std::vector<std::uint16_t>& groupsByProvinceIndex
    );

    // Optional authored artwork for categorical boundary ribbons. Adjacent
    // atlas cells describe the two source pixels beside the canonical CPU
    // centreline; `cellRow` selects the hierarchy style and `repeatPixels`
    // enables authored along-line repetition such as HOI3's Country dashes.
    // Strength zero restores the uniform fallback.
    void SetMapLineTextureAtlas(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height,
        std::uint32_t cellsPerRow,
        std::uint32_t cellsPerColumn
    );
    void SetMapLineTextureStyle(
        MapLineKind kind,
        std::uint32_t cellColumn,
        std::uint32_t cellRow,
        float repeatPixels,
        float strength
    );
    void SetMapLineTextureSampling(
        float columnStep, float rowStep,
        float insetU, float insetV, float spanU, float spanV,
        float colourAlphaExponent
    );

    // The real HOI3/Vic2 river technique -- confirmed not against Alice's
    // port but against a live D3D9 capture of the actual game's own river
    // draw call (shader ps_0x54D38122495EC49F: samplers BaseTexture,
    // AnimatedTexture, Water; one float waterColorModValue), which turned
    // out to need TWO brush textures, not one:
    //   finalRGB   = AnimatedTexture.rgb
    //       + mix(BaseTexture.rgb, Water.rgb + waterColorModValue,
    //             AnimatedTexture.a)
    //   finalAlpha = BaseTexture.a
    // river_body.tga is BaseTexture here -- CLAMP-addressed in the real
    // shader (confirmed from the same capture), a static shape/shading and
    // coverage layer. SetTerrainColormapWater supplies
    // Water, sampled at each map point exactly as before. Independent of
    // SetMapLineTextureAtlas/SetMapLineTextureStyle's cell-selection atlas
    // system. River body and movement coordinates come from the captured
    // HOI3 strip layout and are stored directly in RiverRibbonVertex.
    void SetRiverTexture(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height
    );

    // AnimatedTexture in the formula above: WRAP-addressed in the real
    // shader (unlike SetRiverTexture's CLAMP) and scrolled along the
    // river's length over time for the flow illusion -- confirmed from the
    // same live capture, its vertex shader adds a uPresentationTime-scaled
    // offset to this texture's own coordinate only, leaving BaseTexture's
    // unscrolled. Its ALPHA channel decides how much of the water colour
    // replaces river_body's own colour, and its RGB is added on top as a
    // flow highlight. River coverage remains river_body's alpha.
    // Unused (river renders from SetRiverTexture's colour alone, tinted
    // flat) if this is never called.
    void SetRiverMovementTexture(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height
    );
    // terrain.bmp's own raw byte, one per pixel, same row order and
    // dimensions as SetTerrainRaster's categories -- NOT collapsed through
    // terrain.txt to a category position. Only the terrain detail sheet's
    // cell-selection reads this (see uDetailCells' shader comment); every
    // other use of "what kind of ground is this" stays on SetTerrainRaster's
    // category. Optional -- without it the detail sheet falls back to
    // indexing by category, as before this raster existed.
    void SetTerrainRaw(
        const std::vector<std::uint8_t>& raw,
        std::uint32_t width,
        std::uint32_t height
    );

    // The terrain detail sheet and its legacy blend map, both RGBA8. The sheet
    // is cellsPerSide x cellsPerSide distinct tiling ground albedos packed into
    // one square. SetTerrainDetail repacks those cells into independent GPU
    // texture-array layers before generating mipmaps, preventing unrelated
    // neighbouring atlas cells from bleeding into one another. When the raw
    // terrain raster is available, four adjacent terrain layers are blended
    // at each pixel boundary instead of switching in hard squares. The active
    // near-field path uses the sheet's RGB and the separately supplied grain
    // noise; SetTerrainAlpha remains accepted for legacy corpus material.
    void SetTerrainDetail(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height,
        std::uint32_t cellsPerSide
    );
    void SetTerrainAlpha(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height
    );

    // HOI3's own baked land colour, sampled directly (no tiling -- it is
    // already at the map's projection) and used in place of the flat
    // category colour and the detail grain both. It carries no water; call
    // SetTerrainWaterCategory with the category id the terrain raster's own
    // table marks is_water so those pixels keep the flat colour instead.
    void SetTerrainColormap(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height
    );
    // The same baked land art at up to 2x resolution, cross-faded in as the
    // camera comes in close. Optional -- without it the map just stays on
    // SetTerrainColormap at every zoom.
    void SetTerrainColormapClose(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height
    );
    // Phase 3 of the LOD/material plan: a genuinely tiled/chunked near
    // -field tier -- `rgba` holds columns * rows layers of tileSize x
    // tileSize each, row-major, at the source's own native resolution (no
    // downscale). Takes SetTerrainColormapClose's old place in the zoom
    // cross-fade when present; that call is still the fallback if this one
    // is never made. `nativeWidth`/`nativeHeight` are the TRUE source pixel
    // dimensions (needed so the shader's UV math cannot reach into an edge
    // tile's zero-padding) -- see the emitter's PackTextureTiles comment.
    void SetTerrainColormapNear(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t tileSize,
        std::uint32_t columns,
        std::uint32_t rows,
        std::uint32_t nativeWidth,
        std::uint32_t nativeHeight
    );
    // A desaturated, same-geometry relief shading of the same baked art,
    // applied to the flat POLITICAL colour (not the terrain layer) at a
    // low, capped weight -- always on when set, not gated by mode or by
    // terrain-layer strength.
    void SetPoliticalRelief(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height
    );
    // The corresponding water colour, applied only where the terrain raster
    // names uWaterCategory (SetTerrainWaterCategory).
    void SetTerrainColormapWater(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height
    );
    void SetTerrainWaterCategory(std::uint32_t category);

    // A small seamless wave pattern, tiled over open water -- the ocean's own
    // grain, since the detail sheet is a land atlas and none of its cells is
    // a wave pattern.
    void SetOceanTexture(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height
    );

    // A second, softer wave tile, coarser than SetOceanTexture and blended
    // in at low weight to break up its repeat at a zoomed-out view.
    void SetWaterBlurTexture(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height
    );

    // A faint neutral grain tiled over the entire map -- land, water, every
    // mode alike. No category of its own; it is the one universal material
    // layer, applied ahead of the selection highlight.
    void SetBaseTexture(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height
    );

    // A second noise octave folded into the base grain at a different
    // tiling, so its own repeat does not read as a grid either.
    void SetGrainNoiseTexture(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height
    );

    // A second, coarser-tiled shading layer -- a soft cloud-shadow pattern,
    // over the whole map like SetBaseTexture but at a much bigger scale and
    // only ever darkening.
    void SetOverlayTileTexture(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height
    );

    // The ocean's fake-specular normal map and the noise that keeps its
    // tiling from driving an obviously repeating glint. Both tile, both
    // water-only; see the shader's uHasSeaNormal comment for why this is
    // static rather than time-scrolled.
    void SetSeaNormalTexture(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height
    );
    void SetShimmerNoiseTexture(
        const std::vector<std::uint8_t>& rgba,
        std::uint32_t width,
        std::uint32_t height
    );

    // Per-pixel inland-water features. Bit 0 marks source river pixels and
    // bit 1 marks filled inland water. The renderer strokes rivers and fills
    // lakes separately; identity and picking remain on the province raster.
    void SetWaterRaster(
        const std::vector<std::uint8_t>& water,
        std::uint32_t width,
        std::uint32_t height
    );
    void SetLandCoverageRaster(
        const std::vector<std::uint8_t>& coverage,
        std::uint32_t width,
        std::uint32_t height
    );
    void SetRiverWidthRaster(
        const std::vector<std::uint8_t>& riverWidth,
        std::uint32_t width,
        std::uint32_t height
    );

    // How far past the raster the grid currently runs, in map v. Zero when the
    // raster already reaches the poles (aspect 1:2) or when the bend is too
    // low for a pole to exist. Exposed so a gate can assert the cap is there
    // at all -- a cap that silently stopped being drawn would look exactly
    // like the hole it was added to close.
    double PolarPad() const noexcept;

    // The province the map shader tints. 0 is none, which is what an
    // unselected client state means. The tint is applied by the SAME fragment
    // shader invocation that writes the id attachment, so the province that
    // lights up and the province a pick returns cannot disagree.
    void SetSelection(std::uint16_t provinceIndex);

    // Single channel coverage, `width * height` bytes. Uploaded as an R8
    // texture for the overlay pass to sample.
    void SetFontAtlas(
        const std::vector<std::uint8_t>& coverage,
        std::uint32_t width,
        std::uint32_t height
    );

    // Draws the map into the offscreen targets and blits the colour to the
    // window. It does NOT present: an overlay has to land on top of it first.
    void Draw(const MapProjection& projection, const MapCamera& camera);

    // Screen space quads, in the order given, alpha blended over whatever the
    // map left. Solid quads are their colour; textured quads multiply it by
    // the atlas coverage.
    void DrawOverlay(const std::vector<OverlayQuad>& quads);

    // A flat overview of the whole map, drawn into the corner `rect` names
    // (window pixels, origin top left, the overlay's coordinate space), with
    // a frame and a box showing where the main view is looking. Always flat,
    // whatever the main camera's bend -- it is the same textured quad the
    // shader would draw at bend 0 -- and reads `camera` only to place the box.
    //
    // Call after Draw() and before DrawOverlay(): like the overlay it writes
    // the default framebuffer, and it belongs under the status text.
    //
    // `boxOpacity` is the locator box's alpha: 1 while the main view moves, 0
    // once it has settled, a caller easing between the two so the box marks a
    // move in progress rather than sitting on a still map. <= 0 draws no box.
    // The box is clipped to the overview frame -- what shows is the part of
    // the view that is on the map, redrawn as a rectangle that fits.
    void DrawInset(
        const MapProjection& projection,
        const MapCamera& camera,
        std::int32_t x,
        std::int32_t y,
        std::int32_t width,
        std::int32_t height,
        float boxOpacity
    );

    void Present();

    // Rebuilds the offscreen attachments at a new drawable size. Called for
    // you when PollInput sees the window change; public so a host that drives
    // its own event loop can too.
    void Resize(std::uint32_t width, std::uint32_t height);

    // Drains the platform event queue and returns the frame's input. Also the
    // only place the window can ask to be closed.
    MapInput PollInput();

    // The province index under a window pixel, or 0 for none.
    //
    // Read back from an integer render target rather than derived from the
    // morph. Inverting the bend analytically is not possible for arbitrary b,
    // and a renderer that picks what it drew cannot disagree with what the
    // viewer sees.
    // A synchronous readback: it stalls until the GPU has finished the frame.
    // Correct, exact, and the right thing for a click or a probe -- and the
    // wrong thing to call every frame, which is what RequestPick is for.
    std::uint16_t PickAt(std::uint32_t x, std::uint32_t y);

    bool CheckBoundaryWrap(const MapCamera& restoreCamera, double nearDistance, std::string& message);

    // Asks for the province under a pixel WITHOUT waiting for it.
    //
    // Hover has to be sampled continuously, and doing that with PickAt put a
    // full pipeline stall in every frame: the CPU asked the GPU for a pixel it
    // had not drawn yet and blocked until it had. The read is issued into a
    // pixel pack buffer instead and collected on a later frame, so nothing
    // waits. The answer is one or two frames old, which for a cursor is
    // invisible and for a click would not be -- hence two entry points rather
    // than one.
    void RequestPick(std::uint32_t x, std::uint32_t y);
    // The most recent completed request, or 0 before any has completed.
    std::uint16_t LastPick() const noexcept;

    // The index -> Entity table this widget resolves picks through.
    //
    // Held here so the widget's own API answers in stable identities. Before
    // this every caller took a raster index out of PickAt and converted it
    // itself, which put the one piece of the map that is not a position -- the
    // identity -- outside the widget that produced it, and made every host
    // repeat the conversion.
    void SetEntityIndex(const MapEntityIndex* entities) noexcept;

    // The Entity under a window pixel, or empty.
    //
    // This is the entry point a host should use. PickAt and LastPick remain
    // for the backend's own gates, which have to assert about raster indices
    // because that is what the id attachment holds.
    kernel::EntityId PickEntityAt(std::uint32_t x, std::uint32_t y);
    kernel::EntityId LastPickedEntity() const noexcept;

    // The map point under a window pixel. False when the pixel is off the map.
    //
    // Read out of a render target rather than computed, for the same reason
    // picking is: inverting the morph analytically is not possible at an
    // arbitrary bend, and a value the fragment shader already had is exact by
    // construction. It is what lets a wheel zoom towards the cursor instead of
    // towards the middle of the screen.
    bool MapPointAt(
        std::uint32_t x,
        std::uint32_t y,
        double& u,
        double& v
    );

    // The colour at a window pixel, 0xAABBGGRR, read from the default
    // framebuffer -- so before DrawOverlay it is the map and after it is what
    // the viewer sees. It exists because the two things this backend adds that
    // are not decided on the CPU -- the selection tint and whether the overlay
    // landed at all -- can only be checked by looking at pixels.
    std::uint32_t ColourAt(std::uint32_t x, std::uint32_t y);

    const std::string& Diagnostics() const noexcept { return diagnostics_; }

private:
    struct Impl;

    bool BuildTargets();

    void* window_ = nullptr;
    void* context_ = nullptr;
    Impl* impl_ = nullptr;
    std::string diagnostics_;
};

}
