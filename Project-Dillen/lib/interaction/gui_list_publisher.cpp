#include "gui_list_publisher.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <functional>
#include <map>
#include <set>
#include <tuple>

namespace dillen::adapter {
namespace {

using Node = presentation_contract::PresentationAssetNode;
using Value = presentation::gui::GuiDataValue;

std::string Property(const Node& node, const std::string& name)
{
    for (const auto& child : node.children) if (child.key == name) return child.value;
    return {};
}

bool Shape(const Node& node, std::initializer_list<std::string_view> scalar,
    std::initializer_list<std::string_view> blocks)
{
    if (!node.block) return false;
    std::set<std::string> seen;
    for (const auto& child : node.children)
    {
        if (child.block && std::find(blocks.begin(), blocks.end(), child.key) != blocks.end()) continue;
        if (child.block || !seen.insert(child.key).second
            || std::find(scalar.begin(), scalar.end(), child.key) == scalar.end()) return false;
    }
    return true;
}

bool Missing(const Value* value)
{
    return !value || std::holds_alternative<std::monostate>(*value);
}

bool Comparable(const Value& value)
{
    const auto* decimal = std::get_if<double>(&value);
    return !decimal || std::isfinite(*decimal);
}

int NaturalCompare(const std::string& left, const std::string& right)
{
    const auto digit = [](char character) { return character >= '0' && character <= '9'; };
    std::size_t first = 0, second = 0;
    while (first < left.size() && second < right.size())
    {
        if (digit(left[first]) && digit(right[second]))
        {
            auto endFirst = first, endSecond = second;
            while (endFirst < left.size() && digit(left[endFirst])) ++endFirst;
            while (endSecond < right.size() && digit(right[endSecond])) ++endSecond;
            if (endFirst - first != endSecond - second) return endFirst - first < endSecond - second ? -1 : 1;
            const auto order = left.compare(first, endFirst - first, right, second, endSecond - second);
            if (order) return order;
            first = endFirst;
            second = endSecond;
        }
        else if (left[first] != right[second]) return left[first] < right[second] ? -1 : 1;
        else { ++first; ++second; }
    }
    return first == left.size() ? (second == right.size() ? 0 : -1) : 1;
}

int Compare(const Value& left, const Value& right, bool natural)
{
    if (left.index() != right.index()) return left.index() < right.index() ? -1 : 1;
    return std::visit([&](const auto& item) {
        using Type = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<Type, std::monostate>) return 0;
        else
        {
            const auto& other = std::get<Type>(right);
            if constexpr (std::is_same_v<Type, std::string>)
                if (natural) return NaturalCompare(item, other);
            return item < other ? -1 : other < item ? 1 : 0;
        }
    }, left);
}

std::uint64_t Identity(const Value* value)
{
    if (!value) return 0;
    if (const auto* integer = std::get_if<std::int64_t>(value)) return *integer > 0 ? static_cast<std::uint64_t>(*integer) : 0;
    const auto* text = std::get_if<std::string>(value);
    if (!text) return 0;
    std::uint64_t result = 0;
    const auto parsed = std::from_chars(text->data(), text->data() + text->size(), result);
    return parsed.ec == std::errc{} && parsed.ptr == text->data() + text->size() ? result : 0;
}

}

