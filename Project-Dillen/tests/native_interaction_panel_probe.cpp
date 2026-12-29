#include <algorithm>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "file_catalog.hpp"
#include "gui_asset_catalog.hpp"
#include "gui_draw_list.hpp"
#include "gui_text_layout.hpp"
#include "native_interaction_panel.hpp"
#include "standalone_session.hpp"
#include "text_atlas.hpp"
#include "assembly_acceptance.hpp"

namespace {

using namespace dillen;
namespace gui = presentation::gui;
int failures = 0;

void Check(bool condition, const std::string& message)
{
    if (!condition)
    {
        ++failures;
        std::cerr << "interaction panel: " << message << '\n';
    }
}

adapter::NativeInteractionPanelSpec PanelSpec()
{
    return {"event", "dillen_event_panel", "event_options", "event.options", "event.choose"};
}

gui::GuiLayoutContext Layout(const adapter::NativeInteractionPanel& panel)
{
    auto context = panel.Data().MakeLayoutContext();
    context.localizationResolver = [](std::string_view key) { return "localized:" + std::string(key); };
    return context;
}

bool Carries(const std::vector<gui::GuiTextCommand>& commands, const std::string& text)
{
    return std::any_of(commands.begin(), commands.end(), [&](const auto& command) {
        return command.text == text;
    });
}

std::shared_ptr<parser::NativeSourceDocument> Variant(
    const parser::NativeSourceDocument& original, std::string bytes)
{
    parser::NativeSourceBinding binding;
    binding.name = "sample.ui.variant";
    binding.pattern = "sample.txt";
    binding.contentType = "sample.ui";
    binding.interactions = {original.interactions.front().layout};
    binding.operators = original.Operators();
    parser::DiagnosticBag diagnostics;
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    if (!parser::RegisterNativeSourceBindings({binding}, templates, parsers, diagnostics)) return {};
    const auto source = std::make_shared<const parser::SourceBuffer>(910, std::string(original.source->VirtualPath()),
        std::string(original.source->PhysicalPath()), std::move(bytes));
    parser::ParseArtifact artifact;
    if (!parsers.All().front().parseSource(source, diagnostics, artifact)) return {};
    const auto* document = artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
    return document ? *document : nullptr;
}

bool CheckPendingAudience(const std::shared_ptr<const parser::NativeSourceDocument>& document,
    const runtime::KernelRuntime& authority, const runtime::SemanticEffectArguments& arguments)
{
    const auto& interaction = document->interactions.front();
    presentation_contract::PresentationAsset asset;
    asset.kind = "gui_interaction_binding";
    asset.properties = {
        {"content_type", document->contentType}, {"namespace", interaction.layout.identityNamespace},
        {"list", "sample.directory"}, {"subject_role", "actor"}, {"data_prefix", "sample"},
        {"window", "sample.window"}, {"choice_list", "sample_choices"}, {"choice_source", "sample.choices"},
        {"choice_action", "sample.choose"}
    };
    adapter::NativeInteractionBinding binding;
    std::string message;
    if (!binding.Bind(asset, {document}, authority.Catalog(), message)) return false;
    runtime::PendingContextCall call;
    call.sequence = 1;
    call.dueTick = authority.Query().Tick();
    call.program = kernel::StableContextProgramId(interaction.layout.identityNamespace + "::" + interaction.identity);
    call.arguments = arguments;
    if (!binding.AcceptsPending(call, authority)) return false;
    ++call.dueTick;
    if (binding.AcceptsPending(call, authority)) return false;
    --call.dueTick;
    asset.properties["pending_recipient_component"] = "sample.missing_session";
    if (binding.Bind(asset, {document}, authority.Catalog(), message)) return false;
    asset.properties["pending_recipient_type"] = interaction.layout.subjectEntityType;
    asset.properties["pending_recipient_guard"] = "ready";
    asset.properties["pending_recipient_field"] = "recipient";
    asset.properties["pending_subject_type"] = "sample.location";
    asset.properties["pending_relation"] = "sample.owns";
    if (binding.Bind(asset, {document}, authority.Catalog(), message)) return false;
    asset.properties["pending_direction"] = "incoming";
    if (!binding.Bind(asset, {document}, authority.Catalog(), message) || binding.AcceptsPending(call, authority)) return false;
    adapter::NativeInteractionPanel panel;
    adapter::NativeInteractionBinding::Subjects subjects{{"actor", *arguments.subject}};
    return !binding.Open(call.program.value, subjects, panel, message, call.sequence)
        && !binding.OpenPending(call, authority, panel, {}, message)
        && !panel.Data().Find("sample.identity");
}

bool CheckAlternateLayout(const parser::NativeSourceDocument& original, const runtime::SemanticScopeSubject& actor,
    const kernel::FrozenRuntimeCatalog& catalog)
{
    auto source = std::make_shared<parser::NativeSourceDocument>();
    source->structured = true;
    source->contentType = original.contentType;
    auto& interaction = source->interactions.emplace_back(original.interactions.front());
    interaction.layout.contextRoles = {{"site", "sample.site", "zero_or_one", "empty", {}}};
    using Binding = adapter::NativeInteractionBinding;
    presentation_contract::PresentationAsset asset;
    asset.kind = "gui_interaction_binding";
    asset.properties = {
        {"content_type", source->contentType}, {"namespace", interaction.layout.identityNamespace},
        {"list", "sites"}, {"subject_role", "actor"}, {"data_prefix", "sample"},
        {"window", "site_window"}, {"choice_list", "site_buttons"}, {"choice_source", "site.choices"},
        {"choice_action", "sample.choose"}, {"choice_stride", "45"}, {"choice_last_offset", "565"}
    };
    std::string message;
    std::map<std::string, Binding> bindings;
    if (!bindings["site"].Bind(asset, {source}, catalog, message)) return false;
    asset.properties["list"] = "actors";
    asset.properties["window"] = "actor_window";
    asset.properties["choice_list"] = "actor_buttons";
    asset.properties["choice_source"] = "actor.choices";
    asset.properties["choice_stride"] = "30";
    asset.properties["role.site"] = "location";
    asset.properties["layout_binding"] = "site";
    auto& binding = bindings["actor"];
    if (binding.Bind(asset, {source}, catalog, message)) return false;
    asset.properties["layout_role"] = "absent";
    if (binding.Bind(asset, {source}, catalog, message)) return false;
    asset.properties["layout_role"] = "site";
    if (!binding.Bind(asset, {source}, catalog, message) || binding.LinkLayout({}, message)
        || !binding.LinkLayout(bindings, message)) return false;
    adapter::NativeInteractionPanel panel;
    Binding::Subjects subjects{{"actor", actor}};
    const auto row = binding.FindIdentity(interaction.identity);
    if (!binding.Open(row, subjects, panel, message) || panel.Spec().windowName != "actor_window"
        || !panel.Data().FindList("actor.choices")) return false;
    subjects["location"] = actor;
    if (binding.Open(row, subjects, panel, message)) return false;
    subjects["location"].type = kernel::StableEntityTypeId("sample.site").value;
    if (!binding.Open(row, subjects, panel, message, 93) || panel.Spec().contextCallSequence != 93
        || panel.Spec().windowName != "site_window" || panel.Spec().choiceListName != "site_buttons"
        || panel.Spec().choiceStride != 45 || panel.Data().FindList("actor.choices")) return false;
    const auto* choices = panel.Data().FindList("site.choices");
    return choices && !choices->items.empty()
        && std::get<std::int64_t>(*choices->items.back().Find("offset_y")) == 565;
}

bool CheckDirectSubmission(host::StandaloneSession& session, runtime::SemanticEffectArguments arguments,
    const kernel::AlgorithmExecutionPolicy& policy)
{
    std::shared_ptr<const parser::NativeSourceDocument> source;
    for (const auto& document : session.NativeSources())
        if (document->bindingName == "game.decisions.global_flags") source = document;
    if (!source) return false;
    const auto type = kernel::StableEntityTypeId("dillen.world.state");
    const auto world = kernel::StableEntityId(kernel::StableEntityDefinitionId(type, "sample.event.world"));
    const auto flags = kernel::StableComponentTypeId("dillen.script.flags");
    const auto slot = session.Catalog().ResolveComponentFieldSlot(flags, 1, "flags");
    if (!slot) return false;
    const auto read = [&]() { return session.World().Components().Find(world, flags)->values[slot->value]; };
    const auto baseline = read();
    auto enabled = std::get<kernel::MechanismValue::Object>(baseline.data);
    enabled["new_core_native_decision_direct_enable"] = kernel::MechanismValue(true);
    const auto write = [&](const kernel::MechanismValue& value) {
        kernel::WorldTransaction transaction;
        transaction.commands.push_back(kernel::WorldCommand::SetComponentField(world, flags, *slot, value));
        return session.Runtime().ApplyImmediate(transaction, 0);
    };
    arguments.roles = {std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity, type.value, world.value}}};
    auto spec = PanelSpec();
    spec.submitWithoutChoice = true;
    spec.visibilityPredicate = "potential";
    adapter::NativeInteractionPanel panel;
    std::string message;
    Check(panel.Open(source, 0, spec, arguments, message) && !panel.Refresh(session.Runtime(), policy)
        && !panel.Data().ResolveBool("event.visible"), "direct interaction ignores declared visibility");
    if (!write(kernel::MechanismValue(enabled))) return false;
    Check(panel.Refresh(session.Runtime(), policy) && panel.Data().ResolveBool("event.visible")
        && source->interactions.front().choices.empty(), "direct interaction fabricated an option or lost visibility");
    presentation_contract::PresentationAsset asset;
    asset.kind = "gui_interaction_binding";
    asset.properties = {
        {"content_type", source->contentType}, {"namespace", source->interactions.front().layout.identityNamespace},
        {"list", "sample.directory"}, {"subject_role", "actor"}, {"role.world", "world"},
        {"data_prefix", "sample"}, {"window", "sample.window"}, {"choice_list", "sample_choices"},
        {"choice_source", "sample.choices"}, {"choice_action", "sample.choose"}, {"submit_without_choice", "yes"},
        {"visibility_predicate", "potential"}, {"inspect_disabled", "yes"},
        {"directory_order", "eligible_reverse_then_disabled"}, {"directory_refresh", "disable_only"}
    };
    adapter::NativeInteractionBinding binding;
    if (!binding.Bind(asset, {source}, session.Catalog(), message)) return false;
    adapter::NativeInteractionBinding::Subjects subjects{
        {"actor", *arguments.subject},
        {"world", {kernel::AlgorithmSemanticScopeSubjectKind::Entity, type.value, world.value, {}}}
    };
    gui::GuiDataRegistry directory;
    const auto rowId = binding.FindIdentity(source->interactions.front().identity);
    const auto checkDirectory = [&](bool sameOpenDirectory, bool expected) {
        if (!binding.Publish(session.Runtime(), subjects, directory, policy, {}, message, sameOpenDirectory)) return false;
        const auto* row = directory.FindStableListItem(binding.ListName(), rowId);
        const auto* inspect = row ? std::get_if<bool>(row->Find("enabled")) : nullptr;
        return inspect && *inspect && binding.CanSubmit(*row) == expected;
    };
    Check(checkDirectory(false, true), "eligible row is not executable on opening");
    auto liveAsset = asset;
    liveAsset.properties["inspection_list"] = "sample.inspection";
    liveAsset.properties["inspection_open"] = "sample.open";
    adapter::NativeInteractionBinding live;
    Check(!live.Bind(liveAsset, {source}, session.Catalog(), message), "inspection accepts a disable-only directory");
    liveAsset.properties.erase("directory_refresh");
    if (!live.Bind(liveAsset, {source}, session.Catalog(), message)) return false;
    gui::GuiDataRegistry inspected;
    const auto refreshInspection = [&] {
        return live.Publish(session.Runtime(), subjects, inspected, policy, {}, message, true);
    };
    if (!refreshInspection()) return false;
    const auto* inspectedRow = inspected.FindStableListItem(live.ListName(), rowId);
    if (!inspectedRow) return false;
    gui::GuiListModel selection;
    selection.items.push_back(*inspectedRow);
    inspected.SetList("sample.inspection", selection);
    inspected.Set("sample.open", true);
    Check(refreshInspection() && inspected.ResolveBool("sample.open"), "live inspection lost its visible row");
    ++selection.items.front().id;
    inspected.SetList("sample.inspection", selection);
    Check(refreshInspection() && !inspected.ResolveBool("sample.open") && !inspected.FindList("sample.inspection"),
        "inspection matched the title rather than the stable row identity");
    --selection.items.front().id;
    inspected.SetList("sample.inspection", std::move(selection));
    inspected.Set("sample.open", true);
    const auto* rows = panel.Data().FindList("event.options");
    if (!rows || rows->size() != 1) return false;
    gui::GuiActionContext action;
    action.action = spec.choiceAction;
    action.phase = "click";
    action.windowName = spec.windowName;
    action.listName = spec.choiceListName;
    action.hasListItemId = true;
    action.listItemId = rows->items.front().id;
    if (!write(baseline)) return false;
    Check(checkDirectory(true, false), "a stale directory row remained executable");
    Check(refreshInspection() && !inspected.FindStableListItem(live.ListName(), rowId)
        && !inspected.ResolveBool("sample.open") && !inspected.FindList("sample.inspection"),
        "inspection remained open after losing visibility");
    const auto rejectedRevision = session.World().Revision();
    Check(panel.Submit(action, session.Runtime(), 0, policy).status == runtime::SemanticTransactionStatus::PreconditionRejected
        && session.World().Revision() == rejectedRevision && read() == baseline,
        "direct submission trusted visibility cached before state changed");
    if (!write(kernel::MechanismValue(enabled))) return false;
    Check(checkDirectory(true, false) && checkDirectory(false, true),
        "disabled row did not stay inspectable and locked until reopening");
    Check(refreshInspection() && inspected.FindStableListItem(live.ListName(), rowId)
        && !inspected.ResolveBool("sample.open"), "returning row reopened dismissed inspection");
    Check(panel.Open(source, 0, spec, arguments, message) && panel.Refresh(session.Runtime(), policy),
        "direct interaction failed to reopen");
    const auto reopenedRevision = session.World().Revision();
    Check(!panel.Submit(action, session.Runtime(), 0, policy) && session.World().Revision() == reopenedRevision,
        "old row identity submitted a different panel invocation");
    action.listItemId = panel.Data().FindList("event.options")->items.front().id;
    auto limited = policy;
    limited.instructionBudget = 0;
    Check(!panel.Submit(action, session.Runtime(), 0, limited) && session.World().Revision() == reopenedRevision,
        "direct submission bypassed query budget");
    Check(static_cast<bool>(panel.Submit(action, session.Runtime(), 0, policy))
        && !panel.Data().ResolveBool("event.open")
        && std::get<kernel::MechanismValue::Object>(read().data).count("new_core_native_decision_direct_result") == 1,
        "unnamed frozen entry was not submitted atomically");
    const auto committedRevision = session.World().Revision();
    Check(!panel.Submit(action, session.Runtime(), 0, policy) && session.World().Revision() == committedRevision,
        "direct submission repeated a closed invocation");
    spec.visibilityPredicate = "undeclared_visibility";
    Check(panel.Open(source, 0, spec, arguments, message) && !panel.Refresh(session.Runtime(), policy)
        && !panel.Data().ResolveBool("event.visible") && !panel.Message().empty(),
        "unknown visibility predicate became a visible executable action");
    return static_cast<bool>(write(baseline));
}

