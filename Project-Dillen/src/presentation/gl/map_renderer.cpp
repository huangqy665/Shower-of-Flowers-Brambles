#include "map_renderer.hpp"

#include "map_renderer_impl.hpp"
#include "map_line_mesh.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <vector>

#include <SDL3/SDL.h>

namespace dillen::presentation::gl {

namespace {

template <typename T>
bool Load(T& slot, const char* name)
{
    slot = reinterpret_cast<T>(SDL_GL_GetProcAddress(name));
    return slot != nullptr;
}

// The cap is a GLOBE feature, and has to stop being one as the map flattens.
//
// The pole sits at |0.5 - v| = 0.25 / (bend * aspect), so the reach the grid
// needs grows as 1/bend and diverges: at bend 0.2 it is 2.75 map heights. A
// plain clamp was the first thing tried and it is worse than it sounds --
// the cap stops being a cap and becomes a slab half the map's height stuck
// to each edge, which is what it looked like on screen: a coloured band
// across the top of a flattening map.
//
// A flat map has no poles. Its top and bottom are edges, and an edge needs no
// closing. So the reach is faded out over the range where the surface stops
// being usefully spherical. Between these two the cap closes only part of the
// hole, which costs nothing visible: the camera controller pins the view to
// the equatorial band before the map will flatten at all, so the poles are
// off screen by the time the fade bites.
const double kPolarFadeFull = 0.85;   // at and above this the cap closes
const double kPolarFadeNone = 0.50;   // at and below this there is no cap

const char* kVertexShader = R"(#version 330 core
layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexture;
uniform mat4 uViewProjection;
out vec2 vTexture;
void main()
{
    vTexture = aTexture;
    gl_Position = uViewProjection * vec4(aPosition, 1.0);
}
)";

// Identity stays integer and exact for picking. Presentation colour is rebuilt
// from the four neighbouring identities below, so a categorical edge can be
// anti-aliased without ever interpolating ids into a third, unrelated id.
// Split into several literals -- MSVC caps a single string literal at 65535
// bytes, and this one grew past it (twice) as terrain layers accumulated.
// Handed to glShaderSource as multiple source strings (see the `compile`
// lambda below), which is what that call is for: the GL driver concatenates
// them itself, so this is not a runtime join, just where the C++ literal has
// to break. If a future edit hits C2026 again, split further the same way.
const char* kFragmentShaderPart1 = R"(#version 330 core
in vec2 vTexture;
layout(location = 0) out vec4 oColour;
layout(location = 1) out uint oIndex;
// The map coordinate this pixel came from, kept so a host can ask what is
// under the cursor. The fragment already has it; recovering it afterwards
// would mean inverting the morph, which is not possible at an arbitrary bend.
layout(location = 2) out vec2 oMapPoint;
uniform usampler2D uIndexTexture;
uniform sampler2D uPalette;
uniform vec2 uIndexSize;
uniform uint uSelected;
uniform int uPaletteSide;
// The per-pixel terrain layer, composited under the province colour. The
// category texture is one byte per pixel -- a position in uTerrainPalette,
// or 255 for a pixel no terrain tile claimed. uTerrainMix goes 0 (province
// colour only) to 1 (terrain colour only). uHasTerrain gates it so a map
// with no terrain raster costs nothing here.
uniform usampler2D uTerrainTexture;
uniform sampler2D uTerrainPalette;
uniform float uTerrainMix;
uniform int uHasTerrain;
// terrain.bmp's own raw byte, same row order and dimensions as uTerrainTexture
// but NOT collapsed through terrain.txt to a uTerrainPalette position -- the
// corpus's own terrain shader (gfx/FX/terrain_2_0.fx, GenerateTiles) indexes
// its detail atlas by this byte directly (col = byte % 16, row = byte / 16),
// so it is what uDetailCells' cell-selection math below needs, not category.
// Optional: uHasTerrainRaw gates it, falling back to category (see below) for
// a corpus/content tree built before this raster existed.
uniform usampler2D uTerrainRawTexture;
uniform int uHasTerrainRaw;
// The source detail sheet is repacked into one texture-array layer per
// terrain material before upload. uDetailAlpha adds large-scale variation so
// the repeated material does not read as a regular grid.
uniform sampler2DArray uDetailTexture;
uniform sampler2D uDetailAlpha;
uniform int uHasDetail;
// The source sheet has cellsPerSide x cellsPerSide materials; on the GPU the
// square of this value is the available texture-array layer count.
uniform int uDetailCells;
// HOI3's own baked land colour, sampled directly at the map point -- it is
// already at the map's own projection, just at a third of the raster's
// resolution, so no tiling or cell math applies here. It carries no water of
// its own (every open-water texel is a flat "nothing painted"), so it is
// used for every category except uWaterCategory, which keeps the flat colour
// -- and, on top of that, the water layer below still tints every river,
// lake and sea blue regardless of what this sampled.
uniform sampler2D uColormap;
uniform int uHasColormap;
// The same baked land art at up to 2x uColormap's resolution -- HOI3's own
// close-zoom variant, not a different kind of texture. Cross-faded in as the
// camera comes in (see uCameraDistance below), because uColormap is one
// texture for the whole world and has no more resolution to give up close no
// matter how it is filtered or modulated.
uniform sampler2D uColormapClose;
uniform int uHasColormapClose;
// Phase 3: a tiled/chunked near-field tier -- one layer per source tile at
// native resolution. sampleNearColormap reconstructs filtering in global
// source-pixel space so adjacent array layers remain visually continuous.
uniform sampler2DArray uColormapNear;
uniform int uHasColormapNear;
uniform float uColormapNearColumns;
uniform float uColormapNearRows;
uniform float uColormapNearTileSize;
uniform float uColormapNearNativeWidth;
uniform float uColormapNearNativeHeight;
// The same idea, over open water: a second baked texture used only where the
// category is uWaterCategory, so the ocean is no longer the flat lookup
// colour either.
uniform sampler2D uColormapWater;
uniform int uHasColormapWater;
uniform uint uWaterCategory;
// A small seamless wave pattern, tiled over open water the way the detail
// sheet tiles over land -- its own uniform because texturesheet's cells are a
// LAND atlas and picking one of them for water would be an arbitrary ground
// pattern under the sea.
uniform sampler2D uOceanTexture;
uniform int uHasOcean;
// A second, softer wave tile, coarser than uOceanTexture, blended in at low
// weight so the fine grain's own repeat does not read as a grid at a
// zoomed-out view.
uniform sampler2D uWaterBlurTexture;
uniform int uHasWaterBlur;
// A faint neutral grain over the whole map, land and water alike -- the one
// texture here with no category and no mode of its own.
uniform sampler2D uBaseTexture;
uniform int uHasBase;
const float kBaseTiling = 25.0;
// A second, clean black/white noise, folded into the grain above at a
// different tiling so its own repeat does not read as a grid either.
uniform sampler2D uGrainNoiseTexture;
uniform int uHasGrainNoise;
const float kGrainNoiseTiling = 30.0;
// The ocean's fake specular: a tangent-space normal map, tiled over open
// water, dotted against a fixed "sun" direction since this renderer has no
// light or camera model to derive one from. Static, not time-scrolled.
uniform sampler2D uSeaNormalTexture;
uniform int uHasSeaNormal;
// A second noise, tiled at a different scale, so the normal map's own
// tiling does not read as a grid once it drives a glint.
uniform sampler2D uShimmerNoiseTexture;
uniform int uHasShimmerNoise;
// A large, soft cloud-shadow pattern, no category or mode of its own --
// like uBaseTexture, but tiled much coarser, as a second, bigger-grained
// shading layer over the whole map.
uniform sampler2D uOverlayTileTexture;
uniform int uHasOverlayTile;
const float kOverlayTiling = 12.0;
// Along the camera's outward normal -- 0.2 (closest) .. 2.0 (farthest),
// MapCamera's own range. Drives how much weight the detail grain gets
// relative to the colormap; see its use next to kTiling below.
uniform float uCameraDistance;
// Presentation-only wall time. It never enters authoritative state and is
// used solely to scroll visual water samples.
uniform float uPresentationTime;
// 0 at fully flat, 1 at full globe curvature (MapCamera::bend, MapCameraMode
// in the camera controller). Drives which detail layers show at which
// camera shape -- the political relief reads as a globe-view aesthetic
// (off once flat) and the ocean's wave detail as a flat-view one (off
// until flat and close), matching how the reference game itself does not
// draw waves at strategic/globe zoom.
uniform float uBend;
// The inland-water layer: one byte per pixel, non-zero where a river or lake
// is. Tinted over whatever the base produced, in every mode, never replacing
// identity. Always drawn when the map has one.
uniform sampler2D uWaterTexture;
uniform vec4 uWaterColour;
uniform int uHasWater;
// How far the map is turned under the grid.
//
// The grid is built centred on the camera, so its own u runs -1/2 .. +1/2 with
// the viewer at 0. The MAP coordinate is that plus this offset, wrapped -- and
// the wrap is the whole seam fix: the cut edge of the cylinder sits at the far
// end of the grid, which is behind the viewer, always. A province the cut
// passes through is drawn at both ends of the grid, twice, and both copies
// carry the same index -- so it is one province rendered twice, not two
// provinces.
uniform float uMapOffset;
// The polar caps.
//
// An equirectangular raster whose aspect is not 1:2 does not reach the poles:
// this corpus covers a band, so wrapping it onto a sphere leaves a hole at
// each end. The grid is extended past the raster to close them, and this is
// where a fragment finds out it is on a cap rather than on the map.
//
// It writes index 0 -- "no province" -- so a click on the cap resolves to no
// Entity. Sampling the edge row instead would have been one clamp and would
// have stretched Greenland's northern coastline over the pole, giving a
// province territory it does not have and returning it from a pick. That is a
// lie in identity data, which is the one kind this renderer must not tell.
uniform vec4 uPolarFill;
// How far past the raster the grid runs at each end, in map v.
//
// The texture coordinate is the GRID parameter and stays static -- the morph
// is computed on the CPU precisely so this shader does not become a second
// implementation of it -- so the map coordinate is recovered here from the
// pad rather than baked into the attribute.
uniform float uPolarPad;
// A desaturated, same-geometry relief shading of colormap.dds -- confirmed
// by a matching crop (mean abs channel diff ~67 against a coloured,
// otherwise-identical crop of colormap.dds; same ridges, same shadows,
// flat grey). Shades the flat political colour rather than colouring
// anything itself, and rather than needing a water/land branch to stay
// safe over water (colormap_political.dds has no water data of its own,
// like colormap.dds), the shading is mixed in at a low, fixed weight with
// a clamped range -- a black-over-ocean sample can only pull the political
// colour down to 0.85, never toward black.
uniform sampler2D uPoliticalRelief;
uniform int uHasPoliticalRelief;

// Phase 2 of the LOD/material plan: a shared, smooth replacement for the
// hard on/off distance and bend cutoffs several layers used to have
// (base.dds's uCameraDistance < 0.8, the political relief's uBend > 0.02,
// the still-dormant wave-detail layers' own combination of both) -- each
// produced a visible pop crossing its threshold. Returns 1 when `value` is
// at or below `nearEdge` (fully "in"), 0 at or above `farEdge` (fully
// "out"), smoothstep-eased in between. Deliberately does NOT vary a
// layer's tiling frequency by zoom -- interpolating a tile's own repeat
// rate makes the pattern visibly slide across the ground as the frequency
// changes, a worse artifact than the aliasing it would be trying to
// avoid. Anti-aliasing at any fixed frequency is anisotropic filtering's
// job (see uHasBase's callers for maxAnisotropy); this function only ever
// fades a layer's blend weight in or out.
float zoomWeight(float value, float nearEdge, float farEdge)
{
    return 1.0 - smoothstep(nearEdge, farEdge, value);
}

ivec2 sourceTexel(ivec2 pixel, ivec2 size)
{
    int wrappedX = ((pixel.x % size.x) + size.x) % size.x;
    return ivec2(wrappedX, clamp(pixel.y, 0, size.y - 1));
}

vec4 paletteColour(uint index)
{
    ivec2 slot = ivec2(
        int(index) % uPaletteSide,
        int(index) / uPaletteSide
    );
    return texelFetch(uPalette, slot, 0);
}

vec2 categoricalBlend(vec2 sourcePoint)
{
    vec2 local = fract(sourcePoint - vec2(0.5));
    vec2 footprint = clamp(
        fwidth(sourcePoint), vec2(1.0 / 1024.0), vec2(0.5));
    return smoothstep(
        vec2(0.5) - footprint,
        vec2(0.5) + footprint,
        local
    );
}

float terrainWaterAt(ivec2 pixel)
{
    uint value = texelFetch(
        uTerrainTexture, sourceTexel(pixel, ivec2(uIndexSize)), 0).r;
    return value == uWaterCategory ? 1.0 : 0.0;
}

vec3 fetchNearColormap(ivec2 pixel)
{
    ivec2 sourceSize = ivec2(
        int(uColormapNearNativeWidth), int(uColormapNearNativeHeight));
    pixel = sourceTexel(pixel, sourceSize);
    int tileSize = int(uColormapNearTileSize);
    ivec2 tile = pixel / tileSize;
    ivec2 local = pixel - tile * tileSize;
    int layer = tile.y * int(uColormapNearColumns) + tile.x;
    return texelFetch(uColormapNear, ivec3(local, layer), 0).rgb;
}

vec3 sampleNearColormap(vec2 mapPoint)
{
    vec2 sourceSize = vec2(
        uColormapNearNativeWidth, uColormapNearNativeHeight);
    vec2 pixel = mapPoint * sourceSize - vec2(0.5);
    ivec2 first = ivec2(floor(pixel));
    vec2 blend = fract(pixel);
    vec3 upper = mix(
        fetchNearColormap(first),
        fetchNearColormap(first + ivec2(1, 0)),
        blend.x);
    vec3 lower = mix(
        fetchNearColormap(first + ivec2(0, 1)),
        fetchNearColormap(first + ivec2(1, 1)),
        blend.x);
    return mix(upper, lower, blend.y);
}

uint fetchTerrainRaw(ivec2 pixel)
{
    ivec2 size = ivec2(uIndexSize);
    return texelFetch(uTerrainRawTexture, sourceTexel(pixel, size), 0).r;
}

vec3 sampleTerrainLayer(
    uint terrainIndex,
    vec2 local,
    vec2 localDx,
    vec2 localDy
)
{
    uint layerCount = uint(uDetailCells * uDetailCells);
    uint layer = min(terrainIndex, layerCount - 1u);
    return textureGrad(
        uDetailTexture,
        vec3(local, float(layer)),
        localDx,
        localDy
    ).rgb;
}
)";
const char* kFragmentShaderPart2 = R"(
void main()
{
    float vMap = -uPolarPad + (1.0 + 2.0 * uPolarPad) * vTexture.y;
    if (vMap < 0.0 || vMap > 1.0)
    {
        oColour = uPolarFill;
        oIndex = 0u;
        oMapPoint = vec2(fract(vTexture.x + uMapOffset), clamp(vMap, 0.0, 1.0));
        return;
    }
    vec2 mapPoint = vec2(
        fract(vTexture.x + uMapOffset),
        clamp(vMap, 0.0, 1.0)
    );
    ivec2 texel = ivec2(mapPoint * (uIndexSize - vec2(1.0)));
    uint index = texelFetch(uIndexTexture, texel, 0).r;
    oIndex = index;
    oMapPoint = mapPoint;
    // The palette is square rather than a single row: GL 3.3 only guarantees
    // a maximum texture size of 1024, so a 16384-wide strip is not a texture
    // anywhere. The side is a uniform because it is computed from how many
    // provinces the map has -- a fixed 128 was a rendering ceiling of 16383
    // that the content had no way to know about.
    vec2 sourcePoint = mapPoint * (uIndexSize - vec2(1.0));
    ivec2 visualFirst = ivec2(floor(sourcePoint - vec2(0.5)));
    vec2 visualBlend = categoricalBlend(sourcePoint);
    uint upperLeft = texelFetch(
        uIndexTexture, sourceTexel(visualFirst, ivec2(uIndexSize)), 0).r;
    uint upperRight = texelFetch(
        uIndexTexture,
        sourceTexel(visualFirst + ivec2(1, 0), ivec2(uIndexSize)), 0).r;
    uint lowerLeft = texelFetch(
        uIndexTexture,
        sourceTexel(visualFirst + ivec2(0, 1), ivec2(uIndexSize)), 0).r;
    uint lowerRight = texelFetch(
        uIndexTexture,
        sourceTexel(visualFirst + ivec2(1, 1), ivec2(uIndexSize)), 0).r;
    vec4 upperColour = mix(
        paletteColour(upperLeft),
        paletteColour(upperRight),
        visualBlend.x);
    vec4 lowerColour = mix(
        paletteColour(lowerLeft),
        paletteColour(lowerRight),
        visualBlend.x);
    vec4 colour = mix(upperColour, lowerColour, visualBlend.y);

    // ---- TerrainType + WaterMask -----------------------------------------
    // Read once, at outer scope, so every material layer below (and the
    // MacroVariation layer further down, well after this block closes)
    // shares one answer to "what kind of ground is this" instead of each
    // layer re-deriving it -- base.dds's own duplicate fetch, added when it
    // was scoped to water, folds into this now that isWater is already in
    // scope everywhere it is needed.
    uint category = 255u;
    bool hasCategory = false;
    bool isWater = false;
    float seaCoverage = 0.0;
    vec3 flatColour = vec3(0.0);
    if (uHasTerrain == 1)
    {
        ivec2 terrainTexel = ivec2(mapPoint * (uIndexSize - vec2(1.0)));
        category = texelFetch(uTerrainTexture, terrainTexel, 0).r;
        // 255 = nothing claimed the pixel; left to the province colour.
        hasCategory = category != 255u;
        if (hasCategory)
        {
            // Identity interpolation above deliberately stays sharp enough
            // for picking and province colour. The coastline is visual
            // coverage, not identity: interpolate it across the whole source
            // texel so a magnified raster step becomes a marching-squares
            // contour instead of a many-screen-pixel rectangular block.
            vec2 coastBlend = fract(sourcePoint - vec2(0.5));
            float upperWater = mix(
                terrainWaterAt(visualFirst),
                terrainWaterAt(visualFirst + ivec2(1, 0)),
                coastBlend.x);
            float lowerWater = mix(
                terrainWaterAt(visualFirst + ivec2(0, 1)),
                terrainWaterAt(visualFirst + ivec2(1, 1)),
                coastBlend.x);
            seaCoverage = smoothstep(
                0.12,
                0.88,
                mix(upperWater, lowerWater, coastBlend.y)
            );
            isWater = seaCoverage >= 0.5;
            flatColour =
                texelFetch(uTerrainPalette, ivec2(int(category), 0), 0).rgb;
            if (isWater && category != uWaterCategory)
            {
                flatColour = texelFetch(
                    uTerrainPalette,
                    ivec2(int(uWaterCategory), 0), 0).rgb;
            }
        }
    }
    // ---- Political tint ---------------------------------------------------
    // Not a material layer: this shades who OWNS the ground, not what the
    // ground looks like, so it stays a separate concern from Albedo/Normal/
    // MacroVariation/Detail below even though it also multiplies colour.
    //
    // Ahead of the material stack so it shades the province colour that
    // stack blends away from as uTerrainMix rises, not the ground colour
    // itself. Always applied when present, not gated by mode or by
    // uTerrainMix -- see the uniform's own comment for why it is safe to
    // leave unbranched. Globe-view only -- see uBend's comment. Fades out
    // smoothly as the map approaches Flat (Phase 2: was a hard uBend > 0.02
    // cutoff, which popped visibly right at flatBelowBend; smoothstep over
    // the same neighbourhood instead).
    float politicalWeight = smoothstep(0.02, 0.15, uBend);
    if (uHasPoliticalRelief == 1 && politicalWeight > 0.001)
    {
        vec3 relief = texture(uPoliticalRelief, mapPoint).rgb;
        float lum = dot(relief, vec3(0.299, 0.587, 0.114));
        // 0.15, then 0.4, both still read as barely-there; 0.9 is strong
        // enough that the upper end needed pulling in too (2.0 was blowing
        // out highlights) and the normalisation raised (0.34 -> 0.40) so
        // the overall result reads darker, not just higher-contrast --
        // closer to the reference game's own darker rendering.
        float factor = clamp(lum / 0.40, 0.0, 1.4);
        float m = mix(1.0, factor, 0.9 * politicalWeight);
        colour = vec4(colour.rgb * m, colour.a);
    }

    // No longer gated on uTerrainMix > 0.0: that gate meant colormap_water
    // -- real ocean art -- was invisible in political mode by default,
    // since political mode starts with the terrain layer off. TerrainType
    // above is read whenever the raster exists; uTerrainMix still controls
    // the FULL terrain override at the end of this block, but the
    // always-on ocean art blend inside it does not wait for that toggle.
    if (hasCategory)
    {
        // ---- Albedo: the ground's base colour ------------------------
        vec3 albedo = flatColour;
            bool paintedByColormap = false;
            // How much weight the close-zoom colormap gets over the
            // pulled-back one -- 0 far out, 1 up close. HOI3 itself keeps
            // two resolutions of the same baked art for exactly this: the
            // low-res one is not blurred by anything sat on top of it so
            // much as it is simply out of resolution to give up close.
            float zoomDetail =
                clamp((1.2 - uCameraDistance) / 1.0, 0.0, 1.0);
            if (!isWater && uHasColormap == 1)
            {
                // HOI3's own baked land art -- see the uniform's comment.
                vec3 farColour = texture(uColormap, mapPoint).rgb;
                vec3 closeColour = farColour;
                if (uHasColormapNear == 1)
                {
                    // The source is stored as independent array layers, but
                    // filtering must still cross their boundaries. Sampling
                    // one layer with a local UV clamps to that layer's edge
                    // and creates a visible rectangular seam. Reconstruct
                    // one global bilinear sample from the four source texels
                    // instead; fetchNearColormap resolves each texel to the
                    // correct layer, including across a tile boundary.
                    closeColour = sampleNearColormap(mapPoint);
                }
                else if (uHasColormapClose == 1)
                {
                    closeColour = texture(uColormapClose, mapPoint).rgb;
                }
                albedo = mix(farColour, closeColour, zoomDetail);
                paintedByColormap = true;
            }
            else if (isWater && uHasColormapWater == 1)
            {
                albedo = texture(uColormapWater, mapPoint).rgb;
                paintedByColormap = true;
            }
            // Ocean baked art, shown under the political sea colour in
            // EVERY mode -- not gated by uTerrainMix. Land's colormap stays
            // gated behind that toggle as before (in the final blend
            // below); this is scoped to water because that is specifically
            // what was missing.
            //
            // colormap_water.dds itself (decoded straight from the file,
            // outside this renderer entirely, to be sure) is a low-quality
            // blotchy blue/green/purple noise, not photographic ocean art --
            // no coastline, no depth gradient, nothing geographic. Shown at
            // real strength that reads as broken; kept faint instead, a
            // subtle tint variation on the political sea colour rather than
            // the dominant source, since "always visible" and "always
            // dominant" are not the same requirement.
            if (isWater && paintedByColormap)
            {
                vec3 oceanTint = mix(albedo, colour.rgb, 0.8);
                colour = vec4(
                    mix(colour.rgb, oceanTint, seaCoverage),
                    colour.a
                );
            }
)";
// A second split within what was already Part2 -- see kFragmentShaderPart1's
// comment for why this keeps happening: MSVC's 65535-byte string literal cap,
// hit again as this part alone grew past it with the raw-terrain comments.
const char* kFragmentShaderPart2b = R"(
            // ---- Normal: real lighting, ocean only ---------------------
            // Water detail fades in only while the camera is close and the
            // map is nearly flat. This keeps fine normal-map frequencies out
            // of strategic/globe views, where they would alias into a fixed
            // screen-space pattern.
            float waveWeight =
                zoomWeight(uCameraDistance, 0.35, 1.0)
                * (1.0 - smoothstep(0.10, 0.65, uBend));
            bool showWaveDetail = waveWeight > 0.001;
            if (isWater && uHasSeaNormal == 1 && showWaveDetail)
            {
                const vec3 kLightDirection = normalize(vec3(0.35, 0.55, 0.77));
                const float kSeaNormalTiling = 10.0;
                vec2 normalUv = mapPoint * kSeaNormalTiling
                    + vec2(uPresentationTime * 0.012,
                           uPresentationTime * -0.008);
                if (uHasShimmerNoise == 1)
                {
                    const float kShimmerNoiseTiling = 5.0;
                    vec2 drift = texture(
                        uShimmerNoiseTexture,
                        mapPoint * kShimmerNoiseTiling
                            + vec2(uPresentationTime * -0.004,
                                   uPresentationTime * 0.006)
                    ).rg;
                    normalUv += (drift - 0.5) * 0.15;
                }
                vec3 normalA =
                    texture(uSeaNormalTexture, normalUv).rgb * 2.0 - 1.0;
                vec3 normalB = texture(
                    uSeaNormalTexture,
                    mapPoint * (kSeaNormalTiling * 1.7)
                        + vec2(uPresentationTime * -0.009,
                               uPresentationTime * -0.013)
                ).rgb * 2.0 - 1.0;
                vec3 normal = normalize(mix(normalA, normalB, 0.35));
                float ndotl = max(dot(normal, kLightDirection), 0.0);
                float specular = pow(max(normal.z, 0.0), 24.0);
                albedo *= mix(1.0, mix(0.90, 1.15, ndotl), waveWeight);
                albedo += vec3(0.10, 0.13, 0.16)
                    * specular * waveWeight;
            }
            // ---- Detail: near-field ground texture, ocean's grain -------
            if (isWater && uHasOcean == 1 && showWaveDetail)
            {
                // The ocean's own grain -- texturesheet is a land atlas, one
                // of its cells is not a wave pattern, so water gets a
                // dedicated tiling texture rather than an arbitrary cell.
                const float kOceanTiling = 45.0;
                vec3 waves = texture(
                    uOceanTexture,
                    mapPoint * kOceanTiling
                        + vec2(uPresentationTime * 0.018,
                               uPresentationTime * 0.006)
                ).rgb;
                float lum = dot(waves, vec3(0.299, 0.587, 0.114));
                float m = clamp(lum / 0.55, 0.85, 1.15);
                albedo *= mix(1.0, m, 0.3 * waveWeight);
            }
            if (isWater && uHasWaterBlur == 1 && showWaveDetail)
            {
                // A second, softer wave pattern, coarser than the grain
                // above -- see the uniform's comment.
                // Tiled much coarser than first tried (6, not 20) and mixed
                // in much lighter (0.12, not 0.35): a high-pass filter of
                // the source shows it is not actually flat at full
                // resolution -- fine leftover structure survived whatever
                // blur pass made it -- and at 20 repeats plus a third of the
                // blend weight that structure aliased into visible screen-
                // wide banding. Coarser tiling means fewer repeats for that
                // structure to beat against the screen grid, and a lighter
                // weight keeps whatever aliasing remains far below where it
                // reads as a pattern.
                const float kWaterBlurTiling = 6.0;
                vec3 blur = texture(
                    uWaterBlurTexture,
                    mapPoint * kWaterBlurTiling
                        + vec2(uPresentationTime * -0.006,
                               uPresentationTime * 0.004)
                ).rgb;
                float lum = dot(blur, vec3(0.299, 0.587, 0.114));
                float m = clamp(lum / 0.82, 0.92, 1.08);
                albedo *= mix(1.0, m, 0.12 * waveWeight);
            }
            // ---- Detail: near-field ground texture, land's grain --------
            if (!isWater && uHasDetail == 1 && uDetailCells > 0)
            {
                // Each atlas cell is uploaded as an independent texture-array
                // layer, so its mip chain cannot absorb colours from an
                // unrelated neighbouring cell. The four raw terrain samples
                // reproduce the reference renderer's QuadIndexTexture model:
                // terrain changes blend spatially instead of switching one
                // complete square at a time.
                const float kTiling = 36.0;
                vec2 tiled = mapPoint * kTiling;
                vec2 local = fract(tiled);
                vec2 localDx = dFdx(tiled);
                vec2 localDy = dFdy(tiled);
                vec3 grain;
                if (uHasTerrainRaw == 1)
                {
                    vec2 terrainPixel = mapPoint * uIndexSize - vec2(0.5);
                    ivec2 first = ivec2(floor(terrainPixel));
                    vec2 terrainBlend = fract(terrainPixel);
                    if (uHasGrainNoise == 1)
                    {
                        vec3 transitionNoise = texture(
                            uGrainNoiseTexture,
                            mapPoint * kGrainNoiseTiling).rgb;
                        terrainBlend = clamp(
                            terrainBlend + (transitionNoise.rg - vec2(0.5)) * 0.35,
                            vec2(0.0), vec2(1.0));
                    }
                    vec3 upper = mix(
                        sampleTerrainLayer(
                            fetchTerrainRaw(first), local, localDx, localDy),
                        sampleTerrainLayer(
                            fetchTerrainRaw(first + ivec2(1, 0)),
                            local, localDx, localDy),
                        terrainBlend.x);
                    vec3 lower = mix(
                        sampleTerrainLayer(
                            fetchTerrainRaw(first + ivec2(0, 1)),
                            local, localDx, localDy),
                        sampleTerrainLayer(
                            fetchTerrainRaw(first + ivec2(1, 1)),
                            local, localDx, localDy),
                        terrainBlend.x);
                    grain = mix(upper, lower, terrainBlend.y);
                }
                else
                {
                    grain = sampleTerrainLayer(
                        category, local, localDx, localDy);
                }
                float lum = dot(grain, vec3(0.299, 0.587, 0.114));
                // Phase 3: strength now RISES with zoomDetail (the same
                // value already driving the uColormap/uColormapClose
                // cross-fade above) instead of a fixed constant. uColormapClose
                // is one baked image -- magnifying it at the closest reachable
                // camera distance is still magnifying a fixed number of
                // pixels, which is the blur this was about. Tiled sampling
                // never runs out of resolution the same way, so leaning on it
                // more as the camera comes in trades "a bigger blurry image"
                // (which does not exist) for "a more confidently-sampled
                // tiled one" -- the actual fix, not a bigger asset. kTiling
                // itself is unchanged (Phase 2: varying tiling frequency by
                // zoom makes the pattern slide across the ground; only the
                // blend WEIGHT moves).
                float m = clamp(lum / 0.55, 0.8, 1.2);
                float wide = texture(uDetailAlpha, mapPoint).a;
                float strength =
                    paintedByColormap ? mix(0.12, 0.5, zoomDetail)
                                       : mix(0.4, 0.6, zoomDetail);
                float wideStrength =
                    paintedByColormap ? mix(0.03, 0.12, zoomDetail)
                                       : mix(0.10, 0.16, zoomDetail);
                albedo *= mix(1.0, m, strength)
                    * (1.0 - wideStrength * 0.5 + wideStrength * wide);
            }
            float materialMix = isWater
                ? max(uTerrainMix, waveWeight * 0.65) * seaCoverage
                : uTerrainMix * (1.0 - seaCoverage);
            colour = vec4(mix(colour.rgb, albedo, materialMix), colour.a);
    }
)";
// A third split -- see kFragmentShaderPart1's comment. The same 65535-byte
// MSVC literal cap was hit again as this part alone grew past it.
const char* kFragmentShaderPart3 = R"(
    // The inland-water layer, over whatever the base produced. Alpha goes to
    // 1: a lake that is not a province has a transparent base colour, and
    // without this the water would blend into nothing and stay black.
    if (uHasWater == 1)
    {
        float waterCoverage = texture(uWaterTexture, mapPoint).r;
        float feather = clamp(fwidth(waterCoverage), 1.0 / 255.0, 0.25);
        waterCoverage = smoothstep(
            0.5 - feather,
            0.5 + feather,
            waterCoverage
        );
        if (waterCoverage > 0.0)
        {
            colour = vec4(
                mix(
                    colour.rgb,
                    uWaterColour.rgb,
                    uWaterColour.a * waterCoverage),
                max(colour.a, waterCoverage)
            );
        }
    }

    // ---- MacroVariation: base.dds, ocean only ----------------------------
    // A faint grain, ahead of the selection highlight so the highlight
    // itself stays crisp rather than sharing in the texture.
    //
    // THE BUG (three parts): (1) this ran completely unconditionally -- no
    // zoom gate, no land/water branch -- at a tiling of 200 (340 for the
    // second noise octave), the highest of any layer in this shader; pulled
    // back on the globe that many repeats compress into a tiny screen area
    // and aliases into exactly the persistent screen-wide texture that
    // survived every ocean-specific layer being tuned down or disabled,
    // because this was never one of the layers being tuned -- it touched
    // every pixel, land included. (2) GL_REPEAT with no per-zoom frequency
    // reduction is exactly what turns a repeating tile into a regular
    // lattice once enough repeats compress into too few screen pixels --
    // true of any tiled layer, not just this one. (3) it is scoped to OCEAN
    // only now, not land -- land keeps its own detail-sheet grain, this one
    // is what water gets instead of the disabled wave-detail layers.
    // Fixed on all three axes: gated by camera distance, tiling cut
    // 200->50->25 (340->60->30) after the first cut still read as too
    // strong against the reference game's own much fainter texture, and
    // now scoped to water (isWater, from the TerrainType/WaterMask read
    // near the top of this shader -- shared now, not a fetch of its own)
    // instead of running everywhere. Phase 2: the distance gate was a hard
    // uCameraDistance < 0.8 cutoff (a visible pop crossing it); zoomWeight
    // fades the blend smoothly across a neighbourhood of that same
    // distance instead, per this file's own zoomWeight comment on why the
    // TILING itself still does not vary with it.
    float baseWeight = zoomWeight(uCameraDistance, 0.6, 0.9);
    if (uHasBase == 1 && baseWeight > 0.001 && isWater)
    {
        vec3 grain = texture(uBaseTexture, mapPoint * kBaseTiling).rgb;
        float lum = dot(grain, vec3(0.299, 0.587, 0.114));
        float m = clamp(lum / 0.82, 0.92, 1.08);
        if (uHasGrainNoise == 1)
        {
            vec3 noise =
                texture(uGrainNoiseTexture, mapPoint * kGrainNoiseTiling).rgb;
            float noiseLum = dot(noise, vec3(0.299, 0.587, 0.114));
            m *= clamp(noiseLum / 0.5, 0.95, 1.05);
        }
        colour = vec4(colour.rgb * mix(1.0, m, baseWeight), colour.a);
    }

    // ---- MacroVariation: map_overlay_tile.dds, both land and water -------
    // A second shading layer, much bigger-grained than the one above --
    // a soft cloud-shadow pattern rather than a material grain, so it only
    // ever darkens (never brightens past neutral) and never past a subtle
    // amount.
    if (uHasOverlayTile == 1)
    {
        vec3 shade =
            texture(uOverlayTileTexture, mapPoint * kOverlayTiling).rgb;
        float lum = dot(shade, vec3(0.299, 0.587, 0.114));
        float m = clamp(lum / 0.38, 0.85, 1.0);
        colour = vec4(colour.rgb * m, colour.a);
    }

    // The selection highlight, decided in the same invocation that wrote
    // oIndex. A separate outline pass would have to reconstruct which pixels
    // belong to the province; here it is the comparison that already happened.
    if (index != 0u && index == uSelected)
    {
        colour = vec4(mix(colour.rgb, vec3(1.0, 0.95, 0.6), 0.55), colour.a);
    }
    oColour = colour;
}
)";

