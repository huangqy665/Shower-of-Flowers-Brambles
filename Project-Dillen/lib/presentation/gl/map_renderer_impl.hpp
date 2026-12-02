#pragma once

// Shared, private implementation details for the map GL renderer.
//
// Not a public header: nothing outside src/presentation/gl includes this.
// It exists so map_renderer.cpp (core: window/context/GL lifecycle,
// Open/Draw/Close, picking), map_renderer_material.cpp (terrain/water
// material texture setters) and map_renderer_lines.cpp (province/
// administrative/coastline/river line rendering) can all define methods
// of the SAME MapRenderer::Impl -- one PIMPL struct, one GL device, split
// across translation units by concern rather than duplicated or torn
// into several independently-owned GL resource sets. That larger split
// (separate classes, each with its own lifecycle) is future work, not
// this one -- this is a pure file-organisation move, zero behaviour
// change, verified by the same probes the monolithic file already
// passed.

#include "map_entity_index.hpp"
#include "map_line_mesh.hpp"
#include "map_renderer.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace dillen::presentation::gl {


// The slice of OpenGL 3.3 core this renderer uses, declared here rather than
// pulled from a loader library.
//
// A generated loader would add a second vendored dependency for about thirty
// entry points. Declaring them is eighty lines, has no build story, and makes
// the surface this renderer actually depends on legible in one place.
using GLenum = unsigned int;
using GLbitfield = unsigned int;
using GLuint = unsigned int;
using GLint = int;
using GLsizei = int;
using GLfloat = float;
using GLchar = char;
using GLboolean = unsigned char;
using GLintptr = std::intptr_t;
using GLsizeiptr = std::intptr_t;

