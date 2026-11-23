Round 8 technology handoff
=========================

Current closeout scope (2026-11-15)
----------------------------------
The user approved sealing verified work and transferring remaining functions.
Historical levels/progress, queue admission/cancellation and the verified daily
research/construction slice form the checkpoint, subject to the root report's
actual results. National aggregates, activation/decay, missing Definitions,
model fallback and unit upgrade scheduling transfer to round 9 before military
tasks; autonomous research selection remains round 11. The network prototype
is now explicitly deferred by content, not claimed as complete supply.

Historical fractional levels (2026-11-15)
-----------------------------------------
The user requires historical fractions to affect actual research progress.
The content import explicitly reads technology values as Decimal into the
transient projects.history_technology Object. The initial ContextProgram
dillen.technology.initialization::history splits each nonnegative value into
floor(value) in projects.levels and 100*(value-floor(value)) percent toward the
next level in projects.research_progress. It then clears the input Object and
marks technology_initialized. Repeating initialization is a no-op; negative
input rejects the transaction. Unrelated Integer fields remain strict.

Unselected progress does not implicitly enqueue research. queue_research moves
it into the existing queue's progress field and removes the dormant map entry;
cancel_project returns the latest queue progress to that map. Consequently
there is one authoritative progress value, consumed by the existing daily
research calculation. The existing persistence format saves both states.
Missing technology Definitions still reject admission; in particular GER's
industral_efficiency history is retained but does not invent a static definition.
Original GER/JAP texts and their source locations are unchanged.

The two fractional base values are visible at 1933.1.1. At 1936.1.1, later
dated history has replaced GER's value with 4 (1935.12.1) and JAP's with 3
(1935.1.1). Initialization splits the final date-selected value, not every
earlier assignment: superseded fractions must not survive as dormant progress.

This fraction-splitting rule is the user's Dillen requirement, not a verified
behavior of the reference history reader. Existing SHA-bound exports show
005ECA90 -> 00A69540 -> 00B969F1 -> _atol, then CTechnologyChange -> 00533190
writing the integer level at +218 without a progress write at +228. The separate
CTechnologyStatus reader 00532230 reads level and progress as two values, and
00532430 writes them separately. Neither establishes that a historical 3.5 is
split into level 3 and 50% progress. No new runtime observation was performed.
Current integrated acceptance is recorded in the root development report.

Historical failure: the initial daily check exhausted its 64,000,000 instruction
limit at daily.dalgorithm:2277 (63,999,434 consumed); construction also failed.
The closeout fixes query frame-copy overhead and 30 full-owner scans for known
units, without increasing that budget. The user separately approved deferring
the incomplete supply network, explicitly declared in content and the window.
On 2026-11-16 the final research-verified-4 window test passed: historical 50%
became 50.24% after one actual day with leadership allocation 1, with identical
save/reload continuation and cancellation preserving progress. Construction's
final verified-4 test passed too. These results do not accept network mode or
the deferred military/transport/economic mechanisms; see the root report.

Changed files (workspace-relative, final handoff)
-----------------------------------------------
Dillen-Game/common/static_contracts/static/schemas/research.ddefschema
Dillen-Game/common/static_contracts/static/schemas/technology_rules.ddefschema
Dillen-Game/common/static_contracts/static/schemas/technology_category_group.ddefschema
Dillen-Game/common/static_contracts/static/schemas/technology_unit_model.ddefschema
Dillen-Game/history/countries/source_layout.dsource
Dillen-Game/history/units/source_layout.dsource
Dillen-Game/events/source_layout.dsource
Dillen-Game/country/mechanisms/algorithms/daily.dalgorithm
Dillen-Game/technology/native/source_layout.dsource
Dillen-Game/technology/native/models.dsource
Dillen-Game/common/static/definitions/research_rules.dstatic
Dillen-Game/units/models/load_order.txt
Dillen-Game/technology/native/algorithms/programs.dsource
Dillen-Game/technology/native/algorithms/unit_attributes.dsource
Project-Dillen/docs/round8/technology-integration.rst

