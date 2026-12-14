#include "desktop_model_storage.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <memory>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace dillen::desktop::storage {
namespace {

namespace fs = std::filesystem;
constexpr std::uintmax_t MaxSaveBytes = 1024ull * 1024 * 1024;
using File = std::unique_ptr<std::FILE, int (*)(std::FILE*)>;

bool Fail(std::string& message, const std::string& reason)
{
    message = reason;
    return false;
}

bool SlotPath(std::string name, fs::path& path, std::string& message)
{
    std::replace(name.begin(), name.end(), '\\', '/');
    if (name.empty() || name.front() == '/' || name.back() == '/' || name.find("//") != std::string::npos
        || name.find_first_of(":*\"<>?|") != std::string::npos
        || std::any_of(name.begin(), name.end(), [](unsigned char ch) { return ch < 32; }))
        return Fail(message, "save slot must be a relative file name inside saveRoot");
    path = fs::u8path(name);
    if (path.has_root_path()) return Fail(message, "rooted save slot is forbidden");
    for (const auto& part : path)
    {
        const auto text = part.u8string();
        if (text.empty() || text.back() == '.' || text.back() == ' ')
            return Fail(message, "invalid save slot component: " + text);
        auto base = text.substr(0, text.find('.'));
        while (!base.empty() && base.back() == ' ') base.pop_back();
        std::transform(base.begin(), base.end(), base.begin(), [](char ch) { return ch >= 'a' && ch <= 'z' ? char(ch - 'a' + 'A') : ch; });
        if (base == "CON" || base == "PRN" || base == "AUX" || base == "NUL" || base == "CONIN$" || base == "CONOUT$"
            || ((base.rfind("COM", 0) == 0 || base.rfind("LPT", 0) == 0)
                && ((base.size() == 4 && base.back() >= '0' && base.back() <= '9')
                    || base.substr(3) == "\xc2\xb9" || base.substr(3) == "\xc2\xb2" || base.substr(3) == "\xc2\xb3")))
            return Fail(message, "reserved save slot component: " + text);
    }
    return true;
}

class Directory
{
public:
    Directory() = default;
    Directory(const Directory&) = delete;
    Directory& operator=(const Directory&) = delete;
    ~Directory()
    {
#ifdef _WIN32
        for (auto handle : parents_) CloseHandle(handle);
#else
        if (parent_ >= 0) close(parent_);
#endif
    }

