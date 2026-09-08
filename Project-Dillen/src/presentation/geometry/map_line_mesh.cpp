#include "map_line_mesh.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace dillen::presentation {

namespace {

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
    if (edges.empty() || coordinateWidth == 0 || coordinateHeight == 0)
    {
        return mesh;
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
        const std::vector<CurvePoint> smoothed =
            SmoothPath(simplified, smoothingIterations);
        if (smoothed.size() < 2u)
        {
            return;
        }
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
            mesh.segments.push_back({
                mapPoint(smoothed[at - 1u]),
                mapPoint(smoothed[at]),
                mapPoint(previous),
                mapPoint(next)
            });
        }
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
    return mesh;
}

bool ValidSize(std::size_t size, std::uint32_t width, std::uint32_t height)
    noexcept
{
    return width != 0u && height != 0u
        && size == static_cast<std::size_t>(width) * height;
}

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
    return TraceEdges(
        edges,
        width * 2u,
        height * 2u,
        simplificationPixels,
        2.0f,
        2u
    );
}

}
