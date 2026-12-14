#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "algorithm_program.hpp"
#include "algorithm_semantic_ir.hpp"
#include "source_provenance.hpp"
#include "frozen_runtime_catalog.hpp"

namespace dillen::kernel {

enum class QuerySubjectKind
{
    Entity,
    MechanismInstance,
    StaticDefinition,
    World,
    Relation
};

enum class QueryCardinality
{
    ExactlyOne,
    ZeroOrOne,
    Many
};

enum class QueryTerminalKind
{
    Automatic,
    EntityField,
    MechanismField,
    StaticDefinitionField,
    ScopeValue,
    Expression,
    GraphDistance
};

enum class QueryMissingPolicy
{
    Skip,
    Empty,
    Fault
};

struct QueryBindingDefinition
{
    QuerySubjectKind subject = QuerySubjectKind::Entity;
    std::optional<EntityTypeId> subjectEntityType;
    QueryCardinality cardinality = QueryCardinality::ExactlyOne;
    QueryTerminalKind terminal = QueryTerminalKind::Automatic;
    QueryMissingPolicy missing = QueryMissingPolicy::Skip;
    AlgorithmReadPathDefinition entityPath;
    std::uint32_t componentVersion = 0;
    MechanismDefinitionId mechanismDefinition;
    MechanismTypeId mechanismType;
    std::uint32_t mechanismVersion = 0;
    StaticDefinitionId staticDefinition;
    StaticDefinitionTypeId staticDefinitionType;
    RelationTypeId relationType;
    std::string field;
    // Optional. Without it the binding reads ONE value off the subject it was
    // handed, optionally across one relation hop -- which was the entire
    // vocabulary a Query Binding had: one subject, at most one hop, one
    // field. An Algorithm has had N hops, N filters and nested scopes since
    // the Semantic IR existed.
    //
    // With it, the binding selects its subjects through the SAME Scope
    // machinery an Algorithm uses -- not a client-specific copy -- and the
    // terminal below reads a value off each. The Scope's own `subject` root
    // is what the caller hands in at evaluation time.
    //
    // Which terminal applies is taken from the RESOLVED Scope's subject kind,
    // not from `subject`. The two are different questions: a surface bound to
    // an Entity may walk to the Mechanism instances governing it, and the
    // terminal then reads a Mechanism field.
    std::vector<AlgorithmSemanticScope> scopes;
    std::optional<AlgorithmSemanticExpression> expression;
    // Where the binding was declared. Carried through compilation untouched
    // so that a failure at evaluation time -- which happens a long way from
    // here, in a frame, with no text anywhere nearby -- can still name the
    // line somebody wrote.
    source::SourceSpan declaration;
    std::vector<AlgorithmSemanticContextRole> roles;
    std::vector<MechanismFieldSchema> inputs;
};

struct CompiledQueryBinding
{
    QuerySubjectKind subject = QuerySubjectKind::Entity;
    std::optional<EntityTypeId> subjectEntityType;
    QueryCardinality cardinality = QueryCardinality::ExactlyOne;
    QueryTerminalKind terminal = QueryTerminalKind::Automatic;
    QueryMissingPolicy missing = QueryMissingPolicy::Skip;
    MechanismValueKind valueKind = MechanismValueKind::Null;
    CompiledAlgorithmReadPath entityPath;
    MechanismDefinitionId mechanismDefinition;
    MechanismTypeId mechanismType;
    std::uint32_t mechanismVersion = 0;
    MechanismFieldSlotId mechanismField;
    StaticDefinitionId staticDefinition;
    StaticDefinitionTypeId staticDefinitionType;
    StaticDefinitionFieldSlotId staticDefinitionField;
    RelationTypeId relationType;
    // The resolved Scope, and the frame it needs. Resolved by the same
    // resolver that resolves an Algorithm's Scopes, against the same Catalog.
    std::vector<AlgorithmSemanticScope> scopes;
    std::optional<AlgorithmSemanticQueryExpression> expression;
    std::uint32_t contextSlotCount = 0;
    // What the Scope yields, which decides the terminal. Equal to `subject`
    // when there is no Scope.
    AlgorithmSemanticScopeSubjectKind scopeResult =
        AlgorithmSemanticScopeSubjectKind::Entity;
    source::SourceSpan declaration;
    bool resolved = false;
    std::vector<AlgorithmSemanticContextRole> roles;
    std::vector<MechanismFieldSchema> inputs;
};

bool CompileQueryBinding(
    const QueryBindingDefinition& definition,
    const FrozenRuntimeCatalog& catalog,
    CompiledQueryBinding& output,
    std::string& message
);

}