// Screen space, in pixels, with the origin at the top left -- the same
// coordinates the layout solver works in, so no conversion happens between
// what a probe asserts and what is drawn.
const char* kOverlayVertexShader = R"(#version 330 core
layout(location = 0) in vec2 aPosition;
layout(location = 1) in vec2 aAtlas;
layout(location = 2) in vec4 aColour;
layout(location = 3) in float aTextured;
uniform vec2 uViewport;
uniform vec2 uAtlasSize;
out vec2 vAtlas;
out vec4 vColour;
out float vTextured;
void main()
{
    vAtlas = aAtlas / max(uAtlasSize, vec2(1.0));
    vColour = aColour;
    vTextured = aTextured;
    vec2 ndc = vec2(
        aPosition.x / uViewport.x * 2.0 - 1.0,
        1.0 - aPosition.y / uViewport.y * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)";

const char* kMapLineVertexShader = R"(#version 330 core
layout(location = 0) in vec2 aMapPoint;
out vec2 vMapPoint;
void main()
{
    vMapPoint = aMapPoint;
    gl_Position = vec4(aMapPoint, 0.0, 1.0);
}
)";

const char* kMapLineGeometryShader = R"(#version 330 core
layout(lines_adjacency) in;
layout(triangle_strip, max_vertices = 4) out;

