#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "map_line_mesh.hpp"

namespace {

int failures = 0;

void Check(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << "map line mesh: " << message << '\n';
        ++failures;
    }
}

std::array<float, 10> SegmentFields(const dillen::presentation::MapLineSegment& segment)
{
    return {segment.first.u, segment.first.v, segment.second.u, segment.second.v,
        segment.previous.u, segment.previous.v, segment.next.u, segment.next.v,
        segment.firstDistance, segment.secondDistance};
}

std::array<float, 9> RibbonFields(const dillen::presentation::MapLineRibbonVertex& vertex)
{
    return {vertex.u, vertex.v, vertex.normalU, vertex.normalV,
        vertex.tangentU, vertex.tangentV, vertex.side, vertex.cap, vertex.distance};
}

std::array<float, 11> CoverageFields(const dillen::presentation::MapCoastlineRibbonVertex& vertex)
{
    return {vertex.u, vertex.v, vertex.normalU, vertex.normalV,
        vertex.tangentU, vertex.tangentV, vertex.side, vertex.cap,
        vertex.landCoverage, vertex.landProvince, vertex.waterKind};
}

std::array<float, 11> CoverageFields(const dillen::presentation::MapProvinceCoverageRibbonVertex& vertex)
{
    return {vertex.u, vertex.v, vertex.normalU, vertex.normalV,
        vertex.tangentU, vertex.tangentV, vertex.side, vertex.cap,
        vertex.firstProvince, vertex.secondProvince, vertex.blend};
}

template <typename Mesh>
bool SameCoverage(const Mesh& first, const Mesh& second)
{
    if (first.vertices.size() != second.vertices.size()) return false;
    for (std::size_t index = 0u; index < first.vertices.size(); ++index)
        if (CoverageFields(first.vertices[index]) != CoverageFields(second.vertices[index])) return false;
    return true;
}

bool BoundedCoverageReference(const dillen::presentation::MapBoundaryTopology& topology)
{
    const bool bounded = topology.width <= 64u && topology.height <= 64u
        && topology.landBoundaryLines.segments.size() <= 32768u
        && topology.coastlineLines.segments.size() <= 32768u;
    Check(bounded, "legacy coverage reference is restricted to finite fixtures");
    return bounded;
}

std::size_t LegacySurfaceOffset(const dillen::presentation::MapBoundaryTopology& topology,
    double horizontal, double vertical)
{
    const std::int64_t width = static_cast<std::int64_t>(topology.width);
    std::int64_t pixelX = static_cast<std::int64_t>(std::floor(horizontal));
    pixelX = ((pixelX % width) + width) % width;
    const std::int64_t pixelY = std::clamp<std::int64_t>(
        static_cast<std::int64_t>(std::floor(vertical)), 0,
        static_cast<std::int64_t>(topology.height) - 1);
    return static_cast<std::size_t>(pixelY) * topology.width + static_cast<std::size_t>(pixelX);
}

dillen::presentation::MapCoastlineRibbonMesh LegacyCoastlineCoverage(
    const dillen::presentation::MapBoundaryTopology& topology)
{
    using namespace dillen::presentation;
    if (topology.Empty() || !BoundedCoverageReference(topology)) return {};
    const MapLineMesh centreLines = BuildCoastlineBoundaryMesh(topology);
    const MapLineRibbonMesh ribbon = BuildMapLineRibbonMesh(
        centreLines, topology.width, topology.height);
    if (ribbon.Empty()) return {};
    struct SurfaceSample
    {
        MapSurfaceKind kind = MapSurfaceKind::Land;
        std::uint16_t province = 0u;
    };
    const auto sample = [&](double horizontal, double vertical)
    {
        const auto offset = LegacySurfaceOffset(topology, horizontal, vertical);
        return SurfaceSample{static_cast<MapSurfaceKind>(topology.surfaceKinds[offset]),
            topology.surfaceProvinceIndices[offset]};
    };
    MapCoastlineRibbonMesh result;
    result.vertices.reserve(ribbon.vertices.size());
    std::size_t ribbonAt = 0u;
    for (const MapLineSegment& segment : centreLines.segments)
    {
        if (ribbonAt + 6u > ribbon.vertices.size()) break;
        double firstX = static_cast<double>(segment.first.u) * topology.width;
        const double firstY = static_cast<double>(segment.first.v) * topology.height;
        double secondX = static_cast<double>(segment.second.u) * topology.width;
        const double secondY = static_cast<double>(segment.second.v) * topology.height;
        const double period = static_cast<double>(topology.width);
        secondX += std::round((firstX - secondX) / period) * period;
        const double deltaX = secondX - firstX;
        const double deltaY = secondY - firstY;
        const double length = std::sqrt(deltaX * deltaX + deltaY * deltaY);
        if (length <= 1e-8)
        {
            ribbonAt += 6u;
            continue;
        }
        const double normalX = -deltaY / length;
        const double normalY = deltaX / length;
        const double middleX = (firstX + secondX) * 0.5;
        const double middleY = (firstY + secondY) * 0.5;
        bool landOnPositive = false;
        bool resolved = false;
        SurfaceSample land;
        SurfaceSample water;
        constexpr double distances[] = {0.75, 1.25, 2.0, 3.0, 4.0};
        constexpr double along[] = {0.5, 0.25, 0.75};
        for (const double pathPosition : along)
        {
            const double centreX = firstX + deltaX * pathPosition;
            const double centreY = firstY + deltaY * pathPosition;
            for (const double distance : distances)
            {
                const auto positive = sample(centreX + normalX * distance, centreY + normalY * distance);
                const auto negative = sample(centreX - normalX * distance, centreY - normalY * distance);
                const bool positiveLand = positive.kind == MapSurfaceKind::Land;
                const bool negativeLand = negative.kind == MapSurfaceKind::Land;
                if (positiveLand == negativeLand) continue;
                landOnPositive = positiveLand;
                land = positiveLand ? positive : negative;
                water = positiveLand ? negative : positive;
                resolved = true;
                break;
            }
            if (resolved) break;
        }
        if (!resolved)
        {
            const auto positive = sample(middleX + normalX, middleY + normalY);
            const auto negative = sample(middleX - normalX, middleY - normalY);
            landOnPositive = positive.kind == MapSurfaceKind::Land;
            land = landOnPositive ? positive : negative;
            water = landOnPositive ? negative : positive;
        }
        for (std::size_t local = 0u; local < 6u; ++local)
        {
            const auto& source = ribbon.vertices[ribbonAt++];
            result.vertices.push_back({source.u, source.v, source.normalU, source.normalV,
                source.tangentU, source.tangentV, source.side, source.cap,
                landOnPositive ? source.side : 1.0f - source.side,
                static_cast<float>(land.province), static_cast<float>(water.kind)});
        }
    }
    return result;
}

