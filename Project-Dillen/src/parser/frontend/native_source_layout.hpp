#pragma once

#include <cstdint>
#include <deque>
#include <memory>
#include <map>
#include <optional>
#include <string>
#include <string_view>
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
    DocumentOrTokens,
    Delimited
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
    struct ContextInput
    {
        std::string name;
        std::string kind;
        SourceSpan sourceSpan;
    };
    struct ContextRole
    {
        std::string name;
        std::string entityType;
        std::string cardinality;
        std::string missing;
        SourceSpan sourceSpan;
    };

    std::vector<std::string> itemPath;
    std::string identityField;
    std::string identityNamespace;
    std::vector<std::string> selectedIdentities;
    std::string choiceIdentityField;
    std::vector<std::string> commitPredicateFields;
    std::string unguardedInvocationField;
    std::string unguardedInvocationValue;
    std::string subjectEntityType;
    std::vector<ContextRole> contextRoles;
    std::vector<ContextInput> contextInputs;
    std::string subjectGuardComponent;
    std::string subjectGuardField;
    bool identityFromKey = false;
    std::vector<std::string> predicateFields;
    std::vector<std::string> emptyPredicateTrueFields;
    std::vector<std::string> missingPredicateTrueFields;
    std::vector<std::string> effectFields;
    std::vector<std::string> choiceFields;
    std::vector<std::string> choiceDataFields;
    std::string logicalAll;
    std::string logicalAny;
    std::string logicalNot;
    std::string logicalNone;
    bool caseInsensitive = false;
    bool requireRole = false;
};

struct NativeStateLayout
{
    struct Field
    {
        std::string sourceName;
        std::string componentName;
        std::string targetName;
        std::string member;
        std::string memberKind;
        std::string operation = "assign";
        std::optional<std::string> memberValue;
        std::string referenceKind;
        std::string referenceType;
        std::string referencePrefix;
        std::string identityComponent;
        std::string identityField;
        bool identityCaseInsensitive = false;
        bool reportMissingTarget = false;
        std::string recordDateMember;
        std::string recordValueMember;
        struct Replay
        {
            std::string contentType;
            std::vector<std::string> groups;
            std::string effect;
            std::string after;
        };
        std::shared_ptr<const Replay> replay;
    };

    struct Relation
    {
        std::string sourceName;
        std::string relationName;
        std::string direction;
        std::string operation;
        std::string entityType;
        std::string identityComponent;
        std::string identityField;
        bool caseInsensitive = false;
        bool reportMissingTarget = false;
    };

    std::string subjectEntityType;
    std::string identityComponent;
    std::string identityField;
    std::uint32_t identityPrefixBytes = 0;
    std::string identitySourceField;
    bool identityFilenameInteger = false;
    bool identityCaseInsensitive = false;
    bool baselineThenChronological = false;
    bool reportInvalidDates = false;
    std::string relationBaseline;
    std::string provenanceComponent;
    std::string provenanceField;
    std::vector<Field> fields;
    std::vector<Relation> relations;
    std::map<std::string, std::string> fieldAliases;
    std::string itemPath;
    bool identityFromKey = false;
    std::string timelineField;
    std::string recordDefinitionType;
    std::string recordDefinitionPrefix;
};

struct NativeStateDate
{
    std::uint32_t year = 0;
    std::uint32_t month = 0;
    std::uint32_t day = 0;
};

bool ParseNativeStateDate(std::string_view text, NativeStateDate& output);

struct NativeAssemblyLayout
{
    struct RuntimeRecords
    {
        std::string component;
        std::string target;
        std::string member;
        std::string items;
        std::string keyField;
        std::map<std::string, std::string> columns;
        std::map<std::string, std::string> itemColumns;
    };
    std::map<std::string, RuntimeRecords> runtimeRecords;
    std::string selectorBinding;
    std::string selectorField;
    std::string directory;
    std::string namePrefix;
    std::string kindField;
    std::string rootKind;
    std::string parentRelation;
    std::string subjectRelation;
    bool reportUnavailableSource = false;
    std::vector<std::string> nodes;
    std::map<std::string, std::uint32_t> components;
    NativeStateLayout state;
    SourceSpan declarationSpan;
};

constexpr bool IsValidNativeStateDate(NativeStateDate date) noexcept
{
    return date.year != 0 && date.month != 0 && date.day != 0;
}

struct NativeStateEntry
{
    const syntax::Entry* entry = nullptr;
    std::optional<NativeStateDate> date;
    bool invalidDate = false;
};

struct NativeStateTimeline
{
    std::string subjectKey;
    std::shared_ptr<const NativeStateLayout> layout;
    std::vector<NativeStateEntry> entries;
    SourceSpan sourceSpan;
};

struct NativeStateSelection
{
    std::vector<const NativeStateEntry*> undated;
    std::vector<const NativeStateEntry*> dated;
};

