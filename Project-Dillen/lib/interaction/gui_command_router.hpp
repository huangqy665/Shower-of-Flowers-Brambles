#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

#include "gui_action_bridge.hpp"
#include "gui_declarative_data.hpp"
#include "gui_query_publisher.hpp"
#include "kernel_runtime.hpp"

namespace dillen::adapter {

struct GuiCommandResult
{
    bool handled = false;
    bool succeeded = false;
    std::string message;
    std::optional<runtime::SemanticTransactionResult> transaction;
    runtime::WorldQuerySnapshotHandle preview;
};

class GuiCommandRouter
{
public:
    using Subjects = GuiQueryPublisher::SubjectMap;
    using HostOperation = std::function<bool(const std::string&,
        const presentation::gui::GuiActionContext&, std::string&)>;
    using CurrentRuntime = std::function<runtime::KernelRuntime*()>;
    using ConditionEvaluator = std::function<bool(std::string_view, const presentation::gui::GuiDataRegistry&)>;

    bool Bind(const std::vector<presentation_contract::PresentationAsset>& assets,
        const kernel::FrozenRuntimeCatalog& catalog, std::string& message);
    GuiCommandResult Dispatch(const presentation::gui::GuiActionContext& action,
        const Subjects& subjects, presentation::gui::GuiDeclarativeDataStore& local,
        const GuiQueryPublisher& queries, runtime::KernelRuntime* runtime,
        const kernel::AlgorithmExecutionPolicy& policy, const HostOperation& host = {},
        const CurrentRuntime& current = {}, const ConditionEvaluator& evaluate = {}) const;

private:
    struct Input
    {
        std::string name, data, query, field, list;
        bool row = false;
    };
    struct Binding
    {
        std::string phase, subject, operation, list;
        std::optional<kernel::ContextPredicateId> predicate;
        std::string subjectQuery, subjectField;
        std::string condition, sourceWidget, sourceWidgetSource, eventSource, contextSubject;
        struct Step { std::string action, condition, list, rowSource; };
        std::vector<Step> steps;
        bool dispatch = false;
        bool subjectRow = false;
        bool requiresCurrent = false;
        std::optional<kernel::ContextEntryId> entry;
        kernel::ContextProgramId program;
        bool local = false;
        std::optional<GuiQueryPublisher> previewQueries;
        struct Role { std::string source, query, field; bool row = false; std::string list; };
        std::map<std::string, Role> roles;
        std::vector<Input> inputs;
        std::unordered_map<std::string, std::string> parameters;
    };
    std::map<std::tuple<std::string, std::string, std::string>, Binding> bindings_;
    kernel::RulesetFingerprint fingerprint_;
};

}