in vec2 vMapPoint[];
out vec2 gLineCoordinate;
flat out float gLineLength;
flat out float gEffectiveWidth;
out vec2 gMapPoint;

uniform mat4 uViewProjection;
uniform vec2 uViewport;
uniform vec2 uRasterSize;
uniform float uMapOffset;
uniform float uBend;
uniform float uMapAspect;
uniform float uLineWidth;

const float kPi = 3.14159265358979323846;
const float kMapWidth = 2.0 * kPi;

float sinc(float value)
{
    return abs(value) < 1e-5
        ? 1.0 - value * value / 6.0
        : sin(value) / value;
}

float versine(float value)
{
    float halfValue = sin(value * 0.5);
    return 2.0 * halfValue * halfValue;
}

vec3 projectMapPoint(vec2 point)
{
    float bend = clamp(uBend, 0.0, 1.0);
    float a = 2.0 * kPi * bend;
    float s = point.x - 0.5;
    float t = (0.5 - point.y) * uMapAspect;
    float lambda = a * s;
    float phi = a * t;
    float cosPhi = cos(phi);
    float z = 0.0;
    if (a >= 1e-6)
    {
        z = -kMapWidth
            * (versine(phi) + cosPhi * versine(lambda)) / a;
    }
    return vec3(
        kMapWidth * cosPhi * s * sinc(lambda),
        kMapWidth * t * sinc(phi),
        z
    );
}

vec2 screenPoint(vec4 clip)
{
    vec2 ndc = clip.xy / clip.w;
    return (ndc * 0.5 + 0.5) * uViewport;
}

vec4 clipPoint(vec2 screen, vec4 reference)
{
    vec2 ndc = screen / uViewport * 2.0 - 1.0;
    return vec4(
        ndc * reference.w,
        reference.z - reference.w * 0.0002,
        reference.w
    );
}

void emitLineVertex(
    vec2 screen,
    vec4 reference,
    float along,
    float across,
    float lengthPixels,
    float effectiveWidth,
    vec2 mapPoint
)
{
    gLineCoordinate = vec2(along, across);
    gLineLength = lengthPixels;
    gEffectiveWidth = effectiveWidth;
    gMapPoint = vec2(fract(mapPoint.x + uMapOffset), mapPoint.y);
    gl_Position = clipPoint(screen, reference);
    EmitVertex();
}

vec2 perpendicular(vec2 tangent)
{
    return vec2(-tangent.y, tangent.x);
}

vec2 joinedOffset(vec2 firstTangent, vec2 secondTangent, float radius)
{
    vec2 firstNormal = perpendicular(firstTangent);
    vec2 secondNormal = perpendicular(secondTangent);
    vec2 sum = firstNormal + secondNormal;
    if (dot(sum, sum) < 1e-5)
    {
        return secondNormal * radius;
    }
    vec2 joinNormal = normalize(sum);
    float denominator = max(abs(dot(joinNormal, secondNormal)), 0.35);
    return joinNormal * min(radius / denominator, radius * 2.0);
}

void main()
{
    vec2 previousMap = vMapPoint[0];
    vec2 firstMap = vMapPoint[1];
    vec2 secondMap = vMapPoint[2];
    vec2 nextMap = vMapPoint[3];
    float middle = (firstMap.x + secondMap.x) * 0.5;
    float cycle = floor(0.5 - (middle - uMapOffset) + 0.5);
    previousMap.x = previousMap.x - uMapOffset + cycle;
    firstMap.x = firstMap.x - uMapOffset + cycle;
    secondMap.x = secondMap.x - uMapOffset + cycle;
    nextMap.x = nextMap.x - uMapOffset + cycle;

    previousMap.x += round(firstMap.x - previousMap.x);
    nextMap.x += round(secondMap.x - nextMap.x);

    vec4 previousClip = uViewProjection
        * vec4(projectMapPoint(previousMap), 1.0);
    vec4 firstClip = uViewProjection
        * vec4(projectMapPoint(firstMap), 1.0);
    vec4 secondClip = uViewProjection
        * vec4(projectMapPoint(secondMap), 1.0);
    vec4 nextClip = uViewProjection
        * vec4(projectMapPoint(nextMap), 1.0);
    if (firstClip.w <= 0.0 || secondClip.w <= 0.0)
    {
        return;
    }

    vec2 previousScreen = previousClip.w > 0.0
        ? screenPoint(previousClip)
        : screenPoint(firstClip);
    vec2 firstScreen = screenPoint(firstClip);
    vec2 secondScreen = screenPoint(secondClip);
    vec2 nextScreen = nextClip.w > 0.0
        ? screenPoint(nextClip)
        : screenPoint(secondClip);
    vec2 delta = secondScreen - firstScreen;
    float lengthPixels = length(delta);
    if (lengthPixels < 0.001)
    {
        return;
    }
    vec2 tangent = delta / lengthPixels;
    float effectiveWidth = uLineWidth;
    float radius = effectiveWidth * 0.5 + 1.25;

    bool startsHere = length(firstScreen - previousScreen) < 0.001;
    bool endsHere = length(nextScreen - secondScreen) < 0.001;
    vec2 previousTangent = startsHere
        ? tangent
        : normalize(firstScreen - previousScreen);
    vec2 nextTangent = endsHere
        ? tangent
        : normalize(nextScreen - secondScreen);
    vec2 firstOffset = joinedOffset(previousTangent, tangent, radius);
    vec2 secondOffset = joinedOffset(tangent, nextTangent, radius);
    vec2 firstBase = startsHere
        ? firstScreen - tangent * radius
        : firstScreen;
    vec2 secondBase = endsHere
        ? secondScreen + tangent * radius
        : secondScreen;
    float firstAlong = startsHere ? -radius : 0.0;
    float secondAlong = endsHere ? lengthPixels + radius : lengthPixels;

    emitLineVertex(firstBase - firstOffset, firstClip,
                   firstAlong, -radius, lengthPixels,
                   effectiveWidth, firstMap);
    emitLineVertex(firstBase + firstOffset, firstClip,
                   firstAlong, radius, lengthPixels,
                   effectiveWidth, firstMap);
    emitLineVertex(secondBase - secondOffset, secondClip,
                   secondAlong, -radius, lengthPixels,
                   effectiveWidth, secondMap);
    emitLineVertex(secondBase + secondOffset, secondClip,
                   secondAlong, radius, lengthPixels,
                   effectiveWidth, secondMap);
    EndPrimitive();
}
)";

const char* kMapLineFragmentShader = R"(#version 330 core
in vec2 gLineCoordinate;
flat in float gLineLength;
flat in float gEffectiveWidth;
in vec2 gMapPoint;
layout(location = 0) out vec4 oColour;
uniform vec4 uLineColour;
uniform float uLineWidth;
uniform sampler2D uVisibleMapPoint;
uniform sampler2D uLineTexture;
uniform vec2 uViewport;
uniform vec2 uRasterSize;
uniform vec2 uLineTextureGrid;
uniform vec2 uLineTextureCell;
uniform float uLineTextureRepeat;
uniform float uLineTextureStrength;
uniform float uLineAntialias;

void main()
{
    vec2 source = gl_FragCoord.xy / uViewport;
    vec2 visibleMapPoint = texture(uVisibleMapPoint, source).rg;
    vec2 mapDelta = abs(visibleMapPoint - gMapPoint);
    mapDelta.x = min(mapDelta.x, 1.0 - mapDelta.x);
    vec2 mapPerScreenPixel = max(
        abs(dFdx(visibleMapPoint)) + abs(dFdy(visibleMapPoint)),
        1.0 / max(uRasterSize, vec2(1.0))
    );
    vec2 screenDelta = mapDelta / mapPerScreenPixel;
    float outside = max(
        max(-gLineCoordinate.x, gLineCoordinate.x - gLineLength),
        0.0
    );
    float distanceToLine = length(vec2(outside, gLineCoordinate.y));
    float halfWidth = gEffectiveWidth * 0.5;
    if (max(screenDelta.x, screenDelta.y) > halfWidth + 3.0)
    {
        discard;
    }
    float coverage = 1.0 - smoothstep(
        halfWidth,
        halfWidth + max(uLineAntialias, 0.05),
        distanceToLine
    );
    if (coverage <= 0.0)
    {
        discard;
    }
    vec3 colour = uLineColour.rgb;
    if (uLineTextureStrength > 0.0)
    {
        float across = clamp(
            0.5 + gLineCoordinate.y / max(gEffectiveWidth, 1.0) * 0.32,
            0.0,
            1.0
        );
        float along = fract(
            gLineCoordinate.x / max(uLineTextureRepeat, 1.0)
        );
        vec2 atlasPoint = (uLineTextureCell + vec2(along, across))
            / max(uLineTextureGrid, vec2(1.0));
        vec4 brush = texture(uLineTexture, atlasPoint);
        coverage *= mix(1.0, brush.a, uLineTextureStrength);
    }
    oColour = vec4(colour, uLineColour.a * coverage);
}
)";

const char* kOverlayFragmentShader = R"(#version 330 core
in vec2 vAtlas;
in vec4 vColour;
in float vTextured;
layout(location = 0) out vec4 oColour;
uniform sampler2D uAtlas;
void main()
{
    float coverage = vTextured > 0.5 ? texture(uAtlas, vAtlas).r : 1.0;
    oColour = vec4(vColour.rgb, vColour.a * coverage);
}
)";

}

MapRenderer::~MapRenderer()
{
    Close();
}

