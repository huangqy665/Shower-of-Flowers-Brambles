#include "map_line_mesh.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

namespace dillen::presentation {

namespace {

thread_local MapBoundaryBuildCounts boundaryBuildCounts;

struct GridPoint
{
    std::uint32_t x = 0;
    std::uint32_t y = 0;
};

bool operator==(const GridPoint& first, const GridPoint& second) noexcept
{
    return first.x == second.x && first.y == second.y;
}

struct GridEdge
{
    GridPoint first;
    GridPoint second;
    std::uint32_t group = 0;
};

struct CurvePoint
{
    double x = 0.0;
    double y = 0.0;
};

struct EdgeReference
{
    std::uint64_t node = 0;
    std::uint32_t group = 0;
    std::uint32_t edge = 0;
};

bool ReferenceLess(
    const EdgeReference& first,
    const EdgeReference& second
) noexcept
{
    if (first.group != second.group)
    {
        return first.group < second.group;
    }
    if (first.node != second.node)
    {
        return first.node < second.node;
    }
    return first.edge < second.edge;
}

std::uint64_t NodeKey(const GridPoint& point, std::uint32_t stride) noexcept
{
    return static_cast<std::uint64_t>(point.y) * stride + point.x;
}

std::uint32_t PairKey(std::uint16_t first, std::uint16_t second) noexcept
{
    const std::uint16_t low = std::min(first, second);
    const std::uint16_t high = std::max(first, second);
    return static_cast<std::uint32_t>(low)
        | (static_cast<std::uint32_t>(high) << 16u);
}

double SquaredDistanceToSegment(
    const GridPoint& point,
    const GridPoint& first,
    const GridPoint& second
) noexcept
{
    const double ax = static_cast<double>(first.x);
    const double ay = static_cast<double>(first.y);
    const double bx = static_cast<double>(second.x);
    const double by = static_cast<double>(second.y);
    const double px = static_cast<double>(point.x);
    const double py = static_cast<double>(point.y);
    const double dx = bx - ax;
    const double dy = by - ay;
    const double lengthSquared = dx * dx + dy * dy;
    double t = 0.0;
    if (lengthSquared > 0.0)
    {
        t = ((px - ax) * dx + (py - ay) * dy) / lengthSquared;
        t = std::max(0.0, std::min(1.0, t));
    }
    const double closestX = ax + t * dx;
    const double closestY = ay + t * dy;
    const double offsetX = px - closestX;
    const double offsetY = py - closestY;
    return offsetX * offsetX + offsetY * offsetY;
}

std::vector<GridPoint> SimplifyOpen(
    const std::vector<GridPoint>& source,
    double epsilon
)
{
    if (source.size() <= 2 || !(epsilon > 0.0))
    {
        return source;
    }

    std::vector<std::uint8_t> keep(source.size(), 0u);
    keep.front() = 1u;
    keep.back() = 1u;
    std::vector<std::pair<std::size_t, std::size_t>> pending;
    pending.push_back({0u, source.size() - 1u});
    const double threshold = epsilon * epsilon;

    while (!pending.empty())
    {
        const auto range = pending.back();
        pending.pop_back();
        if (range.second <= range.first + 1u)
        {
            continue;
        }

        double greatest = -1.0;
        std::size_t greatestAt = range.first;
        for (std::size_t at = range.first + 1u; at < range.second; ++at)
        {
            const double distance = SquaredDistanceToSegment(
                source[at], source[range.first], source[range.second]);
            if (distance > greatest)
            {
                greatest = distance;
                greatestAt = at;
            }
        }
        if (greatest > threshold)
        {
            keep[greatestAt] = 1u;
            pending.push_back({range.first, greatestAt});
            pending.push_back({greatestAt, range.second});
        }
    }

    std::vector<GridPoint> result;
    result.reserve(source.size());
    for (std::size_t at = 0; at < source.size(); ++at)
    {
        if (keep[at] != 0u)
        {
            result.push_back(source[at]);
        }
    }
    return result;
}

std::vector<GridPoint> Simplify(
    const std::vector<GridPoint>& source,
    double epsilon
)
{
    const bool closed = source.size() > 3u
        && source.front() == source.back();
    if (!closed)
    {
        return SimplifyOpen(source, epsilon);
    }

    std::vector<GridPoint> ring(source.begin(), source.end() - 1);
    std::size_t opposite = 1u;
    double greatest = -1.0;
    for (std::size_t at = 1u; at < ring.size(); ++at)
    {
        const double dx = static_cast<double>(ring[at].x)
            - static_cast<double>(ring.front().x);
        const double dy = static_cast<double>(ring[at].y)
            - static_cast<double>(ring.front().y);
        const double distance = dx * dx + dy * dy;
        if (distance > greatest)
        {
            greatest = distance;
            opposite = at;
        }
    }
    if (opposite == 0u || opposite >= ring.size())
    {
        return source;
    }

    std::vector<GridPoint> first(
        ring.begin(), ring.begin() + static_cast<std::ptrdiff_t>(opposite + 1u));
    std::vector<GridPoint> second(
        ring.begin() + static_cast<std::ptrdiff_t>(opposite), ring.end());
    second.push_back(ring.front());
    first = SimplifyOpen(first, epsilon);
    second = SimplifyOpen(second, epsilon);

    std::vector<GridPoint> result;
    result.reserve(first.size() + second.size());
    result.insert(result.end(), first.begin(), first.end());
    result.insert(result.end(), second.begin() + 1, second.end());
    return result;
}

std::vector<CurvePoint> SmoothPath(
    const std::vector<GridPoint>& source,
    std::uint32_t iterations
)
{
    std::vector<CurvePoint> points;
    points.reserve(source.size());
    for (const GridPoint& point : source)
    {
        points.push_back({
            static_cast<double>(point.x),
            static_cast<double>(point.y)
        });
    }
    const bool closed = points.size() > 3u
        && source.front() == source.back();
    if (closed)
    {
        points.pop_back();
    }

    for (std::uint32_t iteration = 0u;
         iteration < iterations && points.size() > 2u;
         ++iteration)
    {
        std::vector<CurvePoint> smoothed;
        if (closed)
        {
            smoothed.reserve(points.size() * 2u);
            for (std::size_t at = 0u; at < points.size(); ++at)
            {
                const CurvePoint& first = points[at];
                const CurvePoint& second = points[(at + 1u) % points.size()];
                smoothed.push_back({
                    first.x * 0.75 + second.x * 0.25,
                    first.y * 0.75 + second.y * 0.25
                });
                smoothed.push_back({
                    first.x * 0.25 + second.x * 0.75,
                    first.y * 0.25 + second.y * 0.75
                });
            }
        }
        else
        {
            smoothed.reserve(points.size() * 2u);
            smoothed.push_back(points.front());
            for (std::size_t at = 1u; at < points.size(); ++at)
            {
                const CurvePoint& first = points[at - 1u];
                const CurvePoint& second = points[at];
                smoothed.push_back({
                    first.x * 0.75 + second.x * 0.25,
                    first.y * 0.75 + second.y * 0.25
                });
                smoothed.push_back({
                    first.x * 0.25 + second.x * 0.75,
                    first.y * 0.25 + second.y * 0.75
                });
            }
            smoothed.push_back(points.back());
        }
        points = std::move(smoothed);
    }
    if (closed && !points.empty())
    {
        points.push_back(points.front());
    }
    return points;
}

// The shared, subtle part of every mesh builder in this file: turn a soup
// of grid edges into however many disconnected paths it traces out to
// (walking each one by always continuing onto whichever unvisited incident
// edge keeps the straightest course), simplified down to the points that
// actually matter. `onPath` is called once per traced path with at least 2
// points, in raw GRID coordinates (the same space `edges` themselves are
// in -- callers normalize to map UV and/or smooth on their own terms).
// Exists so BuildRiverRibbonMesh can reuse this exact tracing/simplifying
// logic while replacing what TraceEdges itself does AFTER it (smoothing +
// centreline-segment emission) with its own CPU-side ribbon construction --
// see that function's own comment for why it needs a different path from
// here on.
template <typename PathCallback>
void TraceEdgesRaw(
    const std::vector<GridEdge>& edges,
    std::uint32_t coordinateWidth,
    std::uint32_t coordinateHeight,
    float simplificationPixels,
    float coordinateScale,
    const PathCallback& onPath
)
{
    if (edges.empty() || coordinateWidth == 0 || coordinateHeight == 0)
    {
        return;
    }

    const std::uint32_t stride = coordinateWidth + 1u;
    std::vector<EdgeReference> references;
    references.reserve(edges.size() * 2u);
    for (std::uint32_t at = 0; at < edges.size(); ++at)
    {
        references.push_back({NodeKey(edges[at].first, stride),
                              edges[at].group, at});
        references.push_back({NodeKey(edges[at].second, stride),
                              edges[at].group, at});
    }
    std::sort(references.begin(), references.end(), ReferenceLess);

    const auto incident = [&](std::uint32_t group, const GridPoint& point)
    {
        const EdgeReference key{NodeKey(point, stride), group, 0u};
        const auto first = std::lower_bound(
            references.begin(), references.end(), key, ReferenceLess);
        EdgeReference after = key;
        after.edge = std::numeric_limits<std::uint32_t>::max();
        const auto last = std::upper_bound(
            first, references.end(), after, ReferenceLess);
        return std::make_pair(first, last);
    };

    std::vector<std::uint8_t> visited(edges.size(), 0u);
    std::vector<GridPoint> path;
    const auto trace = [&](std::uint32_t firstEdgeIndex)
    {
        if (visited[firstEdgeIndex] != 0u)
        {
            return;
        }
        const GridEdge& firstEdge = edges[firstEdgeIndex];
        const auto firstDegree = incident(firstEdge.group, firstEdge.first);
        GridPoint point = (firstDegree.second - firstDegree.first) == 2
            ? firstEdge.second
            : firstEdge.first;
        std::uint32_t edgeIndex = firstEdgeIndex;
        path.clear();
        path.push_back(point);

        while (visited[edgeIndex] == 0u)
        {
            visited[edgeIndex] = 1u;
            const GridEdge& edge = edges[edgeIndex];
            point = edge.first == point ? edge.second : edge.first;
            path.push_back(point);

            const auto range = incident(edge.group, point);
            std::uint32_t next = std::numeric_limits<std::uint32_t>::max();
            double bestContinuation = -2.0;
            const GridPoint& previousPoint = path[path.size() - 2u];
            const double incomingX = static_cast<double>(point.x)
                - static_cast<double>(previousPoint.x);
            const double incomingY = static_cast<double>(point.y)
                - static_cast<double>(previousPoint.y);
            const double incomingLength = std::sqrt(
                incomingX * incomingX + incomingY * incomingY);
            for (auto at = range.first; at != range.second; ++at)
            {
                if (visited[at->edge] != 0u)
                {
                    continue;
                }
                const GridEdge& candidate = edges[at->edge];
                const GridPoint& other = candidate.first == point
                    ? candidate.second
                    : candidate.first;
                const double outgoingX = static_cast<double>(other.x)
                    - static_cast<double>(point.x);
                const double outgoingY = static_cast<double>(other.y)
                    - static_cast<double>(point.y);
                const double outgoingLength = std::sqrt(
                    outgoingX * outgoingX + outgoingY * outgoingY);
                const double continuation = incomingLength > 0.0
                        && outgoingLength > 0.0
                    ? (incomingX * outgoingX + incomingY * outgoingY)
                        / (incomingLength * outgoingLength)
                    : -2.0;
                if (continuation > bestContinuation
                    || (continuation == bestContinuation
                        && at->edge < next))
                {
                    bestContinuation = continuation;
                    next = at->edge;
                }
            }
            if (next == std::numeric_limits<std::uint32_t>::max())
            {
                break;
            }
            edgeIndex = next;
        }

        const std::vector<GridPoint> simplified = Simplify(
            path,
            static_cast<double>(simplificationPixels * coordinateScale)
        );
        if (simplified.size() < 2u)
        {
            return;
        }
        onPath(simplified, firstEdge.group);
    };

    for (std::uint32_t edgeIndex = 0; edgeIndex < edges.size(); ++edgeIndex)
    {
        const GridEdge& edge = edges[edgeIndex];
        const auto firstRange = incident(edge.group, edge.first);
        const auto secondRange = incident(edge.group, edge.second);
        if ((firstRange.second - firstRange.first) != 2
            || (secondRange.second - secondRange.first) != 2)
        {
            trace(edgeIndex);
        }
    }
    for (std::uint32_t edgeIndex = 0; edgeIndex < edges.size(); ++edgeIndex)
    {
        trace(edgeIndex);
    }
}

MapLineMesh TraceEdges(
    const std::vector<GridEdge>& edges,
    std::uint32_t coordinateWidth,
    std::uint32_t coordinateHeight,
    float simplificationPixels,
    float coordinateScale,
    std::uint32_t smoothingIterations
)
{
    MapLineMesh mesh;
    TraceEdgesRaw(
        edges, coordinateWidth, coordinateHeight, simplificationPixels,
        coordinateScale,
        [&](const std::vector<GridPoint>& simplified, std::uint32_t group)
        {
            const std::vector<CurvePoint> smoothed =
                SmoothPath(simplified, smoothingIterations);
            if (smoothed.size() < 2u)
            {
                return;
            }
            // Cumulative arc length along THIS traced path, in the source
            // raster's own pixel units (smoothed points are still in that
            // space here, pre-UV-normalization). Starts at 0 for every
            // path -- i.e. at the start of every disconnected contour or
            // branch -- and only ever grows, so a segment's secondDistance
            // always equals the next segment's firstDistance. That
            // continuity is what lets a renderer texture along the whole
            // path without a seam at every simplified/smoothed
            // sub-segment.
            double cumulativeDistance = 0.0;
            for (std::size_t at = 1u; at < smoothed.size(); ++at)
            {
                if (smoothed[at - 1u].x == smoothed[at].x
                    && smoothed[at - 1u].y == smoothed[at].y)
                {
                    continue;
                }
                const bool closed = smoothed.front().x == smoothed.back().x
                    && smoothed.front().y == smoothed.back().y;
                const CurvePoint& previous = at > 1u
                    ? smoothed[at - 2u]
                    : (closed && smoothed.size() > 2u
                        ? smoothed[smoothed.size() - 2u]
                        : smoothed[at - 1u]);
                const CurvePoint& next = at + 1u < smoothed.size()
                    ? smoothed[at + 1u]
                    : (closed && smoothed.size() > 2u
                        ? smoothed[1u]
                        : smoothed[at]);
                const auto mapPoint = [&](const CurvePoint& point)
                {
                    return MapLinePoint{
                        static_cast<float>(point.x)
                            / static_cast<float>(coordinateWidth),
                        static_cast<float>(point.y)
                            / static_cast<float>(coordinateHeight)
                    };
                };
                const double stepX = smoothed[at].x - smoothed[at - 1u].x;
                const double stepY = smoothed[at].y - smoothed[at - 1u].y;
                const float firstDistance =
                    static_cast<float>(cumulativeDistance);
                cumulativeDistance +=
                    std::sqrt(stepX * stepX + stepY * stepY);
                const float secondDistance =
                    static_cast<float>(cumulativeDistance);
                MapLineSegment segment{
                    mapPoint(smoothed[at - 1u]),
                    mapPoint(smoothed[at]),
                    mapPoint(previous),
                    mapPoint(next)
                };
                segment.firstDistance = firstDistance;
                segment.secondDistance = secondDistance;
                segment.group = group;
                mesh.segments.push_back(segment);
            }
        });
    return mesh;
}

bool ValidSize(std::size_t size, std::uint32_t width, std::uint32_t height)
    noexcept
{
    return width != 0u && height != 0u
        && size == static_cast<std::size_t>(width) * height;
}

// Canonical topology invokes this exactly once for land adjacency and once
// for the binary coastline. Province/Region/Country projections only filter
// those resulting segments; they never simplify or smooth a second time.
constexpr float kBoundarySimplificationPixels = 0.75f;
constexpr std::uint32_t kBoundarySmoothingIterations = 2u;

MapLineMesh TraceTopologyEdges(
    const MapBoundaryTopology& topology,
    const std::vector<GridEdge>& edges,
    std::uint32_t smoothingIterations
)
{
    return TraceEdges(
        edges,
        topology.width,
        topology.height,
        kBoundarySimplificationPixels,
        1.0f,
        smoothingIterations
    );
}

}

MapBoundaryBuildCounts GetThreadMapBoundaryBuildCounts() noexcept
{
    return boundaryBuildCounts;
}

MapBoundaryTopology BuildMapBoundaryTopology(
    const std::vector<std::uint16_t>& provinceIndices,
    const std::vector<std::uint8_t>& terrainCategories,
    const std::vector<std::uint8_t>& inlandWaterValues,
    std::uint32_t width,
    std::uint32_t height,
    std::uint32_t waterCategory
)
{
    ++boundaryBuildCounts.topology;
    if (!ValidSize(provinceIndices.size(), width, height))
    {
        return {};
    }

    MapBoundaryTopology topology;
    topology.width = width;
    topology.height = height;
    topology.surfaceProvinceIndices = provinceIndices;
    topology.surfaceKinds.assign(
        provinceIndices.size(),
        static_cast<std::uint8_t>(MapSurfaceKind::Land));

    const bool hasTerrain = ValidSize(
        terrainCategories.size(), width, height)
        && waterCategory <= 0xFFu;
    const bool hasInlandWater = ValidSize(
        inlandWaterValues.size(), width, height);
    std::uint16_t greatestProvince = 0u;
    for (const std::uint16_t province : provinceIndices)
    {
        greatestProvince = std::max(greatestProvince, province);
    }
    std::vector<std::uint32_t> waterVotes(
        static_cast<std::size_t>(greatestProvince) + 1u, 0u);
    std::vector<std::uint32_t> landVotes(
        static_cast<std::size_t>(greatestProvince) + 1u, 0u);

    for (std::size_t at = 0u; at < provinceIndices.size(); ++at)
    {
        MapSurfaceKind kind = MapSurfaceKind::Land;
        if (hasInlandWater && (inlandWaterValues[at] & 0x02u) != 0u)
        {
            kind = MapSurfaceKind::InlandWater;
        }
        else if (hasTerrain
            && terrainCategories[at]
                == static_cast<std::uint8_t>(waterCategory))
        {
            kind = MapSurfaceKind::OpenWater;
        }
        topology.surfaceKinds[at] = static_cast<std::uint8_t>(kind);
        const std::uint16_t province = provinceIndices[at];
        if (province == 0u)
        {
            continue;
        }
        if (kind == MapSurfaceKind::Land)
        {
            ++landVotes[province];
        }
        else
        {
            ++waterVotes[province];
        }
    }

    for (std::size_t at = 0u; at < provinceIndices.size(); ++at)
    {
        const std::uint16_t province = provinceIndices[at];
        MapSurfaceKind kind = static_cast<MapSurfaceKind>(
            topology.surfaceKinds[at]);
        if (kind == MapSurfaceKind::Land
            && province != 0u
            && waterVotes[province] > landVotes[province])
        {
            kind = MapSurfaceKind::OpenWater;
            topology.surfaceKinds[at] = static_cast<std::uint8_t>(kind);
        }
        if (kind != MapSurfaceKind::Land)
        {
            topology.surfaceProvinceIndices[at] = 0u;
        }
    }

    topology.edges.reserve(provinceIndices.size() / 8u);
    const auto appendEdge = [&](std::uint32_t firstX,
                                std::uint32_t firstY,
                                std::uint32_t secondX,
                                std::uint32_t secondY,
                                std::size_t firstAt,
                                std::size_t secondAt)
    {
        const std::uint16_t firstProvince =
            topology.surfaceProvinceIndices[firstAt];
        const std::uint16_t secondProvince =
            topology.surfaceProvinceIndices[secondAt];
        const MapSurfaceKind firstSurface = static_cast<MapSurfaceKind>(
            topology.surfaceKinds[firstAt]);
        const MapSurfaceKind secondSurface = static_cast<MapSurfaceKind>(
            topology.surfaceKinds[secondAt]);
        const bool firstLand = firstSurface == MapSurfaceKind::Land;
        const bool secondLand = secondSurface == MapSurfaceKind::Land;
        if (firstLand == secondLand
            && (!firstLand || firstProvince == secondProvince))
        {
            return;
        }
        topology.edges.push_back({
            firstX, firstY, secondX, secondY,
            firstProvince, secondProvince, firstSurface, secondSurface
        });
    };

    for (std::uint32_t y = 0u; y < height; ++y)
    {
        const std::size_t row = static_cast<std::size_t>(y) * width;
        for (std::uint32_t x = 1u; x < width; ++x)
        {
            appendEdge(
                x, y, x, y + 1u,
                row + x - 1u, row + x);
        }
    }
    for (std::uint32_t y = 1u; y < height; ++y)
    {
        const std::size_t upper = static_cast<std::size_t>(y - 1u) * width;
        const std::size_t lower = static_cast<std::size_t>(y) * width;
        for (std::uint32_t x = 0u; x < width; ++x)
        {
            appendEdge(
                x, y, x + 1u, y,
                upper + x, lower + x);
        }
    }
    std::vector<GridEdge> landEdges;
    std::vector<GridEdge> coastEdges;
    landEdges.reserve(topology.edges.size());
    coastEdges.reserve(topology.edges.size() / 4u);
    for (const MapBoundaryEdge& edge : topology.edges)
    {
        const bool firstLand = edge.firstSurface == MapSurfaceKind::Land;
        const bool secondLand = edge.secondSurface == MapSurfaceKind::Land;
        if (firstLand && secondLand)
        {
            landEdges.push_back({
                {edge.firstX, edge.firstY},
                {edge.secondX, edge.secondY},
                PairKey(edge.firstProvince, edge.secondProvince)
            });
        }
        else if (firstLand != secondLand)
        {
            coastEdges.push_back({
                {edge.firstX, edge.firstY},
                {edge.secondX, edge.secondY},
                1u
            });
        }
    }
    topology.landBoundaryLines = TraceTopologyEdges(topology, landEdges, 0u);
    topology.coastlineLines = TraceTopologyEdges(
        topology, coastEdges, kBoundarySmoothingIterations);
    return topology;
}

MapBoundaryLookupRaster BuildMapBoundaryLookupRaster(
    const MapBoundaryTopology& topology,
    const std::vector<std::uint16_t>& regionGroupsByProvinceIndex,
    const std::vector<std::uint16_t>& countryGroupsByProvinceIndex
)
{
    ++boundaryBuildCounts.lookup;
    if (topology.Empty()
        || !ValidSize(
            topology.surfaceKinds.size(), topology.width, topology.height))
    {
        return {};
    }

    MapBoundaryLookupRaster result;
    result.width = topology.width;
    result.height = topology.height;
    result.packedMasks.assign(
        static_cast<std::size_t>(topology.width) * topology.height, 0u);

    const auto groupFor = [](
        const std::vector<std::uint16_t>& groups,
        std::uint16_t province) -> std::uint16_t
    {
        return province < groups.size() ? groups[province] : 0u;
    };
    const auto isLand = [&](std::size_t at)
    {
        return static_cast<MapSurfaceKind>(topology.surfaceKinds[at])
            == MapSurfaceKind::Land;
    };
    const auto appendDirection = [&](
        std::size_t at,
        std::size_t neighbour,
        std::uint16_t direction)
    {
        if (!isLand(at) || !isLand(neighbour))
        {
            return;
        }
        const std::uint16_t province =
            topology.surfaceProvinceIndices[at];
        const std::uint16_t other =
            topology.surfaceProvinceIndices[neighbour];
        if (province == 0u || other == 0u || province == other)
        {
            return;
        }

        std::uint16_t packed = direction;
        const std::uint16_t region =
            groupFor(regionGroupsByProvinceIndex, province);
        const std::uint16_t otherRegion =
            groupFor(regionGroupsByProvinceIndex, other);
        if (region != 0u && otherRegion != 0u && region != otherRegion)
        {
            packed |= static_cast<std::uint16_t>(direction << 4u);
        }
        const std::uint16_t country =
            groupFor(countryGroupsByProvinceIndex, province);
        const std::uint16_t otherCountry =
            groupFor(countryGroupsByProvinceIndex, other);
        if (country != 0u && otherCountry != 0u && country != otherCountry)
        {
            packed |= static_cast<std::uint16_t>(direction << 8u);
        }
        result.packedMasks[at] |= packed;
    };

    for (std::uint32_t y = 0u; y < topology.height; ++y)
    {
        const std::size_t row = static_cast<std::size_t>(y) * topology.width;
        for (std::uint32_t x = 0u; x < topology.width; ++x)
        {
            const std::size_t at = row + x;
            const std::uint32_t rightX = x + 1u == topology.width
                ? 0u : x + 1u;
            const std::uint32_t leftX = x == 0u
                ? topology.width - 1u : x - 1u;
            appendDirection(at, row + rightX, 0x1u);
            appendDirection(at, row + leftX, 0x2u);
            if (y != 0u)
            {
                appendDirection(at, at - topology.width, 0x4u);
            }
            if (y + 1u != topology.height)
            {
                appendDirection(at, at + topology.width, 0x8u);
            }
        }
    }
    return result;
}

MapLineMesh BuildProvinceBoundaryMesh(const MapBoundaryTopology& topology)
{
    if (topology.Empty())
    {
        return {};
    }
    return topology.landBoundaryLines;
}

MapLineMesh BuildGroupedBoundaryMesh(
    const MapBoundaryTopology& topology,
    const std::vector<std::uint16_t>& groupsByProvinceIndex
)
{
    if (topology.Empty() || groupsByProvinceIndex.empty())
    {
        return {};
    }
    MapLineMesh result;
    result.segments.reserve(topology.landBoundaryLines.segments.size() / 4u);
    for (const MapLineSegment& segment : topology.landBoundaryLines.segments)
    {
        const std::uint16_t firstProvince = static_cast<std::uint16_t>(
            segment.group & 0xFFFFu);
        const std::uint16_t secondProvince = static_cast<std::uint16_t>(
            segment.group >> 16u);
        if (firstProvince >= groupsByProvinceIndex.size()
            || secondProvince >= groupsByProvinceIndex.size())
        {
            continue;
        }
        const std::uint16_t firstGroup =
            groupsByProvinceIndex[firstProvince];
        const std::uint16_t secondGroup =
            groupsByProvinceIndex[secondProvince];
        if (firstGroup == 0u || secondGroup == 0u
            || firstGroup == secondGroup)
        {
            continue;
        }
        result.segments.push_back(segment);
    }
    return result;
}

MapLineMesh ExcludeGroupedBoundaryMesh(
    const MapLineMesh& boundaries,
    const std::vector<std::uint16_t>& groupsByProvinceIndex
)
{
    if (boundaries.Empty() || groupsByProvinceIndex.empty())
    {
        return boundaries;
    }
    MapLineMesh result;
    result.segments.reserve(boundaries.segments.size());
    for (const MapLineSegment& segment : boundaries.segments)
    {
        const std::uint16_t firstProvince = static_cast<std::uint16_t>(
            segment.group & 0xFFFFu);
        const std::uint16_t secondProvince = static_cast<std::uint16_t>(
            segment.group >> 16u);
        if (firstProvince < groupsByProvinceIndex.size()
            && secondProvince < groupsByProvinceIndex.size())
        {
            const std::uint16_t firstGroup =
                groupsByProvinceIndex[firstProvince];
            const std::uint16_t secondGroup =
                groupsByProvinceIndex[secondProvince];
            if (firstGroup != 0u && secondGroup != 0u
                && firstGroup != secondGroup)
            {
                continue;
            }
        }
        result.segments.push_back(segment);
    }
    return result;
}

MapLineMesh ExcludeGroupedBoundaryMesh(
    MapLineMesh&& boundaries,
    const std::vector<std::uint16_t>& groupsByProvinceIndex
)
{
    if (!groupsByProvinceIndex.empty())
    {
        const auto excluded = [&](const MapLineSegment& segment)
        {
            const std::uint16_t firstProvince = static_cast<std::uint16_t>(
                segment.group & 0xFFFFu);
            const std::uint16_t secondProvince = static_cast<std::uint16_t>(
                segment.group >> 16u);
            return firstProvince < groupsByProvinceIndex.size()
                && secondProvince < groupsByProvinceIndex.size()
                && groupsByProvinceIndex[firstProvince] != 0u
                && groupsByProvinceIndex[secondProvince] != 0u
                && groupsByProvinceIndex[firstProvince]
                    != groupsByProvinceIndex[secondProvince];
        };
        boundaries.segments.erase(
            std::remove_if(boundaries.segments.begin(),
                boundaries.segments.end(), excluded),
            boundaries.segments.end());
    }
    return std::move(boundaries);
}

MapLineMesh BuildCoastlineBoundaryMesh(const MapBoundaryTopology& topology)
{
    if (topology.Empty())
    {
        return {};
    }
    return topology.coastlineLines;
}

MapLineMesh BuildCategoricalBoundaryMesh(
    const std::vector<std::uint16_t>& values,
    std::uint32_t width,
    std::uint32_t height,
    float simplificationPixels,
    bool includeZeroBoundary,
    std::uint32_t smoothingIterations
)
{
    if (!ValidSize(values.size(), width, height))
    {
        return {};
    }
    std::vector<GridEdge> edges;
    edges.reserve(values.size() / 8u);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        const std::size_t row = static_cast<std::size_t>(y) * width;
        for (std::uint32_t x = 1; x < width; ++x)
        {
            const std::uint16_t left = values[row + x - 1u];
            const std::uint16_t right = values[row + x];
            if (left != right
                && (includeZeroBoundary || (left != 0u && right != 0u)))
            {
                edges.push_back({{x, y}, {x, y + 1u}, PairKey(left, right)});
            }
        }
    }
    for (std::uint32_t y = 1; y < height; ++y)
    {
        const std::size_t upper = static_cast<std::size_t>(y - 1u) * width;
        const std::size_t lower = static_cast<std::size_t>(y) * width;
        for (std::uint32_t x = 0; x < width; ++x)
        {
            const std::uint16_t top = values[upper + x];
            const std::uint16_t bottom = values[lower + x];
            if (top != bottom
                && (includeZeroBoundary || (top != 0u && bottom != 0u)))
            {
                edges.push_back({{x, y}, {x + 1u, y}, PairKey(top, bottom)});
            }
        }
    }
    return TraceEdges(
        edges,
        width,
        height,
        simplificationPixels,
        1.0f,
        smoothingIterations
    );
}

