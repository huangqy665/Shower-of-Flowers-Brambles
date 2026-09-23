#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

struct IndexedMapData
{
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint16_t> itemIds;
};

struct IndexedMapColor
{
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 0;
};

// Named apart from the interpreter's IndexedMapColorStop on purpose.
//
// Both describe a stop in an indexed-map colour ramp, and they are NOT the same
// type: the interpreter's holds a GuiRgbaColor -- floats, exactly as the
// document declared them -- while this one holds the rasteriser's working form,
// four bytes already resolved. They used to share the name harmlessly because
// they sat in different namespaces that no translation unit pulled together.
// The GUI interpreter moving into Dillen made the model's namespace reachable
// unqualified here (see model_compat/gui_model_compat.hpp), and the d3d9
// indexed-map widget includes both headers, so the shared name became an
// ambiguity at a line that has nothing to do with either. Renamed rather than
// qualified because qualification cannot separate them: a using-directive makes
// the interpreter's name appear in the global namespace too, so `::` is
// ambiguous as well.
struct IndexedMapRampStop
{
    float minimum = 0.0f;
    IndexedMapColor color;
};

using IndexedMapColorRamp = std::vector<IndexedMapRampStop>;

struct RgbaPixel
{
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t a = 0;
};

struct IndexedMapSpan
{
    size_t offset = 0;
    size_t length = 0;
};

struct IndexedMapBounds
{
    uint32_t minX = 0;
    uint32_t minY = 0;
    uint32_t maxX = 0;
    uint32_t maxY = 0;
    bool valid = false;
};

struct IndexedMapAnchor
{
    float x = 0.0f;
    float y = 0.0f;
    bool valid = false;
};

struct IndexedMapPixelIndex
{
    std::vector<std::vector<IndexedMapSpan>> spansByItem;
    std::vector<IndexedMapBounds> boundsByItem;
    std::vector<IndexedMapAnchor> anchorsByItem;
};

bool LoadIndexedMapData(
    const std::filesystem::path& path,
    IndexedMapData& output
);

IndexedMapColor ResolveIndexedMapColor(
    float value,
    const IndexedMapColorRamp& colorRamp
);

void BuildIndexedMapOverlay(
    const IndexedMapData& map,
    const std::vector<float>& values,
    const IndexedMapColorRamp& colorRamp,
    std::vector<RgbaPixel>& output
);

bool BuildIndexedMapPixelIndex(
    const IndexedMapData& map,
    IndexedMapPixelIndex& output
);

bool UpdateChangedIndexedMapOverlay(
    const IndexedMapPixelIndex& pixelIndex,
    const std::vector<float>& previousValues,
    const std::vector<float>& currentValues,
    const IndexedMapColorRamp& colorRamp,
    std::vector<RgbaPixel>& output,
    std::vector<uint16_t>* changedItemIds = nullptr
);

bool UpdateIndexedMapHighlight(
    const IndexedMapPixelIndex& pixelIndex,
    uint16_t previousItemId,
    uint16_t currentItemId,
    const IndexedMapColor& highlightColor,
    std::vector<RgbaPixel>& output
);

void BuildIndexedMapBoundaryOverlay(
    const IndexedMapData& map,
    const IndexedMapColor& boundaryColor,
    int boundaryWidth,
    std::vector<RgbaPixel>& output
);
