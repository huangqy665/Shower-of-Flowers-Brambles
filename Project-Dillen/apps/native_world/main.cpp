#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <cstdlib>
#include <chrono>
#include <iomanip>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <psapi.h>
#endif

#include "../native_world_session.hpp"
#include "cli_inspector.hpp"
#include "execution_profile.hpp"

namespace {

using namespace dillen;

std::string ProfileEnvironment(const char* name)
{
#ifdef _WIN32
    const DWORD length = GetEnvironmentVariableA(name, nullptr, 0);
    if (length == 0) return {};
    std::string value(length, '\0');
    const DWORD copied = GetEnvironmentVariableA(name, value.data(), length);
    if (copied == 0 || copied >= length) return {};
    value.resize(copied);
    return value;
#else
    const char* value = std::getenv(name);
    return value ? std::string(value) : std::string{};
#endif
}

template <typename Type>
const Type* Member(const kernel::MechanismValue::Object& object, const std::string& key)
{
    const auto found = object.find(key);
    return found == object.end() ? nullptr : std::get_if<Type>(&found->second.data);
}

void PrintCoverage(const host::StandaloneSession& session, const std::string& filter)
{
    using Value = kernel::MechanismValue;
    const auto type = kernel::StableComponentTypeId("dillen.source.initialization");
    const auto slot = session.Catalog().ResolveComponentFieldSlot(type, 1, "history");
    if (!slot) return;
    std::map<std::string, std::size_t> counts;
    const auto& query = session.Runtime().Query();
    for (const auto& item : query.Components().All())
    {
        const auto& component = item.second;
        if (component.type != type) continue;
        const auto invalid = [&]()
        {
            ++counts["invalid_provenance"];
            if (filter == "all" || filter == "invalid_provenance")
                std::cout << "entity=" << component.owner.value << " invalid_provenance\n";
        };
        if (slot->value >= component.values.size()) { invalid(); continue; }
        const auto* metadata = std::get_if<Value::Object>(&component.values[slot->value].data);
        if (!metadata) { invalid(); continue; }
        if (metadata->empty())
        {
            ++counts["no_history"];
            if (filter == "all" || filter == "no_history") std::cout << "entity=" << component.owner.value << " no_history\n";
            continue;
        }
        const auto* fields = Member<Value::Object>(*metadata, "fields");
        const auto* path = Member<std::string>(*metadata, "path");
        if (!fields || !path) { invalid(); continue; }
        for (const auto& field : *fields)
        {
            const auto* origin = std::get_if<Value::Object>(&field.second.data);
            const auto* status = origin ? Member<std::string>(*origin, "status") : nullptr;
            if (!status) { invalid(); continue; }
            ++counts[*status];
            if (!filter.empty() && (filter == "all" || *status == filter))
            {
                std::cout << *path;
                if (const auto* line = Member<std::int64_t>(*origin, "line")) std::cout << ':' << *line;
                std::cout << " entity=" << component.owner.value << ' ' << field.first << ' ' << *status;
                if (const auto* identity = Member<std::string>(*origin, "identity")) std::cout << " target=" << *identity;
                std::cout << '\n';
            }
        }
    }
    std::cout << "Initialization coverage (not current-value provenance):\n";
    for (const auto& count : counts) std::cout << "  " << count.first << '=' << count.second << '\n';
}

bool InspectForces(const host::StandaloneSession& session, const std::string& tag)
{
    const auto country = kernel::StableEntityId(kernel::StableEntityDefinitionId(
        kernel::StableEntityTypeId("dillen.country"), "dillen.country." + tag));
    const auto& query = session.Runtime().Query();
    if (!query.Entities().Find(country)) return false;
    const auto type = kernel::StableComponentTypeId("dillen.force.node");
    const auto kindSlot = session.Catalog().ResolveComponentFieldSlot(type, 1, "kind");
    const auto provenanceType = kernel::StableComponentTypeId("dillen.source.initialization");
    const auto provenanceSlot = session.Catalog().ResolveComponentFieldSlot(provenanceType, 1, "history");
    if (!kindSlot || !provenanceSlot) return false;
    const auto& owned = query.Relations().Outgoing(kernel::StableRelationTypeId("dillen.country.force_node"), country);
    std::map<std::string, std::size_t> counts;
    std::cout << "force_nodes country=" << tag << " nodes=" << owned.size() << '\n';
    for (const auto relation : owned)
    {
        const auto* edge = query.Relations().Find(relation);
        const auto* node = edge ? query.Components().Find(edge->target, type) : nullptr;
        if (!node) return false;
        const auto* kind = std::get_if<std::string>(&node->values[kindSlot->value].data);
        if (!kind) return false;
        ++counts[*kind];
        if (*kind == "manifest")
        {
            const auto* origin = query.Components().Find(edge->target, provenanceType);
            const auto* metadata = origin ? std::get_if<kernel::MechanismValue::Object>(&origin->values[provenanceSlot->value].data) : nullptr;
            const auto* path = metadata ? Member<std::string>(*metadata, "path") : nullptr;
            if (!path) return false;
            std::cout << "  manifest entity=" << edge->target.value << " source=" << *path << '\n';
        }
    }
    for (const auto& count : counts) std::cout << "  " << count.first << '=' << count.second << '\n';
    if (owned.empty()) std::cout << "  No assembled source; this does not mean an empty force. Check country initialization coverage.\n";
    return true;
}

bool InspectEntity(host::StandaloneSession& session, host::CliInspector& inspector,
    const std::string& kind, const std::string& identity)
{
    const std::string typeName = kind == "province" ? "dillen.map.region" : kind == "area" ? "dillen.map.area"
        : kind == "world" ? "dillen.world.state" : "dillen." + kind;
    const std::string prefix = kind == "province" ? "dillen.map.region_" : kind == "world" ? "dillen.world." : typeName + ".";
    const auto definition = kernel::StableEntityDefinitionId(kernel::StableEntityTypeId(typeName), prefix + identity);
    auto entity = kernel::StableEntityId(definition);
    const auto& query = session.Runtime().Query();
    if (kind == "area")
    {
        const auto component = kernel::StableComponentTypeId("dillen.map.area.identity");
        const auto slot = session.Catalog().ResolveComponentFieldSlot(component, 1, "source_key");
        if (slot)
            for (const auto owner : query.Components().FindOwners(component))
            {
                const auto* record = query.Components().Find(owner, component);
                if (!record || slot->value >= record->values.size()) continue;
                const auto* key = std::get_if<std::string>(&record->values[slot->value].data);
                if (key && kernel::NormalizeMechanismSymbol(*key) == kernel::NormalizeMechanismSymbol(identity))
                {
                    entity = owner;
                    break;
                }
            }
    }
    if (!query.Entities().Find(entity))
    {
        std::cerr << "No registered " << kind << " identity: " << identity << '\n';
        return false;
    }
    inspector.ExecuteLine("show entity " + std::to_string(entity.value), std::cout, std::cerr);
    for (const auto component : query.Components().FindTypes(entity))
    {
        inspector.ExecuteLine("show component " + std::to_string(entity.value) + " " + std::to_string(component.value), std::cout, std::cerr);
        const auto* record = query.Components().Find(entity, component);
        if (!record) continue;
        for (const auto& value : record->values)
        {
            const auto* reference = std::get_if<kernel::MechanismReference>(&value.data);
            if (reference && reference->kind == kernel::MechanismReferenceKind::StaticDefinition)
            {
                if (!inspector.ExecuteLine("show static " + std::to_string(reference->value), std::cout, std::cerr).success) return false;
                if (const auto* original = session.StaticDefinitions().Find(kernel::StaticDefinitionId{reference->value}))
                    std::cout << "static_source=" << original->source.virtualPath << ':' << original->source.line << '\n';
            }
        }
    }
    for (const auto& item : query.Relations().All())
    {
        const auto& relation = item.second;
        if (relation.source != entity && relation.target != entity) continue;
        std::cout << "relation=" << session.Catalog().Describe(relation.type)
            << " source=" << relation.source.value << " target=" << relation.target.value << '\n';
    }
    if (kind == "area")
        std::cout << "area=" << identity << " members=" << query.Relations().Outgoing(
            kernel::StableRelationTypeId("dillen.map.area.member"), entity).size() << '\n';
    return true;
}

bool PrintClock(const host::StandaloneSession& session)
{
    host::WorldClockReading reading;
    std::string message;
    if (!host::ReadWorldClock(session.Runtime(), apps::NativeWorldClockBinding(), reading, message))
    {
        std::cerr << message << '\n';
        return false;
    }
    std::cout << "clock=" << reading.date.year << '.' << reading.date.month << '.' << reading.date.day
        << " hour=" << reading.date.unit << " tick=" << reading.tick << " calendar=" << reading.calendar.value << '\n';
    return true;
}

}

