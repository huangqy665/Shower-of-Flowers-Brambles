#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace dillen::presentation {

struct MapLinePoint
{
    float u = 0.0f;
    float v = 0.0f;
};

struct MapLineSegment
{
    MapLinePoint first;
    MapLinePoint second;
    MapLinePoint previous;
    MapLinePoint next;
    // Cumulative distance along this segment's own traced path, in the
    // source raster's own pixel units, from that path's start (0 at the
    // first point of each disconnected contour/branch -- a river fork
    // restarts, it does not carry a value over from a different branch).
    // Not screen space and not affected by simplification/smoothing: two
    // consecutive segments' facing values are always continuous
    // (secondDistance of one equals firstDistance of the next), which is
    // the whole reason this exists -- a renderer texturing along the
    // whole path needs a coordinate that does not reset at every short
    // segment, the way deriving one from screen-space length alone would.
    float firstDistance = 0.0f;
    float secondDistance = 0.0f;
    // Stable semantic adjacency key assigned while the source edge path is
    // traced. Canonical topology uses the low/high 16-bit halves for the two
    // adjacent land provinces, allowing every hierarchy to filter the same
    // already-smoothed segment instead of tracing it again.
    std::uint32_t group = 0u;
};

struct MapLineMesh
{
    std::vector<MapLineSegment> segments;

    bool Empty() const noexcept { return segments.empty(); }
};

// One vertex of a CPU-authored boundary ribbon. The CPU has already resolved
// path continuity, joins and end caps; the vertex shader only scales the
// prepared offset by the requested source-raster width and projects it. This
// is deliberately the same division of labour as the river ribbon path: no
// geometry shader reconstructs topology from isolated line segments.
struct MapLineRibbonVertex
{
    float u = 0.0f;
    float v = 0.0f;
    float normalU = 0.0f;
    float normalV = 0.0f;
    float tangentU = 0.0f;
    float tangentV = 0.0f;
    float side = 0.0f;
    float cap = 0.0f;
    float distance = 0.0f;
    float wrapAnchorU = 0.0f;
};

struct MapLineRibbonMesh
{
    // Independent segments are emitted as triangles, so every boundary kind
    // remains one draw call even when the traced graph has many branches.
    std::vector<MapLineRibbonVertex> vertices;

    bool Empty() const noexcept { return vertices.empty(); }
};

// A coastline ribbon is not a visible line. It is the CPU-authored geometric
// boundary between the two surfaces, matching HOI3's separate beach mesh: the
// rail values identify the land-facing side, while the resolve shader turns
// the geometric threshold into screen-pixel coverage. The real land province
// and water kind remain categorical and are never filtered.
struct MapCoastlineRibbonVertex
{
    float u = 0.0f;
    float v = 0.0f;
    float normalU = 0.0f;
    float normalV = 0.0f;
    float tangentU = 0.0f;
    float tangentV = 0.0f;
    float side = 0.0f;
    float cap = 0.0f;
    float landCoverage = 0.0f;
    float landProvince = 0.0f;
    float waterKind = 0.0f;
    float wrapAnchorU = 0.0f;
};

struct MapCoastlineRibbonMesh
{
    std::vector<MapCoastlineRibbonVertex> vertices;

    bool Empty() const noexcept { return vertices.empty(); }
};

struct MapProvinceCoverageRibbonVertex
{
    float u = 0.0f;
    float v = 0.0f;
    float normalU = 0.0f;
    float normalV = 0.0f;
    float tangentU = 0.0f;
    float tangentV = 0.0f;
    float side = 0.0f;
    float cap = 0.0f;
    float firstProvince = 0.0f;
    float secondProvince = 0.0f;
    float blend = 0.0f;
    float wrapAnchorU = 0.0f;
};

struct MapProvinceCoverageRibbonMesh
{
    std::vector<MapProvinceCoverageRibbonVertex> vertices;

    bool Empty() const noexcept { return vertices.empty(); }
};

enum class MapSurfaceKind : std::uint8_t
{
    Land = 0u,
    OpenWater = 1u,
    InlandWater = 2u
};