Scope and execution
-------------------
No C++, application, package fingerprint, main memorandum, raw technology,
production spending, transport movement, or Kernel scheduler changes.
Daily edits are confined to research, its synchronous technology-derived
attribute refresh, and the copied practice_read formulas in production.
Other production logic and supply/convoy/strategic bodies are preserved.
Everything in daily runs inside its existing read_own_writes transaction.
No call_context is used for a synchronous return, allow check, gain, or attributes.
The two .dsource helper bindings are operator libraries. Their requests.txt paths
are unused; no request file or Context Program selection is required.
Do NOT resurrect the earlier practice_read/practice_gain call_context examples.

Production practice interface
-----------------------------
Library: game.technology.algorithms in algorithms/programs.dsource.
Native callers may import its operators and execute apply_practice_read = yes
or apply_practice_gain = yes inline. Declarative daily callers must inline the
same body; there is no synchronous Algorithm subroutine API in this engine.
Caller context is a country. Temporary parameters are members of EXISTING
dillen.country.projects.work; neither the project nor stockpiles are copied:
  practice_category: String, exact common/technology.txt category
  practice_modifier: Decimal, required for read
  practice_gain: Decimal >= 0, required for gain
Read outputs: work.practice_value, work.practice_discount, work.practice_knowledge.
Authoritative knowledge remains ONLY projects.knowledge[category].
Unknown categories, absent knowledge, or missing inputs fail; no zero defaults.
p = max(0, knowledge[category]); this clamped value is work.practice_value.
Discount = min(.99, f(p-5)*(p<5?.1:.05) + practice_modifier),
where f(x)=x for x<=1 and sqrt(x) for x>1. In particular p>6 uses
sqrt(p-5)*.05, not (p-5)*.05. The modifier and .99 cap apply afterwards.
This follows 004E1AC0 / 00A9CEC0 and phase_07/economy_politics.txt:123-124;
use of the existing IR sqrt is NOT a claim of fixed-point bitwise equivalence.
Research knowledge = .1*f(clamp(p,0,20)-5), f(x)=x if x<=1 else sqrt(x).
Gain = clamp(current + gain/max(1,current/gain_divisor),0,maximum_ability).
Rules currently explicitly transcribe defines.lua values divisor=10, maximum=99,
base_decay=-.025, year_impact=1.5. This is NOT a live Lua-to-static binding.
The category source must include common/technology.txt (main thread owns masks).

Actual unit components and consumers
-----------------------------------
Library: game.technology.unit_attributes in algorithms/unit_attributes.dsource.
Native inline effects:
  refresh_unit_technology_attributes = yes
  install_unit_technology_component = { technology = <key> level = <integer> }
Subject: a typed dillen.force.node, with its existing values.type reference.
Do not queue these through call_context and then read their outputs synchronously.

Actual installed levels have ONE authoritative map:
  dillen.force.node.values.technology_components[technology] -> Integer.
They are NOT country.projects.levels, and historical_model is NOT a tech level.
Initialization matches an explicit unit_model static record by unit type/model
and builder if authored, otherwise the owning country's tag. This exact content
lookup is not a claim to reproduce every original fallback/model selection branch.
The four original JAP/USA Ships/Planes files contain 155 records selected by
154 unique model selectors. The user approved explicit last-record-wins for
duplicate model identities; models/load_order.txt declares the file order,
and each selector declares duplicate_definitions=last with that order source.
The two JAP seaplane_carrier.1 source blocks remain unchanged; the record at
line 430 wins over line 250, with its source location retained. This policy
does not change duplicate_fields=reject inside a single model record.
history/units now also preserves builder. Components initialize only if the map
is absent; subsequent refreshes NEVER reset installed levels to historical or
national levels. technology_model stores the typed source reference.
technology_component_status reports explicit model resolution/missing mapping.
Duplicate or negative model component levels fail instead of last-wins.

Integration corrected the static rules path: the technology virtual prefix
does not match the existing root static/definitions authoring template.
Research rules now belong to the common static content package, alongside
the common definitions from which the values are declared. No parser pattern
or Kernel rule was added to accommodate a misplaced file.

install_unit_technology_component is the INSTALL-COMPLETION hook, not an upgrade
scheduler or a payment engine. It requires an existing actual component, exactly
one level advancement, a country target not below the installed level, and the
technology's effective can_upgrade (absent means yes; explicit no is retained).
can_upgrade is a component-upgrade condition, NOT a research admission condition.
It updates that component and recomputes the
same unit and its direct transport parent in the SAME transaction. No automatic
national-tech-to-unit-component overwrite, free upgrade, or independent tick.