dillen::presentation::MapProvinceCoverageRibbonMesh LegacyProvinceCoverage(
    const dillen::presentation::MapBoundaryTopology& topology)
{
    using namespace dillen::presentation;
    if (topology.Empty() || !BoundedCoverageReference(topology)) return {};
    const auto& centreLines = topology.landBoundaryLines;
    const auto ribbon = BuildMapLineRibbonMesh(centreLines, topology.width, topology.height, false);
    if (ribbon.Empty()) return {};
    const auto sampleProvince = [&](double horizontal, double vertical)
    {
        return topology.surfaceProvinceIndices[LegacySurfaceOffset(topology, horizontal, vertical)];
    };
    MapProvinceCoverageRibbonMesh result;
    result.vertices.reserve(ribbon.vertices.size());
    std::size_t ribbonAt = 0u;
    for (const MapLineSegment& segment : centreLines.segments)
    {
        if (ribbonAt + 6u > ribbon.vertices.size()) break;
        const auto low = static_cast<std::uint16_t>(segment.group & 0xffffu);
        const auto high = static_cast<std::uint16_t>(segment.group >> 16u);
        double firstX = static_cast<double>(segment.first.u) * topology.width;
        const double firstY = static_cast<double>(segment.first.v) * topology.height;
        double secondX = static_cast<double>(segment.second.u) * topology.width;
        const double secondY = static_cast<double>(segment.second.v) * topology.height;
        const double period = static_cast<double>(topology.width);
        secondX += std::round((firstX - secondX) / period) * period;
        const double deltaX = secondX - firstX;
        const double deltaY = secondY - firstY;
        const double length = std::sqrt(deltaX * deltaX + deltaY * deltaY);
        if (length <= 1e-8)
        {
            ribbonAt += 6u;
            continue;
        }
        const double normalX = -deltaY / length;
        const double normalY = deltaX / length;
        int lowOnPositiveScore = 0;
        int highOnPositiveScore = 0;
        constexpr double distances[] = {0.5, 0.75, 1.0, 1.5, 2.0, 3.0};
        constexpr double along[] = {0.5, 0.25, 0.75};
        for (const double pathPosition : along)
        {
            const double centreX = firstX + deltaX * pathPosition;
            const double centreY = firstY + deltaY * pathPosition;
            for (const double distance : distances)
            {
                const auto positive = sampleProvince(centreX + normalX * distance, centreY + normalY * distance);
                const auto negative = sampleProvince(centreX - normalX * distance, centreY - normalY * distance);
                if (positive == low && negative == high) lowOnPositiveScore += 4;
                else if (positive == high && negative == low) highOnPositiveScore += 4;
                else
                {
                    lowOnPositiveScore += positive == low ? 1 : 0;
                    lowOnPositiveScore += negative == high ? 1 : 0;
                    highOnPositiveScore += positive == high ? 1 : 0;
                    highOnPositiveScore += negative == low ? 1 : 0;
                }
            }
        }
        const bool lowOnPositive = lowOnPositiveScore > highOnPositiveScore;
        const auto negativeProvince = lowOnPositive ? high : low;
        const auto positiveProvince = lowOnPositive ? low : high;
        for (std::size_t local = 0u; local < 6u; ++local)
        {
            const auto& source = ribbon.vertices[ribbonAt++];
            result.vertices.push_back({source.u, source.v, source.normalU, source.normalV,
                source.tangentU, source.tangentV, source.side, source.cap,
                static_cast<float>(negativeProvince), static_cast<float>(positiveProvince), source.side});
        }
    }
    return result;
}

template <typename Mesh, typename BuildBatches>
void CheckCoverageBatchFields(const Mesh& reference, std::size_t sourceSegments,
    const BuildBatches& buildBatches)
{
    using namespace dillen::presentation;
    for (const std::size_t batchSize : {std::size_t{1}, std::size_t{2}, std::size_t{7},
             kMapLineRibbonBatchSegments})
    {
        std::size_t vertexAt = 0u;
        std::size_t nextSegment = 0u;
        std::size_t capacity = 0u;
        bool identical = true;
        bool bounded = true;
        buildBatches(batchSize, [&](std::size_t first, std::size_t count, const Mesh& batch)
        {
            if (nextSegment == 0u) capacity = batch.vertices.capacity();
            bounded = bounded && first == nextSegment && first <= sourceSegments
                && count != 0u && count <= batchSize && count <= sourceSegments - first
                && batch.vertices.size() <= count * 6u
                && batch.vertices.capacity() == capacity
                && capacity <= std::min(batchSize, sourceSegments) * 6u;
            nextSegment = first + count;
            for (const auto& vertex : batch.vertices)
            {
                identical = identical && vertexAt < reference.vertices.size()
                    && CoverageFields(vertex) == CoverageFields(reference.vertices[vertexAt]);
                ++vertexAt;
            }
        });
        Check(identical && vertexAt == reference.vertices.size(),
            "coverage batches changed a vertex field or legacy consumption order");
        Check(bounded, "coverage batch exceeded its segment range or bounded capacity");
    }
    bool called = false;
    buildBatches(0u, [&](std::size_t, std::size_t, const Mesh&) { called = true; });
    Check(!called, "zero-sized coverage batch emitted output");
}

void CheckCoverageBatches(const dillen::presentation::MapBoundaryTopology& topology)
{
    using namespace dillen::presentation;
    const auto before = GetThreadMapBoundaryBuildCounts();
    const auto province = LegacyProvinceCoverage(topology);
    const auto coast = LegacyCoastlineCoverage(topology);
    Check(SameCoverage(province, BuildProvinceCoverageRibbonMesh(topology)),
        "full province coverage differs from the independent legacy conversion");
    Check(SameCoverage(coast, BuildCoastlineCoverageRibbonMesh(topology)),
        "full coastline coverage differs from the independent legacy conversion");
    CheckCoverageBatchFields(province, topology.landBoundaryLines.segments.size(),
        [&](std::size_t count, const MapProvinceCoverageRibbonBatchConsumer& consume)
        {
            BuildProvinceCoverageRibbonBatches(topology, count, consume);
        });
    CheckCoverageBatchFields(coast, topology.coastlineLines.segments.size(),
        [&](std::size_t count, const MapCoastlineRibbonBatchConsumer& consume)
        {
            BuildCoastlineCoverageRibbonBatches(topology, count, consume);
        });
    const auto after = GetThreadMapBoundaryBuildCounts();
    Check(after.provinceCoverage == before.provinceCoverage + 6u
            && after.coastlineCoverage == before.coastlineCoverage + 6u
            && after.topology == before.topology && after.lookup == before.lookup,
        "coverage counters count batches instead of logical builds, or rebuild topology");
}

void CheckCoverageStreamingRegression()
{
    using namespace dillen::presentation;
    CheckCoverageBatches({});
    constexpr std::uint32_t extent = 64u;
    std::vector<std::uint16_t> islands(extent * extent, 2u);
    std::vector<std::uint8_t> terrain(extent * extent, 9u);
    for (std::uint32_t row = 0u; row < extent; row += 2u)
        for (std::uint32_t column = 0u; column < extent; column += 2u)
        {
            islands[row * extent + column] = 1u;
            terrain[row * extent + column] = 0u;
        }
    const auto coastline = BuildMapBoundaryTopology(islands, terrain, {}, extent, extent, 9u);
    Check(coastline.coastlineLines.segments.size() > kMapLineRibbonBatchSegments,
        "finite coastline fixture did not cross a production batch boundary");
    CheckCoverageBatches(coastline);

    const MapLineSegment first{{0.5f, 0.125f}, {0.5f, 0.25f},
        {0.5f, 0.125f}, {0.5f, 0.25f}, 0.0f, 1.0f, 0x00020001u};
    const MapLineSegment second{{0.5f, 0.25f}, {0.5f, 0.375f},
        {0.5f, 0.25f}, {0.5f, 0.375f}, 1.0f, 2.0f, 0x00020001u};
    const MapLineSegment third{{0.5f, 0.375f}, {0.5f, 0.5f},
        {0.5f, 0.375f}, {0.5f, 0.5f}, 2.0f, 3.0f, 0x00020001u};
    auto degenerate = second;
    degenerate.second = degenerate.first;
    degenerate.next = degenerate.first;
    degenerate.secondDistance = degenerate.firstDistance;
    for (const bool coastal : {false, true})
    {
        MapBoundaryTopology topology;
        topology.width = 8u;
        topology.height = 8u;
        topology.surfaceProvinceIndices.resize(64u);
        topology.surfaceKinds.resize(64u);
        for (std::size_t index = 0u; index < 64u; ++index)
        {
            const bool water = coastal && index % 8u >= 4u;
            topology.surfaceProvinceIndices[index] = water ? 0u : index % 8u < 4u ? 1u : 2u;
            topology.surfaceKinds[index] = static_cast<std::uint8_t>(
                water ? MapSurfaceKind::InlandWater : MapSurfaceKind::Land);
        }
        for (const bool leading : {false, true})
        {
            auto& lines = coastal ? topology.coastlineLines : topology.landBoundaryLines;
            lines.segments = leading ? std::vector<MapLineSegment>{degenerate, first, second, third}
                : std::vector<MapLineSegment>{first, degenerate, second, third};
            CheckCoverageBatches(topology);
            auto reference = topology;
            auto& referenceLines = coastal ? reference.coastlineLines : reference.landBoundaryLines;
            referenceLines.segments = leading ? std::vector<MapLineSegment>{second, third}
                : std::vector<MapLineSegment>{first, third};
            if (coastal)
                Check(SameCoverage(BuildCoastlineCoverageRibbonMesh(topology),
                        BuildCoastlineCoverageRibbonMesh(reference)),
                    "coastline streaming changed legacy degenerate-segment pairing");
            else
                Check(SameCoverage(BuildProvinceCoverageRibbonMesh(topology),
                        BuildProvinceCoverageRibbonMesh(reference)),
                    "province streaming changed legacy degenerate-segment pairing");
        }
        auto wrapped = topology;
        for (std::size_t index = 0u; index < 64u; ++index)
        {
            const bool lower = index / 8u >= 4u;
            const bool water = coastal && lower;
            wrapped.surfaceProvinceIndices[index] = water ? 0u : lower ? 2u : 1u;
            wrapped.surfaceKinds[index] = static_cast<std::uint8_t>(
                water ? MapSurfaceKind::OpenWater : MapSurfaceKind::Land);
        }
        const MapLineSegment seam{{0.9375f, 0.5f}, {0.0625f, 0.5f},
            {0.875f, 0.5f}, {0.125f, 0.5f}, 0.0f, 1.0f, 0x00020001u};
        const MapLineSegment tail{{0.0625f, 0.5f}, {0.125f, 0.5f},
            {0.9375f, 0.5f}, {0.125f, 0.5f}, 1.0f, 2.0f, 0x00020001u};
        auto& wrappedLines = coastal ? wrapped.coastlineLines : wrapped.landBoundaryLines;
        wrappedLines.segments = {seam, tail};
        CheckCoverageBatches(wrapped);
        auto wrappedDegenerate = seam;
        wrappedDegenerate.second.u = wrappedDegenerate.first.u - 1.0f;
        wrappedLines.segments = {seam, wrappedDegenerate, tail};
        CheckCoverageBatches(wrapped);

        auto& lines = coastal ? topology.coastlineLines : topology.landBoundaryLines;
        lines.segments = {degenerate, degenerate};
        CheckCoverageBatches(topology);
        Check(BuildCoastlineCoverageRibbonMesh(topology).Empty()
                && BuildProvinceCoverageRibbonMesh(topology).Empty(),
            "all-degenerate coverage produced vertices");
    }
}