struct MapBoundaryEdge
{
    std::uint32_t firstX = 0u;
    std::uint32_t firstY = 0u;
    std::uint32_t secondX = 0u;
    std::uint32_t secondY = 0u;
    std::uint16_t firstProvince = 0u;
    std::uint16_t secondProvince = 0u;
    MapSurfaceKind firstSurface = MapSurfaceKind::Land;
    MapSurfaceKind secondSurface = MapSurfaceKind::Land;
};

// The one geometric fact source for a categorical map. Identity remains in
// the original MapIndexRaster; this object derives the presentation surface
// once and owns every edge on that surface. Fill coverage and every boundary
// hierarchy must consume these fields instead of reinterpreting the source
// rasters independently.
struct MapBoundaryTopology
{
    std::uint32_t width = 0u;
    std::uint32_t height = 0u;
    std::vector<std::uint16_t> surfaceProvinceIndices;
    std::vector<std::uint8_t> surfaceKinds;
    std::vector<MapBoundaryEdge> edges;
    MapLineMesh landBoundaryLines;
    MapLineMesh coastlineLines;

    bool Empty() const noexcept
    {
        return width == 0u || height == 0u
            || surfaceProvinceIndices.empty();
    }
};

// CPU mirror of HOI3's four-side BorderDirection classification. The visible
// tiers and presentation ownership are projected from landBoundaryLines; this
// packed raster remains the exact per-source-pixel hierarchy description used
// where topology-aware material effects need it.
//
// Bits 0..3 are Province, 4..7 Region and 8..11 Country. Within each nibble:
// bit 0 = right, bit 1 = left, bit 2 = top, bit 3 = bottom. Coast and lake
// edges are absent from every nibble; they belong to coastline coverage.
struct MapBoundaryLookupRaster
{
    std::uint32_t width = 0u;
    std::uint32_t height = 0u;
    std::vector<std::uint16_t> packedMasks;

    bool Empty() const noexcept
    {
        return width == 0u || height == 0u || packedMasks.empty();
    }
};

struct MapBoundaryBuildCounts
{
    std::uint64_t topology = 0u;
    std::uint64_t lookup = 0u;
    std::uint64_t coastlineCoverage = 0u;
    std::uint64_t provinceCoverage = 0u;
};

MapBoundaryBuildCounts GetThreadMapBoundaryBuildCounts() noexcept;

MapBoundaryTopology BuildMapBoundaryTopology(
    const std::vector<std::uint16_t>& provinceIndices,
    const std::vector<std::uint8_t>& terrainCategories,
    const std::vector<std::uint8_t>& inlandWaterValues,
    std::uint32_t width,
    std::uint32_t height,
    std::uint32_t waterCategory
);

MapBoundaryLookupRaster BuildMapBoundaryLookupRaster(
    const MapBoundaryTopology& topology,
    const std::vector<std::uint16_t>& regionGroupsByProvinceIndex,
    const std::vector<std::uint16_t>& countryGroupsByProvinceIndex
);

// These projections select from the canonical, already-smoothed lines stored
// by the topology. They never independently discover, simplify or smooth
// geometry, so coincident Province/Region/Country boundaries are identical.
MapLineMesh BuildProvinceBoundaryMesh(const MapBoundaryTopology& topology);
MapLineMesh BuildGroupedBoundaryMesh(
    const MapBoundaryTopology& topology,
    const std::vector<std::uint16_t>& groupsByProvinceIndex
);
MapLineMesh ExcludeGroupedBoundaryMesh(
    const MapLineMesh& boundaries,
    const std::vector<std::uint16_t>& groupsByProvinceIndex
);
MapLineMesh ExcludeGroupedBoundaryMesh(
    MapLineMesh&& boundaries,
    const std::vector<std::uint16_t>& groupsByProvinceIndex
);
MapLineMesh BuildCoastlineBoundaryMesh(const MapBoundaryTopology& topology);