MapLineMesh BuildMaskBoundaryMesh(
    const std::vector<std::uint8_t>& values,
    std::uint32_t width,
    std::uint32_t height,
    float simplificationPixels
)
{
    if (!ValidSize(values.size(), width, height))
    {
        return {};
    }
    std::vector<std::uint16_t> categories(values.size(), 0u);
    for (std::size_t at = 0; at < values.size(); ++at)
    {
        categories[at] = values[at] == 0u ? 0u : 1u;
    }
    return BuildCategoricalBoundaryMesh(
        categories, width, height, simplificationPixels, true, 2u);
}

MapLineRibbonMesh BuildMapLineRibbonMesh(
    const MapLineMesh& centreLines,
    std::uint32_t width,
    std::uint32_t height,
    bool endCaps
)
{
    MapLineRibbonMesh mesh;
    AppendMapLineRibbonMesh(centreLines, width, height,
        0u, centreLines.segments.size(), mesh, endCaps);
    return mesh;
}

void AppendMapLineRibbonMesh(
    const MapLineMesh& centreLines,
    std::uint32_t width,
    std::uint32_t height,
    std::size_t firstSegment,
    std::size_t segmentCount,
    MapLineRibbonMesh& mesh,
    bool endCaps
)
{
    if (firstSegment >= centreLines.segments.size()
        || segmentCount == 0u || width == 0u || height == 0u)
    {
        return;
    }
    segmentCount = std::min(
        segmentCount, centreLines.segments.size() - firstSegment);
    if (segmentCount > (mesh.vertices.max_size() - mesh.vertices.size()) / 6u)
    {
        throw std::length_error("map line ribbon exceeds vertex capacity");
    }

    struct Vector
    {
        double x = 0.0;
        double y = 0.0;
    };
    const auto pixelPoint = [&](const MapLinePoint& point)
    {
        return Vector{
            static_cast<double>(point.u) * width,
            static_cast<double>(point.v) * height
        };
    };
    const auto unwrapNear = [&](Vector point, const Vector& reference)
    {
        const double period = static_cast<double>(width);
        point.x += std::round((reference.x - point.x) / period) * period;
        return point;
    };
    const auto direction = [](const Vector& first, const Vector& second)
    {
        const double dx = second.x - first.x;
        const double dy = second.y - first.y;
        const double length = std::sqrt(dx * dx + dy * dy);
        return length > 1e-8
            ? Vector{dx / length, dy / length}
            : Vector{};
    };
    const auto joinedNormal = [](const Vector& firstTangent,
                                 const Vector& secondTangent)
    {
        const Vector firstNormal{-firstTangent.y, firstTangent.x};
        const Vector secondNormal{-secondTangent.y, secondTangent.x};
        const Vector sum{
            firstNormal.x + secondNormal.x,
            firstNormal.y + secondNormal.y
        };
        const double sumLength = std::sqrt(sum.x * sum.x + sum.y * sum.y);
        if (sumLength < 1e-6)
        {
            return secondNormal;
        }
        const Vector join{sum.x / sumLength, sum.y / sumLength};
        const double denominator = std::max(
            std::abs(join.x * secondNormal.x
                     + join.y * secondNormal.y),
            0.35);
        const double scale = std::min(1.0 / denominator, 2.0);
        return Vector{join.x * scale, join.y * scale};
    };
    const auto samePoint = [](const Vector& first, const Vector& second)
    {
        const double dx = first.x - second.x;
        const double dy = first.y - second.y;
        return dx * dx + dy * dy < 1e-8;
    };

    mesh.vertices.reserve(mesh.vertices.size() + segmentCount * 6u);
    for (std::size_t segmentAt = firstSegment;
         segmentAt < firstSegment + segmentCount; ++segmentAt)
    {
        const MapLineSegment& segment = centreLines.segments[segmentAt];
        const Vector first = pixelPoint(segment.first);
        const Vector second = unwrapNear(pixelPoint(segment.second), first);
        const Vector previous = unwrapNear(
            pixelPoint(segment.previous), first);
        const Vector next = unwrapNear(pixelPoint(segment.next), second);
        const Vector tangent = direction(first, second);
        if (tangent.x == 0.0 && tangent.y == 0.0)
        {
            continue;
        }

        const bool startsHere = samePoint(previous, first);
        const bool endsHere = samePoint(next, second);
        const Vector firstTangent = startsHere
            ? tangent
            : direction(previous, first);
        const Vector nextTangent = endsHere
            ? tangent
            : direction(second, next);
        const Vector firstNormal = joinedNormal(firstTangent, tangent);
        const Vector secondNormal = joinedNormal(tangent, nextTangent);
        const Vector noCap{};
        const Vector firstCap = endCaps && startsHere ? tangent : noCap;
        const Vector secondCap = endCaps && endsHere ? tangent : noCap;

        const auto vertex = [&segment](const MapLinePoint& point,
                               const Vector& normal,
                               const Vector& capTangent,
                               float side,
                               float cap,
                               float distance)
        {
            return MapLineRibbonVertex{
                point.u,
                point.v,
                static_cast<float>(normal.x),
                static_cast<float>(normal.y),
                static_cast<float>(capTangent.x),
                static_cast<float>(capTangent.y),
                side,
                cap,
                distance,
                segment.first.u
            };
        };
        const MapLineRibbonVertex firstLeft = vertex(
            segment.first, firstNormal, firstCap, 0.0f,
            endCaps && startsHere ? -1.0f : 0.0f, segment.firstDistance);
        const MapLineRibbonVertex firstRight = vertex(
            segment.first, firstNormal, firstCap, 1.0f,
            endCaps && startsHere ? -1.0f : 0.0f, segment.firstDistance);
        const MapLineRibbonVertex secondLeft = vertex(
            segment.second, secondNormal, secondCap, 0.0f,
            endCaps && endsHere ? 1.0f : 0.0f, segment.secondDistance);
        const MapLineRibbonVertex secondRight = vertex(
            segment.second, secondNormal, secondCap, 1.0f,
            endCaps && endsHere ? 1.0f : 0.0f, segment.secondDistance);

        mesh.vertices.push_back(firstLeft);
        mesh.vertices.push_back(firstRight);
        mesh.vertices.push_back(secondLeft);
        mesh.vertices.push_back(secondLeft);
        mesh.vertices.push_back(firstRight);
        mesh.vertices.push_back(secondRight);
    }
}

