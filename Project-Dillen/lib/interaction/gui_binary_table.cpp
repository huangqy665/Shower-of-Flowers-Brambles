#include "gui_binary_table.hpp"

#include <algorithm>
#include <charconv>
#include <set>
#include "package_content_digest.hpp"

namespace dillen::adapter {
namespace {

std::uint32_t Word(const std::string& bytes, std::size_t offset)
{
    std::uint32_t value = 0;
    for (std::size_t byte = 0; byte < 4; ++byte)
        value |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[offset + byte])) << (8 * byte);
    return value;
}

bool Size(const std::string& text, std::size_t& value)
{
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
}

}

bool GuiBinaryTable::Bind(const std::vector<presentation_contract::PresentationAsset>& assets,
    const SourceReader& read, std::string& message)
{
    std::vector<Table> tables;
    std::set<std::string> names;
    for (const auto& asset : assets)
    {
        if (asset.kind != "gui_binary_table") continue;
        const auto property = [&](const std::string& name) {
            const auto found = asset.properties.find(name);
            return found == asset.properties.end() ? std::string{} : found->second;
        };
        const std::set<std::string> allowed{"name", "source", "digest", "format", "group_source", "record_size", "max_rows", "max_groups", "max_bytes"};
        if (std::any_of(asset.properties.begin(), asset.properties.end(), [&](const auto& entry) { return !allowed.count(entry.first); }))
        { message = "unknown binary table property"; return false; }
        Table table;
        table.name = property("name");
        table.input = property("group_source");
        std::size_t maxGroups = 0, maxBytes = 0;
        if (property("format") != "counted_u32le_records" || table.name.empty() || table.input.empty()
            || !names.insert(table.name).second || property("source").empty() || property("digest").size() != 64
            || !Size(property("record_size"), table.stride) || table.stride < 4 || table.stride > 65536
            || !Size(property("max_rows"), table.maxRows) || !table.maxRows || table.maxRows > 1000000
            || !Size(property("max_groups"), maxGroups) || !maxGroups || maxGroups > 1000000
            || !Size(property("max_bytes"), maxBytes) || !maxBytes || maxBytes > 64 * 1024 * 1024)
        { message = "invalid bounded binary table declaration: " + asset.canonicalName; return false; }
        std::set<std::string> fields;
        for (const auto& node : asset.content)
        {
            if (node.key != "field" || !node.block)
            { message = "binary table only accepts field declarations"; return false; }
            std::map<std::string, std::string> properties;
            for (const auto& child : node.children)
                if (child.block || (child.key != "name" && child.key != "offset" && child.key != "type")
                    || !properties.emplace(child.key, child.value).second)
                { message = "invalid binary field property"; return false; }
            Field field{properties["name"]};
            if (properties["type"] != "u32" || field.name.empty() || field.name == "id"
                || !fields.insert(field.name).second || !Size(properties["offset"], field.offset)
                || field.offset > table.stride - 4 || fields.size() > 256)
            { message = "invalid binary table field"; return false; }
            table.fields.push_back(std::move(field));
        }
        if (table.fields.empty() || !read || !read(property("source"), maxBytes, table.bytes, message)) return false;
        if (table.bytes.empty() || table.bytes.size() > maxBytes
            || kernel::ComputeContentDigest(table.bytes) != property("digest"))
        { message = "binary table source size or digest mismatch: " + property("source"); return false; }
        std::size_t offset = 0;
        while (offset < table.bytes.size())
        {
            if (table.bytes.size() - offset < 4 || table.groups.size() >= maxGroups)
            { message = "binary table group bound or header is invalid"; return false; }
            const auto count = Word(table.bytes, offset);
            offset += 4;
            if (count > table.maxRows || count > (table.bytes.size() - offset) / table.stride)
            { message = "binary table row bound or payload is invalid"; return false; }
            table.groups.push_back({offset, count});
            offset += count * table.stride;
        }
        tables.push_back(std::move(table));
    }
    tables_ = std::move(tables);
    message.clear();
    return true;
}

void GuiBinaryTable::Publish(presentation::gui::GuiDataRegistry& data) const
{
    for (const auto& table : tables_)
    {
        const auto* raw = data.Find(table.input);
        const auto* index = raw ? std::get_if<std::int64_t>(raw) : nullptr;
        const auto* availability = data.Find(table.input + ".available");
        const bool available = !availability || (std::get_if<bool>(availability) && std::get<bool>(*availability));
        const bool valid = available && index && *index >= 0 && static_cast<std::uint64_t>(*index) < table.groups.size();
        presentation::gui::GuiListModel model;
        if (valid)
        {
            const auto& group = table.groups[static_cast<std::size_t>(*index)];
            model.items.reserve(group.count);
            for (std::size_t row = 0; row < group.count; ++row)
            {
                const auto offset = group.offset + row * table.stride;
                presentation::gui::GuiListItem item;
                item.id = offset + 1;
                for (const auto& field : table.fields)
                    item.fields[field.name] = static_cast<std::int64_t>(Word(table.bytes, offset + field.offset));
                model.items.push_back(std::move(item));
            }
        }
        const auto* previous = data.FindList(table.name);
        model.revision = previous ? previous->revision + (model != *previous ? 1 : 0) : 1;
        data.SetList(table.name, std::move(model));
        data.Set(table.name + ".available", valid);
        data.Set(table.name + ".status", std::string(valid ? "ok" : raw && available && !index ? "fault" : "missing"));
    }
}

}
