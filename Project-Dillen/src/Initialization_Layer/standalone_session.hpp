#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "authoring_pipeline.hpp"
#include "authoritative_world.hpp"
#include "initial_world_builder.hpp"
#include "kernel_runtime.hpp"
#include "native_source_layout.hpp"
#include "native_semantic_binding.hpp"
#include "session_declaration.hpp"
#include "world_clock.hpp"
#include "standalone_memory_profile.hpp"
#include "worker_pool.hpp"

namespace dillen::host {

struct StandaloneSourceLayerConfig
{
    std::string name;
    std::filesystem::path root;
    int priority = 0;
    std::vector<std::string> replacePaths;
    std::string virtualPrefix;
    std::vector<std::string> includePatterns;
};

// Which parsed native documents the session keeps once it is ready.
//
// All keeps every document and its operator table, for tools that re-bind
// or edit sources after Start. Interactions keeps only the documents of
// bindings that declare interactions -- what event / decision panels open --
// and detaches their operator tables, so the AST of every history, static
// and assembly file and the shared operator-library syntax are released
// once compilation and history initialization no longer need them.
enum class NativeSourceRetention
{
    All,
    Interactions
};

enum class SessionPreparation
{
    Interactive,
    Frozen,
    ExportOpenings,
    SingleDate,
    ContentOnly
};

struct StandaloneSessionConfig
{
    std::vector<StandaloneSourceLayerConfig> sources;
    std::filesystem::path contentRoot;
    std::string sourceLayerName = "standalone_content";
    int sourcePriority = 0;
    authoring::AuthoringLaunchSelection rulesets;
    bool requireNativeSemanticBinding = false;
    NativeSourceRetention nativeSourceRetention = NativeSourceRetention::All;
    runtime::WorldEventRetention eventRetention = runtime::WorldEventRetention::Retained;
    std::optional<parser::NativeStateDate> nativeStateDate;
    std::optional<WorldClockConfiguration> worldClock;
    std::function<void(const std::string&)> progress;
    StandaloneMemoryProfileSink memoryProfile;
    std::string memoryProfileProgram;
    // Threads for source reading, parsing and independent Effect Block
    // iterations, counting the calling thread. Zero takes the
    // DILLEN_WORKER_THREADS environment variable when it is set, otherwise
    // the machine's hardware concurrency. One runs everything in place.
    // Results are identical for every count.
    std::size_t workerThreads = 0;
    bool prepareProducts = false;
    std::optional<authoring::SessionOpeningDeclaration> openings;
    SessionPreparation preparation = SessionPreparation::Interactive;
};

enum class StandaloneSessionStatus
{
    Ready,
    InvalidConfiguration,
    FrontendRegistrationFailed,
    CatalogBuildFailed,
    ParseFailed,
    ResolveFailed,
    NativeSemanticBindFailed,
    WorldBuildFailed,
    NativeStateBindFailed,
    NativeStateApplyFailed,
    InitialWorldProgramFailed,
    ClockInitializationFailed
};

struct StandaloneSessionReport
{
    StandaloneSessionStatus status = StandaloneSessionStatus::Ready;
    std::string message;
    std::vector<std::string> diagnostics;
    std::vector<world::InitialWorldBuildIssue> worldIssues;

    explicit operator bool() const noexcept;
};

struct StandaloneStartOptions
{
    std::optional<parser::NativeStateDate> nativeStateDate;
    std::optional<WorldClockConfiguration> worldClock;
    runtime::WorldEventRetention eventRetention = runtime::WorldEventRetention::Retained;
    std::function<void(const std::string&)> progress;
    StandaloneMemoryProfileSink memoryProfile;
    std::string memoryProfileProgram;
    std::size_t workerThreads = 0;
    std::string pauseAfterInitialProgram;
};

struct StandaloneSessionPreparation;
struct StandaloneSessionContent;
struct StandaloneInitializationContinuation;

class StandaloneSession
{
public:
    StandaloneSession();
    ~StandaloneSession();
    StandaloneSession(const StandaloneSession&) = delete;
    StandaloneSession& operator=(const StandaloneSession&) = delete;

    using Prepared = std::shared_ptr<const StandaloneSessionPreparation>;
    static Prepared Prepare(const StandaloneSessionConfig& config, StandaloneSessionReport& report);
    static void ReleaseStaging(const Prepared& prepared);
    static const std::vector<presentation_contract::PresentationAsset>& PreparedPresentationAssets(const Prepared& prepared);
    bool RestorePrepared(Prepared prepared, const std::vector<std::uint8_t>& bytes,
        runtime::WorldEventRetention retention, std::string& message);
    bool StartPrepared(Prepared prepared, const StandaloneStartOptions& options, StandaloneSessionReport& report);
    bool HasDeferredInitialization() const noexcept;
    bool FinishInitialization(StandaloneSessionReport& report, std::function<void(const std::string&)> progress = {});
    bool Start(
        const StandaloneSessionConfig& config,
        StandaloneSessionReport& report
    );
    void Reset();

    bool IsReady() const noexcept;
    const kernel::FrozenRuntimeCatalog& Catalog() const;
    const kernel::StaticDefinitionRegistry& StaticDefinitions() const;
    const authoring::NativeEffectCommand* FindNativeEffectCommand(const std::string& library, const std::string& operation) const;
    // Presentation, which is not in the Runtime Catalog and must not be: a
    // Presentation Package is outside the determinism closure, so it has its
    // own identity rather than a place in the one a save validates against.
    const std::vector<presentation_contract::PresentationAsset>& PresentationAssets() const;
    presentation_contract::PresentationFingerprint PresentationFingerprint() const;
    const world::AuthoritativeWorld& World() const;
    const std::vector<std::shared_ptr<const parser::NativeSourceDocument>>&
    NativeSources() const;
    const std::vector<authoring::BoundNativeInteraction>&
    BoundNativeInteractions() const;
    const source::SourceMap& AuthoringSourceMap() const;
    runtime::KernelRuntime& Runtime();
    const runtime::KernelRuntime& Runtime() const;

private:
    bool RunInitialPrograms(std::size_t stop, const StandaloneStartOptions& options, StandaloneSessionReport& report);
    std::shared_ptr<const StandaloneSessionContent> content_;
    world::AuthoritativeWorld world_;
    // Declared before the runtime, which holds it, so it is destroyed after.
    std::unique_ptr<kernel::WorkerPool> workers_;
    std::unique_ptr<runtime::KernelRuntime> runtime_;
    std::unique_ptr<StandaloneInitializationContinuation> initialization_;
};

}
