#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "authoring_parser.hpp"
#include "diagnostic.hpp"

// The Diagnostic face of the frozen Authoring surface.
//
// A diagnostic code is a contract, not a log line. Authors key on them,
// editors and future tooling key on them, and CI configurations key on them.
// The codebase's distinct `dillen.authoring.*` codes are frozen here. This
// probe freezes the full set and triggers the most author-facing failures end
// to end so an unreachable string literal cannot masquerade as coverage.
//
// Two halves, because either alone is weak:
//
//   1. The registry. Scanned out of the parser sources, the same way
//      architecture_guard_probe reads source rather than linking against it.
//      A code that is added, renamed or removed moves this set. This catches
//      silent drift across the whole surface.
//
//   2. Behaviour. A subset is triggered end to end against real malformed
//      sources and matched by exact code. The registry alone would happily
//      pass if a code still existed as a string literal but was no longer
//      reachable; these prove the ones authors hit most are still emitted for
//      the reason they say they are.
//
// Scanning source means this probe must be run from the repository root, which
// is what CTest's WORKING_DIRECTORY gives it -- again as architecture_guard
// already does.

namespace
{

// FROZEN. Sorted, deduplicated. Adding a code is additive and requires adding
// a line here. Renaming or removing one is a breaking change to the authoring
// surface and needs a migration note, not a quiet edit to this list.
const std::vector<std::string>& FrozenCodes()
{
    static const std::vector<std::string> codes = {
    "dillen.authoring.algorithm_backend_unknown",
    "dillen.authoring.algorithm_condition_unknown",
    "dillen.authoring.algorithm_entry_unknown",
    "dillen.authoring.algorithm_execution_policy_invalid",
    "dillen.authoring.algorithm_failure_policy_unknown",
    "dillen.authoring.algorithm_instruction_unknown",
    "dillen.authoring.algorithm_name_missing",
    "dillen.authoring.algorithm_program_backend_invalid",
    "dillen.authoring.algorithm_program_block_required",
    "dillen.authoring.algorithm_program_entry_mismatch",
    "dillen.authoring.algorithm_program_form_invalid",
    "dillen.authoring.algorithm_rejected",
    "dillen.authoring.algorithm_root_expected",
    "dillen.authoring.algorithm_stage_block_required",
    "dillen.authoring.algorithm_stage_duplicate",
    "dillen.authoring.algorithm_wall_clock_policy_conflict",
    "dillen.authoring.artifact_type_mismatch",
    "dillen.authoring.assignment_required",
    "dillen.authoring.binary_operator_unknown",
    "dillen.authoring.boolean_required",
    "dillen.authoring.capability_contract_rejected",
    "dillen.authoring.capability_requirement_expected",
    "dillen.authoring.compare_operator_unknown",
    "dillen.authoring.complex_value_not_scalar",
    "dillen.authoring.component_owner_ambiguous",
    "dillen.authoring.component_schema_rejected",
    "dillen.authoring.context_condition_predicate_invalid",
    "dillen.authoring.context_condition_role_duplicate",
    "dillen.authoring.context_condition_roles_invalid",
    "dillen.authoring.context_namespace_duplicate",
    "dillen.authoring.context_namespace_invalid",
    "dillen.authoring.context_namespace_list_required",
    "dillen.authoring.context_program_list_required",
    "dillen.authoring.context_program_name_required",
    "dillen.authoring.controlled_script_backend_invalid",
    "dillen.authoring.controlled_script_block_required",
    "dillen.authoring.controlled_script_entry_mismatch",
    "dillen.authoring.controlled_script_instruction_unknown",
    "dillen.authoring.controlled_script_stage_block_required",
    "dillen.authoring.controlled_script_stage_duplicate",
    "dillen.authoring.controlled_script_state_duplicate",
    "dillen.authoring.controlled_script_terminator_invalid",
    "dillen.authoring.definition_fields_numeric_invalid",
    "dillen.authoring.definition_rejected",
    "dillen.authoring.definition_requirement_expected",
    "dillen.authoring.definition_root_expected",
    "dillen.authoring.duplicate_field",
    "dillen.authoring.duplicate_property",
    "dillen.authoring.duplicate_requirement",
    "dillen.authoring.entity_definition_rejected",
    "dillen.authoring.entity_table_root_expected",
    "dillen.authoring.entry_point_list_required",
    "dillen.authoring.extension_ruleset_missing",
    "dillen.authoring.extension_selection_invalid",
    "dillen.authoring.field_entry_expected",
    "dillen.authoring.field_instruction_operand_conflict",
    "dillen.authoring.field_instruction_payload_conflict",
    "dillen.authoring.field_map_required",
    "dillen.authoring.initial_entity_component_invalid",
    "dillen.authoring.initial_world_program_invalid",
    "dillen.authoring.input_invalid",
    "dillen.authoring.integrity_failed",
    "dillen.authoring.invoke_capability_payload_invalid",
    "dillen.authoring.invoke_capability_version_invalid",
    "dillen.authoring.lifecycle_state_unknown",
    "dillen.authoring.mechanism_root_expected",
    "dillen.authoring.mechanism_schema_rejected",
    "dillen.authoring.number_required",
    "dillen.authoring.package_content_digest_mismatch",
    "dillen.authoring.package_dependency_role_violation",
    "dillen.authoring.package_entity_reference_violation",
    "dillen.authoring.package_lock_failed",
    "dillen.authoring.package_manifest_rejected",
    "dillen.authoring.package_role_invalid",
    "dillen.authoring.package_role_required",
    "dillen.authoring.package_role_violation",
    "dillen.authoring.package_source_ambiguous",
    "dillen.authoring.package_source_missing",
    "dillen.authoring.package_source_not_selected",
    "dillen.authoring.presentation_asset_content_invalid",
    "dillen.authoring.presentation_asset_digest_invalid",
    "dillen.authoring.presentation_asset_duplicate",
    "dillen.authoring.presentation_asset_path_invalid",
    "dillen.authoring.presentation_asset_properties_invalid",
    "dillen.authoring.presentation_asset_queries_invalid",
    "dillen.authoring.presentation_asset_requires_invalid",
    "dillen.authoring.presentation_asset_root_expected",
    "dillen.authoring.presentation_binding_unresolved",
    "dillen.authoring.presentation_package_not_authoritative",
    "dillen.authoring.presentation_query_cardinality_unknown",
    "dillen.authoring.presentation_query_definition_missing",
    "dillen.authoring.presentation_query_direction_unknown",
    "dillen.authoring.presentation_query_mechanism_layout_missing",
    "dillen.authoring.presentation_query_missing_unknown",
    "dillen.authoring.presentation_query_result_unknown",
    "dillen.authoring.presentation_query_scope_entry_unknown",
    "dillen.authoring.presentation_query_scope_value_unscoped",
    "dillen.authoring.presentation_query_scopes_empty",
    "dillen.authoring.presentation_query_scopes_invalid",
    "dillen.authoring.presentation_query_subject_type",
    "dillen.authoring.presentation_query_subject_unknown",
    "dillen.authoring.provides_capabilities_invalid",
    "dillen.authoring.query_kind_unknown",
    "dillen.authoring.read_path_direction_unknown",
    "dillen.authoring.read_path_reduce_unknown",
    "dillen.authoring.read_path_root_invalid",
    "dillen.authoring.read_path_terminal_missing",
    "dillen.authoring.reference_kind_unknown",
    "dillen.authoring.reference_type_invalid",
    "dillen.authoring.relation_definition_rejected",
    "dillen.authoring.relation_schema_rejected",
    "dillen.authoring.relation_table_root_expected",
    "dillen.authoring.required_property_missing",
    "dillen.authoring.role_binding_duplicate",
    "dillen.authoring.role_entry_expected",
    "dillen.authoring.root_assignment_required",
    "dillen.authoring.root_ruleset_missing",
    "dillen.authoring.ruleset_composition_failed",
    "dillen.authoring.ruleset_contract_kind_unknown",
    "dillen.authoring.ruleset_not_composed",
    "dillen.authoring.ruleset_registry_rejected",
    "dillen.authoring.ruleset_root_expected",
    "dillen.authoring.runtime_compile_failed",
    "dillen.authoring.runtime_data_released",
    "dillen.authoring.scalar_field_required",
    "dillen.authoring.scalar_required",
    "dillen.authoring.seeded_step_scale",
    "dillen.authoring.semantic_aggregate_invalid",
    "dillen.authoring.semantic_collection_block_required",
    "dillen.authoring.semantic_effect_block_empty",
    "dillen.authoring.semantic_effect_block_expected",
    "dillen.authoring.semantic_effect_block_too_deep",
    "dillen.authoring.semantic_effect_sequence_conflict",
    "dillen.authoring.semantic_effect_unknown",
    "dillen.authoring.semantic_event_payload_invalid",
    "dillen.authoring.semantic_expression_form_required",
    "dillen.authoring.semantic_expression_too_deep",
    "dillen.authoring.semantic_expression_unknown",
    "dillen.authoring.semantic_field_component_invalid",
    "dillen.authoring.semantic_field_source_unknown",
    "dillen.authoring.semantic_graph_binding_duplicate",
    "dillen.authoring.semantic_graph_nodes_invalid",
    "dillen.authoring.semantic_graph_order_invalid",
    "dillen.authoring.semantic_graph_too_deep",
    "dillen.authoring.semantic_list_item_expected",
    "dillen.authoring.semantic_object_field_duplicate",
    "dillen.authoring.semantic_object_field_expected",
    "dillen.authoring.semantic_parse_failed",
    "dillen.authoring.semantic_program_backend_invalid",
    "dillen.authoring.semantic_rng_modulo_invalid",
    "dillen.authoring.semantic_scope_definition_unexpected",
    "dillen.authoring.semantic_scope_direction_unknown",
    "dillen.authoring.semantic_scope_endpoint_invalid",
    "dillen.authoring.semantic_scope_endpoint_unknown",
    "dillen.authoring.semantic_scope_filter_unknown",
    "dillen.authoring.semantic_scope_root_unknown",
    "dillen.authoring.semantic_scope_step_unknown",
    "dillen.authoring.semantic_trigger_child_expected",
    "dillen.authoring.semantic_trigger_form_required",
    "dillen.authoring.semantic_trigger_unknown",
    "dillen.authoring.signed_integer_required",
    "dillen.authoring.source_lock_failed",
    "dillen.authoring.spawn_rejected",
    "dillen.authoring.spawn_requirement_expected",
    "dillen.authoring.spawn_root_expected",
    "dillen.authoring.spawn_table_root_expected",
    "dillen.authoring.static_definition_composition_failed",
    "dillen.authoring.static_definition_field_duplicate",
    "dillen.authoring.static_definition_fields_invalid",
    "dillen.authoring.static_definition_reference_missing",
    "dillen.authoring.static_definition_reference_type_mismatch",
    "dillen.authoring.static_definition_rejected",
    "dillen.authoring.static_definition_schema_rejected",
    "dillen.authoring.static_entity_invalid",
    "dillen.authoring.static_entity_source_dependency",
    "dillen.authoring.static_entity_source_schema",
    "dillen.authoring.static_list_item_expected",
    "dillen.authoring.static_object_field_duplicate",
    "dillen.authoring.static_object_field_expected",
    "dillen.authoring.static_relation_invalid",
    "dillen.authoring.static_schema_allowed_values_invalid",
    "dillen.authoring.static_schema_block_required",
    "dillen.authoring.static_schema_field_expected",
    "dillen.authoring.static_schema_fields_invalid",
    "dillen.authoring.static_selection_invalid",
    "dillen.authoring.static_table_column_duplicate",
    "dillen.authoring.static_table_column_invalid",
    "dillen.authoring.static_table_column_list_size_invalid",
    "dillen.authoring.static_table_column_prefix_unused",
    "dillen.authoring.static_table_columns_empty",
    "dillen.authoring.static_table_columns_invalid",
    "dillen.authoring.static_table_root_expected",
    "dillen.authoring.static_value_block_required",
    "dillen.authoring.static_value_form_required",
    "dillen.authoring.static_value_form_unknown",
    "dillen.authoring.static_value_too_deep",
    "dillen.authoring.table_columns_invalid",
    "dillen.authoring.table_row_arity",
    "dillen.authoring.table_rows_invalid",
    "dillen.authoring.typed_value_invalid",
    "dillen.authoring.unexpected_bare_value",
    "dillen.authoring.unknown_property",
    "dillen.authoring.unsigned_integer_required",
    "dillen.authoring.unterminated_block",
    "dillen.authoring.value_kind_unknown",
    "dillen.authoring.versioned_map_required",
    "dillen.authoring.weight_invalid",
    "dillen.authoring.weighted_selection_invalid",
    };
    return codes;
}

// Pulls every "dillen.authoring.*" string literal out of a source file. Crude
// on purpose: a smarter scan would need the parser it is checking.
void ScanCodes(
    const std::filesystem::path& path,
    std::set<std::string>& out,
    bool& ok
)
{
    std::ifstream file(path);
    if (!file)
    {
        std::cerr << "diagnostic contract: cannot open " << path.string()
                  << "\n  (run from the repository root)\n";
        ok = false;
        return;
    }
    const std::string prefix = "\"dillen.authoring.";
    std::string line;
    while (std::getline(file, line))
    {
        std::size_t at = line.find(prefix);
        while (at != std::string::npos)
        {
            const std::size_t start = at + 1;
            const std::size_t end = line.find('"', start);
            if (end == std::string::npos) break;
            out.insert(line.substr(start, end - start));
            at = line.find(prefix, end);
        }
    }
}

}

