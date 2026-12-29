#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "language_document.hpp"

namespace dillen::authoring {

struct SessionSourceDeclaration
{
    std::string name, path, virtualPrefix;
    std::int32_t priority = 0;
    std::vector<std::string> includes, replaces;
};

struct SessionRulesetDeclaration
{
    std::string name;
    std::uint32_t version = 0;
};

struct SessionClockDeclaration
{
    std::string entityType, entityDefinition, component;
    std::uint32_t version = 1;
    std::string calendar, originUnits, originTick, initialized;
    std::string unitsPerDay, unitsPerTick, monthLengths;
};

struct SessionOpeningDeclaration
{
    std::string definitionType, dateField;
};

struct SessionDeclaration
{
    SessionRulesetDeclaration root;
    std::vector<SessionRulesetDeclaration> extensions;
    std::vector<SessionSourceDeclaration> sources;
    std::optional<SessionClockDeclaration> clock;
    std::optional<SessionOpeningDeclaration> openings;
    std::string previewUntil;
    bool requireNativeBinding = false;
    bool retainAllSources = false;
    bool retainEvents = false;
    source::SourceSpan sourceSpan;
};

bool BindSessionDeclaration(const frontend::LanguageDocumentPtr& document,
    SessionDeclaration& output, parser::DiagnosticBag& diagnostics);

}
