#include "localisation_csv.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iterator>
#include <limits>
#include <set>

#include "presentation_asset.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace dillen::presentation {
namespace {

struct Row
{
    std::vector<std::string> cells;
    std::size_t line = 1;
    std::size_t offset = 0;
    bool valid = true;
};

bool Read(const std::filesystem::path& path, std::string& bytes)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) return false;
    bytes.assign(std::istreambuf_iterator<char>(stream), {});
    return !stream.bad();
}

std::vector<Row> Rows(std::string_view bytes, char delimiter, bool utf8Bom = true)
{
    std::vector<Row> rows;
    std::size_t offset = utf8Bom && bytes.substr(0, 3) == "\xef\xbb\xbf" ? 3 : 0;
    std::size_t line = 1;
    while (offset < bytes.size())
    {
        Row row{{}, line, offset, true};
        bool end = false;
        while (!end)
        {
            std::string cell;
            if (offset < bytes.size() && bytes[offset] == '"')
            {
                ++offset;
                bool closed = false;
                while (offset < bytes.size())
                {
                    const char character = bytes[offset++];
                    if (character == '"')
                    {
                        if (offset < bytes.size() && bytes[offset] == '"') { cell += '"'; ++offset; }
                        else { closed = true; break; }
                    }
                    else
                    {
                        cell += character;
                        if (character == '\n' || (character == '\r' && (offset == bytes.size() || bytes[offset] != '\n'))) ++line;
                    }
                }
                if (!closed) row.valid = false;
                while (offset < bytes.size() && (bytes[offset] == ' ' || bytes[offset] == '\t') && bytes[offset] != delimiter) ++offset;
                if (offset < bytes.size() && bytes[offset] != delimiter && bytes[offset] != '\r' && bytes[offset] != '\n')
                {
                    row.valid = false;
                    while (offset < bytes.size() && bytes[offset] != '\r' && bytes[offset] != '\n') ++offset;
                }
            }
            else
            {
                while (offset < bytes.size() && bytes[offset] != delimiter && bytes[offset] != '\r' && bytes[offset] != '\n')
                    cell += bytes[offset++];
            }
            row.cells.push_back(std::move(cell));
            if (offset < bytes.size() && bytes[offset] == delimiter) { ++offset; continue; }
            if (offset < bytes.size())
            {
                if (bytes[offset++] == '\r' && offset < bytes.size() && bytes[offset] == '\n') ++offset;
                ++line;
            }
            end = true;
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

bool SourceName(std::string_view name)
{
    return !name.empty() && name != "." && name != ".."
        && name.find_first_of("/\\:") == std::string_view::npos && name.find('\0') == name.npos;
}

bool ResolveInside(const std::filesystem::path& base, std::filesystem::path& path,
    bool directory, std::string& message)
{
    namespace fs = std::filesystem;
    std::error_code error;
    const auto target = fs::canonical(path, error);
    if (error) { message = "cannot resolve localisation path: " + path.string() + ": " + error.message(); return false; }
    const auto relative = target.lexically_relative(base);
    if (relative.empty() || relative.has_root_path() || *relative.begin() == "..")
    { message = "localisation path escapes content base: " + path.string(); return false; }
    if (directory ? !fs::is_directory(target, error) : !fs::is_regular_file(target, error))
    { message = "wrong localisation path type: " + path.string(); return false; }
    path = target;
    return true;
}

bool DeclaredPath(const std::filesystem::path& base, std::string name, bool directory,
    std::filesystem::path& path, std::string& message)
{
    std::replace(name.begin(), name.end(), '\\', '/');
    if (name.empty() || name.find(':') != name.npos || name.find('\0') != name.npos)
    { message = "expected a relative localisation path: " + name; return false; }
    const auto relative = std::filesystem::u8path(name);
    if (relative.has_root_path() || std::find(relative.begin(), relative.end(), "..") != relative.end())
    { message = "expected a relative localisation path without parent traversal: " + name; return false; }
    path = base / relative;
    return ResolveInside(base, path, directory, message);
}

}

bool DecodeEncodedText(std::string_view bytes, std::string_view encoding, std::string& text)
{
    text.clear();
    if (encoding != "UTF-8" && encoding != "GBK") return false;
    if (bytes.empty()) return true;
    if (bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return false;
#ifdef _WIN32
    const UINT codepage = encoding == "UTF-8" ? CP_UTF8 : 936;
    const int length = MultiByteToWideChar(codepage, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    if (!length) return false;
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    if (!MultiByteToWideChar(codepage, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), wide.data(), length)) return false;
    const int utf8Length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), length, nullptr, 0, nullptr, nullptr);
    if (!utf8Length) return false;
    text.resize(static_cast<std::size_t>(utf8Length));
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), length, text.data(), utf8Length, nullptr, nullptr) != 0;
#else
    if (encoding != "UTF-8") return false;
    std::size_t offset = 0;
    while (offset < bytes.size())
    {
        const auto first = static_cast<unsigned char>(bytes[offset++]);
        if (first < 0x80) continue;
        const unsigned count = first >= 0xc2 && first <= 0xdf ? 1 : first >= 0xe0 && first <= 0xef ? 2 : first >= 0xf0 && first <= 0xf4 ? 3 : 0;
        if (!count || bytes.size() - offset < count) return false;
        unsigned scalar = first & (0x7f >> (count + 1));
        for (unsigned index = 0; index < count; ++index)
        {
            const auto next = static_cast<unsigned char>(bytes[offset++]);
            if ((next & 0xc0) != 0x80) return false;
            scalar = scalar * 64 + (next & 0x3f);
        }
        if (scalar < (count == 1 ? 0x80u : count == 2 ? 0x800u : 0x10000u)
            || scalar > 0x10ffff || (scalar >= 0xd800 && scalar <= 0xdfff)) return false;
    }
    text.assign(bytes);
    return true;