int main()
{
    using namespace dillen;

    const std::filesystem::path parserRoot =
    "Project-Dillen/src/parser";
    std::set<std::string> found;
    bool ok = true;

    ScanCodes(parserRoot / "frontend/language_syntax.cpp",found,ok);
    ScanCodes(parserRoot / "connector/semantic_lowering.cpp",found,ok);
    ScanCodes(parserRoot / "connector/authoring_pipeline.cpp",found,ok);
    if (!ok)
    {
        return 1;
    }

    const std::vector<std::string>& frozen = FrozenCodes();
    const std::set<std::string> expected(frozen.begin(), frozen.end());

    int failures = 0;
    std::vector<std::string> added;
    std::vector<std::string> removed;
    std::set_difference(
        found.begin(), found.end(),
        expected.begin(), expected.end(),
        std::back_inserter(added)
    );
    std::set_difference(
        expected.begin(), expected.end(),
        found.begin(), found.end(),
        std::back_inserter(removed)
    );
    for (const std::string& code : added)
    {
        std::cerr << "diagnostic contract: NEW code not in the frozen list: "
                  << code << '\n';
        ++failures;
    }
    for (const std::string& code : removed)
    {
        std::cerr << "diagnostic contract: code disappeared from the parser: "
                  << code
                  << "\n  Renaming or removing a diagnostic code is a breaking"
                     " change to the\n  authoring surface. Authors and tooling"
                     " key on these strings.\n";
        ++failures;
    }
    if (frozen.size() != expected.size())
    {
        std::cerr << "diagnostic contract: the frozen list has duplicates\n";
        ++failures;
    }
    if (!std::is_sorted(frozen.begin(), frozen.end()))
    {
        std::cerr << "diagnostic contract: keep the frozen list sorted\n";
        ++failures;
    }

    // Behavioural half: feed real malformed sources and require the exact
    // code. These are the ones an author is most likely to meet.
    struct Case
    {
        const char* code;
        std::string source;
        // Which front-end parses this case. Defaults to the algorithm parser,
        // which is what every case used before the grammar grew roots of its
        // own. It is stated per case rather than sniffed from the source
        // because a case that checks "wrong root keyword" has, by
        // construction, a root keyword that says nothing about which parser
        // should have been handed it.
        enum Front { Algorithm = 0, Spawn, EntityTable, Asset, SpawnTable, Ruleset };
        Front front = Algorithm;
        std::string_view expectedSpan;
        bool expectSuccess = false;
        std::size_t expectedDepth = 0;
    };
    const std::string deepestEffectBlock =
        "{\n scope = { root = invocation name = deepest_scope }\n"
        " effects = { set_component_field = { component = a.c field = f value = 1 } }\n}";
    const auto makeDeepSource =
    [&deepestEffectBlock](std::size_t layers,
                          bool useSequence = false)
    {
    std::string source =
        "algorithm_descriptor = { "
        "name = a.b version = 1 backend = declarative "
        "entry_points = { tick }\n"
        "semantic_program = { tick = { effect_block = ";

    for (std::size_t i = 0; i < layers; ++i)
    {
        source += useSequence
            ? "{ scope = { root = invocation } "
              "sequence = { effect_block = "
            : "{ scope = { root = invocation } "
              "blocks = { effect_block = ";
    }

    source += deepestEffectBlock;

    for (std::size_t i = 0; i < layers; ++i)
    {
        source += " } }";
    }

    source += " } } }";
    return source;
};
    const Case cases[] = {
        {"valid.effect_block.depth_65",makeDeepSource(65),Case::Algorithm,{},true,65},
        {"valid.effect_block.depth_500",makeDeepSource(500),Case::Algorithm,{},true,500},
        {"valid.effect_block.depth_1024",makeDeepSource(1024),Case::Algorithm,{},true,1024},
        {"valid.effect_sequence.depth_500",makeDeepSource(500, true),Case::Algorithm,{},true,500},
        {"dillen.authoring.semantic_effect_block_too_deep",makeDeepSource(1025),Case::Algorithm,deepestEffectBlock},
        {"dillen.authoring.semantic_parse_failed",
         "algorithm_descriptor = { name = a.b version = 1 backend = declarative entry_points = { tick }\n"
         " semantic_program = { tick = { effect_block = { scope = { root = invocation }\n"
         " blocks = { effect_block = rejected_block } } } } }",
         Case::Algorithm, "rejected_block"},
        {"dillen.authoring.required_property_missing",
         "algorithm_descriptor = { name = a.b version = 1 backend = declarative entry_points = { tick }\n"
         " semantic_program = { tick = { effect_block = { scope = { root = invocation }\n"
         " minimum_matches = 1 maximum_matches = 1 require_trigger = yes\n"
         " effects = { set_component_field = { component = a.c field = f value = 1 } } } } } }",
         Case::Algorithm, "yes"},
        {"dillen.authoring.context_namespace_list_required",
         "root_ruleset = { name = a.root version = 1 required_context_namespaces = a.content }", Case::Ruleset},
        {"dillen.authoring.context_namespace_list_required",
         "root_ruleset = { name = a.root version = 1 required_context_namespaces = { } }", Case::Ruleset},
        {"dillen.authoring.context_namespace_invalid",
         "root_ruleset = { name = a.root version = 1 required_context_namespaces = { \"\" } }", Case::Ruleset},
        {"dillen.authoring.context_namespace_invalid",
         "root_ruleset = { name = a.root version = 1 required_context_namespaces = { a::item } }", Case::Ruleset},
        {"dillen.authoring.context_namespace_duplicate",
         "root_ruleset = { name = a.root version = 1 required_context_namespaces = { a.content a.content } }", Case::Ruleset},
        {"dillen.authoring.unknown_property",
         "extension_ruleset = { name = a.extension version = 1 required_context_namespaces = { a.content } }", Case::Ruleset},
        {"dillen.authoring.context_condition_predicate_invalid",
         "algorithm_descriptor = { name = a.b version = 1 backend = declarative entry_points = { tick } "
         "semantic_program = { tick = { effect_block = { scope = { root = invocation } effects = { "
         "set_component_field = { component = a.c field = f value = { context_condition = { namespace = a "
         "identity = b subject = { scope_value = { } } predicate = \"\" } } } } } } } }"},
        {"dillen.authoring.input_invalid",
         "algorithm_descriptor = { name = a.b version = 1 backend = declarative entry_points = { tick } "
         "semantic_program = { tick = { effect_block = { scope = { root = invocation } effects = { "
         "set_component_field = { component = a.c field = f value = { input = { } } } } } } } }"},
        {"dillen.authoring.context_condition_role_duplicate",
         "algorithm_descriptor = { name = a.b version = 1 backend = declarative entry_points = { tick } "
         "semantic_program = { tick = { effect_block = { scope = { root = invocation } effects = { "
         "set_component_field = { component = a.c field = f value = { context_condition = { namespace = a "
         "identity = b subject = { scope_value = { } } roles = { source = 1 source = 2 } } } } } } } } }"},
        {"dillen.authoring.context_condition_roles_invalid",
         "algorithm_descriptor = { name = a.b version = 1 backend = declarative entry_points = { tick } "
         "semantic_program = { tick = { effect_block = { scope = { root = invocation } effects = { "
         "set_component_field = { component = a.c field = f value = { context_condition = { namespace = a "
         "identity = b subject = { scope_value = { } } roles = wrong } } } } } } } }"},
        {"dillen.authoring.semantic_aggregate_invalid",
         "algorithm_descriptor = { name = a.b version = 1 backend = declarative entry_points = { tick } "
         "semantic_program = { tick = { effect_block = { scope = { root = invocation } effects = { "
         "set_component_field = { component = a.c field = f value = { aggregate = { scope = { root = subject } reduce = count value = 1 } } } } } } } }"},
        {"dillen.authoring.semantic_object_field_expected",
         "algorithm_descriptor = { name = a.b version = 1 backend = declarative entry_points = { tick } "
         "semantic_program = { tick = { effect_block = { scope = { root = invocation } effects = { "
         "set_component_field = { component = a.c field = f value = { object = { member = { key = wrong value = 1 } } } } } } } } }"},
        {"dillen.authoring.unterminated_block",
         "algorithm_descriptor = { name = a.b"},
        {"dillen.authoring.unknown_property",
         "algorithm_descriptor = { name = a.b  version = 1 "
         " backend = declarative  entry_points = { tick }  wat = 3 "
         " program = { tick = { } } }"},
        {"dillen.authoring.algorithm_instruction_unknown",
         "algorithm_descriptor = { name = a.b  version = 1 "
         " backend = declarative  entry_points = { tick } "
         " program = { tick = { no_such_instruction = { field = f } } } }"},
        {"dillen.authoring.read_path_root_invalid",
         "algorithm_descriptor = { name = a.b  version = 1 "
         " backend = declarative  entry_points = { tick } "
         " program = { tick = { set_field = { field = f "
         "   left = { self_field = x  constant = 1 } } } } }"},
        {"dillen.authoring.read_path_reduce_unknown",
         "algorithm_descriptor = { name = a.b  version = 1 "
         " backend = declarative  entry_points = { tick } "
         " program = { tick = { set_field = { field = f "
         "   left = { self_field = x  reduce = average } } } } }"},
        {"dillen.authoring.compare_operator_unknown",
         "algorithm_descriptor = { name = a.b  version = 1 "
         " backend = declarative  entry_points = { tick } "
         " program = { tick = { set_field = { field = f  value = 1 "
         "   when = { compare = { left = { self_field = a }  op = approx "
         "     right = { self_field = b } } } } } } }"},
        {"dillen.authoring.binary_operator_unknown",
         "algorithm_descriptor = { name = a.b  version = 1 "
         " backend = declarative  entry_points = { tick } "
         " program = { tick = { set_field = { field = f  op = pow "
         "   left = { self_field = a }  right = { self_field = b } } } } }"},
        {"dillen.authoring.field_instruction_operand_conflict",
         "algorithm_descriptor = { name = a.b  version = 1 "
         " backend = declarative  entry_points = { tick } "
         " program = { tick = { set_field = { field = f  value = 1 "
         "   left = { self_field = a } } } } }"},
        {"dillen.authoring.invoke_capability_payload_invalid",
         "algorithm_descriptor = { name = a.b  version = 1 "
         " backend = declarative  entry_points = { tick } "
         " program = { tick = { invoke_capability = { "
         " capability = a.signal  delay = 1  payload = 1 "
         " payload_from = { self_field = counter } } } } }"},
        {"dillen.authoring.algorithm_root_expected",
         "mechanism_template = { name = a.b  version = 1 }"},
        // Neither addressing mode given: the instruction says which Component
        // and field but never which Entity.
        {"dillen.authoring.component_owner_ambiguous",
         "algorithm_descriptor = { name = a.b  version = 1 "
         " backend = declarative  entry_points = { tick } "
         " program = { tick = { set_component_field = { "
         "   component = a.stock  field = ore  value = 1 } } } }"},
        // Both given: a role AND a named owner.
        {"dillen.authoring.component_owner_ambiguous",
         "algorithm_descriptor = { name = a.b  version = 1 "
         " backend = declarative  entry_points = { tick } "
         " program = { tick = { set_component_field = { role = home "
         "   owner_entity_type = a.place  owner_definition = a.site "
         "   component = a.stock  field = ore  value = 1 } } } }"},
        // A row that does not carry the number of values its columns
        // promised. Generated content is where this happens, and generated
        // content is exactly what nobody reads before loading it.
        {"dillen.authoring.table_row_arity",
         "entity_table = { entity_type = a.place  name_prefix = a.p_ "
         " component = { type = a.stock  schema_version = 1 "
         "   columns = { ore  tax } } "
         " rows = { row = { 1  5 } } }",
         Case::EntityTable},
        {"dillen.authoring.entity_table_root_expected",
         "mechanism_template = { name = a.b  version = 1 }",
         Case::EntityTable},
        // Same shape for the spawn table: a root keyword that is not its own.
        // Routed explicitly, because a wrong root keyword says nothing about
        // which parser should have been handed the source.
        {"dillen.authoring.spawn_table_root_expected",
         "mechanism_template = { name = a.b  version = 1 }",
         Case::SpawnTable},
        // The same role slot bound twice. std::map::emplace keeps the first
        // and drops the second, so this used to be silently accepted with the
        // author's second binding thrown away.
        // A payload path that climbs out of its own Package. A skin that
        // could name bytes anywhere on the machine is a different kind of
        // thing from a skin.
        {"dillen.authoring.presentation_asset_path_invalid",
         "presentation_asset = { name = a.skin  kind = map_index_raster "
         " asset = ../../etc/passwd "
         " asset_digest = \"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee\" }",
         Case::Asset},
        // Windows is a platform this parses on, so its separators and
        // roots are climbs too. A check that only knew about '/' and ':'
        // let every one of these through on the system where they
        // actually resolve.
        {"dillen.authoring.presentation_asset_path_invalid",
         "presentation_asset = { name = a.skin  kind = map_index_raster "
         " asset = \"..\\\\secrets.bin\"  asset_digest = \"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee\" }",
         Case::Asset},
        {"dillen.authoring.presentation_asset_path_invalid",
         "presentation_asset = { name = a.skin  kind = map_index_raster "
         " asset = \"skins\\\\..\\\\secrets.bin\"  asset_digest = \"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee\" }",
         Case::Asset},
        {"dillen.authoring.presentation_asset_path_invalid",
         "presentation_asset = { name = a.skin  kind = map_index_raster "
         " asset = \"\\\\host\\\\share\\\\r.bin\"  asset_digest = \"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee\" }",
         Case::Asset},
        {"dillen.authoring.presentation_asset_path_invalid",
         "presentation_asset = { name = a.skin  kind = map_index_raster "
         " asset = \"/etc/passwd\"  asset_digest = \"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee\" }",
         Case::Asset},
        // A doubled separator and a bare '.' are padding, not a path.
        {"dillen.authoring.presentation_asset_path_invalid",
         "presentation_asset = { name = a.skin  kind = map_index_raster "
         " asset = \"skins//r.bin\"  asset_digest = \"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee\" }",
         Case::Asset},
        {"dillen.authoring.presentation_asset_path_invalid",
         "presentation_asset = { name = a.skin  kind = map_index_raster "
         " asset = \"./r.bin\"  asset_digest = \"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee\" }",
         Case::Asset},
        // Sixty-four characters is not a digest; sixty-four HEX
        // characters is. Length alone accepted prose, which then failed
        // much later at the comparison with a message about bytes
        // rather than about the declaration.
        {"dillen.authoring.presentation_asset_digest_invalid",
         "presentation_asset = { name = a.skin  kind = map_index_raster "
         " asset = r.bin  asset_digest = \"zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz\" }",
         Case::Asset},
        // Upper case is a second spelling of one digest, and a
        // comparison that has to normalise is a comparison that can
        // forget to.
        {"dillen.authoring.presentation_asset_digest_invalid",
         "presentation_asset = { name = a.skin  kind = map_index_raster "
         " asset = r.bin  asset_digest = \"EEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEEE\" }",
         Case::Asset},
        // A digest that is not a SHA-256. The payload sits outside the
        // Package content digest, so this string is the only thing
        // standing between a declaration and whatever bytes happen to be
        // next to it.
        {"dillen.authoring.presentation_asset_digest_invalid",
         "presentation_asset = { name = a.skin  kind = map_index_raster "
         " asset = rasters/world.bin  asset_digest = \"short\" }",
         Case::Asset},
        {"dillen.authoring.presentation_asset_properties_invalid",
         "presentation_asset = { name = a.skin  kind = map_index_raster "
         " asset = rasters/world.bin "
         " asset_digest = \"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee\" "
         " properties = { width = 1  width = 2 } }",
         Case::Asset},
        // A bare list where the Kernel's node tree has only key = value.
        // The tree is untyped on purpose, so this is the ONLY shape it can
        // refuse -- anything else here is the asset kind's business.
        {"dillen.authoring.presentation_asset_content_invalid",
         "presentation_asset = { name = a.skin  kind = ui_binding "
         " content = { row = { a b c } } }",
         Case::Asset},
        {"dillen.authoring.presentation_asset_requires_invalid",
         "presentation_asset = { name = a.skin  kind = ui_binding "
         " requires = { mechanism_field = { mechanism = a.m } } }",
         Case::Asset},
        // A Query block holding something other than `query` entries. The
        // block is typed, unlike `content`, so it can say more than "that is
        // not a tree".
        {"dillen.authoring.presentation_asset_queries_invalid",
         "presentation_asset = { name = a.skin  kind = ui_binding "
         " queries = { binding = { name = q } } }",
         Case::Asset},
        // Two Queries under one name. A layout addresses a Query by name, so
        // a duplicate is two controls silently reading the same thing while
        // their author believes otherwise -- not a harmless override.
        {"dillen.authoring.presentation_asset_queries_invalid",
         "presentation_asset = { name = a.skin  kind = ui_binding "
         " queries = { query = { name = q  subject = entity "
         "   component = a.c  component_field = f  component_version = 1 } "
         "  query = { name = q  subject = entity "
         "   component = a.c  component_field = f  component_version = 1 } } }",
         Case::Asset},
        {"dillen.authoring.presentation_query_subject_unknown",
         "presentation_asset = { name = a.skin  kind = ui_binding "
         " queries = { query = { name = q  subject = unsupported } } }",
         Case::Asset},
        {"dillen.authoring.presentation_query_subject_type",
         "presentation_asset = { name = a.skin kind = ui_binding "
         " queries = { query = { name = q subject = world subject_type = a.node "
         " result = expression expression = 1 } } }",
         Case::Asset},
        {"dillen.authoring.presentation_query_cardinality_unknown",
         "presentation_asset = { name = a.skin  kind = ui_binding "
         " queries = { query = { name = q  subject = entity "
         "   cardinality = a_few  component = a.c  component_field = f "
         "   component_version = 1 } } }",
         Case::Asset},
        {"dillen.authoring.presentation_query_direction_unknown",
         "presentation_asset = { name = a.skin  kind = ui_binding "
         " queries = { query = { name = q  subject = entity "
         "   component = a.c  component_field = f  component_version = 1 "
         "   relation = a.link  relation_direction = sideways } } }",
         Case::Asset},
        // A digest with nothing to digest. The payload is optional; claiming
        // one that is not there is still a mistake worth naming.
        {"dillen.authoring.presentation_asset_digest_invalid",
         "presentation_asset = { name = a.skin  kind = ui_binding "
         " asset_digest = \"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee\" }",
         Case::Asset},
        {"dillen.authoring.presentation_asset_root_expected",
         "mechanism_template = { name = a.b  version = 1 }",
         Case::Asset},
        {"dillen.authoring.role_binding_duplicate",
         "mechanism_spawn = { name = a.spawn  mechanism = a.mech "
         " definition = a.def  count = 1  roles = { "
         "   home = { entity = { entity_type = a.place "
         "     definition = a.first } } "
         "   home = { entity = { entity_type = a.place "
         "     definition = a.second } } } }",
         Case::Spawn},
    };
    std::size_t caseIndex = 0;

    for (const Case& probe : cases)
    {
        // 仅追踪深度压力测试，避免把原有诊断用例的日志淹没。
        const bool trace =
            (probe.expectSuccess && probe.expectedDepth >= 500)
            || std::string_view(probe.code)
                == "dillen.authoring.semantic_effect_block_too_deep";

        // 这个哨兵必须定义在 SourceBuffer 等变量之前：
        // C++ 局部变量按逆序析构，因此它的输出表示所有测试局部变量
        // 已正常析构完毕；如果析构时栈溢出，该日志不会出现。
        struct TraceAfter
        {
            bool enabled = false;
            const char* message = nullptr;

            ~TraceAfter()
            {
                if (enabled)
                    std::cerr << "[TRACE] " << message << std::endl;
            }
        };

        const auto traceMark = [trace](const char* message)
        {
            if (trace)
                std::cerr << "[TRACE] " << message << std::endl;
        };

        TraceAfter afterCase{trace, "all case locals destroyed"};
        std::cerr << "[CASE " << caseIndex++ << "] "
                  << probe.code << std::endl;

        const bool isSpawn = probe.front == Case::Spawn;
        const bool isEntityTable = probe.front == Case::EntityTable;
        const bool isAsset = probe.front == Case::Asset;
        const bool isSpawnTable = probe.front == Case::SpawnTable;

        traceMark("before SourceBuffer construction");
        TraceAfter afterSource{trace, "SourceBuffer destroyed"};
        parser::SourceBuffer source(
            1,
            isSpawn
                ? "diagnostics/case.dspawn"
                : (isEntityTable
                    ? "diagnostics/case.dentitytable"
                    : (isAsset
                        ? "diagnostics/case.dasset"
                        : (isSpawnTable
                            ? "diagnostics/case.dspawntable"
                            : "diagnostics/case.dalgorithm"))),
            {},
            probe.source,
            parser::SourceEncoding::Utf8
        );
        traceMark("SourceBuffer constructed");

        TraceAfter afterDiagnostics{trace, "DiagnosticBag destroyed"};
        parser::DiagnosticBag diagnostics;
        traceMark("DiagnosticBag constructed");

        TraceAfter afterCursor{trace, "ParserCursor destroyed"};
        traceMark("before ParserCursor construction");
        parser::ParserCursor cursor(source, diagnostics);
        traceMark("ParserCursor constructed");

        TraceAfter afterArtifact{trace, "ParseArtifact destroyed"};
        parser::ParseArtifact artifact;
        traceMark("ParseArtifact constructed");
        traceMark("before front-end parse");

        const bool parsed = probe.front == Case::Ruleset
            ? authoring::ParseRuleset(cursor, artifact)
            : isSpawn
                ? authoring::ParseMechanismSpawn(cursor, artifact)
                : (isEntityTable
                    ? authoring::ParseEntityTable(cursor, artifact)
                    : (isAsset
                        ? authoring::ParsePresentationAsset(cursor, artifact)
                        : (isSpawnTable
                            ? authoring::ParseSpawnTable(cursor, artifact)
                            : authoring::ParseAlgorithmDescriptor(
                                cursor, artifact))));

        if (trace)
            std::cerr << "[TRACE] front-end parse returned: "
                      << (parsed ? "true" : "false")
                      << ", errors=" << diagnostics.ErrorCount()
                      << std::endl;

        if (probe.expectSuccess)
        {
            if (!parsed || diagnostics.HasErrors())
            {
                std::cerr
                    << "diagnostic contract: valid deep nesting rejected: "
                    << probe.code << '\n';

                for (const auto& diagnostic : diagnostics.All())
                    std::cerr << "  " << diagnostic.code << '\n';

                ++failures;
                traceMark("invalid success case: leaving scope");
                continue;
            }

            traceMark("before ParseArtifact::As<AlgorithmDescriptorDocument>");
            const auto* document =
                artifact.As<authoring::AlgorithmDescriptorDocument>();
            traceMark("ParseArtifact::As returned");

            if (!document || !document->value.semanticProgram)
            {
                std::cerr
                    << "diagnostic contract: semantic IR missing: "
                    << probe.code << '\n';

                ++failures;
                continue;
            }

            const auto& program = *document->value.semanticProgram;
            const auto stage =
                program.stages.find(kernel::AlgorithmEntryPoint::Tick);

            if (stage == program.stages.end()
                || stage->second.size() != 1)
            {
                std::cerr
                    << "diagnostic contract: tick stage missing: "
                    << probe.code << '\n';

                ++failures;
                continue;
            }

            const kernel::AlgorithmSemanticEffectBlock* block =
                &stage->second.front().effectBlock;
            std::size_t actualDepth = 0;
            bool structureValid = true;
            traceMark("begin iterative IR depth verification");

            while (!block->blocks.empty())
            {
                if (block->blocks.size() != 1)
                {
                    structureValid = false;
                    break;
                }

                block = &block->blocks.front();
                ++actualDepth;

                if (trace && actualDepth % 64 == 0)
                    std::cerr << "[TRACE] IR depth reached "
                              << actualDepth << std::endl;

                if (actualDepth > probe.expectedDepth)
                {
                    structureValid = false;
                    break;
                }
            }

            if (trace)
                std::cerr << "[TRACE] IR traversal finished, depth="
                          << actualDepth << std::endl;

            if (!structureValid
                || actualDepth != probe.expectedDepth
                || block->effects.size() != 1
                || block->scope.name != "deepest_scope")
            {
                std::cerr
                    << "diagnostic contract: deep IR structure mismatch: "
                    << probe.code
                    << " expected=" << probe.expectedDepth
                    << " actual=" << actualDepth << '\n';

                ++failures;
                continue;
            }

            // 使用 std::cerr + std::endl 强制刷新，避免 CTest 缓冲
            // stdout，让已完成的解析被误判为解析期间崩溃。
            std::cerr << "[PASS] " << probe.code
                      << " depth=" << actualDepth << std::endl;
            traceMark("success case: about to destroy local objects");
            continue;
        }

        bool sawCode = false;
        for (const parser::Diagnostic& diagnostic : diagnostics.All())
        {
            if (diagnostic.code == probe.code)
            {
                sawCode = true;
                if (!probe.expectedSpan.empty())
                {
                    const auto expectedOffset =
                        probe.source.find(probe.expectedSpan);
                    const auto matchesLocation =
                        [&](const parser::SourceLocation& location,
                            std::size_t expectedPosition)
                    {
                        if (location.source != source.Id()
                            || location.offset != expectedPosition
                            || expectedPosition > probe.source.size())
                        {
                            return false;
                        }

                        const std::string_view prefix(
                            probe.source.data(), expectedPosition);
                        const auto lastNewline = prefix.rfind('\n');
                        return location.line == 1 + std::count(
                            prefix.begin(), prefix.end(), '\n')
                            && location.column == expectedPosition + 1
                                - (lastNewline == std::string_view::npos
                                    ? 0 : lastNewline + 1);
                    };

                    if (parsed || diagnostics.ErrorCount() != 1
                        || diagnostic.severity
                            != parser::DiagnosticSeverity::Error
                        || expectedOffset == std::string::npos
                        || !matchesLocation(
                            diagnostic.span.begin, expectedOffset)
                        || !matchesLocation(
                            diagnostic.span.end,
                            expectedOffset + probe.expectedSpan.size())
                        || source.Slice(diagnostic.span) != probe.expectedSpan)
                    {
                        std::cerr
                            << "diagnostic contract: expected one rejection "
                               "at the exact source span for "
                            << probe.code << '\n';
                        ++failures;
                    }
                }
            }
        }

        if (parsed && !sawCode)
        {
            std::cerr << "diagnostic contract: source parsed cleanly but "
                      << probe.code << " was expected\n";
            ++failures;
        }
        else if (!sawCode)
        {
            std::cerr << "diagnostic contract: expected " << probe.code
                      << " but got:";
            for (const parser::Diagnostic& diagnostic : diagnostics.All())
                std::cerr << ' ' << diagnostic.code;
            std::cerr << '\n';
            ++failures;
        }

        traceMark("diagnostic case: about to destroy local objects");
    }

    {
        parser::SourceBuffer source(1, "diagnostics/namespaces.druleset", {},
            "root_ruleset = { name = a.root version = 1 required_context_namespaces = { a.content a.other } }",
            parser::SourceEncoding::Utf8);
        parser::DiagnosticBag diagnostics;
        parser::ParserCursor cursor(source, diagnostics);
        parser::ParseArtifact artifact;
        if (!authoring::ParseRuleset(cursor, artifact))
        {
            std::cerr << "diagnostic contract: valid namespace selection rejected\n";
            ++failures;
        }
        else
        {
            const auto* document = artifact.As<authoring::RulesetDocument>();
            const auto* root = document == nullptr ? nullptr
                : std::get_if<kernel::RootRulesetDefinition>(&document->value);
            if (root == nullptr || root->ruleset.requiredContextNamespaces
                    != std::vector<std::string>{"a.content", "a.other"})
            {
                std::cerr << "diagnostic contract: namespace selection was not retained\n";
                ++failures;
            }
        }
    }

    for (const auto& test : std::vector<std::pair<std::string, bool>>{
        {"require_trigger = yes trigger = { literal = yes }", true},
        {"require_trigger = yes trigger = { literal = no }", true},
        {"require_trigger = yes", false}, {"", false}, {"trigger = { literal = yes }", false}})
    {
        parser::SourceBuffer source(1, "diagnostics/pure_assertion.dalgorithm", {},
            "algorithm_descriptor = { name = a.assertion version = 1 backend = declarative entry_points = { tick } "
            "semantic_program = { tick = { effect_block = { scope = { root = invocation } " + test.first + " } } } }",
            parser::SourceEncoding::Utf8);
        parser::DiagnosticBag diagnostics;
        parser::ParserCursor cursor(source, diagnostics);
        parser::ParseArtifact artifact;
        const bool parsed = authoring::ParseAlgorithmDescriptor(cursor, artifact) && cursor.AtEnd() && !diagnostics.HasErrors();
        if (parsed != test.second)
        {
            std::cerr << "diagnostic contract: pure required assertion acceptance mismatch: " << test.first << '\n';
            ++failures;
        }
    }

    if (failures != 0)
    {
        std::cerr << "diagnostic contract: " << failures << " failure(s)\n";
        return 2;
    }

    std::cout << "Authoring diagnostic contract: passed ("
              << frozen.size() << " frozen codes, "
              << (sizeof(cases) / sizeof(cases[0]))
              << " triggered end to end)\n";
    return 0;
}
