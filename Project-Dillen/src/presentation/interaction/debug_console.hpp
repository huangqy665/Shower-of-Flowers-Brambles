#pragma once

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace dillen::presentation {

class DebugConsole
{
public:
    using Handler = std::function<std::string(const std::vector<std::string>&)>;
    static constexpr char ToggleHotkey = '~';
    bool Register(std::string name, Handler handler);
    void Toggle() { open_ = !open_; }
    void Close() { open_ = false; }
    bool IsOpen() const { return open_; }
    void Append(std::string_view text);
    void Backspace();
    void Previous();
    void Next();
    void Submit();
    void Print(std::string text);
    const std::string& Input() const { return input_; }
    std::string Output(std::size_t lines = 8) const;

private:
    std::map<std::string, Handler, std::less<>> handlers_;
    std::vector<std::string> history_, output_;
    std::string input_, draft_;
    std::size_t historyPosition_ = 0;
    bool open_ = false;
};

}
