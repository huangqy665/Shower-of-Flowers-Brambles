#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>

#include "authoring_parser.hpp"
#include "localisation_csv.hpp"
#include "parser_cursor.hpp"
#include "../apps/game/masked_sprite.hpp"
#include "../apps/game/topbar_flag.hpp"
#include "../apps/game/topbar_readings.hpp"

namespace {

void Require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

dillen::presentation_contract::PresentationAsset LoadReadoutAsset(const std::string& filename)
{
    const std::string path = "Dillen-Game/presentation/player/assets/" + filename;
    std::ifstream input(path, std::ios::binary);
    Require(static_cast<bool>(input), path + ": missing readout asset");
    const std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    dillen::parser::SourceBuffer source(2, path, path, bytes);
    dillen::parser::DiagnosticBag diagnostics;
    dillen::parser::ParserCursor cursor(source, diagnostics);
    dillen::parser::ParseArtifact artifact;
    Require(dillen::authoring::ParsePresentationAsset(cursor, artifact) && cursor.AtEnd() && !diagnostics.HasErrors(),
        path + ": readout declaration parse failed");
    const auto* document = artifact.As<dillen::authoring::PresentationAssetDocument>();
    Require(document != nullptr, path + ": not a presentation asset");
    return document->value;
}

void VerifyReadouts()
{
    namespace gui = dillen::presentation::gui;
    const auto status = LoadReadoutAsset("status_readouts.dasset");
    const auto values = LoadReadoutAsset("player_values.dasset");
    gui::GuiInterpreter interpreter;
    std::string message;
    Require(interpreter.LoadFile("Dillen-Game/presentation/interface/topbar.gfx", message), message);
    Require(interpreter.LoadFile("Dillen-Game/presentation/interface/topbar.gui", message), message);
    Require(interpreter.LoadFile("Dillen-Game/presentation/interface/alerts.gfx", message), message);
    Require(interpreter.LoadFile("Dillen-Game/presentation/interface/alerts.gui", message), message);
    for (const auto* file : {"temp_frontend.gui", "menubar.gui", "eu3dialog.gui", "core.gui"})
        Require(interpreter.LoadFile(std::string("Dillen-Game/presentation/interface/") + file, message), message);
    Require(interpreter.LoadFile("Dillen-Game/presentation/player/assets/bindings.gui", message), message);
    dillen::presentation::LocalisationCsvCatalog localisation;
    Require(localisation.Load("Dillen-Game/localisation", "Dillen-Game/localisation/load_order.tsv",
        "Dillen-Game/localisation/excluded_entries.tsv", message), message);
    const auto localize = [&](std::string_view key) {
        const auto* text = localisation.Find(key);
        return text && text->valid ? dillen::presentation::ExpandLocalisationNewlines(text->text) : std::string{};
    };
    dillen::apps::PlayerTopbarReadings readouts;
    readouts.SetLocalizer(localize);
    readouts.Bind({status}, interpreter);
    for (const auto* missingField : {"action", "tooltip"})
    {
        auto invalid = status;
        for (auto& node : invalid.content)
            if (node.key == "notice")
                node.children.erase(std::remove_if(node.children.begin(), node.children.end(), [&](const auto& child) {
                    return child.key == missingField;
                }), node.children.end());
        dillen::apps::PlayerTopbarReadings rejected;
        bool failed = false;
        try { rejected.Bind({invalid}, interpreter); }
        catch (const std::runtime_error&) { failed = true; }
        Require(failed, "gameplay notice accepted an implicit action or missing CSV tooltip declaration");
    }
    for (const std::string mode : {"both", "neither", "empty", "duplicate"})
    {
        auto invalid = status;
        bool changed = false;
        for (auto& node : invalid.content)
            if (node.key == "notice")
                for (auto& tooltip : node.children)
                    if (tooltip.key == "tooltip")
                        for (auto& binding : tooltip.children)
                            if (binding.key == "binding")
                            {
                                const auto field = std::find_if(binding.children.begin(), binding.children.end(), [](const auto& child) {
                                    return child.key == "source";
                                });
                                Require(field != binding.children.end(), "notice text source fixture missing");
                                if (mode == "neither") binding.children.erase(field);
                                else if (mode == "empty") field->value.clear();
                                else
                                {
                                    auto extra = *field;
                                    if (mode == "both") { extra.key = "query"; extra.value = "player.ic_base"; }
                                    binding.children.push_back(std::move(extra));
                                }
                                changed = true;
                            }
        Require(changed, "notice text binding was not exercised");
        dillen::apps::PlayerTopbarReadings rejected;
        bool failed = false;
        try { rejected.Bind({invalid}, interpreter); }
        catch (const std::runtime_error&) { failed = true; }
        Require(failed, "tooltip accepted conflicting, absent, empty or duplicate source selectors");
    }
    const auto value = [](const auto& node, const std::string& key) {
        for (const auto& child : node.children) if (child.key == key) return child.value;
        return std::string{};
    };
    const auto* topbar = interpreter.FindWindow("topbar");
    Require(topbar != nullptr, "native topbar window missing");
    for (const auto& reading : status.content)
    {
        if (reading.key != "reading") continue;
        const auto name = value(reading, "name");
        const bool split = name == "topbar.officers" || name == "topbar.diplomacy" || name == "topbar.espionage";
        for (const auto& part : reading.children)
            if (part.key == "part" || part.key == "tooltip_part")
                Require(std::any_of(values.queries.begin(), values.queries.end(), [&](const auto& query) {
                    return query.name == value(part, "query");
                }), "readout references a query absent from the player asset");
        for (const auto* field : {"widget", "icon"})
        {
            const auto target = std::find_if(topbar->children.begin(), topbar->children.end(), [&](const auto& widget) {
                return widget.name == value(reading, field);
            });
            const bool icon = std::string_view(field) == "icon";
            Require(target != topbar->children.end() && target->tooltipSource == name + (split && icon ? ".icon_tooltip" : ".tooltip"),
                "native icon or number lost its declared CSV tooltip binding");
            if (split && icon)
                Require(target->spriteName == "GFX_" + target->name && interpreter.FindSprite(target->spriteName),
                    "political readout lost its native sprite");
            if (split && !icon)
                Require(target->font == "Arial12" && target->textSource == (name == "topbar.officers" ? name + ".styled" : name),
                    "political readout lost its native number font or text binding");
        }
    }
    gui::GuiDataRegistry data;
    for (const auto& name : {"energy", "metal", "rare_materials", "crude_oil", "supplies", "fuel", "money",
        "manpower", "dissent", "national_unity", "ic_available", "ic_base", "diplomacy", "espionage", "officers_ratio"})
    {
        data.Set(std::string("player.") + name, 0.0);
        data.Set(std::string("player.") + name + ".available", true);
    }
    data.Set("player.officers_ratio", 0.6);
    data.Set("player.ic_available", 72.0);
    data.Set("player.ic_base", 80.0);
    data.Set("player.money", 12.35);
    readouts.Publish(data);
    Require(data.ResolveText("topbar.officers") == "60%", "officer ratio was confused with leadership");
    Require(data.ResolveText("topbar.ic") == "72/80", "IC components were combined incorrectly");
    Require(data.ResolveText("topbar.energy") == "0" && data.ResolveBool("topbar.energy.available"),
        "authoritative zero was mistaken for missing");
    Require(!localize("ENERGY_IRO").empty() && !localize("ENERGY_DRO").empty()
        && data.ResolveText("topbar.energy.tooltip") == localize("ENERGY_IRO") + "\n" + localize("ENERGY_DRO"),
        "topbar tooltip did not preserve the existing CSV text");
    for (const auto& name : {"energy", "metal", "rare_materials", "crude_oil", "supplies", "fuel", "money",
        "manpower", "dissent", "national_unity", "ic", "diplomacy", "espionage", "officers"})
    {
        const auto tooltip = data.ResolveText(std::string("topbar.") + name + ".tooltip");
        Require(!tooltip.empty() && tooltip.find("player.") == std::string::npos
            && tooltip.find("topbar.") == std::string::npos, "readout tooltip exposed internal diagnostics");
    }
    auto expectedIc = localize("IC_NUMBER_IRO");
    Require(expectedIc.find("$BASE$") != std::string::npos && expectedIc.find("$AVAILABLE$") != std::string::npos,
        "native IC template is missing its declared placeholders");
    expectedIc.replace(expectedIc.find("$BASE$"), std::string("$BASE$").size(), "80");
    expectedIc.replace(expectedIc.find("$AVAILABLE$"), std::string("$AVAILABLE$").size(), "72");
    Require(data.ResolveText("topbar.ic.tooltip") == localize("IC_IRO") + "\n" + localize("IC_DRO") + "\n" + expectedIc
        && expectedIc.find("$WASTED$") != std::string::npos, "IC tooltip invented wasted IC or lost its native template");
    Require(data.ResolveText("topbar.manpower.tooltip").find("$BASE$") != std::string::npos
        && data.ResolveText("topbar.officers.tooltip").find("$OFFICERS$") != std::string::npos
        && data.ResolveText("topbar.diplomacy.tooltip").find("$DAILY$") != std::string::npos,
        "unbound native placeholders were replaced with unrelated authoritative values");
    Require(std::any_of(readouts.Diagnostics().begin(), readouts.Diagnostics().end(), [](const auto& diagnostic) {
        return diagnostic.find("IC_NUMBER_IRO $WASTED$") != std::string::npos;
    }), "unresolved tooltip placeholder has no diagnostic");
    {
        auto selected = data;
        const auto missing = status.properties.at("missing_text");
        const auto replaceToken = [](std::string& text, std::string_view token, std::string_view replacement) {
            const auto position = text.find(token);
            Require(position != std::string::npos, "missing native political tooltip token");
            text.replace(position, token.size(), replacement);
        };
        const auto officer = [&](double ratio, std::string number, std::string color) {
            selected.Set("player.officers_ratio", ratio);
            readouts.Publish(selected);
            Require(selected.ResolveText("topbar.officers") == number && selected.ResolveText("topbar.officers.styled") == color + number,
                "officer percentage or native threshold color is incorrect");
        };
        officer(0.29, "29%", "§R");
        officer(0.499, "49%", "§R");
        officer(0.50, "50%", "§Y");
        officer(0.899, "89%", "§Y");
        officer(0.90, "90%", "§G");
        selected.Set("player.diplomacy", 4.99);
        selected.Set("player.espionage", 0.999);
        selected.Set("player.diplomacy_produced_milli", std::int64_t{1239});
        selected.Set("player.officers_pool", 12.99);
        selected.Set("player.officers_required", 8.9);
        selected.Set("player.officers_units", std::int64_t{3});
        for (const auto* query : {"player.diplomacy_produced_milli", "player.officers_pool", "player.officers_required", "player.officers_units"})
            selected.Set(std::string(query) + ".available", true);
        readouts.Publish(selected);
        auto diplomacy = localize("DIPDETAILS_IRO");
        replaceToken(diplomacy, "$PRODUCED$", "1.23");
        auto officers = localize("OFFICER_NUMBER2_IRO");
        replaceToken(officers, "$OFFICERS$", "12");
        replaceToken(officers, "$NEED$", "8");
        replaceToken(officers, "$DIVISIONS$", "3");
        Require(selected.ResolveText("topbar.diplomacy") == "4" && selected.ResolveText("topbar.espionage") == "0"
            && selected.ResolveText("topbar.diplomacy.tooltip") == diplomacy && selected.ResolveText("topbar.officers.tooltip") == officers
            && !localize("FREE_SPIES").empty() && selected.ResolveText("topbar.espionage.tooltip") == localize("FREE_SPIES"),
            "political number readouts do not match their native hover templates");
        Require(selected.ResolveText("topbar.diplomacy.icon_tooltip") == localize("DIPLOINF_IRO") + "\n" + localize("DIPLOINF_DRO")
            && selected.ResolveText("topbar.officers.icon_tooltip") == localize("OFFICERS_IRO") + "\n" + localize("OFFICERS_DRO")
            && selected.ResolveText("topbar.espionage.icon_tooltip") == localize("ESPIONAGE_IRO") + "\n" + localize("ESPIONAGE_DRO"),
            "political icon hover templates were confused with number details");
        selected.Set("player.espionage", 99.999);
        selected.Set("player.diplomacy_produced_milli", std::int64_t{0});
        readouts.Publish(selected);
        diplomacy = localize("DIPDETAILS_IRO");
        replaceToken(diplomacy, "$PRODUCED$", "0.00");
        Require(selected.ResolveText("topbar.espionage") == "99" && selected.ResolveText("topbar.diplomacy.tooltip") == diplomacy,
            "last two-digit spy count or known zero production was lost");
        selected.Set("player.espionage", 100.0);
        selected.Set("player.diplomacy_produced_milli.available", false);
        selected.Set("player.officers_ratio.available", std::string{"yes"});
        readouts.Publish(selected);
        Require(selected.ResolveText("topbar.espionage") == "99+" && selected.ResolveText("topbar.officers.styled") == missing
            && !selected.ResolveBool("topbar.officers.available") && selected.ResolveText("topbar.diplomacy.tooltip") == localize("DIPDETAILS_IRO"),
            "spy overflow, unknown officer color or stale diplomatic production was displayed incorrectly");
        selected.Set("player.espionage.available", false);
        readouts.Publish(selected);
        Require(selected.ResolveText("topbar.espionage") == missing && selected.ResolveText("topbar.espionage.tooltip") == localize("FREE_SPIES"),
            "missing spy stock retained the prior country's overflow or hid the native hover");
    }
    data.Set("app.world", true);
    data.Set("player.pending_choices", 0);
    data.Set("player.ic_complete", true);
    auto context = data.MakeLayoutContext();
    context.hasRootClientRect = true;
    context.rootClientRect = {0, 0, 1600, 900};
    context.textureSize = [](std::string_view name, int& width, int& height) {
        if (name != "GFX_alerticons") return false;
        width = 648;
        height = 32;
        return true;
    };
    context.orientationUsesParentOrigin = true;
    Require(readouts.ResolveNotices(data, context).empty(), "complete sources generated a missing-state notice");
    data.Set("player.decisions_available", false);
    data.Set("player.ic_complete", false);
    readouts.Publish(data);
    Require(readouts.ResolveNotices(data, context).empty()
        && std::any_of(readouts.Diagnostics().begin(), readouts.Diagnostics().end(), [](const auto& diagnostic) {
            return diagnostic.find("industrial_sources_missing:") != std::string::npos;
        }), "partial IC escaped diagnostics into a gameplay alert");
    data.Set("player.supplies.available", false);
    data.Set("player.officers_ratio.available", false);
    data.Set("player.diplomacy.available", false);
    data.Set("player.supplies.status", "empty");
    data.Set("player.supplies.message", "test.query_diagnostic_only");
    data.Set("player.completed_projects", 2);
    data.Set("player.completed_projects.available", true);
    data.Set("player.pending_choices", 2);
    readouts.Publish(data);
    Require(!data.ResolveBool("topbar.supplies.available") && data.ResolveText("topbar.supplies") != "0"
        && data.ResolveText("topbar.supplies").find("[empty]") == std::string::npos,
        "missing stock leaked a placeholder or fabricated zero");
    Require(data.ResolveText("topbar.supplies.tooltip") == localize("SUPPLIES_IRO") + "\n" + localize("SUPPLIES_DRO")
        && std::any_of(readouts.Diagnostics().begin(), readouts.Diagnostics().end(), [](const auto& diagnostic) {
            return diagnostic.find("test.query_diagnostic_only") != std::string::npos;
        }), "query failure replaced native tooltip instead of being retained as a diagnostic");
    Require(readouts.ResolveNotices(data, context).empty(), "diagnostic-only states still generated gameplay icons");
    for (const auto* name : {"stock_sources_missing", "industrial_sources_missing", "officer_sources_missing",
        "political_sources_missing", "pending_choices", "completed_projects"})
        Require(std::any_of(readouts.Diagnostics().begin(), readouts.Diagnostics().end(), [&](const auto& diagnostic) {
            return diagnostic.find(std::string(name) + ":") != std::string::npos;
        }), "removed gameplay notice lost its console diagnostic");
    data.Set("player.decisions_available", true);
    readouts.Publish(data);
    const auto notices = readouts.ResolveNotices(data, context);
    Require(notices.size() == 1 && notices.front().spriteName == "GFX_alerticons"
        && notices.front().definition->frame == 13 && notices.front().definition->name == "national_decisions",
        "available decisions did not use their native alert frame");
    const auto expectedNotice = localize("alert_national_decisions_instant") + "\n" + localize("alert_national_decisions_delayed");
    Require(!localize("alert_national_decisions_instant").empty() && !localize("alert_national_decisions_delayed").empty()
        && data.ResolveText("national_decisions.tooltip") == expectedNotice
        && expectedNotice.find("$LIST$") != std::string::npos,
        "decision alert invented a decision list or did not preserve its native CSV text");
    Require(std::any_of(readouts.Diagnostics().begin(), readouts.Diagnostics().end(), [](const auto& diagnostic) {
        return diagnostic.find("alert_national_decisions_delayed $LIST$") != std::string::npos;
    }), "unbound decision list placeholder has no diagnostic");
    const auto renderedNotice = [&](const std::string& list) {
        auto text = expectedNotice;
        text.replace(text.find("$LIST$"), std::string("$LIST$").size(), list);
        return text;
    };
    const auto firstTitle = localize("reoccupation_of_the_rhineland_title");
    const auto secondTitle = localize("anschluss_of_austria_title");
    Require(!firstTitle.empty() && !secondTitle.empty(), "native decision title fixtures missing");
    const auto decisionList = firstTitle + "\n" + secondTitle;
    data.Set("player.decisions_list", decisionList);
    readouts.Publish(data);
    Require(data.ResolveText("national_decisions.tooltip") == expectedNotice,
        "text source without availability replaced the native placeholder");
    data.Set("player.decisions_list.available", true);
    readouts.Publish(data);
    Require(data.ResolveText("national_decisions.tooltip") == renderedNotice(decisionList)
        && std::none_of(readouts.Diagnostics().begin(), readouts.Diagnostics().end(), [](const auto& diagnostic) {
            return diagnostic.find("alert_national_decisions_delayed $LIST$") != std::string::npos;
        }), "available string did not replace the native list placeholder exactly");
    data.Set("player.decisions_list", secondTitle);
    readouts.Publish(data);
    Require(data.ResolveText("national_decisions.tooltip") == renderedNotice(secondTitle),
        "text source update retained the previous decision list");
    data.Set("player.decisions_list", "$BASE$\n$LIST$");
    readouts.Publish(data);
    Require(data.ResolveText("national_decisions.tooltip") == renderedNotice("$BASE$\n$LIST$"),
        "inserted text was recursively interpreted as template bindings");
    data.Set("player.decisions_list", "");
    readouts.Publish(data);
    Require(data.ResolveText("national_decisions.tooltip") == renderedNotice(""),
        "authoritative empty string was confused with a missing text source");
    for (const auto& invalid : {gui::GuiDataValue{true}, gui::GuiDataValue{std::int64_t{2}},
        gui::GuiDataValue{2.0}, gui::GuiDataValue{std::monostate{}}})
    {
        data.Set("player.decisions_list", invalid);
        readouts.Publish(data);
        Require(data.ResolveText("national_decisions.tooltip") == expectedNotice,
            "non-string decision list was coerced into native tooltip text");
    }
    data.Remove("player.decisions_list");
    readouts.Publish(data);
    Require(data.ResolveText("national_decisions.tooltip") == expectedNotice,
        "missing text source with true availability invented a list");
    data.Set("player.decisions_list", decisionList);
    for (const auto& invalid : {gui::GuiDataValue{false}, gui::GuiDataValue{std::int64_t{1}},
        gui::GuiDataValue{1.0}, gui::GuiDataValue{std::string{"true"}}, gui::GuiDataValue{std::monostate{}}})
    {
        data.Set("player.decisions_list.available", invalid);
        readouts.Publish(data);
        Require(data.ResolveText("national_decisions.tooltip") == expectedNotice,
            "unavailable or incorrectly typed availability retained a stale decision list");
    }
    data.Set("player.decisions_list.available", true);
    readouts.Publish(data);
    Require(data.ResolveText("national_decisions.tooltip") == renderedNotice(decisionList),
        "restored availability failed to restore the current decision list");
    data.Remove("player.decisions_list.available");
    readouts.Publish(data);
    Require(data.ResolveText("national_decisions.tooltip") == expectedNotice,
        "removed availability retained a previously published decision list");
    Require(notices.front().definition->actions.onClick == "app.decisions"
        && notices.front().definition->tooltip.empty()
        && notices.front().definition->tooltipSource == "national_decisions.tooltip"
        && notices.front().definition->tooltipLocalizationKey.empty()
        && !notices.front().definition->localizeTooltip
        && readouts.Notice(notices.front().listItemId).empty(),
        "decision alert used console diagnostics instead of the gameplay action and dynamic CSV tooltip");
    const auto* alert = interpreter.FindWindow("alerticon_window");
    const auto nativeIcon = std::find_if(alert->children.begin(), alert->children.end(), [](const auto& widget) {
        return widget.name == "alerticon";
    });
    Require(nativeIcon != alert->children.end(), "native alert icon declaration missing");
    const auto* noticeStart = interpreter.FindPosition("alerticon_startposition");
    Require(notices.front().rect.x == context.rootClientRect.x + context.rootClientRect.width + noticeStart->x + nativeIcon->rect.x
        && notices.front().rect.y == context.rootClientRect.y + noticeStart->y + nativeIcon->rect.y,
        "decision notice ignored native right-edge positioning");
    const auto identity = notices.back().listItemId;
    Require(notices.back().rect.width > 0 && notices.back().rect.height > 0, "notice hit area is empty");
    const auto* stableDefinition = notices.back().definition;
    const int noticeX = notices.back().rect.x + notices.back().rect.width / 2;
    const int noticeY = notices.back().rect.y + notices.back().rect.height / 2;
    gui::GuiEventRouter router;
    gui::GuiRuntimeInputState inputState;
    router.ProcessPress(notices, inputState, noticeX, noticeY);
    const auto nextFrame = readouts.ResolveNotices(data, context);
    Require(nextFrame.back().definition == stableDefinition, "notice definition was destroyed between pointer phases");
    const auto actions = router.ProcessRelease(nextFrame, inputState, noticeX, noticeY);
    Require(std::any_of(actions.begin(), actions.end(), [&](const auto& action) {
        return action.phase == gui::GuiActionPhase::Click && action.action == "app.decisions" && action.itemId == identity;
    }), "notice click was rerouted after rebuilding widgets");
    data.Set("player.supplies.available", true);
    readouts.Publish(data);
    const auto updated = readouts.ResolveNotices(data, context);
    Require(updated.size() == 1 && updated.back().listItemId == identity,
        "query diagnostic changes altered the gameplay notice identity");
    Require(updated.back().definition == stableDefinition, "notice identity changed when a source gap disappeared");
    router.ProcessPress(updated, inputState, noticeX, noticeY);
    data.Set("player.decisions_available", false);
    readouts.Publish(data);
    const auto inactive = readouts.ResolveNotices(data, context);
    Require(inactive.empty(), "unavailable decisions retained a stale gameplay notice");
    const auto cancelled = router.ProcessRelease(inactive, inputState, noticeX, noticeY);
    Require(std::none_of(cancelled.begin(), cancelled.end(), [](const auto& action) {
        return action.phase == gui::GuiActionPhase::Click && action.action == "app.decisions";
    }), "disappeared decision notice still dispatched a gameplay click");
    data.Set("player.decisions_available", true);
    readouts.Publish(data);
    const auto restored = readouts.ResolveNotices(data, context);
    Require(restored.size() == 1 && restored.front().definition == stableDefinition && restored.front().listItemId == identity,
        "decision notice lost its identity after disappearing and returning");
    data.Set("player.ic_available", true);
    readouts.Publish(data);
    Require(!data.ResolveBool("topbar.ic.available")
        && data.ResolveText("topbar.ic.tooltip").find("$AVAILABLE$") != std::string::npos,
        "incorrect scalar kind silently became a numeric reading or tooltip value");
    data.Set("player.ic_available", std::numeric_limits<double>::infinity());
    readouts.Publish(data);
    Require(!data.ResolveBool("topbar.ic.available")
        && data.ResolveText("topbar.ic.tooltip").find("$AVAILABLE$") != std::string::npos,
        "nonfinite authoritative value entered the tooltip");
    data.Set("player.ic_available", 72.0);
    data.Set("player.ic_available.available", false);
    readouts.Publish(data);
    Require(data.ResolveText("topbar.ic.tooltip").find("$AVAILABLE$") != std::string::npos,
        "unavailable query retained a stale tooltip value");
    readouts.SetLocalizer([](std::string_view key) { return std::string(key); });
    readouts.Publish(data);
    Require(data.ResolveText("topbar.energy.tooltip").empty()
        && std::any_of(readouts.Diagnostics().begin(), readouts.Diagnostics().end(), [](const auto& diagnostic) {
            return diagnostic.find("topbar.localisation_missing: topbar.energy ENERGY_IRO") != std::string::npos;
        }), "missing CSV key became fabricated tooltip text");
    const auto untranslated = readouts.ResolveNotices(data, context);
    Require(untranslated.size() == 1 && data.ResolveText("national_decisions.tooltip").empty()
        && untranslated.front().definition->actions.onClick == "app.decisions",
        "missing localisation hid or rerouted the real decision notification");
    router.ProcessPress(untranslated, inputState, noticeX, noticeY);
    const auto untranslatedActions = router.ProcessRelease(untranslated, inputState, noticeX, noticeY);
    Require(std::any_of(untranslatedActions.begin(), untranslatedActions.end(), [](const auto& action) {
        return action.phase == gui::GuiActionPhase::Click && action.action == "app.decisions";
    }), "empty decision tooltip prevented gameplay navigation");
    readouts.SetLocalizer(localize);
    readouts.Publish(data);
    Require(data.ResolveText("topbar.energy.tooltip") == localize("ENERGY_IRO") + "\n" + localize("ENERGY_DRO")
        && data.ResolveText("national_decisions.tooltip") == expectedNotice,
        "restored localisation retained an empty tooltip");
    data.Set("app.world", false);
    Require(readouts.ResolveNotices(data, context).empty(), "world notices leaked into country preview");
}

}

