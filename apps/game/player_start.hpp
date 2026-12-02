#pragma once

#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "gui_data.hpp"
#include "syntax_parser.hpp"
#include "../native_world_session.hpp"

namespace dillen::apps {

struct PlayerStartBookmark
{
    std::string name, description, date, icon, source;
    std::vector<std::string> countries;
};

class PlayerStartSelection
{
public:
    void Load(const std::vector<presentation_contract::PresentationAsset>& assets,
        const std::filesystem::path& root, const std::string& date, const std::string& player)
    {
        bookmarks_.clear();
        registered_.clear();
        selected_ = 0;
        date_.clear();
        player_.clear();
        const presentation_contract::PresentationAsset* declaration = nullptr;
        for (const auto& asset : assets)
            if (asset.kind == "player_start_catalog")
            {
                if (declaration) throw std::runtime_error("multiple player_start_catalog declarations");
                declaration = &asset;
            }
        if (!declaration) throw std::runtime_error("player_start_catalog is missing");
        previewThrough_ = declaration->properties.at("preview_through");
        flagDirectory_ = root / declaration->properties.at("flag_directory");
        flagExtension_ = declaration->properties.at("flag_extension");
        const auto countriesPath = root / declaration->properties.at("countries");
        const auto countriesText = Read(countriesPath);
        auto countries = Parse(countriesPath, countriesText);
        for (const auto& entry : countries.document.root.entries)
        {
            if (!entry.key || !entry.value || entry.value->kind != syntax::NodeKind::Scalar
                || entry.relation != syntax::RelationOperator::Assign)
                Fail(countriesPath, entry.span, "invalid country registration");
            const auto tag = Scalar(*entry.key);
            if (!registered_.insert(tag).second) Fail(countriesPath, entry.span, "duplicate country tag: " + tag);
        }
        const auto bookmarksPath = root / declaration->properties.at("bookmarks");
        const auto bookmarksText = Read(bookmarksPath);
        auto bookmarks = Parse(bookmarksPath, bookmarksText);
        std::set<std::string> names;
        for (const auto& entry : bookmarks.document.root.entries)
        {
            if (!entry.key || Scalar(*entry.key) != "bookmark" || !entry.value
                || entry.value->kind != syntax::NodeKind::Block || entry.relation != syntax::RelationOperator::Assign)
                Fail(bookmarksPath, entry.span, "expected bookmark block");
            PlayerStartBookmark bookmark;
            bookmark.source = bookmarksPath.generic_string() + ":" + std::to_string(entry.span.begin.line);
            std::set<std::string> fields, tags;
            for (const auto& field : entry.value->entries)
            {
                if (!field.key || !field.value || field.value->kind != syntax::NodeKind::Scalar
                    || field.relation != syntax::RelationOperator::Assign)
                    Fail(bookmarksPath, field.span, "expected bookmark scalar assignment");
                const auto key = Scalar(*field.key), value = Scalar(field.value->scalar);
                if (key == "country")
                {
                    if (!registered_.count(value)) Fail(bookmarksPath, field.span, "unregistered bookmark country: " + value);
                    if (!tags.insert(value).second) Fail(bookmarksPath, field.span, "duplicate bookmark country: " + value);
                    bookmark.countries.push_back(value);
                }
                else
                {
                    if (!fields.insert(key).second) Fail(bookmarksPath, field.span, "duplicate bookmark field: " + key);
                    if (key == "name") bookmark.name = value;
                    else if (key == "desc") bookmark.description = value;
                    else if (key == "date") bookmark.date = value;
                    else if (key == "icon") bookmark.icon = value;
                    else Fail(bookmarksPath, field.span, "unsupported bookmark field: " + key);
                }
            }
            parser::NativeStateDate parsed;
            if (bookmark.name.empty() || !ParseNativeWorldDate(bookmark.date, parsed) || bookmark.countries.empty())
                Fail(bookmarksPath, entry.span, "bookmark requires name, valid date and recommended countries");
            if (!names.insert(bookmark.name).second) Fail(bookmarksPath, entry.span, "duplicate bookmark name: " + bookmark.name);
            bookmarks_.push_back(std::move(bookmark));
        }
        if (bookmarks_.empty()) throw std::runtime_error("no native bookmarks: " + bookmarksPath.string());
        SelectBookmark(1);
        if (!date.empty())
        {
            parser::NativeStateDate parsed;
            if (!ParseNativeWorldDate(date, parsed)) throw std::runtime_error("invalid explicit startup date: " + date);
            for (std::size_t index = 0; index < bookmarks_.size(); ++index)
                if (bookmarks_[index].date == date) { SelectBookmark(index + 1); break; }
            date_ = date;
        }
        if (!player.empty()) SelectCountry(player);
    }

