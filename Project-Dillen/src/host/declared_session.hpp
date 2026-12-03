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
    bool Select(std::optional<parser::NativeStateDate> date, StandaloneSessionReport& report);
    bool Begin(StandaloneSessionReport& report);
    void ReturnToSelection();
    void SetPaused(bool paused) noexcept;
    bool IsPaused() const noexcept;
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
    bool paused_ = true;
    bool begun_ = false;
};

}