constexpr GLenum GL_COLOR_BUFFER_BIT = 0x00004000;
constexpr GLenum GL_DEPTH_BUFFER_BIT = 0x00000100;
constexpr GLenum GL_DEPTH_TEST = 0x0B71;
constexpr GLenum GL_CULL_FACE = 0x0B44;
constexpr GLenum GL_TRIANGLES = 0x0004;
constexpr GLenum GL_TRIANGLE_STRIP = 0x0005;
constexpr GLenum GL_LINES = 0x0001;
constexpr GLenum GL_UNSIGNED_INT = 0x1405;
constexpr GLenum GL_UNSIGNED_SHORT = 0x1403;
constexpr GLenum GL_UNSIGNED_BYTE = 0x1401;
constexpr GLenum GL_FLOAT = 0x1406;
constexpr GLenum GL_FALSE = 0;
constexpr GLenum GL_TRUE = 1;
constexpr GLenum GL_ARRAY_BUFFER = 0x8892;
constexpr GLenum GL_ELEMENT_ARRAY_BUFFER = 0x8893;
constexpr GLenum GL_STATIC_DRAW = 0x88E4;
constexpr GLenum GL_DYNAMIC_DRAW = 0x88E8;
constexpr GLenum GL_VERTEX_SHADER = 0x8B31;
constexpr GLenum GL_GEOMETRY_SHADER = 0x8DD9;
constexpr GLenum GL_FRAGMENT_SHADER = 0x8B30;
constexpr GLenum GL_COMPILE_STATUS = 0x8B81;
constexpr GLenum GL_LINK_STATUS = 0x8B82;
constexpr GLenum GL_TEXTURE_2D = 0x0DE1;
// Core since GL 3.0 -- the Phase 3 tiled/chunked near-field colour tier
// (map_colormap_near) is one texture array, addressed by layer instead of
// needing per-tile draw calls or CPU-side visibility culling.
constexpr GLenum GL_TEXTURE_2D_ARRAY = 0x8C1A;
constexpr GLenum GL_TEXTURE0 = 0x84C0;
constexpr GLenum GL_TEXTURE1 = 0x84C1;
constexpr GLenum GL_TEXTURE2 = 0x84C2;
constexpr GLenum GL_TEXTURE3 = 0x84C3;
constexpr GLenum GL_TEXTURE4 = 0x84C4;
constexpr GLenum GL_TEXTURE5 = 0x84C5;
constexpr GLenum GL_TEXTURE6 = 0x84C6;
constexpr GLenum GL_TEXTURE7 = 0x84C7;
constexpr GLenum GL_TEXTURE8 = 0x84C8;
constexpr GLenum GL_TEXTURE9 = 0x84C9;
constexpr GLenum GL_TEXTURE10 = 0x84CA;
constexpr GLenum GL_TEXTURE11 = 0x84CB;
constexpr GLenum GL_TEXTURE12 = 0x84CC;
constexpr GLenum GL_TEXTURE13 = 0x84CD;
constexpr GLenum GL_TEXTURE14 = 0x84CE;
constexpr GLenum GL_TEXTURE15 = 0x84CF;
constexpr GLenum GL_TEXTURE16 = 0x84D0;
constexpr GLenum GL_TEXTURE17 = 0x84D1;
constexpr GLenum GL_TEXTURE18 = 0x84D2;
constexpr GLenum GL_TEXTURE19 = 0x84D3;
constexpr GLenum GL_TEXTURE20 = 0x84D4;
constexpr GLenum GL_TEXTURE21 = 0x84D5;
constexpr GLenum GL_TEXTURE22 = 0x84D6;
constexpr GLenum GL_TEXTURE23 = 0x84D7;
constexpr GLenum GL_TEXTURE24 = 0x84D8;
constexpr GLenum GL_TEXTURE25 = 0x84D9;
// GL_EXT_texture_filter_anisotropic. Not core GL 3.3, but supported nearly
// everywhere; see the Open() comment on why this is queried rather than
// assumed.
constexpr GLenum GL_TEXTURE_MAX_ANISOTROPY_EXT = 0x84FE;
constexpr GLenum GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT = 0x84FF;
constexpr GLenum GL_TEXTURE_MIN_FILTER = 0x2801;
constexpr GLenum GL_TEXTURE_MAG_FILTER = 0x2800;
constexpr GLenum GL_TEXTURE_WRAP_S = 0x2802;
constexpr GLenum GL_TEXTURE_WRAP_T = 0x2803;
constexpr GLenum GL_NEAREST = 0x2600;
constexpr GLenum GL_CLAMP_TO_EDGE = 0x812F;
constexpr GLenum GL_REPEAT = 0x2901;
constexpr GLenum GL_LINEAR_MIPMAP_LINEAR = 0x2703;
constexpr GLenum GL_R16UI = 0x8234;
constexpr GLenum GL_R8UI = 0x8232;
constexpr GLenum GL_RED_INTEGER = 0x8D94;
constexpr GLenum GL_RGB8 = 0x8051;
constexpr GLenum GL_RGB = 0x1907;
constexpr GLenum GL_RGBA8 = 0x8058;
constexpr GLenum GL_RGBA16 = 0x805B;
constexpr GLenum GL_RGBA = 0x1908;
constexpr GLenum GL_FRAMEBUFFER = 0x8D40;
constexpr GLenum GL_READ_FRAMEBUFFER = 0x8CA8;
constexpr GLenum GL_DRAW_FRAMEBUFFER = 0x8CA9;
constexpr GLenum GL_COLOR_ATTACHMENT0 = 0x8CE0;
constexpr GLenum GL_COLOR_ATTACHMENT1 = 0x8CE1;
constexpr GLenum GL_COLOR_ATTACHMENT2 = 0x8CE2;
constexpr GLenum GL_RG16 = 0x822C;
constexpr GLenum GL_RG = 0x8227;
constexpr GLenum GL_NONE = 0;
constexpr GLenum GL_DEPTH_ATTACHMENT = 0x8D00;
constexpr GLenum GL_RENDERBUFFER = 0x8D41;
constexpr GLenum GL_DEPTH_COMPONENT24 = 0x81A6;
constexpr GLenum GL_FRAMEBUFFER_COMPLETE = 0x8CD5;
constexpr GLenum GL_NEAREST_FILTER_BLIT = 0x2600;
constexpr GLenum GL_BLEND = 0x0BE2;
constexpr GLenum GL_BACK = 0x0405;
constexpr GLenum GL_SRC_ALPHA = 0x0302;
constexpr GLenum GL_ONE_MINUS_SRC_ALPHA = 0x0303;
constexpr GLenum GL_RED = 0x1903;
constexpr GLenum GL_R8 = 0x8229;
constexpr GLenum GL_LINEAR = 0x2601;
constexpr GLenum GL_UNPACK_ALIGNMENT = 0x0CF5;
constexpr GLenum GL_PIXEL_PACK_BUFFER = 0x88EB;
constexpr GLenum GL_PACK_ALIGNMENT = 0x0D05;
constexpr GLenum GL_STREAM_READ = 0x88E1;
constexpr GLenum GL_READ_ONLY = 0x88B8;


