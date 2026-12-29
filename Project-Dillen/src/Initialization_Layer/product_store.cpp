#include "product_store.hpp"

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>

#include "archive.hpp"
#include "input_manifest.hpp"
#include "source_provenance.hpp"

namespace dillen::initialization {

namespace fs = std::filesystem;

std::string Setting(const char* name)
{
#ifdef _WIN32
    char* buffer = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&buffer, &length, name) || !buffer) return {};
    std::string result(buffer);
    std::free(buffer);
    return result;
#else
    const auto* value = std::getenv(name);
    return value ? value : "";
#endif
}

std::function<void(const std::string&)> InitializationTrace()
{
    if (Setting("DILLEN_INITIALIZATION_TRACE") != "1") return {};
    return [start = std::chrono::steady_clock::now()](const std::string& stage) {
        const auto elapsed = std::chrono::steady_clock::now() - start;
        std::cerr << "DILLEN_INIT " << std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()
            << " ms " << stage << '\n';
    };
}

ProductStore::ProductStore(const host::StandaloneSessionConfig& config)
{
    const auto policy = Setting("DILLEN_INITIALIZATION_MODE");
    required_ = policy == "required" || config.preparation == host::SessionPreparation::Frozen;
    if (required_ && (policy == "refresh" || policy == "memory"))
        throw std::runtime_error("Frozen sessions cannot compile or refresh initialization products");
    if (!config.prepareProducts)
    {
        if (required_) throw std::runtime_error("Prepared-only mode requires a cacheable session declaration");
        return;
    }
    refresh_ = policy == "refresh";
    if (policy == "memory") return;
    if (!policy.empty() && policy != "auto" && policy != "required" && !refresh_)
        throw std::runtime_error("Invalid DILLEN_INITIALIZATION_MODE");
    if (config.nativeSourceRetention != host::NativeSourceRetention::Interactions || config.requireNativeSemanticBinding)
        throw std::runtime_error("Persistent initialization requires detached native sources");
    auto root = fs::u8path(Setting("DILLEN_INITIALIZATION_CACHE"));
    if (root.empty())
    {
#ifdef _WIN32
        auto local = fs::u8path(Setting("LOCALAPPDATA"));
#else
        auto local = fs::u8path(Setting("XDG_CACHE_HOME"));
        if (local.empty() && !Setting("HOME").empty()) local = fs::u8path(Setting("HOME")) / ".cache";
#endif
        if (local.empty())
        {
            if (required_) throw std::runtime_error("No local initialization cache configured");
            return;
        }
        root = local / "Dillen" / "initialization";
    }
    const auto inputs = InputFingerprint(config);
    identity_ = source::ComputeSourceContentDigest(std::string(DILLEN_PRODUCT_ABI) + inputs);
    directory_ = fs::absolute(root).lexically_normal() / identity_;
}

std::string BookmarkProduct(const host::StandaloneStartOptions& options)
{
    std::string parameters;
    Archive archive(parameters);
    archive(options.nativeStateDate, options.worldClock, options.eventRetention);
    archive.Finish();
    return "world-" + source::ComputeSourceContentDigest(parameters);
}

bool ProductStore::Contains(const std::string& name) const
{
    return Enabled() && fs::is_regular_file(directory_ / name);
}

template<class Buffer>
bool ProductStore::ReadBytes(const std::string& name, Buffer& bytes) const
{
    if (!Contains(name)) return false;
    const auto file = directory_ / name;
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    const auto size = stream.tellg();
    if (!stream || size < 64 || size > std::streamoff{2147483648})
        throw std::runtime_error("Invalid initialization product length: " + name);
    stream.seekg(0);
    std::string signature(64, '\0');
    stream.read(signature.data(), 64);
    bytes.resize(static_cast<std::size_t>(size) - signature.size());
    stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    const auto payload = std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (!stream || stream.peek() != std::char_traits<char>::eof()
        || signature != source::ComputeSourceContentDigest(identity_ + name + source::ComputeSourceContentDigest(payload)))
        throw std::runtime_error("Invalid initialization product checksum: " + name);
    return true;
}

bool ProductStore::Read(const std::string& name, std::string& bytes) const
{
    return ReadBytes(name, bytes);
}

bool ProductStore::Read(const std::string& name, std::vector<std::uint8_t>& bytes) const
{
    return ReadBytes(name, bytes);
}

void ProductStore::Write(const std::string& name, std::string_view bytes) const
{
    if (!Enabled() || required_) return;
    fs::create_directories(directory_);
    const auto file = directory_ / name;
    std::random_device random;
    const auto temporary = directory_ / (name + "." + std::to_string(random()) + "-" + std::to_string(random()) + ".tmp");
    const auto signature = source::ComputeSourceContentDigest(identity_ + name + source::ComputeSourceContentDigest(bytes));
    try
    {
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        stream.write(signature.data(), static_cast<std::streamsize>(signature.size()));
        stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        stream.close();
        if (!stream) throw std::runtime_error("Cannot write initialization product: " + name);
        fs::rename(temporary, file);
    }
    catch (...)
    {
        std::error_code error;
        fs::remove(temporary, error);
        throw;
    }
}

}