MapRendererStatus MapRenderer::Open(
    const MapRendererOptions& options,
    const MapIndexRaster& raster,
    std::string& message
)
{
    if (!raster)
    {
        message = "the index raster is not loaded";
        return MapRendererStatus::RasterInvalid;
    }
    // The id attachment is R16UI, so a province index has to fit in sixteen
    // bits. Beyond that the attachment would wrap and picking would name the
    // wrong province with no sign that anything was wrong, so it is refused
    // here instead. Raising it is a format change -- R32UI and a wider
    // readback -- not a constant.
    if (raster.provinceCount >= 0xFFFFu)
    {
        message = "this backend addresses at most 65534 provinces; the map "
                  "declares " + std::to_string(raster.provinceCount);
        return MapRendererStatus::RasterInvalid;
    }
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        message = SDL_GetError();
        return MapRendererStatus::SdlInitFailed;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(
        SDL_GL_CONTEXT_PROFILE_MASK,
        SDL_GL_CONTEXT_PROFILE_CORE
    );
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    SDL_WindowFlags flags = SDL_WINDOW_OPENGL;
    if (!options.visible)
    {
        flags |= SDL_WINDOW_HIDDEN;
    }
    if (options.resizable)
    {
        flags |= SDL_WINDOW_RESIZABLE;
    }
    SDL_Window* window = SDL_CreateWindow(
        options.title.c_str(),
        static_cast<int>(options.windowWidth),
        static_cast<int>(options.windowHeight),
        flags
    );
    if (window == nullptr)
    {
        message = SDL_GetError();
        SDL_Quit();
        return MapRendererStatus::WindowFailed;
    }
    window_ = window;

    SDL_GLContext context = SDL_GL_CreateContext(window);
    if (context == nullptr)
    {
        message = SDL_GetError();
        Close();
        return MapRendererStatus::ContextFailed;
    }
    context_ = context;
    // Vsync when there is a window to look at. Without it an interactive
    // viewer spins a core producing frames nobody sees; a hidden smoke test
    // wants none of that wait.
    SDL_GL_SetSwapInterval(options.visible ? 1 : 0);

    impl_ = new Impl();
    impl_->columns = options.gridColumns;
    impl_->rows = options.gridRows;
    impl_->windowWidth = options.windowWidth;
    impl_->windowHeight = options.windowHeight;
    impl_->mapPointReadback = options.mapPointReadback;
    impl_->rasterWidth = raster.width;
    impl_->rasterHeight = raster.height;
    impl_->provinceIndices = raster.indices;

    Api& api = impl_->api;
    const bool loaded =
        Load(api.Viewport, "glViewport")
        && Load(api.ClearColor, "glClearColor")
        && Load(api.Clear, "glClear")
        && Load(api.Enable, "glEnable")
        && Load(api.Disable, "glDisable")
        && Load(api.GenVertexArrays, "glGenVertexArrays")
        && Load(api.BindVertexArray, "glBindVertexArray")
        && Load(api.DeleteVertexArrays, "glDeleteVertexArrays")
        && Load(api.GenBuffers, "glGenBuffers")
        && Load(api.BindBuffer, "glBindBuffer")
        && Load(api.BufferData, "glBufferData")
        && Load(api.BufferSubData, "glBufferSubData")
        && Load(api.DeleteBuffers, "glDeleteBuffers")
        && Load(api.VertexAttribPointer, "glVertexAttribPointer")
        && Load(api.EnableVertexAttribArray, "glEnableVertexAttribArray")
        && Load(api.CreateShader, "glCreateShader")
        && Load(api.ShaderSource, "glShaderSource")
        && Load(api.CompileShader, "glCompileShader")
        && Load(api.GetShaderiv, "glGetShaderiv")
        && Load(api.GetShaderInfoLog, "glGetShaderInfoLog")
        && Load(api.CreateProgram, "glCreateProgram")
        && Load(api.AttachShader, "glAttachShader")
        && Load(api.LinkProgram, "glLinkProgram")
        && Load(api.GetProgramiv, "glGetProgramiv")
        && Load(api.GetProgramInfoLog, "glGetProgramInfoLog")
        && Load(api.UseProgram, "glUseProgram")
        && Load(api.DeleteShader, "glDeleteShader")
        && Load(api.DeleteProgram, "glDeleteProgram")
        && Load(api.GetUniformLocation, "glGetUniformLocation")
        && Load(api.UniformMatrix4fv, "glUniformMatrix4fv")
        && Load(api.Uniform1i, "glUniform1i")
        && Load(api.Uniform1f, "glUniform1f")
        && Load(api.Uniform2f, "glUniform2f")
        && Load(api.Uniform1ui, "glUniform1ui")
        && Load(api.Uniform4f, "glUniform4f")
        && Load(api.BlendFunc, "glBlendFunc")
        && Load(api.PixelStorei, "glPixelStorei")
        && Load(api.DrawArrays, "glDrawArrays")
        && Load(api.MapBuffer, "glMapBuffer")
        && Load(api.UnmapBuffer, "glUnmapBuffer")
        && Load(api.GenTextures, "glGenTextures")
        && Load(api.BindTexture, "glBindTexture")
        && Load(api.TexImage2D, "glTexImage2D")
        && Load(api.TexImage3D, "glTexImage3D")
        && Load(api.TexParameteri, "glTexParameteri")
        && Load(api.GenerateMipmap, "glGenerateMipmap")
        && Load(api.ActiveTexture, "glActiveTexture")
        && Load(api.DeleteTextures, "glDeleteTextures")
        && Load(api.DrawElements, "glDrawElements")
        && Load(api.GenFramebuffers, "glGenFramebuffers")
        && Load(api.BindFramebuffer, "glBindFramebuffer")
        && Load(api.FramebufferTexture2D, "glFramebufferTexture2D")
        && Load(api.FramebufferRenderbuffer, "glFramebufferRenderbuffer")
        && Load(api.DeleteFramebuffers, "glDeleteFramebuffers")
        && Load(api.CheckFramebufferStatus, "glCheckFramebufferStatus")
        && Load(api.GenRenderbuffers, "glGenRenderbuffers")
        && Load(api.BindRenderbuffer, "glBindRenderbuffer")
        && Load(api.RenderbufferStorage, "glRenderbufferStorage")
        && Load(api.DeleteRenderbuffers, "glDeleteRenderbuffers")
        && Load(api.DrawBuffers, "glDrawBuffers")
        && Load(api.ReadBuffer, "glReadBuffer")
        && Load(api.ReadPixels, "glReadPixels")
        && Load(api.BlitFramebuffer, "glBlitFramebuffer")
        && Load(api.ClearBufferuiv, "glClearBufferuiv");
    if (!loaded)
    {
        message = "the OpenGL 3.3 core entry points this renderer needs are "
                  "not all available";
        Close();
        return MapRendererStatus::ExtensionMissing;
    }

    // Anisotropic filtering. Both entry points are core GL, so these loads
    // essentially never fail on their own; kept out of the required chain
    // above anyway, because the thing they are for -- the
    // GL_TEXTURE_MAX_ANISOTROPY_EXT enum queried right after -- IS an
    // extension, even a near-universal one, and this renderer has no
    // GL_EXTENSIONS-string check to confirm it before asking. A driver
    // without it leaves impl_->maxAnisotropy at its initial 0.0, which
    // every call site below already treats as "do not set this".
    if (Load(api.TexParameterf, "glTexParameterf")
        && Load(api.GetFloatv, "glGetFloatv"))
    {
        GLfloat maxSupported = 0.0f;
        api.GetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxSupported);
        // Capped well below whatever the hardware allows -- the visible
        // difference past 8x is negligible and it is not worth the sample
        // cost of chasing it.
        impl_->maxAnisotropy = maxSupported > 1.0f
            ? (maxSupported < 8.0f ? maxSupported : 8.0f)
            : 0.0f;
    }

    // --- geometry ---
    //
    // Texture coordinates are static; positions are recomputed on the CPU
    // whenever the bend changes. That is deliberate. Writing the morph a
    // second time in GLSL would give this project two implementations of one
    // piece of semantics -- the mistake it has already paid for twice with the
    // declarative and controlled-script backends -- and the drawn shape could
    // then disagree with the shape the camera and the probes use. 131841
    // vertices is 1.6 MB, re-uploaded only while the bend is actually moving.
    const std::uint32_t columns = impl_->columns + 1;
    const std::uint32_t rows = impl_->rows + 1;
    std::vector<float> textureCoordinates;
    textureCoordinates.reserve(
        static_cast<std::size_t>(columns) * rows * 2
    );
    for (std::uint32_t row = 0; row < rows; ++row)
    {
        for (std::uint32_t column = 0; column < columns; ++column)
        {
            textureCoordinates.push_back(
                static_cast<float>(column) / static_cast<float>(impl_->columns)
            );
            textureCoordinates.push_back(
                static_cast<float>(row) / static_cast<float>(impl_->rows)
            );
        }
    }
    impl_->positions.assign(
        static_cast<std::size_t>(columns) * rows * 3,
        0.0f
    );

    std::vector<std::uint32_t> elements;
    elements.reserve(
        static_cast<std::size_t>(impl_->columns) * impl_->rows * 6
    );
    for (std::uint32_t row = 0; row < impl_->rows; ++row)
    {
        for (std::uint32_t column = 0; column < impl_->columns; ++column)
        {
            const std::uint32_t topLeft = row * columns + column;
            const std::uint32_t topRight = topLeft + 1;
            const std::uint32_t bottomLeft = topLeft + columns;
            const std::uint32_t bottomRight = bottomLeft + 1;
            elements.push_back(topLeft);
            elements.push_back(bottomLeft);
            elements.push_back(topRight);
            elements.push_back(topRight);
            elements.push_back(bottomLeft);
            elements.push_back(bottomRight);
        }
    }
    impl_->elementCount = static_cast<GLsizei>(elements.size());

    api.GenVertexArrays(1, &impl_->vao);
    api.BindVertexArray(impl_->vao);

    api.GenBuffers(1, &impl_->vertexBuffer);
    api.BindBuffer(GL_ARRAY_BUFFER, impl_->vertexBuffer);
    api.BufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(impl_->positions.size() * sizeof(float)),
        impl_->positions.data(),
        GL_DYNAMIC_DRAW
    );
    api.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
    api.EnableVertexAttribArray(0);

    api.GenBuffers(1, &impl_->textureBuffer);
    api.BindBuffer(GL_ARRAY_BUFFER, impl_->textureBuffer);
    api.BufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(
            textureCoordinates.size() * sizeof(float)
        ),
        textureCoordinates.data(),
        GL_STATIC_DRAW
    );
    api.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    api.EnableVertexAttribArray(1);

    api.GenBuffers(1, &impl_->indexBuffer);
    api.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, impl_->indexBuffer);
    api.BufferData(
        GL_ELEMENT_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(
            elements.size() * sizeof(std::uint32_t)
        ),
        elements.data(),
        GL_STATIC_DRAW
    );

    // --- shaders ---
    // Takes N source strings rather than one: kFragmentShader is split in
    // two only because a single C++ string literal has a size limit the
    // shader source itself does not, so this needs to hand GL more than one
    // string sometimes. GL concatenates them itself before compiling.
    const auto compile = [&api, &message](
        GLenum stage, std::initializer_list<const char*> sources) -> GLuint
    {
        const GLuint shader = api.CreateShader(stage);
        api.ShaderSource(
            shader, static_cast<GLsizei>(sources.size()), sources.begin(),
            nullptr);
        api.CompileShader(shader);
        GLint status = 0;
        api.GetShaderiv(shader, GL_COMPILE_STATUS, &status);
        if (status == 0)
        {
            char log[1024] = {};
            api.GetShaderInfoLog(shader, sizeof(log), nullptr, log);
            message = log;
            api.DeleteShader(shader);
            return 0;
        }
        return shader;
    };
    const GLuint vertex = compile(GL_VERTEX_SHADER, {kVertexShader});
    if (vertex == 0)
    {
        Close();
        return MapRendererStatus::ShaderFailed;
    }
    const GLuint fragment = compile(
        GL_FRAGMENT_SHADER,
        {kFragmentShaderPart1, kFragmentShaderPart2, kFragmentShaderPart2b,
         kFragmentShaderPart3});
    if (fragment == 0)
    {
        api.DeleteShader(vertex);
        Close();
        return MapRendererStatus::ShaderFailed;
    }
    impl_->program = api.CreateProgram();
    api.AttachShader(impl_->program, vertex);
    api.AttachShader(impl_->program, fragment);
    api.LinkProgram(impl_->program);
    GLint linked = 0;
    api.GetProgramiv(impl_->program, GL_LINK_STATUS, &linked);
    api.DeleteShader(vertex);
    api.DeleteShader(fragment);
    if (linked == 0)
    {
        char log[1024] = {};
        api.GetProgramInfoLog(impl_->program, sizeof(log), nullptr, log);
        message = log;
        Close();
        return MapRendererStatus::ShaderFailed;
    }
    impl_->viewProjectionUniform =
        api.GetUniformLocation(impl_->program, "uViewProjection");
    impl_->indexTextureUniform =
        api.GetUniformLocation(impl_->program, "uIndexTexture");
    impl_->paletteUniform =
        api.GetUniformLocation(impl_->program, "uPalette");
    impl_->indexSizeUniform =
        api.GetUniformLocation(impl_->program, "uIndexSize");
    impl_->selectedUniform =
        api.GetUniformLocation(impl_->program, "uSelected");
    impl_->paletteSideUniform =
        api.GetUniformLocation(impl_->program, "uPaletteSide");
    impl_->mapOffsetUniform =
        api.GetUniformLocation(impl_->program, "uMapOffset");
    impl_->polarFillUniform =
        api.GetUniformLocation(impl_->program, "uPolarFill");
    impl_->polarPadUniform =
        api.GetUniformLocation(impl_->program, "uPolarPad");
    impl_->terrainTextureUniform =
        api.GetUniformLocation(impl_->program, "uTerrainTexture");
    impl_->terrainPaletteUniform =
        api.GetUniformLocation(impl_->program, "uTerrainPalette");
    impl_->terrainMixUniform =
        api.GetUniformLocation(impl_->program, "uTerrainMix");
    impl_->hasTerrainUniform =
        api.GetUniformLocation(impl_->program, "uHasTerrain");
    impl_->terrainRawTextureUniform =
        api.GetUniformLocation(impl_->program, "uTerrainRawTexture");
    impl_->hasTerrainRawUniform =
        api.GetUniformLocation(impl_->program, "uHasTerrainRaw");
    impl_->detailTextureUniform =
        api.GetUniformLocation(impl_->program, "uDetailTexture");
    impl_->detailAlphaUniform =
        api.GetUniformLocation(impl_->program, "uDetailAlpha");
    impl_->hasDetailUniform =
        api.GetUniformLocation(impl_->program, "uHasDetail");
    impl_->detailCellsUniform =
        api.GetUniformLocation(impl_->program, "uDetailCells");
    impl_->colormapTextureUniform =
        api.GetUniformLocation(impl_->program, "uColormap");
    impl_->hasColormapUniform =
        api.GetUniformLocation(impl_->program, "uHasColormap");
    impl_->colormapCloseTextureUniform =
        api.GetUniformLocation(impl_->program, "uColormapClose");
    impl_->hasColormapCloseUniform =
        api.GetUniformLocation(impl_->program, "uHasColormapClose");
    impl_->colormapNearTextureUniform =
        api.GetUniformLocation(impl_->program, "uColormapNear");
    impl_->hasColormapNearUniform =
        api.GetUniformLocation(impl_->program, "uHasColormapNear");
    impl_->colormapNearColumnsUniform =
        api.GetUniformLocation(impl_->program, "uColormapNearColumns");
    impl_->colormapNearRowsUniform =
        api.GetUniformLocation(impl_->program, "uColormapNearRows");
    impl_->colormapNearTileSizeUniform =
        api.GetUniformLocation(impl_->program, "uColormapNearTileSize");
    impl_->colormapNearNativeWidthUniform =
        api.GetUniformLocation(impl_->program, "uColormapNearNativeWidth");
    impl_->colormapNearNativeHeightUniform =
        api.GetUniformLocation(impl_->program, "uColormapNearNativeHeight");
    impl_->politicalReliefTextureUniform =
        api.GetUniformLocation(impl_->program, "uPoliticalRelief");
    impl_->hasPoliticalReliefUniform =
        api.GetUniformLocation(impl_->program, "uHasPoliticalRelief");
    impl_->colormapWaterTextureUniform =
        api.GetUniformLocation(impl_->program, "uColormapWater");
    impl_->hasColormapWaterUniform =
        api.GetUniformLocation(impl_->program, "uHasColormapWater");
    impl_->oceanTextureUniform =
        api.GetUniformLocation(impl_->program, "uOceanTexture");
    impl_->hasOceanUniform =
        api.GetUniformLocation(impl_->program, "uHasOcean");
    impl_->waterBlurTextureUniform =
        api.GetUniformLocation(impl_->program, "uWaterBlurTexture");
    impl_->hasWaterBlurUniform =
        api.GetUniformLocation(impl_->program, "uHasWaterBlur");
    impl_->baseTextureUniform =
        api.GetUniformLocation(impl_->program, "uBaseTexture");
    impl_->hasBaseUniform =
        api.GetUniformLocation(impl_->program, "uHasBase");
    impl_->grainNoiseTextureUniform =
        api.GetUniformLocation(impl_->program, "uGrainNoiseTexture");
    impl_->hasGrainNoiseUniform =
        api.GetUniformLocation(impl_->program, "uHasGrainNoise");
    impl_->seaNormalTextureUniform =
        api.GetUniformLocation(impl_->program, "uSeaNormalTexture");
    impl_->hasSeaNormalUniform =
        api.GetUniformLocation(impl_->program, "uHasSeaNormal");
    impl_->shimmerNoiseTextureUniform =
        api.GetUniformLocation(impl_->program, "uShimmerNoiseTexture");
    impl_->hasShimmerNoiseUniform =
        api.GetUniformLocation(impl_->program, "uHasShimmerNoise");
    impl_->overlayTileTextureUniform =
        api.GetUniformLocation(impl_->program, "uOverlayTileTexture");
    impl_->hasOverlayTileUniform =
        api.GetUniformLocation(impl_->program, "uHasOverlayTile");
    impl_->cameraDistanceUniform =
        api.GetUniformLocation(impl_->program, "uCameraDistance");
    impl_->presentationTimeUniform =
        api.GetUniformLocation(impl_->program, "uPresentationTime");
    impl_->bendUniform =
        api.GetUniformLocation(impl_->program, "uBend");
    impl_->waterCategoryUniform =
        api.GetUniformLocation(impl_->program, "uWaterCategory");
    impl_->waterTextureUniform =
        api.GetUniformLocation(impl_->program, "uWaterTexture");
    impl_->waterColourUniform =
        api.GetUniformLocation(impl_->program, "uWaterColour");
    impl_->hasWaterUniform =
        api.GetUniformLocation(impl_->program, "uHasWater");

    // --- the overlay program ---
    const GLuint overlayVertex =
        compile(GL_VERTEX_SHADER, {kOverlayVertexShader});
    const GLuint overlayFragment = overlayVertex == 0
        ? 0
        : compile(GL_FRAGMENT_SHADER, {kOverlayFragmentShader});
    if (overlayVertex == 0 || overlayFragment == 0)
    {
        if (overlayVertex != 0)
        {
            api.DeleteShader(overlayVertex);
        }
        Close();
        return MapRendererStatus::ShaderFailed;
    }
    impl_->overlayProgram = api.CreateProgram();
    api.AttachShader(impl_->overlayProgram, overlayVertex);
    api.AttachShader(impl_->overlayProgram, overlayFragment);
    api.LinkProgram(impl_->overlayProgram);
    GLint overlayLinked = 0;
    api.GetProgramiv(impl_->overlayProgram, GL_LINK_STATUS, &overlayLinked);
    api.DeleteShader(overlayVertex);
    api.DeleteShader(overlayFragment);
    if (overlayLinked == 0)
    {
        char log[1024] = {};
        api.GetProgramInfoLog(impl_->overlayProgram, sizeof(log), nullptr, log);
        message = log;
        Close();
        return MapRendererStatus::ShaderFailed;
    }
    impl_->overlayViewportUniform =
        api.GetUniformLocation(impl_->overlayProgram, "uViewport");
    impl_->overlayAtlasUniform =
        api.GetUniformLocation(impl_->overlayProgram, "uAtlas");
    impl_->overlayAtlasSizeUniform =
        api.GetUniformLocation(impl_->overlayProgram, "uAtlasSize");

    // --- map line program ---
    const GLuint mapLineVertex =
        compile(GL_VERTEX_SHADER, {kMapLineVertexShader});
    const GLuint mapLineGeometry = mapLineVertex == 0
        ? 0
        : compile(GL_GEOMETRY_SHADER, {kMapLineGeometryShader});
    const GLuint mapLineFragment = mapLineGeometry == 0
        ? 0
        : compile(GL_FRAGMENT_SHADER, {kMapLineFragmentShader});
    if (mapLineVertex == 0 || mapLineGeometry == 0 || mapLineFragment == 0)
    {
        if (mapLineVertex != 0)
        {
            api.DeleteShader(mapLineVertex);
        }
        if (mapLineGeometry != 0)
        {
            api.DeleteShader(mapLineGeometry);
        }
        if (mapLineFragment != 0)
        {
            api.DeleteShader(mapLineFragment);
        }
        Close();
        return MapRendererStatus::ShaderFailed;
    }
    impl_->mapLineProgram = api.CreateProgram();
    api.AttachShader(impl_->mapLineProgram, mapLineVertex);
    api.AttachShader(impl_->mapLineProgram, mapLineGeometry);
    api.AttachShader(impl_->mapLineProgram, mapLineFragment);
    api.LinkProgram(impl_->mapLineProgram);
    GLint mapLineLinked = 0;
    api.GetProgramiv(
        impl_->mapLineProgram, GL_LINK_STATUS, &mapLineLinked);
    api.DeleteShader(mapLineVertex);
    api.DeleteShader(mapLineGeometry);
    api.DeleteShader(mapLineFragment);
    if (mapLineLinked == 0)
    {
        char log[1024] = {};
        api.GetProgramInfoLog(
            impl_->mapLineProgram, sizeof(log), nullptr, log);
        message = log;
        Close();
        return MapRendererStatus::ShaderFailed;
    }
    impl_->mapLineViewProjectionUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uViewProjection");
    impl_->mapLineViewportUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uViewport");
    impl_->mapLineRasterSizeUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uRasterSize");
    impl_->mapLineOffsetUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uMapOffset");
    impl_->mapLineBendUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uBend");
    impl_->mapLineAspectUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uMapAspect");
    impl_->mapLineColourUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uLineColour");
    impl_->mapLineWidthUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uLineWidth");
    impl_->mapLineVisibleMapPointUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uVisibleMapPoint");
    impl_->mapLineTextureUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uLineTexture");
    impl_->mapLineTextureGridUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uLineTextureGrid");
    impl_->mapLineTextureCellUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uLineTextureCell");
    impl_->mapLineTextureRepeatUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uLineTextureRepeat");
    impl_->mapLineTextureStrengthUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uLineTextureStrength");
    impl_->mapLineAntialiasUniform = api.GetUniformLocation(
        impl_->mapLineProgram, "uLineAntialias");

    api.GenVertexArrays(1, &impl_->mapLineVao);
    api.BindVertexArray(impl_->mapLineVao);
    api.GenBuffers(1, &impl_->mapLineBuffer);
    api.BindBuffer(GL_ARRAY_BUFFER, impl_->mapLineBuffer);
    api.BufferData(GL_ARRAY_BUFFER, 0, nullptr, GL_STATIC_DRAW);
    api.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
    api.EnableVertexAttribArray(0);
    api.BindVertexArray(0);
    impl_->UploadMapLines();

    api.GenVertexArrays(1, &impl_->overlayVao);
    api.BindVertexArray(impl_->overlayVao);
    api.GenBuffers(2, impl_->pickBuffers);
    for (const GLuint buffer : impl_->pickBuffers)
    {
        api.BindBuffer(GL_PIXEL_PACK_BUFFER, buffer);
        // Four bytes for a two-byte pixel. GL pads a packed row out to
        // GL_PACK_ALIGNMENT, which defaults to four, so a buffer sized to the
        // pixel is too small for the transfer and the read silently writes
        // nothing -- which is exactly what it did, and the async pick came
        // back as zero. The alignment is set to one below as well; the slack
        // here costs nothing and removes the dependency on getting that right
        // in two places.
        api.BufferData(
            GL_PIXEL_PACK_BUFFER,
            static_cast<GLsizeiptr>(4),
            nullptr,
            GL_STREAM_READ
        );
    }
    api.BindBuffer(GL_PIXEL_PACK_BUFFER, 0);

    api.GenBuffers(1, &impl_->overlayBuffer);
    api.BindBuffer(GL_ARRAY_BUFFER, impl_->overlayBuffer);
    // Nine floats per vertex: position, atlas texel, colour, textured flag.
    const GLsizei stride = 9 * static_cast<GLsizei>(sizeof(float));
    api.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride, nullptr);
    api.EnableVertexAttribArray(0);
    api.VertexAttribPointer(
        1, 2, GL_FLOAT, GL_FALSE, stride,
        reinterpret_cast<const void*>(2 * sizeof(float)));
    api.EnableVertexAttribArray(1);
    api.VertexAttribPointer(
        2, 4, GL_FLOAT, GL_FALSE, stride,
        reinterpret_cast<const void*>(4 * sizeof(float)));
    api.EnableVertexAttribArray(2);
    api.VertexAttribPointer(
        3, 1, GL_FLOAT, GL_FALSE, stride,
        reinterpret_cast<const void*>(8 * sizeof(float)));
    api.EnableVertexAttribArray(3);
    api.BindVertexArray(0);

    // --- textures ---
    api.GenTextures(1, &impl_->indexTexture);
    api.BindTexture(GL_TEXTURE_2D, impl_->indexTexture);
    api.TexImage2D(
        GL_TEXTURE_2D,
        0,
        static_cast<GLint>(GL_R16UI),
        static_cast<GLsizei>(raster.width),
        static_cast<GLsizei>(raster.height),
        0,
        GL_RED_INTEGER,
        GL_UNSIGNED_SHORT,
        raster.indices.data()
    );
    // NEAREST and no mipmaps, on purpose. See the header.
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    api.GenTextures(1, &impl_->paletteTexture);
    api.BindTexture(GL_TEXTURE_2D, impl_->paletteTexture);
    // One texel per province, plus row 0 for "no province", rounded up to a
    // square. `provinceCount` comes from the raster the Package shipped, so a
    // larger map simply gets a larger palette; nothing here caps it.
    //
    // The remaining ceiling is the id attachment, which is R16UI and so can
    // name 65535 provinces. That one is refused at Open rather than wrapped
    // silently -- see the check above it.
    impl_->paletteSide = 1;
    while (static_cast<std::uint64_t>(impl_->paletteSide)
            * impl_->paletteSide
        < static_cast<std::uint64_t>(raster.provinceCount) + 1u)
    {
        impl_->paletteSide *= 2;
    }
    const std::vector<std::uint32_t> blank(
        static_cast<std::size_t>(impl_->paletteSide) * impl_->paletteSide,
        0xFF202020u
    );
    api.TexImage2D(
        GL_TEXTURE_2D,
        0,
        static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(impl_->paletteSide),
        static_cast<GLsizei>(impl_->paletteSide),
        0,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        blank.data()
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    // --- terrain and river textures ---
    //
    // Created empty, sized to the raster, filled later by SetTerrainRaster /
    // SetRiverRaster / SetTerrainRaw. A map with none of these leaves
    // uHasTerrain / uRiversVisible / uHasTerrainRaw off and never samples
    // them. R8UI, texelFetch, no filtering -- a category index (or the raw
    // byte) is identity data like a province index.
    const std::vector<std::uint8_t> emptyBytes(
        static_cast<std::size_t>(raster.width) * raster.height, 255u);
    for (GLuint* texture :
        {&impl_->terrainTexture, &impl_->waterTexture,
         &impl_->terrainRawTexture})
    {
        api.GenTextures(1, texture);
        api.BindTexture(GL_TEXTURE_2D, *texture);
        api.TexImage2D(
            GL_TEXTURE_2D, 0, static_cast<GLint>(GL_R8UI),
            static_cast<GLsizei>(raster.width),
            static_cast<GLsizei>(raster.height), 0,
            GL_RED_INTEGER, GL_UNSIGNED_BYTE, emptyBytes.data()
        );
        api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    // A 32-wide strip of RGBA8, one texel per terrain category.
    api.GenTextures(1, &impl_->terrainPaletteTexture);
    api.BindTexture(GL_TEXTURE_2D, impl_->terrainPaletteTexture);
    const std::vector<std::uint32_t> terrainBlank(32u, 0xFF808080u);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8), 32, 1, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, terrainBlank.data()
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    // The detail sheet is repacked into one texture-array layer per terrain
    // cell. Mipmaps are therefore generated independently for each material
    // and can never bleed across atlas-cell boundaries.
    const std::uint32_t midGrey = 0xFF808080u;
    api.GenTextures(1, &impl_->detailTexture);
    api.BindTexture(GL_TEXTURE_2D_ARRAY, impl_->detailTexture);
    api.TexImage3D(
        GL_TEXTURE_2D_ARRAY, 0, static_cast<GLint>(GL_RGBA8), 1, 1, 1, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, &midGrey
    );
    api.TexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT);

    api.GenTextures(1, &impl_->detailAlphaTexture);
    api.BindTexture(GL_TEXTURE_2D, impl_->detailAlphaTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8), 1, 1, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, &midGrey
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // Optional authored line artwork. A white placeholder preserves the
    // uniform-stroke fallback until a Presentation Package supplies an atlas.
    const std::uint32_t white = 0xFFFFFFFFu;
    api.GenTextures(1, &impl_->mapLineTexture);
    api.BindTexture(GL_TEXTURE_2D, impl_->mapLineTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8), 1, 1, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, &white
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // HOI3's baked land and water colours, plus the political relief
    // shading (also sampled directly at the map point). All CLAMP like the
    // alpha map; empty until SetTerrainColormap / SetTerrainColormapClose /
    // SetTerrainColormapWater / SetPoliticalRelief.
    for (GLuint* texture
        : {&impl_->colormapTexture, &impl_->colormapCloseTexture,
            &impl_->colormapWaterTexture, &impl_->politicalReliefTexture})
    {
        api.GenTextures(1, texture);
        api.BindTexture(GL_TEXTURE_2D, *texture);
        api.TexImage2D(
            GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8), 1, 1, 0,
            GL_RGBA, GL_UNSIGNED_BYTE, &midGrey
        );
        api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    // The Phase 3 tiled near-field array -- a different target
    // (GL_TEXTURE_2D_ARRAY, via TexImage3D for the layer/depth argument
    // GL_TEXTURE_2D has no room for), so it cannot share the GL_TEXTURE_2D
    // loop above. A 1x1, single-layer placeholder until SetTerrainColormapNear.
    api.GenTextures(1, &impl_->colormapNearTexture);
    api.BindTexture(GL_TEXTURE_2D_ARRAY, impl_->colormapNearTexture);
    api.TexImage3D(
        GL_TEXTURE_2D_ARRAY, 0, static_cast<GLint>(GL_RGBA8), 1, 1, 1, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, &midGrey
    );
    api.TexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(
        GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(
        GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // The ocean surface tile. Unlike the detail sheet this is one seamless
    // pattern, not a grid of cells, so REPEAT is safe and correct here.
    api.GenTextures(1, &impl_->oceanTexture);
    api.BindTexture(GL_TEXTURE_2D, impl_->oceanTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8), 1, 1, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, &midGrey
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    // The second, softer wave tile -- another seamless pattern, REPEAT.
    api.GenTextures(1, &impl_->waterBlurTexture);
    api.BindTexture(GL_TEXTURE_2D, impl_->waterBlurTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8), 1, 1, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, &midGrey
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    // The universal grain, another seamless tile, REPEAT for the same reason.
    api.GenTextures(1, &impl_->baseTexture);
    api.BindTexture(GL_TEXTURE_2D, impl_->baseTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8), 1, 1, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, &midGrey
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    // The grain's second noise octave -- another seamless tile, REPEAT.
    api.GenTextures(1, &impl_->grainNoiseTexture);
    api.BindTexture(GL_TEXTURE_2D, impl_->grainNoiseTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8), 1, 1, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, &midGrey
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    // The ocean's normal map and its shimmer-breaking noise -- both tile,
    // both REPEAT for the same reason as the grain above.
    api.GenTextures(1, &impl_->seaNormalTexture);
    api.BindTexture(GL_TEXTURE_2D, impl_->seaNormalTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8), 1, 1, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, &midGrey
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    api.GenTextures(1, &impl_->shimmerNoiseTexture);
    api.BindTexture(GL_TEXTURE_2D, impl_->shimmerNoiseTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8), 1, 1, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, &midGrey
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    // The coarse cloud-shadow overlay, another seamless tile, REPEAT again.
    api.GenTextures(1, &impl_->overlayTileTexture);
    api.BindTexture(GL_TEXTURE_2D, impl_->overlayTileTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8), 1, 1, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, &midGrey
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    // --- offscreen targets ---
    //
    // Colour and province index are written in ONE pass, as two attachments.
    // Picking then reads the same pixels the viewer is looking at, which is
    // the only way a pick can be guaranteed to agree with the picture at an
    // arbitrary bend -- inverting the morph analytically is not possible.
    if (!BuildTargets())
    {
        message = "the offscreen framebuffer is incomplete";
        Close();
        return MapRendererStatus::ContextFailed;
    }
    return MapRendererStatus::Ok;
}

// The colour, id and depth attachments, at the current window size.
//
// Separated from Open because a resizable window needs them rebuilt, and
// rebuilding them is the whole of what resizing costs: the grid, the shaders,
// the index texture and the palette are all size-independent.
bool MapRenderer::BuildTargets()
{
    Api& api = impl_->api;
    const GLsizei width = static_cast<GLsizei>(impl_->windowWidth);
    const GLsizei height = static_cast<GLsizei>(impl_->windowHeight);

    if (impl_->framebuffer != 0)
    {
        api.DeleteFramebuffers(1, &impl_->framebuffer);
        impl_->framebuffer = 0;
    }
    if (impl_->depthTarget != 0)
    {
        api.DeleteRenderbuffers(1, &impl_->depthTarget);
        impl_->depthTarget = 0;
    }
    for (GLuint* target : {
            &impl_->colourTarget,
            &impl_->idTarget,
            &impl_->mapPointTarget})
    {
        if (*target != 0)
        {
            api.DeleteTextures(1, target);
            *target = 0;
        }
    }

    api.GenTextures(1, &impl_->colourTarget);
    api.BindTexture(GL_TEXTURE_2D, impl_->colourTarget);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    api.GenTextures(1, &impl_->mapPointTarget);
    api.BindTexture(GL_TEXTURE_2D, impl_->mapPointTarget);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RG16),
        width, height, 0, GL_RG, GL_UNSIGNED_SHORT, nullptr
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    api.GenTextures(1, &impl_->idTarget);
    api.BindTexture(GL_TEXTURE_2D, impl_->idTarget);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_R16UI),
        width, height, 0, GL_RED_INTEGER, GL_UNSIGNED_SHORT, nullptr
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

    api.GenRenderbuffers(1, &impl_->depthTarget);
    api.BindRenderbuffer(GL_RENDERBUFFER, impl_->depthTarget);
    api.RenderbufferStorage(
        GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);

    api.GenFramebuffers(1, &impl_->framebuffer);
    api.BindFramebuffer(GL_FRAMEBUFFER, impl_->framebuffer);
    api.FramebufferTexture2D(
        GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
        impl_->colourTarget, 0
    );
    api.FramebufferTexture2D(
        GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D,
        impl_->idTarget, 0
    );
    api.FramebufferTexture2D(
        GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D,
        impl_->mapPointTarget, 0
    );
    api.FramebufferRenderbuffer(
        GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER,
        impl_->depthTarget
    );
    const GLenum targets[3] = {
        GL_COLOR_ATTACHMENT0,
        GL_COLOR_ATTACHMENT1,
        GL_COLOR_ATTACHMENT2
    };
    api.DrawBuffers(3, targets);
    const bool complete =
        api.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    api.BindFramebuffer(GL_FRAMEBUFFER, 0);

    // Any pick already in flight was issued against the old attachments, so
    // its answer would name a pixel that no longer exists.
    impl_->pickPending[0] = false;
    impl_->pickPending[1] = false;
    impl_->lastPick = 0;
    return complete;
}

