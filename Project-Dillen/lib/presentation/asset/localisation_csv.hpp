#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace dillen::presentation_contract { struct PresentationAsset; }

namespace dillen::presentation {

struct LocalisationText
{
    std::string text;
    std::string file;
    std::size_t line = 0;
    std::size_t byteOffset = 0;
    bool valid = false;
};

bool DecodeEncodedText(std::string_view bytes, std::string_view encoding, std::string& text);
std::string ExpandLocalisationNewlines(std::string_view text);

class LocalisationCsvCatalog
{
public:
    bool LoadDeclared(const std::vector<presentation_contract::PresentationAsset>& assets,
        const std::filesystem::path& contentBase, std::string& message);
    bool Load(const std::filesystem::path& directory, const std::filesystem::path& order,
        const std::filesystem::path& exclusions, std::string& message, std::size_t textColumn = 1);
    const LocalisationText* Find(std::string_view key) const;
    const std::map<std::string, LocalisationText, std::less<>>& Entries() const { return entries_; }
    const std::vector<std::string>& Diagnostics() const { return diagnostics_; }
    std::size_t FileCount() const { return fileCount_; }

private:
    bool LoadFiles(const std::filesystem::path& directory, const std::filesystem::path& order,
        const std::filesystem::path& exclusions, std::string& message, std::size_t textColumn,
        const std::filesystem::path& contentBase);
    std::map<std::string, LocalisationText, std::less<>> entries_;
    std::vector<std::string> diagnostics_;
    std::size_t fileCount_ = 0;
};

}
