#include "frozen_presentation_catalog.hpp"

#include "hash_primitive.hpp"

namespace dillen::presentation {

PresentationViewId StablePresentationViewId(std::string_view canonicalName)
{
    // Its own domain, separate from the control kinds' -- see the note in
    // presentation_schema.cpp. These two used to share a hash space, so
    // `StablePresentationViewId("x") == StableControlKindId("x")` was true
    // and nothing but the strong types noticed.
    return {hash_register::HashSymbol("presentation_view:", canonicalName)};
}

const CompiledPresentationView* FrozenPresentationCatalog::FindView(
    PresentationViewId id
) const
{
    for (const CompiledPresentationView& view : views_)
    {
        if (view.id == id)
        {
            return &view;
        }
    }
    return nullptr;
}

const CompiledPresentationView* FrozenPresentationCatalog::FindView(
    std::string_view name
) const
{
    return FindView(StablePresentationViewId(name));
}

const presentation_contract::PresentationAsset* FrozenPresentationCatalog::FindAsset(
    std::string_view kind
) const
{
    for (const presentation_contract::PresentationAsset& asset : assets_)
    {
        if (asset.kind == kind)
        {
            return &asset;
        }
    }
    return nullptr;
}

}
