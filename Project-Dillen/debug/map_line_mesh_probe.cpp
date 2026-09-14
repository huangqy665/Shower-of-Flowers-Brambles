#include <cmath>
#include <cstdint>
#include <iostream>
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

}

int main()
{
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
