// The one composition semantic this language has, pinned by behaviour.
//
// Every claim below is a rule an author can rely on and a rule a later change
// would silently break: whole-field replacement (never a deep merge), abstract
// templates never shipping, resolution not depending on declaration order,
// cycles reported rather than hung on, and a base disagreeing about type or
// schema version rejected rather than coerced.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

#include "static_definition_composition.hpp"

namespace {

using namespace dillen::kernel;

int failures = 0;

void Check(bool condition, const std::string& message)
{
    if (!condition)
    {
        std::cerr << "static Definition composition: " << message << '\n';
        ++failures;
    }
}

StaticDefinitionDraft MakeDraft(
    StaticDefinitionTypeId type,
    std::string name,
    std::uint32_t schemaVersion = 1
)
{
    StaticDefinitionDraft draft;
    draft.definition.type = type;
    draft.definition.canonicalName = std::move(name);
    draft.definition.id = StableStaticDefinitionId(
        type,
        draft.definition.canonicalName
    );
    draft.definition.schemaVersion = schemaVersion;
    draft.definition.source.sourceName = "probe";
    draft.definition.source.virtualPath = "tests/composition.dstatic";
    return draft;
}

const StaticDefinition* Find(
    const std::vector<StaticDefinition>& definitions,
    StaticDefinitionId id
)
{
    const auto iterator = std::find_if(
        definitions.begin(),
        definitions.end(),
        [id](const StaticDefinition& candidate)
        {
            return candidate.id == id;
        }
    );
    return iterator == definitions.end() ? nullptr : &*iterator;
}

bool HasIssue(
    const StaticDefinitionCompositionReport& report,
    StaticDefinitionCompositionIssueCode code
)
{
    return std::any_of(
        report.issues.begin(),
        report.issues.end(),
        [code](const StaticDefinitionCompositionIssue& issue)
        {
            return issue.code == code;
        }
    );
}

MechanismValue::List MakeList(std::vector<std::string> values)
{
    MechanismValue::List list;
    for (std::string& value : values)
    {
        list.push_back(MechanismValue(std::move(value)));
    }
    return list;
}

// --- whole-field replacement, including for lists and objects --------------
void ReplacementIsWholeField(StaticDefinitionTypeId type)
{
    StaticDefinitionDraft base = MakeDraft(type, "dillen.test.base");
    base.abstractTemplate = true;
    base.definition.fields["label"] = MechanismValue(std::string("base"));
    base.definition.fields["kept"] = MechanismValue(std::int64_t{7});
    base.definition.fields["tags"] = MechanismValue(
        MakeList({"alpha", "beta"})
    );
    MechanismValue::Object baseObject;
    baseObject["priority"] = MechanismValue(std::int64_t{1});
    baseObject["note"] = MechanismValue(std::string("from base"));
    base.definition.fields["metadata"] = MechanismValue(
        std::move(baseObject)
    );

    StaticDefinitionDraft child = MakeDraft(type, "dillen.test.child");
    child.base = base.definition.id;
    child.definition.fields["label"] = MechanismValue(std::string("child"));
    child.definition.fields["tags"] = MechanismValue(MakeList({"gamma"}));
    MechanismValue::Object childObject;
    childObject["priority"] = MechanismValue(std::int64_t{9});
    child.definition.fields["metadata"] = MechanismValue(
        std::move(childObject)
    );

    std::vector<StaticDefinition> output;
    StaticDefinitionCompositionReport report;
    Check(
        ComposeStaticDefinitions({base, child}, output, report),
        "a valid base/child pair was rejected"
    );
    Check(report.Success(), "a valid base/child pair reported issues");

    const StaticDefinition* composed = Find(output, child.definition.id);
    if (composed == nullptr)
    {
        Check(false, "the child Definition was not emitted");
        return;
    }
    const auto field = [composed](const std::string& name)
        -> const MechanismValue*
    {
        const auto iterator = composed->fields.find(name);
        return iterator == composed->fields.end() ? nullptr
                                                  : &iterator->second;
    };

    // Inherited untouched.
    const MechanismValue* kept = field("kept");
    Check(
        kept != nullptr
            && std::get_if<std::int64_t>(&kept->data) != nullptr
            && *std::get_if<std::int64_t>(&kept->data) == 7,
        "a field only the base declared was not inherited"
    );
    // Overridden scalar.
    const MechanismValue* label = field("label");
    Check(
        label != nullptr
            && std::get_if<std::string>(&label->data) != nullptr
            && *std::get_if<std::string>(&label->data) == "child",
        "the child did not override a scalar field"
    );
    // A list is REPLACED, not appended to. If this ever reports 3 elements,
    // someone has introduced the element-wise merge this language does not
    // have.
    const MechanismValue* tags = field("tags");
    const MechanismValue::List* tagList = tags == nullptr
        ? nullptr
        : std::get_if<MechanismValue::List>(&tags->data);
    Check(
        tagList != nullptr && tagList->size() == 1u,
        "a child list was merged with the base list instead of replacing it"
    );
    // An object is REPLACED wholesale: the base's `note` key is gone, because
    // the child declared the field at all. This is the deep merge the memo
    // forbids, asserted from the outside.
    const MechanismValue* metadata = field("metadata");
    const MechanismValue::Object* metadataObject = metadata == nullptr
        ? nullptr
        : std::get_if<MechanismValue::Object>(&metadata->data);
    Check(
        metadataObject != nullptr
            && metadataObject->size() == 1u
            && metadataObject->find("note") == metadataObject->end(),
        "a child object was key-merged with the base instead of replacing it"
    );

    // The abstract base ships with nothing.
    Check(
        Find(output, base.definition.id) == nullptr,
        "an abstract template was emitted as a concrete Definition"
    );
    Check(output.size() == 1u, "composition emitted an unexpected Definition");
}

// --- order independence and chain depth ------------------------------------
void OrderDoesNotMatter(StaticDefinitionTypeId type)
{
    StaticDefinitionDraft root = MakeDraft(type, "dillen.test.chain_root");
    root.abstractTemplate = true;
    root.definition.fields["tier"] = MechanismValue(std::string("root"));
    root.definition.fields["depth"] = MechanismValue(std::int64_t{0});

    StaticDefinitionDraft middle = MakeDraft(type, "dillen.test.chain_middle");
    middle.abstractTemplate = true;
    middle.base = root.definition.id;
    middle.definition.fields["tier"] = MechanismValue(std::string("middle"));

    StaticDefinitionDraft leaf = MakeDraft(type, "dillen.test.chain_leaf");
    leaf.base = middle.definition.id;
    leaf.definition.fields["name"] = MechanismValue(std::string("leaf"));

    // Declared child-first, so a base-before-child implementation would fail.
    std::vector<StaticDefinition> reversed;
    StaticDefinitionCompositionReport reversedReport;
    Check(
        ComposeStaticDefinitions(
            {leaf, middle, root},
            reversed,
            reversedReport),
        "a chain declared child-first was rejected"
    );
    std::vector<StaticDefinition> forward;
    StaticDefinitionCompositionReport forwardReport;
    Check(
        ComposeStaticDefinitions(
            {root, middle, leaf},
            forward,
            forwardReport),
        "a chain declared base-first was rejected"
    );
    Check(
        reversed.size() == 1u && forward.size() == 1u,
        "a three-deep chain did not emit exactly its one concrete Definition"
    );
    if (reversed.size() != 1u || forward.size() != 1u)
    {
        return;
    }
    Check(
        reversed.front().fields == forward.front().fields,
        "composition result depended on the order drafts arrived in"
    );
    const auto tier = reversed.front().fields.find("tier");
    Check(
        tier != reversed.front().fields.end()
            && std::get_if<std::string>(&tier->second.data) != nullptr
            && *std::get_if<std::string>(&tier->second.data) == "middle",
        "the nearest base did not win over the further one"
    );
    Check(
        reversed.front().fields.find("depth") != reversed.front().fields.end(),
        "a field from the far end of the chain was lost"
    );
}

// --- the rejections --------------------------------------------------------
void RejectsWhatItCannotResolve(StaticDefinitionTypeId type)
{
    {
        StaticDefinitionDraft orphan = MakeDraft(type, "dillen.test.orphan");
        orphan.base = StableStaticDefinitionId(type, "dillen.test.absent");
        std::vector<StaticDefinition> output;
        StaticDefinitionCompositionReport report;
        Check(
            !ComposeStaticDefinitions({orphan}, output, report)
                && HasIssue(
                    report,
                    StaticDefinitionCompositionIssueCode::BaseMissing),
            "a missing base was not reported"
        );
    }
    {
        // A two-node cycle. Without the active-state guard this is a stack
        // overflow rather than a diagnostic.
        StaticDefinitionDraft first = MakeDraft(type, "dillen.test.loop_a");
        StaticDefinitionDraft second = MakeDraft(type, "dillen.test.loop_b");
        first.base = second.definition.id;
        second.base = first.definition.id;
        std::vector<StaticDefinition> output;
        StaticDefinitionCompositionReport report;
        Check(
            !ComposeStaticDefinitions({first, second}, output, report)
                && HasIssue(
                    report,
                    StaticDefinitionCompositionIssueCode::BaseCycle),
            "a base cycle was not reported"
        );
    }
    {
        StaticDefinitionDraft self = MakeDraft(type, "dillen.test.self");
        self.base = self.definition.id;
        std::vector<StaticDefinition> output;
        StaticDefinitionCompositionReport report;
        Check(
            !ComposeStaticDefinitions({self}, output, report)
                && HasIssue(
                    report,
                    StaticDefinitionCompositionIssueCode::BaseCycle),
            "a Definition extending itself was not reported"
        );
    }
    {
        const StaticDefinitionTypeId other =
            StableStaticDefinitionTypeId("dillen.test.other_type");
        StaticDefinitionDraft base = MakeDraft(other, "dillen.test.foreign");
        base.abstractTemplate = true;
        StaticDefinitionDraft child = MakeDraft(type, "dillen.test.crossed");
        child.base = base.definition.id;
        std::vector<StaticDefinition> output;
        StaticDefinitionCompositionReport report;
        Check(
            !ComposeStaticDefinitions({base, child}, output, report)
                && HasIssue(
                    report,
                    StaticDefinitionCompositionIssueCode::BaseTypeMismatch),
            "a base of another type was not reported"
        );
    }
    {
        StaticDefinitionDraft base = MakeDraft(type, "dillen.test.v1", 1);
        base.abstractTemplate = true;
        StaticDefinitionDraft child = MakeDraft(type, "dillen.test.v2", 2);
        child.base = base.definition.id;
        std::vector<StaticDefinition> output;
        StaticDefinitionCompositionReport report;
        Check(
            !ComposeStaticDefinitions({base, child}, output, report)
                && HasIssue(
                    report,
                    StaticDefinitionCompositionIssueCode::
                        BaseSchemaVersionMismatch),
            "a base at another schema version was not reported"
        );
    }
    {
        // A long acyclic chain. The cycle guard does not catch this one, so
        // without the depth bound it is a stack overflow rather than an
        // error -- and the bulk form is generated, which is exactly what
        // produces a chain this shape by accident.
        std::vector<StaticDefinitionDraft> chain;
        const std::size_t length = kMaximumStaticDefinitionBaseDepth + 8u;
        for (std::size_t index = 0; index < length; ++index)
        {
            StaticDefinitionDraft link = MakeDraft(
                type,
                "dillen.test.deep_" + std::to_string(index)
            );
            link.abstractTemplate = index + 1u < length;
            if (index != 0)
            {
                link.base = StableStaticDefinitionId(
                    type,
                    "dillen.test.deep_" + std::to_string(index - 1u)
                );
            }
            chain.push_back(std::move(link));
        }
        std::vector<StaticDefinition> output;
        StaticDefinitionCompositionReport report;
        Check(
            !ComposeStaticDefinitions(chain, output, report)
                && HasIssue(
                    report,
                    StaticDefinitionCompositionIssueCode::BaseChainTooDeep),
            "an over-long base chain was followed instead of reported"
        );
        // And the same answer whichever end the walk starts from. The limit
        // has to be a property of the content: if it were the recursion
        // depth, memoization would let the identical chain pass or fail
        // depending on the order ids happened to sort in, so renaming one
        // Definition could decide whether its hierarchy compiles.
        std::vector<StaticDefinitionDraft> flipped(
            chain.rbegin(),
            chain.rend()
        );
        std::vector<StaticDefinition> flippedOutput;
        StaticDefinitionCompositionReport flippedReport;
        Check(
            !ComposeStaticDefinitions(flipped, flippedOutput, flippedReport)
                && HasIssue(
                    flippedReport,
                    StaticDefinitionCompositionIssueCode::BaseChainTooDeep),
            "the base chain limit depended on the order drafts arrived in"
        );

        // One link shorter than the limit still composes, so the bound is a
        // bound and not an off-by-one that rejects legal hierarchies.
        std::vector<StaticDefinitionDraft> legal(
            chain.begin(),
            chain.begin()
                + static_cast<std::ptrdiff_t>(
                    kMaximumStaticDefinitionBaseDepth)
        );
        legal.back().abstractTemplate = false;
        std::vector<StaticDefinition> legalOutput;
        StaticDefinitionCompositionReport legalReport;
        Check(
            ComposeStaticDefinitions(legal, legalOutput, legalReport)
                && legalOutput.size() == 1u,
            "a chain just inside the limit was rejected"
        );
    }
    {
        StaticDefinitionDraft first = MakeDraft(type, "dillen.test.twice");
        StaticDefinitionDraft again = MakeDraft(type, "dillen.test.twice");
        std::vector<StaticDefinition> output;
        StaticDefinitionCompositionReport report;
        Check(
            !ComposeStaticDefinitions({first, again}, output, report)
                && HasIssue(
                    report,
                    StaticDefinitionCompositionIssueCode::DuplicateDraft),
            "a Definition declared twice was not reported"
        );
    }
}

// --- the no-composition path is byte-identical to no composition at all ----
void PlainDraftsPassThrough(StaticDefinitionTypeId type)
{
    StaticDefinitionDraft plain = MakeDraft(type, "dillen.test.plain");
    plain.definition.fields["label"] = MechanismValue(std::string("plain"));
    std::vector<StaticDefinition> output;
    StaticDefinitionCompositionReport report;
    Check(
        ComposeStaticDefinitions({plain}, output, report)
            && output.size() == 1u,
        "a draft with no base did not pass through composition"
    );
    if (output.size() == 1u)
    {
        Check(
            output.front().fields == plain.definition.fields
                && output.front().id == plain.definition.id
                && output.front().canonicalName
                    == plain.definition.canonicalName
                && output.front().schemaVersion
                    == plain.definition.schemaVersion,
            "composition altered a Definition that declared no base"
        );
    }
}

}

int main()
{
    const StaticDefinitionTypeId type =
        StableStaticDefinitionTypeId("dillen.test.composed");

    ReplacementIsWholeField(type);
    OrderDoesNotMatter(type);
    RejectsWhatItCannotResolve(type);
    PlainDraftsPassThrough(type);

    if (failures != 0)
    {
        std::cerr << "static Definition composition: " << failures
                  << " check(s) failed\n";
        return 1;
    }
    std::cout << "static Definition composition: passed\n";
    return 0;
}
