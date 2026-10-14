#include <iostream>
#include <stdexcept>

#include "debug_console.hpp"

int main()
{
    try
    {
        dillen::presentation::DebugConsole console;
        const auto require = [](bool condition, const char* message) { if (!condition) throw std::runtime_error(message); };
        std::string selected;
        require(console.Register("show", [&](const auto& arguments) {
            if (arguments.size() != 1) throw std::runtime_error("expected one argument");
            selected = arguments[0];
            return "selected " + selected;
        }), "generic command registration failed");
        require(!console.Register("show", [](const auto&) { return std::string{}; }), "duplicate command silently replaced its handler");
        console.Append("ignored");
        require(console.Input().empty(), "closed console captured input");
        console.Toggle();
        console.Append("你好");
        console.Backspace();
        require(console.Input() == "你", "UTF-8 backspace removed a partial character");
        console.Backspace();
        console.Append("show sample");
        console.Submit();
        require(selected == "sample" && console.Input().empty(), "command dispatch failed");
        console.Append("draft");
        console.Previous();
        require(console.Input() == "show sample", "history retrieval failed");
        console.Next();
        require(console.Input() == "draft", "history navigation lost the draft");
        for (int index = 0; index < 5; ++index) console.Backspace();
        console.Append("unknown");
        console.Submit();
        require(console.Output().find("Unknown command") != std::string::npos && selected == "sample", "unknown command changed state");
        console.Append("show");
        console.Submit();
        require(console.Output().find("expected one argument") != std::string::npos, "command exception escaped the console");
        console.Append(std::string(511, 'a'));
        console.Append("你");
        require(console.Input().size() == 511, "input capacity split a UTF-8 character");
        console.Close();
        console.Submit();
        require(selected == "sample" && dillen::presentation::DebugConsole::ToggleHotkey == '~', "closed console dispatched or global hotkey changed");
        std::cout << "Debug console: passed (global hotkey, generic commands, UTF-8 input, history, errors, closed-state capture)\n";
        return 0;
    }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
