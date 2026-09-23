#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "definition_origin.hpp"

namespace dillen::compatibility::hoi3::content {

struct BuildingDefinitionId
{
    std::uint64_t value = 0;

    explicit operator bool() const noexcept;
};

bool operator==(
    BuildingDefinitionId first,
    BuildingDefinitionId second
) noexcept;
bool operator!=(
    BuildingDefinitionId first,
    BuildingDefinitionId second
) noexcept;
bool operator<(
    BuildingDefinitionId first,
    BuildingDefinitionId second
) noexcept;

BuildingDefinitionId StableBuildingDefinitionId(
    std::string_view name
) noexcept;

// One entry of HOI3's common/buildings.txt, normalized.
//
// Every field is optional because the corpus omits what a building does not
// have, and the normalized form must say exactly that. Substituting a zero or
// a false here would be the importer deciding a default, which is the
// projection's job -- and an unrecoverable decision, because "the corpus said
// 0" and "the corpus said nothing" stop being distinguishable the moment they
// share a representation.
//
// The field set is the union of every key present in the real corpus file: six
// appear on all eleven buildings, two on most, and the remaining fourteen
// belong to one or two buildings each. That sparseness is a property of the
// source, not an accident of this struct.
struct BuildingDefinition
{
    BuildingDefinitionId id;
    std::string name;
    DefinitionOrigin origin;

    // Every number is a decimal, including the ones the corpus currently only
    // ever writes whole.
    //
    // `cost` is the argument: the file carries both 0.5 and 50 for it, so the
    // same field is fractional or whole depending on the building. Predicting
    // which of the others a patch or a mod will make fractional is not
    // something this layer can do, and being wrong would make the importer
    // reject content HOI3 itself accepts. A decimal holds every literal the
    // file can legally contain.
    //
    // Narrowing `time` to a day count or `max_level` to a level count is a
    // real decision and a useful one -- it just belongs in the projection,
    // where it becomes a declared Schema field kind somebody can read, rather
    // than an assumption buried in a parser.
    std::optional<double> completionSize;
    std::optional<double> cost;
    std::optional<double> time;
    std::optional<double> maxLevel;
    std::optional<bool> onMap;
    // A named practical/thing the corpus points at, carried as the symbol it
    // is. Resolving what it refers to is not this layer's business.
    std::string onCompletion;

    // Present on most.
    std::optional<bool> capital;
    std::optional<bool> visibility;

    // Building-specific.
    std::optional<bool> port;
    std::optional<bool> repair;
    std::optional<bool> orientation;
    std::optional<bool> showForProvince;
    std::optional<double> damageFactor;
    std::optional<double> airCapacity;
    std::optional<double> navalCapacity;
    std::optional<double> radarLevel;
    std::optional<double> fortLevel;
    std::optional<double> coastalFortLevel;
    std::optional<double> localAntiAir;
    std::optional<double> localUnderground;
    std::optional<double> infrastructure;
    std::optional<double> ic;
};

}
