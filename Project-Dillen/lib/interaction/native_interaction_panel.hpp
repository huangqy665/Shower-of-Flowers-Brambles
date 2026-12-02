#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "gui_action_bridge.hpp"
#include "gui_data.hpp"
#include "kernel_runtime.hpp"
#include "native_source_layout.hpp"

namespace dillen::adapter {

struct NativeInteractionPanelSpec
{
    std::string dataPrefix;
    std::string windowName;
    std::string choiceListName;
    std::string choiceListSource;
    std::string choiceAction;
    bool allowPreviewInteraction = false;
    bool submitWithoutChoice = false;
    std::string visibilityPredicate;
    std::string directSubmitWidget;
    std::uint64_t contextCallSequence = 0;
};

class NativeInteractionPanel
{
public:
    NativeInteractionPanel() = default;
    NativeInteractionPanel(const NativeInteractionPanel&) = delete;
    NativeInteractionPanel& operator=(const NativeInteractionPanel&) = delete;

    bool Open(
        std::shared_ptr<const parser::NativeSourceDocument> document,
        std::size_t interactionIndex,
        NativeInteractionPanelSpec spec,
        runtime::SemanticEffectArguments arguments,
        std::string& message
    );
    bool Refresh(
        const runtime::KernelRuntime& runtime,
        const kernel::AlgorithmExecutionPolicy& policy
    );
    runtime::SemanticTransactionResult Submit(
        const presentation::gui::GuiActionContext& action,
        runtime::KernelRuntime& runtime,
        std::uint64_t currentTick,
        const kernel::AlgorithmExecutionPolicy& policy
    );
    std::vector<presentation::gui::GuiResolvedWidget> ResolveWidgets(
        const presentation::gui::GuiWindowRuntime& window,
        const presentation::gui::GuiLayoutContext& context,
        const presentation::gui::GuiListRuntimeState& listState = {},
        const presentation::gui::GuiRuntimeInputState& inputState = {}
    ) const;
    std::vector<presentation::gui::GuiTextCommand> BuildTextCommands(
        const presentation::gui::GuiWindowRuntime& window,
        const presentation::gui::GuiLayoutContext& context,
        const presentation::gui::GuiListRuntimeState& listState = {}
    ) const;
    void Close();
    const parser::NativeInteraction* Interaction() const noexcept;
    const presentation::gui::GuiDataRegistry& Data() const noexcept;
    const std::string& Message() const noexcept;
    const runtime::SemanticPredicateResult& Eligibility() const noexcept { return eligibility_; }

private:
    bool ValidateProgram(const kernel::FrozenRuntimeCatalog& catalog);
    void PublishChoices(bool enabled);

    std::shared_ptr<const parser::NativeSourceDocument> document_;
    std::size_t interactionIndex_ = 0;
    NativeInteractionPanelSpec spec_;
    runtime::SemanticEffectArguments arguments_;
    presentation::gui::GuiDataRegistry data_;
    std::vector<std::uint64_t> itemIds_;
    kernel::ContextProgramId program_;
    runtime::SemanticPredicateResult eligibility_;
    std::string message_;
    bool open_ = false;
    bool visible_ = false;
};

}
