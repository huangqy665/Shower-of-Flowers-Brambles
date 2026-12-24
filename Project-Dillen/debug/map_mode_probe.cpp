#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "algorithm_execution_budget.hpp"
#include "authoring_parser.hpp"
#include "diagnostic.hpp"
#include "parse_result.hpp"
#include "parser_cursor.hpp"
#include "source_buffer.hpp"
#include "map_entity_index.hpp"
#include "map_mode.hpp"
#include "presentation_view.hpp"
#include "query_evaluator.hpp"
#include "standalone_session.hpp"
#include "package_content_digest.hpp"

#ifdef DILLEN_PROBE_DESKTOP_MAP_PROJECTOR
#include "desktop_map_projection.hpp"
#include "world_transaction.hpp"
#endif

namespace
{
namespace fs = std::filesystem;
using namespace dillen;

const fs::path kRoot = "Project-Dillen/tests/fixtures/map_modes";

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "map mode: " << what << '\n';
        ++failures;
    }
}

// 0x00RRGGBB, the way content writes it, to the 0xFFBBGGRR the palette texture
// carries -- the same swizzle map_mode.cpp's PackColour does, kept here so the
// expected value is built independently of the code under test.
std::uint32_t Pack(std::uint64_t declared)
{
    return 0xFF000000u
        | ((declared & 0xFFull) << 16)
        | static_cast<std::uint32_t>(declared & 0xFF00ull)
        | static_cast<std::uint32_t>((declared >> 16) & 0xFFull);
}

void CheckLayers(const presentation::MapEntityIndex& map)
{
    using Value = kernel::MechanismValue;
    using List = Value::List;
    using Object = Value::Object;
    const auto number = [](std::int64_t value) { return Value(value); };
    const Value first(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity, 0, map.EntityFor(1).value});
    const Value second = number(map.SourceIdFor(2));
    const Value third = number(map.SourceIdFor(3));
    const std::vector<std::vector<std::uint32_t>> links{{}, {2}, {1, 3}, {2}};
    std::vector<std::uint32_t> palette, stripes;
    const auto compose = [&](Object fields) {
        presentation::ComposeMapLayers(Value(std::move(fields)), map, links, palette, stripes);
    };
    const Value green(Object{{"channel", number(1)}, {"colour", number(0x00ff00)},
        {"cells", Value(List{first, first})}, {"domain", Value(List{first, second, third})}, {"radius", number(1)}});
    const Value red(Object{{"channel", number(2)}, {"colour", number(0xff0000)},
        {"cells", Value(List{Value(List{second, third})})}});
    compose({{"background", number(0)}, {"alpha", number(128)}, {"layers", Value(List{red, green})}});
    Check(palette == std::vector<std::uint32_t>{0, 0x8000ff00, 0x8000ff00, 0x800000ff}
        && stripes == std::vector<std::uint32_t>{0, 0x8000ff00, 0x800000ff, 0x800000ff},
        "overlapping layers lost alpha, channel priority or radius");
    const auto baseline = palette;
    const auto baselinePattern = stripes;
    compose({{"background", number(0)}, {"alpha", number(128)}, {"layers", Value(List{green, red})}});
    Check(palette == baseline && stripes == baselinePattern, "channel overlap depends on publication order");

    const Value levels(List{Value(Object{{"cells", Value(List{first, second})}, {"level", number(1)}}),
        Value(Object{{"cells", Value(List{Value(Object{{"cell", first}, {"level", number(2)}})})}})});
    compose({{"background", number(0)}, {"levels", levels}, {"scale", Value(List{number(1), number(2), number(3)})},
        {"layers", Value(List{})}});
    Check(stripes.empty() && palette == std::vector<std::uint32_t>{0, Pack(3), Pack(2), Pack(1)},
        "level maximum or stripe reset failed");
    const Value sample(Object{{"cell", first}, {"id", first}, {"low", number(0)}, {"colour", number(0xff0000)},
        {"weights", Value(List{number(0), number(5)})}});
    const Value ramp(Object{{"cells", Value(List{sample, sample})}, {"ramp", number(10)},
        {"slots", Value(List{number(0), number(0), number(1)})}});
    compose({{"background", number(0x808080)}, {"levels", levels}, {"dim_below", number(2)},
        {"layers", Value(List{ramp})}});
    Check(palette == std::vector<std::uint32_t>{0, Pack(0xff0000), Pack(0x404040), Pack(0x404040)},
        "weighted samples failed to accumulate or dim");
    const Value estimates(Object{{"cells", Value(List{sample})}, {"ramp", number(30)}, {"min_level", number(2)},
        {"slots", Value(List{number(0), number(0), number(1)})}, {"cycle_slot", number(1)},
        {"cycle", number(1)}, {"offset", number(3)}});
    const Value gated(Object{{"cells", Value(List{first, second, third})}, {"min_level", number(1)},
        {"max_level", number(1)}, {"colour", number(0x00ff00)}});
    compose({{"background", number(0)}, {"levels", levels}, {"layers", Value(List{estimates, gated})}});
    Check(palette == std::vector<std::uint32_t>{0, Pack(0x7f0000), Pack(0x00ff00), Pack(0)},
        "level filtering or cyclic ramp weight failed");
    const Value partition(Object{{"cells", Value(List{Value(List{first}), Value(List{third})})},
        {"domain", Value(List{first, second, third})}, {"swatches", Value(List{number(11), number(22)})}});
    compose({{"background", number(0)}, {"layers", Value(List{partition})}});
    Check(palette == std::vector<std::uint32_t>{0, Pack(11), Pack(11), Pack(22)},
        "partition seeds or stable tie order changed");
    const Value group(Object{{"cell", third}, {"group", first}});
    const Value linked(Object{{"cells", Value(List{first})}, {"colour", number(11)},
        {"domain", Value(List{first, second})}, {"adjacent_groups", Value(List{group, group})}});
    compose({{"background", number(0)}, {"layers", Value(List{linked})}});
    Check(palette == std::vector<std::uint32_t>{0, Pack(11), Pack(11), Pack(11)},
        "adjacent group did not inherit the bordering partition");
    try
    {
        compose({{"background", number(0)}, {"layers", Value(List{Value(Object{
            {"cells", Value(List{number(0)})}, {"colour", number(1)}})})}});
        Check(false, "unmapped layer target was accepted");
    }
    catch (const std::invalid_argument&) {}
}

