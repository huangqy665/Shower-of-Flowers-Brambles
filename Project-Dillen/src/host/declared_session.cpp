#include "declared_session.hpp"

#include <fstream>

#include "runtime_persistence.hpp"

namespace dillen::host {
namespace {

bool Failure(StandaloneSessionReport& report, const std::string& message)
{
    report.status = StandaloneSessionStatus::InvalidConfiguration;
    report.message = message;
    return false;
}

}

bool LoadSessionDeclaration(const std::filesystem::path& path,
    authoring::SessionDeclaration& declaration, StandaloneSessionConfig& config,
    StandaloneSessionReport& report)
{
    report = {};
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (error || size > 1024 * 1024) return Failure(report, "Session declaration is missing or exceeds 1 MiB");
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return Failure(report, "Cannot open session declaration");
    std::string bytes(static_cast<std::size_t>(size), '\0');
    stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!stream || stream.peek() != std::char_traits<char>::eof()) return Failure(report, "Session declaration changed during reading");
    auto source = std::make_shared<parser::SourceBuffer>(1, path.generic_string(), path.generic_string(), std::move(bytes));
    parser::DiagnosticBag diagnostics;
    parser::ParseArtifact parsed;
    authoring::SessionDeclaration candidate;
    bool valid = frontend::ParseLanguageDocument(source, 0, 0, diagnostics, parsed);
    const auto* document = parsed.As<frontend::LanguageDocumentPtr>();
    valid = valid && document && *document
        && authoring::BindSessionDeclaration(*document, candidate, diagnostics);
    for (const auto& diagnostic : diagnostics.All()) report.diagnostics.push_back(parser::FormatDiagnostic(diagnostic, path.generic_string()));
    if (!valid) return Failure(report, "Invalid session declaration");
    StandaloneSessionConfig selected;
    selected.rulesets.root = {kernel::StableRulesetId(candidate.root.name), candidate.root.name, candidate.root.version};
    for (const auto& extension : candidate.extensions)
        selected.rulesets.extensions.push_back({kernel::StableRulesetId(extension.name), extension.name, extension.version});
    for (const auto& layer : candidate.sources)
    {
        StandaloneSourceLayerConfig configLayer;
        configLayer.name = layer.name;
        configLayer.root = (path.parent_path() / std::filesystem::u8path(layer.path)).lexically_normal();
        configLayer.priority = layer.priority;
        configLayer.virtualPrefix = layer.virtualPrefix;
        configLayer.includePatterns = layer.includes;
        configLayer.replacePaths = layer.replaces;
        selected.sources.push_back(std::move(configLayer));
    }
    selected.requireNativeSemanticBinding = candidate.requireNativeBinding;
    selected.nativeSourceRetention = candidate.retainAllSources ? NativeSourceRetention::All : NativeSourceRetention::Interactions;
    selected.eventRetention = candidate.retainEvents ? runtime::WorldEventRetention::Retained : runtime::WorldEventRetention::DispatchOnly;
    if (candidate.clock)
    {
        const auto& clock = *candidate.clock;
        selected.worldClock.emplace();
        selected.worldClock->binding = {
            kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId(clock.entityType), clock.entityDefinition)),
            kernel::StableComponentTypeId(clock.component), clock.version,
            clock.calendar, clock.originUnits, clock.originTick, clock.initialized,
            clock.unitsPerDay, clock.unitsPerTick, clock.monthLengths};
    }
    config = std::move(selected);
    declaration = std::move(candidate);
    return true;
}

bool DeclaredSession::Prepare(const std::filesystem::path& path, StandaloneSessionReport& report)
{
    authoring::SessionDeclaration declaration;
    StandaloneSessionConfig config;
    if (!LoadSessionDeclaration(path, declaration, config, report)) return false;
    auto prepared = StandaloneSession::Prepare(config, report);
    if (!prepared) return false;
    session_.reset();
    selectedDate_.reset();
    declaration_ = std::move(declaration);
    config_ = std::move(config);
    prepared_ = std::move(prepared);
    paused_ = true;
    begun_ = false;
    return true;
}

bool DeclaredSession::Select(std::optional<parser::NativeStateDate> date, StandaloneSessionReport& report,
    std::function<void(const std::string&)> progress)
{
    report = {};
    if (!prepared_) return Failure(report, "Session declaration is not prepared");
    if (config_.worldClock && !date) return Failure(report, "A declared clock requires an explicit start date");
    if (session_ && !begun_ && ((!date && !selectedDate_) ||
        (date && selectedDate_ && selectedDate_->year == date->year &&
         selectedDate_->month == date->month && selectedDate_->day == date->day))) return true;
    StandaloneStartOptions options;
    options.progress = std::move(progress);
    options.nativeStateDate = date;
    options.worldClock = config_.worldClock;
    options.eventRetention = config_.eventRetention;
    options.pauseAfterInitialProgram = declaration_.previewUntil;
    if (options.worldClock) options.worldClock->initialDate = {date->year, date->month, date->day, 0};
    auto candidate = std::make_unique<StandaloneSession>();
    if (!candidate->StartPrepared(prepared_, options, report)) return false;
    session_ = std::move(candidate);
    selectedDate_ = date;
    paused_ = true;
    begun_ = false;
    return true;
}

bool DeclaredSession::Begin(StandaloneSessionReport& report, std::function<void(const std::string&)> progress)
{
    report = {};
    if (!session_) return Failure(report, "No world has been selected");
    if (!session_->FinishInitialization(report, std::move(progress)))
    {
        if (!session_->IsReady()) ReturnToSelection();
        return false;
    }
    begun_ = true;
    return true;
}

void DeclaredSession::ReturnToSelection()
{
    session_.reset();
    selectedDate_.reset();
    begun_ = false;
    paused_ = true;
}

void DeclaredSession::SetPaused(bool paused) noexcept { paused_ = paused; }
bool DeclaredSession::IsPaused() const noexcept { return paused_; }
StandaloneSession* DeclaredSession::Session() noexcept { return session_.get(); }
const authoring::SessionDeclaration& DeclaredSession::Declaration() const noexcept { return declaration_; }

const std::vector<presentation_contract::PresentationAsset>& DeclaredSession::PresentationAssets() const
{
    return StandaloneSession::PreparedPresentationAssets(prepared_);
}

bool DeclaredSession::Advance(std::uint64_t ticks, std::uint64_t& completed, std::string& message)
{
    completed = 0;
    if (!begun_ || !session_) { message = "Session has not begun"; return false; }
    if (paused_) { message.clear(); return true; }
    if (!config_.worldClock) { message = "No world clock was declared"; return false; }
    return AdvanceWorldClock(session_->Runtime(), config_.worldClock->binding, ticks, completed, message);
}

bool DeclaredSession::Save(std::vector<std::uint8_t>& bytes, std::string& message) const
{
    if (!begun_ || !session_) { message = "Cannot save an uninitialized session"; return false; }
    const auto report = persistence::RuntimePersistenceService{}.Save(session_->Runtime(), bytes);
    message = report.message;
    return static_cast<bool>(report);
}

bool DeclaredSession::Load(const std::vector<std::uint8_t>& bytes, std::string& message)
{
    if (!begun_ || !session_) { message = "Cannot load before initializing the declared world"; return false; }
    const auto report = persistence::RuntimePersistenceService{}.Load(session_->Runtime(), bytes);
    message = report.message;
    if (report) paused_ = true;
    return static_cast<bool>(report);
}

}