bool CheckCorpus(host::StandaloneSession& session, const gui::GuiWindowRuntime& window,
    const runtime::SemanticEffectArguments& arguments, const kernel::AlgorithmExecutionPolicy& policy)
{
    parser::DiagnosticBag diagnostics;
    parser::TemplateRegistry layoutTemplates;
    parser::ParserRegistry layoutParsers;
    parser::FileCatalog layouts;
    parser::ParseWorkspace layoutWorkspace;
    const auto fail = [&](const char* stage) {
        std::cerr << "corpus stage: " << stage << '\n';
        for (const auto& diagnostic : diagnostics.All())
            std::cerr << parser::FormatDiagnostic(diagnostic) << '\n';
        return false;
    };
    if (!parser::RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers)
        || !layouts.AddLayer({1, "events", "Dillen-Game/events", 0, {}, "events", {"source_layout.dsource"}})
        || !layouts.AddLayer({2, "event_operator_libraries", "Dillen-Game/units/native", 0, {}, "native",
            {"officers.dsource", "operations.dsource"}})
        || !layouts.AddLayer({3, "assembly_interactions", "Dillen-Game/assembly/interactions", 0, {}, "interactions",
            {"event_layouts.dsource"}})) return fail("layers");
    layoutTemplates.Freeze();
    layoutParsers.Freeze();
    if (!layouts.Build(layoutTemplates, diagnostics)
        || !layouts.Parse(layoutParsers, layoutWorkspace, diagnostics)) return fail("layouts");
    parser::TemplateRegistry templates;
    parser::ParserRegistry parsers;
    std::vector<parser::NativeSourceBinding> nativeBindings;
    for (const auto& file : layoutWorkspace.files)
    {
        const auto* bindings = file.result.artifact.As<std::vector<parser::NativeSourceBinding>>();
        if (!bindings) return fail("register");
        nativeBindings.insert(nativeBindings.end(), bindings->begin(), bindings->end());
    }
    if (!parser::RegisterNativeSourceBindings(nativeBindings, templates, parsers, diagnostics)) return fail("register");
    parser::FileCatalog catalog;
    parser::ParseWorkspace workspace;
    templates.Freeze();
    parsers.Freeze();
    if (!catalog.AddLayer({1, "events", "Dillen-Game/events", 0, {}, "events", {"**/*.txt"}})
        || !catalog.Build(templates, diagnostics) || !catalog.Parse(parsers, workspace, diagnostics)) return fail("parse");
    std::size_t documents = 0;
    std::size_t interactions = 0;
    std::size_t damaged = 0;
    std::size_t countries = 0;
    std::size_t provinces = 0;
    std::size_t choices = 0;
    std::map<std::string, std::size_t> occurrences;
    bool sawPicture = false;
    const auto revision = session.World().Revision();
    adapter::NativeInteractionPanel panel;
    for (const auto& file : workspace.files)
    {
        const auto* document = file.result.artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
        if (!document || !*document || (*document)->bindingName != "game.assembly.events")
            return fail("unexpected event document binding");
        ++documents;
        if (!(*document)->structured)
        {
            ++damaged;
            std::string message;
            Check(!panel.Open(*document, 0, PanelSpec(), arguments, message), "damaged source became a panel");
            continue;
        }
        for (std::size_t index = 0; index < (*document)->interactions.size(); ++index)
        {
            ++interactions;
            const auto& interaction = (*document)->interactions[index];
            if (interaction.identity.empty() || interaction.layout.identityNamespace != "dillen.events"
                || interaction.choices.empty()) return fail("incomplete event");
            ++occurrences[interaction.identity];
            countries += interaction.layout.subjectEntityType == "dillen.country";
            provinces += interaction.layout.subjectEntityType == "dillen.map.region";
            choices += interaction.choices.size();
            Check(interaction.identity != "20990001", "test event leaked into the game corpus");
            std::string message;
            if (!panel.Open(*document, index, PanelSpec(), arguments, message)) return false;
            const auto* options = panel.Data().FindList("event.options");
            Check(options && options->size() == interaction.choices.size(), "preview omitted a choice");
            for (const auto& field : interaction.fields)
            {
                const auto* entry = field.entry;
                if (field.role != parser::NativeInteractionFieldRole::Data || !entry->key
                    || !entry->value || entry->value->kind != syntax::NodeKind::Scalar) continue;
                if (entry->key->text == "title" || entry->key->text == "desc" || entry->key->text == "picture")
                {
                    const auto text = entry->value->scalar.kind == syntax::TokenKind::QuotedString
                        ? syntax::DecodeQuotedString(entry->value->scalar.text) : std::string(entry->value->scalar.text);
                    Check(panel.Data().ResolveText("event.fields." + std::string(entry->key->text)) == text,
                        "metadata scalar was changed during projection");
                }
            }
            panel.Refresh(session.Runtime(), policy);
            if (interaction.identity == "600")
            {
                const auto context = Layout(panel);
                const auto widgets = panel.ResolveWidgets(window, context);
                const auto commands = gui::BuildGuiRenderQueue(widgets, {});
                gui::GuiDrawListContext draw;
                draw.textureSize = [](std::string_view name, int& width, int& height) {
                    if (name != "Bzura") return false;
                    width = 320;
                    height = 180;
                    return true;
                };
                gui::GuiDrawListReport report;
                const auto quads = gui::BuildGuiDrawList(window.Interpreter(), commands, draw, report);
                sawPicture = std::any_of(quads.begin(), quads.end(), [](const auto& quad) {
                    return quad.texture == "Bzura";
                });
                Check(std::filesystem::exists(window.Interpreter().ResolveTexture("Bzura", "Dillen-Game/presentation")),
                    "declared picture does not resolve to the native asset");
                Check(Carries(window.BuildTextCommands(context), "localized:EVTNAME600"), "real Event title did not localize");
                Check(Carries(window.BuildListTextCommands("event_options", context), "localized:EVTOPTA600"),
                    "real Event option label did not localize");
                Check(!panel.Data().ResolveBool("event.ready"), "unbound event became executable");
                const auto row = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
                    return widget.listIndex >= 0;
                });
                Check(row != widgets.end() && !row->enabled, "unbound event option was not visibly disabled");
                if (options && !options->empty())
                {
                    gui::GuiActionContext action;
                    action.action = "event.choose";
                    action.phase = "click";
                    action.windowName = window.Name();
                    action.listName = "event_options";
                    action.listItemId = options->items.front().id;
                    action.hasListItemId = true;
                    Check(!panel.Submit(action, session.Runtime(), 0, policy), "preview bypassed semantic registration");
                }
            }
        }
    }
    const auto duplicateGroups = std::count_if(occurrences.begin(), occurrences.end(),
        [](const auto& entry) { return entry.second > 1; });
    Check(documents == 105 && interactions == 1321 && countries == 747 && provinces == 574
        && choices == 1961 && damaged == 0 && occurrences.size() == interactions && duplicateGroups == 0,
        "native Event corpus coverage changed: files=" + std::to_string(documents)
        + " events=" + std::to_string(interactions) + " countries=" + std::to_string(countries)
        + " provinces=" + std::to_string(provinces) + " choices=" + std::to_string(choices)
        + " damaged=" + std::to_string(damaged) + " identities=" + std::to_string(occurrences.size())
        + " duplicate_groups=" + std::to_string(duplicateGroups));
    Check(sawPicture && session.World().Revision() == revision, "corpus preview mutated authority or lost its picture");
    return true;
}

}

