#pragma once

#include "session_declaration.hpp"
#include "standalone_session.hpp"

namespace dillen::host {

bool LoadSessionDeclaration(const std::filesystem::path& path,
    authoring::SessionDeclaration& declaration, StandaloneSessionConfig& config,
    StandaloneSessionReport& report);

class DeclaredSession
{
public:
    bool Prepare(const std::filesystem::path& path, StandaloneSessionReport& report);
    bool Select(std::optional<parser::NativeStateDate> date, StandaloneSessionReport& report,
        std::function<void(const std::string&)> progress = {});
    bool Begin(StandaloneSessionReport& report, std::function<void(const std::string&)> progress = {});
    void ReturnToSelection();
    void SetPaused(bool paused) noexcept;
    bool IsPaused() const noexcept;
    bool HasBegun() const noexcept { return begun_; }
    const std::optional<parser::NativeStateDate>& SelectedDate() const noexcept { return selectedDate_; }
    const std::vector<presentation_contract::PresentationAsset>& PresentationAssets() const;
    bool Advance(std::uint64_t ticks, std::uint64_t& completed, std::string& message);
    bool Save(std::vector<std::uint8_t>& bytes, std::string& message) const;
    bool Load(const std::vector<std::uint8_t>& bytes, std::string& message);
    StandaloneSession* Session() noexcept;
    const authoring::SessionDeclaration& Declaration() const noexcept;

private:
    authoring::SessionDeclaration declaration_;
    StandaloneSessionConfig config_;
    StandaloneSession::Prepared prepared_;
    std::unique_ptr<StandaloneSession> session_;
    std::optional<parser::NativeStateDate> selectedDate_;
    bool paused_ = true;
    bool begun_ = false;
};

}