#endif
}

static bool DecodeLocalisedValue(std::string_view bytes, std::string_view encoding, std::string& text)
{
    if (encoding != "GBK" || bytes.find('\xA7') == bytes.npos) return DecodeEncodedText(bytes, encoding, text);
    std::string result, segment;
    std::size_t start = 0;
    for (std::size_t offset = 0; offset < bytes.size();)
    {
        const auto lead = static_cast<unsigned char>(bytes[offset]);
        if (lead == 0xA7 && offset + 1 < bytes.size()
            && std::string_view("BGRWYbgr!").find(bytes[offset + 1]) != std::string_view::npos)
        {
            if (!DecodeEncodedText(bytes.substr(start, offset - start), encoding, segment)) return false;
            result.append(segment).append("\xC2\xA7").push_back(bytes[offset + 1]);
            offset += 2;
            start = offset;
        }
        else offset += lead >= 0x81 && lead <= 0xFE && offset + 1 < bytes.size() ? 2 : 1;
    }
    if (!DecodeEncodedText(bytes.substr(start), encoding, segment)) return false;
    result.append(segment);
    text.swap(result);
    return true;
}

std::string ExpandLocalisationNewlines(std::string_view text)
{
    std::string result;
    for (std::size_t offset = 0; offset < text.size(); ++offset)
    {
        if (text[offset] == '\\' && offset + 1 < text.size() && text[offset + 1] == 'n') { result += '\n'; ++offset; }
        else result += text[offset];
    }
    return result;
}

bool LocalisationCsvCatalog::LoadDeclared(const std::vector<presentation_contract::PresentationAsset>& assets,
    const std::filesystem::path& contentBase, std::string& message)
{
    const presentation_contract::PresentationAsset* declaration = nullptr;
    for (const auto& asset : assets)
    {
        if (asset.kind != "localisation_csv") continue;
        if (declaration) { message = "multiple localisation_csv declarations"; return false; }
        declaration = &asset;
    }
    if (!declaration) { message = "missing localisation_csv declaration"; return false; }
    const auto& properties = declaration->properties;
    if (!declaration->content.empty() || !declaration->queries.empty() || !declaration->assetPath.empty()
        || !declaration->assetDigest.empty() || properties.size() != 4 || !properties.count("directory")
        || !properties.count("load_order") || !properties.count("exclusions") || !properties.count("text_column_one_based"))
    { message = "localisation_csv requires only directory, load_order, exclusions and text_column_one_based properties"; return false; }
    const auto& text = properties.at("text_column_one_based");
    std::size_t column = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), column);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || column == 0)
    { message = "localisation_csv text_column_one_based must be a positive decimal integer"; return false; }

    namespace fs = std::filesystem;
    if (contentBase.empty()) { message = "missing localisation content base"; return false; }
    std::error_code error;
    const auto base = fs::canonical(contentBase, error);
    if (error || !fs::is_directory(base, error)) { message = "invalid localisation content base"; return false; }
    try
    {
        fs::path directory, order, exclusions;
        if (!DeclaredPath(base, properties.at("directory"), true, directory, message)
            || !DeclaredPath(base, properties.at("load_order"), false, order, message)
            || !DeclaredPath(base, properties.at("exclusions"), false, exclusions, message)) return false;
        return LoadFiles(directory, order, exclusions, message, column - 1, base);
    }
    catch (const fs::filesystem_error& failure) { message = failure.what(); return false; }
}

