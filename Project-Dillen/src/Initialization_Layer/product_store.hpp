#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "standalone_session.hpp"

namespace dillen::initialization {

class ProductStore
{
public:
    explicit ProductStore(const host::StandaloneSessionConfig& config);
    bool Enabled() const noexcept { return !directory_.empty(); }
    bool Required() const noexcept { return required_; }
    bool Refresh() const noexcept { return refresh_; }
    const std::string& Identity() const noexcept { return identity_; }
    bool Read(const std::string& name, std::string& bytes) const;
    bool Read(const std::string& name, std::vector<std::uint8_t>& bytes) const;
    void Write(const std::string& name, std::string_view bytes) const;
    bool Contains(const std::string& name) const;

private:
    template<class Buffer> bool ReadBytes(const std::string& name, Buffer& bytes) const;
    std::filesystem::path directory_;
    std::string identity_;
    bool required_ = false;
    bool refresh_ = false;
};

std::string Setting(const char* name);
std::string BookmarkProduct(const host::StandaloneStartOptions& options);
std::function<void(const std::string&)> InitializationTrace();

}