const presentation_contract::PresentationAsset* FindAsset(
    const std::vector<presentation_contract::PresentationAsset>& assets,
    const std::string& kind
)
{
    for (const presentation_contract::PresentationAsset& asset : assets)
    {
        if (asset.kind == kind)
        {
            return &asset;
        }
    }
    return nullptr;
}

// The `field` child of whichever `mode` block carries `id = <id>`.
presentation_contract::PresentationAssetNode* FindModeChild(
    presentation_contract::PresentationAsset& asset,
    const std::string& id,
    const std::string& field
)
{
    for (presentation_contract::PresentationAssetNode& node : asset.content)
    {
        if (node.key != "mode" || !node.block)
        {
            continue;
        }
        bool isTarget = false;
        presentation_contract::PresentationAssetNode* found = nullptr;
        for (presentation_contract::PresentationAssetNode& child : node.children)
        {
            if (child.key == "id" && child.value == id)
            {
                isTarget = true;
            }
            if (child.key == field)
            {
                found = &child;
            }
        }
        if (isTarget)
        {
            return found;
        }
    }
    return nullptr;
}

}

int main()
{
    if (!fs::exists(kRoot))
    {
        std::cerr << "map mode: " << kRoot << " is missing\n";
        return 1;
    }

    host::StandaloneSessionConfig config;
    config.contentRoot = kRoot;
    config.rulesets.root = {kernel::StableRulesetId("sample.map.root"), "sample.map.root", 1};

    host::StandaloneSession session;
    host::StandaloneSessionReport report;
    if (!session.Start(config, report))
    {
        for (const std::string& diagnostic : report.diagnostics)
        {
            std::cerr << "  " << diagnostic << '\n';
        }
        std::cerr << "map mode: the declarative map fixture did not load\n";
        return 2;
    }

    const auto tableRoot = fs::temp_directory_path() / "dillen_map_mode_fixture";
    fs::create_directories(tableRoot);
    std::string table;
    for (std::uint32_t index = 0; index <= 3; ++index)
        for (int shift = 0; shift < 32; shift += 8)
            table.push_back(static_cast<char>(index >> shift));
    {
        std::ofstream output(tableRoot / "ids.bin", std::ios::binary);
        output.write(table.data(), static_cast<std::streamsize>(table.size()));
        if (!output) return 2;
    }
    presentation_contract::PresentationAsset ids;
    ids.kind = "map_province_ids";
    ids.assetPath = "ids.bin";
    ids.assetDigest = kernel::ComputeContentDigest(table);
    ids.source.physicalDirectory = tableRoot.string();
    ids.properties = {{"format", "source_id32"}, {"count", "3"}, {"entity_type", "dillen.map.region"},
        {"component", "dillen.map.geography"}, {"component_version", "1"}, {"source_id_field", "source_id"}};
    const auto* idAsset = &ids;
    std::ifstream modeInput("Project-Dillen/tests/fixtures/map_mode_assets/modes.dasset", std::ios::binary);
    const std::string modeText{std::istreambuf_iterator<char>(modeInput), std::istreambuf_iterator<char>()};
    parser::SourceBuffer modeSource(1, "modes.dasset", "modes.dasset", modeText);
    parser::DiagnosticBag modeDiagnostics;
    parser::ParserCursor modeCursor(modeSource, modeDiagnostics);
    parser::ParseArtifact modeArtifact;
    if (!authoring::ParsePresentationAsset(modeCursor, modeArtifact)
        || !modeCursor.AtEnd() || modeDiagnostics.HasErrors()) return 2;
    const auto* modeAsset = &modeArtifact.As<authoring::PresentationAssetDocument>()->value;

    presentation::PresentationView view;
    if (!view.Advance(std::make_shared<const runtime::WorldQuerySnapshot>(
            session.Runtime().Query())))
    {
        std::cerr << "map mode: nothing was published\n";
        return 2;
    }

    std::string message;
    presentation::MapEntityIndex entities;
    if (entities.Bind(session.Catalog(), *idAsset, message)
            != presentation::MapEntityIndexStatus::Ok
        || entities.Resolve(view) != presentation::MapEntityIndexStatus::Ok)
    {
        std::cerr << "map mode: the entity index failed: " << message << '\n';
        return 2;
    }

    presentation::MapModeSet modes;
    CheckLayers(entities);
    if (modes.Bind(session.Catalog(), *modeAsset, message)
        != presentation::MapModeStatus::Ok)
    {
        std::cerr << "map mode: bind failed: " << message << '\n';
        return 3;
    }

    // ---- terminal debug dump -------------------------------------------
    //
    std::printf("\n--- polar fill (the globe's caps) ---\n");
    if (modes.HasPolarColour())
    {
        const std::uint32_t c = modes.PolarColour();
        const unsigned r = (c >> 16) & 0xFFu;
        const unsigned g = (c >> 8) & 0xFFu;
        const unsigned b = c & 0xFFu;
        std::printf(
            "  declared    polar_colour = %u  (0x%06X)  ->  rgb(%u, %u, %u)\n",
            c, c, r, g, b);
        std::printf(
            "  map metadata polar_colour -> SetDillenPolarColour(%.3ff, %.3ff, %.3ff)\n",
            r / 255.0, g / 255.0, b / 255.0);
    }
    else
    {
        std::printf("  declared    <none> -- viewer keeps the default\n");
    }
    std::printf("\n--- modes ---\n");
    for (std::size_t at = 0; at < modes.Count(); ++at)
    {
        const presentation::CompiledMapMode& m = modes.Mode(at);
        const std::uint32_t a = m.absent;
        std::printf(
            "  [%zu] %-14s absent = 0x%08X  (a=%u b=%u g=%u r=%u, the "
            "swizzled palette form)\n",
            at, m.id.c_str(), a, (a >> 24) & 0xFFu, (a >> 16) & 0xFFu,
            (a >> 8) & 0xFFu, a & 0xFFu);
        for (const presentation::MapModeLookupEntry& e : m.lookup)
        {
            std::printf(
                "        lookup %lld -> 0x%08X\n",
                static_cast<long long>(e.value), e.colour);
        }
    }
    std::printf("\n");
    std::fflush(stdout);
    // -------------------------------------------------------------------

    Check(modes.HasPolarColour(), "the asset declares no polar colour");
    Check(
        modes.PolarColour() == 3564696u,
        "the polar colour is not the 0x365A98 the sea reads as"
    );

    const std::size_t political = modes.Find("political");
    const std::size_t terrain = modes.Find("terrain");
    Check(political != modes.Count(), "there is no political mode");
    Check(terrain != modes.Count(), "there is no terrain mode");
    if (political == modes.Count() || terrain == modes.Count())
    {
        std::cerr << "map mode: " << failures << " failure(s)\n";
        return 4;
    }

    // --- the world, read without reference to any mode --------------------
    const kernel::RelationTypeId ownership =
        kernel::StableRelationTypeId("dillen.country.owns_region");
    const kernel::ComponentTypeId geography =
        kernel::StableComponentTypeId("dillen.map.geography");
    const kernel::ComponentTypeId identity =
        kernel::StableComponentTypeId("dillen.country.identity");
    const std::optional<kernel::ComponentFieldSlotId> isSea =
        session.Catalog().ResolveComponentFieldSlot(geography, 1, "is_sea");
    const std::optional<kernel::ComponentFieldSlotId> colourSlot =
        session.Catalog().ResolveComponentFieldSlot(identity, 1, "colour");
    Check(isSea.has_value(), "the geography component has no is_sea field");
    Check(colourSlot.has_value(),
          "the identity component has no colour field");
    if (!isSea || !colourSlot)
    {
        std::cerr << "map mode: " << failures << " failure(s)\n";
        return 4;
    }

    const runtime::WorldQuerySnapshot& world = view.World();
    const std::uint32_t count = entities.Count();

    std::vector<char> unowned(static_cast<std::size_t>(count) + 1u, 0);
    std::vector<char> sea(static_cast<std::size_t>(count) + 1u, 0);
    std::uint32_t unownedCount = 0;
    std::uint32_t seaCount = 0;
    std::uint32_t noGeography = 0;
    kernel::EntityId firstUnowned;
    for (std::uint32_t index = 1; index <= count; ++index)
    {
        const kernel::EntityId province = entities.EntityFor(index);
        if (!province)
        {
            continue;
        }
        if (world.Relations().Incoming(ownership, province).empty())
        {
            unowned[index] = 1;
            ++unownedCount;
            if (!firstUnowned)
            {
                firstUnowned = province;
            }
        }
        const kernel::MechanismValue* value =
            world.Components().FindField(province, geography, *isSea);
        if (value == nullptr)
        {
            ++noGeography;
            continue;
        }
        const auto* number = std::get_if<std::int64_t>(&value->data);
        if (number != nullptr && *number != 0)
        {
            sea[index] = 1;
            ++seaCount;
        }
    }
    Check(
        noGeography == 0,
        "some province carries no geography, so the terrain mode cannot be "
        "total"
    );

    runtime::AlgorithmExecutionBudget missingBudget(
        kernel::AlgorithmExecutionPolicy{});
    const runtime::QueryEvaluationResult missingOwner =
        runtime::EvaluateQueryBinding(
            modes.Mode(political).query,
            world,
            session.Catalog(),
            {kernel::QuerySubjectKind::Entity, firstUnowned.value},
            missingBudget);
    Check(
        missingOwner.status == runtime::QueryEvaluationStatus::Empty,
        "an empty relation query was not distinguished from a query fault "
            "(status="
            + std::to_string(static_cast<int>(missingOwner.status))
            + ", message='" + missingOwner.message + "')"
    );

    kernel::QueryBindingDefinition missingFieldDefinition;
    missingFieldDefinition.subject = kernel::QuerySubjectKind::Entity;
    missingFieldDefinition.componentVersion = 1;
    missingFieldDefinition.entityPath.root =
        kernel::AlgorithmReadRoot::SubjectEntity;
    missingFieldDefinition.entityPath.terminal =
        kernel::AlgorithmReadTerminal::ComponentField;
    missingFieldDefinition.entityPath.component = identity;
    missingFieldDefinition.entityPath.componentField = "colour";
    kernel::CompiledQueryBinding missingFieldQuery;
    std::string missingFieldMessage;
    Check(
        kernel::CompileQueryBinding(
            missingFieldDefinition,
            session.Catalog(),
            missingFieldQuery,
            missingFieldMessage),
        "a valid missing-field query did not compile"
    );
    if (missingFieldQuery.resolved)
    {
        runtime::AlgorithmExecutionBudget missingFieldBudget(
            kernel::AlgorithmExecutionPolicy{});
        const runtime::QueryEvaluationResult missingField =
            runtime::EvaluateQueryBinding(
                missingFieldQuery,
                world,
                session.Catalog(),
                {
                    kernel::QuerySubjectKind::Entity,
                    entities.EntityFor(1).value
                },
                missingFieldBudget);
        Check(
            missingField.status == runtime::QueryEvaluationStatus::Missing,
            "a missing Component was not distinguished from a query fault"
        );
    }

    // --- political: absent iff unowned, and the unowned are the sea ------
    Check(
        modes.Refresh(view, entities, political)
            == presentation::MapModeStatus::Ok,
        "political refresh failed"
    );
    const std::uint32_t politicalAbsent = modes.Mode(political).absent;
    {
        const std::vector<std::uint32_t>& palette = modes.Palette();
        std::uint32_t mismatched = 0;
        for (std::uint32_t index = 1; index <= count; ++index)
        {
            if (!entities.EntityFor(index))
            {
                continue;
            }
            const bool painted = palette[index] == politicalAbsent;
            if (painted != (unowned[index] != 0))
            {
                ++mismatched;
            }
        }
        Check(
            mismatched == 0,
            std::to_string(mismatched)
                + " provinces are drawn absent by the political mode without "
                  "being unowned, or the other way round"
        );
    }
    Check(
        modes.Absent() == unownedCount,
        "the political mode read no value for " + std::to_string(modes.Absent())
            + " provinces; " + std::to_string(unownedCount) + " have no owner"
    );
    Check(
        unownedCount == seaCount,
        std::to_string(unownedCount) + " provinces have no owner but "
            + std::to_string(seaCount)
            + " are sea -- some land is unclaimed, or some sea is owned"
    );

    // Every owned province is its owner's colour, packed. This is the walk
    // PoliticalMapProjection did -- province -> owns_region -> the owner's
    // colour -- done here from the relation index and the identity component
    // straight, so the mode's palette is checked against the world rather
    // than against a copy of its own logic.
    {
        const std::vector<std::uint32_t>& palette = modes.Palette();
        std::uint32_t wrongColour = 0;
        std::uint32_t firstWrong = 0;
        for (std::uint32_t index = 1; index <= count; ++index)
        {
            const kernel::EntityId province = entities.EntityFor(index);
            if (!province || unowned[index])
            {
                continue;
            }
            const std::vector<kernel::RelationId>& owners =
                world.Relations().Incoming(ownership, province);
            const world::RelationRecord* record =
                owners.empty() ? nullptr
                               : world.Relations().Find(owners.front());
            const kernel::MechanismValue* colour =
                record == nullptr ? nullptr
                                  : world.Components().FindField(
                                        record->source, identity, *colourSlot);
            const auto* packed =
                colour == nullptr ? nullptr
                                  : std::get_if<std::int64_t>(&colour->data);
            const std::uint32_t want =
                packed == nullptr
                    ? 0u
                    : Pack(static_cast<std::uint64_t>(*packed) & 0xFFFFFFull);
            if (palette[index] != want)
            {
                if (wrongColour == 0)
                {
                    firstWrong = index;
                }
                ++wrongColour;
            }
        }
        Check(
            wrongColour == 0,
            std::to_string(wrongColour) + " owned provinces are not their "
                "owner's colour in the political mode (first at index "
                + std::to_string(firstWrong) + ")"
        );
    }

    Check(modes.Palette() == std::vector<std::uint32_t>{
        0u, Pack(16711680), Pack(255), Pack(3564696)},
        "the independently specified fixture palette changed");

    // --- terrain: the lookup paints land as land and sea as sea ---------
    Check(
        modes.Refresh(view, entities, terrain)
            == presentation::MapModeStatus::Ok,
        "terrain refresh failed"
    );
    Check(
        modes.Absent() == 0,
        "the terrain mode left " + std::to_string(modes.Absent())
            + " provinces with no value, but every province has geography"
    );
    std::uint32_t seaColour = 0;
    std::uint32_t landColour = 0;
    for (const presentation::MapModeLookupEntry& entry
        : modes.Mode(terrain).lookup)
    {
        if (entry.value == 1)
        {
            seaColour = entry.colour;
        }
        if (entry.value == 0)
        {
            landColour = entry.colour;
        }
    }
    Check(
        seaColour != 0 && landColour != 0 && seaColour != landColour,
        "the terrain lookup does not give land and sea distinct colours"
    );
    {
        const std::vector<std::uint32_t>& palette = modes.Palette();
        std::uint32_t wrong = 0;
        for (std::uint32_t index = 1; index <= count; ++index)
        {
            if (!entities.EntityFor(index))
            {
                continue;
            }
            const std::uint32_t want = sea[index] ? seaColour : landColour;
            if (palette[index] != want)
            {
                ++wrong;
            }
        }
        Check(
            wrong == 0,
            std::to_string(wrong)
                + " provinces are the wrong land/sea colour in the terrain mode"
        );
    }

    // --- the same colouring, reached through a named Scope ---------------
    //
    // The political mode reads the owner's colour through ONE relation hop,
    // which is the whole vocabulary a map mode had. A mode can now name one
    // of the asset's own `queries` instead, and those carry a Semantic Scope
    // read by the same parser an Algorithm's Scopes go through.
    //
    {
        const std::string text = R"ASSET(
presentation_asset = {
    name = dillen.probe.map_modes_by_query
    kind = map_mode_set
    queries = {
        query = {
            name = owner_colour
            subject = entity
            cardinality = zero_or_one
            scope = {
                root = subject
                name = owner
                steps = {
                    relation = {
                        type = dillen.country.owns_region
                        direction = incoming
                    }
                }
            }
            component = dillen.country.identity
            component_field = colour
            component_version = 1
        }
    }
    content = {
        mode = {
            id = political_by_query
            label = "Political (query)"
            query = owner_colour
            mapping = { kind = value }
            absent = 3564696
        }
    }
}
)ASSET";
        parser::SourceBuffer buffer(
            1,
            "debug/map_modes_by_query.dasset",
            "debug/map_modes_by_query.dasset",
            text
        );
        parser::DiagnosticBag diagnostics;
        parser::ParserCursor cursor(buffer, diagnostics);
        parser::ParseArtifact artifact;
        const bool parsed = authoring::ParsePresentationAsset(cursor, artifact)
            && cursor.AtEnd()
            && !diagnostics.HasErrors();
        Check(parsed, "the Scope-authored map mode set did not parse");
        const auto* document = parsed
            ? artifact.As<authoring::PresentationAssetDocument>()
            : nullptr;
        if (document != nullptr)
        {
            presentation::MapModeSet scoped;
            std::string why;
            Check(
                scoped.Bind(session.Catalog(), document->value, why)
                    == presentation::MapModeStatus::Ok,
                "the Scope-authored map mode set did not bind: " + why
            );
            const std::size_t byQuery = scoped.Find("political_by_query");
            Check(byQuery != scoped.Count(),
                "the Scope-authored mode is missing");
            if (byQuery != scoped.Count())
            {
                // The shared `modes` last drew terrain, so political is
                // recomputed here rather than compared against whatever the
                // palette happens to hold.
                Check(
                    modes.Refresh(view, entities, political)
                        == presentation::MapModeStatus::Ok,
                    "political refresh failed on the parity pass"
                );
                const std::vector<std::uint32_t> inline_ = modes.Palette();
                const std::uint32_t inlineAbsent = modes.Absent();
                Check(
                    scoped.Refresh(view, entities, byQuery)
                        == presentation::MapModeStatus::Ok,
                    "the Scope-authored mode did not refresh"
                );
                Check(scoped.Palette().size() == inline_.size(),
                    "the two palettes are not even the same length");
                std::uint32_t differing = 0;
                const std::size_t shared = scoped.Palette().size() < inline_.size()
                    ? scoped.Palette().size()
                    : inline_.size();
                for (std::size_t index = 0; index < shared; ++index)
                {
                    if (scoped.Palette()[index] != inline_[index]) ++differing;
                }
                Check(differing == 0,
                    std::to_string(differing) + " of "
                        + std::to_string(shared)
                        + " provinces are coloured differently by the Scope "
                          "form than by the inline form");
                // Absent counts too: two palettes could agree while one
                // reached its colours by reading nothing and falling back.
                Check(scoped.Absent() == inlineAbsent,
                    "the Scope form draws " + std::to_string(scoped.Absent())
                        + " provinces absent, the inline form "
                        + std::to_string(inlineAbsent));
            }
        }
    }

    // --- teeth: a mode naming a query the asset does not declare ---------
    {
        presentation_contract::PresentationAsset broken = *modeAsset;
        presentation_contract::PresentationAssetNode named;
        named.key = "query";
        named.value = "no_such_query";
        for (presentation_contract::PresentationAssetNode& node : broken.content)
        {
            if (node.key == "mode")
            {
                node.children.push_back(named);
                break;
            }
        }
        presentation::MapModeSet rejected;
        std::string why;
        Check(
            rejected.Bind(session.Catalog(), broken, why)
                != presentation::MapModeStatus::Ok,
            "a mode naming an undeclared query was accepted"
        );
    }

    // --- teeth: Bind refuses a mode it cannot resolve -------------------
    {
        presentation_contract::PresentationAsset broken = *modeAsset;
        presentation_contract::PresentationAssetNode* field =
            FindModeChild(broken, "political", "component_field");
        Check(field != nullptr, "could not reach political's component_field");
        if (field != nullptr)
        {
            field->value = "not_a_real_field";
            presentation::MapModeSet rejected;
            std::string why;
            Check(
                rejected.Bind(session.Catalog(), broken, why)
                    != presentation::MapModeStatus::Ok,
                "a mode naming a field the Ruleset lacks was accepted"
            );
        }
    }
    {
        presentation_contract::PresentationAsset broken = *modeAsset;
        broken.properties["polar_colour"] = "not a number";
        presentation::MapModeSet rejected;
        std::string why;
        Check(
            rejected.Bind(session.Catalog(), broken, why)
                != presentation::MapModeStatus::Ok,
            "a malformed polar_colour was accepted"
        );
    }