int main(int argumentCount, char** arguments)
{
    if (argumentCount < 3 || argumentCount > 5)
    {
        std::cerr << "usage: dillen_native_world <Dillen-Game path> <year.month.day> [commands-file | --profile-startup [commands-file]]\n";
        return 2;
    }
    dillen::parser::NativeStateDate date;
    if (!dillen::apps::ParseNativeWorldDate(arguments[2], date))
    {
        std::cerr << "Invalid explicit initialization date\n";
        return 2;
    }
    dillen::host::StandaloneSession session;
    dillen::host::StandaloneSessionReport report;
    const bool profileStartup = argumentCount >= 4 && std::string(arguments[3]) == "--profile-startup";
    runtime::ExecutionProfileSink executionSink;
#ifdef _WIN32
    const bool profileExecution = GetEnvironmentVariableA("DILLEN_PROFILE_EXECUTION", nullptr, 0) != 0;
#else
    const bool profileExecution = std::getenv("DILLEN_PROFILE_EXECUTION") != nullptr;
#endif
    if (profileStartup && profileExecution)
    {
        executionSink = [](const runtime::ExecutionProfileRecord& record) {
            std::uint64_t privateBytes = 0, workingSetBytes = 0;
#ifdef _WIN32
            PROCESS_MEMORY_COUNTERS_EX memory{};
            memory.cb = sizeof(memory);
            if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)))
            {
                privateBytes = memory.PrivateUsage;
                workingSetBytes = memory.WorkingSetSize;
            }