bool SameSegments(const dillen::presentation::MapLineMesh& first,
    const dillen::presentation::MapLineMesh& second)
{
    if (first.segments.size() != second.segments.size()) return false;
    for (std::size_t index = 0; index < first.segments.size(); ++index)
    {
        if (SegmentFields(first.segments[index]) != SegmentFields(second.segments[index])
            || first.segments[index].group != second.segments[index].group) return false;
    }
    return true;
}

void CheckRibbonBatches(const dillen::presentation::MapLineMesh& lines,
    std::uint32_t width, std::uint32_t height)
{
    using namespace dillen::presentation;
    for (const bool endCaps : {false, true})
    {
        const auto reference = BuildMapLineRibbonMesh(lines, width, height, endCaps);
        for (const std::size_t batchSize : {std::size_t{1}, std::size_t{7},
                 kMapLineRibbonBatchSegments})
        {
            MapLineRibbonMesh batch;
            batch.vertices.reserve(batchSize * 6u);
            const auto capacity = batch.vertices.capacity();
            std::size_t offset = 0u;
            bool identical = true;
            bool bounded = true;
            for (std::size_t first = 0u; first < lines.segments.size(); first += batchSize)
            {
                batch.vertices.clear();
                AppendMapLineRibbonMesh(lines, width, height,
                    first, batchSize, batch, endCaps);
                bounded = bounded && batch.vertices.size() <= batchSize * 6u
                    && batch.vertices.capacity() == capacity;
                for (const auto& vertex : batch.vertices)
                {
                    identical = identical && offset < reference.vertices.size()
                        && RibbonFields(vertex) == RibbonFields(reference.vertices[offset]);
                    ++offset;
                }
            }
            Check(identical && offset == reference.vertices.size(),
                "batched ribbon changed a vertex field, order, or degenerate-segment count");
            Check(bounded, "ribbon batch exceeded its reserved segment budget");
        }
        MapLineRibbonMesh appended;
        AppendMapLineRibbonMesh(lines, width, height, 0u,
            lines.segments.size(), appended, endCaps);
        AppendMapLineRibbonMesh(lines, width, height, 0u,
            lines.segments.size(), appended, endCaps);
        bool identical = appended.vertices.size() == reference.vertices.size() * 2u;
        for (std::size_t index = 0u; index < appended.vertices.size(); ++index)
        {
            identical = identical && !reference.Empty()
                && RibbonFields(appended.vertices[index])
                    == RibbonFields(reference.vertices[index % reference.vertices.size()]);
        }
        Check(identical, "ribbon append replaced its prefix or changed fields");
        const auto count = appended.vertices.size();
        AppendMapLineRibbonMesh(lines, width, height, lines.segments.size(),
            std::numeric_limits<std::size_t>::max(), appended, endCaps);
        AppendMapLineRibbonMesh(lines, 0u, height, 0u, 1u, appended, endCaps);
        AppendMapLineRibbonMesh(lines, width, height, 0u, 0u, appended, endCaps);
        Check(appended.vertices.size() == count, "empty ribbon range changed its destination");
    }
}

void CheckMovingBoundaryProjection(const dillen::presentation::MapBoundaryTopology& topology)
{
    using namespace dillen::presentation;
    const auto source = BuildProvinceBoundaryMesh(topology);
    const std::vector<std::vector<std::uint16_t>> groups = {
        {}, {0u}, {0u, 0u, 0u, 0u}, {0u, 1u, 1u, 2u},
        {0u, 1u, 2u, 3u}, {9u, 10u, 20u, 20u}
    };
    for (const auto& regions : groups)
    {
        for (const auto& countries : groups)
        {
            const auto regionExcluded = ExcludeGroupedBoundaryMesh(source, regions);
            const auto reference = ExcludeGroupedBoundaryMesh(regionExcluded, countries);
            auto owned = source;
            const auto* allocation = owned.segments.data();
            const auto capacity = owned.segments.capacity();
            const auto moved = ExcludeGroupedBoundaryMesh(
                ExcludeGroupedBoundaryMesh(std::move(owned), regions), countries);
            Check(SameSegments(reference, moved),
                "moving province exclusion changed a segment field or order");
            Check(moved.segments.capacity() == capacity
                    && (moved.Empty() || moved.segments.data() == allocation),
                "moving exclusion allocated another segment buffer");
            const auto grouped = BuildGroupedBoundaryMesh(topology, regions);
            Check(SameSegments(ExcludeGroupedBoundaryMesh(grouped, countries),
                    ExcludeGroupedBoundaryMesh(
                        BuildGroupedBoundaryMesh(topology, regions), countries)),
                "moving region exclusion changed a segment field or order");
            const auto country = BuildGroupedBoundaryMesh(topology, countries);
            Check(moved.segments.size()
                    + ExcludeGroupedBoundaryMesh(grouped, countries).segments.size()
                    + country.segments.size() == source.segments.size(),
                "boundary tiers no longer partition the canonical segments");
        }
    }
}

