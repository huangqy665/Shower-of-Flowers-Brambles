#include "hoi3_static_rules_emitter.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "building_definition.hpp"
#include "package_content_digest.hpp"

namespace dillen::compatibility::hoi3::worldbuilder {

namespace {

// Shortest round-tripping form.
//
// The digest is a hash of these bytes, so the formatting has to be a function
// of the value and nothing else -- a locale-sensitive or precision-padded
// print would make the same corpus produce different Packages on different
// machines. to_chars is neither. 90.0 prints as "90", which the authoring
// parser reads back as an Integer and the Schema accepts for a decimal field.
std::string Number(double value)
{
    std::array<char, 64> buffer{};
    const auto result = std::to_chars(
        buffer.data(),
        buffer.data() + buffer.size(),
        value
    );
    if (result.ec != std::errc{})
    {
        return "0";
    }
    return std::string(buffer.data(), result.ptr);
}

struct SchemaField
{
    const char* name;
    const char* kind;
    bool required;
};

// The 22 keys the corpus carries, every numeric one declared decimal.
//
// Not one is narrowed to integer. `time` and `max_level` only ever appear
// whole in today's file, but nothing establishes they must be, and the same
// asymmetry that settled the composition rule applies here: a decimal can be
// narrowed later with evidence, an integer cannot be widened without breaking
// content that already validated. `cost` is the standing warning -- it is
// 0.5 for one building and 50 for another.
//
// Required means "every entry in the corpus states it", which is a fact about
// the source, not a wish. The six below are stated by all eleven buildings.
constexpr std::array<SchemaField, 22> kBuildingFields = {{
    {"completion_size", "decimal", true},
    {"cost", "decimal", true},
    {"time", "decimal", true},
    {"max_level", "decimal", true},
    {"onmap", "boolean", true},
    {"on_completion", "string", true},
    {"capital", "boolean", false},
    {"visibility", "boolean", false},
    {"port", "boolean", false},
    {"repair", "boolean", false},
    {"orientation", "boolean", false},
    {"show_for_province", "boolean", false},
    {"damage_factor", "decimal", false},
    {"air_capacity", "decimal", false},
    {"naval_capacity", "decimal", false},
    {"radar_level", "decimal", false},
    {"fort_level", "decimal", false},
    {"coastal_fort_level", "decimal", false},
    {"local_anti_air", "decimal", false},
    {"local_underground", "decimal", false},
    {"infrastructure", "decimal", false},
    {"ic", "decimal", false},
}};

std::string BuildingSchema(const std::string& name)
{
    std::string text;
    text += "static_definition_schema = {\n";
    text += "    name = " + name + "\n";
    text += "    version = 1\n";
    text += "\n";
    text += "    fields = {\n";
    for (const SchemaField& field : kBuildingFields)
    {
        text += "        field = {\n";
        text += "            name = " + std::string(field.name) + "\n";
        text += "            kind = " + std::string(field.kind) + "\n";
        if (field.required)
        {
            text += "            required = yes\n";
        }
        text += "        }\n";
    }
    text += "    }\n";
    text += "}\n";
    return text;
}

void AppendNumber(
    std::string& text,
    const char* key,
    const std::optional<double>& value,
    std::uint32_t& written
)
{
    if (!value)
    {
        return;
    }
    text += "        " + std::string(key) + " = " + Number(*value) + "\n";
    ++written;
}

void AppendBoolean(
    std::string& text,
    const char* key,
    const std::optional<bool>& value,
    std::uint32_t& written
)
{
    if (!value)
    {
        return;
    }
    text += "        " + std::string(key) + " = "
        + (*value ? "yes" : "no") + "\n";
    ++written;
}

std::string BuildingDefinitionText(
    const content::BuildingDefinition& building,
    const Hoi3StaticRulesOptions& options,
    std::uint32_t& written
)
{
    std::string text;
    text += "// " + building.origin.virtualPath + ":"
        + std::to_string(building.origin.line) + "\n";
    text += "static_definition = {\n";
    text += "    name = " + options.buildingNamePrefix + building.name + "\n";
    text += "    type = " + options.buildingSchemaName + "\n";
    text += "    schema_version = 1\n";
    text += "\n";
    text += "    fields = {\n";
    AppendNumber(text, "completion_size", building.completionSize, written);
    AppendNumber(text, "cost", building.cost, written);
    AppendNumber(text, "time", building.time, written);
    AppendNumber(text, "max_level", building.maxLevel, written);
    AppendBoolean(text, "onmap", building.onMap, written);
    if (!building.onCompletion.empty())
    {
        text += "        on_completion = \"" + building.onCompletion + "\"\n";
        ++written;
    }
    AppendBoolean(text, "capital", building.capital, written);
    AppendBoolean(text, "visibility", building.visibility, written);
    AppendBoolean(text, "port", building.port, written);
    AppendBoolean(text, "repair", building.repair, written);
    AppendBoolean(text, "orientation", building.orientation, written);
    AppendBoolean(
        text, "show_for_province", building.showForProvince, written);
    AppendNumber(text, "damage_factor", building.damageFactor, written);
    AppendNumber(text, "air_capacity", building.airCapacity, written);
    AppendNumber(text, "naval_capacity", building.navalCapacity, written);
    AppendNumber(text, "radar_level", building.radarLevel, written);
    AppendNumber(text, "fort_level", building.fortLevel, written);
    AppendNumber(
        text, "coastal_fort_level", building.coastalFortLevel, written);
    AppendNumber(text, "local_anti_air", building.localAntiAir, written);
    AppendNumber(
        text, "local_underground", building.localUnderground, written);
    AppendNumber(text, "infrastructure", building.infrastructure, written);
    AppendNumber(text, "ic", building.ic, written);
    text += "    }\n";
    text += "}\n";
    return text;
}

std::string Manifest(
    const std::string& name,
    const char* role,
    const std::string& digest,
    std::int32_t priority,
    const std::string& dependency
)
{
    std::string text;
    text += "package_manifest = {\n";
    text += "    name = " + name + "\n";
    text += "    version_major = 1\n";
    text += "    version_minor = 0\n";
    text += "    version_patch = 0\n";
    text += "    role = " + std::string(role) + "\n";
    text += "    content_digest = \"" + digest + "\"\n";
    text += "    load_priority = " + std::to_string(priority) + "\n";
    if (!dependency.empty())
    {
        text += "    dependencies = {\n";
        text += "        dependency = {\n";
        text += "            name = " + dependency + "\n";
        text += "            minimum_major = 1\n";
        text += "            minimum_minor = 0\n";
        text += "            minimum_patch = 0\n";
        text += "            maximum_major = 2\n";
        text += "            maximum_minor = 0\n";
        text += "            maximum_patch = 0\n";
        text += "            required = yes\n";
        text += "        }\n";
        text += "    }\n";
    }
    text += "}\n";
    return text;
}

// Holds every emitted source alive so the Package digest can be computed over
// exactly the bytes that were written, then writes them.
class Writer
{
public:
    explicit Writer(std::filesystem::path root, std::size_t expected)
        : root_(std::move(root))
    {
        retained_.reserve(expected);
    }

