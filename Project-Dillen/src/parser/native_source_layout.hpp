#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "diagnostic.hpp"
#include "parser_registry.hpp"
#include "syntax_document.hpp"
#include "syntax_parser.hpp"
#include "template_registry.hpp"

namespace dillen::parser {

enum class NativeSourceMode
{
    Document,
    Tokens,
    DocumentOrTokens
};

enum class NativeInteractionFieldRole
{
    Data,
    Predicate,
    Effect,
    Choice
};

enum class NativePredicateKind
{
    Atom,
    All,
    Any,
    Not
};

struct NativePredicate
{
    NativePredicateKind kind = NativePredicateKind::Atom;
    const syntax::Entry* entry = nullptr;
    std::vector<NativePredicate> children;
};

struct NativeInteractionLayout
{
    std::vector<std::string> itemPath;
    std::string identityField;
    bool identityFromKey = false;
    std::vector<std::string> predicateFields;
    std::vector<std::string> effectFields;
    std::vector<std::string> choiceFields;
    std::string logicalAll;
    std::string logicalAny;
    std::string logicalNot;
    bool caseInsensitive = false;
    bool requireRole = false;
};

struct NativeSourceBinding
{
    std::string name;
    std::string pattern;
    std::string contentType;
    int priority = 0;
    NativeSourceMode mode = NativeSourceMode::Document;
    std::vector<NativeInteractionLayout> interactions;
    SourceSpan declarationSpan;
};

struct NativeInteractionField
{
    NativeInteractionFieldRole role = NativeInteractionFieldRole::Data;
    const syntax::Entry* entry = nullptr;
    std::optional<NativePredicate> predicate;
};

struct NativeInteraction
{
    std::string identity;
    const syntax::Entry* entry = nullptr;
    std::vector<NativeInteractionField> fields;
};

struct NativeSourceDocument
{
    NativeSourceDocument() = default;
    NativeSourceDocument(const NativeSourceDocument&) = delete;
    NativeSourceDocument& operator=(const NativeSourceDocument&) = delete;
    NativeSourceDocument(NativeSourceDocument&&) = delete;
    NativeSourceDocument& operator=(NativeSourceDocument&&) = delete;

    SourceBuffer source;
    std::string bindingName;
    std::string contentType;
    syntax::Document syntax;
    bool structured = false;
    std::vector<syntax::Diagnostic> structuralIssues;
    std::vector<NativeInteraction> interactions;
};

inline constexpr TemplateId kSourceLayoutTemplate =
    0x44494C4C454E5001ULL;
inline constexpr ParserId kSourceLayoutParser =
    0x44494C4C454E5002ULL;
inline constexpr DefinitionTypeId kSourceLayoutDocumentType =
    0x44494C4C454E5003ULL;

bool RegisterSourceLayoutFrontend(
    TemplateRegistry& templates,
    ParserRegistry& parsers
);

bool RegisterNativeSourceBindings(
    const std::vector<NativeSourceBinding>& bindings,
    TemplateRegistry& templates,
    ParserRegistry& parsers,
    DiagnosticBag& diagnostics
);

}
