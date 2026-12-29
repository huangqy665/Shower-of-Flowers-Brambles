#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <map>
#include <functional>
#include <string>
#include <vector>

#include "gui_action_bridge.hpp"
#include "gui_data.hpp"
#include "kernel_runtime.hpp"
#include "native_source_layout.hpp"
#include "presentation_asset.hpp"

namespace dillen::adapter {

struct NativePendingAudience;
struct NativeFieldProjection;
struct NativeInteractionOutline;
class GuiQueryPublisher;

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
    std::string title, description;
    bool hideIneligible = false;
    std::shared_ptr<const NativePendingAudience> pendingAudience;
    std::shared_ptr<const presentation_contract::PresentationAsset> contextQueries;
    std::shared_ptr<const GuiQueryPublisher> contextPlan;
    std::shared_ptr<const NativeFieldProjection> rowFields;
    std::int64_t choiceLastOffset = 0, choiceStride = 0;
    std::vector<std::map<std::string, std::string>> choiceText;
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
    const NativeInteractionPanelSpec& Spec() const noexcept { return spec_; }
    const presentation::gui::GuiDataRegistry& Data() const noexcept;
    void Project(presentation::gui::GuiDataRegistry& destination, bool remove = false) const;
    const std::string& Message() const noexcept;
    const runtime::SemanticPredicateResult& Eligibility() const noexcept { return eligibility_; }

private:
    bool ValidateProgram(const kernel::FrozenRuntimeCatalog& catalog);
    void PublishContext(const runtime::KernelRuntime& runtime, const kernel::AlgorithmExecutionPolicy& policy);
    void PublishChoices(bool enabled);

    std::shared_ptr<const parser::NativeSourceDocument> document_;
    std::size_t interactionIndex_ = 0;
    NativeInteractionPanelSpec spec_;
    runtime::SemanticEffectArguments arguments_;
    std::shared_ptr<GuiQueryPublisher> contextQueries_;
    presentation::gui::GuiDataRegistry data_;
    std::vector<std::uint64_t> itemIds_;
    std::vector<kernel::ContextEntryId> choiceEntries_;
    kernel::ContextProgramId program_;
    runtime::SemanticPredicateResult eligibility_;
    std::string message_;
    bool open_ = false;
    bool visible_ = false;
};

class NativeInteractionBinding
{
public:
    using Subjects = std::map<std::string, runtime::SemanticScopeSubject>;
    using Localize = std::function<std::string(std::string_view)>;
    bool Bind(const presentation_contract::PresentationAsset& asset,
        const std::vector<std::shared_ptr<const parser::NativeSourceDocument>>& documents,
        const kernel::FrozenRuntimeCatalog& catalog, std::string& message);
    bool LinkLayout(const std::map<std::string, NativeInteractionBinding>& bindings, std::string& message);
    bool Publish(const runtime::KernelRuntime& runtime, const Subjects& subjects,
        presentation::gui::GuiDataRegistry& data, const kernel::AlgorithmExecutionPolicy& policy,
        const Localize& localize, std::string& message, bool sameOpenDirectory = false) const;
    bool RetainsDirectory() const noexcept { return disableOnly_; }
    bool CanSubmit(const presentation::gui::GuiListItem& item) const;
    bool Open(std::uint64_t row, const Subjects& subjects, NativeInteractionPanel& panel,
        std::string& message, std::uint64_t pendingSequence = 0, const Localize& localize = {}) const;
    bool AcceptsPending(const runtime::PendingContextCall& call, const runtime::KernelRuntime& runtime) const;
    bool OpenPending(const runtime::PendingContextCall& call, const runtime::KernelRuntime& runtime, NativeInteractionPanel& panel,
        const Localize& localize, std::string& message) const;
    std::uint64_t FindIdentity(std::string_view identity) const;
    bool Contains(std::uint64_t row) const;
    Subjects SelectSubjects(const Subjects& available, const std::string& subjectAlias = {}) const;
    const std::string& ListName() const noexcept { return listName_; }
    const std::string& SubjectName() const noexcept { return subject_; }
    const NativeInteractionPanelSpec& Spec() const noexcept { return spec_; }
private:
    struct Row
    {
        std::shared_ptr<const parser::NativeSourceDocument> document;
        std::size_t index = 0;
        std::uint64_t id = 0;
        std::string titleKey, descriptionKey;
    };
    NativeInteractionPanelSpec SpecFor(const Row& row, const Localize& localize, bool includeChoices = true) const;
    bool OpenRow(const Row& row, const Subjects& subjects, NativeInteractionPanel& panel,
        NativeInteractionPanelSpec spec, std::string& message) const;
    bool OpenWithArguments(const Row& row, runtime::SemanticEffectArguments arguments, NativeInteractionPanel& panel,
        NativeInteractionPanelSpec spec, std::string& message) const;
    NativeInteractionPanelSpec spec_;
    std::string listName_, subject_;
    std::string inspectionList_, inspectionOpen_;
    std::string layoutRole_, layoutBinding_;
    std::shared_ptr<const NativeInteractionPanelSpec> alternateLayout_;
    std::shared_ptr<const NativeInteractionOutline> outline_;
    bool inspectDisabled_ = false;
    bool eligibleReverseFirst_ = false;
    bool disableOnly_ = false;
    std::map<std::string, std::string> roles_;
    std::vector<Row> rows_;
    std::map<std::uint64_t, std::size_t> rowIndex_;
};

}