void MapRenderer::Resize(std::uint32_t width, std::uint32_t height)
{
    if (impl_ == nullptr || width == 0 || height == 0
        || (width == impl_->windowWidth && height == impl_->windowHeight))
    {
        return;
    }
    impl_->windowWidth = width;
    impl_->windowHeight = height;
    if (!BuildTargets())
    {
        diagnostics_ = "the offscreen framebuffer is incomplete after a "
                       "resize";
    }
}

void MapRenderer::RequestPick(std::uint32_t x, std::uint32_t y)
{
    if (impl_ == nullptr
        || x >= impl_->windowWidth
        || y >= impl_->windowHeight)
    {
        return;
    }
    Api& api = impl_->api;
    const std::uint32_t collect = impl_->pickCursor;
    const std::uint32_t issue = 1u - impl_->pickCursor;

    // Collect the older request first. Mapping the buffer that was just
    // written to would wait for exactly the transfer this call is trying not
    // to wait for.
    if (impl_->pickPending[collect])
    {
        api.BindBuffer(GL_PIXEL_PACK_BUFFER, impl_->pickBuffers[collect]);
        if (const void* mapped = api.MapBuffer(
                GL_PIXEL_PACK_BUFFER, GL_READ_ONLY))
        {
            std::uint16_t value = 0;
            std::memcpy(&value, mapped, sizeof(value));
            impl_->lastPick = value;
            api.UnmapBuffer(GL_PIXEL_PACK_BUFFER);
        }
        impl_->pickPending[collect] = false;
    }

    api.BindFramebuffer(GL_READ_FRAMEBUFFER, impl_->framebuffer);
    api.ReadBuffer(GL_COLOR_ATTACHMENT1);
    api.BindBuffer(GL_PIXEL_PACK_BUFFER, impl_->pickBuffers[issue]);
    api.PixelStorei(GL_PACK_ALIGNMENT, 1);
    // GL's origin is bottom-left; window coordinates are top-left.
    const GLint row =
        static_cast<GLint>(impl_->windowHeight) - 1 - static_cast<GLint>(y);
    // A null pointer here is an offset into the bound pack buffer, not an
    // address: this is the call that becomes asynchronous.
    api.ReadPixels(
        static_cast<GLint>(x), row, 1, 1,
        GL_RED_INTEGER, GL_UNSIGNED_SHORT, nullptr
    );
    impl_->pickPending[issue] = true;
    api.PixelStorei(GL_PACK_ALIGNMENT, 4);
    api.BindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    api.BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    impl_->pickCursor = issue;
}

