#include "session_declaration.hpp"

#include <set>
#include <utility>

#include "language_syntax.hpp"

namespace dillen::authoring {
namespace {

bool Strings(const frontend::SyntaxNode& node, std::string_view key,
    std::vector<std::string>& output, parser::ParserCursor& cursor)
{
    for (const auto index : frontend::FindAll(node, key))
    {
        parser::Token token;
        if (!frontend::RequireScalar(&node.values[index], cursor, key, token)) return false;
        output.emplace_back(token.text);
    }
    return true;
}

bool Ruleset(const frontend::SyntaxNode& node, SessionRulesetDeclaration& output,
    parser::ParserCursor& cursor)
{
    return frontend::RejectUnknown(node, {"name", "version"}, cursor, "session ruleset")
        && frontend::ReadStringProperty(node, "name", cursor, output.name)
        && frontend::ReadUInt32Property(node, "version", cursor, output.version)
        && !output.name.empty() && output.version != 0;
}

}

bool BindSessionDeclaration(const frontend::LanguageDocumentPtr& document,
    SessionDeclaration& output, parser::DiagnosticBag& diagnostics)
{
    output = {};
    if (!document) { diagnostics.Error("session.invalid", "Missing language document"); return false; }
    parser::ParserCursor cursor(std::shared_ptr<const syntax::Document>(document, &document->syntax), diagnostics, document->valid);
    frontend::ParsedRoot parsed;
    if (!document->valid || !frontend::ParseRoot(cursor, parsed) || !cursor.AtEnd()
        || parsed.keyword.text != "session"
        || !frontend::RejectUnknown(parsed.body, {"root", "extension", "source", "clock", "openings",
            "preview_until", "require_native_binding", "retain_all_sources", "retain_events"}, cursor, "session"))
    {
        diagnostics.Error("session.invalid", "Expected one session declaration", parsed.body.span);
        return false;
    }
    SessionDeclaration result;
    result.sourceSpan = parsed.body.span;
    const auto* root = frontend::FindUnique(parsed.body, "root", cursor, true);
    if (!root || !Ruleset(*root, result.root, cursor)) return false;
    for (const auto index : frontend::FindAll(parsed.body, "extension"))
    {
        SessionRulesetDeclaration extension;
        if (!Ruleset(parsed.body.values[index], extension, cursor)) return false;
        result.extensions.push_back(std::move(extension));
    }
    std::set<std::string> names;
    for (const auto index : frontend::FindAll(parsed.body, "source"))
    {
        const auto& node = parsed.body.values[index];
        SessionSourceDeclaration source;
        if (!frontend::RejectUnknown(node, {"name", "path", "priority", "virtual_prefix", "include", "replace"}, cursor, "session source")
            || !frontend::ReadStringProperty(node, "name", cursor, source.name)
            || !frontend::ReadStringProperty(node, "path", cursor, source.path)
            || !frontend::ReadInt32Property(node, "priority", cursor, source.priority, false)
            || !frontend::ReadStringProperty(node, "virtual_prefix", cursor, source.virtualPrefix, false)
            || !Strings(node, "include", source.includes, cursor)
            || !Strings(node, "replace", source.replaces, cursor)) return false;
        if (source.name.empty() || source.path.empty() || !names.insert(source.name).second)
        {
            diagnostics.Error("session.source", "Source needs a unique name and a path", node.span);
            return false;
        }
        result.sources.push_back(std::move(source));
    }
    if (result.sources.empty())
    {
        diagnostics.Error("session.sources", "Session needs at least one source", parsed.body.span);
        return false;
    }
    if (const auto* node = frontend::FindUnique(parsed.body, "clock", cursor, false))
    {
        SessionClockDeclaration clock;
        if (!frontend::RejectUnknown(*node, {"entity_type", "entity", "component", "version", "calendar", "origin_units",
                "origin_tick", "initialized", "units_per_day", "units_per_tick", "month_lengths"}, cursor, "session clock")
            || !frontend::ReadStringProperty(*node, "entity_type", cursor, clock.entityType)
            || !frontend::ReadStringProperty(*node, "entity", cursor, clock.entityDefinition)
            || !frontend::ReadStringProperty(*node, "component", cursor, clock.component)
            || !frontend::ReadUInt32Property(*node, "version", cursor, clock.version)
            || !frontend::ReadStringProperty(*node, "calendar", cursor, clock.calendar)
            || !frontend::ReadStringProperty(*node, "origin_units", cursor, clock.originUnits)
            || !frontend::ReadStringProperty(*node, "origin_tick", cursor, clock.originTick)
            || !frontend::ReadStringProperty(*node, "initialized", cursor, clock.initialized)
            || !frontend::ReadStringProperty(*node, "units_per_day", cursor, clock.unitsPerDay)
            || !frontend::ReadStringProperty(*node, "units_per_tick", cursor, clock.unitsPerTick)
            || !frontend::ReadStringProperty(*node, "month_lengths", cursor, clock.monthLengths)
            || clock.version == 0) return false;
        result.clock = std::move(clock);
    }
    if (const auto* node = frontend::FindUnique(parsed.body, "openings", cursor, false))
    {
        SessionOpeningDeclaration openings;
        if (!frontend::RejectUnknown(*node, {"definition_type", "date_field"}, cursor, "session openings")
            || !frontend::ReadStringProperty(*node, "definition_type", cursor, openings.definitionType)
            || !frontend::ReadStringProperty(*node, "date_field", cursor, openings.dateField)) return false;
        result.openings = std::move(openings);
    }
    if (!frontend::ReadStringProperty(parsed.body, "preview_until", cursor, result.previewUntil, false)
        || !frontend::ReadBoolProperty(parsed.body, "require_native_binding", cursor, result.requireNativeBinding, false)
        || !frontend::ReadBoolProperty(parsed.body, "retain_all_sources", cursor, result.retainAllSources, false)
        || !frontend::ReadBoolProperty(parsed.body, "retain_events", cursor, result.retainEvents, false)
        || diagnostics.HasErrors()) return false;
    if (result.openings && (result.openings->definitionType.empty() || result.openings->dateField.empty()
        || !result.previewUntil.empty() || result.retainEvents || result.retainAllSources || result.requireNativeBinding))
    {
        diagnostics.Error("session.openings", "Openings require a definition type, a date field and complete detached worlds", parsed.body.span);
        return false;
    }
    output = std::move(result);
    return true;
}

}