#endif
            std::cout << "EXECUTION_PROFILE stage=" << record.stage
                << " edge=" << (record.begin ? "begin" : "end")
                << " id=" << record.sequence << " parent=" << record.parent
                << " subject=" << record.subject << " elapsed_us=" << record.elapsedMicroseconds
                << " private_bytes=" << privateBytes << " working_set_bytes=" << workingSetBytes
                << " commands=" << record.commands << " payload_values=" << record.payloadValues
                << " payload_logical_bytes=" << record.payloadLogicalBytes
                << " command_storage_bytes=" << record.commandStorageBytes
                << " changes=" << record.changes << std::endl;
        };
    }
    runtime::ExecutionProfileSession executionProfile(std::move(executionSink));
    runtime::SemanticProfileSink semanticSink;
    if (profileStartup && !ProfileEnvironment("DILLEN_PROFILE_SEMANTIC").empty())
        semanticSink = [&session](const runtime::SemanticProfileRecord& record) {
            if (record.overflow)
            {
                std::cout << "SEMANTIC_PROFILE truncated_calls=" << record.calls << '\n';
                return;
            }
            const auto* source = session.AuthoringSourceMap().FindDocument(record.source.begin.source);
            std::cout << "SEMANTIC_PROFILE stage="
                << (record.stage == runtime::SemanticProfileStage::Expression ? "expression"
                    : record.stage == runtime::SemanticProfileStage::Scope ? "scope" : "block")
                << " parent=" << record.parent << " source=" << record.source.begin.source
                << " path=" << std::quoted(source ? source->canonicalPath : std::string{})
                << " line=" << record.source.begin.line << " column=" << record.source.begin.column
                << " offset=" << record.source.begin.offset << " kind=" << record.kind
                << " calls=" << record.calls << " inclusive_ns=" << record.inclusiveNanoseconds
                << " self_ns=" << record.selfNanoseconds << " items=" << record.items
                << " max_items=" << record.maximumItems << " cache_hits=" << record.cacheHits << '\n';
        };
    runtime::SemanticProfileSession semanticProfile(std::move(semanticSink));
    if (argumentCount == 5 && !profileStartup)
    {
        std::cerr << "A second optional argument requires --profile-startup\n";
        return 2;
    }
    const char* commandsPath = argumentCount == 5 ? arguments[4]
        : argumentCount == 4 && !profileStartup ? arguments[3] : nullptr;
    auto config = dillen::apps::NativeWorldSessionConfig(arguments[1], date, false);
    if (profileStartup)
    {
        config.eventRetention = runtime::WorldEventRetention::DispatchOnly;
        config.memoryProfileProgram = ProfileEnvironment("DILLEN_PROFILE_OWNER_PROGRAM");
        config.memoryProfile = [](const std::string& record) {
            std::cout << "STARTUP_OWNER " << record << std::endl;
        };
        config.progress = [started = std::chrono::steady_clock::now()](const std::string& phase) {
            std::uint64_t privateBytes = 0, workingSetBytes = 0;
#ifdef _WIN32
            PROCESS_MEMORY_COUNTERS_EX memory{};
            memory.cb = sizeof(memory);
            if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)))
            {
                privateBytes = memory.PrivateUsage;
                workingSetBytes = memory.WorkingSetSize;
            }
