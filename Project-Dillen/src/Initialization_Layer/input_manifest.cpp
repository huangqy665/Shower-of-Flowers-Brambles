#include "input_manifest.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "file_catalog.hpp"
#include "path_pattern.hpp"
#include "source_provenance.hpp"
#include "worker_pool.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace dillen::initialization {
namespace {

namespace fs = std::filesystem;
using Layer = host::StandaloneSourceLayerConfig;
using Catalog = parser::FileCatalog;
using Roots = std::map<fs::path, std::vector<std::size_t>>;

std::string PathText(const fs::path& path)
{
    const auto text = path.generic_u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

std::size_t WorkerCount(std::size_t requested)
{
    if (kernel::WorkerPool::InsideTask()) return 1;
    if (requested != 0) return std::min<std::size_t>(requested, 256);
#ifdef _MSC_VER
    char* value = nullptr;
    std::size_t length = 0;
    _dupenv_s(&value, &length, "DILLEN_WORKER_THREADS");
    const std::unique_ptr<char, decltype(&std::free)> owner(value, &std::free);
#else
    const char* value = std::getenv("DILLEN_WORKER_THREADS");
#endif
    if (value && *value)
    {
        const auto end = value + std::char_traits<char>::length(value);
        const auto parsed = std::from_chars(value, end, requested);
        if (parsed.ec == std::errc{} && parsed.ptr == end && requested > 0)
            return std::min<std::size_t>(requested, 256);
    }
    return kernel::WorkerPool::DefaultThreads();
}

struct Manifest
{
    std::string bytes;

    void Number(std::uint64_t value)
    {
        for (unsigned shift = 0; shift < 64; shift += 8)
            bytes.push_back(static_cast<char>((value >> shift) & 255));
    }

    void Text(std::string_view text)
    {
        Number(text.size());
        bytes.append(text);
    }

    void Strings(const std::vector<std::string>& values)
    {
        Number(values.size());
        for (const auto& value : values) Text(value);
    }

    void Ruleset(const authoring::SelectedRulesetVersion& selection)
    {
        Number(selection.id.value);
        Text(selection.canonicalName);
        Number(selection.version);
    }

    void Options(const host::StandaloneSessionConfig& config)
    {
        Text("dillen.initialization.inputs.v12");
        Ruleset(config.rulesets.root);
        Number(config.rulesets.extensions.size());
        for (const auto& extension : config.rulesets.extensions) Ruleset(extension);
        Number(config.rulesets.requireExplicitPackageRoles);
        Number(config.rulesets.nativeCommandGroups.size());
        for (const auto& group : config.rulesets.nativeCommandGroups)
        {
            Text(group.invocationBinding);
            Text(group.invocationNamespace);
            Text(group.library);
            Strings(group.operations);
        }
        Number(config.requireNativeSemanticBinding);
        Number(static_cast<std::uint64_t>(config.nativeSourceRetention));
        Number(static_cast<std::uint64_t>(config.eventRetention));
        Number(config.nativeStateDate.has_value());
        if (config.nativeStateDate)
        {
            Number(config.nativeStateDate->year);
            Number(config.nativeStateDate->month);
            Number(config.nativeStateDate->day);
        }
        Number(config.worldClock.has_value());
        if (config.worldClock)
        {
            const auto& binding = config.worldClock->binding;
            Number(binding.entity.value);
            Number(binding.component.value);
            Number(binding.schemaVersion);
            Text(binding.calendarField);
            Text(binding.originUnitsField);
            Text(binding.originTickField);
            Text(binding.initializedField);
            Text(binding.unitsPerDayField);
            Text(binding.unitsPerTickField);
            Text(binding.monthLengthsField);
            const auto& date = config.worldClock->initialDate;
            Number(date.year);
            Number(date.month);
            Number(date.day);
            Number(date.unit);
        }
    }
};

fs::path CheckedRoot(const fs::path& root, std::set<fs::path>& checked)
{
    const auto absolute = fs::absolute(root);
    fs::path current = absolute.root_path();
    for (const auto& part : absolute.relative_path())
    {
        if (part.empty() || part == ".") continue;
        if (part == "..")
        {
            current = current.parent_path();
            continue;
        }
        current /= part;
        if (!checked.insert(current).second) continue;
#ifdef _WIN32
        const auto attributes = GetFileAttributesW(current.c_str());
        const bool valid = attributes != INVALID_FILE_ATTRIBUTES
            && (attributes & FILE_ATTRIBUTE_DIRECTORY) && !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
#else
        const bool valid = fs::is_directory(fs::symlink_status(current));
#endif
        if (!valid) throw std::runtime_error("Invalid or linked source directory: " + PathText(current));
    }
#ifdef _WIN32
    if (current.root_name().native().compare(0, 2, L"\\\\") == 0
        && current.parent_path() == current.root_path())
        throw std::runtime_error("Cannot scan a share or volume root: " + PathText(current));
#endif
    if (current == current.root_path())
        throw std::runtime_error("Cannot scan a filesystem root: " + PathText(current));
    return current;
}

using Replacements = std::unordered_map<std::string_view, std::size_t>;

bool Higher(const std::vector<Layer>& layers, std::size_t first, std::size_t second)
{
    return layers[first].priority != layers[second].priority
        ? layers[first].priority > layers[second].priority : first > second;
}

Roots RegisterLayers(std::vector<Layer>& layers, Manifest& manifest, Replacements& replacements)
{
    if (layers.empty()) throw std::runtime_error("No initialization source layers");
    Roots roots;
    std::set<fs::path> checked;
    std::set<std::string> names;
    manifest.Number(layers.size());
    for (std::size_t index = 0; index < layers.size(); ++index)
    {
        auto& layer = layers[index];
        if (layer.name.empty() || layer.root.empty() || !names.insert(layer.name).second)
            throw std::runtime_error("Missing or duplicate initialization source layer: " + layer.name);
        layer.root = CheckedRoot(layer.root, checked);
        roots[layer.root].push_back(index);
        layer.virtualPrefix = Catalog::NormalizeVirtualPath(layer.virtualPrefix);
        for (auto& pattern : layer.includePatterns) pattern = Catalog::NormalizeVirtualPath(pattern);
        for (auto& path : layer.replacePaths)
        {
            path = Catalog::NormalizeVirtualPath(path);
            auto [position, inserted] = replacements.emplace(path, index);
            if (!inserted && Higher(layers, index, position->second)) position->second = index;
        }
        manifest.Text(layer.name);
        manifest.Text(PathText(layer.root));
        manifest.Number(static_cast<std::uint64_t>(layer.priority));
        manifest.Text(layer.virtualPrefix);
        manifest.Strings(layer.includePatterns);
        manifest.Strings(layer.replacePaths);
    }
    return roots;
}

struct Scope
{
    std::size_t layer;
    std::string prefix;
    std::vector<std::string_view> patterns;
};

struct Directory
{
    fs::path path;
    std::vector<Scope> scopes;
};

bool CanMatchBelow(std::string_view pattern, std::string_view prefix)
{
    while (!prefix.empty())
    {
        const auto split = pattern.find('/');
        const auto segment = pattern.substr(0, split);
        if (segment.find("**") != std::string_view::npos) return true;
        const auto slash = prefix.find('/');
        if (split == std::string_view::npos || !parser::MatchPathPattern(segment, prefix.substr(0, slash)))
            return false;
        pattern.remove_prefix(split + 1);
        prefix.remove_prefix(slash + 1);
    }
    return true;
}

void AddScope(Directory& directory, const Layer& layer, std::size_t index, std::string prefix)
{
    Scope scope{index, std::move(prefix), {}};
    for (const auto& pattern : layer.includePatterns)
        if (CanMatchBelow(pattern, scope.prefix)) scope.patterns.push_back(pattern);
    if (layer.includePatterns.empty() || !scope.patterns.empty())
        directory.scopes.push_back(std::move(scope));
}

std::vector<Directory> InitialDirectories(const Roots& roots, const std::vector<Layer>& layers)
{
    std::vector<Directory> directories;
    for (const auto& root : roots)
    {
        Directory directory{root.first, {}};
        for (auto parent = root.first; parent != parent.root_path(); parent = parent.parent_path())
        {
            const auto found = roots.find(parent);
            if (found == roots.end()) continue;
            std::string prefix;
            if (parent != root.first)
                prefix = Catalog::NormalizeVirtualPath(PathText(root.first.lexically_relative(parent))) + "/";
            for (const auto index : found->second) AddScope(directory, layers[index], index, prefix);
        }
        directories.push_back(std::move(directory));
    }
    return directories;
}

struct Input
{
    fs::path path;
    std::string physicalName;
    std::uintmax_t size;
    bool queued = false;
    std::string digest;
};

struct Mount
{
    std::string virtualPath;
    std::size_t layer;
    std::shared_ptr<Input> input;
};

struct ScanResult
{
    std::vector<Directory> children;
    std::vector<Mount> mounts;
};

template<class Visit>
void Enumerate(const fs::path& directory, const Visit& visit)
{
#ifdef _WIN32
    WIN32_FIND_DATAW entry;
    const auto pattern = directory / L"*";
    const auto handle = FindFirstFileExW(pattern.c_str(), FindExInfoBasic,
        &entry, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (handle == INVALID_HANDLE_VALUE)
    {
        if (GetLastError() == ERROR_FILE_NOT_FOUND) return;
        throw std::runtime_error("Cannot enumerate source directory: " + PathText(directory));
    }
    const std::unique_ptr<void, decltype(&FindClose)> owner(handle, &FindClose);
    do
    {
        const std::wstring_view name(entry.cFileName);
        if (name == L"." || name == L"..") continue;
        const bool linked = (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        const bool folder = (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (linked && folder) continue;
        const auto size = (static_cast<std::uintmax_t>(entry.nFileSizeHigh) << 32) | entry.nFileSizeLow;
        visit(fs::path(entry.cFileName), folder, linked, size);
    } while (FindNextFileW(handle, &entry));
    if (GetLastError() != ERROR_NO_MORE_FILES)
        throw std::runtime_error("Incomplete source directory: " + PathText(directory));
#else
    for (const auto& entry : fs::directory_iterator(directory))
    {
        const auto status = entry.symlink_status();
        if (fs::is_regular_file(status) || fs::is_directory(status) || fs::is_symlink(status))
            visit(entry.path().filename(), fs::is_directory(status), fs::is_symlink(status), 0);
    }
#endif
}

void Scan(const Directory& directory, const Roots& roots, const std::vector<Layer>& layers, ScanResult& result)
{
    Enumerate(directory.path, [&](const fs::path& filename, bool folder, bool linked, std::uintmax_t size)
    {
        const auto name = Catalog::NormalizeVirtualPath(PathText(filename));
        if (folder)
        {
            Directory child{directory.path / filename, {}};
            if (roots.find(child.path) != roots.end()) return;
            for (const auto& scope : directory.scopes)
                AddScope(child, layers[scope.layer], scope.layer, scope.prefix + name + "/");
            if (!child.scopes.empty()) result.children.push_back(std::move(child));
            return;
        }

        std::shared_ptr<Input> input;
        for (const auto& scope : directory.scopes)
        {
            auto relative = scope.prefix + name;
            if (!scope.patterns.empty() && std::none_of(scope.patterns.begin(), scope.patterns.end(),
                [&](std::string_view pattern) { return parser::MatchPathPattern(pattern, relative); }))
                continue;
            if (!input)
            {
                const auto path = directory.path / filename;
                if (linked) throw std::runtime_error("Linked source file: " + PathText(path));
                input = std::make_shared<Input>(Input{path, PathText(path), size, false, {}});
            }
            const auto& prefix = layers[scope.layer].virtualPrefix;
            if (!prefix.empty()) relative = prefix + "/" + relative;
            result.mounts.push_back({std::move(relative), scope.layer, input});
        }
    });
}

std::vector<Mount> Collect(const Roots& roots, const std::vector<Layer>& layers, kernel::WorkerPool& workers)
{
    auto directories = InitialDirectories(roots, layers);
    std::vector<Mount> mounts;
    while (!directories.empty())
    {
        std::vector<ScanResult> results(directories.size());
        workers.ParallelFor(directories.size(), [&](std::size_t index)
        {
            Scan(directories[index], roots, layers, results[index]);
        });
        directories.clear();
        for (auto& result : results)
        {
            directories.insert(directories.end(), std::make_move_iterator(result.children.begin()),
                std::make_move_iterator(result.children.end()));
            mounts.insert(mounts.end(), std::make_move_iterator(result.mounts.begin()),
                std::make_move_iterator(result.mounts.end()));
        }
    }
    return mounts;
}

bool Hidden(const Mount& mount, const Replacements& replacements, const std::vector<Layer>& layers)
{
    std::string_view path = mount.virtualPath;
    for (;;)
    {
        const auto found = replacements.find(path);
        if (found != replacements.end() && Higher(layers, found->second, mount.layer)) return true;
        const auto slash = path.rfind('/');
        if (slash == std::string_view::npos) return false;
        path = path.substr(0, slash);
    }
}

void Select(std::vector<Mount>& mounts, const Replacements& replacements, const std::vector<Layer>& layers)
{
    std::sort(mounts.begin(), mounts.end(), [&](const Mount& first, const Mount& second)
    {
        if (first.virtualPath != second.virtualPath) return first.virtualPath < second.virtualPath;
        if (first.layer != second.layer) return Higher(layers, first.layer, second.layer);
        return first.input->physicalName < second.input->physicalName;
    });
    mounts.erase(std::unique(mounts.begin(), mounts.end(), [](const Mount& first, const Mount& second)
    {
        return first.virtualPath == second.virtualPath;
    }), mounts.end());
    if (!replacements.empty())
        mounts.erase(std::remove_if(mounts.begin(), mounts.end(), [&](const Mount& mount)
        {
            return Hidden(mount, replacements, layers);
        }), mounts.end());
}

void ReadInput(Input& input)
{
#ifdef _WIN32
    const auto handle = CreateFileW(input.path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        throw std::runtime_error("Cannot open source file: " + input.physicalName);
    const std::unique_ptr<void, decltype(&CloseHandle)> owner(handle, &CloseHandle);
#else
    const int handle = open(input.path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (handle < 0) throw std::runtime_error("Cannot open source file: " + input.physicalName);
    struct FileOwner
    {
        int descriptor;
        ~FileOwner() { close(descriptor); }
    } owner{handle};
    struct stat status{};
    if (fstat(handle, &status) != 0 || !S_ISREG(status.st_mode) || status.st_size < 0)
        throw std::runtime_error("Invalid source file: " + input.physicalName);
    input.size = static_cast<std::uintmax_t>(status.st_size);
#endif
    std::array<char, 128 * 1024> buffer;
    std::size_t filled = 0;
    std::uintmax_t total = 0;
    std::string blocks;
    for (;;)
    {
#ifdef _WIN32
        DWORD count = 0;
        if (!ReadFile(handle, buffer.data() + filled, static_cast<DWORD>(buffer.size() - filled), &count, nullptr))
            throw std::runtime_error("Cannot read source file: " + input.physicalName);
#else
        const auto count = read(handle, buffer.data() + filled, buffer.size() - filled);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) throw std::runtime_error("Cannot read source file: " + input.physicalName);
#endif
        filled += static_cast<std::size_t>(count);
        total += static_cast<std::uintmax_t>(count);
        if (total > input.size) break;
#ifdef _WIN32
        const bool finished = filled < buffer.size();
#else
        const bool finished = count == 0;
#endif
        if (filled == buffer.size() || finished)
        {
            if (filled != 0 || total == 0)
            {
                auto digest = source::ComputeSourceContentDigest({buffer.data(), filled});
                if (blocks.empty()) blocks = std::move(digest);
                else blocks += digest;
            }
            filled = 0;
        }
        if (finished) break;
    }
    if (total != input.size) throw std::runtime_error("Source file changed during reading: " + input.physicalName);
    input.digest = blocks.size() == 64 ? std::move(blocks) : source::ComputeSourceContentDigest(blocks);
}

std::string Fingerprint(const host::StandaloneSessionConfig& config)
{
    Manifest manifest;
    manifest.Options(config);
    auto layers = config.sources;
    if (layers.empty() && !config.contentRoot.empty())
        layers.push_back({config.sourceLayerName, config.contentRoot, config.sourcePriority, {}, {}, {}});
    Replacements replacements;
    const auto roots = RegisterLayers(layers, manifest, replacements);
    kernel::WorkerPool workers(WorkerCount(config.workerThreads));
    auto mounts = Collect(roots, layers, workers);
    Select(mounts, replacements, layers);
    std::vector<Input*> files;
    files.reserve(mounts.size());
    for (const auto& mount : mounts)
    {
        if (mount.input->queued) continue;
        mount.input->queued = true;
        files.push_back(mount.input.get());
    }
    workers.ParallelFor(files.size(), [&](std::size_t index) { ReadInput(*files[index]); });
    manifest.Number(mounts.size());
    for (const auto& mount : mounts)
    {
        manifest.Text(mount.virtualPath);
        manifest.Number(mount.layer);
        manifest.Text(mount.input->physicalName);
        manifest.Number(mount.input->size);
        manifest.Text(mount.input->digest);
    }
    return source::ComputeSourceContentDigest(manifest.bytes);
}

}

std::string InputFingerprint(const host::StandaloneSessionConfig& config)
{
    try
    {
        return Fingerprint(config);
    }
    catch (const std::runtime_error&)
    {
        throw;
    }
    catch (const std::exception& error)
    {
        throw std::runtime_error(std::string("Cannot fingerprint initialization inputs: ") + error.what());
    }
}

}
