#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "kernel_runtime.hpp"

namespace dillen::apps {

class DiplomacyTreatyActions
{
public:
    struct Signing
    {
        kernel::EntityId first, second;
        kernel::MechanismReference source;
        std::int64_t startUnits;

        bool operator==(const Signing& other) const
        {
            return first == other.first && second == other.second
                && source == other.source && startUnits == other.startUnits;
        }

        bool operator!=(const Signing& other) const { return !(*this == other); }
    };

    struct Goal
    {
        kernel::EntityId actor, receiver;
        kernel::MechanismReference definition;
        std::string key;
    };

    struct CallTarget
    {
        kernel::EntityId war, target;
    };

    static std::vector<CallTarget> CallCandidates(const runtime::WorldQuerySnapshot& world,
        kernel::EntityId actor)
    {
        std::vector<CallTarget> result;
        if (!actor) return result;
        const auto attacker = kernel::StableRelationTypeId("dillen.war.attacker");
        const auto defender = kernel::StableRelationTypeId("dillen.war.defender");
        const auto& relations = world.Relations();
        const auto collect = [&](kernel::RelationTypeId side, kernel::RelationTypeId opposite) {
            for (const auto membership : relations.Incoming(side, actor))
            {
                const auto* link = relations.Find(membership);
                if (!link) continue;
                for (const auto opponent : relations.Outgoing(opposite, link->source))
                {
                    const auto* enemy = relations.Find(opponent);
                    if (enemy && enemy->target != actor) result.push_back({link->source, enemy->target});
                }
            }
        };
        collect(attacker, defender);
        collect(defender, attacker);
        return result;
    }

    static std::optional<Signing> FreezeNap(const kernel::FrozenRuntimeCatalog& catalog,
        const runtime::WorldQuerySnapshot& world, kernel::EntityId actor, kernel::EntityId recipient)
    {
        const auto nap = kernel::StableRelationTypeId("dillen.diplomacy.non_aggression");
        if (!actor || !recipient || actor == recipient || !Linked(world, nap, actor, recipient)
            || !Linked(world, nap, recipient, actor)) return std::nullopt;
        const auto identity = kernel::StableComponentTypeId("dillen.country.identity");
        const auto book = kernel::StableComponentTypeId("dillen.diplomacy.nap_book");
        const auto tagSlot = catalog.ResolveComponentFieldSlot(identity, 1, "source_tag");
        const auto bookSlot = catalog.ResolveComponentFieldSlot(book, 1, "terms");
        if (!tagSlot || !bookSlot) return std::nullopt;
        const auto record = [&](kernel::EntityId first, kernel::EntityId second) -> const kernel::MechanismValue* {
            const auto* tagField = world.Components().FindField(second, identity, *tagSlot);
            const auto* bookField = world.Components().FindField(first, book, *bookSlot);
            const auto* tag = tagField ? std::get_if<std::string>(&tagField->data) : nullptr;
            const auto* terms = bookField ? std::get_if<Object>(&bookField->data) : nullptr;
            if (!tag || !terms) return nullptr;
            const auto found = terms->find(*tag);
            return found == terms->end() ? nullptr : &found->second;
        };
        const auto* forward = record(actor, recipient);
        const auto* reverse = record(recipient, actor);
        if ((!forward) == (!reverse)) return std::nullopt;
        const auto* term = std::get_if<Object>(&(forward ? forward : reverse)->data);
        if (!term) return std::nullopt;
        const auto first = forward ? actor : recipient;
        const auto second = forward ? recipient : actor;
        const auto country = kernel::StableEntityTypeId("dillen.country").value;
        const auto matches = [&](const char* key, kernel::EntityId id) {
            const auto* party = Member<kernel::MechanismReference>(*term, key);
            return party && party->kind == kernel::MechanismReferenceKind::Entity
                && party->type == country && party->value == id.value;
        };
        const auto* source = Member<kernel::MechanismReference>(*term, "source");
        const auto* start = Member<std::int64_t>(*term, "start_units");
        if (!matches("first", first) || !matches("second", second) || !start || *start < 0
            || !source || !source->value) return std::nullopt;
        const bool history = source->kind == kernel::MechanismReferenceKind::StaticDefinition
            && source->type == kernel::StableStaticDefinitionTypeId("dillen.diplomacy.history_interval").value;
        const bool proposal = source->kind == kernel::MechanismReferenceKind::Entity
            && source->type == kernel::StableEntityTypeId("dillen.diplomacy.offer").value;
        if (!history && !proposal) return std::nullopt;
        return Signing{first, second, *source, *start};
    }

