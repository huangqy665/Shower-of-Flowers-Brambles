#include "mechanism_panel.hpp"

#include <variant>

#include "algorithm_execution_budget.hpp"
#include "fixed_point.hpp"
#include "mechanism_ids.hpp"
#include "query_evaluator.hpp"

namespace dillen::presentation {

MechanismPanelStatus MechanismPanel::Bind(
    const kernel::FrozenRuntimeCatalog& catalog,
    const CompiledPresentationView& view,
    std::string& message
)
{
    bound_ = false;
    catalog_ = nullptr;
    fields_.clear();

    if (!catalog.IsFrozen())
    {
        message = "the Runtime Catalog is not frozen";
        return MechanismPanelStatus::CatalogNotFrozen;
    }
    // A Definition is required only when something reads one.
    //
    // Every binding used to be a Mechanism field, so "the view has a
    // Definition" and "the view reads something" were the same statement. A
    // Query rooted on an Entity reads the province itself and resolves to no
    // Definition at all, and a view made only of those is a panel that shows
    // geography -- refusing it for having no Mechanism would be refusing it
    // for not being the panel this class was originally written for.
    bool needsDefinition = false;
    for (std::size_t index = 0; index < view.bindings.size(); ++index)
    {
        const CompiledViewBinding& binding = view.bindings[index];
        needsDefinition = needsDefinition
            || binding.query.subject
                == kernel::QuerySubjectKind::MechanismInstance;
    }
    if (needsDefinition
        && (!view.definition
            || catalog.FindDefinition(view.definition) == nullptr))
    {
        message = "the view's Definition is not in this Ruleset";
        return MechanismPanelStatus::DefinitionMissing;
    }

    fields_.reserve(view.bindings.size());
    for (std::size_t index = 0; index < view.bindings.size(); ++index)
    {
        const CompiledViewBinding& binding = view.bindings[index];
        if (!binding.query.resolved)
        {
            message = "the view carries an unresolved binding";
            return MechanismPanelStatus::FieldMissing;
        }
        // The cross-Ruleset guard, kept.
        //
        // The binding is no longer recompiled -- that was the bug this change
        // removes -- but a view compiled against ANOTHER Ruleset would carry
        // slots that are merely plausible here, and a resolved index cannot
        // report that on its own. Re-resolving the name is cheap and is the
        // one check that still means something once the binding itself is
        // taken on trust.
        //
        // Only field bindings can be checked this way. A named Query resolves
        // through a Scope and has no field name to look up; its guard is the
        // Ruleset Fingerprint the Presentation Catalog is sealed with.
        if (!binding.field.empty())
        {
            const auto slot = catalog.ResolveDefinitionFieldSlot(
                view.definition,
                binding.field
            );
            if (!slot || *slot != binding.slot)
            {
                message = "field " + binding.field
                    + " does not resolve to the slot the view compiled";
                return MechanismPanelStatus::FieldMissing;
            }
        }
        fields_.push_back({
            binding.field,
            static_cast<std::uint32_t>(index),
            binding.slot,
            binding.query
        });
    }
    catalog_ = &catalog;
    bound_ = true;
    return MechanismPanelStatus::Ok;
}

MechanismPanelReadout MechanismPanel::Read(
    const MapCommandTranslator& translator,
    const PresentationView& view,
    kernel::EntityId entity
) const
{
    MechanismPanelReadout readout;
    readout.entity = entity;
    if (!bound_ || catalog_ == nullptr || !view.IsBound())
    {
        return readout;
    }
    // The same lookup the command path uses. If these two ever diverged a
    // player would read one province's numbers and command another's.
    //
    // Absent is only fatal when a binding actually needs it: a panel made of
    // Entity-rooted Queries reads the province, and a province with no
    // Mechanism instance is an ordinary thing for it to be asked about.
    const kernel::MechanismInstanceId instance =
        translator.InstanceFor(entity);
    if (!instance)
    {
        for (const BoundField& field : fields_)
        {
            if (field.query.subject
                == kernel::QuerySubjectKind::MechanismInstance)
            {
                return readout;
            }
        }
    }

    kernel::AlgorithmExecutionPolicy policy;
    runtime::AlgorithmExecutionBudget budget(policy);
    readout.fields.reserve(fields_.size());
    for (const BoundField& field : fields_)
    {
        // Which subject this binding was declared about.
        //
        // A field binding is about the Mechanism instance governing the
        // province; a Query rooted on an Entity is about the province itself.
        // Handing either one the other's id is not a type error anywhere --
        // both are 64-bit numbers -- so it would fault on every frame with a
        // message about the wrong Definition, which is a long way from
        // "this Query is about the province".
        runtime::QuerySubject subject;
        subject.kind = field.query.subject;
        switch (field.query.subject)
        {
        case kernel::QuerySubjectKind::Entity:
            subject.id = entity.value;
            break;
        case kernel::QuerySubjectKind::MechanismInstance:
            subject.id = instance.value;
            break;
        case kernel::QuerySubjectKind::StaticDefinition:
            subject.id = field.query.staticDefinition.value;
            break;
        case kernel::QuerySubjectKind::World:
            subject.id = 0;
            break;
        case kernel::QuerySubjectKind::Relation:
            // A panel is rooted on one Entity. A Relation-rooted Query needs
            // a relation item supplied by a repeater context, which this
            // top-level readout deliberately does not invent.
            subject.id = 0;
            break;
        }
        const runtime::QueryEvaluationResult query =
            runtime::EvaluateQueryBinding(
                field.query,
                view.World(),
                *catalog_,
                subject,
                budget
            );
        MechanismPanelField entry;
        entry.label = field.label;
        entry.binding = field.binding;
        entry.slot = field.slot;
        entry.status = query.status;
        entry.message = query.message;
        entry.valueKind = query.valueKind;
        entry.items = query.items;
        const kernel::MechanismValue* value = entry.items.size() == 1
            ? &entry.items.front().value
            : nullptr;
        if (value != nullptr)
        {
            if (const auto* integer =
                    std::get_if<std::int64_t>(&value->data))
            {
                entry.value = *integer;
            }
            else if (const auto* decimal = std::get_if<double>(&value->data))
            {
                const kernel::FixedPointValue scaled =
                    kernel::DecimalToInternal(*decimal);
                if (!scaled)
                {
                    return {};
                }
                entry.value = scaled.scaled;
                entry.isDecimal = true;
            }
            else if (const auto* flag = std::get_if<bool>(&value->data))
            {
                entry.value = *flag ? 1 : 0;
            }
        }
        readout.fields.push_back(std::move(entry));
    }
    readout.valid = true;
    return readout;
}

}