struct NativeLayoutSyntax
{
    std::shared_ptr<const SourceBuffer> source;
    syntax::Document document;
};

struct NativeOperatorLibraries;

struct NativeOperatorDeclaration
{
    std::string name;
    std::string role;
    std::map<std::string, std::string> properties;
    SourceSpan declarationSpan;
    std::shared_ptr<const NativeLayoutSyntax> syntaxOwner;
    std::map<std::string, std::string> argumentRoles;
    std::vector<std::vector<const syntax::Node*>> scopePaths;
    const syntax::Node* effectBody = nullptr;
    const syntax::Node* afterAssembly = nullptr;
    const syntax::Node* predicateBody = nullptr;
    std::shared_ptr<const NativeOperatorLibraries> effectLibraries;
};

using NativeOperatorTable = std::vector<NativeOperatorDeclaration>;
using NativeOperatorTableRef = std::shared_ptr<const NativeOperatorTable>;

struct NativeOperatorLibraries
{
    std::map<std::string, std::vector<NativeOperatorDeclaration>> declarations;
};

struct NativeDefinitionLayout
{
    std::map<std::string, std::string> properties;
    std::vector<std::map<std::string, std::string>> fields;
    SourceSpan declarationSpan;
};

struct NativeSourceBinding
{
    std::string name;
    std::string pattern;
    std::vector<std::string> patternAliases;
    std::string contentType;
    int priority = 0;
    NativeSourceMode mode = NativeSourceMode::Document;
    std::string textEncoding;
    std::string delimiter;
    std::string endRow;
    std::vector<NativeInteractionLayout> interactions;
    std::vector<NativeDefinitionLayout> definitions;
    std::optional<NativeStateLayout> state;
    std::optional<NativeAssemblyLayout> assembly;
    NativeOperatorTable operators;
    std::string operatorsFrom;
    SourceSpan operatorsFromSpan;
    bool reportUnavailableStructure = false;
    bool reportUnavailableInteraction = false;
    SourceSpan declarationSpan;

    void FreezeOperators();
    const NativeOperatorTableRef& SharedOperators() const noexcept;
    void FreezeStateLayout();
    const std::shared_ptr<const NativeStateLayout>& SharedStateLayout() const noexcept;

private:
    NativeOperatorTableRef sharedOperators_;
    std::shared_ptr<const NativeStateLayout> sharedStateLayout_;
};

struct NativeInteractionField
{
    NativeInteractionFieldRole role = NativeInteractionFieldRole::Data;
    const syntax::Entry* entry = nullptr;
    std::optional<NativePredicate> predicate;
};

struct NativeInteractionChoice
{
    std::string identity;
    bool identityValid = false;
    const syntax::Entry* entry = nullptr;
    std::vector<NativeInteractionField> fields;
};

struct NativeInteraction
{
    std::string identity;
    const syntax::Entry* entry = nullptr;
    std::vector<NativeInteractionField> fields;
    std::vector<NativeInteractionChoice> choices;
    std::vector<std::string> choiceDataFields;
    NativeInteractionLayout layout;
    std::string unavailableReason;
};

struct NativeSourceDocument
{
    NativeSourceDocument() = default;
    NativeSourceDocument(const NativeSourceDocument&) = delete;
    NativeSourceDocument& operator=(const NativeSourceDocument&) = delete;
    NativeSourceDocument(NativeSourceDocument&&) = delete;
    NativeSourceDocument& operator=(NativeSourceDocument&&) = delete;

    std::shared_ptr<const SourceBuffer> source;
    std::string decodedBytes;
    std::deque<std::string> delimitedStorage;
    std::string bindingName;
    std::string contentType;
    syntax::Document syntax;
    bool structured = false;
    std::vector<syntax::Diagnostic> structuralIssues;
    std::vector<NativeInteraction> interactions;
    std::vector<NativeDefinitionLayout> definitionLayouts;
    std::shared_ptr<const NativeStateLayout> stateLayout;
    std::optional<NativeStateTimeline> state;
    std::optional<NativeAssemblyLayout> assemblyLayout;
    std::vector<NativeStateTimeline> stateRecords;
    bool reportUnavailableStructure = false;
    NativeOperatorTableRef operatorTable;

    const NativeOperatorTable& Operators() const noexcept;
    const NativeOperatorTableRef& SharedOperators() const noexcept;
    void SetOperators(NativeOperatorTableRef operators) noexcept;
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

bool ResolveNativeSourceOperators(
    std::vector<NativeSourceBinding>& bindings,
    DiagnosticBag& diagnostics
);

NativePredicate BuildNativePredicate(
    const syntax::Entry& entry,
    const NativeInteractionLayout& layout,
    bool fieldRoot = false
);

std::optional<NativeStateSelection> SelectNativeStateEntries(
    const NativeStateTimeline& timeline,
    NativeStateDate asOf
);

}