    static kernel::EntityId OpposingWar(const runtime::WorldQuerySnapshot& world,
        kernel::EntityId actor, kernel::EntityId recipient)
    {
        if (!actor || !recipient || actor == recipient) return {};
        const auto attacker = kernel::StableRelationTypeId("dillen.war.attacker");
        const auto defender = kernel::StableRelationTypeId("dillen.war.defender");
        kernel::EntityId result;
        for (const auto war : world.Entities().FindByType(kernel::StableEntityTypeId("dillen.war")))
        {
            const bool actorAttacks = Linked(world, attacker, war, actor);
            const bool actorDefends = Linked(world, defender, war, actor);
            const bool peerAttacks = Linked(world, attacker, war, recipient);
            const bool peerDefends = Linked(world, defender, war, recipient);
            if (!(actorAttacks && peerDefends) && !(actorDefends && peerAttacks)) continue;
            if (result || actorAttacks == actorDefends || peerAttacks == peerDefends) return {};
            result = war;
        }
        return result;
    }

    static std::optional<std::vector<Goal>> AddedGoals(const kernel::FrozenRuntimeCatalog& catalog,
        const runtime::WorldQuerySnapshot& world, kernel::EntityId war)
    {
        const auto state = kernel::StableComponentTypeId("dillen.war.state");
        const auto slot = catalog.ResolveComponentFieldSlot(state, 1, "values");
        const auto* field = slot ? world.Components().FindField(war, state, *slot) : nullptr;
        const auto* values = field ? std::get_if<Object>(&field->data) : nullptr;
        if (!values) return std::nullopt;
        std::vector<Goal> result;
        const auto found = values->find("added_goals");
        if (found == values->end()) return result;
        const auto* list = std::get_if<kernel::MechanismValue::List>(&found->second.data);
        if (!list) return std::nullopt;
        const auto country = kernel::StableEntityTypeId("dillen.country").value;
        const auto cb = kernel::StableStaticDefinitionTypeId("dillen.cb_type.definition").value;
        const auto attacker = kernel::StableRelationTypeId("dillen.war.attacker");
        const auto defender = kernel::StableRelationTypeId("dillen.war.defender");
        for (const auto& item : *list)
        {
            const auto* entry = std::get_if<Object>(&item.data);
            if (!entry) return std::nullopt;
            const auto* actor = Member<kernel::MechanismReference>(*entry, "actor");
            const auto* receiver = Member<kernel::MechanismReference>(*entry, "receiver");
            const auto* definition = Member<kernel::MechanismReference>(*entry, "definition");
            const auto* key = Member<std::string>(*entry, "casus_belli");
            if (!actor || !receiver || !definition || !key || key->empty()
                || actor->kind != kernel::MechanismReferenceKind::Entity || actor->type != country
                || receiver->kind != kernel::MechanismReferenceKind::Entity || receiver->type != country
                || definition->kind != kernel::MechanismReferenceKind::StaticDefinition || definition->type != cb)
                return std::nullopt;
            const kernel::EntityId from{actor->value}, to{receiver->value};
            if ((Linked(world, attacker, war, from) && Linked(world, defender, war, to))
                || (Linked(world, defender, war, from) && Linked(world, attacker, war, to)))
                result.push_back({from, to, *definition, *key});
        }
        return result;
    }

private:
    using Object = kernel::MechanismValue::Object;

    template <class Value>
    static const Value* Member(const Object& object, const char* key)
    {
        const auto found = object.find(key);
        return found == object.end() ? nullptr : std::get_if<Value>(&found->second.data);
    }

    static bool Linked(const runtime::WorldQuerySnapshot& world, kernel::RelationTypeId type,
        kernel::EntityId source, kernel::EntityId target)
    {
        const auto& relations = world.Relations();
        for (const auto id : relations.Outgoing(type, source))
            if (const auto* edge = relations.Find(id); edge && edge->target == target) return true;
        return false;
    }
};

}