namespace {

template <typename Mesh>
void ReserveCoverageVertices(Mesh& mesh, std::size_t segmentCount)
{
    if (segmentCount > mesh.vertices.max_size() / 6u)
    {
        throw std::length_error("map coverage exceeds vertex capacity");
    }
    mesh.vertices.reserve(segmentCount * 6u);
}

template <typename Mesh, typename Convert, typename Consume>
void BuildCoverageBatches(
    const MapLineMesh& centreLines,
    std::uint32_t width,
    std::uint32_t height,
    bool endCaps,
    std::size_t segmentBatchSize,
    const Convert& convert,
    const Consume& consume)
{
    if (centreLines.Empty() || width == 0u || height == 0u || segmentBatchSize == 0u)
    {
        return;
    }
    Mesh batch;
    ReserveCoverageVertices(batch, std::min(segmentBatchSize, centreLines.segments.size()));
    MapLineRibbonMesh ribbon;
    ribbon.vertices.reserve(6u);
    std::size_t ribbonSegment = 0u;
    for (std::size_t first = 0u; first < centreLines.segments.size();)
    {
        batch.vertices.clear();
        const std::size_t count = std::min(segmentBatchSize, centreLines.segments.size() - first);
        std::size_t consumed = 0u;
        for (; consumed < count; ++consumed)
        {
            ribbon.vertices.clear();
            while (ribbon.Empty() && ribbonSegment < centreLines.segments.size())
            {
                AppendMapLineRibbonMesh(centreLines, width, height,
                    ribbonSegment, 1u, ribbon, endCaps);
                ++ribbonSegment;
            }
            if (ribbon.Empty())
            {
                break;
            }
            convert(centreLines.segments[first + consumed], ribbon, batch);
        }
        if (consumed == 0u)
        {
            break;
        }
        consume(first, consumed, batch);
        first += consumed;
        if (consumed < count)
        {
            break;
        }
    }
}

}