#endif
            const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - started).count();
            std::cout << "WORLD_LOAD " << phase << '\n'
                << "STARTUP_MEMORY elapsed_us=" << elapsed << " private_bytes=" << privateBytes
                << " working_set_bytes=" << workingSetBytes << " phase=" << phase << std::endl;
        };
    }
    std::cout << "Loading native world at " << date.year << '.' << date.month << '.' << date.day << "...\n" << std::flush;
    if (!session.Start(config, report))
    {
        std::cerr << report.message << '\n';
        for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
        return 1;
    }
    if (profileStartup)
    {
        config.progress("session_ready");
        host::ProfileWorldMemory(session.World(), session.Catalog(), "session_ready", config.memoryProfile);
        host::ProfileNativeSourceMemory(session.NativeSources(), session.AuthoringSourceMap(), config.memoryProfile);
        std::cout << "WORLD_STARTUP_PROFILE passed\n";
        if (!commandsPath) return 0;
        std::cout << "WORLD_LOAD profile_commands" << std::endl;
    }
    for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
    dillen::host::CliInspector inspector(session.Runtime(), session.Catalog());
    inspector.PrintStatus(std::cout);
    std::cout << "commanders=" << session.Runtime().Query().Entities().FindByType(
        kernel::StableEntityTypeId("dillen.commander")).size()
        << " force_commander_relations=" << session.Runtime().Query().Relations().FindByType(
            kernel::StableRelationTypeId("dillen.force.commander")).size() << '\n';
    PrintCoverage(session, "");
    std::cout << "country <tag> | province <id> | area <name> | person <id> | commander <id> | forces <tag> | world | coverage [missing|unresolved|unbound|no_history|invalid_provenance|all]\n";
    inspector.PrintHelp(std::cout);
    std::cout << "clock | tick [count]: explicit logical hours; no wall-clock loop\n";
    std::ifstream commandFile;
    if (commandsPath)
    {
        commandFile.open(commandsPath);
        if (!commandFile) { std::cerr << "Could not open commands file\n"; return 2; }
    }
    std::istream& input = commandsPath ? static_cast<std::istream&>(commandFile) : std::cin;
    bool success = true;
    std::string line;
    while (true)
    {
        if (argumentCount == 3) std::cout << "world> " << std::flush;
        if (!std::getline(input, line)) break;
        std::istringstream tokens(line);
        std::string command, value, extra;
        tokens >> command;
        if (command == "clock")
        {
            if ((tokens >> extra) || !PrintClock(session)) success = false;
        }
        else if (command == "tick")
        {
            std::uint64_t count = 1, completed = 0;
            tokens >> value;
            std::string message;
            if ((tokens >> extra) || (!value.empty() && !apps::ParseNativeTickCount(value, count)))
            {
                std::cerr << "tick expects a count from 1 to 1000000\n";
                success = false;
            }
            else if (!host::AdvanceWorldClock(session.Runtime(), apps::NativeWorldClockBinding(), count, completed, message))
            {
                std::cerr << message << " completed_ticks=" << completed << '\n';
                success = false;
            }
            else if (!PrintClock(session)) success = false;
        }
        else if (command == "coverage")
        {
            tokens >> value;
            if ((tokens >> extra) || (!value.empty() && value != "missing" && value != "unresolved"
                    && value != "unbound" && value != "no_history" && value != "invalid_provenance" && value != "all"))
            {
                std::cerr << "Invalid coverage filter\n";
                success = false;
                continue;
            }
            PrintCoverage(session, value);
        }
        else if (command == "world")
        {
            if ((tokens >> extra) || !InspectEntity(session, inspector, "world", "initial_state")) success = false;
            else
            {
                std::cout << "world_context_programs=" << session.Catalog().ContextProgramCount() << '\n';
                std::size_t modifierCount = 0;
                for (const auto& definition : session.Catalog().StaticDefinitions())
                    if (definition.type == kernel::StableStaticDefinitionTypeId("dillen.event_modifier.definition")) ++modifierCount;
                std::cout << "event_modifier_definitions=" << modifierCount << '\n';
            }
        }
        else if (command == "forces")
        {
            if (!(tokens >> value) || (tokens >> extra) || !InspectForces(session, value)) success = false;
        }
        else if (command == "country" || command == "province" || command == "area" || command == "person" || command == "commander")
        {
            if (!(tokens >> value) || (tokens >> extra)) { success = false; continue; }
            if (!InspectEntity(session, inspector, command, value)) success = false;
        }
        else
        {
            const auto result = inspector.ExecuteLine(line, std::cout, std::cerr);
            if (!result.success) success = false;
            if (result.disposition == dillen::host::CliCommandDisposition::Exit) break;
        }
    }
    return success ? 0 : 1;
}
