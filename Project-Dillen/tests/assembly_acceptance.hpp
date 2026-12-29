#pragma once

#include <chrono>
#include <charconv>
#include <fstream>
#include <set>
#include "declared_session.hpp"
#include "gui_query_publisher.hpp"
#include "gui_command_router.hpp"
#include "gui_text_publisher.hpp"
#include "gui_list_publisher.hpp"
#include "gui_resource_publisher.hpp"
#include "gui_console_binding.hpp"
#include "gui_condition_binding.hpp"
#include "gui_binary_table.hpp"
#include "gui_asset_catalog.hpp"
#include "localisation_csv.hpp"
#include "runtime_persistence.hpp"
#include "assembly_declaration_projection_cases.hpp"
#include "assembly_combat_acceptance.hpp"
#include "assembly_diplomacy_acceptance.hpp"
#include "assembly_rebel_succession.hpp"
#include "assembly_resistance_intel_cases.hpp"
#include "assembly_province_intel_cases.hpp"
#include "assembly_intel_view_cases.hpp"
#include "assembly_battle_view_cases.hpp"
#include "assembly_patrol_cases.hpp"
#include "assembly_airborne_commitment_cases.hpp"
#include "assembly_paradrop_plan_cases.hpp"
#include "assembly_plan_armies_cases.hpp"
#include "assembly_plan_power_cases.hpp"
#include "assembly_ai_sealift_gather_cases.hpp"
#include "assembly_ai_theatre_balance_cases.hpp"
#include "assembly_ai_sealift_board_cases.hpp"
#include "assembly_plan_frontier_cases.hpp"
#include "assembly_plan_aircraft_cases.hpp"
#include "assembly_ai_commander_pass_cases.hpp"
#include "assembly_ai_plan_stance_cases.hpp"
#include "assembly_scripted_war_cases.hpp"
#include "assembly_annex_cleanup_cases.hpp"
#include "assembly_exile_cases.hpp"
#include "assembly_division_template_cases.hpp"
#include "assembly_map_plan_cases.hpp"
#include "assembly_map_plan_icon_cases.hpp"
#include "assembly_theatre_front_cases.hpp"
#include "assembly_military_operations_cases.hpp"
#include "assembly_victory_cases.hpp"
#include "assembly_service_movement_acceptance.hpp"
#include "assembly_raid_cases.hpp"
#include "assembly_leader_growth_cases.hpp"
#include "assembly_repayment_cases.hpp"
#include "assembly_scoring_cases.hpp"
#include "assembly_faction_cases.hpp"
#include "assembly_air_conditions_cases.hpp"
#include "assembly_automation_cases.hpp"
#include "assembly_delegated_cases.hpp"
#include "assembly_delegated_services_cases.hpp"
#include "assembly_minister_identity_cases.hpp"
#include "assembly_economic_ai_cases.hpp"
#include "assembly_auto_resources_cases.hpp"
#include "assembly_convoy_income_cases.hpp"
#include "assembly_income_cases.hpp"
#include "assembly_model_cases.hpp"
#include "assembly_order_payment_cases.hpp"
#include "assembly_trade_channel_cases.hpp"
#include "assembly_air_supply_cases.hpp"
#include "assembly_air_return_cases.hpp"
#include "assembly_start_technology_cases.hpp"
#include "assembly_ai_event_cases.hpp"
#include "assembly_conquest_cases.hpp"
#include "assembly_theatre_rebuild_cases.hpp"
#include "assembly_lobby_victory_cases.hpp"
#include "assembly_interaction_assertions.hpp"
#include "assembly_event_options_cases.hpp"
#include "assembly_projection_assertions.hpp"

namespace dillen::tests {

inline int CheckOpeningInitializer(std::string_view prepareCount, std::string_view worldCount, const char* lastProgram)
{
    const auto parseCount = [](std::string_view text, std::size_t& count) {
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), count);
        return error == std::errc{} && end == text.data() + text.size() && count >= 1 && count <= 256;
    };
    host::StandaloneSessionConfig config;
    host::StandaloneSessionReport report;
    host::StandaloneStartOptions options;
    authoring::SessionDeclaration declaration;
    if (!host::LoadSessionDeclaration("Dillen-Game/assembly/game.dsession", declaration, config, report)) return 1;
    if (!parseCount(prepareCount, config.workerThreads) || !parseCount(worldCount, options.workerThreads)) return 2;
    const auto prepared = host::StandaloneSession::Prepare(config, report);
    if (!prepared) { std::cerr << report.message << '\n'; return 1; }
    options.nativeStateDate = parser::NativeStateDate{1933, 1, 1};
    options.worldClock = config.worldClock;
    if (options.worldClock) options.worldClock->initialDate = {1933, 1, 1, 0};
    options.eventRetention = config.eventRetention;
    options.pauseAfterInitialProgram = lastProgram;
    options.progress = [](const std::string& phase) { std::cout << phase << std::endl; };
    host::StandaloneSession session;
    if (!session.StartPrepared(prepared, options, report)) { std::cerr << report.message << '\n'; return 1; }
    return 0;
}

inline bool CheckAssemblyBuildingDelivery(host::StandaloneSession& session, kernel::EntityId country,
    kernel::EntityId site, std::uint64_t worldId, const kernel::AlgorithmExecutionPolicy& policy)
{
    using Value = kernel::MechanismValue;
    auto& engine = session.Runtime();
    const auto projects = kernel::StableComponentTypeId("dillen.country.projects");
    const auto buildings = kernel::StableComponentTypeId("dillen.map.buildings");
    const auto queueSlot = session.Catalog().ResolveComponentFieldSlot(projects, 1, "production");
    const auto completedSlot = session.Catalog().ResolveComponentFieldSlot(projects, 1, "completed");
    const auto levelsSlot = session.Catalog().ResolveComponentFieldSlot(buildings, 1, "levels");
    if (!queueSlot || !completedSlot || !levelsSlot) return false;
    const auto industry = [&] {
        const auto* levels = engine.Query().Components().FindField(site, buildings, *levelsSlot);
        const auto* fields = levels ? std::get_if<Value::Object>(&levels->data) : nullptr;
        if (!fields) return std::int64_t{-1};
        return fields->count("industry") ? std::get<std::int64_t>(fields->at("industry").data) : std::int64_t{0};
    };
    const auto send = [&](const char* command, Value::Object request, std::uint64_t tick) {
        runtime::SemanticEffectArguments arguments;
        arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            kernel::StableEntityTypeId("dillen.country").value, country.value, {}};
        arguments.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
            kernel::StableEntityTypeId("dillen.world.state").value, worldId}});
        arguments.inputs = {{"request", Value(std::move(request))}};
        return engine.ApplyContextProgram(kernel::StableContextProgramId(command), std::nullopt, arguments, tick, policy);
    };
    const auto initial = industry();
    if (initial != 0 || !send("dillen.assembly.production::order_building", {{"key", Value("industry")}}, 0)) return false;
    const auto* queue = engine.Query().Components().FindField(country, projects, *queueSlot);
    if (!queue) return false;
    auto lines = std::get<Value::List>(queue->data);
    if (lines.size() != 1) return false;
    auto& line = std::get<Value::Object>(lines[0].data);
    const auto duration = std::get<std::int64_t>(line.at("duration").data);
    if (duration <= 0) return false;
    line["progress"] = Value(static_cast<double>(duration) - 0.001);
    kernel::WorldTransaction nearCompletion;
    nearCompletion.commands.push_back(kernel::WorldCommand::SetComponentField(country, projects, *queueSlot, Value(std::move(lines))));
    if (!engine.ApplyImmediate(nearCompletion, 0)) return false;
    const auto finishDay = [&](std::uint64_t day) {
        for (std::uint64_t hour = 1; hour <= 24; ++hour)
            if (!engine.RunTick((day - 1) * 24 + hour)) return false;
        const auto daily = kernel::StableAlgorithmId("dillen.world.daily_update");
        for (const auto& invocation : engine.LastTickAlgorithms().invocations)
        {
            if (invocation.algorithm != daily) continue;
            const auto* source = session.Catalog().SourceProvenance().FindDocument(invocation.sourceSpan.begin.source);
            std::cout << "ASSEMBLY_DAY day=" << day << " tick=" << engine.Query().Tick()
                      << " instructions=" << invocation.budget.instructionsConsumed
                      << " elapsed_us=" << invocation.budget.elapsedMicroseconds
                      << " fault=" << static_cast<int>(invocation.faultCode)
                      << " source=" << (source ? source->canonicalPath : std::to_string(invocation.sourceSpan.begin.source))
                      << " line=" << invocation.sourceSpan.begin.line << ' ' << invocation.message << std::endl;
            if (!invocation) return false;
            const auto* instance = engine.Query().Mechanisms().Find(invocation.target);
            if (!instance || instance->algorithmFault.isolated) return false;
            const auto days = session.Catalog().ResolveFieldSlot(instance->type, instance->schemaVersion, "days");
            return days && days->value < instance->values.size()
                && std::get<std::int64_t>(instance->values[days->value].data) == static_cast<std::int64_t>(day);
        }
        return false;
    };
    if (!finishDay(1)) return false;
    const auto* completed = engine.Query().Components().FindField(country, projects, *completedSlot);
    if (!completed || industry() != initial) return false;
    const auto& deliveries = std::get<Value::List>(completed->data);
    if (deliveries.size() != 1) return false;
    const auto project = std::get<Value::Object>(deliveries[0].data).at("id");
    const auto deploy = [&](std::int64_t destination) {
        return send("dillen.assembly.production::deploy", {{"project", project}, {"province", Value(destination)}}, 24);
    };
    const auto before = engine.Query().Revision();
    if (deploy(2613) || engine.Query().Revision() != before || industry() != initial) return false;
    if (!deploy(3715) || industry() != initial + 1) return false;
    const auto installed = engine.Query().Revision();
    if (deploy(3715) || engine.Query().Revision() != installed || industry() != initial + 1) return false;
    std::cout << "ASSEMBLY_BUILDING near_completion=0.001 tick=24 invalid=unchanged installed=1 duplicate=unchanged" << std::endl;
    return finishDay(2) && industry() == initial + 1;
}

enum class AssemblyCheck
{
    Full, Bindings, Countries, MilitaryOperations, Exile, ExileDelivery, Settlement, Victory, Raid, Interfaces,
    Models, Expedition, Income, Payment, TradeChannel, AirSupply, AirReturn, ProvinceIntel, AutoResources, Patrol,
    PlanPowers, Delegated, Services, FundedOperations
};