MapCoastlineRibbonMesh BuildCoastlineCoverageRibbonMesh(
    const MapBoundaryTopology& topology
)
{
    MapCoastlineRibbonMesh result;
    if (!topology.Empty())
    {
        ReserveCoverageVertices(result, topology.coastlineLines.segments.size());
    }
    BuildCoastlineCoverageRibbonBatches(topology, kMapLineRibbonBatchSegments,
        [&](std::size_t, std::size_t, const MapCoastlineRibbonMesh& batch)
        {
            result.vertices.insert(result.vertices.end(), batch.vertices.begin(), batch.vertices.end());
        });
    return result;
}

void BuildCoastlineCoverageRibbonBatches(
    const MapBoundaryTopology& topology,
    std::size_t segmentBatchSize,
    const MapCoastlineRibbonBatchConsumer& consume
)
{
    ++boundaryBuildCounts.coastlineCoverage;
    if (topology.Empty())
    {
        return;
    }

    struct SurfaceSample
    {
        MapSurfaceKind kind = MapSurfaceKind::Land;
        std::uint16_t province = 0u;
    };
    const auto sample = [&](double x, double y)
    {
        const std::int64_t width = static_cast<std::int64_t>(topology.width);
        std::int64_t pixelX = static_cast<std::int64_t>(std::floor(x));
        pixelX = ((pixelX % width) + width) % width;
        const std::int64_t pixelY = std::clamp<std::int64_t>(
            static_cast<std::int64_t>(std::floor(y)),
            0,
            static_cast<std::int64_t>(topology.height) - 1);
        const std::size_t at = static_cast<std::size_t>(pixelY)
            * topology.width + static_cast<std::size_t>(pixelX);
        return SurfaceSample{
            static_cast<MapSurfaceKind>(topology.surfaceKinds[at]),
            topology.surfaceProvinceIndices[at]
        };
    };

    const auto convert = [&](const MapLineSegment& segment,
                             const MapLineRibbonMesh& ribbon,
                             MapCoastlineRibbonMesh& result)
    {
        double firstX = static_cast<double>(segment.first.u) * topology.width;
        const double firstY =
            static_cast<double>(segment.first.v) * topology.height;
        double secondX =
            static_cast<double>(segment.second.u) * topology.width;
        const double secondY =
            static_cast<double>(segment.second.v) * topology.height;
        const double period = static_cast<double>(topology.width);
        secondX += std::round((firstX - secondX) / period) * period;
        const double deltaX = secondX - firstX;
        const double deltaY = secondY - firstY;
        const double length = std::sqrt(
            deltaX * deltaX + deltaY * deltaY);
        if (length <= 1e-8)
        {
            return;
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
                const SurfaceSample positive = sample(
                    centreX + normalX * distance,
                    centreY + normalY * distance);
                const SurfaceSample negative = sample(
                    centreX - normalX * distance,
                    centreY - normalY * distance);
                const bool positiveLand =
                    positive.kind == MapSurfaceKind::Land;
                const bool negativeLand =
                    negative.kind == MapSurfaceKind::Land;
                if (positiveLand == negativeLand)
                {
                    continue;
                }
                landOnPositive = positiveLand;
                land = positiveLand ? positive : negative;
                water = positiveLand ? negative : positive;
                resolved = true;
                break;
            }
            if (resolved)
            {
                break;
            }
        }
        if (!resolved)
        {
            const SurfaceSample positive = sample(
                middleX + normalX, middleY + normalY);
            const SurfaceSample negative = sample(
                middleX - normalX, middleY - normalY);
            landOnPositive = positive.kind == MapSurfaceKind::Land;
            land = landOnPositive ? positive : negative;
            water = landOnPositive ? negative : positive;
        }

        for (std::size_t local = 0u; local < 6u; ++local)
        {
            const MapLineRibbonVertex& source = ribbon.vertices[local];
            const float landCoverage = landOnPositive
                ? source.side
                : 1.0f - source.side;
            result.vertices.push_back({
                source.u,
                source.v,
                source.normalU,
                source.normalV,
                source.tangentU,
                source.tangentV,
                source.side,
                source.cap,
                landCoverage,
                static_cast<float>(land.province),
                static_cast<float>(water.kind),
                source.wrapAnchorU
            });
        }
    };
    BuildCoverageBatches<MapCoastlineRibbonMesh>(topology.coastlineLines,
        topology.width, topology.height, true, segmentBatchSize, convert, consume);
}