std::uint16_t MapRenderer::LastPick() const noexcept
{
    return impl_ == nullptr ? 0 : impl_->lastPick;
}

void MapRenderer::SetEntityIndex(const MapEntityIndex* entities) noexcept
{
    if (impl_ != nullptr)
    {
        impl_->entities = entities;
    }
}

kernel::EntityId MapRenderer::PickEntityAt(std::uint32_t x, std::uint32_t y)
{
    const std::uint16_t index = PickAt(x, y);
    if (impl_ == nullptr || impl_->entities == nullptr)
    {
        return {};
    }
    return impl_->entities->EntityFor(index);
}

kernel::EntityId MapRenderer::LastPickedEntity() const noexcept
{
    if (impl_ == nullptr || impl_->entities == nullptr)
    {
        return {};
    }
    return impl_->entities->EntityFor(impl_->lastPick);
}

void MapRenderer::Close()
{
    if (impl_ != nullptr)
    {
        Api& api = impl_->api;
        if (api.DeleteFramebuffers != nullptr && impl_->framebuffer != 0)
        {
            api.DeleteFramebuffers(1, &impl_->framebuffer);
        }
        if (api.DeleteRenderbuffers != nullptr && impl_->depthTarget != 0)
        {
            api.DeleteRenderbuffers(1, &impl_->depthTarget);
        }
        if (api.DeleteTextures != nullptr)
        {
            const GLuint textures[25] = {
                impl_->indexTexture,
                impl_->paletteTexture,
                impl_->colourTarget,
                impl_->idTarget,
                impl_->mapPointTarget,
                impl_->atlasTexture,
                impl_->terrainTexture,
                impl_->terrainPaletteTexture,
                impl_->terrainRawTexture,
                impl_->waterTexture,
                impl_->detailTexture,
                impl_->detailAlphaTexture,
                impl_->colormapTexture,
                impl_->colormapCloseTexture,
                impl_->colormapNearTexture,
                impl_->colormapWaterTexture,
                impl_->oceanTexture,
                impl_->waterBlurTexture,
                impl_->baseTexture,
                impl_->grainNoiseTexture,
                impl_->seaNormalTexture,
                impl_->shimmerNoiseTexture,
                impl_->overlayTileTexture,
                impl_->politicalReliefTexture,
                impl_->mapLineTexture
            };
            for (const GLuint texture : textures)
            {
                if (texture != 0)
                {
                    api.DeleteTextures(1, &texture);
                }
            }
        }
        if (api.DeleteBuffers != nullptr)
        {
            const GLuint buffers[9] = {
                impl_->vertexBuffer,
                impl_->textureBuffer,
                impl_->indexBuffer,
                impl_->mapLineBuffer,
                impl_->overlayBuffer,
                impl_->pickBuffers[0],
                impl_->pickBuffers[1],
                impl_->insetVertexBuffer,
                impl_->insetTexBuffer
            };
            for (const GLuint buffer : buffers)
            {
                if (buffer != 0)
                {
                    api.DeleteBuffers(1, &buffer);
                }
            }
        }
        if (api.DeleteVertexArrays != nullptr)
        {
            const GLuint arrays[4] = {
                impl_->vao,
                impl_->mapLineVao,
                impl_->overlayVao,
                impl_->insetVao
            };
            for (const GLuint array : arrays)
            {
                if (array != 0)
                {
                    api.DeleteVertexArrays(1, &array);
                }
            }
        }
        if (api.DeleteProgram != nullptr)
        {
            const GLuint programs[3] = {
                impl_->program,
                impl_->overlayProgram,
                impl_->mapLineProgram
            };
            for (const GLuint program : programs)
            {
                if (program != 0)
                {
                    api.DeleteProgram(program);
                }
            }
        }
        delete impl_;
        impl_ = nullptr;
    }
    if (context_ != nullptr)
    {
        SDL_GL_DestroyContext(static_cast<SDL_GLContext>(context_));
        context_ = nullptr;
    }
    if (window_ != nullptr)
    {
        SDL_DestroyWindow(static_cast<SDL_Window*>(window_));
        window_ = nullptr;
        SDL_Quit();
    }
}

bool MapRenderer::MapPointAt(
    std::uint32_t x,
    std::uint32_t y,
    double& u,
    double& v
)
{
    if (impl_ == nullptr
        || !impl_->mapPointReadback
        || x >= impl_->windowWidth
        || y >= impl_->windowHeight)
    {
        return false;
    }
    // Off the map reads back as the cleared zero, which is also a legitimate
    // corner of the map -- so the id attachment is what says whether the pixel
    // is on the surface at all, and this only says where.
    if (PickAt(x, y) == 0)
    {
        return false;
    }
    Api& api = impl_->api;
    api.BindFramebuffer(GL_READ_FRAMEBUFFER, impl_->framebuffer);
    api.ReadBuffer(GL_COLOR_ATTACHMENT2);
    std::uint16_t pixel[2] = {0, 0};
    const GLint row =
        static_cast<GLint>(impl_->windowHeight) - 1 - static_cast<GLint>(y);
    api.PixelStorei(GL_PACK_ALIGNMENT, 1);
    api.ReadPixels(
        static_cast<GLint>(x), row, 1, 1,
        GL_RG, GL_UNSIGNED_SHORT, pixel
    );
    api.PixelStorei(GL_PACK_ALIGNMENT, 4);
    api.BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    u = static_cast<double>(pixel[0]) / 65535.0;
    v = static_cast<double>(pixel[1]) / 65535.0;
    return true;
}

std::uint32_t MapRenderer::PaletteSide() const noexcept
{
    return impl_ == nullptr ? 0 : impl_->paletteSide;
}

std::size_t MapRenderer::PaletteSize() const noexcept
{
    return impl_ == nullptr
        ? 0
        : static_cast<std::size_t>(impl_->paletteSide) * impl_->paletteSide;
}

void MapRenderer::SetPalette(const std::vector<std::uint32_t>& palette)
{
    if (impl_ == nullptr)
    {
        return;
    }
    std::vector<std::uint32_t> texels(
        static_cast<std::size_t>(impl_->paletteSide) * impl_->paletteSide,
        0u
    );
    const std::size_t count = palette.size() < texels.size()
        ? palette.size()
        : texels.size();
    std::memcpy(texels.data(), palette.data(), count * sizeof(std::uint32_t));
    Api& api = impl_->api;
    api.BindTexture(GL_TEXTURE_2D, impl_->paletteTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(impl_->paletteSide),
        static_cast<GLsizei>(impl_->paletteSide), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, texels.data()
    );
}

void MapRenderer::SetPolarFill(
    float red,
    float green,
    float blue,
    float alpha
)
{
    if (impl_ == nullptr)
    {
        return;
    }
    impl_->polarFill[0] = red;
    impl_->polarFill[1] = green;
    impl_->polarFill[2] = blue;
    impl_->polarFill[3] = alpha;
}


