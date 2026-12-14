#include "map_host_launcher.hpp"

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#else
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace dillen::map_host {
namespace {
#ifdef _WIN32
std::string Utf8(const wchar_t* value)
{
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1, nullptr, 0, nullptr, nullptr);
    if (!size) throw std::runtime_error("Invalid Windows command-line text");
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, -1, result.data(), size, nullptr, nullptr);
    result.pop_back();
    return result;
}

std::wstring Wide(const std::string& value)
{
    const int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (!size && !value.empty()) throw std::runtime_error("Invalid UTF-8 launcher argument");
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), result.data(), size);
    return result;
}

// Microsoft CRT argument quoting; no command interpreter is involved.
std::wstring Quote(const std::wstring& argument)
{
    std::wstring result = L"\"";
    std::size_t slashes = 0;
    for (const wchar_t c : argument)
    {
        if (c == L'\\') { ++slashes; continue; }
        if (c == L'\"') result.append(slashes * 2 + 1, L'\\');
        else result.append(slashes, L'\\');
        result += c;
        slashes = 0;
    }
    result.append(slashes * 2, L'\\');
    return result + L'\"';
}
#endif
}

int Run(int argumentCount, char** arguments)
{
#ifdef _WIN32
    // The CRT's narrow argv may use the local code page. Read the original
    // Unicode command line before forwarding paths to Godot's UTF-8 options.
    std::vector<std::string> utf8Arguments;
    std::vector<char*> argumentPointers;
    wchar_t** wideArguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    if (!wideArguments) { std::cerr << "Could not read the Windows command line\n"; return 2; }
    try
    {
        for (int i = 0; i < argumentCount; ++i) utf8Arguments.push_back(Utf8(wideArguments[i]));
    }
    catch (const std::exception& error)
    {
        LocalFree(wideArguments); std::cerr << error.what() << '\n'; return 2;
    }
    LocalFree(wideArguments);
    for (auto& argument : utf8Arguments) argumentPointers.push_back(argument.data());
    arguments = argumentPointers.data();
#endif
    std::string executable = DILLEN_GODOT_EXECUTABLE;
    if (const char* configured = std::getenv("DILLEN_GODOT_EXECUTABLE")) executable = configured;
    std::string project = DILLEN_GODOT_PROJECT_DIR;
    std::string native = DILLEN_GODOT_NATIVE_LIBRARY;
    std::vector<std::string> forwarded;
    bool headless = false;
    for (int i = 1; i < argumentCount; ++i)
    {
        const std::string option = arguments[i];
        if (option == "--window") continue;
        if (option == "--headless") { headless = true; continue; }
        if (option == "--godot" || option == "--map-project" || option == "--native")
        {
            if (i + 1 >= argumentCount) { std::cerr << option << " requires a path\n"; return 2; }
            if (option == "--godot") executable = arguments[++i];
            else if (option == "--map-project") project = arguments[++i];
            else native = arguments[++i];
        }
        else if (option == "--session" || option == "--graphics-root" || option == "--content-root"
            || option == "--cache-root" || option == "--capture")
        {
            if (i + 1 >= argumentCount || !*arguments[i + 1]) { std::cerr << option << " requires a path\n"; return 2; }
            std::error_code error;
            const auto path = std::filesystem::absolute(std::filesystem::u8path(arguments[++i]), error);
            if (error) { std::cerr << option << ": " << error.message() << '\n'; return 2; }
            forwarded.push_back(option);
            forwarded.push_back(path.u8string());
        }
        else forwarded.emplace_back(arguments[i]);
    }
    if (executable.empty())
    {
        std::cerr << "Set --godot <Godot .NET executable> or DILLEN_GODOT_EXECUTABLE.\n";
        return 2;
    }
    std::vector<std::string> command = {executable};
    if (headless) command.emplace_back("--headless");
    command.insert(command.end(), {"--path", project, "--", "--native", native});
    command.insert(command.end(), forwarded.begin(), forwarded.end());
#ifdef _WIN32
    try
    {
        std::wstring line;
        for (const auto& argument : command)
        {
            if (!line.empty()) line += L' ';
            line += Quote(Wide(argument));
        }
        STARTUPINFOW startup{}; startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        const auto application = Wide(executable);
        if (!CreateProcessW(application.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process))
        { std::cerr << "Could not start Godot .NET, Windows error " << GetLastError() << '\n'; return 3; }
        CloseHandle(process.hThread);
        WaitForSingleObject(process.hProcess, INFINITE);
        DWORD status = 0;
        GetExitCodeProcess(process.hProcess, &status);
        CloseHandle(process.hProcess);
        return static_cast<int>(status);
    }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 3; }
#else
    std::vector<char*> argv;
    for (auto& argument : command) argv.push_back(argument.data());
    argv.push_back(nullptr);
    pid_t pid = 0;
    const int error = posix_spawnp(&pid, executable.c_str(), nullptr, nullptr, argv.data(), environ);
    if (error) { std::cerr << "Could not start Godot .NET: " << std::strerror(error) << '\n'; return 3; }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR) { std::cerr << "Could not wait for map host\n"; return 3; }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 3;
#endif
}
}
