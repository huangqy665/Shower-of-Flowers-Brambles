#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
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
};

class GuiCommandRouter
{
public:
    using Subjects = std::map<std::string, runtime::SemanticScopeSubject>;
    using HostOperation = std::function<bool(const std::string&,
        const presentation::gui::GuiActionContext&, std::string&)>;

    bool Bind(const std::vector<presentation_contract::PresentationAsset>& assets,
        const kernel::FrozenRuntimeCatalog& catalog, std::string& message);
    GuiCommandResult Dispatch(const presentation::gui::GuiActionContext& action,
        const Subjects& subjects, presentation::gui::GuiDeclarativeDataStore& local,
        const GuiQueryPublisher& queries, runtime::KernelRuntime* runtime,
        const kernel::AlgorithmExecutionPolicy& policy, const HostOperation& host = {}) const;

private:
    struct Input
    {
        std::string name, data, query, field, list;
        bool row = false;
    };
    struct Binding
    {
        std::string phase, subject, operation, predicate, list;
        std::string subjectQuery, subjectField;
        bool subjectRow = false;
        std::optional<kernel::ContextEntryId> entry;
        kernel::ContextProgramId program;
        bool local = false;
        struct Role { std::string source, query, field; bool row = false; };
        std::map<std::string, Role> roles;
        std::vector<Input> inputs;
        std::unordered_map<std::string, std::string> parameters;
    };
    std::map<std::string, Binding> bindings_;
    kernel::RulesetFingerprint fingerprint_;
};

}