void MapRenderer::Draw(
    const MapProjection& projection,
    const MapCamera& camera
)
{
    if (impl_ == nullptr)
    {
        return;
    }
    Api& api = impl_->api;
    impl_->EnsureProvinceLines();

    // The grid is generated CENTRED ON THE CAMERA, not on u = 0.
    //
    // Below a full sphere the surface is an open cylinder with a cut edge, and
    // a grid pinned to u = 0 puts that edge at a fixed longitude -- so turning
    // the map far enough swings it into view. Building the grid around the
    // camera instead puts the edge at the far end of the strip, which is
    // behind the viewer whatever the camera does. Nothing has to be clamped
    // and no longitude is out of reach.
    //
    // It depends only on the bend, so it is still rebuilt only when the bend
    // moves: turning the map changes the map OFFSET, which is a uniform.
    if (impl_->uploadedBend != camera.bend)
    {
        const std::uint32_t columns = impl_->columns + 1;
        const std::uint32_t rows = impl_->rows + 1;

        // How far past the raster the grid has to run to reach the pole.
        //
        // The morph puts v at latitude phi = 2*pi*b*(0.5 - v)*aspect, so the
        // pole (phi = pi/2) sits at |0.5 - v| = 0.25 / (b * aspect). At b = 1
        // and this corpus's aspect that is v = -0.15 and 1.15; as b falls the
        // sphere's radius grows as 1/b and the pole runs away without bound,
        // because a plane has no poles to close.
        //
        // So it is clamped. Above the bend where the clamp binds the cap shuts
        // exactly; below it the surface is a partly unrolled sheet whose ends
        // are edges rather than holes, and the camera controller has stopped
        // letting the view orbit by then anyway.
        const double aspect = projection.Aspect();
        const double bend = camera.bend > 1e-4 ? camera.bend : 1e-4;
        const double reach = 0.25 / (bend * aspect) - 0.5;
        double fade = (bend - kPolarFadeNone)
            / (kPolarFadeFull - kPolarFadeNone);
        fade = fade < 0.0 ? 0.0 : (fade > 1.0 ? 1.0 : fade);
        fade = fade * fade * (3.0 - 2.0 * fade);      // smooth at both ends
        impl_->polarPad = reach < 0.0 ? 0.0 : reach * fade;
        const double span = 1.0 + 2.0 * impl_->polarPad;

        std::size_t cursor = 0;
        for (std::uint32_t row = 0; row < rows; ++row)
        {
            const double v = -impl_->polarPad
                + span * static_cast<double>(row)
                    / static_cast<double>(impl_->rows);
            for (std::uint32_t column = 0; column < columns; ++column)
            {
                const double u = static_cast<double>(column)
                    / static_cast<double>(impl_->columns);
                const MapPoint point =
                    ProjectMapPoint(projection, u, v, camera.bend);
                impl_->positions[cursor++] = static_cast<float>(point.x);
                impl_->positions[cursor++] = static_cast<float>(point.y);
                impl_->positions[cursor++] = static_cast<float>(point.z);
            }
        }
        api.BindBuffer(GL_ARRAY_BUFFER, impl_->vertexBuffer);
        api.BufferSubData(
            GL_ARRAY_BUFFER,
            0,
            static_cast<GLsizeiptr>(
                impl_->positions.size() * sizeof(float)
            ),
            impl_->positions.data()
        );
        impl_->uploadedBend = camera.bend;
    }

    // The camera sits at the middle of the grid by construction; the real
    // longitude is carried by uMapOffset.
    const MapViewMatrix view = BuildMapViewMatrix(
        projection,
        CameraInGridSpace(camera)
    );
    const double aspect = static_cast<double>(impl_->windowWidth)
        / static_cast<double>(impl_->windowHeight);
    const double fov = 45.0 * 3.14159265358979323846 / 180.0;
    const double focal = 1.0 / std::tan(fov * 0.5);
    const double nearPlane = 0.01;
    const double farPlane = 100.0;
    double perspective[16] = {};
    perspective[0] = focal / aspect;
    perspective[5] = focal;
    perspective[10] = (farPlane + nearPlane) / (nearPlane - farPlane);
    perspective[11] = (2.0 * farPlane * nearPlane) / (nearPlane - farPlane);
    perspective[14] = -1.0;

    float mvp[16] = {};
    for (int row = 0; row < 4; ++row)
    {
        for (int column = 0; column < 4; ++column)
        {
            double sum = 0.0;
            for (int inner = 0; inner < 4; ++inner)
            {
                sum += perspective[row * 4 + inner]
                    * view[static_cast<std::size_t>(inner * 4 + column)];
            }
            // Transposed on the way out: GLSL wants column-major and both
            // matrices here are row-major.
            mvp[column * 4 + row] = static_cast<float>(sum);
        }
    }

    api.BindFramebuffer(GL_FRAMEBUFFER, impl_->framebuffer);
    const GLenum targets[3] = {
        GL_COLOR_ATTACHMENT0,
        GL_COLOR_ATTACHMENT1,
        GL_COLOR_ATTACHMENT2
    };
    api.DrawBuffers(3, targets);
    api.Viewport(
        0,
        0,
        static_cast<GLsizei>(impl_->windowWidth),
        static_cast<GLsizei>(impl_->windowHeight)
    );
    api.ClearColor(0.05f, 0.06f, 0.09f, 1.0f);
    api.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    // The integer attachment needs its own clear: a float clear leaves it
    // undefined, and picking would then read whatever the last frame left.
    const GLuint zero[4] = {0u, 0u, 0u, 0u};
    api.ClearBufferuiv(0x1800 /* GL_COLOR */, 1, zero);
    api.Enable(GL_DEPTH_TEST);

    api.UseProgram(impl_->program);
    api.UniformMatrix4fv(impl_->viewProjectionUniform, 1, GL_FALSE, mvp);
    api.ActiveTexture(GL_TEXTURE0);
    api.BindTexture(GL_TEXTURE_2D, impl_->indexTexture);
    api.Uniform1i(impl_->indexTextureUniform, 0);
    api.ActiveTexture(GL_TEXTURE1);
    api.BindTexture(GL_TEXTURE_2D, impl_->paletteTexture);
    api.Uniform1i(impl_->paletteUniform, 1);
    api.Uniform2f(
        impl_->indexSizeUniform,
        static_cast<float>(impl_->rasterWidth),
        static_cast<float>(impl_->rasterHeight)
    );
    api.Uniform1ui(
        impl_->selectedUniform,
        static_cast<GLuint>(impl_->selected)
    );
    api.Uniform1i(
        impl_->paletteSideUniform,
        static_cast<GLint>(impl_->paletteSide)
    );
    // The map's own longitude, minus the grid's centre.
    const double offset = camera.lookAtU - 0.5;
    api.Uniform1f(impl_->polarPadUniform,
        static_cast<GLfloat>(impl_->polarPad));
    api.Uniform4f(
        impl_->polarFillUniform,
        static_cast<GLfloat>(impl_->polarFill[0]),
        static_cast<GLfloat>(impl_->polarFill[1]),
        static_cast<GLfloat>(impl_->polarFill[2]),
        static_cast<GLfloat>(impl_->polarFill[3])
    );
    api.Uniform1f(
        impl_->mapOffsetUniform,
        static_cast<float>(offset - std::floor(offset))
    );
    api.Uniform1f(
        impl_->cameraDistanceUniform, static_cast<GLfloat>(camera.distance)
    );
    api.Uniform1f(
        impl_->presentationTimeUniform,
        static_cast<GLfloat>(SDL_GetTicks()) / 1000.0f
    );
    api.Uniform1f(impl_->bendUniform, static_cast<GLfloat>(camera.bend));
    api.ActiveTexture(GL_TEXTURE2);
    api.BindTexture(GL_TEXTURE_2D, impl_->terrainTexture);
    api.Uniform1i(impl_->terrainTextureUniform, 2);
    api.ActiveTexture(GL_TEXTURE3);
    api.BindTexture(GL_TEXTURE_2D, impl_->terrainPaletteTexture);
    api.Uniform1i(impl_->terrainPaletteUniform, 3);
    api.ActiveTexture(GL_TEXTURE19);
    api.BindTexture(GL_TEXTURE_2D, impl_->terrainRawTexture);
    api.Uniform1i(impl_->terrainRawTextureUniform, 19);
    api.ActiveTexture(GL_TEXTURE4);
    api.BindTexture(GL_TEXTURE_2D, impl_->waterTexture);
    api.Uniform1i(impl_->waterTextureUniform, 4);
    api.ActiveTexture(GL_TEXTURE5);
    api.BindTexture(GL_TEXTURE_2D_ARRAY, impl_->detailTexture);
    api.Uniform1i(impl_->detailTextureUniform, 5);
    api.ActiveTexture(GL_TEXTURE6);
    api.BindTexture(GL_TEXTURE_2D, impl_->detailAlphaTexture);
    api.Uniform1i(impl_->detailAlphaUniform, 6);
    api.ActiveTexture(GL_TEXTURE7);
    api.BindTexture(GL_TEXTURE_2D, impl_->colormapTexture);
    api.Uniform1i(impl_->colormapTextureUniform, 7);
    api.ActiveTexture(GL_TEXTURE8);
    api.BindTexture(GL_TEXTURE_2D, impl_->colormapWaterTexture);
    api.Uniform1i(impl_->colormapWaterTextureUniform, 8);
    api.ActiveTexture(GL_TEXTURE13);
    api.BindTexture(GL_TEXTURE_2D, impl_->colormapCloseTexture);
    api.Uniform1i(impl_->colormapCloseTextureUniform, 13);
    api.ActiveTexture(GL_TEXTURE18);
    api.BindTexture(GL_TEXTURE_2D_ARRAY, impl_->colormapNearTexture);
    api.Uniform1i(impl_->colormapNearTextureUniform, 18);
    api.Uniform1f(
        impl_->colormapNearColumnsUniform, impl_->colormapNearColumns);
    api.Uniform1f(impl_->colormapNearRowsUniform, impl_->colormapNearRows);
    api.Uniform1f(
        impl_->colormapNearTileSizeUniform, impl_->colormapNearTileSize);
    api.Uniform1f(
        impl_->colormapNearNativeWidthUniform,
        impl_->colormapNearNativeWidth);
    api.Uniform1f(
        impl_->colormapNearNativeHeightUniform,
        impl_->colormapNearNativeHeight);
    api.ActiveTexture(GL_TEXTURE17);
    api.BindTexture(GL_TEXTURE_2D, impl_->politicalReliefTexture);
    api.Uniform1i(impl_->politicalReliefTextureUniform, 17);
    api.ActiveTexture(GL_TEXTURE9);
    api.BindTexture(GL_TEXTURE_2D, impl_->oceanTexture);
    api.Uniform1i(impl_->oceanTextureUniform, 9);
    api.ActiveTexture(GL_TEXTURE15);
    api.BindTexture(GL_TEXTURE_2D, impl_->waterBlurTexture);
    api.Uniform1i(impl_->waterBlurTextureUniform, 15);
    api.ActiveTexture(GL_TEXTURE10);
    api.BindTexture(GL_TEXTURE_2D, impl_->baseTexture);
    api.Uniform1i(impl_->baseTextureUniform, 10);
    api.ActiveTexture(GL_TEXTURE16);
    api.BindTexture(GL_TEXTURE_2D, impl_->grainNoiseTexture);
    api.Uniform1i(impl_->grainNoiseTextureUniform, 16);
    api.ActiveTexture(GL_TEXTURE11);
    api.BindTexture(GL_TEXTURE_2D, impl_->seaNormalTexture);
    api.Uniform1i(impl_->seaNormalTextureUniform, 11);
    api.ActiveTexture(GL_TEXTURE12);
    api.BindTexture(GL_TEXTURE_2D, impl_->shimmerNoiseTexture);
    api.Uniform1i(impl_->shimmerNoiseTextureUniform, 12);
    api.ActiveTexture(GL_TEXTURE14);
    api.BindTexture(GL_TEXTURE_2D, impl_->overlayTileTexture);
    api.Uniform1i(impl_->overlayTileTextureUniform, 14);
    api.Uniform1f(impl_->terrainMixUniform,
        static_cast<GLfloat>(impl_->terrainMix));
    api.Uniform1i(impl_->hasTerrainUniform, impl_->hasTerrain ? 1 : 0);
    api.Uniform1i(
        impl_->hasTerrainRawUniform, impl_->hasTerrainRaw ? 1 : 0);
    api.Uniform1i(impl_->hasDetailUniform, impl_->hasDetail ? 1 : 0);
    api.Uniform1i(impl_->detailCellsUniform, impl_->detailCells);
    api.Uniform1i(impl_->hasColormapUniform, impl_->hasColormap ? 1 : 0);
    api.Uniform1i(
        impl_->hasPoliticalReliefUniform,
        impl_->hasPoliticalRelief ? 1 : 0);
    api.Uniform1i(
        impl_->hasColormapCloseUniform, impl_->hasColormapClose ? 1 : 0);
    api.Uniform1i(
        impl_->hasColormapNearUniform, impl_->hasColormapNear ? 1 : 0);
    api.Uniform1i(impl_->hasColormapWaterUniform,
        impl_->hasColormapWater ? 1 : 0);
    api.Uniform1i(impl_->hasOceanUniform, impl_->hasOcean ? 1 : 0);
    api.Uniform1i(impl_->hasWaterBlurUniform, impl_->hasWaterBlur ? 1 : 0);
    api.Uniform1i(impl_->hasBaseUniform, impl_->hasBase ? 1 : 0);
    api.Uniform1i(
        impl_->hasGrainNoiseUniform, impl_->hasGrainNoise ? 1 : 0);
    api.Uniform1i(impl_->hasSeaNormalUniform, impl_->hasSeaNormal ? 1 : 0);
    api.Uniform1i(
        impl_->hasShimmerNoiseUniform, impl_->hasShimmerNoise ? 1 : 0);
    api.Uniform1i(
        impl_->hasOverlayTileUniform, impl_->hasOverlayTile ? 1 : 0);
    api.Uniform1ui(impl_->waterCategoryUniform, impl_->waterCategory);
    api.Uniform4f(
        impl_->waterColourUniform,
        static_cast<GLfloat>(impl_->waterColour[0]),
        static_cast<GLfloat>(impl_->waterColour[1]),
        static_cast<GLfloat>(impl_->waterColour[2]),
        static_cast<GLfloat>(impl_->waterColour[3])
    );
    api.Uniform1i(impl_->hasWaterUniform, impl_->hasWater ? 1 : 0);
    api.BindVertexArray(impl_->vao);
    api.DrawElements(
        GL_TRIANGLES,
        impl_->elementCount,
        GL_UNSIGNED_INT,
        nullptr
    );

    api.BindFramebuffer(GL_READ_FRAMEBUFFER, impl_->framebuffer);
    api.ReadBuffer(GL_COLOR_ATTACHMENT0);
    api.BindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    api.BlitFramebuffer(
        0, 0,
        static_cast<GLint>(impl_->windowWidth),
        static_cast<GLint>(impl_->windowHeight),
        0, 0,
        static_cast<GLint>(impl_->windowWidth),
        static_cast<GLint>(impl_->windowHeight),
        GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT,
        GL_NEAREST_FILTER_BLIT
    );
    api.BindFramebuffer(GL_FRAMEBUFFER, 0);

    if (!impl_->mapLineDraws.empty())
    {
        api.Disable(GL_DEPTH_TEST);
        api.Enable(GL_BLEND);
        api.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        api.UseProgram(impl_->mapLineProgram);
        api.UniformMatrix4fv(
            impl_->mapLineViewProjectionUniform, 1, GL_FALSE, mvp);
        api.Uniform2f(
            impl_->mapLineViewportUniform,
            static_cast<float>(impl_->windowWidth),
            static_cast<float>(impl_->windowHeight));
        api.Uniform2f(
            impl_->mapLineRasterSizeUniform,
            static_cast<float>(impl_->rasterWidth),
            static_cast<float>(impl_->rasterHeight));
        api.Uniform1f(
            impl_->mapLineOffsetUniform,
            static_cast<float>(offset - std::floor(offset)));
        api.Uniform1f(
            impl_->mapLineBendUniform, static_cast<float>(camera.bend));
        api.Uniform1f(
            impl_->mapLineAspectUniform,
            static_cast<float>(projection.Aspect()));
        api.ActiveTexture(GL_TEXTURE0);
        api.BindTexture(GL_TEXTURE_2D, impl_->mapPointTarget);
        api.Uniform1i(impl_->mapLineVisibleMapPointUniform, 0);
        api.ActiveTexture(GL_TEXTURE1);
        api.BindTexture(GL_TEXTURE_2D, impl_->mapLineTexture);
        api.Uniform1i(impl_->mapLineTextureUniform, 1);
        api.Uniform2f(
            impl_->mapLineTextureGridUniform,
            static_cast<float>(impl_->mapLineTextureColumns),
            static_cast<float>(impl_->mapLineTextureRows));
        api.BindVertexArray(impl_->mapLineVao);

        const auto visibilityFor = [&](const Impl::MapLineStyle& style)
        {
            if (style.fadeEnd <= style.fadeBegin)
            {
                return 1.0f;
            }
            return std::clamp(
                (style.fadeEnd - static_cast<float>(camera.distance))
                    / (style.fadeEnd - style.fadeBegin),
                0.0f,
                1.0f);
        };

        for (const Impl::MapLineDraw& draw : impl_->mapLineDraws)
        {
            const Impl::MapLineStyle& style = impl_->mapLineStyles[
                Impl::LineStyleIndex(draw.kind)];
            const float visibility = visibilityFor(style);
            if (style.width <= 0.0f || style.outlineWidth <= 0.0f
                || style.outlineColour[3] <= 0.0f
                || visibility <= 0.001f)
            {
                continue;
            }
            api.Uniform4f(
                impl_->mapLineColourUniform,
                style.outlineColour[0],
                style.outlineColour[1],
                style.outlineColour[2],
                style.outlineColour[3] * visibility);
            api.Uniform1f(
                impl_->mapLineWidthUniform,
                std::max(
                    0.75f,
                    (style.width + style.outlineWidth * 2.0f)
                        * (0.7f + 0.3f * visibility)));
            api.Uniform1f(impl_->mapLineTextureStrengthUniform, 0.0f);
            api.Uniform1f(
                impl_->mapLineAntialiasUniform, style.antiAlias);
            api.DrawArrays(GL_LINES_ADJACENCY, draw.first, draw.count);
        }

        for (const Impl::MapLineDraw& draw : impl_->mapLineDraws)
        {
            const Impl::MapLineStyle& style = impl_->mapLineStyles[
                Impl::LineStyleIndex(draw.kind)];
            const float visibility = visibilityFor(style);
            if (style.width <= 0.0f || style.colour[3] <= 0.0f
                || visibility <= 0.001f)
            {
                continue;
            }
            api.Uniform4f(
                impl_->mapLineColourUniform,
                style.colour[0],
                style.colour[1],
                style.colour[2],
                style.colour[3] * visibility);
            api.Uniform1f(
                impl_->mapLineWidthUniform,
                std::max(0.75f, style.width * (0.7f + 0.3f * visibility)));
            api.Uniform2f(
                impl_->mapLineTextureCellUniform,
                static_cast<float>(style.textureColumn),
                static_cast<float>(style.textureRow));
            api.Uniform1f(
                impl_->mapLineTextureRepeatUniform, style.textureRepeat);
            api.Uniform1f(
                impl_->mapLineTextureStrengthUniform,
                impl_->hasMapLineTexture ? style.textureStrength : 0.0f);
            api.Uniform1f(
                impl_->mapLineAntialiasUniform, style.antiAlias);
            api.DrawArrays(GL_LINES_ADJACENCY, draw.first, draw.count);
        }
        api.BindVertexArray(0);
        api.ActiveTexture(GL_TEXTURE0);
        api.Disable(GL_BLEND);
        api.Enable(GL_DEPTH_TEST);
    }
}

void MapRenderer::SetSelection(std::uint16_t provinceIndex)
{
    if (impl_ != nullptr)
    {
        impl_->selected = provinceIndex;
    }
}

void MapRenderer::SetFontAtlas(
    const std::vector<std::uint8_t>& coverage,
    std::uint32_t width,
    std::uint32_t height
)
{
    if (impl_ == nullptr
        || width == 0
        || height == 0
        || coverage.size()
            != static_cast<std::size_t>(width) * height)
    {
        return;
    }
    Api& api = impl_->api;
    if (impl_->atlasTexture == 0)
    {
        api.GenTextures(1, &impl_->atlasTexture);
    }
    api.BindTexture(GL_TEXTURE_2D, impl_->atlasTexture);
    // Rows of a coverage bitmap are not multiples of four bytes. Without this
    // every row after the first is read at the wrong offset, which looks like
    // a font that shears.
    api.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_R8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RED, GL_UNSIGNED_BYTE, coverage.data()
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    api.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    impl_->atlasWidth = width;
    impl_->atlasHeight = height;
}

void MapRenderer::DrawOverlay(const std::vector<OverlayQuad>& quads)
{
    if (impl_ == nullptr || quads.empty())
    {
        return;
    }
    Api& api = impl_->api;
    impl_->overlayVertices.clear();
    impl_->overlayVertices.reserve(quads.size() * 6 * 9);
    for (const OverlayQuad& quad : quads)
    {
        if (quad.width <= 0 || quad.height <= 0)
        {
            continue;
        }
        const float red = static_cast<float>(quad.colour & 0xFFu) / 255.0f;
        const float green =
            static_cast<float>((quad.colour >> 8) & 0xFFu) / 255.0f;
        const float blue =
            static_cast<float>((quad.colour >> 16) & 0xFFu) / 255.0f;
        const float alpha =
            static_cast<float>((quad.colour >> 24) & 0xFFu) / 255.0f;
        const float textured = quad.textured ? 1.0f : 0.0f;
        const float left = static_cast<float>(quad.x);
        const float top = static_cast<float>(quad.y);
        const float right = left + static_cast<float>(quad.width);
        const float bottom = top + static_cast<float>(quad.height);
        const float atlasLeft = static_cast<float>(quad.atlasX);
        const float atlasTop = static_cast<float>(quad.atlasY);
        const float atlasRight = atlasLeft + static_cast<float>(quad.width);
        const float atlasBottom = atlasTop + static_cast<float>(quad.height);
        const float corners[6][4] = {
            {left, top, atlasLeft, atlasTop},
            {right, top, atlasRight, atlasTop},
            {right, bottom, atlasRight, atlasBottom},
            {left, top, atlasLeft, atlasTop},
            {right, bottom, atlasRight, atlasBottom},
            {left, bottom, atlasLeft, atlasBottom}
        };
        for (const float* corner : corners)
        {
            impl_->overlayVertices.push_back(corner[0]);
            impl_->overlayVertices.push_back(corner[1]);
            impl_->overlayVertices.push_back(corner[2]);
            impl_->overlayVertices.push_back(corner[3]);
            impl_->overlayVertices.push_back(red);
            impl_->overlayVertices.push_back(green);
            impl_->overlayVertices.push_back(blue);
            impl_->overlayVertices.push_back(alpha);
            impl_->overlayVertices.push_back(textured);
        }
    }
    if (impl_->overlayVertices.empty())
    {
        return;
    }

    api.BindFramebuffer(GL_FRAMEBUFFER, 0);
    api.Viewport(
        0, 0,
        static_cast<GLsizei>(impl_->windowWidth),
        static_cast<GLsizei>(impl_->windowHeight)
    );
    api.Disable(GL_DEPTH_TEST);
    api.Enable(GL_BLEND);
    api.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    api.UseProgram(impl_->overlayProgram);
    api.Uniform2f(
        impl_->overlayViewportUniform,
        static_cast<float>(impl_->windowWidth),
        static_cast<float>(impl_->windowHeight)
    );
    api.Uniform2f(
        impl_->overlayAtlasSizeUniform,
        static_cast<float>(impl_->atlasWidth),
        static_cast<float>(impl_->atlasHeight)
    );
    api.ActiveTexture(GL_TEXTURE0);
    api.BindTexture(GL_TEXTURE_2D, impl_->atlasTexture);
    api.Uniform1i(impl_->overlayAtlasUniform, 0);
    api.BindVertexArray(impl_->overlayVao);
    api.BindBuffer(GL_ARRAY_BUFFER, impl_->overlayBuffer);
    api.BufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(
            impl_->overlayVertices.size() * sizeof(float)
        ),
        impl_->overlayVertices.data(),
        GL_DYNAMIC_DRAW
    );
    api.DrawArrays(
        GL_TRIANGLES,
        0,
        static_cast<GLsizei>(impl_->overlayVertices.size() / 9)
    );
    api.BindVertexArray(0);
    api.Disable(GL_BLEND);
}