Transport outputs: EXISTING dillen.force.transport fields
  effective_weight / weight_ready
  effective_capacity / capacity_ready
  profile_source
Daily refresh handles typed subunits first, then direct division weight, navy
capacity and air capacity by summing verified regiment/ship/wing profiles.
Mixed/missing children do not become a valid zero-capacity or zero-weight parent.
Readiness is per field. The provider never supplies transport orders or manifests.

Leaf movement outputs: EXISTING dillen.force.transport.actual Object
  maximum_speed: Decimal, plus maximum_speed_ready / maximum_speed_status
  range: Decimal, plus range_ready / range_status
The same provider body runs in refresh, install completion, and daily. Each
refresh erases only these two numeric keys, resets their readiness to no, and
publishes only from a present static base and complete actual contributions.
The complete catalog identifies 40 unit types with speed effects and 22 with
range effects; all their matching effect records are summed, not last-wins.
Other types may use base-only values ONLY inside the complete-catalog gate.
Status missing_static_base means no unit-definition base; status
missing_or_negative_actual_component_level means a contributing actual level
or its map is absent, or a level is negative. The node's existing
technology_component_status identifies missing historical model/mapping.
ready_catalog_invariant and ready_actual_components_or_catalog_invariant mean
the numeric field was published with ready=yes. Zero is still a real value;
movement consumers separately require positive speed and range on every leaf.
Catalog-count failure faults the existing refresh gate; it is not a fallback
or a successful missing-field profile. Wrong-kind component inputs also fault.
actual.attribute_stage=base_plus_installed_technology describes this output.
actual.country_modifier_status=missing_unproven_combination explicitly records
that national Modifier composition is not supplied; no multiplier is guessed.
Naval/air callers already consume these leaf actual fields and aggregate them.
No strategic_attack provider or strategic_attack_raw conversion is added.

Supply outputs: EXISTING dillen.supply.unit.inputs
  base_supplies = effective supply_consumption
  base_fuel = effective fuel_consumption
  max_strength = effective max_strength
Only these three owned input keys are erased/replaced during refresh; all other
supply inputs and all stockpiles are left intact. Missing fields stay absent.

Each effective field is base + sum(actual component level * per-level effect).
Optional, absent tech effect blocks are omitted explicitly; missing INSTALLED
levels for relevant contributions are NOT omitted. All seven fields require the
249-definition catalog coverage gate before publishing ready outputs.
A base-only output is allowed only for a field/type with no contribution in that
full catalog, or with a proved empty contributing set. This is not an unconditional
static fallback. For example transport_ship capacity is invariant in this catalog;
transport_plane capacity needs actual cargo_hold (source effect is +1 per level).
Weight can depend on components for chc_gundam/gurkha/paratrooper/ranger types.
Supply depends on those four plus hq; fuel depends on 13 ship types.
Other numeric/terrain/combat attributes and country-wide technology modifiers
are NOT yet wired to effective-property consumers.

Research changes
----------------
All 249 records are selected; 140 named root fields / nested known shapes are
declared. 99 root fields use repeat=collect (including unit blocks, activate
lists, bonus blocks and allow). No duplicate_fields=last, unknown-field exclusion,
token recovery success, manufactured Definition, or two-tech item_keys filter.
History mapping now covers 315 tech keys (249 catalog plus 66 history-only)
and all 48 theoretical/practical categories, preserving chronological machinery.
Daily reads every research bonus entry, checks typed allow conjunctions/disjunctions/
negations and owned-building/port/IC conditions before investment and repeat,
retains queue ordering and leftover progress, and applies the shared damped gain.
queue_research likewise traverses every List<Object> bonus group and category,
checks category registration and knowledge (including the completion category),
and uses the same allow and target-level rules as daily. The old five-category
Object admission is removed; no temporary admission state is written.
additional_offset=0 clears carryover; otherwise max(0,progress-100) is retained.