bool GuiListPublisher::Bind(const std::vector<presentation_contract::PresentationAsset>& assets, std::string& message)
{
    std::vector<Binding> candidate;
    std::map<std::string, std::size_t> names;
    std::set<std::string> counts;
    for (const auto& asset : assets)
    {
        if (asset.kind != "gui_list_binding") continue;
        for (const auto& node : asset.content)
        {
            if (node.key != "view" || !Shape(node, {"name", "source", "parent", "collapsed", "collapsed_match_field", "collapsed_match_source", "preserve_order"}, {"sort", "merge", "group", "when_any"}))
            { message = "invalid list view"; return false; }
            Binding binding;
            binding.name = Property(node, "name"); binding.source = Property(node, "source");
            binding.parent = Property(node, "parent"); binding.collapsed = Property(node, "collapsed");
            binding.collapsedMatchField = Property(node, "collapsed_match_field");
            binding.collapsedMatchSource = Property(node, "collapsed_match_source");
            if (binding.collapsedMatchField.empty() != binding.collapsedMatchSource.empty()
                || (!binding.collapsedMatchField.empty() && (binding.parent.empty() || binding.collapsed.empty())))
            { message = "collapsed scope requires parent, collapsed and paired match field/source"; return false; }
            if (binding.name.empty() || binding.source.empty() || binding.name == binding.source
                || !names.emplace(binding.name, candidate.size()).second)
            { message = "list view requires distinct source and unique output"; return false; }
            for (const auto& child : node.children)
            {
                if (child.key == "when_any")
                {
                    if (!binding.matchSource.empty() || !Shape(child, {"source", "count"}, {"require"}))
                    { message = "invalid or duplicate list match"; return false; }
                    binding.matchSource = Property(child, "source");
                    binding.matchCount = Property(child, "count");
                    if (binding.matchSource.empty() || binding.matchCount.empty()
                        || binding.matchCount == binding.matchSource || binding.matchCount == binding.source
                        || !counts.insert(binding.matchCount).second)
                    { message = "list match requires a source and unique count output"; return false; }
                    for (const auto& test : child.children)
                    {
                        if (test.key != "require") continue;
                        const auto field = Property(test, "field");
                        if (!Shape(test, {"field"}, {}) || field.empty()
                            || std::find(binding.requiredFlags.begin(), binding.requiredFlags.end(), field) != binding.requiredFlags.end())
                        { message = "invalid or duplicate list match field"; return false; }
                        binding.requiredFlags.push_back(field);
                    }
                }
                if (child.key == "group")
                {
                    Group group{Property(child, "field"), Property(child, "ordinal"), Property(child, "include"),
                        Property(child, "case"), Property(child, "normalized")};
                    if (!Shape(child, {"field", "ordinal", "include", "case", "normalized"}, {})
                        || group.field.empty() || group.ordinal.empty()
                        || group.field == group.ordinal
                        || (!group.letterCase.empty() && group.letterCase != "upper" && group.letterCase != "lower")
                        || (!group.normalized.empty() && (group.normalized == group.field || group.normalized == group.ordinal))
                        || std::any_of(binding.groups.begin(), binding.groups.end(),
                            [&](const auto& prior) { return prior.ordinal == group.ordinal || prior.normalized == group.ordinal
                                || (!group.normalized.empty() && (prior.ordinal == group.normalized || prior.normalized == group.normalized)); }))
                    { message = "invalid list group ordinal"; return false; }
                    binding.groups.push_back(std::move(group));
                }
                if (child.key == "merge")
                {
                    Merge merge{Property(child, "source"), Property(child, "row_field"),
                        Property(child, "column_field"), Property(child, "value_field")};
                    const auto fields = static_cast<int>(!merge.rowField.empty())
                        + !merge.columnField.empty() + !merge.valueField.empty();
                    if (!Shape(child, {"source", "row_field", "column_field", "value_field"}, {})
                        || merge.source.empty() || (fields != 0 && fields != 3))
                    { message = "invalid list merge"; return false; }
                    binding.merges.push_back(std::move(merge));
                }
                if (child.key == "sort")
                {
                    const auto field = Property(child, "field"), direction = Property(child, "direction");
                    const auto fieldSource = Property(child, "field_source");
                    const auto directionSource = Property(child, "direction_source");
                    const auto emptyAsMissing = Property(child, "empty_as_missing");
                    const auto comparator = Property(child, "comparator");
                    if (!Shape(child, {"field", "direction", "field_source", "direction_source", "empty_as_missing", "comparator"}, {})
                        || field.empty() == fieldSource.empty() || direction.empty() == directionSource.empty()
                        || (!emptyAsMissing.empty() && emptyAsMissing != "yes" && emptyAsMissing != "no")
                        || (!comparator.empty() && comparator != "lexical" && comparator != "natural")
                        || (!direction.empty() && direction != "ascending" && direction != "descending"))
                    { message = "invalid list sort key"; return false; }
                    binding.keys.push_back({field, fieldSource, directionSource, direction == "descending", emptyAsMissing == "yes", comparator == "natural"});
                }
            }
            const auto preserve = Property(node, "preserve_order");
            binding.preserveOrder = preserve == "yes";
            if ((!preserve.empty() && !binding.preserveOrder && preserve != "no")
                || (binding.preserveOrder && !binding.keys.empty()))
            { message = "preserve_order requires yes/no and cannot override a sort"; return false; }
            candidate.push_back(std::move(binding));
        }
    }
    for (const auto& count : counts)
        if (names.count(count)) { message = "list match count conflicts with view: " + count; return false; }
    std::vector<Binding> ordered;
    std::set<std::string> emitted;
    while (ordered.size() < candidate.size())
    {
        bool progress = false;
        for (const auto& binding : candidate)
        {
            if (emitted.count(binding.name)) continue;
            const auto ready = [&](const std::string& source) { return !names.count(source) || emitted.count(source); };
            if (!ready(binding.source) || !ready(binding.collapsed) || !ready(binding.matchSource)
                || !std::all_of(binding.merges.begin(), binding.merges.end(),
                    [&](const auto& merge) { return ready(merge.source); })) continue;
            ordered.push_back(binding); emitted.insert(binding.name); progress = true;
        }
        if (!progress) { message = "cyclic list view dependencies"; return false; }
    }
    bindings_ = std::move(ordered); message.clear(); return true;
}

