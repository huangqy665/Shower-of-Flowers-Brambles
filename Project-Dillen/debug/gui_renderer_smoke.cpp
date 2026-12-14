#include <iostream>
#include <string_view>

#include "../tests/desktop_session_scenario.hpp"

int main(int argc, char** argv)
{
    const bool openingCountry = argc == 4 && std::string_view(argv[3]) == "--opening-country";
    if ((argc != 3 && !openingCountry) || std::string_view(argv[1]) != "--desktop-session" || !*argv[2])
    {
        std::cerr << "usage: gui_renderer_smoke --desktop-session <dsession> [--opening-country]\n";
        return 2;
    }
    return dillen::tests::desktop_scenario::RunDesktopSession(argv[2], openingCountry);
}
