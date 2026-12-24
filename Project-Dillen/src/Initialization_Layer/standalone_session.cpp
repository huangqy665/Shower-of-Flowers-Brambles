#include "standalone_session.hpp"

#include <stdexcept>
#include <utility>

#include "prepared_content.hpp"

namespace dillen::host {

StandaloneSessionReport::operator bool() const noexcept
{
    return status == StandaloneSessionStatus::Ready;
}

const std::vector<presentation_contract::PresentationAsset>&
StandaloneSession::PreparedPresentationAssets(const Prepared& prepared)
{
    if (!prepared) throw std::logic_error("Standalone session is not prepared");
    return prepared->content->data->presentationAssets;
}

StandaloneSession::StandaloneSession() = default;
StandaloneSession::~StandaloneSession() = default;

bool StandaloneSession::Start(const StandaloneSessionConfig& config, StandaloneSessionReport& report)
{
    Reset();
    if (config.nativeStateDate && !parser::IsValidNativeStateDate(*config.nativeStateDate))
    {
        report = {};
        report.status = StandaloneSessionStatus::InvalidConfiguration;
        report.message = "native state date must have positive components";
        return false;
    }
    auto prepared = Prepare(config, report);
    if (!prepared) return false;
    StandaloneStartOptions options;
    options.nativeStateDate = config.nativeStateDate;
    options.worldClock = config.worldClock;
    options.eventRetention = config.eventRetention;
    options.progress = config.progress;
    options.memoryProfile = config.memoryProfile;
    options.memoryProfileProgram = config.memoryProfileProgram;
    options.workerThreads = config.workerThreads;
    return StartPrepared(std::move(prepared), options, report);
}

void StandaloneSession::Reset()
{
    initialization_.reset();
    runtime_.reset();
    world_ = {};
    content_.reset();
}

bool StandaloneSession::IsReady() const noexcept
{
    return runtime_ != nullptr && content_ != nullptr;
}

const kernel::FrozenRuntimeCatalog& StandaloneSession::Catalog() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return content_->data->catalog;
}

const kernel::StaticDefinitionRegistry& StandaloneSession::StaticDefinitions() const
{
    if (!IsReady()) throw std::logic_error("Standalone session is not ready");
    return content_->data->staticDefinitions;
}

const std::vector<presentation_contract::PresentationAsset>&
StandaloneSession::PresentationAssets() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return content_->data->presentationAssets;
}

presentation_contract::PresentationFingerprint
StandaloneSession::PresentationFingerprint() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return content_->data->presentationFingerprint;
}

const world::AuthoritativeWorld& StandaloneSession::World() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return world_;
}

const std::vector<std::shared_ptr<const parser::NativeSourceDocument>>&
StandaloneSession::NativeSources() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return content_->nativeSources;
}

const authoring::NativeEffectCommand* StandaloneSession::FindNativeEffectCommand(
    const std::string& library, const std::string& operation) const
{
    if (!IsReady()) return nullptr;
    const auto& commands = content_->data->nativeCommands;
    const auto found = commands.find({library, operation});
    return found == commands.end() ? nullptr : &found->second;
}

const std::vector<authoring::BoundNativeInteraction>&
StandaloneSession::BoundNativeInteractions() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return content_->boundNativeInteractions;
}

const source::SourceMap& StandaloneSession::AuthoringSourceMap() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return content_->sourceMap;
}

runtime::KernelRuntime& StandaloneSession::Runtime()
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return *runtime_;
}

const runtime::KernelRuntime& StandaloneSession::Runtime() const
{
    if (!IsReady())
    {
        throw std::logic_error("Standalone session is not ready");
    }
    return *runtime_;
}

}
