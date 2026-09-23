#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "frozen_presentation_catalog.hpp"
#include "frozen_runtime_catalog.hpp"
#include "map_command.hpp"
#include "presentation_view.hpp"
#include "query_binding.hpp"
#include "query_evaluator.hpp"

namespace dillen::presentation {

// What a panel shows for one province.
//
// The read side of the mechanism UI, and deliberately separate from anything
// that draws: it turns a province index into a list of labelled values, and a
// window is only one of the things that can consume that. Being drawable is
// not what makes it correct, so it is testable without a GPU -- the same split
// that kept the morph and the read model out of the backend.
//
// It reads through PresentationView like everything else here, so a panel
// cannot write, and it finds a province's mechanism through the same role
// bindings MapCommandTranslator resolves. Sharing that lookup is not laziness:
// if the panel and the command path disagreed about which instance a province
// owns, a player would read one province's numbers and command another's.
//
// The fields it shows are named by the caller, and a UI binding declares the
// same names in its `requires` block, so a panel that reads a field the
// Ruleset does not provide is refused at load time rather than showing blanks.

struct MechanismPanelField
{
    std::string label;
    // The compiled binding this read belongs to. This is the stable join key
    // for controls; Mechanism slots cannot identify Entity/Relation queries.
    std::uint32_t binding = UINT32_MAX;
    // The slot this value came from. A consumer matches on this rather than
    // on the label: after compilation the layout addresses fields by slot, and
    // matching two resolved slots cannot go wrong the way comparing two
    // strings that happen to look alike can.
    kernel::MechanismFieldSlotId slot;
    // Integers as themselves; decimals at the fixed-point INTERNAL scale
    // (10^4), exactly as ProvinceProjection carries them, so nothing between
    // the authoritative value and a rendered string rounds differently on a
    // different machine.
    std::int64_t value = 0;
    bool isDecimal = false;
    runtime::QueryEvaluationStatus status =
        runtime::QueryEvaluationStatus::Ok;
    std::string message;
    kernel::MechanismValueKind valueKind =
        kernel::MechanismValueKind::Null;
    std::vector<runtime::QueryEvaluationItem> items;
};

struct MechanismPanelReadout
{
    bool valid = false;
    kernel::EntityId entity;
    std::vector<MechanismPanelField> fields;
};

enum class MechanismPanelStatus
{
    Ok,
    NotBound,
    CatalogNotFrozen,
    DefinitionMissing,
    FieldMissing
};

class MechanismPanel
{
public:
    // Binds to what a compiled view already resolved.
    //
    // The view, not a list of names. Before this the panel was handed the
    // Definition and every field name, and COMPILED ITS OWN Query Bindings
    // from them -- so the layout's resolution and the reader's resolution
    // were two derivations of the same fact, agreeing because they happened
    // to read the same Catalog, with nothing comparing them.
    //
    // That also put a ceiling on what a layout could bind to. A named Query
    // has no field name to hand over and, when its subject is an Entity, no
    // Mechanism slot either; there was no way to express one through this
    // signature, so a Query-bound control would have compiled and then read
    // nothing at run time.
    MechanismPanelStatus Bind(
        const kernel::FrozenRuntimeCatalog& catalog,
        const CompiledPresentationView& view,
        std::string& message
    );

    bool IsBound() const noexcept { return bound_; }

    // An out-of-range or unbound province gives an invalid readout rather than
    // an empty one. "This province has no mechanism" and "this mechanism has
    // no values" are different answers and a panel should not conflate them.
    MechanismPanelReadout Read(
        const MapCommandTranslator& translator,
        const PresentationView& view,
        kernel::EntityId entity
    ) const;

private:
    struct BoundField
    {
        std::string label;
        std::uint32_t binding = UINT32_MAX;
        kernel::MechanismFieldSlotId slot;
        kernel::CompiledQueryBinding query;
    };

    bool bound_ = false;
    const kernel::FrozenRuntimeCatalog* catalog_ = nullptr;
    std::vector<BoundField> fields_;
};

}
