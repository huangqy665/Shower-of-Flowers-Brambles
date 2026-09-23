#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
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

// The map modes, held to the world they colour.
//
// map_mode.cpp turns world state into a palette through a read path declared
// in content -- the same lowering an algorithm's reads go through. Nothing
// else in the suite exercises it, so a mode that quietly coloured the wrong
// provinces would reach a frame with the build still green.
//
// This does not compare the palette against itself. It recomputes the two
// facts a political map has to get right, each from a different corner of the
// world:
//
//   * which provinces have no owner   -- from the ownership Relation
//   * which provinces are open water  -- from dillen.map.geography
//
// A century of hand-authored province history produced the first; a terrain
// raster produced the second; the two were never reconciled. The political
// mode draws a province "absent" exactly when it has no owner, and the claim
// pinned here is that that set IS the water: every land province owned, every
// unowned one sea, the counts equal.
//
// Teeth: a mode naming a field the Ruleset does not have, and a malformed
// polar colour, are both refused at Bind. Without that, nothing above would
// show the binding validates anything at all.

namespace
{
namespace fs = std::filesystem;
using namespace dillen;

const fs::path kRoot = "Dillen-Game-1936";

// The political palette PoliticalMapProjection produced at 8649b6d1, the
// commit before it was deleted. Captured -- not recomputed -- so this probe
// diffs the two implementations byte for byte rather than trusting that a
// shared derivation stays shared. DILLEN_CAPTURE_MAP_MODE_GOLDEN=1 rewrites
// it; that is the only supported way to change it, and the reason to would be
// a deliberate change to what the political map shows.
const fs::path kGolden =
    "Project-Dillen/tests/golden/political_palette_1936_hoi3.bin";

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "map mode: " << what << '\n';
        ++failures;
    }
}

bool EnvironmentFlagIsSet(const char* name)
{
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr)
    {
        return false;
    }
    const bool set = std::string(value) == "1";
    std::free(value);
    return set;
#else
    const char* const value = std::getenv(name);
    return value != nullptr && std::string(value) == "1";
#endif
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

void Mount(
    host::StandaloneSessionConfig& config,
    const char* name,
    const char* relative,
    int priority
)
{
    host::StandaloneSourceLayerConfig layer;
    layer.name = name;
    layer.root = kRoot / relative;
    layer.priority = priority;
    config.sources.push_back(std::move(layer));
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
    Mount(config, "world_map_contracts", "map/contracts", 0);
    Mount(config, "country_contracts", "country/contracts", 10);
    Mount(config, "world_map_content", "map/world", 100);
    Mount(config, "country_content", "country/hoi3_1936", 110);
    Mount(config, "world_map_presentation", "presentation/map_world", 200);
    Mount(config, "country_presentation", "presentation/hoi3_1936", 210);
    config.rulesets.root = {
        kernel::StableRulesetId("dillen.hoi3.1936_world_root"),
        "dillen.hoi3.1936_world_root",
        1
    };
    config.rulesets.requireExplicitPackageRoles = true;

    host::StandaloneSession session;
    host::StandaloneSessionReport report;
    if (!session.Start(config, report))
    {
        for (const std::string& diagnostic : report.diagnostics)
        {
            std::cerr << "  " << diagnostic << '\n';
        }
        std::cerr << "map mode: the 1936 world did not load\n";
        return 2;
    }

    const presentation_contract::PresentationAsset* idAsset =
        FindAsset(session.PresentationAssets(), "map_province_ids");
    const presentation_contract::PresentationAsset* modeAsset =
        FindAsset(session.PresentationAssets(), "map_mode_set");
    if (idAsset == nullptr || modeAsset == nullptr)
    {
        std::cerr << "map mode: the presentation packages are incomplete\n";
        return 2;
    }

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
    if (modes.Bind(session.Catalog(), *modeAsset, message)
        != presentation::MapModeStatus::Ok)
    {
        std::cerr << "map mode: bind failed: " << message << '\n';
        return 3;
    }

    // ---- terminal debug dump -------------------------------------------
    //
    // What the political viewer would feed renderer.SetPolarFill(), against
    // the constant the renderer ships with when nobody feeds it.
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
            "  viewer call SetPolarFill(%.3ff, %.3ff, %.3ff)\n",
            r / 255.0, g / 255.0, b / 255.0);
    }
    else
    {
        std::printf("  declared    <none> -- viewer keeps the default\n");
    }
    std::printf(
        "  renderer    default (map_renderer.cpp) = "
        "(0.860f, 0.900f, 0.940f)  the pale ice-white\n");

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

    // --- byte-for-byte against the pre-refactor palette -----------------
    {
        const std::vector<std::uint32_t>& palette = modes.Palette();
        const char* bytes = reinterpret_cast<const char*>(palette.data());
        const std::streamsize span =
            static_cast<std::streamsize>(palette.size() * sizeof(std::uint32_t));
        if (EnvironmentFlagIsSet("DILLEN_CAPTURE_MAP_MODE_GOLDEN"))
        {
            std::error_code error;
            fs::create_directories(kGolden.parent_path(), error);
            std::ofstream out(kGolden, std::ios::binary | std::ios::trunc);
            out.write(bytes, span);
            Check(static_cast<bool>(out),
                  "could not write " + kGolden.string());
            std::cout << "map mode: captured " << palette.size()
                      << " palette entries to " << kGolden.string() << '\n';
        }
        else
        {
            std::ifstream in(kGolden, std::ios::binary);
            Check(static_cast<bool>(in),
                  kGolden.string() + " is missing -- capture it with "
                  "DILLEN_CAPTURE_MAP_MODE_GOLDEN=1");
            if (in)
            {
                const std::string golden(
                    (std::istreambuf_iterator<char>(in)),
                    std::istreambuf_iterator<char>());
                Check(
                    golden.size() == static_cast<std::size_t>(span),
                    "the golden palette is " + std::to_string(golden.size())
                        + " bytes, the political mode produced "
                        + std::to_string(span)
                );
                if (golden.size() == static_cast<std::size_t>(span))
                {
                    std::size_t firstDiff = golden.size();
                    for (std::size_t at = 0; at < golden.size(); ++at)
                    {
                        if (golden[at] != bytes[at])
                        {
                            firstDiff = at;
                            break;
                        }
                    }
                    Check(
                        firstDiff == golden.size(),
                        "the political palette differs from the pre-refactor "
                        "golden at byte " + std::to_string(firstDiff)
                            + " (province index "
                            + std::to_string(firstDiff / sizeof(std::uint32_t))
                            + ")"
                    );
                }
            }
        }
    }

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
    // The claim is parity on real content: the inline form and the Scope
    // form, over every province in the 1936 world, must produce the SAME
    // palette. A toy graph would not catch a Scope that gets the direction
    // right for a hundred provinces and wrong for the islands.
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