Nested allow binding and evaluation
-----------------------------------
The allow import retains root repeat=collect and now declares
key_case=lower_ascii and nested_repeat=collect. Only nested Object member keys
are folded; String values and explicit source_field spellings are unchanged.
allow.or, allow.and, allow.any_owned_province, allow.or.and and
allow.or.and.not are explicit List<Object> fields. Each named source assignment
is read as one List.element and appended in source order, including duplicate
OR/AND/NOT/scope blocks. Non-List duplicate members still use reject, not last.
The four mixed-case root mappings remain explicit and case-preserving:
for_the_occasion_brigade <- For_the_occasion_brigade, ger_ss <- GER_ss,
alpine_artillery_brigadeb <- alpine_artillery_brigadeB, and
artillery_brigadeb <- artillery_brigadeB. Their schema targets are lowercase.

queue_research and both daily research gates use the identical List traversal.
All root allow blocks and every child of the implicit AND must pass. Each OR
block is evaluated separately; sibling OR blocks are NOT merged. Within one OR,
each repeated AND block is a separate alternative. AND-block children are all
required; each NOT block negates its own conjunction. Repeated any_owned_province
blocks each require an owned province satisfying that block, not necessarily
the same province across different blocks. Empty allow remains true.

A validation pass precedes truth evaluation. At every schema depth only declared
leaf/block keys are accepted; integer/string reads retain strict value kinds.
Every referenced technology needs a present, typed country level, even below
NOT or in an unselected OR alternative. No absent level becomes zero or false
and then passes through NOT. has_building requires a uniquely registered building
source_key and a positive owned-province level; its String value is not folded.
Unknown keys, unknown building values, missing inputs and wrong kinds cannot
produce an admission match. Static unknown fields remain strict binding errors.
Ordered AND guards test keys before List/Object reads and level-map membership
before keyed reads. Full input validation is outside negation and precedes all
OR short-circuiting. No operator invocation or separate scheduler is introduced.
Main reports the generic binder built and six related static/native binding
checks passed; main also corrected the raw Artillery '='. The refreshed unified
inventory still has 249 records and zero syntax diagnostics. The newly named
glider_anti_tank_brigade.hard_attack Decimal is now declared in the research
schema; the existing unit-block source mapping is retained. No raw source was
edited by this content handoff. Centralized full-world startup remains main-owned.

Evidenced absence, level and year rules
-------------------------------------
AgentAnscombe's static findings supplied by the main thread close these defaults:
ctor 005339A0 creates an empty CAndTrigger (true), max_level=1, start_year=0,
first_offset=0, additional_offset=0 and can_upgrade=yes. The research Schema now
supplies exactly these absent-field values; allow is represented by an empty
List. Explicit source values and explicit conditions still take precedence.
This does not default missing knowledge or bypass nested/unknown allow syntax.

Reader 00534AC0 maps explicit max_level=0 to 1, retaining every nonzero value.
Content keeps the raw static max_level, including explicit 0 and negative values.
Admission/daily use a comparison branch: effective maximum is 1 ONLY when the
raw value is 0; otherwise it is the raw value. This is NOT max(1, raw_max_level),
and neither the raw tech file nor the stored static value is rewritten.

At 00535760 the target level must be <= that effective maximum. Independently,
additional_offset=0 restricts the target to 0..1. queue_research, daily investment
and post-completion requeue all apply both rules to target=current_level+1.
Thus a zero-offset technology cannot repeat to level 2 even if max_level is larger.
No research guard reads can_upgrade; it remains solely an upgrade constraint.

00533380 chooses the year by target level: below 2 uses start_year; level 2 uses
first_offset; above 2 uses first_offset+(target_level-2)*additional_offset.
The existing daily formula is retained: start_year at current_level<1, otherwise
first_offset+(current_level-1)*additional_offset. first_offset is the SECOND
level's absolute year, never start_year+first_offset.

Actual unresolved work -- not a completed/accepted round
-------------------------------------------------------
1. ArtilleryTechnologies.txt:112 previously contained:
     glider_anti_tank_brigade {
       hard_attack = 0.5
     }
   Main has applied the approved missing '=' correction. The newly named
   hard_attack field is included in the schema; this content-only handoff does
   not edit source text or its encoding/EOF handling.
2. Naval Technologies.txt:454+ has repeated OR and nested AND under one allow.
   The user has approved generic nested-key folding and nested List collection.
   Schema, allow mapping, queue admission and both daily research gates now use
   that contract as described above. Main reports binder build and six related
   checks passed; full-world acceptance remains main-owned. No duplicate is
   intentionally overwritten or omitted.