bool LocalisationCsvCatalog::Load(const std::filesystem::path& directory, const std::filesystem::path& order,
    const std::filesystem::path& exclusions, std::string& message, std::size_t textColumn)
{
    return LoadFiles(directory, order, exclusions, message, textColumn, {});
}

bool LocalisationCsvCatalog::LoadFiles(const std::filesystem::path& directory, const std::filesystem::path& order,
    const std::filesystem::path& exclusions, std::string& message, std::size_t textColumn,
    const std::filesystem::path& contentBase)
{
    message.clear();
    LocalisationCsvCatalog staged;
    std::string bytes;
    if (!Read(order, bytes)) { message = "cannot read localisation load order: " + order.string(); return false; }
    const auto files = Rows(bytes, '\t');
    if (files.empty() || files.front().cells != std::vector<std::string>{"File", "Encoding"})
    { message = "localisation order requires File and Encoding columns"; return false; }
    std::set<std::pair<std::string, std::string>> disabled;
    std::set<std::pair<std::string, std::string>> matched;
    if (!exclusions.empty())
    {
        if (!Read(exclusions, bytes)) { message = "cannot read localisation exclusions: " + exclusions.string(); return false; }
        const auto rules = Rows(bytes, '\t');
        if (rules.empty() || rules.front().cells != std::vector<std::string>{"File", "Key"})
        { message = "localisation exclusions require File and Key columns"; return false; }
        for (std::size_t index = 1; index < rules.size(); ++index)
        {
            const auto& row = rules[index];
            if (row.cells.size() == 1 && row.cells[0].empty()) continue;
            if (!row.valid || row.cells.size() != 2 || !SourceName(row.cells[0]) || row.cells[1].empty())
            { message = "invalid localisation exclusion declaration"; return false; }
            disabled.emplace(row.cells[0], row.cells[1]);
        }
    }
    std::set<std::string> loaded;
    for (std::size_t index = 1; index < files.size(); ++index)
    {
        const auto& file = files[index];
        if (file.cells.size() == 1 && file.cells[0].empty()) continue;
        if (!file.valid || file.cells.size() != 2 || !SourceName(file.cells[0]) || !loaded.insert(file.cells[0]).second
            || (file.cells[1] != "UTF-8" && file.cells[1] != "GBK"))
        { message = "invalid localisation file or encoding declaration at line " + std::to_string(file.line); return false; }
        const auto path = directory / (contentBase.empty() ? std::filesystem::path(file.cells[0]) : std::filesystem::u8path(file.cells[0]));
        auto source = path;
        if (!contentBase.empty() && !ResolveInside(contentBase, source, false, message)) return false;
        if (!Read(source, bytes)) { message = "cannot read declared localisation CSV: " + path.string(); return false; }
        ++staged.fileCount_;
        for (const auto& row : Rows(bytes, ';', file.cells[1] == "UTF-8"))
        {
            if (row.cells.empty() || row.cells[0].empty() || row.cells[0][0] == '#') continue;
            std::string key;
            if (!DecodeEncodedText(row.cells[0], file.cells[1], key))
            { staged.diagnostics_.push_back(path.string() + ":" + std::to_string(row.line) + ": invalid key encoding"); continue; }
            if (key == "CODE" || key == "Tag" || key == "xxxx") continue;
            const auto rule = std::make_pair(file.cells[0], key);
            if (disabled.count(rule)) { matched.insert(rule); continue; }
            LocalisationText value{{}, path.generic_string(), row.line, row.offset, false};
            value.valid = row.valid && row.cells.size() > textColumn && DecodeLocalisedValue(row.cells[textColumn], file.cells[1], value.text);
            if (!value.valid) staged.diagnostics_.push_back(value.file + ":" + std::to_string(value.line) + ": invalid CSV row or declared text encoding for " + key);
            staged.entries_[key] = std::move(value);
        }
    }
    if (matched != disabled) { message = "localisation exclusion has no matching source row"; return false; }
    *this = std::move(staged);
    return true;
}

const LocalisationText* LocalisationCsvCatalog::Find(std::string_view key) const
{
    const auto found = entries_.find(key);
    return found == entries_.end() ? nullptr : &found->second;
}

}