    bool Resolve(const fs::path& root, const std::string& slot, bool create, std::string& message)
    {
        fs::path relative;
        if (!SlotPath(slot, relative, message)) return false;
        if (!root.is_absolute()) return Fail(message, "saveRoot must resolve to an explicit absolute directory");
        const auto directory = (root / relative.parent_path()).lexically_normal();
        name = relative.filename();
#ifdef _WIN32
        parentPath_ = directory.root_path();
#else
        parent_ = open(directory.root_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (parent_ < 0) return Fail(message, "cannot access saveRoot filesystem");
#endif
        for (const auto& component : directory.relative_path())
        {
            if (component.empty()) continue;
#ifdef _WIN32
            parentPath_ /= component;
            const auto openParent = [&] {
                return CreateFileW(parentPath_.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ |
                    (parentPath_.native().size() < root.native().size() ? FILE_SHARE_WRITE : 0),
                    nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            };
            auto handle = openParent();
            const auto openError = handle == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
            if (openError == ERROR_FILE_NOT_FOUND || openError == ERROR_PATH_NOT_FOUND)
            {
                if (!create) { missing = true; return true; }
                if (!CreateDirectoryW(parentPath_.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
                    return Fail(message, "cannot create save directory: " + parentPath_.u8string());
                handle = openParent();
            }
            if (handle == INVALID_HANDLE_VALUE) return Fail(message, "cannot access save directory: " + parentPath_.u8string());
            parents_.push_back(handle);
            BY_HANDLE_FILE_INFORMATION info{};
            if (!GetFileInformationByHandle(handle, &info) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
                return Fail(message, "linked or non-directory save parent: " + parentPath_.u8string());
#else
            const auto openParent = [&] { return openat(parent_, component.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC); };
            int next = openParent();
            if (next < 0 && errno == ENOENT)
            {
                if (!create) { missing = true; return true; }
                if (mkdirat(parent_, component.c_str(), 0700) && errno != EEXIST)
                    return Fail(message, "cannot create save directory: " + component.string());
                next = openParent();
            }
            if (next < 0) return Fail(message, "linked or inaccessible save directory: " + component.string());
            close(parent_);
            parent_ = next;
#endif
        }
        return true;
    }

    bool Inspect(bool& present, std::string& message) const
    {
        present = false;
        if (missing) return true;
#ifdef _WIN32
        const auto attributes = GetFileAttributesW((parentPath_ / name).c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND) return true;
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)))
#else
        struct stat info{};
        const auto result = fstatat(parent_, name.c_str(), &info, AT_SYMLINK_NOFOLLOW);
        if (result && errno == ENOENT) return true;
        if (result || !S_ISREG(info.st_mode))
#endif
            return Fail(message, "save slot is linked, inaccessible or not a regular file: " + name.u8string());
        present = true;
        return true;
    }

    File Open(const fs::path& leaf, bool writing, std::uintmax_t& size, bool& collision) const
    {
        collision = false;
#ifdef _WIN32
        const auto handle = CreateFileW((parentPath_ / leaf).c_str(), writing ? GENERIC_WRITE : GENERIC_READ,
            writing ? 0 : FILE_SHARE_READ, nullptr, writing ? CREATE_NEW : OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
        {
            collision = writing && GetLastError() == ERROR_FILE_EXISTS;
            return {nullptr, std::fclose};
        }
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(handle, &info) || GetFileType(handle) != FILE_TYPE_DISK
            || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        { CloseHandle(handle); if (writing) Remove(leaf); return {nullptr, std::fclose}; }
        size = (std::uint64_t(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
        const int descriptor = _open_osfhandle(reinterpret_cast<std::intptr_t>(handle), _O_BINARY | (writing ? _O_WRONLY : _O_RDONLY));
        if (descriptor < 0) { CloseHandle(handle); if (writing) Remove(leaf); return {nullptr, std::fclose}; }
        auto* file = _fdopen(descriptor, writing ? "wb" : "rb");
        if (!file) _close(descriptor);
#else
        const auto flags = writing ? O_CREAT | O_EXCL | O_WRONLY : O_RDONLY | O_NONBLOCK;
        const int descriptor = openat(parent_, leaf.c_str(), flags | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (descriptor < 0) { collision = writing && errno == EEXIST; return {nullptr, std::fclose}; }
        struct stat info{};
        if (fstat(descriptor, &info) || !S_ISREG(info.st_mode) || info.st_size < 0)
        { close(descriptor); if (writing) Remove(leaf); return {nullptr, std::fclose}; }
        size = static_cast<std::uintmax_t>(info.st_size);
        auto* file = fdopen(descriptor, writing ? "wb" : "rb");
        if (!file) close(descriptor);
#endif
        if (!file && writing) Remove(leaf);
        return {file, std::fclose};
    }

    bool Commit(const fs::path& temp, bool replace) const
    {
#ifdef _WIN32
        return MoveFileExW((parentPath_ / temp).c_str(), (parentPath_ / name).c_str(),
            MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0)) != 0;
#else
        if (replace) return renameat(parent_, temp.c_str(), parent_, name.c_str()) == 0;
        if (linkat(parent_, temp.c_str(), parent_, name.c_str(), 0)) return false;
        Remove(temp);
        return true;
#endif
    }

    void Remove(const fs::path& leaf) const
    {
#ifdef _WIN32
        DeleteFileW((parentPath_ / leaf).c_str());
#else
        unlinkat(parent_, leaf.c_str(), 0);
#endif
    }

    fs::path name;
    bool missing = false;
private:
#ifdef _WIN32
    fs::path parentPath_;
    std::vector<HANDLE> parents_;
#else
    int parent_ = -1;
#endif
};

}

bool Exists(const fs::path& root, const std::string& slot, bool& present, std::string& message)
{
    Directory directory;
    return directory.Resolve(root, slot, false, message) && directory.Inspect(present, message);
}

bool Read(const fs::path& root, const std::string& slot, std::vector<std::uint8_t>& bytes, std::string& message)
{
    Directory directory;
    if (!directory.Resolve(root, slot, false, message)) return false;
    if (directory.missing) return Fail(message, "save slot does not exist: " + slot);
    std::uintmax_t size = 0;
    bool collision = false;
    auto file = directory.Open(directory.name, false, size, collision);
    if (!file || !size || size > MaxSaveBytes) return Fail(message, "unreadable, empty or oversized save slot: " + slot);
    std::vector<std::uint8_t> candidate(static_cast<std::size_t>(size));
    if (std::fread(candidate.data(), 1, candidate.size(), file.get()) != candidate.size()
        || std::fgetc(file.get()) != EOF || std::ferror(file.get()))
        return Fail(message, "save changed or failed during read: " + slot);
    bytes.swap(candidate);
    return true;
}

bool Write(const fs::path& root, const std::string& slot, const std::vector<std::uint8_t>& bytes,
    bool replace, std::string& message)
{
    if (bytes.empty() || bytes.size() > MaxSaveBytes) return Fail(message, "empty or oversized session save");
    Directory directory;
    if (!directory.Resolve(root, slot, true, message)) return false;
    bool present = false;
    if (!directory.Inspect(present, message)) return false;
    if (present && !replace) return Fail(message, "save slot already exists: " + slot);
    static std::atomic<std::uint64_t> sequence{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    for (unsigned attempt = 0; attempt < 64; ++attempt)
    {
        const fs::path temp = ".saving-" + std::to_string(stamp) + "-" + std::to_string(++sequence);
#ifdef _WIN32
        if (CompareStringOrdinal(temp.c_str(), -1, directory.name.c_str(), -1, TRUE) == CSTR_EQUAL) continue;
#else
        if (temp == directory.name) continue;
#endif
        bool collision = false;
        std::uintmax_t size = 0;
        auto file = directory.Open(temp, true, size, collision);
        if (collision) continue;
        if (!file) return Fail(message, "cannot create exclusive temporary save for " + slot);
        const bool flushed = std::fwrite(bytes.data(), 1, bytes.size(), file.get()) == bytes.size() && !std::fflush(file.get())
#ifdef _WIN32
            && !_commit(_fileno(file.get()));
#else
            && !fsync(fileno(file.get()));
#endif
        const bool closed = std::fclose(file.release()) == 0;
        if (flushed && closed && directory.Commit(temp, replace)) return true;
        directory.Remove(temp);
        return Fail(message, "cannot write or atomically install save slot: " + slot);
    }
    return Fail(message, "temporary save names are occupied");
}

}