3. 66 history-only keys have no matching Definition in the eight current tech
   files. Their history is preserved; no stub definitions or borrowed base-game
   tech content are introduced. Full list: advanced_construction_engineering, agriculture, atomic_research, basing, battlefleet_concentration_doctrine, battleship_crew_training, carrier_crew_training, carrier_group_doctrine, carrier_task_force, census_tabulation_machine, civil_defence, civil_nuclear_research, coal_processing_technologies, combat_medicine, commander_decision_making, commerce_defence, construction_engineering, cruiser_crew_training, cruiser_warfare, decryption_machine, destroyer_antiaircraft, destroyer_armament, destroyer_armour, destroyer_crew_training, destroyer_engine, destroyer_escort_role, education, electronic_computing_machine, electronic_mechanical_egineering, encryption_machine, fire_control_system_training, first_aid, fleet_auxiliary_carrier_doctrine, fleet_auxiliary_submarine_doctrine, heavy_aa_guns, industral_efficiency, industral_production, isotope_seperation, light_cruiser_crew_training, light_cruiser_escort_role, lightcruiser_antiaircraft, lightcruiser_armament, mechnical_computing_machine, naval_underway_repleshment, nuclear_research, oil_refinning, oil_to_coal_conversion, radar, radar_training, radio, radio_detection_equipment, radio_technology, raremetal_refinning_techniques, rocket_engine, rocket_tests, sea_lane_defence, smallwarship_asw, spotting, steel_production, submarine_crew_training, supply_organisation, supply_production, supply_transportation, theorical_jet_engine, trade_interdiction_submarine_doctrine, unrestricted_submarine_warfare_doctrine.
4. Four model files do not cover most countries/land types. No guessed country
   default/model fallback or historical_model-to-every-tech conversion exists.
   Relevant missing actual levels keep that FIELD unresolved; invariant fields
   can still publish real profiles. The full binary fallback rule is not closed.
5. Research efficiency/nuclear modifiers, country technology aggregates
   (including supply throughput/tax), activation consumers, monthly decay, and
   upgrade payment/progress scheduling remain incomplete.
6. Main thread must include the new .dsource/.dstatic/model sources and contract
   schemas, own masks/fingerprints/attachment registration, and run central
   acceptance on the newly built build-render engine. No new scheduler is needed.

Evidence and checks
-------------------
Phase 08 tech_practical.txt; Phase 07 economy_politics.txt / land_units.txt;
Phase 04 production_and_research.txt; Phase 03 oob_materialization.txt Q104/Q107.
Binary evidence is static and SHA-bound to
a742e7ff65d90c1195f437431aa5eb4fbfdc2d1fd8ddaf7e86fcc96a0eb2ec47.
Existing unified syntax inventory was reused; no parser or C++ helper was written.
No build-native-integration, field-by-field probes, or central gameplay acceptance
was run by this agent. Syntax success alone is NOT strict bind/runtime acceptance.
The model-component uniqueness aggregate's missing brace was fixed in both
helper occurrences and the daily inline occurrence. The 11 edited schema/layout/
daily files then reported zero diagnostics with the existing syntax inventory.
After canonical-name repair, research schema, technology layout and daily were
checked again with zero syntax diagnostics. Full regression remains main-owned.
The empty practice validation sequences were also removed by merging validation
with the actual computations, NOT by dropping the computations: read now has eight
assignments, gain has one authoritative knowledge write. Helper and research
inline bodies both retain these formulas and contain no empty sequence blocks.
The final practice helper, unit helper, and daily passed the existing syntax
inventory again. requests.txt and unit_attribute_requests.txt DO NOT exist;
these are operator libraries, not registered callable Context interactions.
The final practice correction updates one helper read and ALL three read copies
currently in daily (two production reads, one research read). The two other
production practice blocks are gains, not discount reads, and remain unchanged.
All reads clamp practice at zero before applying the piecewise sqrt formula.
The speed/range provider is identical in both helper operators and daily.
Guards use ordered AND: unit type before relevant-field enumeration, map
presence before keyed level access, and level validity before calculation.
Consumer guards likewise test actual key presence before Decimal reads.
Executor And returns immediately on NoMatch/Fault; Or on Match/Fault, so these
guards do not evaluate missing keyed reads. This was checked from source, not
claimed as real-world startup acceptance. The five schema/layout/helper/daily
syntax checks report zero diagnostics; central runtime acceptance stays main-owned.