MapLineMesh BuildCategoricalBoundaryMesh(
    const std::vector<std::uint16_t>& values,
    std::uint32_t width,
    std::uint32_t height,
    float simplificationPixels = 0.75f,
    bool includeZeroBoundary = true,
    std::uint32_t smoothingIterations = 1u
);

MapLineMesh BuildMaskBoundaryMesh(
    const std::vector<std::uint8_t>& values,
    std::uint32_t width,
    std::uint32_t height,
    float simplificationPixels = 0.75f
);

MapLineMesh BuildThinFeatureMesh(
    const std::vector<std::uint8_t>& values,
    std::uint32_t width,
    std::uint32_t height,
    float simplificationPixels = 0.5f
);

inline constexpr std::size_t kMapLineRibbonBatchSegments = 4096u;

void AppendMapLineRibbonMesh(
    const MapLineMesh& centreLines,
    std::uint32_t width,
    std::uint32_t height,
    std::size_t firstSegment,
    std::size_t segmentCount,
    MapLineRibbonMesh& mesh,
    bool endCaps = true
);

MapLineRibbonMesh BuildMapLineRibbonMesh(
    const MapLineMesh& centreLines,
    std::uint32_t width,
    std::uint32_t height,
    bool endCaps = true
);

using MapCoastlineRibbonBatchConsumer = std::function<void(
    std::size_t, std::size_t, const MapCoastlineRibbonMesh&)>;
using MapProvinceCoverageRibbonBatchConsumer = std::function<void(
    std::size_t, std::size_t, const MapProvinceCoverageRibbonMesh&)>;

void BuildCoastlineCoverageRibbonBatches(
    const MapBoundaryTopology& topology,
    std::size_t segmentBatchSize,
    const MapCoastlineRibbonBatchConsumer& consume
);

void BuildProvinceCoverageRibbonBatches(
    const MapBoundaryTopology& topology,
    std::size_t segmentBatchSize,
    const MapProvinceCoverageRibbonBatchConsumer& consume
);

MapCoastlineRibbonMesh BuildCoastlineCoverageRibbonMesh(
    const MapBoundaryTopology& topology
);

MapProvinceCoverageRibbonMesh BuildProvinceCoverageRibbonMesh(
    const MapBoundaryTopology& topology
);

// A ready-to-offset river vertex. The CPU emits HOI3's three cross-sections
// per source segment and its two texture coordinate sets; the vertex shader
// only expands the two rails by the stored normal and width.
struct RiverRibbonVertex
{
    float u = 0.0f;
    float v = 0.0f;
    // Unit normal in source-raster pixel space.
    float normalU = 0.0f;
    float normalV = 0.0f;
    float side = 0.0f;
    float baseV = 0.0f;
    float flowV = 0.0f;
    float width = 40.0f;
};

struct RiverRibbonMesh
{
    // One flat buffer; `strips` marks where each disconnected traced path
    // (source to mouth, or any other run TraceEdgesRaw's walk produced)
    // starts and how many vertices it holds. A river network is many
    // separate branches, not one continuous path, and a GL_TRIANGLE_STRIP
    // cannot jump between them without a degenerate triangle -- one draw
    // call per strip is simpler, and this mesh is rebuilt only when the
    // river raster itself changes, not every frame.
    struct Strip
    {
        std::uint32_t first = 0;
        std::uint32_t count = 0;
    };
    std::vector<RiverRibbonVertex> vertices;
    std::vector<Strip> strips;

    bool Empty() const noexcept { return vertices.empty(); }
};

// Builds the river strip layout recovered from HOI3's D3D9 vertex buffers.
// Dillen additionally applies bounded centreline relaxation to ordinary
// degree-two nodes and curvature-adaptive Hermite sampling. Sources,
// confluences and mouths remain fixed, and the original body/movement UV
// progression and per-node width remain unchanged.
RiverRibbonMesh BuildRiverRibbonMesh(
    const std::vector<std::uint8_t>& values,
    std::uint32_t width,
    std::uint32_t height,
    float widthRasterPixels
);

}
