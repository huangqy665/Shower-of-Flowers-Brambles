#pragma once

#include <cstdint>
#include <string>

#include "algorithm_execution_budget.hpp"
#include "gui_command_router.hpp"
#include "gui_query_publisher.hpp"
#include "query_evaluator.hpp"
#include "standalone_session.hpp"

namespace dillen::tests {

inline bool CheckAssemblyDeclarationProjectionCases(host::StandaloneSession& session,
    const adapter::GuiCommandRouter& commands, std::string& message)
{
    using Value = kernel::MechanismValue;
    using Object = Value::Object;
    using List = Value::List;
    using Status = runtime::QueryEvaluationStatus;
    const auto fail = [&](const std::string& detail) { message = "declaration COW: " + detail; return false; };
    const auto& catalog = session.Catalog();
    const presentation_contract::PresentationAsset* source = nullptr;
    kernel::CompiledQueryBinding live;
    bool foundLive = false;
    for (const auto& asset : session.PresentationAssets())
    {
        if (asset.canonicalName == "dillen.assembly.diplomacy.declaration_snapshot") source = &asset;
        if (asset.canonicalName != "dillen.assembly.diplomacy.declaration_snapshot_result") continue;
        for (const auto& query : asset.queries)
            if (query.name == "diplomacy.declaration_snapshot.live")
            {
                if (!kernel::CompileQueryBinding(query.binding, catalog, live, message)) return false;
                foundLive = true;
            }
    }
    if (!source || !foundLive) return fail("missing frozen request or live asset");
    adapter::GuiQueryPublisher queries;
    if (!queries.Bind({*source}, catalog, message)) return false;

    auto& engine = session.Runtime();
    const auto opening = engine.AcquireQuerySnapshot();
    if (!opening) return fail("no published world");
    const auto countryType = kernel::StableEntityTypeId("dillen.country");
    const auto regionType = kernel::StableEntityTypeId("dillen.map.region");
    const auto country = [&](const char* tag) {
        const auto definition = kernel::StableEntityDefinitionId(countryType, std::string("dillen.country.") + tag);
        const auto& matches = opening->Entities().FindByDefinition(definition);
        return matches.size() == 1 ? matches.front() : kernel::EntityId{};
    };
    const auto actor = country("GER"), recipient = country("FRA"), observer = country("ENG");
    const auto& regions = opening->Entities().FindByType(regionType);
    if (!actor || !recipient || !observer || regions.size() < 3) return fail("missing fixture countries or regions");
    const auto recordType = kernel::StableComponentTypeId("dillen.diplomacy.war_record");
    const auto slot = catalog.ResolveComponentFieldSlot(recordType, 1, "declaration_frames");
    const auto* frames = slot ? opening->Components().FindField(actor, recordType, *slot) : nullptr;
    if (!frames || frames->Kind() != kernel::MechanismValueKind::Object) return fail("actor has no declaration_frames");
    const Value originalFrames = *frames;
    const auto unchanged = [&] {
        const auto* record = session.World().Components().Find(actor, recordType);
        return engine.AcquireQuerySnapshot() == opening && session.World().Revision() == opening->Revision()
            && session.World().Tick() == opening->Tick() && record && slot->value < record->values.size()
            && record->values[slot->value] == originalFrames;
    };

    const auto number = [](std::int64_t value) { return Value(value); };
    const auto ref = [](kernel::EntityTypeId type, kernel::EntityId id) {
        return Value(kernel::MechanismReference{kernel::MechanismReferenceKind::Entity, type.value, id.value});
    };
    const Value sender = ref(countryType, actor), peer = ref(countryType, recipient), third = ref(countryType, observer);
    const Value capital = ref(regionType, regions[0]);
    const Object terms{{"actor", number(0)}, {"recipient", number(1)}, {"acting_capital", number(0)},
        {"units", number(17)}, {"sequence", number(0)}, {"last_war_units", number(-1)},
        {"effective_neutrality_milli", number(0)}, {"war_ceiling_milli", number(0)}, {"name_order", number(1)},
        {"impact", number(0)}, {"actor_has_faction_group", Value(true)}};
    const List countries{Value(Object{{"country", sender}, {"tag", Value("GER")}}),
        Value(Object{{"country", peer}, {"tag", Value("FRA")}, {"felt_from_actor", number(7)},
            {"resistance", number(0)}, {"alignment_factor", number(1000)}}),
        Value(Object{{"country", third}, {"tag", Value("ENG")}})};
    const List provinces{Value(Object{{"region", capital}, {"span", number(29)},
            {"edges_in_source_order", Value(List{number(1), number(2)})}}),
        Value(Object{{"region", ref(regionType, regions[1])}, {"span", number(30)}, {"controller", number(1)},
            {"edges_in_source_order", Value(List{})}}),
        Value(Object{{"region", ref(regionType, regions[2])}, {"span", number(90)}, {"controller", number(1)},
            {"edges_in_source_order", Value(List{number(0)})}})};
    const Object inputs{{"declaration_terms", Value(terms)}, {"declaration_countries", Value(countries)},
        {"declaration_provinces", Value(provinces)}};

    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 50000;
    presentation::gui::GuiDeclarativeDataStore local;
    presentation::gui::GuiActionContext action;
    action.action = "diplomacy.declaration_snapshot.preview";
    action.phase = "click";
    const auto publish = [&](const Object& supplied) {
        queries.Publish(engine.Query(), catalog, {}, *local.Registry(), policy, supplied);
    };
    constexpr auto requestName = "diplomacy.declaration_snapshot.request";
    publish(inputs);
    const auto* request = queries.FindValue(requestName);
    if (!request)
    {
        const auto status = queries.Results().find(requestName);
        return fail(status == queries.Results().end() ? "request was not published" : "no request: " + status->second.message);
    }
    const auto projected = commands.Dispatch(action, {}, local, queries, &engine, policy);
    if (!unchanged()) return fail("preview changed the authoritative world");
    if (!projected.succeeded || !projected.preview || projected.preview == opening) return fail("preview: " + projected.message);
    const auto* projectedFrames = projected.preview->Components().FindField(actor, recordType, *slot);
    if (!projectedFrames || *projectedFrames == originalFrames) return fail("preview did not change the actor's declaration_frames");
    const Object liveInputs{{"request", *request}};
    runtime::AlgorithmExecutionBudget budget(policy);
    const auto result = runtime::EvaluateQueryBinding(live, *projected.preview, catalog,
        {kernel::QuerySubjectKind::World, 0}, budget, {}, &liveInputs);
    const Object impacts{{"FRA", Value(Object{{"observer", peer}, {"before_milli", number(7)}, {"delta_milli", number(32740)}})},
        {"ENG", Value(Object{{"observer", third}, {"before_milli", number(-1)}, {"delta_milli", number(0)}})}};
    const Value expected(Object{{"actor", sender}, {"recipient", peer}, {"acting_capital", capital},
        {"units", number(17)}, {"sequence", number(0)}, {"base_milli", number(33000)}, {"last_war_units", number(-1)},
        {"effective_neutrality_milli", number(0)}, {"war_ceiling_milli", number(0)}, {"name_order", number(1)},
        {"impacts", Value(impacts)}});
    if (!result || result.items.size() != 1 || result.items.front().value != expected)
        return fail("live frame differs (FRA +32740, ENG 0): " + result.message);

    for (const auto& missing : inputs)
    {
        auto incomplete = inputs;
        incomplete.erase(missing.first);
        publish(incomplete);
        const auto& absent = queries.Results().at(requestName);
        const auto rejected = commands.Dispatch(action, {}, local, queries, &engine, policy);
        if ((absent.status != Status::Missing && absent.status != Status::Empty) || !absent.items.empty()
            || queries.FindValue(requestName) || !rejected.handled || rejected.succeeded || rejected.preview
            || rejected.transaction || !unchanged())
            return fail("omitting " + missing.first + " did not leave the request, preview and world as expected: " + absent.message);
    }
    return true;
}

}
