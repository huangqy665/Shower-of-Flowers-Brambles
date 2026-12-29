#pragma once

#include <cstdlib>
#include <string>

namespace dillen::tests {

class InitializationTestSetting
{
public:
    explicit InitializationTestSetting(const char* name) : name_(name)
    {
        if (const auto* previous = std::getenv(name)) original_ = previous;
    }

    InitializationTestSetting(const InitializationTestSetting&) = delete;
    InitializationTestSetting& operator=(const InitializationTestSetting&) = delete;
    ~InitializationTestSetting() { Set(original_.c_str()); }

    bool Set(const char* value) const
    {
#ifdef _WIN32
        return _putenv_s(name_, value) == 0;
#else
        return (*value ? setenv(name_, value, 1) : unsetenv(name_)) == 0;
#endif
    }

private:
    const char* name_;
    std::string original_;
};

}
