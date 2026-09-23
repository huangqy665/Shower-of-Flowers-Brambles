#include "terrain_definitions.hpp"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace dillen::adapter {

namespace {

// A Paradox key/value tree, only as much of it as terrain.txt uses. A node is
// either a leaf (one token) or a block (an ordered list of key -> node). Keys
// repeat -- `color` appears once per category -- so this keeps the list rather
// than a map. A bare token inside a block (the numbers in `color = { 0 0 255
// }`) is stored as a leaf keyed by itself.
struct Node
{
    bool block = false;
    std::string value;
    std::vector<std::pair<std::string, Node>> children;

    const Node* Find(const std::string& key) const
    {
        for (const auto& entry : children)
        {
            if (entry.first == key)
            {
                return &entry.second;
            }
        }
        return nullptr;
    }
};

class Tokeniser
{
public:
    explicit Tokeniser(const std::string& text) : text_(text) {}

    void PushBack(std::string token)
    {
        pending_ = std::move(token);
        havePending_ = true;
    }

    // `{`, `}` and `=` are their own tokens; everything else is a run of
    // non-space, non-delimiter bytes. `#` runs to end of line. Empty at end.
    std::string Next()
    {
        if (havePending_)
        {
            havePending_ = false;
            return std::move(pending_);
        }
        for (;;)
        {
            while (position_ < text_.size()
                && std::isspace(static_cast<unsigned char>(text_[position_])))
            {
                ++position_;
            }
            if (position_ >= text_.size())
            {
                return {};
            }
            if (text_[position_] == '#')
            {
                while (position_ < text_.size() && text_[position_] != '\n')
                {
                    ++position_;
                }
                continue;
            }
            break;
        }
        const char c = text_[position_];
        if (c == '{' || c == '}' || c == '=')
        {
            ++position_;
            return std::string(1, c);
        }
        const std::size_t begin = position_;
        while (position_ < text_.size())
        {
            const char d = text_[position_];
            if (std::isspace(static_cast<unsigned char>(d))
                || d == '{' || d == '}' || d == '=' || d == '#')
            {
                break;
            }
            ++position_;
        }
        return text_.substr(begin, position_ - begin);
    }

private:
    const std::string& text_;
    std::size_t position_ = 0;
    std::string pending_;
    bool havePending_ = false;
};

// Parses the body of a block until a matching `}` or end of input.
Node ParseBlock(Tokeniser& tokens, bool& ok)
{
    Node node;
    node.block = true;
    for (;;)
    {
        std::string key = tokens.Next();
        if (key.empty() || key == "}")
        {
            return node;
        }
        if (key == "{" || key == "=")
        {
            ok = false;
            return node;
        }
        std::string lookahead = tokens.Next();
        if (lookahead == "=")
        {
            std::string value = tokens.Next();
            if (value == "{")
            {
                Node child = ParseBlock(tokens, ok);
                node.children.emplace_back(std::move(key), std::move(child));
                if (!ok)
                {
                    return node;
                }
            }
            else if (value.empty() || value == "}" || value == "=")
            {
                ok = false;
                return node;
            }
            else
            {
                Node leaf;
                leaf.value = std::move(value);
                node.children.emplace_back(std::move(key), std::move(leaf));
            }
        }
        else
        {
            // `key` was a bare value; `lookahead` belongs to the next pair.
            Node leaf;
            leaf.value = key;
            node.children.emplace_back(std::move(key), std::move(leaf));
            tokens.PushBack(std::move(lookahead));
        }
    }
}

// The bare-number leaves of a block, in order.
std::vector<long> Numbers(const Node& block)
{
    std::vector<long> out;
    for (const auto& entry : block.children)
    {
        const std::string& text = entry.second.value;
        if (text.empty())
        {
            continue;
        }
        char* end = nullptr;
        const long value = std::strtol(text.c_str(), &end, 10);
        if (end != text.c_str() && *end == '\0')
        {
            out.push_back(value);
        }
    }
    return out;
}

bool IsYes(const Node* node)
{
    return node != nullptr && !node->block
        && (node->value == "yes" || node->value == "true"
            || node->value == "1");
}

}

bool ParseTerrainDefinitions(
    const std::filesystem::path& path,
    TerrainDefinitions& out,
    std::string& message
)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        message = "terrain.txt could not be opened";
        return false;
    }
    const std::string text(
        (std::istreambuf_iterator<char>(file)),
        std::istreambuf_iterator<char>()
    );

    Tokeniser tokens(text);
    bool ok = true;
    const Node root = ParseBlock(tokens, ok);
    if (!ok)
    {
        message = "terrain.txt is not a well-formed Paradox file";
        return false;
    }

    out.categories.clear();
    out.categoryByIndex.fill(-1);

    const Node* categories = root.Find("categories");
    if (categories == nullptr || !categories->block)
    {
        message = "terrain.txt has no categories block";
        return false;
    }

    std::vector<std::pair<std::string, std::size_t>> byName;
    for (const auto& entry : categories->children)
    {
        if (!entry.second.block)
        {
            continue;
        }
        TerrainCategory category;
        category.name = entry.first;
        const Node* colour = entry.second.Find("color");
        if (colour != nullptr && colour->block)
        {
            const std::vector<long> rgb = Numbers(*colour);
            if (rgb.size() >= 3)
            {
                const auto clamp = [](long value) -> std::uint8_t
                {
                    return static_cast<std::uint8_t>(
                        value < 0 ? 0 : (value > 255 ? 255 : value));
                };
                category.red = clamp(rgb[0]);
                category.green = clamp(rgb[1]);
                category.blue = clamp(rgb[2]);
            }
        }
        category.isWater = IsYes(entry.second.Find("is_water"));
        byName.emplace_back(category.name, out.categories.size());
        out.categories.push_back(std::move(category));
    }
    if (out.categories.empty())
    {
        message = "terrain.txt categories block is empty";
        return false;
    }

    const auto positionOf = [&byName](const std::string& name) -> long
    {
        for (const auto& entry : byName)
        {
            if (entry.first == name)
            {
                return static_cast<long>(entry.second);
            }
        }
        return -1;
    };

    for (const auto& entry : root.children)
    {
        if (entry.first == "categories" || !entry.second.block)
        {
            continue;
        }
        const Node* type = entry.second.Find("type");
        const Node* colour = entry.second.Find("color");
        if (type == nullptr || type->block || colour == nullptr
            || !colour->block)
        {
            continue;
        }
        const long position = positionOf(type->value);
        if (position < 0)
        {
            continue;
        }
        for (const long index : Numbers(*colour))
        {
            if (index >= 0 && index < 256)
            {
                out.categoryByIndex[static_cast<std::size_t>(index)] =
                    static_cast<std::int16_t>(position);
            }
        }
    }

    return true;
}

}