MapProvinceCoverageRibbonMesh BuildProvinceCoverageRibbonMesh(
    const MapBoundaryTopology& topology
)
{
    MapProvinceCoverageRibbonMesh result;
    if (!topology.Empty())
    {
        ReserveCoverageVertices(result, topology.landBoundaryLines.segments.size());
    }
    BuildProvinceCoverageRibbonBatches(topology, kMapLineRibbonBatchSegments,
        [&](std::size_t, std::size_t, const MapProvinceCoverageRibbonMesh& batch)
        {
            result.vertices.insert(result.vertices.end(), batch.vertices.begin(), batch.vertices.end());
        });
    return result;
}

void BuildProvinceCoverageRibbonBatches(
    const MapBoundaryTopology& topology,
    std::size_t segmentBatchSize,
    const MapProvinceCoverageRibbonBatchConsumer& consume
)
{
    ++boundaryBuildCounts.provinceCoverage;
    if (topology.Empty())
    {
        return;
    }

    const auto sampleProvince = [&](double x, double y)
    {
        const std::int64_t width = static_cast<std::int64_t>(topology.width);
        std::int64_t pixelX = static_cast<std::int64_t>(std::floor(x));
        pixelX = ((pixelX % width) + width) % width;
        const std::int64_t pixelY = std::clamp<std::int64_t>(
            static_cast<std::int64_t>(std::floor(y)),
            0,
            static_cast<std::int64_t>(topology.height) - 1);
        const std::size_t at = static_cast<std::size_t>(pixelY)
            * topology.width + static_cast<std::size_t>(pixelX);
        return topology.surfaceProvinceIndices[at];
    };

    const auto convert = [&](const MapLineSegment& segment,
                             const MapLineRibbonMesh& ribbon,
                             MapProvinceCoverageRibbonMesh& result)
    {
        const std::uint16_t low = static_cast<std::uint16_t>(
            segment.group & 0xFFFFu);
        const std::uint16_t high = static_cast<std::uint16_t>(
            segment.group >> 16u);
        double firstX = static_cast<double>(segment.first.u) * topology.width;
        const double firstY =
            static_cast<double>(segment.first.v) * topology.height;
        double secondX =
            static_cast<double>(segment.second.u) * topology.width;
        const double secondY =
            static_cast<double>(segment.second.v) * topology.height;
        const double period = static_cast<double>(topology.width);
        secondX += std::round((firstX - secondX) / period) * period;
        const double deltaX = secondX - firstX;
        const double deltaY = secondY - firstY;
        const double length = std::sqrt(
            deltaX * deltaX + deltaY * deltaY);
        if (length <= 1e-8)
        {
            return;
        }

        const double normalX = -deltaY / length;
        const double normalY = deltaX / length;
        int lowOnPositiveScore = 0;
        int highOnPositiveScore = 0;
        constexpr double distances[] = {
            0.5, 0.75, 1.0, 1.5, 2.0, 3.0
        };
        constexpr double along[] = {0.5, 0.25, 0.75};
        for (const double pathPosition : along)
        {
            const double centreX = firstX + deltaX * pathPosition;
            const double centreY = firstY + deltaY * pathPosition;
            for (const double distance : distances)
            {
                const std::uint16_t positive = sampleProvince(
                    centreX + normalX * distance,
                    centreY + normalY * distance);
                const std::uint16_t negative = sampleProvince(
                    centreX - normalX * distance,
                    centreY - normalY * distance);
                if (positive == low && negative == high)
                {
                    lowOnPositiveScore += 4;
                }
                else if (positive == high && negative == low)
                {
                    highOnPositiveScore += 4;
                }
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
        const std::uint16_t negativeProvince = lowOnPositive ? high : low;
        const std::uint16_t positiveProvince = lowOnPositive ? low : high;
        for (std::size_t local = 0u; local < 6u; ++local)
        {
            const MapLineRibbonVertex& source = ribbon.vertices[local];
            result.vertices.push_back({
                source.u,
                source.v,
                source.normalU,
                source.normalV,
                source.tangentU,
                source.tangentV,
                source.side,
                source.cap,
                static_cast<float>(negativeProvince),
                static_cast<float>(positiveProvince),
                source.side,
                source.wrapAnchorU
            });
        }
    };
    BuildCoverageBatches<MapProvinceCoverageRibbonMesh>(topology.landBoundaryLines,
        topology.width, topology.height, false, segmentBatchSize, convert, consume);
}

// Zhang-Suen skeletonisation of a binary mask down to a 1-pixel-wide
// centreline, then that centreline's own edges at the half-pixel grid
// TraceEdges/TraceEdgesRaw expect (each cell split into a 2x2 sub-grid, so
// two adjacent active pixels share an edge at the midpoint between them --
// coordinateWidth/Height = width/height * 2, coordinateScale = 2.0).
// Shared between BuildThinFeatureMesh and BuildRiverRibbonMesh: a river's
// ribbon starts from exactly the same 1-pixel centreline a plain thin
// line does, only what happens to that centreline AFTER tracing differs.
std::vector<GridEdge> SkeletonizeToEdges(
    const std::vector<std::uint8_t>& values,
    std::uint32_t width,
    std::uint32_t height
)
{
    std::vector<std::uint8_t> skeleton(values.size(), 0u);
    for (std::size_t at = 0; at < values.size(); ++at)
    {
        skeleton[at] = values[at] != 0u ? 1u : 0u;
    }
    const auto active = [&](std::int32_t x, std::int32_t y)
    {
        if (x < 0 || y < 0
            || x >= static_cast<std::int32_t>(width)
            || y >= static_cast<std::int32_t>(height))
        {
            return false;
        }
        return skeleton[static_cast<std::size_t>(y) * width
                      + static_cast<std::uint32_t>(x)] != 0u;
    };

    bool changed = true;
    std::vector<std::size_t> remove;
    while (changed)
    {
        changed = false;
        for (int pass = 0; pass < 2; ++pass)
        {
            remove.clear();
            for (std::uint32_t y = 1u; y + 1u < height; ++y)
            {
                for (std::uint32_t x = 1u; x + 1u < width; ++x)
                {
                    if (!active(
                            static_cast<std::int32_t>(x),
                            static_cast<std::int32_t>(y)))
                    {
                        continue;
                    }
                    const bool neighbours[8] = {
                        active(x, y - 1u),
                        active(x + 1u, y - 1u),
                        active(x + 1u, y),
                        active(x + 1u, y + 1u),
                        active(x, y + 1u),
                        active(x - 1u, y + 1u),
                        active(x - 1u, y),
                        active(x - 1u, y - 1u)
                    };
                    std::uint32_t count = 0u;
                    std::uint32_t transitions = 0u;
                    for (std::size_t neighbour = 0u;
                         neighbour < 8u; ++neighbour)
                    {
                        count += neighbours[neighbour] ? 1u : 0u;
                        transitions += !neighbours[neighbour]
                                && neighbours[(neighbour + 1u) % 8u]
                            ? 1u
                            : 0u;
                    }
                    if (count < 2u || count > 6u || transitions != 1u)
                    {
                        continue;
                    }
                    const bool north = neighbours[0];
                    const bool east = neighbours[2];
                    const bool south = neighbours[4];
                    const bool west = neighbours[6];
                    const bool firstConstraint = pass == 0
                        ? !(north && east && south)
                        : !(north && east && west);
                    const bool secondConstraint = pass == 0
                        ? !(east && south && west)
                        : !(north && south && west);
                    if (firstConstraint && secondConstraint)
                    {
                        remove.push_back(
                            static_cast<std::size_t>(y) * width + x);
                    }
                }
            }
            if (!remove.empty())
            {
                changed = true;
                for (const std::size_t at : remove)
                {
                    skeleton[at] = 0u;
                }
            }
        }
    }

    std::vector<GridEdge> edges;
    edges.reserve(values.size() / 64u);
    const auto add = [&](std::uint32_t x, std::uint32_t y,
                         std::int32_t offsetX, std::int32_t offsetY)
    {
        const std::int32_t otherX = static_cast<std::int32_t>(x) + offsetX;
        const std::int32_t otherY = static_cast<std::int32_t>(y) + offsetY;
        if (!active(static_cast<std::int32_t>(x), static_cast<std::int32_t>(y))
            || !active(otherX, otherY))
        {
            return;
        }
        edges.push_back({
            {x * 2u + 1u, y * 2u + 1u},
            {static_cast<std::uint32_t>(otherX) * 2u + 1u,
             static_cast<std::uint32_t>(otherY) * 2u + 1u},
            1u
        });
    };
    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            add(x, y, 1, 0);
            add(x, y, 0, 1);
            if (!active(static_cast<std::int32_t>(x) + 1,
                        static_cast<std::int32_t>(y))
                && !active(static_cast<std::int32_t>(x),
                           static_cast<std::int32_t>(y) + 1))
            {
                add(x, y, 1, 1);
            }
            if (x > 0u
                && !active(static_cast<std::int32_t>(x) - 1,
                           static_cast<std::int32_t>(y))
                && !active(static_cast<std::int32_t>(x),
                           static_cast<std::int32_t>(y) + 1))
            {
                add(x, y, -1, 1);
            }
        }
    }
    return edges;
}

