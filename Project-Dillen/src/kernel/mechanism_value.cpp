#include "mechanism_value.hpp"

#include <set>
#include <utility>
#include <vector>

namespace dillen::kernel {

bool operator==(
    const MechanismReference& first,
    const MechanismReference& second
) noexcept
{
    return first.kind == second.kind
        && first.type == second.type
        && first.value == second.value;
}

bool operator!=(
    const MechanismReference& first,
    const MechanismReference& second
) noexcept
{
    return !(first == second);
}

MechanismValue::MechanismValue(bool value)
    : data(value)
{
}

MechanismValue::MechanismValue(std::int64_t value)
    : data(value)
{
}

MechanismValue::MechanismValue(double value)
    : data(value)
{
}

MechanismValue::MechanismValue(std::string value)
    : data(std::move(value))
{
}

MechanismValue::MechanismValue(const char* value)
    : data(std::string(value == nullptr ? "" : value))
{
}

MechanismValue::MechanismValue(MechanismReference value)
    : data(value)
{
}

MechanismValue::MechanismValue(List value)
    : data(std::move(value))
{
}

MechanismValue::MechanismValue(Object value)
    : data(std::move(value))
{
}

MechanismValueKind MechanismValue::Kind() const noexcept
{
    return static_cast<MechanismValueKind>(data.index());
}

bool MechanismValue::IsScalar() const noexcept
{
    return Kind() != MechanismValueKind::List
        && Kind() != MechanismValueKind::Object;
}

bool operator==(
    const MechanismValue& first,
    const MechanismValue& second
)
{
    // PersistentMap/List operator== delegates to MechanismValue equality;
    // comparing the variant directly recursively enters every nested value.
    using Pair = std::pair<const MechanismValue*, const MechanismValue*>;
    std::vector<Pair> pending{{&first, &second}};
    while (!pending.empty())
    {
        const auto [left, right] = pending.back();
        pending.pop_back();
        if (left->data.index() != right->data.index()) return false;
        if (const auto* list = std::get_if<MechanismValue::List>(&left->data))
        {
            const auto& other = std::get<MechanismValue::List>(right->data);
            if (list->size() != other.size()) return false;
            for (std::size_t index = list->size(); index-- > 0;)
                pending.emplace_back(&(*list)[index], &other[index]);
        }
        else if (const auto* object = std::get_if<MechanismValue::Object>(&left->data))
        {
            const auto& other = std::get<MechanismValue::Object>(right->data);
            if (object->size() != other.size()) return false;
            auto a = object->rbegin();
            auto b = other.rbegin();
            for (; a != object->rend(); ++a, ++b)
            {
                if (a->first != b->first) return false;
                pending.emplace_back(&a->second, &b->second);
            }
        }
        else if (left->data != right->data)
        {
            return false;
        }
    }
    return true;
}


bool operator!=(
    const MechanismValue& first,
    const MechanismValue& second
)
{
    return !(first == second);
}

bool PersistentBufferReach<MechanismValue>::Reaches(
    const MechanismValue& value,
    const void* buffer
)
{
    if (value.IsScalar()) return false;
    // Iterative, and each shared list buffer or map root is walked once:
    // versions share subtrees, so a naive walk could revisit them many times.
    std::vector<const MechanismValue*> pending{&value};
    std::set<const void*> visited;
    while (!pending.empty())
    {
        const MechanismValue* current = pending.back();
        pending.pop_back();
        if (const auto* list = std::get_if<MechanismValue::List>(&current->data))
        {
            const void* identity = list->StorageIdentity();
            if (identity == buffer) return true;
            if (identity == nullptr || !visited.insert(identity).second) continue;
            for (const auto& element : *list) pending.push_back(&element);
        }
        else if (const auto* object = std::get_if<MechanismValue::Object>(&current->data))
        {
            const void* identity = object->StorageIdentity();
            if (identity == nullptr || !visited.insert(identity).second) continue;
            for (const auto& member : *object) pending.push_back(&member.second);
        }
    }
    return false;
}

}
