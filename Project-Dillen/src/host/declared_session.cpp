#include "declared_session.hpp"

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

bool DeclaredSession::Prepare(const std::filesystem::path& path, StandaloneSessionReport& report,
    SessionPreparation preparation)
{
    authoring::SessionDeclaration declaration;
    StandaloneSessionConfig config;
    if (!LoadSessionDeclaration(path, declaration, config, report)) return false;
    config.preparation = preparation;
    if (preparation != SessionPreparation::ContentOnly && preparation != SessionPreparation::SingleDate)
        config.openings = declaration.openings;
    if (preparation == SessionPreparation::Frozen && !config.openings)
        return Failure(report, "The desktop session must declare its prepared openings");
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
    options.progress = progress ? std::move(progress) : config_.progress;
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
    StandaloneSession::ReleaseStaging(prepared_);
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
    if (!begun_ || !session_)
    {
        if (!prepared_) { message = "Prepare the session declaration before loading"; return false; }
        auto candidate = std::make_unique<StandaloneSession>();
        if (!candidate->RestorePrepared(prepared_, bytes, config_.eventRetention, message)) return false;
        if (config_.worldClock)
        {
            WorldClockReading reading;
            if (!ReadWorldClock(candidate->Runtime(), config_.worldClock->binding, reading, message)) return false;
        }
        session_ = std::move(candidate);
        StandaloneSession::ReleaseStaging(prepared_);
        selectedDate_.reset();
        begun_ = true;
        paused_ = true;
        return true;
    }
    const auto report = persistence::RuntimePersistenceService{}.Load(session_->Runtime(), bytes);
    message = report.message;
    if (report) paused_ = true;
    return static_cast<bool>(report);
}

}