void CheckBoundedDenseRibbon()
{
    using namespace dillen::presentation;
    constexpr std::uint64_t stressExtent = 1024u;
    constexpr std::uint64_t edgeLimit = 2u * stressExtent * (stressExtent - 1u);
    constexpr std::uint64_t vertexLimit = edgeLimit * 6u;
    static_assert(edgeLimit == 2095104u && vertexLimit == 12570624u);
    static_assert(vertexLimit * 36u == 452542464u);
    static_assert(vertexLimit * 44u == 553107456u);
    static_assert(kMapLineRibbonBatchSegments * 6u * 36u == 884736u);
    for (const std::uint32_t extent : {32u, 64u})
    {
        std::vector<std::uint16_t> provinces(static_cast<std::size_t>(extent) * extent);
        for (std::size_t index = 0u; index < provinces.size(); ++index)
            provinces[index] = static_cast<std::uint16_t>(index + 1u);
        const auto topology = BuildMapBoundaryTopology(provinces, {}, {}, extent, extent, 255u);
        CheckCoverageBatches(topology);
        const std::size_t edges = 2u * extent * (extent - 1u);
        Check(topology.edges.size() == edges && topology.landBoundaryLines.segments.size() == edges,
            "finite dense fixture did not exercise the land edge-count bound");
        CheckRibbonBatches(topology.landBoundaryLines, extent, extent);
        const auto coverage = BuildProvinceCoverageRibbonMesh(topology);
        const auto reference = BuildMapLineRibbonMesh(topology.landBoundaryLines, extent, extent, false);
        Check(coverage.vertices.size() == edges * 6u && reference.vertices.size() == edges * 6u,
            "finite dense ribbon exceeded six vertices per segment");
        bool shared = coverage.vertices.size() == reference.vertices.size();
        for (std::size_t index = 0u; index < coverage.vertices.size() && shared; ++index)
        {
            const auto& actual = coverage.vertices[index];
            const auto& expected = reference.vertices[index];
            const auto group = topology.landBoundaryLines.segments[index / 6u].group;
            const float low = static_cast<float>(group & 0xffffu);
            const float high = static_cast<float>(group >> 16u);
            shared = actual.u == expected.u && actual.v == expected.v
                && actual.normalU == expected.normalU && actual.normalV == expected.normalV
                && actual.tangentU == expected.tangentU && actual.tangentV == expected.tangentV
                && actual.side == expected.side && actual.cap == expected.cap
                && actual.blend == expected.side
                && ((actual.firstProvince == low && actual.secondProvince == high)
                    || (actual.firstProvince == high && actual.secondProvince == low));
        }
        Check(shared, "finite dense coverage changed canonical fields or province adjacency");
    }
    MapLineMesh seam;
    seam.segments.push_back({{0.95f, 0.5f}, {0.05f, 0.5f},
        {0.9f, 0.4f}, {0.1f, 0.6f}, 3.0f, 7.0f, 0x00020001u});
    seam.segments.push_back({{0.05f, 0.5f}, {0.05f, 0.5f},
        {0.05f, 0.5f}, {0.05f, 0.5f}, 7.0f, 7.0f, 0x00020001u});
    seam.segments.push_back({{0.05f, 0.5f}, {0.1f, 0.6f},
        {0.95f, 0.5f}, {0.1f, 0.6f}, 7.0f, 12.0f, 0x00020001u});
    CheckRibbonBatches(seam, 64u, 32u);
    CheckRibbonBatches({}, 64u, 32u);
    MapLineMesh straight;
    straight.segments.push_back({{0.25f, 0.5f}, {0.5f, 0.5f},
        {0.25f, 0.5f}, {0.5f, 0.5f}, 2.0f, 9.0f, 0x00020001u});
    for (const bool endCaps : {false, true})
    {
        const float tangent = endCaps ? 1.0f : 0.0f;
        const float firstCap = endCaps ? -1.0f : 0.0f;
        const float secondCap = endCaps ? 1.0f : 0.0f;
        const std::array<std::array<float, 9>, 6> expected = {{
            {0.25f, 0.5f, 0.0f, 1.0f, tangent, 0.0f, 0.0f, firstCap, 2.0f},
            {0.25f, 0.5f, 0.0f, 1.0f, tangent, 0.0f, 1.0f, firstCap, 2.0f},
            {0.5f, 0.5f, 0.0f, 1.0f, tangent, 0.0f, 0.0f, secondCap, 9.0f},
            {0.5f, 0.5f, 0.0f, 1.0f, tangent, 0.0f, 0.0f, secondCap, 9.0f},
            {0.25f, 0.5f, 0.0f, 1.0f, tangent, 0.0f, 1.0f, firstCap, 2.0f},
            {0.5f, 0.5f, 0.0f, 1.0f, tangent, 0.0f, 1.0f, secondCap, 9.0f}
        }};
        const auto actual = BuildMapLineRibbonMesh(straight, 64u, 32u, endCaps);
        bool identical = actual.vertices.size() == expected.size();
        for (std::size_t index = 0u; index < expected.size() && identical; ++index)
            identical = RibbonFields(actual.vertices[index]) == expected[index];
        Check(identical, "ribbon changed the fixed straight-segment field reference");
    }
}

struct DenseBatchTotals
{
    std::uint64_t batches = 0u;
    std::uint64_t vertices = 0u;
    std::size_t peakCapacityVertices = 0u;
    std::size_t peakCapacityBytes = 0u;
};

template <typename Mesh>
void AccumulateDenseBatch(DenseBatchTotals& totals, const Mesh& batch)
{
    ++totals.batches;
    totals.vertices += batch.vertices.size();
    totals.peakCapacityVertices = std::max(totals.peakCapacityVertices, batch.vertices.capacity());
    totals.peakCapacityBytes = std::max(totals.peakCapacityBytes,
        batch.vertices.capacity() * sizeof(batch.vertices[0]));
}

void PrintDenseBatchTotals(const char* kind, const DenseBatchTotals& totals)
{
    std::cout << "DENSE_STRESS kind=" << kind << " batches=" << totals.batches
        << " vertices=" << totals.vertices
        << " peak_batch_capacity_vertices=" << totals.peakCapacityVertices
        << " peak_batch_capacity_bytes=" << totals.peakCapacityBytes << std::endl;
}

int DenseStress()
{
    using namespace dillen::presentation;
    constexpr std::uint32_t extent = 1024u;
    constexpr std::uint64_t expectedEdges = 2ull * extent * (extent - 1u);
    constexpr std::uint64_t expectedVertices = expectedEdges * 6u;
    constexpr std::size_t batchVertexLimit = kMapLineRibbonBatchSegments * 6u;
    std::cout << "DENSE_STRESS stage=begin extent=1024 fixture=four-province-land-checkerboard"
        << " batch_segment_limit=" << kMapLineRibbonBatchSegments << std::endl;
    std::vector<std::uint16_t> provinces(static_cast<std::size_t>(extent) * extent);
    for (std::uint32_t row = 0u; row < extent; ++row)
        for (std::uint32_t column = 0u; column < extent; ++column)
            provinces[static_cast<std::size_t>(row) * extent + column] =
                static_cast<std::uint16_t>(1u + (row % 2u) * 2u + column % 2u);
    const auto topology = BuildMapBoundaryTopology(provinces, {}, {}, extent, extent, 255u);
    std::cout << "DENSE_STRESS stage=topology edges=" << topology.edges.size()
        << " land_segments=" << topology.landBoundaryLines.segments.size()
        << " coast_segments=" << topology.coastlineLines.segments.size() << std::endl;
    Check(topology.edges.size() == expectedEdges
            && topology.landBoundaryLines.segments.size() == expectedEdges,
        "dense stress did not reach the canonical land edge-count bound");
    DenseBatchTotals lineTotals;
    {
        MapLineRibbonMesh batch;
        batch.vertices.reserve(batchVertexLimit);
        const auto& lines = topology.landBoundaryLines;
        for (std::size_t first = 0u; first < lines.segments.size(); first += kMapLineRibbonBatchSegments)
        {
            batch.vertices.clear();
            AppendMapLineRibbonMesh(lines, extent, extent,
                first, kMapLineRibbonBatchSegments, batch, false);
            AccumulateDenseBatch(lineTotals, batch);
        }
    }
    PrintDenseBatchTotals("line", lineTotals);
    DenseBatchTotals provinceTotals;
    BuildProvinceCoverageRibbonBatches(topology, kMapLineRibbonBatchSegments,
        [&](std::size_t, std::size_t, const MapProvinceCoverageRibbonMesh& batch)
        {
            AccumulateDenseBatch(provinceTotals, batch);
        });
    PrintDenseBatchTotals("province_coverage", provinceTotals);
    DenseBatchTotals coastlineTotals;
    BuildCoastlineCoverageRibbonBatches(topology, kMapLineRibbonBatchSegments,
        [&](std::size_t, std::size_t, const MapCoastlineRibbonMesh& batch)
        {
            AccumulateDenseBatch(coastlineTotals, batch);
        });
    PrintDenseBatchTotals("coastline_coverage", coastlineTotals);
    Check(lineTotals.vertices == expectedVertices && provinceTotals.vertices == expectedVertices
            && coastlineTotals.vertices == 0u,
        "dense stress streamed vertex totals differ from the count proof");
    Check(lineTotals.peakCapacityVertices <= batchVertexLimit
            && provinceTotals.peakCapacityVertices <= batchVertexLimit
            && coastlineTotals.peakCapacityVertices <= batchVertexLimit,
        "dense stress allocated a batch larger than its segment budget");
    std::cout << "DENSE_STRESS generic_coverage_scratch_vertex_limit=6 cpu_only=1"
        << " full_reference_mesh=0 status=" << (failures == 0 ? "passed" : "failed") << std::endl;
    return failures == 0 ? 0 : 1;
}

