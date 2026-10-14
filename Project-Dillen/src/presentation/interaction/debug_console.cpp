#include "debug_console.hpp"

#include <algorithm>
#include <exception>
#include <sstream>

#include "localisation_csv.hpp"

namespace dillen::presentation {

bool DebugConsole::Register(std::string name, Handler handler)
{
    return !name.empty() && name.find_first_of(" \t\r\n") == std::string::npos && handler
        && handlers_.emplace(std::move(name), std::move(handler)).second;
}

void DebugConsole::Append(std::string_view text)
{
    if (!open_) return;
    std::string validated;
    if (!DecodeEncodedText(text, "UTF-8", validated)) return;
    for (std::size_t offset = 0; offset < text.size();)
    {
        const auto first = static_cast<unsigned char>(text[offset]);
        const std::size_t length = first < 0x80 ? 1 : first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
        if (first >= 32 && first != 127)
        {
            if (input_.size() + length > 512) break;
            input_.append(text.substr(offset, length));
        }
        offset += length;
    }
}

void DebugConsole::Backspace()
{
    if (!open_ || input_.empty()) return;
    auto offset = input_.size() - 1;
    while (offset > 0 && (static_cast<unsigned char>(input_[offset]) & 0xc0) == 0x80) --offset;
    input_.resize(offset);
}

void DebugConsole::Previous()
{
    if (!open_ || history_.empty() || historyPosition_ == 0) return;
    if (historyPosition_ == history_.size()) draft_ = input_;
    input_ = history_[--historyPosition_];
}

void DebugConsole::Next()
{
    if (!open_ || historyPosition_ >= history_.size()) return;
    ++historyPosition_;
    input_ = historyPosition_ == history_.size() ? draft_ : history_[historyPosition_];
}

void DebugConsole::Submit()
{
    if (!open_) return;
    std::istringstream stream(input_);
    std::string command;
    if (!(stream >> command)) return;
    Print("> " + input_);
    if (history_.empty() || history_.back() != input_) history_.push_back(input_);
    if (history_.size() > 64) history_.erase(history_.begin());
    historyPosition_ = history_.size();
    input_.clear();
    draft_.clear();
    std::vector<std::string> arguments;
    std::string argument;
    while (stream >> argument) arguments.push_back(std::move(argument));
    const auto handler = handlers_.find(command);
    if (handler == handlers_.end()) { Print("Unknown command: " + command); return; }
    try { Print(handler->second(arguments)); }
    catch (const std::exception& error) { Print("Error: " + std::string(error.what())); }
}

void DebugConsole::Print(std::string text)
{
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) output_.push_back(std::move(line));
    if (output_.size() > 128) output_.erase(output_.begin(), output_.end() - 128);
}

std::string DebugConsole::Output(std::size_t lines) const
{
    std::string result;
    for (std::size_t index = output_.size() - std::min(lines, output_.size()); index < output_.size(); ++index)
    {
        if (!result.empty()) result += '\n';
        result += output_[index];
    }
    return result;
}

}
