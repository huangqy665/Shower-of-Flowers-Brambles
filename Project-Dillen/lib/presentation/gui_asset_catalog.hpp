#pragma once

#include <string>
#include <string_view>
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
        return interpreter_;
    }

    gui::GuiDeclarativeDataStore CreateDataStore() const;

    const std::vector<std::string>& EntryWindows() const noexcept
    {
        return entryWindows_;
    }

    std::string_view DefaultWindow() const noexcept
    {
        return entryWindows_.empty()
            ? std::string_view{}
            : std::string_view(entryWindows_.front());
    }

    const std::vector<std::string>& LoadedSources() const noexcept
    {
        return loadedSources_;
    }

private:
    gui::GuiInterpreter interpreter_;
    gui::GuiDataRegistry defaults_;
    std::vector<std::string> entryWindows_;
    std::vector<std::string> loadedSources_;
};

}
