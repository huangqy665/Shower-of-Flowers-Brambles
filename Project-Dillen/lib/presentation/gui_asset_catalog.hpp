#pragma once

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "gui_interpreter.hpp"
#include "gui_declarative_data.hpp"
#include "presentation_asset.hpp"

namespace dillen::presentation {

enum class GuiAssetCatalogStatus
{
    Ok,
    NoSources,
    DeclarationInvalid,
    SourceMissing,
    DigestMismatch,
    ParseFailed,
    EntryWindowMissing
};

// Compiles Package-owned GUI source assets into one interpreter instance.
//
// Source discovery and precedence stay in the Presentation Package boundary:
// every `gui_source` asset names one digest-checked payload and an explicit
// load_order. The interpreter receives bytes in that stable order and never
// scans a product directory to decide which declaration wins.
class GuiAssetCatalog
{
public:
    GuiAssetCatalogStatus Load(
        const std::vector<presentation_contract::PresentationAsset>& assets,
        std::string& message
    );

    const gui::GuiInterpreter& Interpreter() const noexcept
    {
        return data_->interpreter;
    }

    gui::GuiDeclarativeDataStore CreateDataStore() const;
    std::shared_ptr<const gui::GuiConditions> PrepareBindingConditions(
        const std::vector<presentation_contract::PresentationAsset>& assets) const;
    const std::shared_ptr<const gui::GuiConditions>& Conditions() const { return data_->defaults.Conditions(); }
    const gui::GuiObject* FindGraphic(std::string_view group, std::string_view type, std::string_view name) const;

    const std::vector<std::string>& EntryWindows() const noexcept
    {
        return data_->entryWindows;
    }

    std::string_view DefaultWindow() const noexcept
    {
        return EntryWindows().empty()
            ? std::string_view{}
            : std::string_view(EntryWindows().front());
    }

    const std::vector<std::string>& LoadedSources() const noexcept
    {
        return data_->loadedSources;
    }

private:
    struct Data
    {
        gui::GuiInterpreter interpreter;
        gui::GuiDataRegistry defaults;
        std::vector<std::string> entryWindows;
        std::vector<std::string> loadedSources;
        std::map<std::tuple<std::string_view, std::string_view, std::string_view>, const gui::GuiObject*> graphics;
    };
    std::shared_ptr<const Data> data_ = std::make_shared<const Data>();
};

}