int main()
{
    namespace apps = dillen::apps;
    namespace gui = dillen::presentation::gui;
    try
    {
        VerifyReadouts();
        const std::filesystem::path root = "Dillen-Game/presentation";
        const auto assetPath = root / "player_topbar/assets/flag.dasset";
        std::ifstream input(assetPath, std::ios::binary);
        Require(static_cast<bool>(input), "topbar flag declaration missing");
        const std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        dillen::parser::SourceBuffer source(1, "assets/flag.dasset", assetPath.string(), bytes);
        dillen::parser::DiagnosticBag diagnostics;
        dillen::parser::ParserCursor cursor(source, diagnostics);
        dillen::parser::ParseArtifact artifact;
        Require(dillen::authoring::ParsePresentationAsset(cursor, artifact) && cursor.AtEnd() && !diagnostics.HasErrors(),
            "native topbar query declaration failed parsing");
        const auto* document = artifact.As<dillen::authoring::PresentationAssetDocument>();
        Require(document != nullptr, "native topbar asset is not a presentation declaration");
        const std::vector<dillen::presentation_contract::PresentationAsset> assets{document->value};
        gui::GuiInterpreter interpreter;
        std::string message;
        Require(interpreter.LoadFile(root / "interface/topbar.gfx", message), message);
        Require(interpreter.LoadFile(root / "interface/topbar.gui", message), message);
        apps::PlayerTopbarFlag flag;
        Require(flag.Bind(interpreter, assets, message), message);
        const auto* sprite = interpreter.FindSprite("GFX_topbarflag");
        Require(sprite != nullptr, "native topbar masked sprite missing");
        const auto frame = apps::LoadMaskedSpriteImage(interpreter.ResolveAssetPath(sprite->textureFile, root));
        const auto mask = apps::LoadMaskedSpriteImage(interpreter.ResolveAssetPath(sprite->maskFile, root));
        Require(frame && mask && frame.width == 93 && frame.height == 64 && mask.width == 93 && mask.height == 64,
            "native topbar frame/mask must retain their decoded 93x64 geometry");
        gui::GuiDataRegistry data;
        auto context = data.MakeLayoutContext();
        context.hasRootClientRect = true;
        context.rootClientRect = {0, 0, 1600, 900};
        context.textureSize = [&](std::string_view name, int& width, int& height) {
            if (name != "GFX_topbarflag") return false;
            width = static_cast<int>(frame.width); height = static_cast<int>(frame.height);
            return true;
        };
        const auto widgets = interpreter.ResolveWindowLayout("topbar", context);
        Require(!flag.Resolve(widgets, data) && flag.Message().find("topbar.flag_query_missing") != std::string::npos,
            "missing player query invented a flag");
        data.Set("player.topbar_flag_tag", "CHI");
        data.Set("player.topbar_flag_tag.available", true);
        data.Set("province.owner", "JAP");
        auto resolved = flag.Resolve(widgets, data);
        Require(resolved && resolved->texturePath.filename() == "CHI.tga"
            && resolved->widget.definition->name == "player_flag" && resolved->widget.definition->spriteName == "GFX_topbarflag",
            "topbar flag used inspected province ownership instead of the player query");
        const auto image = apps::LoadMaskedSpriteImage(resolved->texturePath);
        apps::MaskedSpriteOptions options;
        Require(apps::LoadMaskedSpriteEffect(interpreter.ResolveAssetPath(sprite->effectFile, root), options.effect, message), message);
        options.rotationRadians = resolved->widget.definition->transform.rotationDegrees;
        const auto composite = apps::ComposeMaskedSprite(frame, mask, image, options);
        Require(composite && composite.width == 93 && composite.height == 64 && composite.offsetX == 0 && composite.offsetY == 0,
            "native topbar flag did not use its real source/frame/mask at the native angle");
        std::vector<apps::PlayerTopbarFlagBinding> bindings(1);
        flag.Append(widgets, data, bindings);
        flag.Append(widgets, data, bindings);
        Require(bindings.size() == 2 && bindings.front().widget.definition == nullptr,
            "topbar append duplicated itself or removed unrelated flag bindings");
        data.Set("player.topbar_flag_tag", "JAP");
        flag.Append(widgets, data, bindings);
        Require(bindings.size() == 2 && bindings.back().texturePath.filename() == "JAP.tga",
            "changing the authoritative player query retained a cached previous flag");
        data.Set("player.topbar_flag_tag.available", false);
        flag.Append(widgets, data, bindings);
        Require(bindings.size() == 1 && flag.Message().find("topbar.flag_query_missing") != std::string::npos,
            "unavailable player query retained a stale flag");
        data.Set("player.topbar_flag_tag.available", true);
        data.Set("player.topbar_flag_tag", "__topbar_missing_fixture__");
        Require(!flag.Resolve(widgets, data) && flag.Message().find("topbar.flag_source_missing") != std::string::npos,
            "missing flag image silently substituted another country's flag");
        data.Set("player.topbar_flag_tag", "../CHI");
        Require(!flag.Resolve(widgets, data) && flag.Message().find("topbar.flag_source_invalid") != std::string::npos,
            "flag source escaped its declared directory");
        data.Set("player.topbar_flag_tag", "CHI");
        auto hidden = widgets;
        for (auto& widget : hidden) widget.visible = false;
        Require(!flag.Resolve(hidden, data) && flag.Message().empty(), "hidden topbar still produced a flag");
        Require(!flag.Bind(interpreter, {document->value, document->value}, message), "duplicate topbar declarations were accepted");
        std::cout << "native topbar flag: passed (native declaration, decoded textures, player query, cache changes, strict gaps)\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "native topbar flag: " << error.what() << '\n';
        return 1;
    }
}