double BoundaryDistanceSquared(double horizontal, double vertical,
    double firstHorizontal, double firstVertical, double secondHorizontal, double secondVertical)
{
    const double deltaHorizontal = secondHorizontal - firstHorizontal;
    const double deltaVertical = secondVertical - firstVertical;
    const double lengthSquared = deltaHorizontal * deltaHorizontal + deltaVertical * deltaVertical;
    const double along = lengthSquared == 0.0 ? 0.0 : std::clamp(
        ((horizontal - firstHorizontal) * deltaHorizontal + (vertical - firstVertical) * deltaVertical) / lengthSquared, 0.0, 1.0);
    const double differenceHorizontal = horizontal - firstHorizontal - along * deltaHorizontal;
    const double differenceVertical = vertical - firstVertical - along * deltaVertical;
    return differenceHorizontal * differenceHorizontal + differenceVertical * differenceVertical;
}

void CheckCanonicalBoundaryRegression()
{
    constexpr std::uint32_t extent = 64;
    for (unsigned fixture = 0; fixture < 3; ++fixture)
    {
        std::vector<std::uint16_t> provinces(extent * extent);
        for (std::uint32_t row = 0; row < extent; ++row)
            for (std::uint32_t column = 0; column < extent; ++column)
                provinces[row * extent + column] = fixture == 0
                    ? (column >= 32 && row >= 32 ? 2 : 1)
                    : fixture == 1 ? (row >= 32 ? 3 : column >= 32 ? 2 : 1)
                        : (column >= row ? 1 : 2);
        const auto topology = dillen::presentation::BuildMapBoundaryTopology(provinces, {}, {}, extent, extent, 255);
        CheckMovingBoundaryProjection(topology);
        CheckRibbonBatches(topology.landBoundaryLines, extent, extent);
        const auto boundaries = dillen::presentation::BuildProvinceBoundaryMesh(topology);
        const auto grouped = dillen::presentation::BuildGroupedBoundaryMesh(topology, {0, 10, 20, 30});
        const auto ribbon = dillen::presentation::BuildMapLineRibbonMesh(boundaries, extent, extent, false);
        const auto coverage = dillen::presentation::BuildProvinceCoverageRibbonMesh(topology);
        Check(!boundaries.Empty(), "canonical synthetic boundary is empty");
        Check(grouped.segments.size() == boundaries.segments.size(), "group projection lost canonical segments");
        Check(coverage.vertices.size() == ribbon.vertices.size(), "fill and line ribbons have different topology");
        bool bounded = true;
        bool hasCorner = false;
        bool hasDiagonal = false;
        unsigned junctionPairs = 0;
        for (const auto& segment : boundaries.segments)
        {
            hasDiagonal = hasDiagonal || (segment.first.u != segment.second.u && segment.first.v != segment.second.v);
            const bool touchesCorner = (segment.first.u == 0.5f && segment.first.v == 0.5f)
                || (segment.second.u == 0.5f && segment.second.v == 0.5f);
            hasCorner = hasCorner || touchesCorner;
            if (touchesCorner)
            {
                const auto first = segment.group & 0xffffu;
                const auto second = segment.group >> 16u;
                junctionPairs |= first == 1u && second == 2u ? 1u
                    : first == 1u && second == 3u ? 2u : first == 2u && second == 3u ? 4u : 0u;
            }
            for (const double along : {0.0, 0.25, 0.5, 0.75, 1.0})
            {
                const double horizontal = extent * (segment.first.u + along * (segment.second.u - segment.first.u));
                const double vertical = extent * (segment.first.v + along * (segment.second.v - segment.first.v));
                double nearest = static_cast<double>(extent * extent);
                for (const auto& edge : topology.edges)
                    nearest = std::min(nearest, BoundaryDistanceSquared(horizontal, vertical,
                        edge.firstX, edge.firstY, edge.secondX, edge.secondY));
                bounded = bounded && nearest <= 0.7501 * 0.7501;
            }
        }
        Check(bounded, "canonical boundary exceeded 0.75 source-pixel displacement");
        if (fixture == 0) Check(hasCorner && !hasDiagonal, "long right angle was rounded or remotely cut");
        if (fixture == 1) Check(junctionPairs == 7u, "three-country junction no longer shares one exact node");
        if (fixture == 2) Check(hasDiagonal, "bounded RDP stopped simplifying raster stairs");
        bool sharedGeometry = true;
        for (std::size_t index = 0; index < std::min(coverage.vertices.size(), ribbon.vertices.size()); ++index)
        {
            const auto& fill = coverage.vertices[index];
            const auto& line = ribbon.vertices[index];
            sharedGeometry = sharedGeometry && fill.u == line.u && fill.v == line.v
                && fill.normalU == line.normalU && fill.normalV == line.normalV && fill.cap == 0.0f;
        }
        Check(sharedGeometry, "coverage ribbon independently changed canonical geometry");
        bool sharedSegments = true;
        for (std::size_t index = 0; index < std::min(grouped.segments.size(), boundaries.segments.size()); ++index)
        {
            const auto& group = grouped.segments[index];
            const auto& province = boundaries.segments[index];
            sharedSegments = sharedSegments && group.first.u == province.first.u && group.first.v == province.first.v
                && group.second.u == province.second.u && group.second.v == province.second.v
                && group.previous.u == province.previous.u && group.previous.v == province.previous.v
                && group.next.u == province.next.u && group.next.v == province.next.v
                && group.group == province.group && group.firstDistance == province.firstDistance
                && group.secondDistance == province.secondDistance;
        }
        Check(sharedSegments, "group projection independently simplified or smoothed boundaries");
    }
}

}