int main(int argumentCount, char** argumentsText)
{
    if (argumentCount == 5 && std::string_view(argumentsText[1]) == "--opening-initializer")
        return dillen::tests::CheckOpeningInitializer(argumentsText[2], argumentsText[3], argumentsText[4]);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly")
        return dillen::tests::CheckAssemblySession();
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-bind")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::Bindings);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-countries")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::Countries);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-operations")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::MilitaryOperations);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-funded-operations")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::FundedOperations);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-exile")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::Exile);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-exile-delivery")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::ExileDelivery);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-settlement")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::Settlement);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-intel")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::ProvinceIntel);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-auto-resources")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::AutoResources);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-patrol")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::Patrol);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-plan-powers")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::PlanPowers);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-delegated")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::Delegated);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-services")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::Services);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-victory")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::Victory);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-raid")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::Raid);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-interfaces")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::Interfaces);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-models")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::Models);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-expedition")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::Expedition);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-income")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::Income);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-payment")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::Payment);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-trade-channel")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::TradeChannel);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-air-supply")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::AirSupply);
    if (argumentCount == 2 && std::string_view(argumentsText[1]) == "--assembly-air-return")
        return dillen::tests::CheckAssemblySession(dillen::tests::AssemblyCheck::AirReturn);
    host::StandaloneSessionConfig config;
    config.sources = {
        {"country_contracts", "Dillen-Game/country/contracts", 0, {}, "", {}},
        {"map_contracts", "Dillen-Game/map/contracts", 0, {}, "", {}},
        {"area_contracts", "Dillen-Game/map/area_contracts", 0, {}, "", {}},
        {"diplomacy_contracts", "Dillen-Game/diplomacy/contracts", 0, {}, "", {}},
        {"events", "Dillen-Game/events", 0, {}, "",
            {"PrideOfTheFleet.txt", "pride_of_the_fleet.dsource", "packages/fleet_events.dpackage"}},
        {"script_contracts", "Dillen-Game/common/contracts", 0, {}, "", {}},
        {"calendar_contracts", "Dillen-Game/common/static_contracts", 0, {}, "", {}},
        {"global_flags", "Project-Dillen/tests/fixtures/native_flag_interactions/events", 0, {}, "",
            {"NewCoreNativeEffectProbe.txt", "global_flags.dsource", "packages/global_flag_events.dpackage"}},
        {"fixture", "Project-Dillen/tests/fixtures/native_event_session", 0, {}, "", {}},
        {"decisions", "Project-Dillen/tests/fixtures/native_flag_interactions/decisions", 0, {}, "decisions",
            {"NewCoreNativeEffectProbe.txt", "global_flags.dsource", "native/packages/global_flag_decisions.dpackage"}},
        {"event_gui", "Dillen-Game/presentation/events", 0, {}, "", {}},
        {"native_interface", "Dillen-Game/presentation/interface", 0, {}, "",
            {"core.dasset", "eu3dialog.dasset", "eventwindow.dasset", "event_province_window.dasset",
                "packages/native_events.dpackage"}},
        {"fixture_gui", "Project-Dillen/tests/fixtures/interaction_panel_gui", 0, {}, "", {}},
        {"fonts", "Dillen-Game/presentation/fonts", 0, {}, "", {}}
    };
    config.requireNativeSemanticBinding = true;
    config.rulesets.root = {kernel::StableRulesetId("sample.event.root"), "sample.event.root", 1};
    host::StandaloneSession session;
    host::StandaloneSessionReport report;
    if (!session.Start(config, report))
    {
        std::cerr << report.message << '\n';
        for (const auto& message : report.diagnostics) std::cerr << message << '\n';
        return 1;
    }
    std::shared_ptr<const parser::NativeSourceDocument> original;
    for (const auto& document : session.NativeSources())
        if (document->bindingName == "game.events.fleet") original = document;
    if (!original) return 2;
    presentation::GuiAssetCatalog assets;
    std::string message;
    if (assets.Load(session.PresentationAssets(), message) != presentation::GuiAssetCatalogStatus::Ok)
    {
        std::cerr << message << '\n';
        return 3;
    }
    gui::GuiInterpreter pictures;
    if (!pictures.LoadFile("Dillen-Game/presentation/events/assets/event_pictures.gfx", message)) return 3;
    Check(pictures.Sprites().size() == 248, "Event picture catalogue was not fully loaded");
    for (const auto& sprite : pictures.Sprites())
    {
        Check(assets.Interpreter().FindSprite(sprite.first) != nullptr, "Event picture was not registered: " + sprite.first);
        Check(std::filesystem::is_regular_file(assets.Interpreter().ResolveTexture(sprite.first, "Dillen-Game/presentation")),
            "declared Event picture is missing: " + sprite.first);
    }
    gui::GuiWindowRuntime window;
    if (!window.Bind(assets.Interpreter(), "dillen_event_panel")) return 4;
    const auto type = kernel::StableEntityTypeId("dillen.country");
    const auto entity = kernel::StableEntityId(kernel::StableEntityDefinitionId(type, "sample.event.subject"));
    const auto component = kernel::StableComponentTypeId("dillen.country.sentiment");
    const auto slot = session.Catalog().ResolveComponentFieldSlot(component, 1, "dissent");
    if (!slot) return 5;
    const auto read = [&]() {
        return session.World().Components().Find(entity, component)->values[slot->value];
    };
    runtime::SemanticEffectArguments arguments;
    arguments.subject = runtime::SemanticScopeSubject{
        kernel::AlgorithmSemanticScopeSubjectKind::Entity, type.value, entity.value, {}};
    Check(CheckPendingAudience(original, session.Runtime(), arguments), "pending recipient or sequence guard failed");
    Check(CheckAlternateLayout(*original, *arguments.subject, session.Catalog()), "optional role did not select an isolated choice layout");
    kernel::AlgorithmExecutionPolicy policy;
    policy.instructionBudget = 512;
    adapter::NativeInteractionPanel panel;
    Check(panel.Open(original, 0, PanelSpec(), arguments, message), "real executable Event failed to open");
    Check(panel.Refresh(session.Runtime(), policy), "real registered Event is disabled: " + panel.Message());
    const auto context = Layout(panel);
    Check(Carries(window.BuildTextCommands(context), "localized:EVTNAME400")
        && Carries(window.BuildTextCommands(context), "localized:EVTDESC400"), "Event text boxes lost their bindings");
    Check(Carries(window.BuildListTextCommands("event_options", context), "localized:EVTOPTA400"), "option control lost its label");
    const auto fontAsset = std::find_if(session.PresentationAssets().begin(), session.PresentationAssets().end(), [](const auto& asset) {
        return asset.canonicalName == "dillen.presentation.font.arial14chi";
    });
    if (fontAsset == session.PresentationAssets().end()) return 10;
    presentation::TextAtlas atlas;
    if (atlas.Load(*fontAsset, message) != presentation::TextAtlasStatus::Ok) return 11;
    std::map<char32_t, gui::GuiGlyphBox> glyphs;
    gui::GuiFontSource fontSource;
    fontSource.face = [&](std::string_view style, std::string& face, gui::GuiFontFace& metrics) {
        if (style != "Arial14chi") return false;
        face = std::string(style);
        metrics = {atlas.LineHeight(), atlas.Ascender()};
        return true;
    };
    fontSource.glyph = [&](std::string_view face, char32_t codepoint) -> const gui::GuiGlyphBox* {
        if (face != "Arial14chi") return nullptr;
        const auto* glyph = atlas.Glyph(codepoint);
        if (!glyph) return nullptr;
        const auto found = glyphs.emplace(codepoint, gui::GuiGlyphBox{glyph->atlasX, glyph->atlasY,
            glyph->width, glyph->height, glyph->bearingX, glyph->bearingY, glyph->advance});
        return &found.first->second;
    };
    auto readingContext = context;
    readingContext.localizationResolver = [](std::string_view key) {
        return key == "EVTDESC400" ? std::string(180, 'A') + "\nB" : "localized:" + std::string(key);
    };
    const auto panelText = panel.BuildTextCommands(window, readingContext);
    gui::GuiTextLayoutReport textReport;
    const auto textQuads = gui::BuildGuiTextQuads(panelText, assets.Interpreter(), fontSource, textReport);
    Check(!textQuads.empty() && textReport.unresolvedFont == 0 && textReport.missingGlyphs == 0,
        "Event controls cannot draw their declared corpus font");
    std::vector<int> descriptionRows;
    for (const auto& quad : textQuads)
        if (quad.hasClip && quad.clip.y == 312 && quad.clip.height == 180)
            descriptionRows.push_back(quad.destination.y);
    Check(!descriptionRows.empty() && *std::max_element(descriptionRows.begin(), descriptionRows.end())
        > *std::min_element(descriptionRows.begin(), descriptionRows.end()), "Event description still draws on one line");
    const auto widgets = panel.ResolveWidgets(window, context);
    const auto row = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) { return widget.listIndex >= 0; });
    if (row == widgets.end() || !row->enabled) return 6;
    adapter::NativeInteractionPanel otherPanel;
    Check(otherPanel.Open(original, 1, PanelSpec(), arguments, message)
        && otherPanel.Refresh(session.Runtime(), policy), "parallel Event panel did not open");
    gui::GuiActionContext crossPanelAction;
    crossPanelAction.action = "event.choose";
    crossPanelAction.phase = "click";
    crossPanelAction.windowName = window.Name();
    crossPanelAction.listName = "event_options";
    crossPanelAction.listItemId = row->listItemId;
    crossPanelAction.hasListItemId = true;
    Check(!otherPanel.Submit(crossPanelAction, session.Runtime(), 0, policy)
        && read() == kernel::MechanismValue(10.0), "a click from another panel selected this Event's option");
    otherPanel.Close();
    Check(std::none_of(widgets.begin(), widgets.end(), [](const auto& widget) {
        return widget.definition && widget.definition->name == "event_option" && widget.listIndex < 0;
    }), "uninstantiated option template leaked into hit testing");
    gui::GuiEventRouter router;
    gui::GuiRuntimeInputState input;
    const int mouseX = row->rect.x + 10;
    const int mouseY = row->rect.y + 10;
    router.ProcessPress(widgets, input, mouseX, mouseY);
    const auto actions = router.ProcessRelease(widgets, input, mouseX, mouseY);
    gui::GuiLuaActionBridge bridge;
    gui::GuiActionContext captured;
    bridge.SetFallbackInvoker([&](const auto& action) {
        captured = action;
        const auto result = panel.Submit(action, session.Runtime(), 0, policy);
        if (!result) std::cerr << "GUI submission: " << action.action << '/' << action.phase << '/'
            << action.windowName << '/' << action.listName << '/' << action.listItemId << '/'
            << action.hasListItemId << ": " << result.precondition.message << '\n';
        return static_cast<bool>(result);
    });
    Check(bridge.DispatchEvents(window.Name(), actions, mouseX, mouseY) == 1, "option click failed to submit through the GUI bridge");
    Check(read() == kernel::MechanismValue(8.0) && !panel.Data().ResolveBool("event.open"), "click did not commit or close the invocation");
    Check(!panel.Submit(captured, session.Runtime(), 0, policy) && read() == kernel::MechanismValue(8.0), "repeat click committed twice");
    Check(panel.Open(original, 1, PanelSpec(), arguments, message)
        && panel.Refresh(session.Runtime(), policy), "second Event failed to open");
    Check(!panel.Submit(captured, session.Runtime(), 0, policy), "stale row selected a new Event option");
    captured.listItemId = panel.Data().FindList("event.options")->items.front().id;
    for (const auto& field : std::vector<std::string>{"action", "phase", "window", "list", "identity"})
    {
        auto foreign = captured;
        if (field == "action") foreign.action = "other.choose";
        if (field == "phase") foreign.phase = "press";
        if (field == "window") foreign.windowName = "other_window";
        if (field == "list") foreign.listName = "other_list";
        if (field == "identity") foreign.hasListItemId = false;
        Check(!panel.Submit(foreign, session.Runtime(), 0, policy) && read() == kernel::MechanismValue(8.0),
            "foreign GUI action was accepted: " + field);
    }
    auto exhausted = policy;
    exhausted.instructionBudget = 0;
    Check(!panel.Submit(captured, session.Runtime(), 0, exhausted) && read() == kernel::MechanismValue(8.0),
        "submission did not revalidate eligibility and budget");
    exhausted.instructionBudget = 2;
    const auto failedEffect = panel.Submit(captured, session.Runtime(), 0, exhausted);
    Check((failedEffect.status == runtime::SemanticTransactionStatus::EffectsRejected
            || (failedEffect.status == runtime::SemanticTransactionStatus::PreconditionRejected
                && failedEffect.precondition.outcome == kernel::AlgorithmSemanticPredicateOutcome::Fault))
        && (failedEffect.precondition.message + failedEffect.effects.message).find("budget") != std::string::npos
        && read() == kernel::MechanismValue(8.0)
        && !panel.Message().empty() && panel.Data().ResolveText("event.reason") == panel.Message()
        && panel.Data().ResolveBool("event.open"), "failed Event Effect lost its diagnostic or committed partial state");
    Check(static_cast<bool>(panel.Submit(captured, session.Runtime(), 0, policy))
        && read() == kernel::MechanismValue(10.0), "second Event used the wrong registered option");
    auto changed = Variant(*original, std::string(original->source->Bytes()) + "\n# changed revision\n");
    Check(changed && panel.Open(changed, 0, PanelSpec(), arguments, message)
        && !panel.Refresh(session.Runtime(), policy), "changed source impersonated a frozen program");
    Check(panel.Message() == "displayed interaction does not match the registered source", "source mismatch diagnostic was lost");
    for (const auto& identity : std::vector<std::string>{"", "option_id = a option_id = b", "option_id = { a }", "option_id != a"})
    {
        auto invalid = Variant(*original, "country_event = { id = 400 title = TITLE desc = DESC "
            "is_triggered_only = yes option = { " + identity + " name = CHOICE dissent = -2 } }");
        Check(invalid && !invalid->interactions.front().choices.front().identityValid,
            "malformed choice identity was accepted as explicit");
        Check(invalid && panel.Open(invalid, 0, PanelSpec(), arguments, message)
            && !panel.Refresh(session.Runtime(), policy), "malformed option cannot preview safely");
    }
    auto complex = Variant(*original, "country_event = { id = complex title = TITLE desc = DESC picture = prideofthefleetsunk "
        "trigger = { or = { has_flag = a var = { name = x value = 2 } } } "
        "immediate = { if = { limit = { a = yes } unknown = { x = 1 } } else = { b = no } } "
        "option = { option_id = first name = CHOICE ai_chance = { factor = 1 } unknown = { x = 2 } } }");
    Check(complex && complex->structured && complex->interactions.front().choices.front().fields.size() == 4,
        "unknown or nested syntax was discarded from Event preview");
    const auto previewRevision = session.World().Revision();
    auto previewSpec = PanelSpec();
    Check(panel.Open(complex, 0, previewSpec, arguments, message) && !panel.Refresh(session.Runtime(), policy)
        && !panel.Data().ResolveBool("event.interactive"), "preview interaction was enabled without explicit opt-in");
    previewSpec.allowPreviewInteraction = true;
    Check(panel.Open(complex, 0, previewSpec, arguments, message) && !panel.Refresh(session.Runtime(), policy)
        && panel.Data().ResolveBool("event.interactive") && !panel.Data().ResolveBool("event.ready"),
        "preview visuals are still coupled to executable permission");
    auto previewAction = captured;
    previewAction.listItemId = panel.Data().FindList("event.options")->items.front().id;
    Check(!panel.Submit(previewAction, session.Runtime(), 0, policy) && panel.Data().ResolveBool("event.open")
        && !panel.Message().empty() && session.World().Revision() == previewRevision,
        "preview click bypassed registration or committed state");
    auto rejectedPreviewPolicy = policy;
    rejectedPreviewPolicy.instructionBudget = 0;
    Check(panel.Open(original, 1, previewSpec, arguments, message) && !panel.Refresh(session.Runtime(), rejectedPreviewPolicy)
        && !panel.Data().ResolveBool("event.interactive") && !panel.Data().ResolveBool("event.ready"),
        "preview policy enabled a registered invocation whose eligibility check failed");
    parser::DiagnosticBag unknownDiagnostics;
    std::vector<authoring::BoundNativeInteraction> unknownBound;
    Check(complex && !authoring::BindNativeSourceDocument(*complex, unknownBound, unknownDiagnostics)
        && unknownBound.empty() && std::any_of(unknownDiagnostics.All().begin(), unknownDiagnostics.All().end(), [](const auto& diagnostic) {
            return diagnostic.code == "native_binding.effect_undefined" && diagnostic.span.begin.source != 0;
        }), "undefined Event business was accepted as an empty Effect or lost its Source Map");
    std::string choices = "country_event = { id = scroll title = TITLE desc = DESC ";
    for (int index = 0; index < 6; ++index)
        choices += "option = { option_id = choice" + std::to_string(index) + " name = LABEL" + std::to_string(index) + " } ";
    auto scrolling = Variant(*original, choices + "}");
    Check(scrolling && panel.Open(scrolling, 0, PanelSpec(), arguments, message), "scrolling Event did not open");
    gui::GuiListRuntimeState listState;
    listState.scrollOffset = 50;
    const auto scrolledContext = Layout(panel);
    const auto scrolledWidgets = panel.ResolveWidgets(window, scrolledContext, listState);
    const auto scrolledText = panel.BuildTextCommands(window, scrolledContext, listState);
    std::size_t visibleLabels = 0;
    for (const auto& command : scrolledText)
    {
        if (command.listIndex < 0) continue;
        ++visibleLabels;
        const auto widget = std::find_if(scrolledWidgets.begin(), scrolledWidgets.end(), [&](const auto& row) {
            return row.listItemId == command.listItemId && row.listIndex == command.listIndex;
        });
        Check(widget != scrolledWidgets.end() && widget->visible && command.rect.y == widget->rect.y + 6
            && command.rect.x == widget->rect.x + 12 && command.hasClipRect && command.clipRect.y == 548,
            "Event option label and its clickable row disagree after scrolling");
    }
    Check(visibleLabels == 4 && Carries(scrolledText, "localized:LABEL1") && Carries(scrolledText, "localized:LABEL4")
        && !Carries(scrolledText, "localized:LABEL0") && !Carries(scrolledText, "localized:LABEL5"),
        "Event option labels did not clip to the scrolled viewport");
    listState.scrollOffset = 10000;
    Check(Carries(panel.BuildTextCommands(window, scrolledContext, listState), "localized:LABEL5"),
        "clamped scrolling cannot reach the last Event option");
    panel.Close();
    Check(panel.BuildTextCommands(window, scrolledContext).empty(), "closed Event still emits text");
    auto sequence = Variant(*original, "country_event = { id = 400 trigger = { dissent = 10 } "
        "immediate = { dissent = 2 } effect = { dissent = -1 } "
        "option = { option_id = acknowledge name = CHOICE dissent = -2 } }");
    parser::DiagnosticBag diagnostics;
    std::vector<authoring::BoundNativeInteraction> bound;
    kernel::AlgorithmSemanticContextTransaction transaction;
    if (!sequence || !authoring::BindNativeSourceDocument(*sequence, bound, diagnostics)
        || bound.size() != 1 || !authoring::ResolveNativeInteractionTransaction(bound.front(),
            "acknowledge", session.Catalog(), transaction, diagnostics)) return 9;
    auto limited = policy;
    limited.instructionBudget = 2;
    Check(!session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, limited)
        && read() == kernel::MechanismValue(10.0), "budget failure committed part of the Event body");
    Check(static_cast<bool>(session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, policy))
        && read() == kernel::MechanismValue(9.0), "Event body and choice did not execute in one ordered transaction");
    const auto revision = session.World().Revision();
    Check(!session.Runtime().ApplySemanticTransaction(transaction, arguments, 0, policy)
        && session.World().Revision() == revision, "changed Trigger eligibility was not revalidated");
    if (!CheckDirectSubmission(session, arguments, policy)) return 12;
    if (!CheckCorpus(session, window, arguments, policy)) return 7;
    Check(panel.Open(original, 0, PanelSpec(), arguments, message)
        && panel.Refresh(session.Runtime(), policy), "Event cannot preview before subject removal");
    captured.listItemId = panel.Data().FindList("event.options")->items.front().id;
    kernel::WorldTransaction destroy;
    destroy.commands.push_back(kernel::WorldCommand::DestroyEntity(entity));
    Check(static_cast<bool>(session.Runtime().ApplyImmediate(destroy, 0)), "stale-subject fixture failed");
    const auto destroyedRevision = session.World().Revision();
    Check(!panel.Submit(captured, session.Runtime(), 0, policy)
        && session.World().Revision() == destroyedRevision, "GUI submission trusted eligibility cached before subject removal");
    if (failures) return 8;
    std::cout << "Native interaction panel: passed (1321 Event previews, 1961 choices, 248 declared pictures, real-font multiline text, scrolled choices, guarded GUI submission)\n";
    return 0;
}