MapLineMesh BuildThinFeatureMesh(
    const std::vector<std::uint8_t>& values,
    std::uint32_t width,
    std::uint32_t height,
    float simplificationPixels
)
{
    if (!ValidSize(values.size(), width, height))
    {
        return {};
    }
    return TraceEdges(
        SkeletonizeToEdges(values, width, height),
        width * 2u,
        height * 2u,
        simplificationPixels,
        2.0f,
        2u
    );
}

RiverRibbonMesh BuildRiverRibbonMesh(
    const std::vector<std::uint8_t>& values,
    std::uint32_t width,
    std::uint32_t height,
    float widthRasterPixels
)
{
    RiverRibbonMesh mesh;
    if (!ValidSize(values.size(), width, height))
    {
        return mesh;
    }
    const std::vector<GridEdge> edges =
        SkeletonizeToEdges(values, width, height);
    const std::uint32_t coordinateWidth = width * 2u;
    const std::uint32_t coordinateHeight = height * 2u;
    const std::uint32_t nodeStride = coordinateWidth + 1u;
    std::vector<std::uint64_t> nodeKeys;
    nodeKeys.reserve(edges.size() * 2u);
    for (const GridEdge& edge : edges)
    {
        nodeKeys.push_back(NodeKey(edge.first, nodeStride));
        nodeKeys.push_back(NodeKey(edge.second, nodeStride));
    }
    std::sort(nodeKeys.begin(), nodeKeys.end());
    std::vector<std::uint64_t> protectedNodeKeys;
    for (std::size_t first = 0u; first < nodeKeys.size();)
    {
        std::size_t after = first + 1u;
        while (after < nodeKeys.size() && nodeKeys[after] == nodeKeys[first])
        {
            ++after;
        }
        if (after - first != 2u)
        {
            protectedNodeKeys.push_back(nodeKeys[first]);
        }
        first = after;
    }
    (void)widthRasterPixels;
    TraceEdgesRaw(
        edges, coordinateWidth, coordinateHeight, 0.0f, 2.0f,
        [&](const std::vector<GridPoint>& traced, std::uint32_t)
        {
            if (traced.size() < 2u)
            {
                return;
            }
            std::vector<CurvePoint> points;
            std::vector<std::uint8_t> protectedPoints;
            points.reserve(traced.size());
            protectedPoints.reserve(traced.size());
            for (const GridPoint& point : traced)
            {
                points.push_back({
                    static_cast<double>(point.x) * 0.5 - 0.5,
                    static_cast<double>(point.y) * 0.5 - 0.5
                });
                protectedPoints.push_back(std::binary_search(
                    protectedNodeKeys.begin(), protectedNodeKeys.end(),
                    NodeKey(point, nodeStride)) ? 1u : 0u);
            }

            const auto sampleWidth = [&](const CurvePoint& point)
            {
                const std::int32_t pixelX = std::clamp(
                    static_cast<std::int32_t>(std::lround(point.x)),
                    0,
                    static_cast<std::int32_t>(width) - 1
                );
                const std::int32_t pixelY = std::clamp(
                    static_cast<std::int32_t>(std::lround(point.y)),
                    0,
                    static_cast<std::int32_t>(height) - 1
                );
                std::uint8_t sampled = values[
                    static_cast<std::size_t>(pixelY) * width
                    + static_cast<std::uint32_t>(pixelX)
                ];
                for (std::int32_t radius = 1; sampled == 0u && radius <= 2;
                     ++radius)
                {
                    for (std::int32_t nearY = pixelY - radius;
                         nearY <= pixelY + radius; ++nearY)
                    {
                        if (nearY < 0
                            || nearY >= static_cast<std::int32_t>(height))
                        {
                            continue;
                        }
                        for (std::int32_t nearX = pixelX - radius;
                             nearX <= pixelX + radius; ++nearX)
                        {
                            if (nearX < 0
                                || nearX >= static_cast<std::int32_t>(width))
                            {
                                continue;
                            }
                            sampled = std::max(
                                sampled,
                                values[static_cast<std::size_t>(nearY) * width
                                    + static_cast<std::uint32_t>(nearX)]
                            );
                        }
                    }
                }
                return static_cast<float>(
                    std::max<std::uint8_t>(sampled, 1u)
                );
            };

            const float frontWidth = sampleWidth(points.front());
            const float backWidth = sampleWidth(points.back());
            if (backWidth < frontWidth)
            {
                std::reverse(points.begin(), points.end());
                std::reverse(protectedPoints.begin(), protectedPoints.end());
            }

            std::vector<float> widths(points.size(), 1.0f);
            for (std::size_t at = 0u; at < points.size(); ++at)
            {
                widths[at] = sampleWidth(points[at]);
            }

            const std::vector<CurvePoint> sourcePoints = points;
            constexpr std::uint32_t kSmoothingPasses = 6u;
            constexpr double kMaximumDisplacement = 0.60;
            for (std::uint32_t pass = 0u; pass < kSmoothingPasses; ++pass)
            {
                std::vector<CurvePoint> nextPoints = points;
                for (std::size_t at = 1u; at + 1u < points.size(); ++at)
                {
                    if (protectedPoints[at] != 0u)
                    {
                        continue;
                    }
                    CurvePoint candidate{
                        points[at - 1u].x * 0.25 + points[at].x * 0.5
                            + points[at + 1u].x * 0.25,
                        points[at - 1u].y * 0.25 + points[at].y * 0.5
                            + points[at + 1u].y * 0.25
                    };
                    const double displacementX =
                        candidate.x - sourcePoints[at].x;
                    const double displacementY =
                        candidate.y - sourcePoints[at].y;
                    const double displacement = std::sqrt(
                        displacementX * displacementX
                        + displacementY * displacementY);
                    if (displacement > kMaximumDisplacement)
                    {
                        const double scale =
                            kMaximumDisplacement / displacement;
                        candidate.x = sourcePoints[at].x
                            + displacementX * scale;
                        candidate.y = sourcePoints[at].y
                            + displacementY * scale;
                    }
                    nextPoints[at] = candidate;
                }
                points = std::move(nextPoints);
            }

            constexpr double kTangentScale = 0.7;
            constexpr double kFlowThird = 1.0 / 3.0;
            const std::uint32_t stripFirst =
                static_cast<std::uint32_t>(mesh.vertices.size());
            mesh.vertices.reserve(
                mesh.vertices.size() + (points.size() - 1u) * 6u);

            for (std::size_t at = 0u; at + 1u < points.size(); ++at)
            {
                const CurvePoint& first = points[at];
                const CurvePoint& second = points[at + 1u];
                const CurvePoint previous = at > 0u
                    ? points[at - 1u]
                    : CurvePoint{
                        2.0 * first.x - second.x,
                        2.0 * first.y - second.y
                    };
                const CurvePoint next = at + 2u < points.size()
                    ? points[at + 2u]
                    : CurvePoint{
                        2.0 * second.x - first.x,
                        2.0 * second.y - first.y
                    };
                const CurvePoint firstTangent{
                    kTangentScale * (second.x - previous.x),
                    kTangentScale * (second.y - previous.y)
                };
                const CurvePoint secondTangent{
                    kTangentScale * (next.x - first.x),
                    kTangentScale * (next.y - first.y)
                };

                const double firstTangentLength = std::sqrt(
                    firstTangent.x * firstTangent.x
                    + firstTangent.y * firstTangent.y);
                const double secondTangentLength = std::sqrt(
                    secondTangent.x * secondTangent.x
                    + secondTangent.y * secondTangent.y);
                double tangentDot = 1.0;
                if (firstTangentLength > 1e-9
                    && secondTangentLength > 1e-9)
                {
                    tangentDot = (
                        firstTangent.x * secondTangent.x
                        + firstTangent.y * secondTangent.y)
                        / (firstTangentLength * secondTangentLength);
                }
                const double bend = std::acos(
                    std::clamp(tangentDot, -1.0, 1.0));
                const std::uint32_t subdivisions = std::clamp(
                    2u + static_cast<std::uint32_t>(
                        std::ceil(bend * (4.0 / 3.14159265358979323846))),
                    2u,
                    6u);

                for (std::uint32_t sample = 0u;
                     sample <= subdivisions; ++sample)
                {
                    const double t = static_cast<double>(sample)
                        / static_cast<double>(subdivisions);
                    const double t2 = t * t;
                    const double t3 = t2 * t;
                    const double h00 = 2.0 * t3 - 3.0 * t2 + 1.0;
                    const double h10 = t3 - 2.0 * t2 + t;
                    const double h01 = -2.0 * t3 + 3.0 * t2;
                    const double h11 = t3 - t2;
                    const double x = h00 * first.x + h10 * firstTangent.x
                        + h01 * second.x + h11 * secondTangent.x;
                    const double y = h00 * first.y + h10 * firstTangent.y
                        + h01 * second.y + h11 * secondTangent.y;

                    const double dh00 = 6.0 * t2 - 6.0 * t;
                    const double dh10 = 3.0 * t2 - 4.0 * t + 1.0;
                    const double dh01 = -6.0 * t2 + 6.0 * t;
                    const double dh11 = 3.0 * t2 - 2.0 * t;
                    const double tangentX = dh00 * first.x
                        + dh10 * firstTangent.x + dh01 * second.x
                        + dh11 * secondTangent.x;
                    const double tangentY = dh00 * first.y
                        + dh10 * firstTangent.y + dh01 * second.y
                        + dh11 * secondTangent.y;
                    const double tangentLength = std::sqrt(
                        tangentX * tangentX + tangentY * tangentY);
                    const double normalX = tangentLength > 1e-9
                        ? -tangentY / tangentLength
                        : 0.0;
                    const double normalY = tangentLength > 1e-9
                        ? tangentX / tangentLength
                        : 1.0;
                    const float sampleT = static_cast<float>(t);
                    const float vertexWidth = widths[at]
                        + sampleT * (widths[at + 1u] - widths[at]);
                    const float baseV = at == 0u
                        ? sampleT * 0.25f
                        : 0.25f + sampleT * 0.25f;
                    const float flowV = static_cast<float>(
                        static_cast<double>(at) * (4.0 * kFlowThird)
                        + t * (4.0 * kFlowThird));

                    RiverRibbonVertex vertex;
                    vertex.u = std::clamp(
                        static_cast<float>(x) / static_cast<float>(width),
                        0.0f, 1.0f);
                    vertex.v = std::clamp(
                        static_cast<float>(y) / static_cast<float>(height),
                        0.0f, 1.0f);
                    vertex.normalU = static_cast<float>(normalX);
                    vertex.normalV = static_cast<float>(normalY);
                    vertex.baseV = baseV;
                    vertex.flowV = flowV;
                    vertex.width = vertexWidth;
                    vertex.side = 1.0f;
                    mesh.vertices.push_back(vertex);
                    vertex.side = 0.0f;
                    vertex.flowV += static_cast<float>(kFlowThird);
                    mesh.vertices.push_back(vertex);
                }
            }

            const std::uint32_t stripCount =
                static_cast<std::uint32_t>(mesh.vertices.size()) - stripFirst;
            if (stripCount >= 6u)
            {
                mesh.strips.push_back({stripFirst, stripCount});
            }
            else
            {
                mesh.vertices.resize(stripFirst);
            }
        });
    return mesh;
}

}