int main(int count, char** arguments)
{
    if (count == 2 && std::string(arguments[1]) == "--dense-stress")
    {
        try
        {
            return DenseStress();
        }
        catch (const std::exception& error)
        {
            std::cerr << "DENSE_STRESS failed: " << error.what() << '\n';
            return 1;
        }
    }
    if (count != 1)
    {
        std::cerr << "usage: map_line_mesh_probe [--dense-stress]\n";
        return 2;
    }
    CheckCoverageStreamingRegression();
    CheckBoundedDenseRibbon();
    CheckCanonicalBoundaryRegression();
    constexpr std::uint32_t width = 8u;
    constexpr std::uint32_t height = 8u;
    std::vector<std::uint16_t> regions(width * height, 1u);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            if (x >= y)
            {
                regions[static_cast<std::size_t>(y) * width + x] = 2u;
            }
        }
    }
    const dillen::presentation::MapLineMesh boundary =
        dillen::presentation::BuildCategoricalBoundaryMesh(
            regions, width, height, 0.8f);
    Check(!boundary.Empty(), "categorical boundary was empty");
    bool hasDiagonal = false;
    for (const auto& segment : boundary.segments)
    {
        const float deltaU = segment.second.u - segment.first.u;
        const float deltaV = segment.second.v - segment.first.v;
        hasDiagonal = hasDiagonal
            || (deltaU != 0.0f && deltaV != 0.0f);
        Check(segment.first.u >= 0.0f && segment.first.u <= 1.0f
                  && segment.first.v >= 0.0f && segment.first.v <= 1.0f
                  && segment.second.u >= 0.0f && segment.second.u <= 1.0f
                  && segment.second.v >= 0.0f && segment.second.v <= 1.0f,
              "boundary coordinate escaped map space");
    }
    Check(hasDiagonal, "stair boundary was not simplified into a diagonal");

    const dillen::presentation::MapLineRibbonMesh boundaryRibbon =
        dillen::presentation::BuildMapLineRibbonMesh(
            boundary, width, height);
    Check(!boundaryRibbon.Empty(), "CPU boundary ribbon was empty");
    Check(boundaryRibbon.vertices.size() == boundary.segments.size() * 6u,
          "CPU boundary ribbon did not emit two triangles per segment");
    bool boundaryRibbonValid = true;
    for (const auto& vertex : boundaryRibbon.vertices)
    {
        const float normalLength = std::sqrt(
            vertex.normalU * vertex.normalU
            + vertex.normalV * vertex.normalV);
        boundaryRibbonValid = boundaryRibbonValid
            && std::isfinite(normalLength)
            && normalLength > 0.0f
            && normalLength <= 2.01f
            && (vertex.side == 0.0f || vertex.side == 1.0f)
            && vertex.u >= 0.0f && vertex.u <= 1.0f
            && vertex.v >= 0.0f && vertex.v <= 1.0f;
    }
    Check(boundaryRibbonValid,
          "CPU boundary ribbon contained an invalid join vertex");
    const dillen::presentation::MapLineRibbonMesh uncappedBoundaryRibbon =
        dillen::presentation::BuildMapLineRibbonMesh(
            boundary, width, height, false);
    bool uncapped = !uncappedBoundaryRibbon.Empty();
    for (const auto& vertex : uncappedBoundaryRibbon.vertices)
    {
        uncapped = uncapped && vertex.cap == 0.0f;
    }
    Check(uncapped, "uncapped boundary ribbon retained an endpoint cap");

    constexpr std::uint32_t topologyWidth = 4u;
    constexpr std::uint32_t topologyHeight = 3u;
    const std::vector<std::uint16_t> topologyProvinces = {
        1u, 1u, 2u, 2u,
        1u, 1u, 2u, 2u,
        3u, 3u, 4u, 4u
    };
    std::vector<std::uint8_t> topologyTerrain(
        topologyWidth * topologyHeight, 0u);
    topologyTerrain[3u] = 9u;
    topologyTerrain[7u] = 9u;
    topologyTerrain[11u] = 9u;
    std::vector<std::uint8_t> topologyWater(
        topologyWidth * topologyHeight, 0u);
    topologyWater[8u] = 0x02u;
    const dillen::presentation::MapBoundaryTopology topology =
        dillen::presentation::BuildMapBoundaryTopology(
            topologyProvinces,
            topologyTerrain,
            topologyWater,
            topologyWidth,
            topologyHeight,
            9u);
    Check(!topology.Empty(), "canonical boundary topology was empty");
    Check(topology.surfaceProvinceIndices[3u] == 0u
              && topology.surfaceProvinceIndices[8u] == 0u,
          "canonical topology did not remove water from the visual surface");
    Check(topology.surfaceKinds[3u]
              == static_cast<std::uint8_t>(
                  dillen::presentation::MapSurfaceKind::OpenWater)
              && topology.surfaceKinds[8u]
                  == static_cast<std::uint8_t>(
                      dillen::presentation::MapSurfaceKind::InlandWater),
          "canonical topology lost open/inland water classification");

    const dillen::presentation::MapLineMesh topologyProvinceBoundary =
        dillen::presentation::BuildProvinceBoundaryMesh(topology);
    const dillen::presentation::MapLineMesh topologyCoastline =
        dillen::presentation::BuildCoastlineBoundaryMesh(topology);
    // 1&2 share a group, but 3 and 4 each get their OWN group: the corner
    // where provinces 1/2/3/4 meet (see the junction test just below) is
    // then a real THREE-way junction in group space too (groups 10, 20,
    // 30 -- province 3 and 4 both being group 30 merges that one seam, the
    // same way 1&2 sharing group 10 was tried first and turned out to
    // erase the only junction the group view had, see this test's own
    // history/failure below for why that version of this test could not
    // tell a real bug from an intentionally-erased seam).
    const std::vector<std::uint16_t> topologyGroups = {
        0u, 10u, 20u, 30u, 30u
    };
    const dillen::presentation::MapLineMesh topologyGroupBoundary =
        dillen::presentation::BuildGroupedBoundaryMesh(
            topology, topologyGroups);
    const dillen::presentation::MapLineMesh topologyProvinceOnly =
        dillen::presentation::ExcludeGroupedBoundaryMesh(
            topologyProvinceBoundary, topologyGroups);
    Check(!topologyProvinceBoundary.Empty(),
          "canonical topology produced no province boundary");
    Check(!topologyCoastline.Empty(),
          "canonical topology produced no coastline facts");
    Check(!topologyGroupBoundary.Empty(),
          "canonical topology produced no grouped boundary");
    Check(topologyProvinceOnly.segments.size()
              < topologyProvinceBoundary.segments.size(),
          "grouped boundary was not removed from the lower layer");
    bool lowerLayerStillCrossesGroup = false;
    for (const auto& segment : topologyProvinceOnly.segments)
    {
        const std::uint16_t first = static_cast<std::uint16_t>(
            segment.group & 0xFFFFu);
        const std::uint16_t second = static_cast<std::uint16_t>(
            segment.group >> 16u);
        lowerLayerStillCrossesGroup = lowerLayerStillCrossesGroup
            || (topologyGroups[first] != 0u
                && topologyGroups[second] != 0u
                && topologyGroups[first] != topologyGroups[second]);
    }
    Check(!lowerLayerStillCrossesGroup,
          "lower boundary layer still overlapped a grouped boundary");

    const std::vector<std::uint16_t> topologyCountries = {
        0u, 100u, 100u, 200u, 200u
    };
    const dillen::presentation::MapBoundaryLookupRaster boundaryLookup =
        dillen::presentation::BuildMapBoundaryLookupRaster(
            topology, topologyGroups, topologyCountries);
    Check(!boundaryLookup.Empty(), "boundary lookup raster was empty");
    const auto lookupAt = [&](std::uint32_t x, std::uint32_t y)
    {
        return boundaryLookup.packedMasks[
            static_cast<std::size_t>(y) * topologyWidth + x];
    };
    Check((lookupAt(1u, 0u) & 0x000Fu) == 0x1u,
          "province lookup did not encode its right-hand neighbour");
    Check(((lookupAt(1u, 0u) >> 4u) & 0x000Fu) == 0x1u,
          "Region lookup did not encode its right-hand neighbour");
    Check(((lookupAt(1u, 0u) >> 8u) & 0x000Fu) == 0x0u,
          "Country lookup invented a border inside one Country");
    Check((lookupAt(1u, 1u) & 0x000Fu) == 0x9u,
          "a two-arm junction was split instead of encoded once");
    Check(((lookupAt(1u, 1u) >> 8u) & 0x000Fu) == 0x8u,
          "Country lookup lost its bottom edge at a mixed junction");
    Check((lookupAt(2u, 0u) & 0x1u) == 0u,
          "province lookup drew a border on an open-water coast");
    Check(((lookupAt(2u, 0u) >> 4u) & 0x1u) == 0u
              && ((lookupAt(2u, 0u) >> 8u) & 0x1u) == 0u,
          "grouped lookup drew a border on an open-water coast");

    const dillen::presentation::MapProvinceCoverageRibbonMesh
        provinceCoverage =
            dillen::presentation::BuildProvinceCoverageRibbonMesh(topology);
    Check(!provinceCoverage.Empty(),
          "canonical topology produced no province coverage ribbon");
    Check(provinceCoverage.vertices.size()
              == topologyProvinceBoundary.segments.size() * 6u,
          "province coverage did not share the canonical line geometry");
    bool provinceCoverageValid = true;
    for (std::size_t segmentAt = 0u;
         segmentAt < topologyProvinceBoundary.segments.size(); ++segmentAt)
    {
        const auto& segment = topologyProvinceBoundary.segments[segmentAt];
        const float low = static_cast<float>(segment.group & 0xFFFFu);
        const float high = static_cast<float>(segment.group >> 16u);
        for (std::size_t local = 0u; local < 6u; ++local)
        {
            const auto& vertex =
                provinceCoverage.vertices[segmentAt * 6u + local];
            provinceCoverageValid = provinceCoverageValid
                && ((vertex.firstProvince == low
                        && vertex.secondProvince == high)
                    || (vertex.firstProvince == high
                        && vertex.secondProvince == low))
                && (vertex.blend == 0.0f || vertex.blend == 1.0f);
        }
    }
    Check(provinceCoverageValid,
          "province coverage lost canonical adjacency semantics");

    const dillen::presentation::MapCoastlineRibbonMesh coastlineCoverage =
        dillen::presentation::BuildCoastlineCoverageRibbonMesh(topology);
    Check(!coastlineCoverage.Empty(),
          "canonical topology produced no coastline coverage ribbon");
    Check(coastlineCoverage.vertices.size()
              == topologyCoastline.segments.size() * 6u,
          "coastline coverage did not emit two triangles per segment");
    bool coastlineCoverageValid = true;
    bool coastlineHasLandRail = false;
    bool coastlineHasWaterRail = false;
    for (const auto& vertex : coastlineCoverage.vertices)
    {
        coastlineCoverageValid = coastlineCoverageValid
            && (vertex.landCoverage == 0.0f
                || vertex.landCoverage == 1.0f)
            && vertex.landProvince != 0.0f
            && (vertex.waterKind
                    == static_cast<float>(
                        dillen::presentation::MapSurfaceKind::OpenWater)
                || vertex.waterKind
                    == static_cast<float>(
                        dillen::presentation::MapSurfaceKind::InlandWater));
        coastlineHasLandRail = coastlineHasLandRail
            || vertex.landCoverage == 1.0f;
        coastlineHasWaterRail = coastlineHasWaterRail
            || vertex.landCoverage == 0.0f;
    }
    Check(coastlineCoverageValid,
          "coastline coverage lost directed surface semantics");
    Check(coastlineHasLandRail && coastlineHasWaterRail,
          "coastline coverage did not contain both surface rails");

    // The corner between topologyProvinces' rows 0/1 and columns 1/2 is a
    // real junction: four-way in province space (1, 2, 3, 4 all meet
    // there) and three-way in group space (10, 20, 30 -- provinces 3 and
    // 4 share group 30, which erases the seam BETWEEN them but not the
    // corner itself, still touched by 10, 20 and 30). TraceTopologyEdges
    // now runs real simplification/smoothing (see its own comment on why
    // that is believed safe: a degree-based trace treats this corner as
    // its OWN path's endpoint in every group that touches it -- within
    // ONE projection AND across different projections alike, since
    // BuildProvinceBoundaryMesh and BuildGroupedBoundaryMesh both funnel
    // through the same TraceTopologyEdges over the same topology.edges --
    // and Simplify/SmoothPath never move an open path's first/last point)
    // -- this checks that belief against what independently traced and
    // smoothed boundaries actually produced, since nothing else here
    // would catch it if smoothing ever moved one of them off the shared
    // point.
    //
    // An earlier version of this test used a group split (1&2 vs 3&4)
    // that happened to erase the group view's ONLY junction entirely,
    // collapsing group 10-vs-20 into one uninterrupted line the full
    // height of the topology -- Simplify then reduced that longer line to
    // just its own two endpoints, which are NOT the same points the
    // (shorter, still-junctioned) province-pair traces reduce to, and a
    // segment-subset check across the two projections failed. That was
    // not the bug this file exists to catch: a country-level border is
    // SUPPOSED to run smoothly through an internal seam its own view does
    // not have, so demanding every grouped segment appear verbatim in the
    // finer province mesh was demanding something CPU-side smoothing
    // cannot give (and should not be asked to). The fix was choosing a
    // topology where the junction survives in both views, not exempting
    // the property from being checked.
    const auto pointsNear = [](
        const dillen::presentation::MapLineMesh& mesh,
        float targetU,
        float targetV)
    {
        std::vector<dillen::presentation::MapLinePoint> found;
        for (const auto& segment : mesh.segments)
        {
            for (const auto& point : {segment.first, segment.second})
            {
                const float du = point.u - targetU;
                const float dv = point.v - targetV;
                if (du * du + dv * dv < 0.0001f)
                {
                    found.push_back(point);
                }
            }
        }
        return found;
    };
    const auto allSamePoint = [](
        const std::vector<dillen::presentation::MapLinePoint>& points)
    {
        bool same = true;
        for (const auto& point : points)
        {
            same = same
                && point.u == points.front().u
                && point.v == points.front().v;
        }
        return same;
    };
    {
        const float junctionU = 2.0f / static_cast<float>(topologyWidth);
        const float junctionV = 2.0f / static_cast<float>(topologyHeight);
        const std::vector<dillen::presentation::MapLinePoint>
            provinceJunctionPoints =
                pointsNear(topologyProvinceBoundary, junctionU, junctionV);
        const std::vector<dillen::presentation::MapLinePoint>
            groupJunctionPoints =
                pointsNear(topologyGroupBoundary, junctionU, junctionV);
        Check(provinceJunctionPoints.size() >= 2u,
              "four-way province junction test found fewer than two "
              "boundaries meeting there -- test topology assumption is "
              "stale");
        Check(groupJunctionPoints.size() >= 2u,
              "three-way group junction test found fewer than two "
              "boundaries meeting there -- test topology assumption is "
              "stale");
        Check(allSamePoint(provinceJunctionPoints),
              "smoothed province boundaries disagreed on a shared "
              "four-way junction");
        Check(allSamePoint(groupJunctionPoints),
              "smoothed group boundaries disagreed on a shared three-way "
              "junction");
        Check(!provinceJunctionPoints.empty()
                  && !groupJunctionPoints.empty()
                  && provinceJunctionPoints.front().u
                      == groupJunctionPoints.front().u
                  && provinceJunctionPoints.front().v
                      == groupJunctionPoints.front().v,
              "province and group boundaries disagreed on the SAME shared "
              "junction's coordinate");
    }

    std::vector<std::uint8_t> mask(width * height, 0u);
    for (std::uint32_t at = 1u; at + 1u < width; ++at)
    {
        mask[static_cast<std::size_t>(at) * width + at] = 1u;
    }
    const dillen::presentation::MapLineMesh outline =
        dillen::presentation::BuildMaskBoundaryMesh(
            mask, width, height, 0.5f);
    const dillen::presentation::MapLineMesh centre =
        dillen::presentation::BuildThinFeatureMesh(
            mask, width, height, 0.5f);
    Check(!outline.Empty(), "mask outline was empty");
    Check(!centre.Empty(), "thin feature centreline was empty");

    // The whole reason MapLineSegment carries a cumulative distance is so a
    // renderer can texture along a traced path (a river) without the
    // coordinate resetting at every simplified sub-segment. That property
    // is exactly: non-decreasing within a segment, and exactly continuous
    // (no gap, no overlap) between one segment's far end and the next
    // segment's near end, all the way along a single unbranched path.
    bool centreDistanceMonotonic = true;
    bool centreDistanceContinuous = true;
    for (std::size_t at = 0; at < centre.segments.size(); ++at)
    {
        const auto& segment = centre.segments[at];
        if (segment.secondDistance < segment.firstDistance)
        {
            centreDistanceMonotonic = false;
        }
        if (at + 1u < centre.segments.size()
            && segment.secondDistance
                != centre.segments[at + 1u].firstDistance)
        {
            centreDistanceContinuous = false;
        }
    }
    Check(centreDistanceMonotonic,
          "line mesh distance did not increase along a segment");
    Check(centreDistanceContinuous,
          "line mesh distance was not continuous across segments");

    constexpr std::uint32_t riverWidth = 24u;
    constexpr std::uint32_t riverHeight = 16u;
    std::vector<std::uint8_t> thickRiver(riverWidth * riverHeight, 0u);
    for (std::uint32_t x = 2u; x + 2u < riverWidth; ++x)
    {
        const std::uint32_t centreY = 3u + x / 3u;
        for (std::int32_t offset = -2; offset <= 2; ++offset)
        {
            const std::uint32_t y = static_cast<std::uint32_t>(
                static_cast<std::int32_t>(centreY) + offset);
            thickRiver[static_cast<std::size_t>(y) * riverWidth + x] = 1u;
        }
    }
    const dillen::presentation::MapLineMesh thickRiverCentre =
        dillen::presentation::BuildThinFeatureMesh(
            thickRiver, riverWidth, riverHeight, 0.65f);
    Check(!thickRiverCentre.Empty(), "thick river skeleton was empty");
    bool thickRiverHasDiagonal = false;
    for (const auto& segment : thickRiverCentre.segments)
    {
        thickRiverHasDiagonal = thickRiverHasDiagonal
            || (segment.first.u != segment.second.u
                && segment.first.v != segment.second.v);
    }
    Check(thickRiverHasDiagonal,
          "thick stair river was not reduced to a smooth diagonal path");

    // BuildRiverRibbonMesh replaces the shader-side join that used to flare
    // into a wedge at every bend of a path like this one (a zigzag, exactly
    // the shape a raster-traced river keeps even after simplification) --
    // its CPU-side curve should produce a well-formed ribbon with unit
    // normals and the captured two-texture UV progression.
    const dillen::presentation::RiverRibbonMesh riverRibbon =
        dillen::presentation::BuildRiverRibbonMesh(
            thickRiver, riverWidth, riverHeight, 4.0f);
    Check(!riverRibbon.Empty(), "river ribbon mesh was empty");
    Check(!riverRibbon.strips.empty(), "river ribbon mesh had no strips");
    bool riverNormalsUnit = true;
    bool riverSidesValid = true;
    bool riverCoordinatesInRange = true;
    for (const auto& vertex : riverRibbon.vertices)
    {
        const float normalLength = std::sqrt(
            vertex.normalU * vertex.normalU
            + vertex.normalV * vertex.normalV);
        if (normalLength < 0.9f || normalLength > 1.1f)
        {
            riverNormalsUnit = false;
        }
        if (vertex.side != 0.0f && vertex.side != 1.0f)
        {
            riverSidesValid = false;
        }
        if (vertex.u < 0.0f || vertex.u > 1.0f
            || vertex.v < 0.0f || vertex.v > 1.0f)
        {
            riverCoordinatesInRange = false;
        }
    }
    Check(riverNormalsUnit, "river ribbon normal was not unit length");
    Check(riverSidesValid, "river ribbon side was neither 0 nor 1");
    Check(riverCoordinatesInRange,
          "river ribbon coordinate escaped map space");
    bool riverFlowMonotonic = true;
    bool riverUvPairsValid = true;
    for (const auto& strip : riverRibbon.strips)
    {
        if (strip.count < 6u || strip.count % 2u != 0u)
        {
            riverUvPairsValid = false;
        }
        for (std::uint32_t at = strip.first + 2u;
             at < strip.first + strip.count; at += 2u)
        {
            if (riverRibbon.vertices[at].flowV
                < riverRibbon.vertices[at - 2u].flowV)
            {
                riverFlowMonotonic = false;
            }
        }
        for (std::uint32_t at = strip.first;
             at + 1u < strip.first + strip.count; at += 2u)
        {
            if (riverRibbon.vertices[at].side != 1.0f
                || riverRibbon.vertices[at + 1u].side != 0.0f
                || std::fabs(
                    riverRibbon.vertices[at + 1u].flowV
                    - riverRibbon.vertices[at].flowV - 1.0f / 3.0f) > 1e-5f)
            {
                riverUvPairsValid = false;
            }
        }
    }
    Check(riverFlowMonotonic,
          "river ribbon flow coordinate did not increase along a strip");
    Check(riverUvPairsValid,
          "river ribbon did not use the captured rail/UV layout");

    // The 24x16 zigzag above is too small to reproduce the real bug found
    // with river_ribbon_probe against the actual world river network: a
    // long straight run is exactly what Douglas-Peucker simplification
    // reduces to two far-apart points, and feeding a relaxation tuned for
    // ~1-pixel steps a gap that large made it overshoot and oscillate
    // without ever settling (183495 of 466338 real vertices had an
    // implausible jump to their neighbour before this was fixed by not
    // simplifying the path BuildRiverRibbonMesh relaxes in the first
    // place). A long straight river with one bend is the smallest shape
    // that would have caught this: consecutive vertices along the ribbon
    // must stay close together regardless.
    constexpr std::uint32_t longRiverWidth = 300u;
    constexpr std::uint32_t longRiverHeight = 100u;
    std::vector<std::uint8_t> longRiver(
        longRiverWidth * longRiverHeight, 0u);
    for (std::uint32_t x = 5u; x + 5u < longRiverWidth; ++x)
    {
        const std::uint32_t y = x < 200u ? 20u : 20u + (x - 200u);
        if (y + 1u < longRiverHeight)
        {
            longRiver[static_cast<std::size_t>(y) * longRiverWidth + x] = 1u;
            longRiver[
                static_cast<std::size_t>(y + 1u) * longRiverWidth + x] = 1u;
        }
    }
    const dillen::presentation::RiverRibbonMesh longRiverRibbon =
        dillen::presentation::BuildRiverRibbonMesh(
            longRiver, longRiverWidth, longRiverHeight, 4.0f);
    Check(!longRiverRibbon.Empty(), "long river ribbon mesh was empty");
    bool longRiverStable = true;
    for (const auto& strip : longRiverRibbon.strips)
    {
        for (std::uint32_t at = strip.first + 2u;
             at < strip.first + strip.count; at += 2u)
        {
            const float du = longRiverRibbon.vertices[at].u
                - longRiverRibbon.vertices[at - 2u].u;
            const float dv = longRiverRibbon.vertices[at].v
                - longRiverRibbon.vertices[at - 2u].v;
            if (std::fabs(du) > 0.05f || std::fabs(dv) > 0.05f)
            {
                longRiverStable = false;
            }
        }
    }
    Check(longRiverStable,
          "long river ribbon had an implausible jump between neighbours");

    std::vector<std::uint8_t> island(width * height, 0u);
    for (std::uint32_t y = 1u; y + 1u < height; ++y)
    {
        for (std::uint32_t x = 1u; x + 1u < width; ++x)
        {
            const int dx = static_cast<int>(x) - 4;
            const int dy = static_cast<int>(y) - 4;
            island[static_cast<std::size_t>(y) * width + x] =
                std::abs(dx) + std::abs(dy) <= 3 ? 1u : 0u;
        }
    }
    const dillen::presentation::MapLineMesh islandBoundary =
        dillen::presentation::BuildMaskBoundaryMesh(
            island, width, height, 1.1f);
    bool closedBoundaryHasDiagonal = false;
    for (const auto& segment : islandBoundary.segments)
    {
        closedBoundaryHasDiagonal = closedBoundaryHasDiagonal
            || (segment.first.u != segment.second.u
                && segment.first.v != segment.second.v);
    }
    Check(closedBoundaryHasDiagonal,
          "closed stair boundary was not simplified into diagonals");

    Check(dillen::presentation::BuildCategoricalBoundaryMesh(
              regions, width - 1u, height).Empty(),
          "invalid categorical dimensions were accepted");
    Check(dillen::presentation::BuildMaskBoundaryMesh(
              mask, 0u, height).Empty(),
          "zero-width mask was accepted");
    Check(dillen::presentation::BuildMapLineRibbonMesh(
              boundary, 0u, height).Empty(),
          "zero-width CPU boundary ribbon was accepted");
    Check(dillen::presentation::BuildMapBoundaryTopology(
              topologyProvinces,
              topologyTerrain,
              topologyWater,
              topologyWidth - 1u,
              topologyHeight,
              9u).Empty(),
          "invalid canonical topology dimensions were accepted");

    if (failures != 0)
    {
        return 1;
    }
    std::cout << "Map line mesh: passed\n";
    return 0;
}
