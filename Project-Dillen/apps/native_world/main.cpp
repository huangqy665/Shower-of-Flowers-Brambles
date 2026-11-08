#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>

#include "../native_world_session.hpp"
#include "cli_inspector.hpp"

namespace {

using namespace dillen;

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
    const std::string typeName = kind == "province" ? "dillen.map.region" : kind == "world" ? "dillen.world.state" : "dillen." + kind;
    const std::string prefix = kind == "province" ? "dillen.map.region_" : kind == "world" ? "dillen.world." : typeName + ".";
    const auto definition = kernel::StableEntityDefinitionId(kernel::StableEntityTypeId(typeName), prefix + identity);
    const auto entity = kernel::StableEntityId(definition);
    const auto& query = session.Runtime().Query();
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
                if (!inspector.ExecuteLine("show static " + std::to_string(reference->value), std::cout, std::cerr).success) return false;
        }
    }
    for (const auto& item : query.Relations().All())
    {
        const auto& relation = item.second;
        if (relation.source != entity && relation.target != entity) continue;
        std::cout << "relation=" << session.Catalog().Describe(relation.type)
            << " source=" << relation.source.value << " target=" << relation.target.value << '\n';
    }
    return true;
}

}

int main(int argumentCount, char** arguments)
{
    if (argumentCount < 3 || argumentCount > 4)
    {
        std::cerr << "usage: dillen_native_world <Dillen-Game path> <year.month.day> [commands-file]\n";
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
    std::cout << "Loading native world at " << date.year << '.' << date.month << '.' << date.day << "...\n" << std::flush;
    if (!session.Start(dillen::apps::NativeWorldSessionConfig(arguments[1], date, false), report))
    {
        std::cerr << report.message << '\n';
        for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
        return 1;
    }
    for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
    dillen::host::CliInspector inspector(session.Runtime(), session.Catalog());
    inspector.PrintStatus(std::cout);
    std::cout << "commanders=" << session.Runtime().Query().Entities().FindByType(
        kernel::StableEntityTypeId("dillen.commander")).size()
        << " force_commander_relations=" << session.Runtime().Query().Relations().FindByType(
            kernel::StableRelationTypeId("dillen.force.commander")).size() << '\n';
    PrintCoverage(session, "");
    std::cout << "country <tag> | province <id> | person <id> | commander <id> | forces <tag> | world | coverage [missing|unresolved|unbound|no_history|invalid_provenance|all]\n";
    inspector.PrintHelp(std::cout);
    std::ifstream commandFile;
    if (argumentCount == 4)
    {
        commandFile.open(arguments[3]);
        if (!commandFile) { std::cerr << "Could not open commands file\n"; return 2; }
    }
    std::istream& input = argumentCount == 4 ? static_cast<std::istream&>(commandFile) : std::cin;
    bool success = true;
    std::string line;
    while (true)
    {
        if (argumentCount == 3) std::cout << "world> " << std::flush;
        if (!std::getline(input, line)) break;
        std::istringstream tokens(line);
        std::string command, value, extra;
        tokens >> command;
        if (command == "coverage")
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
            else std::cout << "world_context_programs=" << session.Catalog().ContextProgramCount() << '\n';
        }
        else if (command == "forces")
        {
            if (!(tokens >> value) || (tokens >> extra) || !InspectForces(session, value)) success = false;
        }
        else if (command == "country" || command == "province" || command == "person" || command == "commander")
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
