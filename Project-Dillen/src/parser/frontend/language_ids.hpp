#pragma once

#include "parse_result.hpp"
#include "template.hpp"

namespace dillen::authoring {

inline constexpr parser::DialectId kDillenAuthoringDialect =
    0x44494C4C454E0001ULL;

inline constexpr parser::ParserId kMechanismTemplateParser =
    0x44494C4C454E1001ULL;
inline constexpr parser::ParserId kAlgorithmDescriptorParser =
    0x44494C4C454E1002ULL;
inline constexpr parser::ParserId kMechanismDefinitionParser =
    0x44494C4C454E1003ULL;
inline constexpr parser::ParserId kMechanismSpawnParser =
    0x44494C4C454E1004ULL;
inline constexpr parser::ParserId kRulesetParser =
    0x44494C4C454E1005ULL;
inline constexpr parser::ParserId kComponentSchemaParser =
    0x44494C4C454E1006ULL;
inline constexpr parser::ParserId kEntityDefinitionParser =
    0x44494C4C454E1007ULL;
inline constexpr parser::ParserId kRelationSchemaParser =
    0x44494C4C454E1008ULL;
inline constexpr parser::ParserId kRelationDefinitionParser =
    0x44494C4C454E1009ULL;
inline constexpr parser::ParserId kPackageManifestParser =
    0x44494C4C454E100AULL;
inline constexpr parser::ParserId kCapabilityContractParser =
    0x44494C4C454E100BULL;
// Bulk forms. One document, many kernel objects.
//
// A world map is 14187 Entities and 41693 Relations. One file each would put
// 55880 entries in the Source Lock, hash every one of them into the Ruleset
// Fingerprint, and take the content digest over 55880 files -- for content
// that is generated in a single pass from one corpus and only ever changes all
// at once. The table forms exist so that a generated world is a handful of
// sources, not tens of thousands.
inline constexpr parser::ParserId kEntityTableParser =
    0x44494C4C454E100CULL;
inline constexpr parser::ParserId kRelationTableParser =
    0x44494C4C454E100DULL;
// The first thing a Presentation Package may own.
inline constexpr parser::ParserId kPresentationAssetParser =
    0x44494C4C454E100EULL;
inline constexpr parser::ParserId kSpawnTableParser =
    0x44494C4C454E100FULL;
inline constexpr parser::ParserId kStaticDefinitionSchemaParser =
    0x44494C4C454E1010ULL;
inline constexpr parser::ParserId kStaticDefinitionParser =
    0x44494C4C454E1011ULL;
inline constexpr parser::ParserId kStaticDefinitionTableParser =
    0x44494C4C454E1012ULL;

inline constexpr parser::DefinitionTypeId kMechanismTemplateDocumentType =
    0x44494C4C454E2001ULL;
inline constexpr parser::DefinitionTypeId kAlgorithmDescriptorDocumentType =
    0x44494C4C454E2002ULL;
inline constexpr parser::DefinitionTypeId kMechanismDefinitionDocumentType =
    0x44494C4C454E2003ULL;
inline constexpr parser::DefinitionTypeId kMechanismSpawnDocumentType =
    0x44494C4C454E2004ULL;
inline constexpr parser::DefinitionTypeId kRulesetDocumentType =
    0x44494C4C454E2005ULL;
inline constexpr parser::DefinitionTypeId kComponentSchemaDocumentType =
    0x44494C4C454E2006ULL;
inline constexpr parser::DefinitionTypeId kEntityDefinitionDocumentType =
    0x44494C4C454E2007ULL;
inline constexpr parser::DefinitionTypeId kRelationSchemaDocumentType =
    0x44494C4C454E2008ULL;
inline constexpr parser::DefinitionTypeId kRelationDefinitionDocumentType =
    0x44494C4C454E2009ULL;
inline constexpr parser::DefinitionTypeId kPackageManifestDocumentType =
    0x44494C4C454E200AULL;
inline constexpr parser::DefinitionTypeId kCapabilityContractDocumentType =
    0x44494C4C454E200BULL;
inline constexpr parser::DefinitionTypeId kEntityTableDocumentType =
    0x44494C4C454E200CULL;
inline constexpr parser::DefinitionTypeId kRelationTableDocumentType =
    0x44494C4C454E200DULL;
inline constexpr parser::DefinitionTypeId kPresentationAssetDocumentType =
    0x44494C4C454E200EULL;
inline constexpr parser::DefinitionTypeId kSpawnTableDocumentType =
    0x44494C4C454E200FULL;
inline constexpr parser::DefinitionTypeId kStaticDefinitionSchemaDocumentType =
    0x44494C4C454E2010ULL;
inline constexpr parser::DefinitionTypeId kStaticDefinitionDocumentType =
    0x44494C4C454E2011ULL;
inline constexpr parser::DefinitionTypeId kStaticDefinitionTableDocumentType =
    0x44494C4C454E2012ULL;
inline constexpr parser::ParserId kLuaParser = 0x44494C4C454E1013ULL;
inline constexpr parser::DefinitionTypeId kLuaDocumentType = 0x44494C4C454E2013ULL;
}