std::set<std::string> GuiListPublisher::ViewNames() const
{
    std::set<std::string> names;
    for (const auto& binding : bindings_) names.insert(binding.name);
    return names;
}

bool GuiListPublisher::Publish(presentation::gui::GuiDataRegistry& data, std::string& message) const
{
    const auto clearCount = [&](const Binding& binding) {
        if (binding.matchCount.empty()) return;
        data.Remove(binding.matchCount);
        data.Set(binding.matchCount + ".available", false);
    };
    for (const auto& binding : bindings_)
    {
        const auto fail = [&](const std::string& reason) {
            message = binding.name + ": " + reason;
            for (const auto* unpublished = &binding; unpublished != bindings_.data() + bindings_.size(); ++unpublished)
            {
                data.RemoveList(unpublished->name);
                clearCount(*unpublished);
                data.Set(unpublished->name + ".available", false);
                data.Set(unpublished->name + ".message", message);
            }
            return false;
        };
        const auto readKey = [&](const std::string& name, std::string& value) {
            const auto* raw = data.Find(name);
            const auto* available = data.Find(name + ".available");
            const auto* text = raw ? std::get_if<std::string>(raw) : nullptr;
            if (!text || text->find_first_not_of(" \t\r\n") == std::string::npos
                || (available && (!std::get_if<bool>(available) || !std::get<bool>(*available)))) return false;
            value = *text;
            return true;
        };
        const auto readList = [&](const std::string& key) -> const presentation::gui::GuiListModel* {
            const auto* list = data.FindList(key);
            if (!list) return nullptr;
            const auto* available = data.Find(key + ".available");
            if (!available || (std::get_if<bool>(available) && std::get<bool>(*available))) return list;
            return list->items.empty() && data.ResolveText(key + ".status") == "empty" ? list : nullptr;
        };
        const auto* source = readList(binding.source);
        const auto* matches = binding.matchSource.empty() ? nullptr : readList(binding.matchSource);
        if (!source || (!binding.matchSource.empty() && !matches))
        {
            clearCount(binding);
            data.RemoveList(binding.name);
            data.Set(binding.name + ".available", false);
            data.Set(binding.name + ".message", "unavailable list source: " + (source ? binding.matchSource : binding.source));
            continue;
        }
        auto keys = binding.keys;
        for (auto& key : keys)
        {
            if (!key.fieldSource.empty() && !readKey(key.fieldSource, key.field))
                return fail("dynamic sort field is missing or invalid: " + key.fieldSource);
            if (!key.directionSource.empty())
            {
                std::string direction;
                if (!readKey(key.directionSource, direction)
                    || (direction != "ascending" && direction != "descending"))
                    return fail("dynamic sort direction is missing or invalid: " + key.directionSource);
                key.descending = direction == "descending";
            }
        }
        if (source->items.size() > 100000)
        { return fail("list view exceeds row budget"); }
        auto output = *source;
        std::map<std::uint64_t, std::size_t> identities;
        for (std::size_t index = 0; index < output.items.size(); ++index)
            if (!output.items[index].id || !identities.emplace(output.items[index].id, index).second)
            { return fail("list view has missing or duplicate identity"); }
        for (const auto& merge : binding.merges)
        {
            const auto* raw = data.Find(merge.source + ".status");
            const auto* mergeStatus = raw ? std::get_if<std::string>(raw) : nullptr;
            if (mergeStatus && (*mergeStatus == "fault" || *mergeStatus == "budget_exceeded"))
            {
                const auto detail = data.ResolveText(merge.source + ".message");
                return fail("list merge source " + merge.source + ": " + *mergeStatus + (detail.empty() ? "" : ": " + detail));
            }
            if (mergeStatus && (*mergeStatus == "missing" || *mergeStatus == "empty")) continue;
            const auto* fields = data.FindList(merge.source);
            const auto* available = data.Find(merge.source + ".available");
            if (!fields || (available && (!std::get_if<bool>(available) || !std::get<bool>(*available)))) continue;
            if (fields->items.size() > 100000) return fail("list merge exceeds row budget");
            std::set<std::uint64_t> seen;
            for (const auto& row : fields->items)
            {
                if (!row.id || !seen.insert(row.id).second) return fail("list merge has missing or duplicate identity");
                if (!merge.rowField.empty())
                {
                    const auto identity = Identity(row.Find(merge.rowField));
                    const auto* rawColumn = row.Find(merge.columnField);
                    const auto* column = rawColumn ? std::get_if<std::string>(rawColumn) : nullptr;
                    const auto* value = row.Find(merge.valueField);
                    const auto found = identities.find(identity);
                    if (!identity || found == identities.end() || !column
                        || column->find_first_not_of(" \t\r\n") == std::string::npos
                        || Missing(value) || !Comparable(*value))
                        return fail("list pivot has an invalid row, column or value");
                    auto& destination = output.items[found->second].fields;
                    if (!destination.emplace(*column, *value).second)
                        return fail("list pivot has a duplicate cell: " + *column);
                    continue;
                }
                const auto found = identities.find(row.id);
                if (found == identities.end()) continue;
                auto& destination = output.items[found->second].fields;
                for (const auto& field : row.fields)
                {
                    const auto prior = destination.find(field.first);
                    if (prior != destination.end() && prior->second != field.second)
                    { return fail("list merge has conflicting fields: " + field.first); }
                    destination[field.first] = field.second;
                }
            }
        }
        for (const auto& row : output.items)
            for (const auto& key : keys)
                if (const auto* value = row.Find(key.field); value && !Comparable(*value))
                { return fail("nonfinite list sort value"); }
        const auto less = [&](const auto& left, const auto& right) {
            for (const auto& key : keys)
            {
                const auto* first = left.Find(key.field); const auto* second = right.Find(key.field);
                const auto missing = [&](const Value* value) {
                    const auto* text = value ? std::get_if<std::string>(value) : nullptr;
                    return Missing(value) || (key.emptyAsMissing && text && text->empty());
                };
                if (missing(first) != missing(second)) return !missing(first);
                if (missing(first)) continue;
                const auto order = Compare(*first, *second, key.natural);
                if (order) return key.descending ? order > 0 : order < 0;
            }
            return left.id < right.id;
        };
        if (!binding.preserveOrder) std::stable_sort(output.items.begin(), output.items.end(), less);
        for (const auto& group : binding.groups)
        {
            std::map<Value, std::int64_t> ordinals;
            for (auto& row : output.items)
            {
                const auto* rawKey = row.Find(group.field);
                const auto* available = row.Find(group.field + ".available");
                if (Missing(rawKey) || !Comparable(*rawKey)
                    || (available && (!std::get_if<bool>(available) || !std::get<bool>(*available))))
                    return fail("list group key is missing or invalid: " + group.field);
                Value key = *rawKey;
                if (!group.letterCase.empty())
                {
                    auto* text = std::get_if<std::string>(&key);
                    if (!text) return fail("list group case normalization requires String: " + group.field);
                    for (auto& character : *text)
                    {
                        if (group.letterCase == "upper" && character >= 'a' && character <= 'z') character -= 'a' - 'A';
                        else if (group.letterCase == "lower" && character >= 'A' && character <= 'Z') character += 'a' - 'A';
                    }
                }
                bool include = true;
                if (!group.include.empty())
                {
                    const auto* value = row.Find(group.include);
                    const auto* flag = value ? std::get_if<bool>(value) : nullptr;
                    const auto* integer = value ? std::get_if<std::int64_t>(value) : nullptr;
                    if (!flag && (!integer || (*integer != 0 && *integer != 1)))
                        return fail("list group inclusion requires Boolean or 0/1 Integer: " + group.include);
                    include = flag ? *flag : *integer != 0;
                }
                if (!group.normalized.empty() && !row.fields.emplace(group.normalized, key).second)
                    return fail("list group normalized key conflicts with an existing field: " + group.normalized);
                if (!row.fields.emplace(group.ordinal, include ? ordinals[key]++ : std::int64_t{-1}).second)
                    return fail("list group ordinal conflicts with an existing field: " + group.ordinal);
            }
        }
        if (!binding.parent.empty())
        {
            std::map<std::uint64_t, std::vector<std::size_t>> children;
            for (std::size_t index = 0; index < output.items.size(); ++index)
            {
                auto parent = Identity(output.items[index].Find(binding.parent));
                if (!identities.count(parent)) parent = 0;
                children[parent].push_back(index);
            }
            std::set<std::uint64_t> collapsed, visited;
            const Value* collapsedScope = nullptr;
            if (!binding.collapsedMatchSource.empty())
            {
                collapsedScope = data.Find(binding.collapsedMatchSource);
                const auto* available = data.Find(binding.collapsedMatchSource + ".available");
                if (Missing(collapsedScope) || !Comparable(*collapsedScope)
                    || (available && (!std::get_if<bool>(available) || !std::get<bool>(*available))))
                    return fail("collapsed scope source is missing or invalid: " + binding.collapsedMatchSource);
            }
            if (const auto* folded = data.FindList(binding.collapsed))
                for (const auto& row : folded->items)
                {
                    if (const auto* enabled = row.Find("enabled"); enabled && !presentation::gui::GuiDataValueToBool(*enabled)) continue;
                    if (collapsedScope)
                    {
                        const auto* scope = row.Find(binding.collapsedMatchField);
                        if (Missing(scope) || !Comparable(*scope))
                            return fail("collapsed row scope is missing or invalid: " + binding.collapsedMatchField);
                        if (*scope != *collapsedScope) continue;
                    }
                    collapsed.insert(row.id);
                }
            std::vector<presentation::gui::GuiListItem> tree;
            std::vector<std::tuple<std::size_t, std::int64_t, bool>> stack;
            for (auto index = children[0].rbegin(); index != children[0].rend(); ++index) stack.emplace_back(*index, 0, true);
            while (!stack.empty())
            {
                const auto [index, depth, visible] = stack.back(); stack.pop_back();
                const auto id = output.items[index].id;
                if (depth > 1024 || !visited.insert(id).second)
                    return fail("list tree cycle or depth budget exceeded");
                if (visible)
                {
                    auto row = output.items[index];
                    row.fields["depth"] = depth;
                    row.fields["collapsed"] = static_cast<std::int64_t>(collapsed.count(id));
                    tree.push_back(std::move(row));
                }
                const bool childrenVisible = visible && !collapsed.count(id);
                for (auto child = children[id].rbegin(); child != children[id].rend(); ++child)
                    stack.emplace_back(*child, depth + 1, childrenVisible);
            }
            if (visited.size() != output.items.size()) return fail("list tree has a cyclic component");
            output.items = std::move(tree);
        }
        if (matches)
        {
            if (matches->items.size() > 100000) return fail("list match exceeds row budget");
            std::int64_t count = 0;
            for (const auto& row : matches->items)
            {
                bool include = true;
                for (const auto& field : binding.requiredFlags)
                {
                    const auto* value = std::get_if<bool>(row.Find(field));
                    const auto* flag = row.Find(field + ".available");
                    if (!value || (flag && (!std::get_if<bool>(flag) || !std::get<bool>(*flag))))
                        return fail("list match requires an available Boolean field: " + field);
                    include = include && *value;
                }
                if (include) ++count;
            }
            data.Set(binding.matchCount, count);
            data.Set(binding.matchCount + ".available", true);
            if (!count) output.items.clear();
        }
        const auto* previous = data.FindList(binding.name);
        output.revision = previous ? previous->revision + (previous->items != output.items) : 1;
        data.SetList(binding.name, std::move(output)); data.Set(binding.name + ".available", true);
        data.Remove(binding.name + ".message");
    }
    message.clear(); return true;
}

}