inline int CheckAssemblySession(AssemblyCheck mode = AssemblyCheck::Full)
{
    const bool bindOnly = mode == AssemblyCheck::Bindings;
    const bool countriesOnly = mode == AssemblyCheck::Countries;
    const auto started = std::chrono::steady_clock::now();
    const auto elapsed = [&]() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    };
    authoring::SessionDeclaration declaration;
    host::StandaloneSessionConfig config;
    host::StandaloneSessionReport report;
    const auto failed = [&]() {
        std::cerr << "ASSEMBLY_FAILED " << report.message << '\n';
        for (const auto& issue : report.diagnostics) std::cerr << issue << '\n';
        for (const auto& issue : report.worldIssues) std::cerr << issue.subject << ": " << issue.message << '\n';
        return 20;
    };
    if (!host::LoadSessionDeclaration("Dillen-Game/assembly/game.dsession", declaration, config, report)) return failed();
    const bool directDelivery = mode == AssemblyCheck::ExileDelivery;
    if (directDelivery) assembly_exile_pool::ConfigureDelivery(config);
    config.progress = [&](const std::string& phase) { std::cout << "ASSEMBLY_PHASE " << phase << " seconds=" << elapsed() << std::endl; };
    const auto prepared = host::StandaloneSession::Prepare(config, report);
    if (!prepared) return failed();
    host::StandaloneSession session;
    host::StandaloneStartOptions options;
    const bool verifyExile = mode == AssemblyCheck::Exile || directDelivery;
    const bool expedition = mode == AssemblyCheck::Expedition;
    const auto openingDate = verifyExile ? parser::NativeStateDate{1946, 5, 1}
        : mode == AssemblyCheck::AirReturn ? parser::NativeStateDate{1944, 6, 22}
        : expedition || mode == AssemblyCheck::AirSupply ? parser::NativeStateDate{1941, 12, 7}
        : parser::NativeStateDate{1936, 1, 1};
    options.nativeStateDate = openingDate;
    options.worldClock = config.worldClock;
    if (options.worldClock)
    {
        options.worldClock->initialDate = {openingDate.year, openingDate.month, openingDate.day, 0};
    }
    options.eventRetention = runtime::WorldEventRetention::DispatchOnly;
    options.workerThreads = config.workerThreads;
    options.progress = config.progress;
    options.pauseAfterInitialProgram = "dillen.supply.initialization::network";
    if (!session.StartPrepared(prepared, options, report)) return failed();
    std::string message;
    adapter::GuiQueryPublisher allQueries;
    adapter::GuiCommandRouter commands;
    adapter::GuiTextPublisher text;
    adapter::GuiListPublisher lists;
    adapter::GuiResourcePublisher resources;
    adapter::GuiConsoleBinding console;
    adapter::GuiBinaryTable binaryTables;
    std::vector<adapter::GuiConditionBinding> conditions;
    std::size_t bindingFailures = 0;
    for (const auto& asset : session.PresentationAssets())
    {
        if (asset.kind != "gui_condition_groups") continue;
        adapter::GuiConditionBinding condition;
        if (!condition.Bind(asset, [](const std::string& path, std::string& bytes, std::string& error) {
            std::ifstream source(path, std::ios::binary);
            if (!source) { error = "missing declared condition source: " + path; return false; }
            bytes.assign(std::istreambuf_iterator<char>(source), std::istreambuf_iterator<char>());
            return !source.bad();
        }, message)) { std::cerr << message << '\n'; return 21; }
        conditions.push_back(std::move(condition));
    }
    const auto checkedBinding = [&](const char* kind, bool succeeded) {
        if (succeeded) return;
        ++bindingFailures;
        std::cerr << "ASSEMBLY_BIND_FAILED " << kind << ' ' << message << '\n';
    };
    checkedBinding("queries", allQueries.Bind(session.PresentationAssets(), session.Catalog(), message));
    checkedBinding("actions", commands.Bind(session.PresentationAssets(), session.Catalog(), message));
    checkedBinding("text", text.Bind(session.PresentationAssets(), message));
    checkedBinding("lists", lists.Bind(session.PresentationAssets(), message));
    checkedBinding("resources", resources.Bind(session.PresentationAssets(), message));
    checkedBinding("console", console.Bind(session.PresentationAssets(), message));
    presentation::GuiAssetCatalog guiAssets;
    checkedBinding("gui_sources", guiAssets.Load(session.PresentationAssets(), message)
        == presentation::GuiAssetCatalogStatus::Ok);
    presentation::LocalisationCsvCatalog localisation;
    checkedBinding("localisation", localisation.LoadDeclared(session.PresentationAssets(), "Dillen-Game", message));
    const auto lookup = [&](std::string_view key) -> std::optional<std::string> {
        const auto* entry = localisation.Find(key);
        if (!entry || !entry->valid) return {};
        return presentation::ExpandLocalisationNewlines(entry->text);
    };
    const adapter::NativeInteractionBinding::Localize localize = [&](std::string_view key) {
        return lookup(key).value_or(std::string(key));
    };
    for (const auto* key : {"EVTNAME1001", "EVTDESC1001", "introduction_chi_title", "introduction_chi_desc",
                            "FE_SELECT_NATION", "FE_HEAD_OF_STATE", "MICRO_ERROR_TITLE"})
    {
        const auto* entry = localisation.Find(key);
        if (entry && entry->valid && entry->line && !entry->file.empty() && !entry->text.empty() && localize(key) != key) continue;
        message = std::string("missing sourced interaction text: ") + key;
        checkedBinding("localisation", false);
    }
    {
        auto local = guiAssets.CreateDataStore();
        auto& menu = *local.Registry();
        menu.Set("app.start_page", true);
        const std::string diagnostic = "internal-probe-diagnostic";
        for (const auto* source : {"start.status", "start.country_status", "desktop.status"})
            menu.Set(source, diagnostic);
        text.Publish(menu, lookup);
        auto context = menu.MakeLayoutContext();
        context.localizeStaticText = true;
        context.localizationResolver = [&](std::string_view key) { return lookup(key).value_or(""); };
        const auto lobby = guiAssets.Interpreter().BuildTextCommands("lobby", context);
        const auto dialog = guiAssets.Interpreter().BuildTextCommands("DefaultInfoDialog", context);
        const auto caption = [](const auto& commands, const std::string& widget) {
            for (const auto& item : commands)
                if (item.definition && item.definition->name == widget) return item.text;
            return std::string{};
        };
        const bool sourced = caption(lobby, "select_label") == lookup("FE_SELECT_NATION").value_or("")
            && caption(lobby, "head_of_state_label") == lookup("FE_HEAD_OF_STATE").value_or("")
            && caption(lobby, "selected_fog").empty() && caption(lobby, "head_of_state").empty()
            && caption(dialog, "Title") == lookup("MICRO_ERROR_TITLE").value_or("")
            && caption(dialog, "Description").empty();
        if (!sourced) message = "lobby labels or public error dialog did not preserve their native localisation sources";
        checkedBinding("lobby_captions", sourced);
    }
    std::map<std::string, adapter::NativeInteractionBinding> interactions;
    for (const auto& asset : session.PresentationAssets())
    {
        if (asset.kind != "gui_interaction_binding") continue;
        auto [binding, inserted] = interactions.try_emplace(asset.canonicalName);
        if (!inserted) message = "duplicate interaction binding";
        checkedBinding(asset.canonicalName.c_str(), inserted && binding->second.Bind(asset, session.NativeSources(), session.Catalog(), message));
    }
    for (const auto* name : {assembly_interaction::Events, assembly_interaction::Decisions})
        if (!interactions.count(name)) { message = "missing interaction binding"; checkedBinding(name, false); }
    for (auto& [name, binding] : interactions)
        checkedBinding(name.c_str(), binding.LinkLayout(interactions, message));
    checkedBinding("binary", binaryTables.Bind(session.PresentationAssets(),
        [](const std::string& path, std::size_t limit, std::string& bytes, std::string& error) {
            std::ifstream source(path, std::ios::binary | std::ios::ate);
            if (!source || source.tellg() < 0 || static_cast<std::uint64_t>(source.tellg()) > limit)
            { error = "bounded source unavailable: " + path; return false; }
            bytes.resize(static_cast<std::size_t>(source.tellg()));
            source.seekg(0);
            source.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
            return static_cast<bool>(source);
        }, message));
    if (!bindingFailures) checkedBinding("projection_contracts", CheckAssemblyProjectionContracts(session, message));
    if (!bindingFailures) checkedBinding("declaration_preview", CheckAssemblyDeclarationProjectionCases(session, commands, message));
    if (bindingFailures) return 21;
    std::cout << "ASSEMBLY_PROJECTIONS declaration_words=passed embargo=passed licence=passed"
        << " map_fade=passed diplomacy_lists=passed declaration_preview=isolated" << std::endl;
    std::vector<presentation_contract::PresentationAsset> basicAssets;
    std::vector<presentation_contract::PresentationAsset> provinceAssets;
    std::vector<presentation_contract::PresentationAsset> designerAssets;
    std::vector<presentation_contract::PresentationAsset> leaderAssets;
    const auto selectQueries = [](const auto& asset, const auto& wanted, auto& output) {
        if (std::none_of(asset.queries.begin(), asset.queries.end(), wanted)) return;
        auto subset = asset;
        std::set<std::string> names, inputs, roles;
        subset.queries.erase(std::remove_if(subset.queries.begin(), subset.queries.end(),
            [&](const auto& query) { return !wanted(query); }), subset.queries.end());
        for (const auto& query : subset.queries)
        {
            names.insert(query.name);
            for (const auto& input : query.binding.inputs) inputs.insert(input.name);
            for (const auto& role : query.binding.roles) roles.insert(role.schema.name);
        }
        subset.content.erase(std::remove_if(subset.content.begin(), subset.content.end(), [&](const auto& node) {
            std::string name;
            for (const auto& property : node.children)
            {
                if (property.key == "query") return !names.count(property.value);
                if (property.key == "name") name = property.value;
            }
            return (node.key == "input" && !inputs.count(name)) || (node.key == "role" && !roles.count(name));
        }), subset.content.end());
        output.push_back(std::move(subset));
    };
    const auto designerQuery = [](const auto& query) {
        return query.name == "division.maximum" || query.name == "division.catalog"
            || query.name.rfind("division.catalog.", 0) == 0;
    };
    const std::set<std::string> domainAssets{
        "dillen.assembly.production.queries", "dillen.assembly.production.controls",
        "dillen.assembly.research.queries", "dillen.assembly.research.leadership",
        "dillen.assembly.government.home_values", "dillen.assembly.government.country_values",
        "dillen.assembly.government.mobilization",
        "dillen.assembly.government.parties",
        "dillen.assembly.statistics.force_identity", "dillen.assembly.diplomacy.victory"};
    for (const auto& asset : session.PresentationAssets())
    {
        if (asset.canonicalName.rfind("dillen.assembly.province.", 0) == 0)
        {
            provinceAssets.push_back(asset);
            if (asset.kind == "gui_query_binding") basicAssets.push_back(asset);
        }
        if (asset.canonicalName == "dillen.assembly.session.queries"
            || asset.canonicalName == "dillen.assembly.government.cabinet"
            || asset.canonicalName == "dillen.assembly.government.cabinet_views"
            || asset.canonicalName == "dillen.assembly.government.sovereignty"
            || asset.canonicalName == "dillen.assembly.session.clock"
            || asset.canonicalName == "dillen.assembly.session.selection"
            || asset.canonicalName == "dillen.assembly.session.playback"
            || asset.canonicalName == "dillen.assembly.session.subjects"
            || asset.canonicalName == "dillen.assembly.session.display"
            || asset.canonicalName == "dillen.assembly.map.settings"
            || asset.canonicalName == "dillen.assembly.topbar.calculations"
            || asset.canonicalName == "dillen.presentation.player.values"
            || asset.canonicalName == "dillen.presentation.player.economy_details"
            || asset.canonicalName == "dillen.presentation.player_topbar.flag"
            || asset.canonicalName == "dillen.presentation.player_province.values")
            basicAssets.push_back(asset);
        if (asset.kind == "gui_query_binding") selectQueries(asset, designerQuery, designerAssets);
        if (asset.canonicalName == "dillen.assembly.government.modifier_rows")
            selectQueries(asset, [](const auto& query) {
                return query.name == "gov.minister_modifier_fields" || query.name == "gov.cabinet_modifier_rows"
                    || query.name == "gov.candidate_modifier_rows";
            }, basicAssets);
        if (asset.canonicalName == "dillen.assembly.government.list_views")
        {
            auto ministerLists = asset;
            ministerLists.content.erase(std::remove_if(ministerLists.content.begin(), ministerLists.content.end(),
                [](const auto& node) {
                    return std::none_of(node.children.begin(), node.children.end(), [](const auto& property) {
                        return property.key == "name" && property.value.rfind("gov.ministers.", 0) == 0;
                    });
                }), ministerLists.content.end());
            provinceAssets.push_back(std::move(ministerLists));
        }
        if (asset.canonicalName == "dillen.assembly.military.leaders") leaderAssets.push_back(asset);
        if (asset.canonicalName == "dillen.assembly.diplomacy.outliner_units")
            selectQueries(asset, [](const auto& query) {
                return query.name == "outliner.units" || query.name == "outliner.unit_rows";
            }, basicAssets);
        if (domainAssets.count(asset.canonicalName)) selectQueries(asset, [&](const auto& query) {
            return !designerQuery(query) && query.binding.inputs.empty() && query.binding.roles.empty();
        }, basicAssets);
    }
    adapter::GuiQueryPublisher readings;
    adapter::GuiQueryPublisher designer;
    adapter::GuiQueryPublisher leaders;
    adapter::GuiListPublisher provinceLists;
    if (!provinceLists.Bind(provinceAssets, message)) return 22;
    if (!readings.Bind(basicAssets, session.Catalog(), message) || !designer.Bind(designerAssets, session.Catalog(), message)
        || leaderAssets.empty() || !leaders.Bind(leaderAssets, session.Catalog(), message))
    { std::cerr << message << '\n'; return 22; }
    std::cout << "ASSEMBLY_BIND_OK assets=" << session.PresentationAssets().size()
        << " localisation_files=" << localisation.FileCount() << " interaction_bindings=" << interactions.size() << " eager_semantic_documents="
        << session.BoundNativeInteractions().size() << std::endl;
    if (bindOnly) return 0;
    if (!session.FinishInitialization(report)) return failed();
    std::cout << "ASSEMBLY_INITIALIZED seconds=" << elapsed() << std::endl;
    const auto countryType = kernel::StableEntityTypeId("dillen.country");
    const auto identityType = kernel::StableComponentTypeId("dillen.country.identity");
    const auto tagSlot = session.Catalog().ResolveComponentFieldSlot(identityType, 1, "source_tag");
    if (!tagSlot) return 23;
    const auto geographyType = kernel::StableComponentTypeId("dillen.map.geography");
    const auto sourceSlot = session.Catalog().ResolveComponentFieldSlot(geographyType, 1, "source_id");
    if (!sourceSlot) return 23;
    const auto worldType = kernel::StableEntityTypeId("dillen.world.state");
    std::uint64_t worldId = 0;
    for (const auto& entity : session.Runtime().Query().Entities().All())
        if (entity.second.type == worldType)
        {
            if (worldId) return 24;
            worldId = entity.first.value;
        }
    if (!worldId) return 24;
    const auto componentField = [&](kernel::EntityId entity, const char* type, const char* field) -> const kernel::MechanismValue* {
        const auto schema = kernel::StableComponentTypeId(type);
        const auto slot = session.Catalog().ResolveComponentFieldSlot(schema, 1, field);
        const auto* component = session.Runtime().Query().Components().Find(entity, schema);
        return slot && component && slot->value < component->values.size() ? &component->values[slot->value] : nullptr;
    };
    const auto supplyOpening = [&]() {
        using Value = kernel::MechanismValue;
        const auto worldField = [&](const char* name) { return componentField({worldId}, "dillen.supply.world", name); };
        const auto* status = worldField("warmup_status");
        const auto* receipt = worldField("warmup_receipt");
        const auto* iteration = worldField("warmup_iteration");
        if (!status || !receipt || !iteration) return false;
        const auto* counts = std::get_if<Value::Object>(&receipt->data);
        if (!counts || !counts->count("unresolved_count")) return false;
        const auto unresolved = std::get<std::int64_t>(counts->at("unresolved_count").data);
        std::cout << "ASSEMBLY_SUPPLY_OPENING " << std::get<std::string>(status->data)
                  << " iterations=" << std::get<std::int64_t>(iteration->data) << " unresolved=" << unresolved << std::endl;
        std::int64_t missing = 0;
        for (const auto& entry : session.Runtime().Query().Entities().All())
        {
            if (entry.second.type != kernel::StableEntityTypeId("dillen.map.region")) continue;
            const auto* sea = componentField(entry.first, "dillen.map.geography", "is_sea");
            if (!sea) return false;
            if (std::get<std::int64_t>(sea->data)) continue;
            const auto* valid = componentField(entry.first, "dillen.supply.province", "distance_known");
            if (!valid) return false;
            if (std::get<bool>(valid->data)) continue;
            const auto* source = componentField(entry.first, "dillen.map.geography", "source_id");
            const auto* reason = componentField(entry.first, "dillen.supply.province", "status");
            if (!source || !reason) return false;
            if (++missing <= 12) std::cout << "ASSEMBLY_SUPPLY_MISSING province=" << std::get<std::int64_t>(source->data)
                << " id=" << entry.first.value << " status=" << std::get<std::string>(reason->data) << std::endl;
        }
        return missing == unresolved;
    };
    if (!supplyOpening()) return 58;
    if (mode == AssemblyCheck::Full && !CheckAssemblyCombat(session, guiAssets, localisation)) return 51;
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 5000000;
    auto commandPolicy = policy;
    for (const auto& asset : session.PresentationAssets())
        if (asset.kind == "desktop_view" && asset.properties.count("command_budget"))
            commandPolicy.instructionBudget = static_cast<std::uint32_t>(std::stoul(asset.properties.at("command_budget")));
    const std::set<std::string> commandSamples{"CHI", "JAP", "USA", "ENG", "FRA", "GER", "SOV", "ARG", "BEL", "CGX"};
    const auto lifecycle = kernel::StableComponentTypeId("dillen.country.lifecycle");
    const auto activeSlot = session.Catalog().ResolveComponentFieldSlot(lifecycle, 1, "active");
    const auto exileSlot = session.Catalog().ResolveComponentFieldSlot(lifecycle, 1, "government_in_exile");
    if (!activeSlot || !exileSlot) return 23;
    std::set<std::string> politicsVerified;
    std::size_t activeCount = 0;
    std::size_t missingHistory = 0, missingOob = 0, noOobSelector = 0, skippedOob = 0;
    std::size_t vacantPosts = 0, occupiedPosts = 0, replacements = 0;
    std::size_t inactivePosts = 0, inactiveCabinets = 0;
    std::map<std::string, std::vector<std::string>> missingByField;
    std::size_t verified = 0;
    std::size_t validationFailures = 0;
    std::map<std::string, kernel::EntityId> countriesToCheck;
    for (const auto& entity : session.Runtime().Query().Entities().All())
    {
        if (entity.second.type != countryType) continue;
        const auto* identity = session.Runtime().Query().Components().Find(entity.first, identityType);
        if (!identity || identity->values.size() <= tagSlot->value) return 29;
        const auto* tag = std::get_if<std::string>(&identity->values[tagSlot->value].data);
        if (!tag || tag->empty()) return 29;
        if (!countriesToCheck.emplace(*tag, entity.first).second) return 29;
    }
    for (const auto& tag : commandSamples)
        if (!countriesToCheck.count(tag)) return 29;
    try
    {
        assembly_conquest::CheckAmbiguousCalls(session);
        assembly_minister_identity::CheckOpeningTerms({session.Runtime(), policy, commandPolicy}, countriesToCheck, openingDate);
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_SOURCE_IDENTITY_FAILED " << error.what() << std::endl;
        return 89;
    }
    if (mode == AssemblyCheck::Full || mode == AssemblyCheck::Interfaces || mode == AssemblyCheck::Models || expedition)
    {
        if (!assembly_start_technology::Check(session, countriesToCheck, worldId, policy, commandPolicy)) return 75;
        if (expedition) return assembly_model::CheckExpedition1941(session, countriesToCheck, worldId, policy, commandPolicy) ? 0 : 76;
        if (!assembly_model::Check(session, countriesToCheck, worldId, policy, commandPolicy)) return 73;
        if (mode == AssemblyCheck::Models) return 0;
    }
    if (verifyExile)
    {
        try
        {
            const assembly_military_operations::Scenario state{session, countriesToCheck.at("SOV"), kernel::EntityId{worldId}, policy, commandPolicy};
            assembly_exile_pool::CheckOpening(state, true);
            if (directDelivery) assembly_exile_pool::CheckDelivery(state);
            else state.Day(true);
            return 0;
        }
        catch (const std::exception& error)
        {
            std::cerr << "ASSEMBLY_EXILE_POOL_FAILED " << error.what() << std::endl;
            return 59;
        }
    }
    std::vector<std::uint8_t> opening;
    if (!persistence::RuntimePersistenceService{}.Save(session.Runtime(), opening)) return 32;
    if (mode == AssemblyCheck::Full || mode == AssemblyCheck::Interfaces || mode == AssemblyCheck::Services)
    {
        if (!assembly_battle_view::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening)) return 88;
    }
    if (mode == AssemblyCheck::Full || mode == AssemblyCheck::Interfaces || mode == AssemblyCheck::Patrol
        || mode == AssemblyCheck::PlanPowers)
    {
        if (!assembly_airborne_commitment::Check(session.Runtime().Catalog())) return 86;
        if (!assembly_paradrop_plan::Check(session.Runtime().Catalog())) return 90;
    }
    if (mode == AssemblyCheck::Full || mode == AssemblyCheck::Interfaces || mode == AssemblyCheck::PlanPowers)
    {
        const bool frontiers = assembly_plan_frontier::Check(session.Runtime().Catalog());
        const bool armies = assembly_plan_armies::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        const bool power = assembly_plan_power::Check(session, countriesToCheck, kernel::EntityId{worldId}, policy, commandPolicy);
        const bool aircraft = assembly_plan_aircraft::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        const bool commanders = assembly_ai_commander_pass::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        const bool stances = assembly_ai_plan_stance::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        const bool gather = assembly_ai_sealift_gather::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        const bool balance = assembly_ai_theatre_balance::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        const bool boarding = assembly_ai_sealift_board::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        if (!frontiers || !armies || !power || !aircraft) return 87;
        if (!commanders) return 89;
        if (!stances) return 91;
        if (!gather || !boarding || !balance) return 92;
        if (mode == AssemblyCheck::PlanPowers) return 0;
    }
    if (mode == AssemblyCheck::AirSupply)
        return assembly_air_supply::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening) ? 0 : 80;
    if (mode == AssemblyCheck::AirReturn)
        return assembly_air_return::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening) ? 0 : 81;
    if ((mode == AssemblyCheck::Full || mode == AssemblyCheck::Interfaces)
        && !assembly_air_return::CheckReturn(session, countriesToCheck, worldId, policy, commandPolicy, opening)) return 81;
    if (mode == AssemblyCheck::AutoResources)
        return assembly_auto_resources::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening) ? 0 : 72;
    if (mode == AssemblyCheck::Income || mode == AssemblyCheck::Interfaces || mode == AssemblyCheck::Full)
    {
        const bool producedPassed = assembly_income::Check(session, countriesToCheck, kernel::EntityId{worldId}, policy, commandPolicy);
        const bool incomePassed = assembly_convoy_income::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        if (!producedPassed) return 77;
        if (!incomePassed) return 74;
        if (mode == AssemblyCheck::Income) return 0;
    }
    if (mode == AssemblyCheck::Payment || mode == AssemblyCheck::Full || mode == AssemblyCheck::Interfaces)
    {
        if (!assembly_order_payment::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening)) return 78;
        if (mode == AssemblyCheck::Payment) return 0;
    }
    if (mode == AssemblyCheck::TradeChannel || mode == AssemblyCheck::Full || mode == AssemblyCheck::Interfaces)
    {
        if (!assembly_trade_channel::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening)) return 79;
        if (mode == AssemblyCheck::TradeChannel) return 0;
    }
    if (mode == AssemblyCheck::Full || mode == AssemblyCheck::Victory)
    {
        const assembly_military_operations::Scenario leader{session, countriesToCheck.at("ENG"), kernel::EntityId{worldId}, policy, commandPolicy};
        if (!assembly_victory::Check(leader, countriesToCheck.at("FRA"), opening)) return 60;
        if (mode == AssemblyCheck::Victory) return 0;
    }
    const auto preparedExpressions = guiAssets.PrepareBindingConditions(session.PresentationAssets());
    if (mode == AssemblyCheck::Full || mode == AssemblyCheck::Interfaces || mode == AssemblyCheck::Delegated)
    {
        if (!assembly_delegated::Check(session, countriesToCheck, worldId, guiAssets, localisation, commands,
                policy, commandPolicy, opening, selectQueries, preparedExpressions)) return 82;
        if (!assembly_delegated_services::Check(session, countriesToCheck, worldId, guiAssets, localisation, commands,
                policy, commandPolicy, opening, selectQueries, preparedExpressions)) return 83;
        if (mode == AssemblyCheck::Delegated) return 0;
    }
    if (mode == AssemblyCheck::Full || mode == AssemblyCheck::Raid || mode == AssemblyCheck::Interfaces)
    {
        const bool raidPassed = assembly_raid::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        if (mode == AssemblyCheck::Raid) return raidPassed ? 0 : 61;
        if (!raidPassed && !persistence::RuntimePersistenceService{}.Load(session.Runtime(), opening)) return 61;
        const bool growthPassed = assembly_leader_growth::Check(session, countriesToCheck, worldId, policy, commandPolicy,
            opening, guiAssets, localisation);
        if (!growthPassed && !persistence::RuntimePersistenceService{}.Load(session.Runtime(), opening)) return 63;
        const bool repaymentPassed = assembly_repayment::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        const bool scoringPassed = assembly_scoring::Check(session.Runtime(), countriesToCheck, worldId, policy, commandPolicy);
        const bool conditionsPassed = assembly_air_conditions::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        const bool automationPassed = assembly_automation::Check(session, countriesToCheck, worldId, guiAssets, localisation,
            commands, policy, commandPolicy, opening, selectQueries, preparedExpressions);
        const bool rebuildPassed = assembly_theatre_rebuild::Check(session, countriesToCheck, {worldId}, policy, commandPolicy);
        const bool identityPassed = assembly_minister_identity::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        const bool economicPassed = assembly_economic_ai::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        const bool eventPassed = assembly_ai_event::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        const bool resourcesPassed = assembly_auto_resources::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        if (!raidPassed) return 61;
        if (!growthPassed) return 63;
        if (!repaymentPassed) return 64;
        if (!scoringPassed) return 65;
        if (!conditionsPassed) return 66;
        if (!automationPassed) return 67;
        if (!rebuildPassed) return 68;
        if (!identityPassed) return 69;
        if (!economicPassed) return 70;
        if (!eventPassed) return 71;
        if (!resourcesPassed) return 72;
        if (mode == AssemblyCheck::Interfaces) return 0;
    }
    if (mode == AssemblyCheck::Full || mode == AssemblyCheck::Settlement || mode == AssemblyCheck::ProvinceIntel)
    {
        if (!assembly_province_intel::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening)) return 83;
        if (!assembly_intel_view::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening)) return 84;
        if (mode == AssemblyCheck::ProvinceIntel) return 0;
    }
    if (mode == AssemblyCheck::Full || mode == AssemblyCheck::Settlement || mode == AssemblyCheck::Patrol)
    {
        if (!assembly_patrol::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening)) return 85;
        if (mode == AssemblyCheck::Patrol) return 0;
    }
    if (mode == AssemblyCheck::Full || mode == AssemblyCheck::Settlement)
    {
        const bool successionPassed = assembly_rebel_succession::Check(session.Runtime(), worldId, commandPolicy, true);
        const bool warPassed = assembly_scripted_war_cases::Check(session.Runtime(), worldId, commandPolicy);
        const bool annexPassed = assembly_annex_cleanup::Check(session.Runtime(), countriesToCheck, worldId, policy, commandPolicy);
        const bool exilePassed = assembly_exile::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        const bool resistancePassed = assembly_resistance_intel::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        const bool factionPassed = assembly_faction::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        const bool conquestPassed = assembly_conquest::Check(session, countriesToCheck, worldId, policy, commandPolicy,
            interactions, localize);
        if (!successionPassed || !warPassed || !annexPassed || !exilePassed || !resistancePassed || !factionPassed
            || !conquestPassed) return 58;
        if (mode == AssemblyCheck::Settlement) return 0;
    }
    if (mode == AssemblyCheck::Full || mode == AssemblyCheck::Services)
    {
        const bool servicePassed = assembly_service::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening);
        if (!assembly_diplomacy::Check(session, countriesToCheck, worldId, policy, commandPolicy, opening)) return 50;
        if (!servicePassed) return 52;
        if (mode == AssemblyCheck::Services) return 0;
    }
    const auto checkOperations = [&]() {
        return assembly_military_operations::Check(session, countriesToCheck, worldId, guiAssets, localisation, commands,
            policy, commandPolicy, opening, selectQueries, preparedExpressions, mode == AssemblyCheck::FundedOperations);
    };
    if (mode == AssemblyCheck::MilitaryOperations || mode == AssemblyCheck::FundedOperations)
        return checkOperations() ? 0 : 57;
    const bool lobbyPassed = assembly_lobby_victory::Check(session, countriesToCheck, guiAssets, localisation, commands,
        policy, commandPolicy, preparedExpressions);
    const bool plansPassed = assembly_map_plan::Check(session, countriesToCheck, guiAssets, localisation, commands,
        policy, commandPolicy, preparedExpressions);
    const bool iconsPassed = assembly_map_plan_icons::Check(session, countriesToCheck, guiAssets, localisation, commands,
        policy, commandPolicy, selectQueries, preparedExpressions);
    const bool frontsPassed = assembly_theatre_fronts::Check(session, countriesToCheck, guiAssets, localisation, commands,
        policy, commandPolicy, selectQueries, preparedExpressions);
    const bool templatePassed = assembly_division_template::Check(session, countriesToCheck, guiAssets, localisation, commands,
        policy, commandPolicy, opening, selectQueries, preparedExpressions);
    if (!templatePassed && !persistence::RuntimePersistenceService{}.Load(session.Runtime(), opening)) return 55;
    const bool operationsPassed = countriesOnly || checkOperations();
    if (!operationsPassed && !persistence::RuntimePersistenceService{}.Load(session.Runtime(), opening)) return 57;
    for (const auto& [tag, country] : countriesToCheck)
    try
    {
        auto local = guiAssets.CreateDataStore();
        auto& data = *local.Registry();
        data.SetConditions(preparedExpressions);
        data.Set("start.date", std::string{"1936.1.1"});
        data.Set("start.tag", tag);
        data.Set("host.busy", false);
        data.Set("host.ready", true);
        data.Set("host.preview", false);
        data.Set("host.has_session", true);
        data.Set("host.operation_pending", false);
        data.Set("host.preparing", false);
        data.Set("host.preview_date", std::string{});
        const auto& owned = session.Runtime().Query().Relations().Outgoing(
            kernel::StableRelationTypeId("dillen.country.owns_region"), country);
        const auto* status = session.Runtime().Query().Components().Find(country, lifecycle);
        if (!status || status->values.size() <= std::max(activeSlot->value, exileSlot->value)) return 39;
        const auto* active = std::get_if<bool>(&status->values[activeSlot->value].data);
        const auto* exiled = std::get_if<bool>(&status->values[exileSlot->value].data);
        if (!active || !exiled || *active != (!owned.empty() || *exiled)) return 39;
        const auto* ownership = owned.empty() ? nullptr : session.Runtime().Query().Relations().Find(owned.front());
        const auto* geography = ownership ? session.Runtime().Query().Components().Find(ownership->target, geographyType) : nullptr;
        const auto* provinceSource = geography ? std::get_if<std::int64_t>(&geography->values[sourceSlot->value].data) : nullptr;
        if (!owned.empty() && !provinceSource) return 39;
        if (provinceSource) data.Set("province.selected_source_id", *provinceSource);
        binaryTables.Publish(data);
        const std::map<std::string, runtime::QuerySubject> aliases{
            {"selected", {kernel::QuerySubjectKind::Entity, country.value}},
            {"government_country", {kernel::QuerySubjectKind::Entity, country.value}}};
        data.Set("host.preview", true);
        data.Set("host.preview_date", std::string{"1936.1.1"});
        readings.Publish(session.Runtime().Query(), session.Catalog(), aliases, data, policy, {}, &session.StaticDefinitions());
        const auto* registered = data.FindList("start.countries");
        if (!registered || registered->items.size() != countriesToCheck.size() || data.ResolveBool("start.ready") != *active)
        { std::cerr << "ASSEMBLY_SELECTION_FAILED " << tag << '\n'; ++validationFailures; }
        if (!*active)
        {
            std::size_t occupied = 0;
            for (const std::string post : {"head_of_state", "head_of_government", "foreign_minister", "armament_minister",
                "minister_of_security", "minister_of_intelligence", "chief_of_staff", "chief_of_army", "chief_of_navy", "chief_of_air"})
            {
                const auto& links = session.Runtime().Query().Relations().Outgoing(
                    kernel::StableRelationTypeId("dillen.country." + post), country);
                if (links.size() > 1) return 54;
                occupied += links.size();
            }
            if (occupied) ++inactiveCabinets;
            inactivePosts += occupied;
            if (tag == "ICL" || tag == "IND")
            {
                const auto* government = componentField(country, "dillen.country.government", "identifier");
                if (!government || *government != kernel::MechanismValue("") || occupied != 10)
                { std::cerr << "ASSEMBLY_INACTIVE_CABINET " << tag << " posts=" << occupied << '\n'; return 54; }
            }
            if (tag != "REB")
            {
                if (!session.Runtime().Query().Relations().Outgoing(
                        kernel::StableRelationTypeId("dillen.country.force_node"), country).empty())
                { std::cerr << "ASSEMBLY_INACTIVE_FORCE " << tag << '\n'; return 29; }
                using Object = kernel::MechanismValue::Object;
                const auto* history = componentField(country, "dillen.source.initialization", "history");
                const auto* origins = history ? std::get_if<Object>(&history->data) : nullptr;
                if (origins && origins->count("fields"))
                {
                    const auto& fields = std::get<Object>(origins->at("fields").data);
                    if (const auto* selection = fields.get("oob"))
                    {
                        const auto& record = std::get<Object>(selection->data);
                        if (!record.count("assembly_status") || record.at("assembly_status") != kernel::MechanismValue("ineligible_subject"))
                        { std::cerr << "ASSEMBLY_INACTIVE_SELECTOR " << tag << '\n'; return 29; }
                        const auto* empty = componentField(country, "dillen.country.officers", "empty_opening_verified");
                        if (!empty || *empty != kernel::MechanismValue(true))
                        { std::cerr << "ASSEMBLY_INACTIVE_ROSTER " << tag << '\n'; return 29; }
                        ++skippedOob;
                    }
                }
            }
            std::cout << "ASSEMBLY_COUNTRY " << tag << " inactive" << std::endl;
            continue;
        }
        ++activeCount;
        const auto* government = componentField(country, "dillen.country.government", "identifier");
        const auto* governmentKey = government ? std::get_if<std::string>(&government->data) : nullptr;
        const auto& holders = session.Runtime().Query().Relations().Outgoing(
            kernel::StableRelationTypeId("dillen.country.head_of_state"), country);
        std::string expectedHead, expectedPicture;
        if (holders.size() == 1)
        {
            const auto* holder = session.Runtime().Query().Relations().Find(holders.front());
            const auto* value = holder ? componentField(holder->target, "dillen.source.static_profile", "definition") : nullptr;
            const auto* reference = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
            const auto* definition = reference ? session.StaticDefinitions().Resolve(*reference) : nullptr;
            if (definition && definition->fields.count("name"))
                if (const auto* name = std::get_if<std::string>(&definition->fields.at("name").data)) expectedHead = *name;
            if (definition && definition->fields.count("picture"))
                if (const auto* picture = std::get_if<std::string>(&definition->fields.at("picture").data)) expectedPicture = *picture;
        }
        if (!governmentKey) { std::cerr << "ASSEMBLY_GOVERNMENT_UNINITIALIZED " << tag << '\n'; return 29; }
        if (governmentKey->empty()) missingByField["government"].push_back(tag);
        if (expectedHead.empty()) missingByField["head_of_state"].push_back(tag);
        if ((governmentKey && !governmentKey->empty() && data.ResolveText("start.government_key") != *governmentKey)
            || data.ResolveText("start.head_of_state") != expectedHead
            || data.ResolveText("start.head_of_state_picture") != expectedPicture || !data.ResolveBool("start.ready"))
        { std::cerr << "ASSEMBLY_LOBBY_COUNTRY_FAILED " << tag << '\n'; ++validationFailures; }
        data.Set("host.preview", false);
        data.Set("host.preview_date", std::string{});
        readings.Publish(session.Runtime().Query(), session.Catalog(),
            aliases, data, policy, {}, &session.StaticDefinitions());
        const auto boundPlayer = readings.Subjects().find("player");
        if (boundPlayer == readings.Subjects().end() || boundPlayer->second.id != country.value) return 38;
        if (!data.ResolveBool("app.command") || !data.ResolveBool("app.idle") || data.ResolveBool("app.bookmarks"))
        { std::cerr << "ASSEMBLY_SESSION_STATE_FAILED " << tag << '\n'; ++validationFailures; }
        if (!provinceLists.Publish(data, message))
        { std::cerr << "ASSEMBLY_PROVINCE_FAILED " << tag << ' ' << message << '\n'; ++validationFailures; }
        const auto* buildingRows = data.FindList("province.view.buildings");
        const auto* adjacentRows = data.FindList("province.view.adjacent");
        if (provinceSource && (!buildingRows || buildingRows->items.size() != 10 || !adjacentRows))
        { std::cerr << "ASSEMBLY_PROVINCE_ROWS_FAILED " << tag << '\n'; ++validationFailures; }
        if (provinceSource && adjacentRows)
            for (const auto& neighbor : adjacentRows->items)
            {
                const auto* count = std::get_if<std::int64_t>(neighbor.Find("type_available"));
                const auto* sprite = std::get_if<std::string>(neighbor.Find("sprite"));
                if (!count || *count != 1 || !sprite || sprite->empty())
                { std::cerr << "ASSEMBLY_ADJACENCY_FAILED " << tag << ' ' << *provinceSource << '\n'; ++validationFailures; }
            }
        if (provinceSource) std::cout << "ASSEMBLY_PROVINCE " << tag << " source=" << *provinceSource
            << " buildings=" << (buildingRows ? buildingRows->items.size() : 0)
            << " neighbors=" << (adjacentRows ? adjacentRows->items.size() : 0) << std::endl;
        std::size_t known = 0, missing = 0;
        for (const auto& result : readings.Results())
        {
            if (result.second.status == runtime::QueryEvaluationStatus::Fault
                || result.second.status == runtime::QueryEvaluationStatus::BudgetExceeded)
            {
                std::cerr << "ASSEMBLY_QUERY_FAILED " << tag << ' ' << result.first << ": " << result.second.message << '\n';
                ++validationFailures;
            }
            if (result.second) ++known; else ++missing;
        }
        const auto* countries = data.FindList("start.countries");
        const auto* bookmarks = data.FindList("start.bookmarks");
        if (!countries || countries->items.size() != countriesToCheck.size() || !bookmarks || bookmarks->items.empty()) return 26;
        const auto countryCount = countries->size();
        const auto bookmarkCount = bookmarks->size();
        std::cout << "ASSEMBLY_COUNTRY " << tag << " provinces=" << owned.size();
        for (const auto* key : {"player.ic_base", "player.ic_available", "player.energy", "player.metal",
                "player.rare_materials", "player.crude_oil", "player.supplies", "player.fuel", "player.money",
                "player.manpower", "player.dissent", "player.national_unity", "player.diplomacy", "player.espionage",
                "player.officers_required", "player.officers_pool", "player.officers_ratio", "research.leadership_total"})
        {
            const auto result = readings.Results().find(key);
            if (result == readings.Results().end()) { std::cerr << "ASSEMBLY_MISSING_QUERY " << key << '\n'; return 29; }
            if (!result->second) missingByField[key].push_back(tag);
            std::cout << ' ' << key << '=' << (result->second ? data.ResolveText(key) : "missing");
        }
        std::cout << std::endl;
        for (const auto* key : {"player.ic_base", "player.ic_available", "player.energy", "player.metal",
                "player.rare_materials", "player.crude_oil", "player.manpower", "player.dissent",
                "player.national_unity", "player.diplomacy", "player.espionage", "research.leadership_total",
                "player.money", "player.fuel"})
            if (!readings.Results().at(key))
            { std::cerr << "ASSEMBLY_READING_FAILED " << tag << ' ' << key << '\n'; ++validationFailures; }
        const auto* officerStatus = componentField(country, "dillen.country.officers", "status");
        const auto* sourceStatus = officerStatus ? std::get_if<std::string>(&officerStatus->data) : nullptr;
        if (!sourceStatus) return 29;
        const auto* empty = componentField(country, "dillen.country.officers", "empty_opening_verified");
        if (!empty || *empty != kernel::MechanismValue(*sourceStatus == "ready_missing_history" || *sourceStatus == "ready_missing_oob"))
        { std::cerr << "ASSEMBLY_OPENING_ROSTER " << tag << '\n'; return 29; }
        if (*sourceStatus == "ready_missing_history" || *sourceStatus == "ready_missing_oob")
        {
            const auto* historyField = componentField(country, "dillen.source.initialization", "history");
            const auto* history = historyField ? std::get_if<kernel::MechanismValue::Object>(&historyField->data) : nullptr;
            const bool absent = *sourceStatus == "ready_missing_history";
            if (!history || (history->count("path") != 0) == absent || (absent && !governmentKey->empty()))
            { std::cerr << "ASSEMBLY_OPENING_SOURCE_FAILED " << tag << '\n'; return 29; }
            if (absent) ++missingHistory;
            else
            {
                ++missingOob;
                const auto* fields = history->get("fields");
                const auto* records = fields ? std::get_if<kernel::MechanismValue::Object>(&fields->data) : nullptr;
                if (!records || !records->count("oob")) ++noOobSelector;
            }
            const auto& relations = session.Runtime().Query().Relations();
            const auto& nodes = relations.Outgoing(kernel::StableRelationTypeId("dillen.country.force_node"), country);
            kernel::EntityId theatre{}, brigade{};
            for (const auto link : nodes)
            {
                const auto member = relations.Find(link)->target;
                const auto* key = componentField(member, "dillen.force.node", "key");
                if (key && *key == kernel::MechanismValue(std::string{"startup_theatre"})) theatre = member;
                if (key && *key == kernel::MechanismValue(std::string{"startup_theatre_brigade"})) brigade = member;
            }
            const auto& chain = relations.Outgoing(kernel::StableRelationTypeId("dillen.force.parent"), brigade);
            if (!*exiled && (nodes.size() != 2 || !theatre.value || !brigade.value || chain.size() != 1
                || relations.Find(chain.front())->target != theatre))
            { std::cerr << "ASSEMBLY_OPENING_HQ_FAILED " << tag << " nodes=" << nodes.size() << '\n'; return 29; }
        }
        else if (*sourceStatus != "ready")
        { std::cerr << "ASSEMBLY_OPENING_OOB_FAILED " << tag << ' ' << *sourceStatus << '\n'; return 29; }
        {
            const auto& relations = session.Runtime().Query().Relations();
            const auto owner = kernel::StableRelationTypeId("dillen.country.force_node");
            const auto parent = kernel::StableRelationTypeId("dillen.force.parent");
            const std::set<std::string> levels{"theatre", "armygroup", "army", "corps", "division", "navy", "air"};
            std::set<std::uint64_t> expected;
            std::map<std::string, kernel::EntityId> posts;
            for (const auto link : relations.Outgoing(owner, country))
            {
                const auto unit = relations.Find(link)->target;
                const auto* value = componentField(unit, "dillen.force.node", "kind");
                const auto* kind = value ? std::get_if<std::string>(&value->data) : nullptr;
                if (kind && levels.count(*kind))
                {
                    expected.insert(unit.value);
                    posts.emplace(*kind, unit);
                }
            }
            const auto allegiance = kernel::StableRelationTypeId("dillen.commander.country");
            const auto command = kernel::StableRelationTypeId("dillen.force.commander");
            for (const auto& [kind, post] : posts)
            {
                presentation::gui::GuiDataRegistry candidates;
                leaders.Publish(session.Runtime().Query(), session.Catalog(), {
                    {"player", {kernel::QuerySubjectKind::Entity, country.value}},
                    {"military.unit", {kernel::QuerySubjectKind::Entity, post.value}}},
                    candidates, policy, {}, &session.StaticDefinitions());
                for (const auto& [name, result] : leaders.Results())
                    if (result.status == runtime::QueryEvaluationStatus::Fault
                        || result.status == runtime::QueryEvaluationStatus::BudgetExceeded)
                    {
                        std::cerr << "ASSEMBLY_LEADERS_FAILED " << tag << ' ' << kind << ' ' << name << ": " << result.message << '\n';
                        ++validationFailures;
                    }
                const auto* list = candidates.FindList("military.leaders");
                std::size_t eligible = 0;
                if (list)
                    for (const auto& candidate : list->items)
                    {
                        const kernel::EntityId person{candidate.id};
                        const auto& home = relations.Outgoing(allegiance, person);
                        const auto& appointments = relations.Incoming(command, person);
                        const auto* canAssign = candidate.Find("can_assign");
                        if (home.size() != 1 || relations.Find(home.front())->target != country
                            || appointments.size() > 1 || (!appointments.empty() && relations.Find(appointments.front())->source != post)
                            || !canAssign || !std::holds_alternative<bool>(*canAssign))
                        {
                            std::cerr << "ASSEMBLY_LEADER_SCOPE_FAILED " << tag << ' ' << kind << ' ' << person.value << '\n';
                            ++validationFailures;
                        }
                        else if (std::get<bool>(*canAssign)) ++eligible;
                    }
                std::cout << "ASSEMBLY_LEADERS " << tag << ' ' << kind << " candidates=" << (list ? list->size() : 0)
                    << " eligible=" << eligible << '\n';
            }
            const auto* formations = data.FindList("outliner.units");
            const auto* rows = data.FindList("outliner.unit_rows");
            std::set<std::uint64_t> published;
            std::set<std::string> displayed;
            std::size_t edges = 0;
            if (rows)
                for (const auto& row : rows->items)
                    if (const auto* unit = row.Find("unit_id"))
                        displayed.insert(presentation::gui::GuiDataValueToText(*unit));
            if (formations)
                for (const auto& unit : formations->items)
                {
                    const auto& chain = relations.Outgoing(parent, kernel::EntityId{unit.id});
                    const auto superior = chain.empty() ? 0 : relations.Find(chain.front())->target.value;
                    const auto* projected = unit.Find("oob_parent");
                    if (!published.insert(unit.id).second || !displayed.count(std::to_string(unit.id))
                        || chain.size() > 1 || (superior && !expected.count(superior))
                        || !projected || presentation::gui::GuiDataValueToText(*projected) != std::to_string(superior))
                    {
                        std::cerr << "ASSEMBLY_COMMAND_CHAIN_FAILED " << tag << " unit=" << unit.id
                            << " expected_parent=" << superior << " projected_parent="
                            << (projected ? presentation::gui::GuiDataValueToText(*projected) : "missing") << '\n';
                        ++validationFailures;
                    }
                    edges += chain.size();
                }
            if (published != expected || displayed.size() != expected.size())
            { std::cerr << "ASSEMBLY_ROSTER_FAILED " << tag << " expected=" << expected.size() << '\n'; ++validationFailures; }
            std::cout << "ASSEMBLY_ROSTER " << tag << " units=" << published.size() << " parents=" << edges
                << " rows=" << (rows ? rows->size() : 0) << " officer_source=" << *sourceStatus << std::endl;
        }
        for (const auto* key : {"player.officers_required", "player.officers_pool", "player.officers_ratio", "player.supplies"})
            if (*sourceStatus != "invalid_source" && !readings.Results().at(key))
            { std::cerr << "ASSEMBLY_READING_FAILED " << tag << ' ' << key << ' ' << *sourceStatus << '\n'; ++validationFailures; }
        if (!readings.Results().at("player.officers_required") || !readings.Results().at("player.supplies")
            || !readings.Results().at("research.leadership_total"))
        {
            std::cout << "ASSEMBLY_SOURCE_GAPS " << tag;
            for (const auto* field : {"status", "pool_status"})
                if (const auto* value = componentField(country, "dillen.country.officers", field))
                    if (const auto* statusText = std::get_if<std::string>(&value->data))
                        std::cout << ' ' << field << '=' << *statusText;
            const auto* receipt = componentField(country, "dillen.country.startup_supplies", "receipt");
            if (const auto* fields = receipt ? std::get_if<kernel::MechanismValue::Object>(&receipt->data) : nullptr)
                if (const auto entry = fields->find("status"); entry != fields->end())
                    if (const auto* statusText = std::get_if<std::string>(&entry->second.data))
                        std::cout << " supplies=" << *statusText;
            const auto* gaps = componentField(country, "dillen.country.political_leadership", "missing");
            if (const auto* fields = gaps ? std::get_if<kernel::MechanismValue::Object>(&gaps->data) : nullptr)
                for (const auto& entry : *fields) std::cout << " leadership." << entry.first;
            std::cout << std::endl;
        }
        if (!readings.Results().at("player.ic_base") || !readings.Results().at("player.money")
            || !readings.Results().at("player.supplies"))
        {
            std::map<std::string, std::size_t> reasons;
            const auto* inputs = componentField(country, "dillen.country.modifier_inputs", "missing");
            if (const auto* fields = inputs ? std::get_if<kernel::MechanismValue::Object>(&inputs->data) : nullptr)
                for (const auto& entry : *fields) ++reasons["modifier." + entry.first];
            const auto& controlled = session.Runtime().Query().Relations().Outgoing(
                kernel::StableRelationTypeId("dillen.country.controls_region"), country);
            for (const auto relation : controlled)
            {
                const auto* edge = session.Runtime().Query().Relations().Find(relation);
                const auto* gaps = edge ? componentField(edge->target, "dillen.supply.province", "missing") : nullptr;
                const auto* fields = gaps ? std::get_if<kernel::MechanismValue::Object>(&gaps->data) : nullptr;
                if (!fields) continue;
                const auto reason = fields->find("production_local_ic");
                if (reason != fields->end())
                    if (const auto* key = std::get_if<std::string>(&reason->second.data)) ++reasons[*key];
            }
            std::cout << "ASSEMBLY_IC_SOURCES " << tag;
            for (const auto& [key, count] : reasons) std::cout << ' ' << key << '=' << count;
            std::cout << std::endl;
        }
        const auto rowCount = [&](const std::string& kind) {
            const auto* candidates = data.FindList("gov." + kind + "_targets");
            const auto count = candidates ? candidates->items.size() : 0;
            if (data.ResolveNumber("gov." + kind + "_count") != static_cast<double>(count))
            { std::cerr << "ASSEMBLY_POLITICS_ROWS_FAILED " << tag << ' ' << kind << '\n'; ++validationFailures; }
            return count;
        };
        const auto releaseRows = rowCount("release");
        const auto liberateRows = rowCount("liberate");
        const bool canMobilize = data.ResolveBool("gov.callup.mobilize");
        const bool canDemobilize = data.ResolveBool("gov.callup.demobilize");
        const auto politicalObject = [&](kernel::EntityId holder, const char* type, const char* field) {
            const auto* value = componentField(holder, type, field);
            return value ? std::get_if<kernel::MechanismValue::Object>(&value->data) : nullptr;
        };
        const auto hasOpponent = [&](const char* ownSide, const char* otherSide) {
            const auto& relations = session.Runtime().Query().Relations();
            for (const auto link : relations.Incoming(kernel::StableRelationTypeId(ownSide), country))
                if (!relations.Outgoing(kernel::StableRelationTypeId(otherSide), relations.Find(link)->source).empty())
                    return true;
            return false;
        };
        const bool fighting = hasOpponent("dillen.war.attacker", "dillen.war.defender")
            || hasOpponent("dillen.war.defender", "dillen.war.attacker");
        const auto* politics = politicalObject(country, "dillen.country.political_values", "values");
        const auto* origin = componentField(kernel::EntityId{worldId}, "dillen.world.clock", "origin_units");
        if (!politics || !origin || !std::holds_alternative<std::int64_t>(origin->data)) return 40;
        const auto openingHour = std::get<std::int64_t>(origin->data);
        const bool mobilized = politics->count("mobilized") && politics->at("mobilized") == kernel::MechanismValue(true);
        if (data.ResolveBool("gov.callup.at_war") != fighting
            || (data.ResolveNumber("gov.mobilize") > 0) != (!*exiled && !mobilized)
            || (data.ResolveNumber("gov.demobilize") > 0) != (!*exiled && mobilized)
            || canMobilize != (!*exiled && !mobilized && !fighting)
            || canDemobilize != (!*exiled && mobilized && !fighting)
            || data.ResolveNumber("gov.exile_count") < static_cast<double>(liberateRows))
        { std::cerr << "ASSEMBLY_POLITICS_ELIGIBILITY_FAILED " << tag << std::endl; return 40; }
        if (releaseRows || liberateRows || commandSamples.count(tag))
            std::cout << "ASSEMBLY_POLITICS " << tag << " release=" << releaseRows << " liberate=" << liberateRows
                << " mobilize=" << canMobilize << std::endl;
        const auto politicalAction = [&](const std::string& name, const std::string& widget, const std::string& rows = {},
                                         std::size_t row = 0, bool expected = true) {
            presentation::gui::GuiActionContext event;
            event.action = "government." + name;
            event.widgetName = widget;
            event.phase = "click";
            if (!rows.empty())
            {
                const auto* targets = data.FindList(rows);
                if (!targets || row >= targets->items.size()) return false;
                event.listName = rows == "gov.ministers.candidates" ? "minister_list_select_new"
                    : rows == "gov.ministers.first" ? "minister_list1"
                    : rows == "gov.ministers.second" ? "minister_list2" : "select_list";
                event.listDataBinding = event.listDataSource = rows;
                event.hasListItemId = true;
                event.listIndex = static_cast<int>(row);
                event.listItemId = targets->items[row].id;
            }
            const auto revision = session.Runtime().Query().Revision();
            const auto popup = data.ResolveText("gov.popup");
            const auto result = commands.Dispatch(event, {}, local, readings, &session.Runtime(), commandPolicy,
                [&](const std::string& operation, const presentation::gui::GuiActionContext&, std::string&) { return operation == "refresh"; });
            if (!expected)
            {
                if (result.handled && !result.succeeded && revision == session.Runtime().Query().Revision()
                    && data.ResolveText("gov.popup") == popup) return true;
                std::cerr << "ASSEMBLY_POLITICS_NOT_BLOCKED " << tag << ' ' << name << std::endl;
                return false;
            }
            if (!result.succeeded) std::cerr << "ASSEMBLY_POLITICS_FAILED " << tag << ' ' << name << ": " << result.message << std::endl;
            readings.Publish(session.Runtime().Query(), session.Catalog(), aliases, data, policy, {}, &session.StaticDefinitions());
            return result.succeeded;
        };
        data.Set("app.panel", std::string{"politics"});
        data.Set("gov.page", std::string{"politics"});
        const auto refreshCabinet = [&]() {
            adapter::GuiQueryPublisher::BatchBudget budget(policy, {}, true);
            readings.Publish(session.Runtime().Query(), session.Catalog(), aliases, data, budget, {}, &session.StaticDefinitions());
            if (!budget.FirstFailure().empty())
            { std::cerr << "ASSEMBLY_CABINET_LIMIT " << tag << ' ' << budget.FirstFailure() << '\n'; return false; }
            for (const auto& [key, result] : readings.Results())
                if (result.status == runtime::QueryEvaluationStatus::Fault || result.status == runtime::QueryEvaluationStatus::BudgetExceeded)
                { std::cerr << "ASSEMBLY_CABINET_QUERY_FAILED " << tag << ' ' << key << ' ' << result.message << '\n'; return false; }
            text.Publish(data, lookup);
            if (!provinceLists.Publish(data, message))
            { std::cerr << "ASSEMBLY_CABINET_LIST_FAILED " << tag << ' ' << message << '\n'; return false; }
            return true;
        };
        if (!refreshCabinet()) return 54;
        std::string replaceList, replacePost;
        std::size_t replaceIndex = 0;
        std::set<std::string> displayedPosts;
        for (const char* list : {"gov.ministers.first", "gov.ministers.second"})
        {
            const auto* rows = data.FindList(list);
            if (!rows || rows->size() != 5)
            { std::cerr << "ASSEMBLY_CABINET_SIZE_FAILED " << tag << ' ' << list << '\n'; return 54; }
            for (std::size_t index = 0; index < rows->size(); ++index)
            {
                const auto& item = rows->items[index];
                const auto* key = std::get_if<std::string>(item.Find("gov.title_key"));
                const auto* held = std::get_if<bool>(item.Find("gov.has_holder"));
                const auto* name = std::get_if<std::string>(item.Find("gov.name"));
                const auto* choices = std::get_if<std::int64_t>(item.Find("gov.replacements"));
                if (!key || !held || !name || !choices || !displayedPosts.insert(*key).second)
                { std::cerr << "ASSEMBLY_CABINET_ROW_FAILED " << tag << ' ' << list << ' ' << index << '\n'; return 54; }
                const auto& links = session.Runtime().Query().Relations().Outgoing(
                    kernel::StableRelationTypeId("dillen.country." + *key), country);
                if (links.size() != (*held ? 1u : 0u) || (!*held && *name != "???")
                    || (governmentKey->empty() && *choices != 0))
                { std::cerr << "ASSEMBLY_CABINET_SOURCE_FAILED " << tag << ' ' << *key << '\n'; return 54; }
                if (*held) ++occupiedPosts;
                else ++vacantPosts;
                if (replaceList.empty() && *choices > 0 && commandSamples.count(tag))
                { replaceList = list; replaceIndex = index; replacePost = *key; }
            }
        }
        if (!replaceList.empty())
        {
            if (!politicalAction("cabinet", "replace_minister", replaceList, replaceIndex)
                || data.ResolveText("gov.choice_post") != replacePost || !refreshCabinet()) return 54;
            const auto* choices = data.FindList("gov.ministers.candidates");
            if (!choices || choices->empty())
            { std::cerr << "ASSEMBLY_CABINET_NO_CHOICES " << tag << ' ' << replacePost << '\n'; return 54; }
            const auto postType = kernel::StableRelationTypeId("dillen.country." + replacePost);
            const auto& relations = session.Runtime().Query().Relations();
            const auto& current = relations.Outgoing(postType, country);
            const auto incumbent = current.empty() ? 0 : relations.Find(current.front())->target.value;
            std::size_t chosen = choices->size();
            for (std::size_t index = 0; index < choices->size(); ++index)
            {
                const auto& row = choices->items[index];
                const auto* enabled = std::get_if<bool>(row.Find("gov.can_appoint"));
                if (!enabled || *enabled == (incumbent == row.id)) return 54;
                if (!*enabled && !politicalAction("choose_minister", "replace_minister", "gov.ministers.candidates", index, false)) return 54;
                if (*enabled && chosen == choices->size()) chosen = index;
            }
            if (chosen == choices->size()) return 54;
            const auto expected = choices->items[chosen].id;
            if (!politicalAction("choose_minister", "replace_minister", "gov.ministers.candidates", chosen)
                || data.ResolveText("gov.popup") != "none") return 54;
            const auto& after = session.Runtime().Query().Relations();
            const auto& appointed = after.Outgoing(postType, country);
            if (appointed.size() != 1 || after.Find(appointed.front())->target.value != expected) return 54;
            ++replacements;
            std::cout << "ASSEMBLY_CABINET_COMMITTED " << tag << ' ' << replacePost << std::endl;
            if (!persistence::RuntimePersistenceService{}.Load(session.Runtime(), opening) || !refreshCabinet()) return 35;
        }
        if ((!canMobilize && !politicalAction("mobilize", "mobilize", {}, 0, false))
            || (!canDemobilize && !politicalAction("demobilize", "demobilize", {}, 0, false))
            || (!releaseRows && !politicalAction("choose_release", "create_puppet", {}, 0, false))
            || (!liberateRows && !politicalAction("choose_liberate", "liberate_country", {}, 0, false))) return 40;
        data.Set("app.panel", std::string{"none"});
        data.Set("gov.page", std::string{"closed"});
        std::vector<std::pair<std::string, std::size_t>> cases;
        if (canMobilize && !politicsVerified.count("mobilize")) cases.emplace_back("mobilize", 0);
        for (std::size_t index = 0; index < releaseRows; ++index) cases.emplace_back("release", index);
        if (liberateRows && !politicsVerified.count("liberate")) cases.emplace_back("liberate", 0);
        for (const auto& [kind, row] : cases)
        {
            data.Set("app.panel", std::string{"politics"});
            data.Set("gov.page", std::string{"politics"});
            readings.Publish(session.Runtime().Query(), session.Catalog(), aliases, data, policy, {}, &session.StaticDefinitions());
            if (kind == "mobilize")
            {
                if (!politicalAction("mobilize", "mobilize") || !data.ResolveBool("gov.callup.demobilize")
                    || data.ResolveBool("gov.callup.mobilize") || !politicalAction("mobilize", "mobilize", {}, 0, false)) return 40;
                const auto* modifiers = politicalObject(country, "dillen.country.modifiers", "timed");
                if (!modifiers || !modifiers->count("initial_mobilization")) return 40;
                const auto* bonus = std::get_if<kernel::MechanismValue::Object>(&modifiers->at("initial_mobilization").data);
                if (!bonus || !bonus->count("expires_units")
                    || bonus->at("expires_units") != kernel::MechanismValue(openingHour + 30 * 24)) return 40;
                if (!politicalAction("demobilize", "demobilize") || !data.ResolveBool("gov.callup.mobilize")
                    || data.ResolveBool("gov.callup.demobilize") || !politicalAction("demobilize", "demobilize", {}, 0, false)) return 40;
                modifiers = politicalObject(country, "dillen.country.modifiers", "timed");
                if (!modifiers || modifiers->count("initial_mobilization")) return 40;
                const auto* values = componentField(country, "dillen.country.political_values", "values");
                const auto* state = values ? std::get_if<kernel::MechanismValue::Object>(&values->data) : nullptr;
                if (!state || !state->count("mobilized") || std::get<bool>(state->at("mobilized").data)) return 40;
                const auto found = state->find("unresolved_mobilization_threat");
                const auto gaps = found == state->end() ? 0 : std::get<kernel::MechanismValue::List>(found->second.data).size();
                std::cout << "ASSEMBLY_POLITICS_THREAT " << tag << " unresolved=" << gaps << std::endl;
            }
            else
            {
                const std::string rows = "gov." + kind + "_targets";
                if (!politicalAction("choose_" + kind, kind == "release" ? "create_puppet" : "liberate_country")
                    || data.ResolveText("gov.popup") != kind) return 41;
                const auto* targets = data.FindList(rows);
                if (!targets || row >= targets->items.size()) return 41;
                const auto* targetTag = std::get_if<std::string>(targets->items[row].Find("gov.tag"));
                if (!targetTag || !countriesToCheck.count(*targetTag)) return 41;
                const auto recipient = countriesToCheck.at(*targetTag);
                const auto recipientTag = *targetTag;
                if (!politicalAction("choose_" + kind, kind == "release" ? "create_puppet" : "liberate_country", {}, 0, false))
                    return 41;
                const auto owns = kernel::StableRelationTypeId("dillen.country.owns_region");
                const auto controls = kernel::StableRelationTypeId("dillen.country.controls_region");
                const auto capitals = kernel::StableRelationTypeId("dillen.country.capital_region");
                const auto heldBy = [&](kernel::RelationTypeId relation, kernel::EntityId province, kernel::EntityId holder) {
                    const auto& graph = session.Runtime().Query().Relations();
                    const auto& edges = graph.Incoming(relation, province);
                    return edges.size() == 1 && graph.Find(edges.front())->source == holder;
                };
                std::set<kernel::EntityId> expectedLand;
                const auto& beforeTransfer = session.Runtime().Query().Relations();
                if (kind == "release")
                {
                    const auto* heldCount = std::get_if<std::int64_t>(targets->items[row].Find("gov.held_count"));
                    const auto& home = beforeTransfer.Outgoing(capitals, country);
                    const auto capital = home.empty() ? kernel::EntityId{} : beforeTransfer.Find(home.front())->target;
                    const auto cores = kernel::StableRelationTypeId("dillen.country.core_on_region");
                    const auto rebels = kernel::StableRelationTypeId("dillen.rebel.controls_region");
                    std::int64_t displayedCount = 0;
                    for (const auto edge : beforeTransfer.Outgoing(cores, recipient))
                    {
                        const auto province = beforeTransfer.Find(edge)->target;
                        if (!heldBy(owns, province, country)) continue;
                        const bool controlled = heldBy(controls, province, country);
                        if (controlled) ++displayedCount;
                        if (province != capital && (controlled || !beforeTransfer.Incoming(rebels, province).empty()))
                            expectedLand.insert(province);
                    }
                    if (!heldCount || *heldCount != displayedCount || expectedLand.empty()) return 41;
                }
                else
                    for (const auto edge : beforeTransfer.Outgoing(owns, recipient))
                        expectedLand.insert(beforeTransfer.Find(edge)->target);
                std::cout << "ASSEMBLY_POLITICS_TARGET " << kind << ' ' << tag << " -> " << *targetTag << std::endl;
                if (!politicalAction(kind, "name", rows, row) || data.ResolveText("gov.popup") != "none") return 42;
                if (const auto* remaining = data.FindList(rows))
                    for (const auto& candidate : remaining->items)
                        if (candidate.id == recipient.value) return 42;
                const auto* after = session.Runtime().Query().Components().Find(recipient, lifecycle);
                if (!after || !std::get<bool>(after->values[activeSlot->value].data)
                    || std::get<bool>(after->values[exileSlot->value].data)) return 43;
                const auto& relations = session.Runtime().Query().Relations();
                if (relations.Outgoing(owns, recipient).size() != expectedLand.size()) return 44;
                for (const auto province : expectedLand)
                    if (!heldBy(owns, province, recipient)
                        || (kind == "release" && !heldBy(controls, province, recipient))) return 44;
                if (kind == "release")
                {
                    const auto& masters = relations.Outgoing(kernel::StableRelationTypeId("dillen.diplomacy.overlord"), recipient);
                    if (masters.size() != 1 || relations.Find(masters.front())->target != country
                        || relations.Outgoing(kernel::StableRelationTypeId("dillen.country.owns_region"), recipient).empty()) return 44;
                    const auto* released = politicalObject(recipient, "dillen.country.political_values", "values");
                    if (!released || !released->count("puppet_terms")) return 44;
                    const auto* terms = std::get_if<kernel::MechanismValue::Object>(&released->at("puppet_terms").data);
                    if (!terms || !terms->count("start_units") || !terms->count("overlord") || !terms->count("made")
                        || terms->at("start_units") != kernel::MechanismValue(openingHour)
                        || terms->at("overlord") != kernel::MechanismValue(kernel::MechanismReference{
                            kernel::MechanismReferenceKind::Entity, kernel::StableEntityTypeId("dillen.country").value, country.value})
                        || std::get<std::int64_t>(terms->at("made").data) <= 0) return 44;
                    const auto* priorMaster = politicalObject(country, "dillen.diplomacy.war_record", "last_war");
                    const auto* priorSubject = politicalObject(recipient, "dillen.diplomacy.war_record", "last_war");
                    const auto previousDay = kernel::MechanismValue(openingHour - 24);
                    if (!priorMaster || !priorSubject || !priorMaster->count(recipientTag) || !priorSubject->count(tag)
                        || priorMaster->at(recipientTag) != previousDay || priorSubject->at(tag) != previousDay) return 44;
                    const auto parent = kernel::StableRelationTypeId("dillen.force.parent");
                    const auto location = kernel::StableRelationTypeId("dillen.force.location");
                    const auto forceOwnership = kernel::StableRelationTypeId("dillen.country.force_node");
                    std::size_t raised = 0;
                    for (const auto link : relations.Outgoing(forceOwnership, recipient))
                    {
                        const auto division = relations.Find(link)->target;
                        const auto* payload = componentField(division, "dillen.force.node", "values");
                        const auto* fields = payload ? std::get_if<kernel::MechanismValue::Object>(&payload->data) : nullptr;
                        if (!fields || !fields->count("release_batch")) continue;
                        const auto& parts = relations.Incoming(parent, division);
                        const auto& site = relations.Outgoing(location, division);
                        if (parts.size() != 3 || site.size() != 1) return 49;
                        for (const auto part : parts)
                        {
                            const auto brigade = relations.Find(part)->source;
                            const auto& holder = relations.Incoming(forceOwnership, brigade);
                            const auto& position = relations.Outgoing(location, brigade);
                            if (holder.size() != 1 || relations.Find(holder.front())->source != recipient
                                || position.size() != 1 || relations.Find(position.front())->target != relations.Find(site.front())->target) return 49;
                        }
                        ++raised;
                    }
                    std::size_t industrialSites = 0;
                    for (const auto link : relations.Outgoing(kernel::StableRelationTypeId("dillen.country.owns_region"), recipient))
                    {
                        const auto* levels = componentField(relations.Find(link)->target, "dillen.map.buildings", "levels");
                        const auto* buildings = levels ? std::get_if<kernel::MechanismValue::Object>(&levels->data) : nullptr;
                        if (buildings && buildings->count("industry") && std::get<std::int64_t>(buildings->at("industry").data) > 0)
                            ++industrialSites;
                    }
                    const auto* technology = componentField(recipient, "dillen.country.technology", "active_units");
                    const auto* units = technology ? std::get_if<kernel::MechanismValue::Object>(&technology->data) : nullptr;
                    const auto* personnel = componentField(recipient, "dillen.country.officers", "status");
                    const auto* rosterStatus = personnel ? std::get_if<std::string>(&personnel->data) : nullptr;
                    const bool infantry = units && units->count("infantry_brigade") && std::get<bool>(units->at("infantry_brigade").data);
                    std::cout << "ASSEMBLY_FOUNDING divisions=" << raised << " industrial_sites=" << industrialSites
                              << " infantry=" << infantry << " officers=" << (rosterStatus ? *rosterStatus : "missing") << " heads="
                              << relations.Outgoing(kernel::StableRelationTypeId("dillen.country.head_of_state"), recipient).size()
                              << std::endl;
                    if (infantry && (!rosterStatus || rosterStatus->find("ready") != 0 || raised != industrialSites)) return 49;
                    if (!liberateRows && !politicsVerified.count("liberate"))
                    {
                        const auto& seats = relations.Outgoing(capitals, recipient);
                        if (seats.size() != 1) return 45;
                        const auto capital = relations.Find(seats.front())->target;
                        const auto& seatControl = relations.Incoming(controls, capital);
                        if (seatControl.size() != 1) return 45;
                        auto occupied = capital;
                        if (relations.Find(seatControl.front())->source == country)
                        {
                            const auto& holdings = relations.Outgoing(kernel::StableRelationTypeId("dillen.country.owns_region"), recipient);
                            occupied = relations.Find(holdings.front())->target;
                        }
                        const auto& controllers = relations.Incoming(controls, occupied);
                        if (controllers.size() != 1 || relations.Find(controllers.front())->source != recipient) return 45;
                        kernel::WorldTransaction exile;
                        exile.commands.push_back(kernel::WorldCommand::SetComponentField(recipient, lifecycle, *exileSlot, kernel::MechanismValue(true)));
                        exile.commands.push_back(kernel::WorldCommand::RemoveRelation(controllers.front()));
                        exile.commands.push_back(kernel::WorldCommand::AddRelation(controls, country, occupied));
                        if (!session.Runtime().ApplyImmediate(exile, 0)) return 46;
                        readings.Publish(session.Runtime().Query(), session.Catalog(), aliases, data, policy, {}, &session.StaticDefinitions());
                        if (rowCount("liberate") != 1 || !politicalAction("choose_liberate", "liberate_country")
                            || !politicalAction("liberate", "name", "gov.liberate_targets")
                            || data.ResolveText("gov.popup") != "none" || rowCount("liberate") != 0) return 47;
                        const auto& returned = session.Runtime().Query().Relations();
                        const auto& restoredControl = returned.Incoming(controls, occupied);
                        const auto* restoredGovernment = session.Runtime().Query().Components().Find(recipient, lifecycle);
                        if (restoredControl.size() != 1 || returned.Find(restoredControl.front())->source != recipient
                            || !restoredGovernment || std::get<bool>(restoredGovernment->values[exileSlot->value].data)
                            || returned.Outgoing(owns, recipient).size() != expectedLand.size()) return 48;
                        for (const auto province : expectedLand)
                            if (!heldBy(owns, province, recipient)) return 48;
                        politicsVerified.insert("liberate");
                        std::cout << "ASSEMBLY_POLITICS_COMMITTED liberate " << tag << " prepared_exile=1" << std::endl;
                    }
                }
            }
            if (!persistence::RuntimePersistenceService{}.Load(session.Runtime(), opening)) return 35;
            data.Set("app.panel", std::string{"none"});
            data.Set("gov.page", std::string{"closed"});
            readings.Publish(session.Runtime().Query(), session.Catalog(), aliases, data, policy, {}, &session.StaticDefinitions());
            politicsVerified.insert(kind);
            std::cout << "ASSEMBLY_POLITICS_COMMITTED " << kind << ' ' << tag << std::endl;
        }
        if (!commandSamples.count(tag)) continue;
        const runtime::SemanticScopeSubject player{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            countryType.value, country.value, {}};
        const runtime::SemanticScopeSubject world{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
            worldType.value, worldId, {}};
        adapter::NativeInteractionBinding::Subjects subjects{{"player", player}, {"subject", player}, {"world", world}};
        if (tag == "ENG")
        {
            subjects["action_source"] = {player.kind, player.type, countriesToCheck.at("GER").value, {}};
            subjects["action_recipient"] = player;
        }
        const auto publishStarted = elapsed();
        std::vector<std::string> publishedInteractions;
        for (const auto& [name, binding] : interactions)
        {
            if (binding.Publish(session.Runtime(), subjects, data, policy, localize, message)) publishedInteractions.push_back(name);
            else { std::cerr << "ASSEMBLY_INTERACTION_FAILED " << tag << ' ' << name << ": " << message << '\n'; ++validationFailures; }
        }
        const auto publishSeconds = elapsed() - publishStarted;
        std::cout << "ASSEMBLY_TAG " << tag << " known=" << known << " explicit_missing=" << missing
            << " countries=" << countryCount << " bookmarks=" << bookmarkCount << std::endl;
        if (!data.ResolveBool("economy.can_convoy") || !data.ResolveBool("economy.can_escort"))
        { std::cerr << "ASSEMBLY_PRODUCTION_GATE_FAILED " << tag << '\n'; ++validationFailures; }
        const auto currentPlayer = readings.Subjects().find("player");
        if (currentPlayer == readings.Subjects().end() || currentPlayer->second.id != country.value) return 38;
        designer.Publish(session.Runtime().Query(), session.Catalog(), {{"player", {kernel::QuerySubjectKind::Entity, currentPlayer->second.id}}},
            data, policy, {}, &session.StaticDefinitions());
        const auto* designs = data.FindList("division.catalog");
        if (!designs || designs->items.empty() || data.ResolveNumber("division.maximum") <= 0)
        {
            for (const auto& [name, result] : designer.Results())
                if (!result) std::cerr << "ASSEMBLY_DESIGN_QUERY_FAILED " << tag << ' ' << name << ": " << result.message << '\n';
            std::cerr << "ASSEMBLY_DESIGN_ROWS_FAILED " << tag << '\n'; ++validationFailures;
        }
        else
        {
            const auto findUnit = [](const presentation::gui::GuiListModel* rows, std::string_view key)
                -> const presentation::gui::GuiListItem* {
                if (!rows) return nullptr;
                for (const auto& item : rows->items)
                    if (const auto* name = std::get_if<std::string>(item.Find("key")); name && *name == key) return &item;
                return nullptr;
            };
            const auto* militia = findUnit(designs, "militia_brigade");
            const auto* remaining = militia ? std::get_if<std::int64_t>(militia->Find("remaining")) : nullptr;
            const auto* unlocks = data.FindList("division.catalog.unlocks");
            if (!remaining || *remaining != -1 || !unlocks
                || (findUnit(unlocks, "chi_star_destroyer") != nullptr) != (tag == "CHI")
                || (findUnit(unlocks, "imperial_brigade") != nullptr) != (tag == "JAP")
                || (findUnit(unlocks, "gurkha_brigade") != nullptr) != (tag == "ENG"))
            { std::cerr << "ASSEMBLY_DESIGN_ELIGIBILITY_FAILED " << tag << '\n'; ++validationFailures; }
            else std::cout << "ASSEMBLY_DESIGNS " << tag << " rows=" << designs->items.size()
                << " maximum=" << data.ResolveNumber("division.maximum") << " restricted_unlocks=exact" << std::endl;
        }
        const auto queueCount = data.FindList("build_queue") ? data.FindList("build_queue")->items.size() : 0;
        presentation::gui::GuiActionContext order;
        order.action = "economy.build_convoy";
        order.phase = "click";
        const adapter::GuiCommandRouter::Subjects commandSubjects;
        const auto ordered = commands.Dispatch(order, commandSubjects, local, readings, &session.Runtime(), commandPolicy,
            [&](const std::string& operation, const presentation::gui::GuiActionContext&, std::string& error) {
                if (operation != "refresh") { error = "unexpected host operation in world acceptance"; return false; }
                readings.Publish(session.Runtime().Query(), session.Catalog(), aliases, data, policy, {}, &session.StaticDefinitions());
                return true;
            });
        if (!ordered.succeeded)
        { std::cerr << "ASSEMBLY_COMMAND_FAILED " << tag << ' ' << order.action << ": " << ordered.message << '\n'; ++validationFailures; }
        readings.Publish(session.Runtime().Query(), session.Catalog(), aliases, data, policy, {}, &session.StaticDefinitions());
        const auto* afterQueue = data.FindList("build_queue");
        if (!afterQueue || afterQueue->items.size() != queueCount + 1)
        { std::cerr << "ASSEMBLY_QUEUE_FAILED " << tag << '\n'; ++validationFailures; }
        const auto submitStarted = elapsed();
        assembly_interaction::ReloadCheck interactionRestored;
        assembly_interaction::Check check{session.Runtime(), policy, data, subjects, guiAssets.Interpreter(), conditions, localize, text};
        if (tag == "SOV")
        {
            if (!assembly_interaction::CheckEventOptions(check, interactions, commandPolicy, message))
            { std::cerr << "ASSEMBLY_EVENT_OPTIONS_FAILED " << tag << ": " << message << '\n'; ++validationFailures; }
            else std::cout << "ASSEMBLY_EVENT_OPTIONS scope=ok last_row=ok pending_reload=ok mismatch=blocked" << std::endl;
        }
        for (const auto& name : publishedInteractions)
            if (!check.Published(name, interactions.at(name), tag, interactionRestored, message))
            { std::cerr << "ASSEMBLY_INTERACTION_FAILED " << tag << ' ' << name << ": " << message << '\n'; ++validationFailures; }
        const auto interactionSeconds = publishSeconds + elapsed() - submitStarted;
        const auto reloadStarted = elapsed();
        if (!persistence::RuntimePersistenceService{}.Load(session.Runtime(), opening)) return 35;
        std::vector<std::uint8_t> restored;
        if (!persistence::RuntimePersistenceService{}.Save(session.Runtime(), restored) || restored != opening) return 36;
        if (interactionRestored)
        {
            if (!interactionRestored(session.Runtime()))
            { std::cerr << "ASSEMBLY_INTERACTION_RELOAD_FAILED " << tag << '\n'; ++validationFailures; }
            else std::cout << "ASSEMBLY_INTERACTION " << tag << " reload=exact publish_submit_seconds=" << interactionSeconds
                << " shared_reload_seconds=" << elapsed() - reloadStarted << std::endl;
        }
        std::cout << "ASSEMBLY_COMMAND " << tag << " order_convoy=" << (ordered.succeeded ? "committed" : "failed") << " reload=exact" << std::endl;
        ++verified;
    }
    catch (const std::exception& error)
    {
        std::cerr << "ASSEMBLY_COUNTRY_FAILED " << tag << ": " << error.what() << std::endl;
        return 53;
    }
    std::cout << "ASSEMBLY_OPENING_DEFAULTS missing_history=" << missingHistory << " missing_oob=" << missingOob
              << " missing_file=" << missingOob - noOobSelector << " no_selector=" << noOobSelector
              << " excluded_by_ownership=" << skippedOob
              << " inactive_cabinets=" << inactiveCabinets << " inactive_posts=" << inactivePosts
        << " occupied=" << occupiedPosts << " vacant=" << vacantPosts << " changes=" << replacements << std::endl;
    if (occupiedPosts + vacantPosts != 10 * activeCount || !replacements) return 54;
    if (!lobbyPassed) return 62;
    if (!plansPassed) return 56;
    if (!iconsPassed) return 59;
    if (!frontsPassed) return 60;
    if (!templatePassed) return 55;
    if (!operationsPassed) return 57;
    std::cout << "ASSEMBLY_COVERAGE registered=" << countriesToCheck.size() << " active=" << activeCount
        << " inactive=" << countriesToCheck.size() - activeCount << " command_samples=" << verified << std::endl;
    for (const auto& [key, missing] : missingByField)
    {
        std::cout << "ASSEMBLY_MISSING " << key << " count=" << missing.size();
        for (const auto& tag : missing) std::cout << ' ' << tag;
        std::cout << std::endl;
    }
    if (verified != commandSamples.size() || politicsVerified.size() != 3) return 29;
    std::vector<std::uint8_t> saved;
    if (!persistence::RuntimePersistenceService{}.Save(session.Runtime(), saved)
        || !persistence::RuntimePersistenceService{}.Load(session.Runtime(), saved)) return 30;
    std::vector<std::uint8_t> reloaded;
    if (!persistence::RuntimePersistenceService{}.Save(session.Runtime(), reloaded) || saved != reloaded) return 31;
    const auto builder = countriesToCheck.at("SOV");
    kernel::EntityId deliverySite{};
    for (const auto edgeId : session.Runtime().Query().Relations().Outgoing(
        kernel::StableRelationTypeId("dillen.country.owns_region"), builder))
    {
        const auto* edge = session.Runtime().Query().Relations().Find(edgeId);
        const auto* source = session.Runtime().Query().Components().FindField(edge->target, geographyType, *sourceSlot);
        if (source && std::get<std::int64_t>(source->data) == 3715) deliverySite = edge->target;
    }
    if (!deliverySite.value || !CheckAssemblyBuildingDelivery(session, builder, deliverySite, worldId, commandPolicy))
    { std::cerr << "ASSEMBLY_BUILDING_FAILED\n"; return 38; }
    const auto* catalog = &session.Catalog();
    options.nativeStateDate = parser::NativeStateDate{1933, 1, 1};
    if (options.worldClock) options.worldClock->initialDate = {1933, 1, 1, 0};
    options.pauseAfterInitialProgram = declaration.previewUntil;
    if (!session.StartPrepared(prepared, options, report) || &session.Catalog() != catalog) return failed();
    if (validationFailures)
    { std::cerr << "ASSEMBLY_VALIDATION_FAILED count=" << validationFailures << " seconds=" << elapsed() << std::endl; return 37; }
    std::cout << (countriesOnly ? "ASSEMBLY_COUNTRIES_PASSED" : "ASSEMBLY_PASSED")
        << " tags=" << countriesToCheck.size() << " active=" << activeCount
        << " command_samples=" << verified << " save_bytes=" << saved.size()
        << " shared_catalog=yes seconds=" << elapsed() << std::endl;
    return 0;
}

}