struct Api
{
    void (*Viewport)(GLint, GLint, GLsizei, GLsizei) = nullptr;
    void (*ClearColor)(GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
    void (*Clear)(GLbitfield) = nullptr;
    void (*Enable)(GLenum) = nullptr;
    void (*Disable)(GLenum) = nullptr;
    void (*DepthMask)(GLboolean) = nullptr;
    void (*GenVertexArrays)(GLsizei, GLuint*) = nullptr;
    void (*BindVertexArray)(GLuint) = nullptr;
    void (*DeleteVertexArrays)(GLsizei, const GLuint*) = nullptr;
    void (*GenBuffers)(GLsizei, GLuint*) = nullptr;
    void (*BindBuffer)(GLenum, GLuint) = nullptr;
    void (*BufferData)(GLenum, GLsizeiptr, const void*, GLenum) = nullptr;
    void (*BufferSubData)(GLenum, GLintptr, GLsizeiptr, const void*) = nullptr;
    void (*DeleteBuffers)(GLsizei, const GLuint*) = nullptr;
    void (*VertexAttribPointer)(
        GLuint, GLint, GLenum, GLboolean, GLsizei, const void*) = nullptr;
    void (*EnableVertexAttribArray)(GLuint) = nullptr;
    GLuint (*CreateShader)(GLenum) = nullptr;
    void (*ShaderSource)(
        GLuint, GLsizei, const GLchar* const*, const GLint*) = nullptr;
    void (*CompileShader)(GLuint) = nullptr;
    void (*GetShaderiv)(GLuint, GLenum, GLint*) = nullptr;
    void (*GetShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
    GLuint (*CreateProgram)() = nullptr;
    void (*AttachShader)(GLuint, GLuint) = nullptr;
    void (*LinkProgram)(GLuint) = nullptr;
    void (*GetProgramiv)(GLuint, GLenum, GLint*) = nullptr;
    void (*GetProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
    void (*UseProgram)(GLuint) = nullptr;
    void (*DeleteShader)(GLuint) = nullptr;
    void (*DeleteProgram)(GLuint) = nullptr;
    GLint (*GetUniformLocation)(GLuint, const GLchar*) = nullptr;
    void (*UniformMatrix4fv)(
        GLint, GLsizei, GLboolean, const GLfloat*) = nullptr;
    void (*Uniform1i)(GLint, GLint) = nullptr;
    void (*Uniform1f)(GLint, GLfloat) = nullptr;
    void (*Uniform2f)(GLint, GLfloat, GLfloat) = nullptr;
    void (*Uniform1ui)(GLint, GLuint) = nullptr;
    void (*Uniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat)
        = nullptr;
    void (*BlendFunc)(GLenum, GLenum) = nullptr;
    void (*PixelStorei)(GLenum, GLint) = nullptr;
    void (*DrawArrays)(GLenum, GLint, GLsizei) = nullptr;
    void* (*MapBuffer)(GLenum, GLenum) = nullptr;
    GLboolean (*UnmapBuffer)(GLenum) = nullptr;
    void (*GenTextures)(GLsizei, GLuint*) = nullptr;
    void (*BindTexture)(GLenum, GLuint) = nullptr;
    void (*TexImage2D)(
        GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum,
        const void*) = nullptr;
    // Core since GL 1.2 -- the one call GL_TEXTURE_2D_ARRAY needs that
    // GL_TEXTURE_2D does not: a depth argument (the layer count) alongside
    // width/height.
    void (*TexImage3D)(
        GLenum, GLint, GLint, GLsizei, GLsizei, GLsizei, GLint, GLenum,
        GLenum, const void*) = nullptr;
    void (*TexParameteri)(GLenum, GLenum, GLint) = nullptr;
    // Anisotropic filtering only -- GL_TEXTURE_MAX_ANISOTROPY_EXT takes a
    // float, so the int-only setter above cannot express it. Both entry
    // points are core (present since GL 1.1 / 1.0), unlike the anisotropy
    // enum itself, which is the actual (near-universal) extension.
    void (*TexParameterf)(GLenum, GLenum, GLfloat) = nullptr;
    void (*GetFloatv)(GLenum, GLfloat*) = nullptr;
    void (*GenerateMipmap)(GLenum) = nullptr;
    void (*ActiveTexture)(GLenum) = nullptr;
    void (*DeleteTextures)(GLsizei, const GLuint*) = nullptr;
    void (*DrawElements)(GLenum, GLsizei, GLenum, const void*) = nullptr;
    void (*GenFramebuffers)(GLsizei, GLuint*) = nullptr;
    void (*BindFramebuffer)(GLenum, GLuint) = nullptr;
    void (*FramebufferTexture2D)(
        GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
    void (*FramebufferRenderbuffer)(
        GLenum, GLenum, GLenum, GLuint) = nullptr;
    void (*DeleteFramebuffers)(GLsizei, const GLuint*) = nullptr;
    GLenum (*CheckFramebufferStatus)(GLenum) = nullptr;
    void (*GenRenderbuffers)(GLsizei, GLuint*) = nullptr;
    void (*BindRenderbuffer)(GLenum, GLuint) = nullptr;
    void (*RenderbufferStorage)(
        GLenum, GLenum, GLsizei, GLsizei) = nullptr;
    void (*DeleteRenderbuffers)(GLsizei, const GLuint*) = nullptr;
    void (*DrawBuffers)(GLsizei, const GLenum*) = nullptr;
    void (*ReadBuffer)(GLenum) = nullptr;
    void (*ReadPixels)(
        GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*) = nullptr;
    void (*BlitFramebuffer)(
        GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint,
        GLbitfield, GLenum) = nullptr;
    void (*ClearBufferuiv)(GLenum, GLint, const GLuint*) = nullptr;
};

struct MapRenderer::Impl
{
    struct MapLineStyle
    {
        float colour[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        float width = 0.0f;
        float fadeBegin = 0.0f;
        float fadeEnd = 0.0f;
        float outlineColour[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        float outlineWidth = 0.0f;
        float antiAlias = 0.35f;
        std::uint32_t textureColumn = 0;
        std::uint32_t textureRow = 0;
        float textureRepeat = 1.0f;
        float textureStrength = 0.0f;
    };

    struct MapLineDraw
    {
        GLint first = 0;
        GLsizei count = 0;
        MapLineKind kind = MapLineKind::ProvinceBoundary;
    };

    Api api;
    GLuint vao = 0;
    GLuint vertexBuffer = 0;
    GLuint textureBuffer = 0;
    GLuint indexBuffer = 0;
    GLuint program = 0;
    GLuint indexTexture = 0;
    GLuint surfaceIndexTexture = 0;
    GLuint boundaryLookupTexture = 0;
    GLuint paletteTexture = 0;
    GLuint provinceEnvironmentTexture = 0;
    GLint provinceEnvironmentUniform = -1;
    GLint hasProvinceEnvironmentUniform = -1;
    bool hasProvinceEnvironment = false;
    GLuint mapVisibilityTexture = 0;
    GLint mapVisibilityUniform = -1;
    GLint hasMapVisibilityUniform = -1;
    bool hasMapVisibility = false;
    GLuint framebuffer = 0;
    GLuint colourTarget = 0;
    GLuint idTarget = 0;
    GLuint mapPointTarget = 0;
    GLuint surfaceResolveFramebuffer = 0;
    GLuint surfaceResolveTarget = 0;
    GLuint provinceResolveTarget = 0;
    bool mapPointReadback = false;
    GLuint depthTarget = 0;
    GLint viewProjectionUniform = -1;
    GLint indexTextureUniform = -1;
    GLint surfaceIndexTextureUniform = -1;
    GLint boundaryLookupTextureUniform = -1;
    GLint boundaryAtlasUniform = -1;
    GLint boundaryAtlasGridUniform = -1;
    GLint boundaryAtlasRowsUniform = -1;
    GLint boundaryTextureStrengthUniform = -1;
    GLint boundaryVisibilityUniform = -1;
    GLint boundaryWidthsUniform = -1;
    GLint provinceBoundaryStyleUniform = -1;
    GLint regionBoundaryStyleUniform = -1;
    GLint countryBoundaryStyleUniform = -1;
    GLint hasBoundaryAtlasUniform = -1;
    GLint paletteUniform = -1;
    GLint indexSizeUniform = -1;
    GLint selectedUniform = -1;
    GLint paletteSideUniform = -1;
    GLint patternInfoUniform = -1;
    GLfloat patternInfo[4] = {};
    GLint mapOffsetUniform = -1;
    GLint polarFillUniform = -1;
    GLint polarPadUniform = -1;
    GLuint terrainTexture = 0;
    GLuint terrainPaletteTexture = 0;
    GLuint surfaceKindTexture = 0;
    GLuint landCoverageTexture = 0;
    GLuint detailTexture = 0;
    GLuint detailAlphaTexture = 0;
    GLuint colormapTexture = 0;
    GLuint colormapCloseTexture = 0;
    GLuint colormapWaterTexture = 0;
    GLint colormapTextureUniform = -1;
    GLint colormapCloseTextureUniform = -1;
    GLint colormapWaterTextureUniform = -1;
    GLint hasColormapUniform = -1;
    GLint hasColormapCloseUniform = -1;
    GLint hasColormapWaterUniform = -1;
    bool hasColormapClose = false;
    GLuint colormapNearTexture = 0;
    GLint colormapNearTextureUniform = -1;
    GLint hasColormapNearUniform = -1;
    GLint colormapNearColumnsUniform = -1;
    GLint colormapNearRowsUniform = -1;
    GLint colormapNearTileSizeUniform = -1;
    GLint colormapNearNativeWidthUniform = -1;
    GLint colormapNearNativeHeightUniform = -1;
    bool hasColormapNear = false;
    float colormapNearColumns = 0.0f;
    float colormapNearRows = 0.0f;
    float colormapNearTileSize = 0.0f;
    float colormapNearNativeWidth = 0.0f;
    float colormapNearNativeHeight = 0.0f;
    GLuint politicalReliefTexture = 0;
    GLint politicalReliefTextureUniform = -1;
    GLint hasPoliticalReliefUniform = -1;
    bool hasPoliticalRelief = false;
    GLint waterCategoryUniform = -1;
    bool hasColormap = false;
    bool hasColormapWater = false;
    std::uint32_t waterCategory = 0xFFFFFFFFu;
    std::vector<std::uint16_t> provinceIndices;
    std::vector<std::uint8_t> terrainCategories;
    std::vector<std::uint8_t> inlandWaterValues;
    std::vector<std::uint8_t> riverWidthValues;
    MapBoundaryTopology boundaryTopology;
    MapBoundaryLookupRaster boundaryLookup;
    bool provinceLinesBuilt = false;
    GLuint oceanTexture = 0;
    GLint oceanTextureUniform = -1;
    GLint hasOceanUniform = -1;
    bool hasOcean = false;
    GLuint waterBlurTexture = 0;
    GLint waterBlurTextureUniform = -1;
    GLint hasWaterBlurUniform = -1;
    bool hasWaterBlur = false;
    GLuint baseTexture = 0;
    GLint baseTextureUniform = -1;
    GLint hasBaseUniform = -1;
    bool hasBase = false;
    GLuint grainNoiseTexture = 0;
    GLint grainNoiseTextureUniform = -1;
    GLint hasGrainNoiseUniform = -1;
    bool hasGrainNoise = false;
    GLuint seaNormalTexture = 0;
    GLint seaNormalTextureUniform = -1;
    GLint hasSeaNormalUniform = -1;
    bool hasSeaNormal = false;
    GLuint shimmerNoiseTexture = 0;
    GLint shimmerNoiseTextureUniform = -1;
    GLint hasShimmerNoiseUniform = -1;
    bool hasShimmerNoise = false;
    GLuint overlayTileTexture = 0;
    GLint overlayTileTextureUniform = -1;
    GLint hasOverlayTileUniform = -1;
    bool hasOverlayTile = false;
    GLint cameraDistanceUniform = -1;
    GLint presentationTimeUniform = -1;
    GLint bendUniform = -1;
    GLint terrainTextureUniform = -1;
    GLint terrainPaletteUniform = -1;
    GLint terrainMixUniform = -1;
    GLint hasTerrainUniform = -1;
    GLuint terrainRawTexture = 0;
    GLint terrainRawTextureUniform = -1;
    GLint hasTerrainRawUniform = -1;
    bool hasTerrainRaw = false;
    GLint detailTextureUniform = -1;
    GLint detailAlphaUniform = -1;
    GLint hasDetailUniform = -1;
    GLint detailCellsUniform = -1;
    GLint surfaceKindTextureUniform = -1;
    GLint surfaceResolveTextureUniform = -1;
    GLint provinceResolveTextureUniform = -1;
    GLint surfaceResolveViewportUniform = -1;
    GLint useSurfaceResolveUniform = -1;
    GLint waterColourUniform = -1;
    GLint hasWaterUniform = -1;
    bool hasTerrain = false;
    bool hasDetail = false;
    std::int32_t detailCells = 0;
    bool hasWater = false;
    float terrainMix = 0.0f;
    float waterColour[4] = {0.20f, 0.40f, 0.68f, 0.85f};
    // How far past the raster the grid runs at each end, in v. Recomputed with
    // the grid, because it depends on the bend.
    double polarPad = 0.0;
    // Declared by the Package, not chosen here. What colour "there is no map
    // here" should be is a content decision; a renderer that picked one would
    // be a renderer with an opinion about the world it draws.
    float polarFill[4] = {0.86f, 0.90f, 0.94f, 1.0f};
    // Side of the square palette texture, in texels. Chosen at Open from the
    // province count rather than fixed, so the map's size decides it and the
    // renderer imposes no ceiling of its own.
    std::uint32_t paletteSide = 0;
    GLuint overlayProgram = 0;
    GLuint mapLineProgram = 0;
    GLuint mapLineVao = 0;
    GLuint mapLineBuffer = 0;
    GLuint mapLineTexture = 0;
    GLuint riverTexture = 0;
    bool hasRiverTexture = false;
    GLuint riverMovementTexture = 0;
    bool hasRiverMovementTexture = false;
    // The river's own plain vertex+fragment pipeline (no geometry shader,
    // no per-frame join) -- see kRiverVertexShader's own header comment.
    GLuint riverProgram = 0;
    GLuint riverVao = 0;
    GLuint riverBuffer = 0;
    GLint riverViewProjectionUniform = -1;
    GLint riverOffsetUniform = -1;
    // Set once per STRIP (per DrawArrays call), not once per frame like
    // every other river uniform here -- see kRiverVertexShader's own
    // uMapCycle comment for why a whole river needs one shared wrap shift
    // that a per-vertex computation cannot safely provide.
    GLint riverCycleUniform = -1;
    GLint riverBendUniform = -1;
    GLint riverAspectUniform = -1;
    GLint riverRasterSizeUniform = -1;
    GLint riverWidthRasterPixelsUniform = -1;
    GLint riverTextureUniform = -1;
    GLint riverMovementTextureUniform = -1;
    GLint riverColormapWaterUniform = -1;
    GLint riverColorModUniform = -1;
    GLint riverPresentationTimeUniform = -1;
    GLint riverFlowSpeedUniform = -1;
    // Shared between RebuildInlandWater (which bakes this into the ribbon
    // mesh's own smoothing physics -- see BuildRiverRibbonMesh) and Draw
    // (which still needs the same number for the per-vertex width offset
    // multiply). A single field so the two can never drift apart.
    float riverWidthRasterPixels = 4.0f;
    GLuint overlayVao = 0;
    GLuint overlayBuffer = 0;
    GLuint atlasTexture = 0;
    GLint overlayViewportUniform = -1;
    GLint overlayAtlasUniform = -1;
    GLint overlayAtlasSizeUniform = -1;
    GLint mapLineViewProjectionUniform = -1;
    GLint mapLineViewportUniform = -1;
    GLint mapLineRasterSizeUniform = -1;
    GLint mapLineOffsetUniform = -1;
    GLint mapLineBendUniform = -1;
    GLint mapLineAspectUniform = -1;
    GLint mapLineColourUniform = -1;
    GLint mapLineWidthUniform = -1;
    GLint mapLineVisibleMapPointUniform = -1;
    GLint mapLineTextureUniform = -1;
    GLint mapLineTextureStepUniform = -1;
    GLint mapLineTextureInsetUniform = -1;
    GLint mapLineTextureSpanUniform = -1;
    GLint mapLineTextureColourAlphaUniform = -1;
    GLint mapLineTextureCellUniform = -1;
    GLint mapLineTextureRepeatUniform = -1;
    GLint mapLineTextureStrengthUniform = -1;
    GLint mapLineAntialiasUniform = -1;
    bool hasMapLineTexture = false;
    GLuint surfaceResolveProgram = 0;
    GLint surfaceResolveViewProjectionUniform = -1;
    GLint surfaceResolveIndexTextureUniform = -1;
    GLint surfaceResolveKindTextureUniform = -1;
    GLint surfaceResolveLandCoverageTextureUniform = -1;
    GLint surfaceResolveHasLandCoverageUniform = -1;
    GLint surfaceResolveSizeUniform = -1;
    GLint surfaceResolveOffsetUniform = -1;
    GLint surfaceResolvePolarPadUniform = -1;
    GLuint coastlineResolveProgram = 0;
    GLuint coastlineResolveVao = 0;
    GLuint coastlineResolveBuffer = 0;
    GLint coastlineResolveViewProjectionUniform = -1;
    GLint coastlineResolveRasterSizeUniform = -1;
    GLint coastlineResolveOffsetUniform = -1;
    GLint coastlineResolveBendUniform = -1;
    GLint coastlineResolveAspectUniform = -1;
    GLint coastlineResolveWidthUniform = -1;
    bool hasLandCoverage = false;
    GLuint provinceResolveProgram = 0;
    GLuint provinceResolveVao = 0;
    GLuint provinceResolveBuffer = 0;
    GLint provinceResolveViewProjectionUniform = -1;
    GLint provinceResolveRasterSizeUniform = -1;
    GLint provinceResolveOffsetUniform = -1;
    GLint provinceResolveBendUniform = -1;
    GLint provinceResolveAspectUniform = -1;
    GLint provinceResolveWidthUniform = -1;
    std::uint32_t mapLineTextureColumns = 1;
    std::uint32_t mapLineTextureRows = 1;
    std::array<float, 2> mapLineTextureStep = {1.0f, 1.0f};
    std::array<float, 2> mapLineTextureInset = {0.0f, 0.0f};
    std::array<float, 2> mapLineTextureSpan = {1.0f, 1.0f};
    float mapLineTextureColourAlpha = 0.0f;
    std::array<MapLineStyle, 4> mapLineStyles = {{
        {{0.03f, 0.035f, 0.04f, 0.76f}, 0.56f, 1.10f, 1.80f,
         {0.0f, 0.0f, 0.0f, 0.0f}, 0.0f, 0.20f},
        {{0.01f, 0.012f, 0.015f, 0.86f}, 1.12f, 1.15f, 2.00f,
         {0.0f, 0.0f, 0.0f, 0.0f}, 0.0f, 0.24f},
        {{0.68f, 0.055f, 0.045f, 0.92f}, 0.84f, 1.15f, 2.10f,
         {0.0f, 0.0f, 0.0f, 0.0f}, 0.0f, 0.28f},
        // River's own entry here is otherwise vestigial: rivers no longer
        // draw through this adjacency pipeline at all (see riverProgram /
        // BuildRiverRibbonMesh), so this colour/width/outline is never
        // read. Kept only so SetMapLineStyle/SetMapLineOutlineStyle stay
        // harmless no-ops for MapLineKind::River rather than an
        // out-of-range array access.
        {{0.64f, 0.78f, 0.90f, 0.96f}, 5.5f, 0.70f, 1.35f,
         {0.0f, 0.0f, 0.0f, 0.0f}, 0.0f, 0.90f}
    }};
    GLsizei coastlineVertexCount = 0;
    GLsizei provinceCoverageVertexCount = 0;
    RiverRibbonMesh riverRibbon;
    std::vector<std::uint16_t> regionBoundaryGroups;
    std::vector<std::uint16_t> countryBoundaryGroups;
    std::vector<MapLineDraw> mapLineDraws;
    std::uint32_t atlasWidth = 0;
    std::uint32_t atlasHeight = 0;
    std::uint16_t selected = 0;
    std::vector<float> overlayVertices;
    // Two pixel pack buffers used in turn: a request is issued into one while
    // the other, filled at least a frame ago, is mapped and read. One buffer
    // would be no better than a synchronous read, because mapping it would
    // wait for the transfer that was just issued into it.
    GLuint pickBuffers[2] = {0, 0};
    std::uint32_t pickCursor = 0;
    bool pickPending[2] = {false, false};
    std::uint16_t lastPick = 0;
    const MapEntityIndex* entities = nullptr;
    GLsizei elementCount = 0;
    std::uint32_t columns = 0;
    std::uint32_t rows = 0;
    std::uint32_t windowWidth = 0;
    std::uint32_t windowHeight = 0;
    std::uint32_t rasterWidth = 0;
    std::uint32_t rasterHeight = 0;
    double uploadedBend = -1.0;
    // 0 = unsupported/unqueried, meaning "do not set this parameter" to
    // every call site that reads it. Otherwise the driver's own maximum,
    // capped at 8x -- see the Open() comment.
    GLfloat maxAnisotropy = 0.0f;
    std::vector<float> positions;

    // The overview inset: one textured quad at the flat (bend 0) map
    // rectangle, plus its world bounds for the orthographic matrix. Built on
    // the first DrawInset because the projection arrives with the call.
    GLuint insetVao = 0;
    GLuint insetVertexBuffer = 0;
    GLuint insetTexBuffer = 0;
    // The flat map's vertical world extent, kept only to size the box that
    // marks where the main view is looking.
    double insetMinY = 0.0;
    double insetMaxY = 0.0;

    static std::size_t LineStyleIndex(MapLineKind kind) noexcept
    {
        switch (kind)
        {
        case MapLineKind::ProvinceBoundary:
            return 0u;
        case MapLineKind::RegionBoundary:
            return 1u;
        case MapLineKind::CountryBoundary:
            return 2u;
        case MapLineKind::River:
            return 3u;
        }
        return 0u;
    }

    void UploadMapLines();
    void UploadBoundaryTopology();
    void UploadBoundaryLookup();
    void UploadCoastlineRibbon();
    void UploadProvinceCoverageRibbon();
    void UploadRiverRibbon();
    void EnsureProvinceLines();
    void RebuildBoundaryTopology();
    void RebuildBoundaryHierarchy();
    void RebuildInlandWater();
};

}