#ifdef DILLEN_PROBE_DESKTOP_MAP_PROJECTOR
    const auto checkDesktopProjection = [&] {
        presentation_contract::PresentationAsset raster, profile;
        raster.kind = "map_index_raster";
        raster.canonicalName = "sample.map.raster";
        raster.properties["province_count"] = std::to_string(count);
        ids.canonicalName = "sample.map.ids";
        profile.kind = "desktop_map";
        profile.canonicalName = "sample.map.desktop";
        profile.properties = {{"raster", raster.canonicalName}, {"source_ids", ids.canonicalName},
            {"mode_set", modeAsset->canonicalName}, {"initial_mode", "political"}};
        desktop::DesktopMapProjector projector;
        if (!projector.Bind({profile, raster, ids, *modeAsset}, tableRoot, session.Catalog(), message))
        {
            Check(false, "desktop projection bind failed: " + message);
            return;
        }

        auto& engine = session.Runtime();
        const auto project = [&](const char* mode) {
            auto result = projector.Project(engine.AcquireQuerySnapshot(), message, mode);
            if (!result || result->palette.size() != count + 1u)
            {
                Check(false, std::string("invalid desktop projection for ") + mode + ": " + message);
                result.reset();
            }
            return result;
        };
        const auto apply = [&](const kernel::WorldCommand& command) {
            const auto before = engine.AcquireQuerySnapshot();
            kernel::WorldTransaction transaction;
            transaction.commands.push_back(command);
            const bool published = engine.ApplyImmediate(transaction, before->Tick())
                && engine.AcquireQuerySnapshot() != before;
            Check(published, "desktop projection mutation did not publish a new snapshot");
            return published;
        };
        const auto initial = project("political");
        if (!initial) return;
        const auto& links = world.Relations().Incoming(ownership, entities.EntityFor(1));
        const auto* owner = links.empty() ? nullptr : world.Relations().Find(links.front());
        const auto vacant = entities.EntityFor(3);
        if (!owner || !vacant || !sea[3] || !unowned[3])
        {
            Check(false, "desktop projection requires an owner at index 1 and unowned sea at index 3");
            return;
        }
        const auto beforeTick = engine.AcquireQuerySnapshot();
        if (!engine.RunTick(beforeTick->Tick() + 1) || engine.AcquireQuerySnapshot() == beforeTick)
        {
            Check(false, "desktop projection empty tick did not publish a new snapshot");
            return;
        }
        Check(project("political") == initial, "empty tick rebuilt the desktop projection");
        if (!apply(kernel::WorldCommand::SetComponentField(vacant, geography, *isSea,
                kernel::MechanismValue(std::int64_t{0})))) return;
        Check(project("political") == initial, "unrelated terrain field rebuilt the political projection");

        constexpr std::int64_t colour = 0x12AB34;
        if (!apply(kernel::WorldCommand::SetComponentField(owner->source, identity, *colourSlot,
                kernel::MechanismValue(colour)))) return;
        const auto recoloured = project("political");
        Check(recoloured && recoloured != initial && recoloured->palette[1] == Pack(colour)
            && initial->palette[1] != Pack(colour), "owner field did not refresh an immutable projection");
        if (!apply(kernel::WorldCommand::AddRelation(ownership, owner->source, vacant))) return;
        const auto owned = project("political");
        Check(owned && owned != recoloured && owned->palette[3] == Pack(colour),
            "added ownership did not replace the absent colour");
        if (!apply(kernel::WorldCommand::RemoveRelation(kernel::StableRelationId(ownership, owner->source, vacant)))) return;
        const auto removed = project("political");
        Check(removed && removed != owned && removed->palette[3] == politicalAbsent,
            "removed ownership did not restore the absent colour");
        const auto switched = project("terrain");
        Check(switched && switched != removed && switched->palette[3] == landColour,
            "mode switch did not project the previously unrelated terrain change");
    };
    if (!failures) checkDesktopProjection();
#endif

    fs::remove(tableRoot / "ids.bin");
    fs::remove(tableRoot);
    if (failures != 0)
    {
        std::cerr << "map mode: " << failures << " failure(s)\n";
        return 5;
    }
    std::cout << "map mode: political draws " << unownedCount
              << " provinces absent, every one of them sea; terrain splits "
              << seaCount << " sea / " << (count - seaCount) << " land\n";
    return 0;
}
