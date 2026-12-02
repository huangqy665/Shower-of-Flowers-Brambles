#pragma once

#include <algorithm>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <variant>

#include "kernel_runtime.hpp"

namespace dillen::apps::sharing {

using Value = kernel::MechanismValue;
using Entity = kernel::EntityId;
using Catalog = kernel::FrozenRuntimeCatalog;
using Snapshot = runtime::WorldQuerySnapshot;

inline const Value* Field(const Catalog& catalog, const Snapshot& snapshot, Entity owner,
    const char* component, const char* name)
{
    const auto type = kernel::StableComponentTypeId(component);
    const auto slot = catalog.ResolveComponentFieldSlot(type, 1, name);
    return slot ? snapshot.Components().FindField(owner, type, *slot) : nullptr;
}

inline const Value* Member(const Value* value, const std::string& key)
{
    const auto* object = value ? std::get_if<Value::Object>(&value->data) : nullptr;
    if (!object) return nullptr;
    const auto found = object->find(key);
    return found == object->end() ? nullptr : &found->second;
}

inline Entity Country(const Value* value)
{
    const auto* ref = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
    return ref && ref->kind == kernel::MechanismReferenceKind::Entity
        && ref->type == kernel::StableEntityTypeId("dillen.country").value ? Entity{ref->value} : Entity{};
}

inline const Value* Register(const Catalog& catalog, const Snapshot& world, Entity country)
{
    return Field(catalog, world, country, "dillen.country.political_leadership", "sharing");
}

inline std::optional<double> Own(const Catalog& catalog, const Snapshot& world, Entity country,
    const std::string& category)
{
    const auto* knowledge = Field(catalog, world, country, "dillen.country.projects", "knowledge");
    if (!knowledge || !std::holds_alternative<Value::Object>(knowledge->data))
        throw std::runtime_error("Missing country knowledge object");
    const auto* value = Member(knowledge, category);
    if (!value) return std::nullopt;
    if (const auto* amount = std::get_if<double>(&value->data); amount && std::isfinite(*amount)) return *amount;
    throw std::runtime_error("Invalid country knowledge: " + category);
}

inline std::optional<double> Read(const Catalog& catalog, const Snapshot& world, Entity receiver,
    const std::string& category)
{
    const auto own = Own(catalog, world, receiver, category);
    const auto* item = Member(Member(Register(catalog, world, receiver), "providers"), category);
    if (!item) return own;
    const auto provider = Country(Member(item, "sender"));
    if (!provider || provider == receiver) throw std::runtime_error("Invalid technology sharing provider: " + category);
    return std::max(own.value_or(0.0), Own(catalog, world, provider, category).value_or(0.0));
}

inline const Value* DefinitionField(const Catalog& catalog, const char* type, const char* definition,
    const char* name)
{
    const auto id = kernel::StableStaticDefinitionId(kernel::StableStaticDefinitionTypeId(type), definition);
    const auto slot = catalog.ResolveStaticDefinitionFieldSlot(id, name);
    return slot ? catalog.FindStaticDefinitionValue(id, *slot) : nullptr;
}

}
