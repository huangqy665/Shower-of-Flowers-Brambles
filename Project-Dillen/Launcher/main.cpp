#include <iostream>
#include <string_view>
#ifdef DILLEN_GODOT_ENABLED
#include "map_host_launcher.hpp"
#endif

int RunStandaloneCli(int argumentCount, char** arguments);

int main(int argumentCount, char** arguments)
{
    bool windowRequested = false;
    for (int index = 1; index < argumentCount; ++index)
        if (std::string_view(arguments[index]) == "--window") windowRequested = true;
    if (!windowRequested) return RunStandaloneCli(argumentCount, arguments);
#ifdef DILLEN_GODOT_ENABLED
    return dillen::map_host::Run(argumentCount, arguments);
#else
    std::cerr << "This build does not enable the Godot map host; configure DILLEN_BUILD_MAP_RENDERER=ON\n";
    return 2;
#endif
}