    bool Emit(
        const std::string& relative,
        std::string text,
        Hoi3StaticRulesReport& report
    )
    {
        if (retained_.size() == retained_.capacity())
        {
            return false;
        }
        retained_.push_back(std::move(text));
        const std::string& stored = retained_.back();

        std::ofstream stream(
            root_ / relative,
            std::ios::binary | std::ios::trunc
        );
        if (!stream)
        {
            return false;
        }
        stream.write(
            stored.data(),
            static_cast<std::streamsize>(stored.size())
        );
        if (!stream)
        {
            return false;
        }
        report.bytes += static_cast<std::uint64_t>(stored.size());
        ++report.files;
        sources_.push_back({relative, stored});
        return true;
    }

    std::string Digest() const
    {
        return kernel::ComputePackageContentDigest(sources_);
    }

private:
    std::filesystem::path root_;
    std::vector<std::string> retained_;
    std::vector<kernel::PackageContentSource> sources_;
};

bool MakeDirectories(
    const std::filesystem::path& root,
    std::initializer_list<const char*> directories
)
{
    std::error_code error;
    for (const char* directory : directories)
    {
        std::filesystem::create_directories(root / directory, error);
        if (error)
        {
            return false;
        }
    }
    return true;
}

Hoi3StaticRulesReport Failure(
    Hoi3StaticRulesStatus status,
    std::string message
)
{
    Hoi3StaticRulesReport report;
    report.status = status;
    report.message = std::move(message);
    return report;
}

}

Hoi3StaticRulesReport EmitHoi3StaticRules(
    const content::DefinitionRegistry& definitions,
    const Hoi3StaticRulesOptions& options
)
{
    const std::vector<content::BuildingDefinition>& buildings =
        definitions.Buildings().All();
    if (buildings.empty())
    {
        return Failure(
            Hoi3StaticRulesStatus::InvalidInput,
            "the normalized corpus holds no building definitions"
        );
    }
    if (options.root.empty())
    {
        return Failure(
            Hoi3StaticRulesStatus::InvalidInput,
            "no output root was given"
        );
    }

    const std::filesystem::path contractRoot =
        options.root / "rules" / "contracts";
    const std::filesystem::path contentRoot =
        options.root / "rules" / "hoi3";
    if (!MakeDirectories(contractRoot, {"packages", "static/schemas"})
        || !MakeDirectories(contentRoot, {"packages", "static/definitions"}))
    {
        return Failure(
            Hoi3StaticRulesStatus::RootNotWritable,
            "could not create the static rules output directories"
        );
    }

    Hoi3StaticRulesReport report;

    // --- the Contract Package: the Schema ---------------------------------
    Writer contract(contractRoot, 1);
    if (!contract.Emit(
            "static/schemas/building.ddefschema",
            BuildingSchema(options.buildingSchemaName),
            report))
    {
        return Failure(
            Hoi3StaticRulesStatus::WriteFailed,
            "could not write the building Schema"
        );
    }
    report.contractDigest = contract.Digest();
    {
        std::ofstream stream(
            contractRoot / "packages" / "rules_contracts.dpackage",
            std::ios::binary | std::ios::trunc
        );
        const std::string text = Manifest(
            options.contractPackageName,
            "contract",
            report.contractDigest,
            0,
            {}
        );
        stream.write(
            text.data(),
            static_cast<std::streamsize>(text.size())
        );
        if (!stream)
        {
            return Failure(
                Hoi3StaticRulesStatus::WriteFailed,
                "could not write the static rules Contract manifest"
            );
        }
        report.bytes += static_cast<std::uint64_t>(text.size());
        ++report.files;
    }

    // --- the Content Package: one Definition per corpus entry -------------
    //
    // One file each, because a building states only the keys it has and the
    // bulk table form cannot express an absent cell: every row must fill every
    // column. That makes the table right for homogeneous data and wrong for
    // this, where eleven entries draw from twenty-two possible keys.
    Writer content(contentRoot, buildings.size());
    for (const content::BuildingDefinition& building : buildings)
    {
        const std::string text = BuildingDefinitionText(
            building,
            options,
            report.buildingFields
        );
        if (!content.Emit(
                "static/definitions/" + building.name + ".dstatic",
                text,
                report))
        {
            return Failure(
                Hoi3StaticRulesStatus::WriteFailed,
                "could not write building Definition " + building.name
            );
        }
        ++report.buildings;
    }
    report.contentDigest = content.Digest();
    {
        std::ofstream stream(
            contentRoot / "packages" / "rules.dpackage",
            std::ios::binary | std::ios::trunc
        );
        const std::string text = Manifest(
            options.contentPackageName,
            "content",
            report.contentDigest,
            10,
            options.contractPackageName
        );
        stream.write(
            text.data(),
            static_cast<std::streamsize>(text.size())
        );
        if (!stream)
        {
            return Failure(
                Hoi3StaticRulesStatus::WriteFailed,
                "could not write the static rules Content manifest"
            );
        }
        report.bytes += static_cast<std::uint64_t>(text.size());
        ++report.files;
    }

    return report;
}

}