void MapRenderer::DrawInset(
    const MapProjection& projection,
    const MapCamera& camera,
    std::int32_t x,
    std::int32_t y,
    std::int32_t width,
    std::int32_t height,
    float boxOpacity
)
{
    if (impl_ == nullptr || width <= 0 || height <= 0)
    {
        return;
    }
    Api& api = impl_->api;

    // One-time: a screen-filling quad in clip space, textured so raster row 0
    // -- the top of the index raster, the north edge -- lands at the top of
    // the viewport. At bend 0 the map surface IS the plane, so there is
    // nothing to tessellate: the shader samples the index texture per fragment
    // across two triangles. The map's world extent is measured here too, only
    // to scale the "you are here" box.
    if (impl_->insetVao == 0)
    {
        const MapPoint north = ProjectMapPoint(projection, 0.0, 0.0, 0.0);
        const MapPoint south = ProjectMapPoint(projection, 0.0, 1.0, 0.0);
        impl_->insetMinY = std::min(north.y, south.y);
        impl_->insetMaxY = std::max(north.y, south.y);
        // Clip-space xy, then aTexture = ((x+1)/2, (1-y)/2): x runs west to
        // east, y runs north (clip +1) to south.
        const float position[18] = {
            -1.0f, -1.0f, 0.0f,   1.0f, -1.0f, 0.0f,   1.0f,  1.0f, 0.0f,
            -1.0f, -1.0f, 0.0f,   1.0f,  1.0f, 0.0f,  -1.0f,  1.0f, 0.0f
        };
        const float texture[12] = {
            0.0f, 1.0f,   1.0f, 1.0f,   1.0f, 0.0f,
            0.0f, 1.0f,   1.0f, 0.0f,   0.0f, 0.0f
        };
        api.GenVertexArrays(1, &impl_->insetVao);
        api.BindVertexArray(impl_->insetVao);
        api.GenBuffers(1, &impl_->insetVertexBuffer);
        api.BindBuffer(GL_ARRAY_BUFFER, impl_->insetVertexBuffer);
        api.BufferData(GL_ARRAY_BUFFER, sizeof(position), position,
                       GL_STATIC_DRAW);
        api.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, nullptr);
        api.EnableVertexAttribArray(0);
        api.GenBuffers(1, &impl_->insetTexBuffer);
        api.BindBuffer(GL_ARRAY_BUFFER, impl_->insetTexBuffer);
        api.BufferData(GL_ARRAY_BUFFER, sizeof(texture), texture,
                       GL_STATIC_DRAW);
        api.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
        api.EnableVertexAttribArray(1);
        api.BindVertexArray(0);
    }

    // Letterbox the map's aspect into the rect so the overview is not
    // stretched. Everything below -- the map draw, the frame, the box -- is
    // laid out in this sub-rectangle, still in top-left window pixels. The
    // map is equirectangular, so its shape is the raster's.
    const double mapAspect = impl_->rasterHeight == 0
        ? 2.0
        : static_cast<double>(impl_->rasterWidth)
            / static_cast<double>(impl_->rasterHeight);
    double fitW = static_cast<double>(width);
    double fitH = static_cast<double>(height);
    if (fitW / fitH > mapAspect)
    {
        fitW = fitH * mapAspect;
    }
    else
    {
        fitH = fitW / mapAspect;
    }
    const std::int32_t rx =
        x + static_cast<std::int32_t>((width - fitW) * 0.5);
    const std::int32_t ry =
        y + static_cast<std::int32_t>((height - fitH) * 0.5);
    const std::int32_t rw = static_cast<std::int32_t>(fitW);
    const std::int32_t rh = static_cast<std::int32_t>(fitH);

    // --- the map, flat, into the sub-rect ------------------------------
    //
    // The quad is already in clip space and the viewport does the framing, so
    // the shader's uViewProjection is identity here.
    const float identity[16] = {
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };

    api.BindFramebuffer(GL_FRAMEBUFFER, 0);
    api.Disable(GL_DEPTH_TEST);
    api.Disable(GL_BLEND);
    // GL's viewport origin is bottom-left; the rect is given top-left.
    api.Viewport(
        rx,
        static_cast<GLint>(impl_->windowHeight) - ry - rh,
        rw,
        rh
    );
    api.UseProgram(impl_->program);
    api.UniformMatrix4fv(impl_->viewProjectionUniform, 1, GL_FALSE, identity);
    api.ActiveTexture(GL_TEXTURE0);
    api.BindTexture(GL_TEXTURE_2D, impl_->indexTexture);
    api.Uniform1i(impl_->indexTextureUniform, 0);
    api.ActiveTexture(GL_TEXTURE1);
    api.BindTexture(GL_TEXTURE_2D, impl_->paletteTexture);
    api.Uniform1i(impl_->paletteUniform, 1);
    api.Uniform2f(
        impl_->indexSizeUniform,
        static_cast<float>(impl_->rasterWidth),
        static_cast<float>(impl_->rasterHeight)
    );
    api.Uniform1ui(impl_->selectedUniform,
                   static_cast<GLuint>(impl_->selected));
    api.Uniform1i(impl_->paletteSideUniform,
                  static_cast<GLint>(impl_->paletteSide));
    api.Uniform1f(impl_->polarPadUniform, 0.0f);
    api.Uniform4f(
        impl_->polarFillUniform,
        impl_->polarFill[0], impl_->polarFill[1],
        impl_->polarFill[2], impl_->polarFill[3]
    );
    api.Uniform1f(impl_->mapOffsetUniform, 0.0f);
    api.BindVertexArray(impl_->insetVao);
    api.DrawArrays(GL_TRIANGLES, 0, 6);
    api.BindVertexArray(0);

    // --- the frame and the "you are here" box, in window pixels --------
    api.Viewport(
        0, 0,
        static_cast<GLsizei>(impl_->windowWidth),
        static_cast<GLsizei>(impl_->windowHeight)
    );

    std::vector<float> solids;
    const auto rect = [&solids](double px, double py, double pw, double ph,
                                std::uint32_t colour)
    {
        if (pw <= 0.0 || ph <= 0.0)
        {
            return;
        }
        const float red = static_cast<float>(colour & 0xFFu) / 255.0f;
        const float green =
            static_cast<float>((colour >> 8) & 0xFFu) / 255.0f;
        const float blue =
            static_cast<float>((colour >> 16) & 0xFFu) / 255.0f;
        const float alpha =
            static_cast<float>((colour >> 24) & 0xFFu) / 255.0f;
        const float x0 = static_cast<float>(px);
        const float y0 = static_cast<float>(py);
        const float x1 = static_cast<float>(px + pw);
        const float y1 = static_cast<float>(py + ph);
        const float corners[6][2] = {
            {x0, y0}, {x1, y0}, {x1, y1}, {x0, y0}, {x1, y1}, {x0, y1}
        };
        for (const float* corner : corners)
        {
            solids.push_back(corner[0]);
            solids.push_back(corner[1]);
            solids.push_back(0.0f);
            solids.push_back(0.0f);
            solids.push_back(red);
            solids.push_back(green);
            solids.push_back(blue);
            solids.push_back(alpha);
            solids.push_back(0.0f);
        }
    };

    // A one-pixel frame, drawn as four edges just outside the map.
    const std::uint32_t frameColour = 0xC0202024u;
    rect(rx - 1, ry - 1, rw + 2, 1, frameColour);
    rect(rx - 1, ry + rh, rw + 2, 1, frameColour);
    rect(rx - 1, ry - 1, 1, rh + 2, frameColour);
    rect(rx + rw, ry - 1, 1, rh + 2, frameColour);

    // The box, faded by the caller as the view settles. Its size is the main
    // view's visible span, approximated from the camera distance and a 45
    // degree field of view -- exact for a flat view, an over-estimate as the
    // map curves, but always centred on what the main camera looks at. It is
    // then clipped to the frame: the part of the view that is off the map is
    // dropped and what is left is redrawn as a rectangle that fits.
    if (boxOpacity > 0.0f)
    {
        const double look = camera.lookAtU - std::floor(camera.lookAtU);
        const double lookV = camera.lookAtV < 0.0
            ? 0.0
            : (camera.lookAtV > 1.0 ? 1.0 : camera.lookAtV);
        const double tanHalfFov = std::tan(45.0 * 3.14159265358979 / 360.0);
        const double worldHeight = impl_->insetMaxY - impl_->insetMinY;
        const double mainAspect = static_cast<double>(impl_->windowWidth)
            / static_cast<double>(impl_->windowHeight);
        double halfV = worldHeight > 1e-9
            ? camera.distance * tanHalfFov / worldHeight
            : 0.2;
        // The map is equirectangular, so its world width is its height times
        // the raster's aspect; that turns the vertical span into a horizontal
        // one without needing the width in world units.
        double halfU = halfV * mainAspect
            * static_cast<double>(impl_->rasterHeight)
            / static_cast<double>(impl_->rasterWidth);
        halfV = halfV < 0.01 ? 0.01 : (halfV > 0.5 ? 0.5 : halfV);
        halfU = halfU < 0.01 ? 0.01 : (halfU > 0.5 ? 0.5 : halfU);
        const double cx = rx + look * rw;
        const double cy = ry + lookV * rh;

        // Clip to the frame, then rebuild the outline from the part that is
        // left, so the box never draws outside the overview.
        const double x0 = std::max<double>(cx - halfU * rw, rx);
        const double y0 = std::max<double>(cy - halfV * rh, ry);
        const double x1 = std::min<double>(cx + halfU * rw, rx + rw);
        const double y1 = std::min<double>(cy + halfV * rh, ry + rh);
        if (x1 > x0 && y1 > y0)
        {
            const std::uint32_t a = static_cast<std::uint32_t>(
                (boxOpacity < 1.0f ? boxOpacity : 1.0f) * 255.0f + 0.5f);
            const std::uint32_t boxColour = (a << 24) | 0x00F0F0F0u;
            const double edge = 2.0;
            const double ew = x1 - x0;
            const double eh = y1 - y0;
            rect(x0, y0, ew, edge, boxColour);
            rect(x0, y1 - edge, ew, edge, boxColour);
            rect(x0, y0, edge, eh, boxColour);
            rect(x1 - edge, y0, edge, eh, boxColour);
        }
    }

    if (solids.empty())
    {
        return;
    }
    api.Disable(GL_DEPTH_TEST);
    api.Enable(GL_BLEND);
    api.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    api.UseProgram(impl_->overlayProgram);
    api.Uniform2f(
        impl_->overlayViewportUniform,
        static_cast<float>(impl_->windowWidth),
        static_cast<float>(impl_->windowHeight)
    );
    api.Uniform2f(impl_->overlayAtlasSizeUniform, 1.0f, 1.0f);
    api.ActiveTexture(GL_TEXTURE0);
    api.BindTexture(GL_TEXTURE_2D, impl_->atlasTexture);
    api.Uniform1i(impl_->overlayAtlasUniform, 0);
    api.BindVertexArray(impl_->overlayVao);
    api.BindBuffer(GL_ARRAY_BUFFER, impl_->overlayBuffer);
    api.BufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(solids.size() * sizeof(float)),
        solids.data(),
        GL_DYNAMIC_DRAW
    );
    api.DrawArrays(
        GL_TRIANGLES, 0, static_cast<GLsizei>(solids.size() / 9)
    );
    api.BindVertexArray(0);
    api.Disable(GL_BLEND);
    api.Enable(GL_DEPTH_TEST);
}

std::uint32_t MapRenderer::ColourAt(std::uint32_t x, std::uint32_t y)
{
    if (impl_ == nullptr
        || x >= impl_->windowWidth
        || y >= impl_->windowHeight)
    {
        return 0;
    }
    Api& api = impl_->api;
    api.BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    // PickAt leaves the read buffer pointing at the id attachment. On the
    // default framebuffer that name is not even legal, so it has to be set
    // back every time rather than assumed.
    api.ReadBuffer(GL_BACK);
    std::uint8_t pixel[4] = {};
    const GLint row =
        static_cast<GLint>(impl_->windowHeight) - 1 - static_cast<GLint>(y);
    api.ReadPixels(
        static_cast<GLint>(x), row, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel
    );
    return static_cast<std::uint32_t>(pixel[0])
        | (static_cast<std::uint32_t>(pixel[1]) << 8)
        | (static_cast<std::uint32_t>(pixel[2]) << 16)
        | (static_cast<std::uint32_t>(pixel[3]) << 24);
}

MapInput MapRenderer::PollInput()
{
    MapInput input;
    if (window_ == nullptr)
    {
        input.quit = true;
        return input;
    }
    // Relative motion is accumulated from the events rather than differenced
    // from the cursor position: a difference misses everything that happened
    // between two frames, which is most of a fast drag.
    SDL_Event event;
    while (SDL_PollEvent(&event))
    {
        switch (event.type)
        {
        case SDL_EVENT_QUIT:
            input.quit = true;
            break;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            input.quit = true;
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        {
            // The drawable size, not the window size: they differ on a
            // high-DPI display, and every pixel below -- the viewport, the
            // attachments, a pick -- is in drawable coordinates.
            const std::uint32_t width =
                static_cast<std::uint32_t>(event.window.data1);
            const std::uint32_t height =
                static_cast<std::uint32_t>(event.window.data2);
            Resize(width, height);
            input.resized = true;
            input.viewportWidth = width;
            input.viewportHeight = height;
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
            if (event.button.button == SDL_BUTTON_LEFT)
            {
                input.pressed = true;
            }
            break;
        case SDL_EVENT_MOUSE_MOTION:
            if ((event.motion.state
                & (SDL_BUTTON_MMASK | SDL_BUTTON_RMASK)) != 0)
            {
                input.dragX += static_cast<std::int32_t>(event.motion.xrel);
                input.dragY += static_cast<std::int32_t>(event.motion.yrel);
            }
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            input.wheel += static_cast<double>(event.wheel.y);
            break;
        case SDL_EVENT_KEY_DOWN:
            if (event.key.key == SDLK_ESCAPE)
            {
                input.quit = true;
            }
            else if (event.key.key == SDLK_SPACE)
            {
                input.step = true;
            }
            else if (event.key.key == SDLK_T)
            {
                input.cycleTerrain = true;
            }
            else if (event.key.key >= SDLK_F1 && event.key.key <= SDLK_F12)
            {
                input.modeSelect =
                    static_cast<std::int32_t>(event.key.key - SDLK_F1);
            }
            else if (event.key.key >= SDLK_0 && event.key.key <= SDLK_9)
            {
                // 1 is flat, 9 is very nearly a globe, 0 is the globe. A
                // continuous control still needs somewhere to jump to.
                const int digit = static_cast<int>(event.key.key - SDLK_0);
                input.bendPreset = digit == 0
                    ? 1.0
                    : static_cast<double>(digit - 1) / 8.0;
            }
            break;
        default:
            break;
        }
    }

    float mouseX = 0.0f;
    float mouseY = 0.0f;
    SDL_GetMouseState(&mouseX, &mouseY);
    input.mouseX = static_cast<std::int32_t>(mouseX);
    input.mouseY = static_cast<std::int32_t>(mouseY);

    // Held keys are read as state rather than collected as events: a viewer
    // wants "the camera is moving", not "a key repeated".
    if (!input.resized && impl_ != nullptr)
    {
        input.viewportWidth = impl_->windowWidth;
        input.viewportHeight = impl_->windowHeight;
    }
    const bool* keys = SDL_GetKeyboardState(nullptr);
    if (keys != nullptr)
    {
        input.panX = (keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_D] ? 1 : 0)
            - (keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_A] ? 1 : 0);
        input.panY = (keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_S] ? 1 : 0)
            - (keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_W] ? 1 : 0);
        input.bend = (keys[SDL_SCANCODE_RIGHTBRACKET] ? 1 : 0)
            - (keys[SDL_SCANCODE_LEFTBRACKET] ? 1 : 0);
    }
    return input;
}

void MapRenderer::Present()
{
    if (window_ != nullptr)
    {
        SDL_GL_SwapWindow(static_cast<SDL_Window*>(window_));
    }
}

std::uint16_t MapRenderer::PickAt(std::uint32_t x, std::uint32_t y)
{
    if (impl_ == nullptr
        || x >= impl_->windowWidth
        || y >= impl_->windowHeight)
    {
        return 0;
    }
    Api& api = impl_->api;
    api.BindFramebuffer(GL_READ_FRAMEBUFFER, impl_->framebuffer);
    api.ReadBuffer(GL_COLOR_ATTACHMENT1);
    std::uint16_t value = 0;
    // GL's origin is bottom-left; window coordinates are top-left.
    const GLint row =
        static_cast<GLint>(impl_->windowHeight) - 1 - static_cast<GLint>(y);
    api.ReadPixels(
        static_cast<GLint>(x),
        row,
        1,
        1,
        GL_RED_INTEGER,
        GL_UNSIGNED_SHORT,
        &value
    );
    api.BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    return value;
}

}