    void SelectBookmark(std::uint64_t item)
    {
        if (!item || item > bookmarks_.size()) throw std::runtime_error("unknown native bookmark selection");
        selected_ = static_cast<std::size_t>(item - 1);
        date_ = Bookmark().date;
        player_ = Bookmark().countries.front();
    }

    void SelectCountry(const std::string& tag)
    {
        if (!registered_.count(tag)) throw std::runtime_error("unregistered country selection: " + tag);
        player_ = tag;
    }

    void SelectCountry(std::uint64_t item)
    {
        if (!item || item > Bookmark().countries.size()) throw std::runtime_error("unknown recommended country selection");
        SelectCountry(Bookmark().countries[static_cast<std::size_t>(item - 1)]);
    }

    void Publish(presentation::gui::GuiDataRegistry& data,
        const std::function<std::string(std::string_view)>& localize) const
    {
        presentation::gui::GuiListModel bookmarks, countries;
        for (std::size_t index = 0; index < bookmarks_.size(); ++index)
        {
            const auto& entry = bookmarks_[index];
            presentation::gui::GuiListItem row;
            row.id = index + 1;
            row.fields["title"] = localize(entry.name);
            row.fields["date"] = entry.date;
            row.fields["icon"] = entry.icon;
            row.fields["source"] = entry.source;
            bookmarks.items.push_back(std::move(row));
        }
        for (std::size_t index = 0; index < Bookmark().countries.size(); ++index)
        {
            presentation::gui::GuiListItem row;
            row.id = index + 1;
            row.fields["tag"] = Bookmark().countries[index];
            countries.items.push_back(std::move(row));
        }
        data.SetList("start.bookmarks", std::move(bookmarks));
        data.SetList("start.countries", std::move(countries));
        data.Set("input.date", date_);
        data.Set("input.player", player_);
        data.Set("start.country_title", localize(player_));
        data.Set("start.heading", (date_ == Bookmark().date ? localize(Bookmark().name) : std::string("CLI")) + "  " + date_);
        data.Set("start.source", Bookmark().source);
        data.Set("start.description", localize(Bookmark().description));
    }

    const PlayerStartBookmark& Bookmark() const { return bookmarks_.at(selected_); }
    const std::vector<PlayerStartBookmark>& Bookmarks() const { return bookmarks_; }
    const std::string& Date() const { return date_; }
    const std::string& PreviewThrough() const { return previewThrough_; }
    const std::string& Player() const { return player_; }
    std::filesystem::path FlagPath(const std::string& tag) const
    {
        if (!registered_.count(tag)) throw std::runtime_error("flag requires registered country: " + tag);
        return flagDirectory_ / (tag + flagExtension_);
    }

private:
    static std::string Read(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file) throw std::runtime_error("missing native startup content: " + path.string());
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }
    static syntax::ParseResult Parse(const std::filesystem::path& path, const std::string& text)
    {
        auto result = syntax::ParseStructuredText(text);
        if (!result.Succeeded()) Fail(path, result.diagnostics.front().span, result.diagnostics.front().message);
        return result;
    }
    [[noreturn]] static void Fail(const std::filesystem::path& path, const syntax::SourceSpan& span, const std::string& message)
    {
        throw std::runtime_error(path.generic_string() + ":" + std::to_string(span.begin.line) + ": " + message);
    }
    static std::string Scalar(const syntax::Token& token)
    {
        return token.kind == syntax::TokenKind::QuotedString ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
    }
    std::vector<PlayerStartBookmark> bookmarks_;
    std::set<std::string> registered_;
    std::size_t selected_ = 0;
    std::string date_, player_;
    std::filesystem::path flagDirectory_;
    std::string flagExtension_;
    std::string previewThrough_;
};

}
