#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <sstream>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

#include "dds_image.hpp"
#include "gui_button_effect.hpp"
#include "gui_asset_catalog.hpp"
#include "gui_draw_list.hpp"
#include "gui_render_queue.hpp"
#include "gui_renderer.hpp"
#include "gui_text_layout.hpp"
#include "font_backend.hpp"
#include "debug_console.hpp"
#include "localisation_csv.hpp"
#include "file_catalog.hpp"
#include "native_interaction_panel.hpp"
#include "standalone_session.hpp"
#include "text_atlas.hpp"
#include "gui_condition_groups.hpp"
#include "tga_image.hpp"

namespace {

using namespace dillen;
namespace gui = presentation::gui;
namespace fs = std::filesystem;
constexpr int frameWidth = 1600;
constexpr int frameHeight = 900;

void Require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

struct Texture
{
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

class EventTest
{
public:
    EventTest()
    {
        bridge_.SetFallbackInvoker([this](const auto& action) { return Handle(action); });
        console_.Register("event", [this](const auto& arguments) {
            if (arguments.empty() || arguments.size() > 3) return std::string("Usage: event <id> [subject_tag] [player_tag]");
            Open(arguments[0], arguments.size() > 1 ? arguments[1] : "", arguments.size() > 2 ? arguments[2] : "");
            const auto* interaction = panel_.Interaction();
            return "Opened native Event " + selection_ + " | " + currentSource_ + " | "
                + (panel_.Data().ResolveBool("event.ready") ? "executable" : "preview only: " + panel_.Message())
                + " | subject=" + SubjectTag() + " | player=" + PlayerTag()
                + " | options=" + std::to_string(interaction->choices.size());
        });
        console_.Register("help", [](const auto&) { return std::string("event <id> [subject_tag] [player_tag]: test subject defaults to explicit root tag or caller; test player defaults to subject; template uses player only; ~: toggle; Esc: close console; Up/Down: history"); });
    }

    void Load()
    {
        panel_.Close();
        input_ = {};
        list_ = {};
        buttonEffects_.clear();
        budgetFailure_ = false;
        lastAction_ = {};
        lastResult_ = {};
        host::StandaloneSessionConfig config;
        config.sources = {
            {"country_contracts", "Dillen-Game/country/contracts", 0, {}, "", {}},
            {"fleet", "Dillen-Game/events", 0, {}, "",
                {"PrideOfTheFleet.txt", "pride_of_the_fleet.dsource", "packages/fleet_events.dpackage"}},
            {"script_contracts", "Dillen-Game/common/contracts", 0, {}, "", {}},
            {"global_flags", "Dillen-Game/events", 0, {}, "",
                {"NewCoreNativeEffectProbe.txt", "global_flags.dsource", "packages/global_flag_events.dpackage"}},
            {"test_state", "Project-Dillen/tests/fixtures/native_event_session", 0, {}, "", {}},
            {"demo", "Project-Dillen/demo/event_test/content", 0, {}, "", {}},
            {"event_gui", "Dillen-Game/presentation/events", 0, {}, "", {}},
            {"native_interface", "Dillen-Game/presentation/interface", 0, {}, "",
                {"core.dasset", "eu3dialog.dasset", "eventwindow.dasset", "packages/native_events.dpackage"}},
            {"fonts", "Dillen-Game/presentation/fonts", 0, {}, "", {}},
            {"test_gui", "Project-Dillen/demo/event_test/presentation", 0, {}, "", {}}
        };
        config.rulesets.root = {kernel::StableRulesetId("dillen.demo.event_test.root"), "dillen.demo.event_test.root", 1};
        host::StandaloneSessionReport report;
        if (!session_.Start(config, report))
        {
            for (const auto& diagnostic : report.diagnostics) std::cerr << diagnostic << '\n';
            throw std::runtime_error(report.message);
        }
        Require(session_.Catalog().ContextProgramCount() == 5, "test must freeze exactly five declared programs");
        subject_ = kernel::StableEntityId(kernel::StableEntityDefinitionId(kernel::StableEntityTypeId("dillen.country"), "sample.event.chi"));
        player_ = subject_;
        undefinedDiagnostic_.clear();
        for (const auto& document : session_.NativeSources())
        {
            parser::DiagnosticBag diagnostics;
            std::vector<authoring::BoundNativeInteraction> bound;
            const bool accepted = authoring::BindNativeSourceDocument(*document, bound, diagnostics);
            if (document->bindingName == "demo.event_test.undefined")
            {
                Require(!accepted && bound.empty(), "undefined business unexpectedly compiled");
                for (const auto& diagnostic : diagnostics.All())
                    if (diagnostic.code == "native_binding.effect_undefined")
                        undefinedDiagnostic_ = parser::FormatDiagnostic(diagnostic, std::string(document->source.VirtualPath()));
            }
            else
            {
                Require(accepted
                    && authoring::ResolveNativeInteractionPredicates(bound, session_.Catalog(), diagnostics)
                    && authoring::ResolveNativeInteractionEffects(bound, session_.Catalog(), diagnostics),
                    "a declared interactive test failed strict semantic binding");
            }
        }
        Require(!undefinedDiagnostic_.empty(), "expected source-linked undefined Effect error is missing");
        std::string message;
        Require(localisation_.Load("Dillen-Game/localisation", "Dillen-Game/localisation/load_order.tsv",
            "Dillen-Game/localisation/excluded_entries.tsv", message), message);
        LoadNativePreviews();
        console_.Print("CSV files=" + std::to_string(localisation_.FileCount()) + " | entries=" + std::to_string(localisation_.Entries().size())
            + " | encoding/CSV diagnostics=" + std::to_string(localisation_.Diagnostics().size()));
        for (const auto& key : {"EVTNAME400", "EVTDESC400", "EVTOPTA400", "EVTNAME401", "EVTDESC401", "EVTOPTA401"})
            Require(localisation_.Find(key) && localisation_.Find(key)->valid, "real fleet localisation is missing");
        Require(assets_.Load(session_.PresentationAssets(), message) == presentation::GuiAssetCatalogStatus::Ok, message);
        Require(templateGroups_.LoadFile("Dillen-Game/common/event_temp.txt", message), message);
        for (const auto& window : assets_.Interpreter().Windows())
            Require(window.layoutVariant.empty() || templateGroups_.Contains(window.layoutVariant), "undefined GUI template group: " + window.layoutVariant);
        Require(assets_.Interpreter().FindWindow("dillen_event_panel") == nullptr, "test-only layout leaked into native presentation");
        Require(eventWindow_.Bind(assets_.Interpreter(), "EventWindow"), "native EventWindow is missing");
        Require(controls_.Bind(assets_.Interpreter(), "dillen_event_test_controls"), "test controls are missing");
        Require(background_.Bind(assets_.Interpreter(), "dillen_event_test_background"), "test background is missing");
        Require(consoleWindow_.Bind(assets_.Interpreter(), "dillen_debug_console"), "console layout is missing");
        data_.Clear();
        for (const auto& value : controls_.Definition()->staticValues) data_.Set(value.name, value.value);
        std::set<std::string> styles;
        std::function<void(const gui::WidgetDefinition&)> collectFonts = [&](const auto& definition) {
            if (!definition.font.empty()) styles.insert(definition.font);
            for (const auto& child : definition.children) collectFonts(child);
        };
        for (const auto& window : assets_.Interpreter().Windows()) collectFonts(window);
        collectFonts(*controls_.Definition());
        collectFonts(*background_.Definition());
        collectFonts(*consoleWindow_.Definition());
        std::string repertoire;
        for (const auto& document : nativeDocuments_)
            for (const auto& interaction : document->interactions)
            {
                const auto collect = [&](const auto& fields) {
                    for (const auto& field : fields)
                    {
                        if (field.role != parser::NativeInteractionFieldRole::Data || !field.entry || !field.entry->value
                            || field.entry->value->kind != syntax::NodeKind::Scalar) continue;
                        auto value = std::string(field.entry->value->scalar.text);
                        if (field.entry->value->scalar.kind == syntax::TokenKind::QuotedString) value = syntax::DecodeQuotedString(value);
                        repertoire += Localize(value);
                    }
                };
                collect(interaction.fields);
                for (const auto& choice : interaction.choices) collect(choice.fields);
            }
        fonts_.Load(session_.PresentationAssets(), assets_.Interpreter(), styles, repertoire);
        for (const auto& page : fonts_.Pages())
        {
            textures_[page.first] = {page.second.width, page.second.height, page.second.rgba};
            if (renderer_.IsOpen()) Upload(page.first);
        }
        resultText_ = "测试世界已按显式声明初始化；未定义样例未登记为可执行程序。";
        Open("400");
    }

    void Open(const std::string& identity, const std::string& subjectTag = {}, const std::string& playerTag = {})
    {
        std::vector<std::pair<std::shared_ptr<const parser::NativeSourceDocument>, std::size_t>> matches;
        for (const auto& document : nativeDocuments_)
            for (std::size_t index = 0; index < document->interactions.size(); ++index)
                if (document->interactions[index].identity == identity) matches.emplace_back(document, index);
        if (matches.empty()) throw std::runtime_error("native Event ID not found: " + identity);
        if (matches.size() != 1)
        {
            std::string definitions;
            for (const auto& match : matches)
                definitions += " " + std::string(match.first->source.VirtualPath()) + ":" + std::to_string(match.first->interactions[match.second].entry->span.begin.line);
            throw std::runtime_error("ambiguous native Event ID: " + identity + definitions);
        }
        const auto& document = matches.front().first;
        const auto index = matches.front().second;
        const auto& interaction = document->interactions[index];
        const auto defaultTag = subjectTag.empty() ? TestEventTag(interaction) : subjectTag;
        const auto selectedSubject = defaultTag.empty() ? subject_ : FindSubject(defaultTag);
        const auto selectedPlayer = playerTag.empty() ? selectedSubject : FindSubject(playerTag);
        runtime::SemanticEffectArguments arguments;
        if (!interaction.layout.identityNamespace.empty())
        {
            const auto type = kernel::StableEntityTypeId("dillen.country");
            arguments.subject = runtime::SemanticScopeSubject{kernel::AlgorithmSemanticScopeSubjectKind::Entity,
                type.value, selectedSubject.value, {}};
            for (const auto& role : interaction.layout.contextRoles)
            {
                Require(role.name == "world", "test caller has no explicit value for this context role");
                const auto worldType = kernel::StableEntityTypeId("dillen.world.state");
                const auto worldEntity = kernel::StableEntityId(kernel::StableEntityDefinitionId(worldType, "sample.event.world"));
                arguments.roles.push_back(std::vector<kernel::MechanismReference>{{kernel::MechanismReferenceKind::Entity,
                    worldType.value, worldEntity.value}});
            }
        }
        std::string message;
        Require(assets_.Interpreter().FindWindow("EventWindow", Context(data_, selectedPlayer)) != nullptr,
            "player has no unique declared Event GUI template: " + EntityTag(selectedPlayer));
        Require(panel_.Open(document, index, {"event", eventWindow_.Name(), "event_options", "event.options", "event.choose",
            interaction.layout.identityNamespace.empty()},
            std::move(arguments), message), message);
        subject_ = selectedSubject;
        player_ = selectedPlayer;
        const bool enabled = panel_.Refresh(session_.Runtime(), Policy());
        selection_ = identity;
        currentSource_ = std::string(document->source.VirtualPath()) + ":" + std::to_string(interaction.entry->span.begin.line);
        list_ = {};
        input_ = {};
        resultText_ = identity == "undefined" ? undefinedDiagnostic_
            : enabled ? "已打开事件，资格通过。请点击左侧选项。" : "预览（仅按钮交互，不执行效果）：" + panel_.Message();
        const auto picture = panel_.Data().ResolveText("event.fields.picture");
        if (!picture.empty() && assets_.Interpreter().ResolveTexture(picture, "Dillen-Game/presentation").empty())
            console_.Print("Missing declared picture: " + picture + " | " + currentSource_);
        Rebuild();
    }

    bool ConsoleOpen() const { return console_.IsOpen(); }
    const std::string& CurrentEvent() const { return selection_; }
    void ToggleConsole() { CancelInput(); console_.Toggle(); Rebuild(); }
    void ConsoleText(std::string_view text) { console_.Append(text); Rebuild(); }
    void ConsoleKey(SDL_Keycode key)
    {
        if (key == SDLK_ESCAPE) console_.Close();
        else if (key == SDLK_RETURN || key == SDLK_KP_ENTER) console_.Submit();
        else if (key == SDLK_BACKSPACE) console_.Backspace();
        else if (key == SDLK_UP) console_.Previous();
        else if (key == SDLK_DOWN) console_.Next();
        Rebuild();
    }

    void Rebuild()
    {
        std::ostringstream state;
        state << "权威状态：dissent = " << std::fixed << std::setprecision(2) << Dissent()
              << "    revision = " << session_.World().Revision();
        data_.Set("test.state", state.str());
        data_.Set("test.flags", FlagSet() ? "world 旗标：已加入 new_core_native_event_probe_result" : "world 旗标：尚未加入测试成员");
        data_.Set("test.selection", "当前 Event id：" + selection_ + "  主体：" + SubjectTag() + "  玩家：" + PlayerTag());
        data_.Set("test.result", resultText_);
        data_.Set("test.budget", budgetFailure_ ? "预算失败开关：开启（点击关闭，提交预算 = 2）" : "预算失败开关：关闭（点击开启）");
        data_.Set("test.closed", !panel_.Data().ResolveBool("event.open"));
        data_.Set("console.open", console_.IsOpen());
        data_.Set("console.output", console_.Output());
        data_.Set("console.input", "> " + console_.Input() + "_");
        const auto context = Context(data_);
        widgets_ = background_.ResolveLayout(context);
        const auto controls = controls_.ResolveLayout(context);
        widgets_.insert(widgets_.end(), controls.begin(), controls.end());
        const auto eventWidgets = panel_.ResolveWidgets(eventWindow_, Context(panel_.Data()), list_);
        widgets_.insert(widgets_.end(), eventWidgets.begin(), eventWidgets.end());
        const auto consoleWidgets = consoleWindow_.ResolveLayout(context);
        widgets_.insert(widgets_.end(), consoleWidgets.begin(), consoleWidgets.end());
        std::stable_sort(widgets_.begin(), widgets_.end(), [](const auto& first, const auto& second) {
            return first.zOrder < second.zOrder;
        });
        for (std::size_t index = 0; index < widgets_.size(); ++index) widgets_[index].order = index;
        input_.pressed = nullptr;
        input_.hovered = nullptr;
        for (const auto& widget : widgets_)
        {
            if (SameWidget(widget, input_.pressedSnapshot) && !input_.pressedKey.empty()) input_.pressed = &widget;
            if (SameWidget(widget, input_.hoveredSnapshot) && !input_.hoveredKey.empty()) input_.hovered = &widget;
        }
    }

    void Move(int mouseX, int mouseY)
    {
        if (eventWindow_.MoveTo(mouseX, mouseY)) Rebuild();
        router_.ProcessMove(widgets_, input_, mouseX, mouseY);
    }

    void CancelInput()
    {
        input_ = {};
        eventWindow_.EndMove();
    }

    void Press(int mouseX, int mouseY)
    {
        Move(mouseX, mouseY);
        if (eventWindow_.BeginMove(widgets_, mouseX, mouseY))
        {
            input_ = {};
            return;
        }
        router_.ProcessPress(widgets_, input_, mouseX, mouseY);
    }

    void Release(int mouseX, int mouseY)
    {
        if (eventWindow_.IsMoving())
        {
            Move(mouseX, mouseY);
            eventWindow_.EndMove();
            return;
        }
        router_.ProcessMove(widgets_, input_, mouseX, mouseY);
        const auto actions = router_.ProcessRelease(widgets_, input_, mouseX, mouseY);
        for (const auto& action : actions)
            bridge_.DispatchEvents(action.action == "event.choose" ? eventWindow_.Name() : controls_.Name(),
                {action}, mouseX, mouseY);
        Rebuild();
    }

    void Scroll(int mouseX, int mouseY, int delta)
    {
        if (!panel_.Data().ResolveBool("event.open")) return;
        const auto* model = panel_.Data().FindList("event.options");
        if (!model) return;
        const auto layout = eventWindow_.BuildListRuntimeLayout("event_options", *model, list_, {}, Context(panel_.Data()));
        const auto& viewport = layout.viewport;
        if (mouseX < viewport.x || mouseX >= viewport.x + viewport.width
            || mouseY < viewport.y || mouseY >= viewport.y + viewport.height) return;
        list_.scrollOffset = std::clamp(list_.scrollOffset + delta, 0, layout.maximumScroll);
        Rebuild();
    }

    void ScrollToEnd()
    {
        const auto* model = panel_.Data().FindList("event.options");
        Require(model != nullptr, "choice model is missing");
        const auto layout = eventWindow_.BuildListRuntimeLayout("event_options", *model, list_, {}, Context(panel_.Data()));
        Scroll(layout.viewport.x + layout.viewport.width / 2, layout.viewport.y + layout.viewport.height / 2, 10000);
    }

    std::array<int, 5> FramebufferSample()
    {
        const auto* original = assets_.Interpreter().FindWindow("EventWindow", Context(panel_.Data()));
        const auto background = std::find_if(original->children.begin(), original->children.end(),
            [](const auto& child) { return child.name == "Background"; });
        Require(background != original->children.end(), "native Background is missing");
        int width = 0, height = 0;
        Require(TextureSize(background->spriteName, width, height) && width > 50 && height > 50, "native background texture is missing");
        const auto& rgba = textures_.at(background->spriteName).rgba;
        const auto pixel = (static_cast<std::size_t>(25) * width + 50) * 4;
        const double alpha = rgba[pixel + 3] / 255.0;
        return {original->rect.x + background->rect.x + 50, original->rect.y + background->rect.y + 25,
            static_cast<int>(std::lround(rgba[pixel] * alpha + 255 * 0.05 * (1 - alpha))),
            static_cast<int>(std::lround(rgba[pixel + 1] * alpha + 255 * 0.07 * (1 - alpha))),
            static_cast<int>(std::lround(rgba[pixel + 2] * alpha + 255 * 0.10 * (1 - alpha)))};
    }

    void CheckNativeLayout()
    {
        gui::GuiInterpreter original;
        std::string message;
        Require(original.LoadFile("Dillen-Game/presentation/interface/eventwindow.gui", message), message);
        const auto* source = original.FindWindow("EventWindow");
        const auto* active = eventWindow_.Definition();
        const auto sameRect = [](const auto& first, const auto& second) {
            return first.x == second.x && first.y == second.y && first.width == second.width && first.height == second.height;
        };
        Require(source && active && sameRect(source->rect, active->rect), "EventWindow geometry was replaced");
        for (const auto& child : source->children)
        {
            const auto bound = std::find_if(active->children.begin(), active->children.end(),
                [&](const auto& candidate) { return candidate.name == child.name; });
            Require(bound != active->children.end() && sameRect(child.rect, bound->rect)
                && child.font == bound->font && child.spriteName == bound->spriteName, "binding changed native layout or art: " + child.name);
        }
        const auto* prototype = original.FindTemplate("EventOptionButton", active->layoutVariant);
        const auto clone = std::find_if(active->children.begin(), active->children.end(),
            [](const auto& candidate) { return candidate.name == "EventOptionButton"; });
        Require(prototype && clone != active->children.end() && sameRect(prototype->rect, clone->rect)
            && prototype->font == "Arial12_black" && prototype->font == clone->font
            && prototype->spriteName == clone->spriteName, "native option prototype was replaced");
        const auto context = Context(panel_.Data());
        const auto* model = panel_.Data().FindList("event.options");
        Require(model != nullptr, "native option binding has no list model");
        const auto layout = eventWindow_.BuildListRuntimeLayout("event_options", *model, {}, {}, context);
        const auto* step = original.FindPosition(active->layoutVariant + "::event_option_offset");
        Require(step && layout.rowStep == step->y && layout.viewport.x == active->rect.x + step->x,
            "option positions no longer use the native position resource");
        int width = 0, height = 0;
        Require(TextureSize(prototype->spriteName, width, height) && !layout.items.empty()
            && layout.items.front().rect.width == width && layout.items.front().rect.height == height,
            "option hit testing does not use its actual GFX texture dimensions");
        const auto commands = panel_.BuildTextCommands(eventWindow_, context, {});
        const auto title = std::find_if(commands.begin(), commands.end(), [](const auto& command) { return command.definition->name == "Title"; });
        Require(title != commands.end() && title->font == "Arial16_black", "native font style was replaced");
        const auto description = std::find_if(commands.begin(), commands.end(),
            [](const auto& command) { return command.definition->name == "Description"; });
        Require(description != commands.end() && description->rect.width == 310 && description->rect.height == 435,
            "native text-box maxWidth/maxHeight were not resolved");
        gui::GuiTextLayoutReport report;
        const auto text = gui::BuildGuiTextQuads({*title}, assets_.Interpreter(), fonts_.Source(), report);
        Require(report.unresolvedFont == 0 && report.missingGlyphs == 0 && !text.empty() && (text.front().colour & 0x00ffffffu) == 0,
            "the actual native black bitmap font cannot render its declared text");
        Require(!gui::BuildGuiTextQuads({*description}, assets_.Interpreter(), fonts_.Source(), report).empty()
            && report.unresolvedFont == 0 && report.missingGlyphs == 0, "native Event description cannot draw");
        const auto fontSource = fonts_.Source();
        const auto* outline = assets_.Interpreter().FindOutlineFont(description->font);
        std::string face;
        gui::GuiFontFace metrics;
        Require(outline && fontSource.outlineFace(*outline, face, metrics), "native description font declaration cannot resolve");
        const auto* character = fontSource.glyph(face, U'中');
        Require(character && character->width > 0 && character->height > 0,
            "native description font returned an empty Chinese glyph");
    }

    void Check()
    {
        ToggleConsole();
        ConsoleText("event 12301");
        ConsoleKey(SDLK_RETURN);
        Require(selection_ == "12301" && !panel_.Data().ResolveBool("event.ready"), "console did not open a real unregistered Event as preview");
        Require(Localize("2224title") == "国民党当局决堤花园口", "same-file last-row CSV selection is wrong");
        Require(Localize("4option1") == "万岁", "explicit file order was not applied");
        Require(localisation_.Find("civil_war_desc")->file.find("SF_Super_event.csv") != std::string::npos, "SemperFi exclusion did not reach the application");
        Require(!BuildQuads().empty(), "CSV preview or console produced no drawable geometry");
        ConsoleText("event 400");
        ConsoleKey(SDLK_RETURN);
        Require(selection_ == "400" && panel_.Data().ResolveBool("event.ready"), "console did not open executable native Event 400");
        ConsoleText("event not_an_event");
        ConsoleKey(SDLK_RETURN);
        Require(selection_ == "400" && console_.Output().find("not found") != std::string::npos, "console failure destroyed the current Event");
        ConsoleKey(SDLK_ESCAPE);
        Require(!ConsoleOpen(), "Escape did not close the console");
        CheckNativeLayout();
        CheckGuiTemplates();
        CheckVisualInteraction();
        for (const auto& identity : {"400", "401", "guard", "choices", "20990001", "undefined"})
        {
            Open(identity);
            Require(!BuildQuads().empty(), "a test Event produced no declared picture and text geometry");
        }
        Open("400");
        Require(Dissent() == 10.0, "initial value is not the declared 10");
        ClickOption(0);
        Require(Dissent() == 8.0 && !panel_.Data().ResolveBool("event.open"), "real Event 400 did not commit and close");
        const auto revision = session_.World().Revision();
        Require(!panel_.Submit(lastAction_, session_.Runtime(), 0, Policy()) && session_.World().Revision() == revision,
            "repeated GUI click executed twice");
        ClickControl("openguard");
        Require(!panel_.Data().ResolveBool("event.ready") && Dissent() == 8.0, "Trigger did not disable the option");
        ClickOption(0);
        Require(Dissent() == 8.0 && session_.World().Revision() == revision, "disabled option changed authority");
        ClickControl("open401");
        ClickOption(0);
        Require(Dissent() == 10.0, "real Event 401 did not commit");
        ClickControl("openguard");
        ClickOption(0);
        Require(lastResult_.status == runtime::SemanticTransactionStatus::Committed && Dissent() == 10.0,
            "body and selected Scope failed to read the staged value atomically");
        ClickControl("openchoices");
        ScrollToEnd();
        Require(list_.scrollOffset > 0, "six-choice list did not scroll");
        ClickOption(5);
        Require(Dissent() == 12.0 && lastResult_, "scrolled last option selected the wrong frozen entry");
        ClickControl("openflags");
        ClickOption(0);
        Require(FlagSet(), "explicit world role did not update the authoritative Object");
        ClickControl("reset");
        Require(Dissent() == 10.0 && !FlagSet(), "reset did not reload the declared isolated world");
        ClickControl("budget");
        ClickOption(0);
        Require(lastResult_.status == runtime::SemanticTransactionStatus::EffectsRejected && Dissent() == 10.0
            && panel_.Data().ResolveBool("event.open") && !panel_.Message().empty(), "budget failure partially committed or lost its diagnostic");
        ClickControl("openundefined");
        Require(!panel_.Data().ResolveBool("event.ready") && resultText_.find("native_binding.effect_undefined") != std::string::npos,
            "undefined business has no strict, source-linked refusal");
        ClickOption(0);
        Require(Dissent() == 10.0, "undefined Effect executed");
        Require(!BuildQuads().empty(), "declared controls, text and pictures produced no geometry");
        std::cout << "Event interactive check: passed (real CSV, console IDs, read-only native previews, four button states, native window drag, real 400/401, Trigger, staged ROOT, choices, world role, rollback, strict diagnostics)\n";
        Load();
    }

    void OpenRenderer()
    {
        std::string message;
        Require(renderer_.Open(message), message);
        for (const auto& texture : textures_) Upload(texture.first);
    }

    void CloseRenderer() { renderer_.Close(); }

    void Draw(int pixelWidth, int pixelHeight)
    {
        auto quads = BuildQuads();
        const auto scale = [](gui::GuiRect rect, double horizontal, double vertical) {
            const int right = static_cast<int>(std::lround((rect.x + rect.width) * horizontal));
            const int bottom = static_cast<int>(std::lround((rect.y + rect.height) * vertical));
            rect.x = static_cast<int>(std::lround(rect.x * horizontal));
            rect.y = static_cast<int>(std::lround(rect.y * vertical));
            rect.width = right - rect.x;
            rect.height = bottom - rect.y;
            return rect;
        };
        for (auto& quad : quads)
        {
            quad.destination = scale(quad.destination, static_cast<double>(pixelWidth) / frameWidth,
                static_cast<double>(pixelHeight) / frameHeight);
            if (quad.hasClip) quad.clip = scale(quad.clip, static_cast<double>(pixelWidth) / frameWidth,
                static_cast<double>(pixelHeight) / frameHeight);
        }
        const auto vertices = gui::BuildGuiVertices(quads, [this](std::string_view name, int& width, int& height) {
            return TextureSize(name, width, height);
        });
        presentation::gl::GuiRenderer::DrawReport report;
        renderer_.Draw(vertices, pixelWidth, pixelHeight, report);
        Require(report.vertices > 0 && report.skippedBatches == 0, "GUI backend skipped a declared texture or all vertices");
    }

private:
    std::string Localize(std::string_view key) const
    {
        std::string literal;
        if (!presentation::DecodeEncodedText(key, "UTF-8", literal) && !presentation::DecodeEncodedText(key, "GBK", literal))
            return "[invalid source text]";
        if (const auto* entry = localisation_.Find(literal))
            return entry->valid ? presentation::ExpandLocalisationNewlines(entry->text) : "[invalid localisation: " + literal + "]";
        const auto test = data_.ResolveText("locale." + literal);
        if (!test.empty()) return test;
        return literal;
    }

    void LoadNativePreviews()
    {
        nativeDocuments_.assign(session_.NativeSources().begin(), session_.NativeSources().end());
        std::set<fs::path> present;
        for (const auto& document : nativeDocuments_) present.insert(fs::weakly_canonical(document->source.PhysicalPath()));
        parser::TemplateRegistry layoutTemplates;
        parser::ParserRegistry layoutParsers;
        parser::DiagnosticBag diagnostics;
        parser::FileCatalog layouts;
        Require(parser::RegisterSourceLayoutFrontend(layoutTemplates, layoutParsers)
            && layouts.AddLayer({1, "events", "Dillen-Game/events", 0, {}, "events", {}}), "cannot register native Event source layouts");
        layoutTemplates.Freeze();
        layoutParsers.Freeze();
        parser::ParseWorkspace layoutWorkspace;
        Require(layouts.Build(layoutTemplates, diagnostics) && layouts.Parse(layoutParsers, layoutWorkspace, diagnostics), "cannot load native Event layouts");
        parser::TemplateRegistry templates;
        parser::ParserRegistry parsers;
        parser::FileCatalog catalog;
        Require(catalog.AddLayer({1, "events", "Dillen-Game/events", 0, {}, "events", {}}), "cannot register native Event files");
        std::vector<parser::NativeSourceBinding> nativeBindings;
        for (const auto& file : layoutWorkspace.files)
        {
            const auto* bindings = file.result.artifact.As<std::vector<parser::NativeSourceBinding>>();
            Require(bindings != nullptr, "native Event layout is invalid");
            nativeBindings.insert(nativeBindings.end(), bindings->begin(), bindings->end());
        }
        Require(parser::RegisterNativeSourceBindings(nativeBindings, templates, parsers, diagnostics), "native Event layout is invalid");
        templates.Freeze();
        parsers.Freeze();
        parser::ParseWorkspace workspace;
        Require(catalog.Build(templates, diagnostics) && catalog.Parse(parsers, workspace, diagnostics), "native Event corpus loading failed");
        for (const auto& file : workspace.files)
        {
            const auto* value = file.result.artifact.As<std::shared_ptr<parser::NativeSourceDocument>>();
            if (!value || !*value) continue;
            if (!(*value)->structured) { console_.Print("Skipped damaged Event source: " + file.catalog.virtualPath); continue; }
            if (present.insert(fs::weakly_canonical((*value)->source.PhysicalPath())).second) nativeDocuments_.push_back(*value);
        }
    }
    void CheckGuiTemplates()
    {
        const auto tagFor = [](const std::string& source) {
            auto parsed = syntax::ParseStructuredText(source, 1);
            Require(parsed.Succeeded(), "test recipient fixture has invalid syntax");
            parser::NativeInteraction interaction;
            interaction.layout.caseInsensitive = true;
            interaction.layout.logicalAll = "and";
            interaction.layout.logicalAny = "or";
            interaction.layout.logicalNot = "not";
            const auto& entry = parsed.document.root.entries.front();
            interaction.fields.push_back({parser::NativeInteractionFieldRole::Predicate, &entry,
                parser::BuildNativePredicate(entry, interaction.layout, true)});
            return TestEventTag(interaction);
        };
        Require(tagFor("trigger = { and = { TAG = \"JAP\" } CHI = { tag = CHI } not = { tag = CHI } or = { tag = CHI tag = JAP } }") == "JAP",
            "test recipient selector used another scope, negated tag or disjunction instead of a required root tag");
        for (const auto& source : {"trigger = { not = { tag = JAP } }", "trigger = { or = { tag = CHI tag = JAP } }",
            "trigger = { CHI = { tag = JAP } }", "trigger = { tag != JAP }"})
            Require(tagFor(source).empty(), "test recipient selector invented a positive root tag");
        bool rejected = false;
        try { tagFor("trigger = { tag = CHI tag = JAP }"); }
        catch (const std::runtime_error&) { rejected = true; }
        Require(rejected, "conflicting required root tags silently selected a test recipient");
        const auto revision = session_.World().Revision();
        ToggleConsole();
        ConsoleText("event 1000060");
        ConsoleKey(SDLK_RETURN);
        Require(selection_ == "1000060" && SubjectTag() == "JAP" && PlayerTag() == "JAP"
            && assets_.Interpreter().FindWindow("EventWindow", Context(panel_.Data()))->layoutVariant == "temp_jap",
            "native Event 1000060 did not default the test player to its explicitly declared Japanese recipient");
        ConsoleText("event 1000060 JAP CHI");
        ConsoleKey(SDLK_RETURN);
        Require(selection_ == "1000060" && SubjectTag() == "JAP" && PlayerTag() == "CHI"
            && assets_.Interpreter().FindWindow("EventWindow", Context(panel_.Data()))->layoutVariant == "temp_chi",
            "Event GUI followed the event subject instead of the independently supplied player");
        ConsoleText("event 1000060 JAP UNDECLARED");
        ConsoleKey(SDLK_RETURN);
        Require(selection_ == "1000060" && SubjectTag() == "JAP" && PlayerTag() == "CHI"
            && console_.Output().find("no declared test-world subject") != std::string::npos,
            "invalid player selection changed the active event or caller contexts");
        ConsoleText("event 22222 JAP");
        ConsoleKey(SDLK_RETURN);
        ConsoleKey(SDLK_ESCAPE);
        Require(SubjectTag() == "JAP" && PlayerTag() == "JAP" && selection_ == "22222", "console did not bind the explicitly declared Japanese subject and default test player");
        const auto context = Context(panel_.Data());
        const auto* selected = assets_.Interpreter().FindWindow("EventWindow", context);
        Require(selected && selected->layoutVariant == "temp_jap", "authoritative player tag did not select its declared template");
        const auto commands = panel_.BuildTextCommands(eventWindow_, context, list_);
        const auto title = std::find_if(commands.begin(), commands.end(), [](const auto& command) {
            return command.definition->name == "Title";
        });
        const auto description = std::find_if(commands.begin(), commands.end(), [](const auto& command) {
            return command.definition->name == "Description";
        });
        Require(title != commands.end() && title->definition->writingMode == "vertical_rl"
            && title->font == "EventTitleVertical" && title->rect.x == selected->rect.x + 642
            && title->rect.width == 48 && title->rect.height == 348
            && description != commands.end() && description->rect.x == selected->rect.x + 36,
            "Japanese title/body do not use their authored frames");
        gui::GuiTextLayoutReport report;
        const auto text = gui::BuildGuiTextQuads({*title}, assets_.Interpreter(), fonts_.Source(), report);
        Require(report.unresolvedFont == 0 && report.missingGlyphs == 0 && text.size() > 1
            && text.back().destination.y > text.front().destination.y
            && std::abs(text.back().destination.x - text.front().destination.x) <= 8,
            "real localized Japanese-template title did not render upright vertical glyphs");
        Require(!BuildQuads().empty(), "Japanese template did not render its actual resources");
        ClickOption(0);
        Require(!lastResult_ && session_.World().Revision() == revision, "template selection or preview clicked into authority");
        const auto beforeMove = panel_.ResolveWidgets(eventWindow_, context, list_);
        Press(selected->rect.x + 20, selected->rect.y + 20);
        Require(eventWindow_.IsMoving(), "selected Japanese window did not use its own drag root");
        Move(selected->rect.x + 38, selected->rect.y + 32);
        Release(selected->rect.x + 38, selected->rect.y + 32);
        const auto afterMove = panel_.ResolveWidgets(eventWindow_, context, list_);
        Require(beforeMove.size() == afterMove.size(), "Japanese drag changed the selected template tree");
        for (std::size_t index = 0; index < beforeMove.size(); ++index)
            Require(afterMove[index].rect.x == beforeMove[index].rect.x + 18
                && afterMove[index].rect.y == beforeMove[index].rect.y + 12,
                "Japanese image/title/button geometry diverged during dragging");
        Require(eventWindow_.Bind(assets_.Interpreter(), "EventWindow"), "cannot reset the template test placement");
        Open("22222", "CHC");
        Require(SubjectTag() == "CHC" && PlayerTag() == "CHC"
            && assets_.Interpreter().FindWindow("EventWindow", Context(panel_.Data()))->layoutVariant == "temp_chc",
            "declared CHC player did not select its native template");
        const auto communistCommands = panel_.BuildTextCommands(eventWindow_, Context(panel_.Data()), list_);
        const auto communistTitle = std::find_if(communistCommands.begin(), communistCommands.end(), [](const auto& command) {
            return command.definition->name == "Title";
        });
        const auto communistDescription = std::find_if(communistCommands.begin(), communistCommands.end(), [](const auto& command) {
            return command.definition->name == "Description";
        });
        Require(communistTitle != communistCommands.end() && communistTitle->definition->writingMode == "vertical_rl"
            && communistTitle->rect.x == 410 && communistTitle->rect.y == 128
            && communistDescription != communistCommands.end() && communistDescription->rect.x == 144
            && communistDescription->rect.y == 418 && !BuildQuads().empty(),
            "CHC template mixed its actual image/title/body resources or geometry");
        ClickOption(0);
        Require(!lastResult_ && session_.World().Revision() == revision, "CHC preview gained execution authority");
        Open("400", "CHI");
        Require(SubjectTag() == "CHI" && PlayerTag() == "CHI" && Dissent() == 10.0
            && assets_.Interpreter().FindWindow("EventWindow", Context(panel_.Data()))->layoutVariant == "temp_chi",
            "switching subject failed to restore the declared Chinese template and state");
    }

    void CheckVisualInteraction()
    {
        Open("22222");
        const auto option = std::find_if(widgets_.begin(), widgets_.end(), [](const auto& widget) {
            return widget.listName == "event_options" && widget.listIndex == 0;
        });
        Require(option != widgets_.end(), "native option for state verification is missing");
        const auto rectangle = option->rect;
        const auto sprite = option->spriteName;
        const auto effect = [&] {
            const auto quads = BuildQuads();
            const auto found = std::find_if(quads.begin(), quads.end(), [&](const auto& quad) {
                return quad.texture == sprite && quad.destination.x == rectangle.x && quad.destination.y == rectangle.y;
            });
            Require(found != quads.end(), "native button produced no quad");
            return found->effect;
        };
        const auto previewText = panel_.BuildTextCommands(eventWindow_, Context(panel_.Data()), list_);
        const auto previewCaption = std::find_if(previewText.begin(), previewText.end(), [](const auto& command) {
            return command.listName == "event_options" && command.listIndex == 0;
        });
        Require(previewCaption != previewText.end() && previewCaption->alignment == gui::GuiTextAlignment::Center
            && panel_.Data().ResolveBool("event.interactive") && !panel_.Data().ResolveBool("event.ready"),
            "native preview did not separate centered button interaction from effect permission");
        const auto previewRevision = session_.World().Revision();
        Move(rectangle.x + 10, rectangle.y + 10);
        Require(effect().additive[0] == 0.1f && !effect().grayscale, "native preview lost hover highlighting");
        Press(rectangle.x + 10, rectangle.y + 10);
        Require(effect().additive[0] == -0.1f, "native preview lost down highlighting");
        Release(rectangle.x + 10, rectangle.y + 10);
        Require(!lastResult_ && session_.World().Revision() == previewRevision
            && panel_.Data().ResolveBool("event.open") && resultText_.find("提交拒绝") != std::string::npos,
            "native preview click committed undefined business or hid its rejection");
        Open("400");
        CancelInput();
        Require(effect().additive[0] == 0.0f, "native up state is wrong");
        Move(rectangle.x + 10, rectangle.y + 10);
        Require(effect().additive[0] == 0.1f, "native over state did not reach the renderer");
        Press(rectangle.x + 10, rectangle.y + 10);
        Require(!eventWindow_.IsMoving() && effect().additive[0] == -0.1f, "choice press became a drag or lost its down state");
        Move(rectangle.x - 10, rectangle.y - 10);
        Require(effect().additive[0] == 0.0f, "leaving a pressed native button retained down shading");
        Release(rectangle.x - 10, rectangle.y - 10);
        Require(Dissent() == 10.0 && panel_.Data().ResolveBool("event.open"), "release outside the button submitted an effect");
        Press(rectangle.x + 10, rectangle.y + 10);
        CancelInput();
        Release(rectangle.x + 10, rectangle.y + 10);
        Require(Dissent() == 10.0, "focus cancellation retained a pending click");
        const auto before = panel_.ResolveWidgets(eventWindow_, Context(panel_.Data()), list_);
        const auto root = before.front().rect;
        Press(root.x + 50, root.y + 50);
        Require(eventWindow_.IsMoving(), "native moveable background did not start dragging");
        Move(root.x + 117, root.y + 94);
        Release(root.x + 117, root.y + 94);
        const auto after = panel_.ResolveWidgets(eventWindow_, Context(panel_.Data()), list_);
        Require(before.size() == after.size() && !eventWindow_.IsMoving(), "drag changed the native tree or did not release");
        for (std::size_t index = 0; index < before.size(); ++index)
            Require(after[index].rect.x == before[index].rect.x + 67 && after[index].rect.y == before[index].rect.y + 44,
                "native picture/button/hit geometry did not share the moved root");
        const auto text = panel_.BuildTextCommands(eventWindow_, Context(panel_.Data()), list_);
        const auto title = std::find_if(text.begin(), text.end(), [](const auto& command) { return command.definition->name == "Title"; });
        Require(title != text.end() && title->rect.x == root.x + 388 + 67 && title->rect.y == root.y + 64 + 44,
            "native title was left at its authored screen position");
        Press(root.x + 117, root.y + 94);
        CancelInput();
        Move(root.x + 150, root.y + 120);
        Require(eventWindow_.OffsetX() == 67 && eventWindow_.OffsetY() == 44, "focus cancellation left a live drag");
        Open("choices");
        ScrollToEnd();
        ClickOption(5);
        Require(Dissent() == 12.0 && lastResult_, "dragged/scrolling options no longer shared click geometry");
        Open("guard");
        const auto disabled = BuildQuads();
        Require(std::any_of(disabled.begin(), disabled.end(), [&](const auto& quad) {
            return quad.texture == sprite && quad.effect.grayscale;
        }), "native disabled state did not use the source shader's luminance");
        Load();
    }

    static kernel::AlgorithmExecutionPolicy Policy()
    {
        kernel::AlgorithmExecutionPolicy policy;
        policy.instructionBudget = 512;
        return policy;
    }

    static bool SameWidget(const gui::GuiResolvedWidget& first, const gui::GuiResolvedWidget& second)
    {
        return first.definition && first.definition == second.definition && first.listName == second.listName
            && first.listItemId == second.listItemId && first.listIndex == second.listIndex;
    }

    gui::GuiLayoutContext Context(const gui::GuiDataRegistry& data, kernel::EntityId player = {})
    {
        auto context = data.MakeLayoutContext();
        context.textureSize = [this](std::string_view name, int& width, int& height) { return TextureSize(name, width, height); };
        context.localizationResolver = [this](std::string_view key) {
            return Localize(key);
        };
        const auto resolve = context.textResolver;
        const auto evaluate = context.conditionEvaluator;
        const auto playerTag = EntityTag(player ? player : player_);
        context.conditionEvaluator = [this, evaluate, playerTag](std::string_view condition) {
            return templateGroups_.Contains(condition) ? templateGroups_.Matches(condition, playerTag)
                : evaluate && evaluate(condition);
        };
        context.textResolver = [this, resolve](std::string_view key) {
            auto value = resolve ? resolve(key) : std::string{};
            if (key == "event.fields.picture" && (value.empty() || assets_.Interpreter().ResolveTexture(value, "Dillen-Game/presentation").empty()))
                return std::string("dillen_event_no_image");
            return value;
        };
        return context;
    }

    const kernel::MechanismValue& State(const std::string& entityName, const std::string& typeName,
        const std::string& componentName, const std::string& fieldName) const
    {
        const auto type = kernel::StableEntityTypeId(typeName);
        const auto entity = kernel::StableEntityId(kernel::StableEntityDefinitionId(type, entityName));
        const auto component = kernel::StableComponentTypeId(componentName);
        const auto slot = session_.Catalog().ResolveComponentFieldSlot(component, 1, fieldName);
        const auto* record = session_.World().Components().Find(entity, component);
        Require(slot.has_value() && record, "explicit test state field is missing");
        return record->values.at(slot->value);
    }

    double Dissent() const
    {
        return std::get<double>(SubjectState("dillen.country.sentiment", "dissent").data);
    }

    const kernel::MechanismValue& SubjectState(const std::string& componentName, const std::string& fieldName) const
    {
        return EntityState(subject_, componentName, fieldName);
    }

    const kernel::MechanismValue& EntityState(kernel::EntityId entity, const std::string& componentName, const std::string& fieldName) const
    {
        const auto component = kernel::StableComponentTypeId(componentName);
        const auto slot = session_.Catalog().ResolveComponentFieldSlot(component, 1, fieldName);
        const auto* record = session_.World().Components().Find(entity, component);
        Require(slot.has_value() && record, "declared caller state is missing");
        return record->values.at(slot->value);
    }

    std::string SubjectTag() const
    {
        return EntityTag(subject_);
    }

    std::string PlayerTag() const
    {
        return EntityTag(player_);
    }

    std::string EntityTag(kernel::EntityId entity) const
    {
        return std::get<std::string>(EntityState(entity, "dillen.country.identity", "source_tag").data);
    }

    static std::string TestEventTag(const parser::NativeInteraction& interaction)
    {
        std::set<std::string> tags;
        std::function<void(const parser::NativePredicate&)> collect = [&](const auto& predicate) {
            if (predicate.kind == parser::NativePredicateKind::All)
            {
                for (const auto& child : predicate.children) collect(child);
                return;
            }
            if (predicate.kind != parser::NativePredicateKind::Atom || !predicate.entry) return;
            const auto& entry = *predicate.entry;
            if (!entry.key || entry.relation != syntax::RelationOperator::Assign || !entry.value
                || entry.value->kind != syntax::NodeKind::Scalar) return;
            auto key = std::string(entry.key->text);
            if (interaction.layout.caseInsensitive)
                std::transform(key.begin(), key.end(), key.begin(), [](unsigned char character) {
                    return static_cast<char>(std::tolower(character));
                });
            if (key != "tag") return;
            auto value = std::string(entry.value->scalar.text);
            if (entry.value->scalar.kind == syntax::TokenKind::QuotedString) value = syntax::DecodeQuotedString(value);
            Require(!value.empty(), "empty required root tag in test Event at line " + std::to_string(entry.span.begin.line));
            tags.insert(std::move(value));
        };
        for (const auto& field : interaction.fields)
            if (field.role == parser::NativeInteractionFieldRole::Predicate && field.predicate) collect(*field.predicate);
        Require(tags.size() <= 1, "conflicting required root tags in test Event; specify subject_tag explicitly");
        return tags.empty() ? std::string{} : *tags.begin();
    }

    kernel::EntityId FindSubject(const std::string& tag) const
    {
        const auto component = kernel::StableComponentTypeId("dillen.country.identity");
        const auto slot = session_.Catalog().ResolveComponentFieldSlot(component, 1, "source_tag");
        Require(slot.has_value(), "subject identity schema is missing");
        kernel::EntityId selected;
        for (const auto& entity : session_.World().Entities().All())
        {
            if (entity.second.type != kernel::StableEntityTypeId("dillen.country")) continue;
            const auto* record = session_.World().Components().Find(entity.first, component);
            if (!record || std::get<std::string>(record->values.at(slot->value).data) != tag) continue;
            Require(!selected, "ambiguous test-world subject tag: " + tag);
            selected = entity.first;
        }
        Require(static_cast<bool>(selected), "no declared test-world subject for tag: " + tag);
        return selected;
    }

    bool FlagSet() const
    {
        const auto& flags = std::get<kernel::MechanismValue::Object>(
            State("sample.event.world", "dillen.world.state", "dillen.script.flags", "flags").data);
        return flags.find("new_core_native_event_probe_result") != flags.end();
    }

    bool Handle(const gui::GuiActionContext& action)
    {
        if (action.phase != "click") return false;
        if (action.action == "event.choose")
        {
            auto policy = Policy();
            if (budgetFailure_) policy.instructionBudget = 2;
            lastAction_ = action;
            lastResult_ = panel_.Submit(action, session_.Runtime(), 0, policy);
            resultText_ = lastResult_ ? "提交成功；本次事件面板已关闭。"
                : "提交拒绝：" + (!lastResult_.effects.message.empty() ? lastResult_.effects.message : lastResult_.precondition.message);
            if (!lastResult_) console_.Print(resultText_ + " | " + currentSource_);
            std::cout << "Event " << selection_ << ": " << (lastResult_ ? "committed" : "rejected") << "; dissent=" << Dissent() << '\n';
            return true;
        }
        const std::map<std::string, std::string> selections = {{"test.open400", "400"}, {"test.open401", "401"},
            {"test.openguard", "guard"}, {"test.openchoices", "choices"}, {"test.openflags", "20990001"}, {"test.openundefined", "undefined"}};
        const auto selected = selections.find(action.action);
        if (selected != selections.end()) Open(selected->second);
        else if (action.action == "test.reset") Load();
        else if (action.action == "test.budget") budgetFailure_ = !budgetFailure_;
        else if (action.action == "test.refresh")
        {
            panel_.Refresh(session_.Runtime(), Policy());
            resultText_ = selection_ == "undefined" ? undefinedDiagnostic_
                : panel_.Message().empty() ? "当前资格通过。" : "当前资格未通过：" + panel_.Message();
        }
        else return false;
        return true;
    }

    void ClickControl(const std::string& name)
    {
        Click([&](const auto& widget) { return widget.definition && widget.definition->name == name; });
    }

    void ClickOption(int index)
    {
        Click([&](const auto& widget) { return widget.listName == "event_options" && widget.listIndex == index; });
    }

    template<class Predicate>
    void Click(Predicate predicate)
    {
        const auto found = std::find_if(widgets_.begin(), widgets_.end(), predicate);
        Require(found != widgets_.end() && found->visible, "test click target is not visible");
        const int mouseX = found->rect.x + found->rect.width / 2;
        const int top = found->hasClipRect ? std::max(found->rect.y, found->clipRect.y) : found->rect.y;
        const int bottom = found->hasClipRect ? std::min(found->rect.y + found->rect.height, found->clipRect.y + found->clipRect.height)
            : found->rect.y + found->rect.height;
        Press(mouseX, (top + bottom) / 2);
        Release(mouseX, (top + bottom) / 2);
    }

    void Upload(const std::string& name)
    {
        const auto& texture = textures_.at(name);
        std::string message;
        Require(renderer_.UploadTexture(name, texture.width, texture.height, texture.rgba, message), message);
    }

    bool TextureSize(std::string_view name, int& width, int& height)
    {
        const std::string key(name);
        auto found = textures_.find(key);
        if (found == textures_.end())
        {
            const auto path = assets_.Interpreter().ResolveTexture(key, "Dillen-Game/presentation");
            if (path.empty()) return false;
            Texture texture;
            if (path.extension() == ".tga" || path.extension() == ".TGA")
            {
                auto image = presentation::LoadTga(path.string());
                Require(static_cast<bool>(image), image.message);
                texture = {static_cast<int>(image.width), static_cast<int>(image.height), std::move(image.rgba)};
            }
            else
            {
                auto image = presentation::LoadDds(path.string());
                Require(static_cast<bool>(image), image.message);
                texture = {static_cast<int>(image.width), static_cast<int>(image.height), std::move(image.rgba)};
            }
            found = textures_.emplace(key, std::move(texture)).first;
            if (renderer_.IsOpen()) Upload(key);
        }
        width = found->second.width;
        height = found->second.height;
        return true;
    }

    std::vector<gui::GuiDrawQuad> BuildQuads()
    {
        gui::GuiDrawListContext draw;
        draw.textureSize = [this](std::string_view name, int& width, int& height) { return TextureSize(name, width, height); };
        draw.inputState = &input_;
        draw.spriteEffect = [this](const auto& resource, auto state, auto& effect) {
            auto found = buttonEffects_.find(resource.effectFile);
            if (found == buttonEffects_.end())
            {
                const auto path = assets_.Interpreter().ResolveAssetPath(resource.effectFile, "Dillen-Game/presentation");
                presentation::GuiButtonStateEffect loaded;
                std::string message;
                Require(presentation::LoadGuiButtonStateEffect(path, loaded, message), message);
                found = buttonEffects_.emplace(resource.effectFile, loaded).first;
            }
            effect = found->second.Sample(state);
            return true;
        };
        gui::GuiDrawListReport drawReport;
        auto quads = gui::BuildGuiDrawList(assets_.Interpreter(), gui::BuildGuiRenderQueue(widgets_, {}), draw, drawReport);
        Require(drawReport.unresolvedTexture == 0, "an authored picture cannot be resolved");
        Require(drawReport.unresolvedEffect == 0, "an authored sprite effect cannot be resolved");
        auto commands = background_.BuildTextCommands(Context(data_));
        const auto controls = controls_.BuildTextCommands(Context(data_));
        commands.insert(commands.end(), controls.begin(), controls.end());
        const auto eventText = panel_.BuildTextCommands(eventWindow_, Context(panel_.Data()), list_);
        commands.insert(commands.end(), eventText.begin(), eventText.end());
        const auto consoleText = consoleWindow_.BuildTextCommands(Context(data_));
        commands.insert(commands.end(), consoleText.begin(), consoleText.end());
        const auto source = fonts_.Source();
        gui::GuiTextLayoutReport textReport;
        const auto text = gui::BuildGuiTextQuads(commands, assets_.Interpreter(), source, textReport);
        if (textReport.unresolvedFont || textReport.missingGlyphs)
            for (const auto& command : commands)
            {
                gui::GuiTextLayoutReport detail;
                gui::BuildGuiTextQuads({command}, assets_.Interpreter(), source, detail);
                if (detail.unresolvedFont || detail.missingGlyphs)
                    throw std::runtime_error("font resolution failed for " + command.font + " / "
                        + command.definition->name + ": " + command.text);
            }
        Require(textReport.unresolvedFont == 0 && textReport.missingGlyphs == 0 && !text.empty(),
            "test text cannot draw every glyph with its declared real font");
        quads.insert(quads.end(), text.begin(), text.end());
        std::stable_sort(quads.begin(), quads.end(), [](const auto& first, const auto& second) { return first.zOrder < second.zOrder; });
        return quads;
    }

    host::StandaloneSession session_;
    presentation::GuiAssetCatalog assets_;
    FontBackend fonts_;
    presentation::gl::GuiRenderer renderer_;
    adapter::NativeInteractionPanel panel_;
    gui::GuiConditionGroups templateGroups_;
    kernel::EntityId subject_;
    kernel::EntityId player_;
    gui::GuiWindowRuntime eventWindow_, controls_, background_;
    gui::GuiWindowRuntime consoleWindow_;
    presentation::DebugConsole console_;
    presentation::LocalisationCsvCatalog localisation_;
    std::vector<std::shared_ptr<const parser::NativeSourceDocument>> nativeDocuments_;
    gui::GuiDataRegistry data_;
    gui::GuiEventRouter router_;
    gui::GuiLuaActionBridge bridge_;
    gui::GuiRuntimeInputState input_;
    gui::GuiListRuntimeState list_;
    gui::GuiActionContext lastAction_;
    runtime::SemanticTransactionResult lastResult_;
    std::vector<gui::GuiResolvedWidget> widgets_;
    std::map<std::string, Texture> textures_;
    std::map<std::string, presentation::GuiButtonStateEffect> buttonEffects_;
    std::string selection_, resultText_, undefinedDiagnostic_, currentSource_;
    bool budgetFailure_ = false;
};

fs::path Repository(fs::path start)
{
    start = fs::absolute(start);
    while (!start.empty())
    {
        if (fs::is_directory(start / "Dillen-Game") && fs::is_directory(start / "Project-Dillen")) return start;
        const auto parent = start.parent_path();
        if (parent == start) break;
        start = parent;
    }
    throw std::runtime_error("cannot find repository root; use --repo-root <path>");
}

}

int main(int argumentCount, char** arguments)
{
    try
    {
        bool check = false;
        bool smoke = false;
        fs::path repository = fs::current_path();
        for (int index = 1; index < argumentCount; ++index)
        {
            const std::string argument = arguments[index];
            if (argument == "--check") check = true;
            else if (argument == "--smoke") smoke = true;
            else if (argument == "--repo-root" && index + 1 < argumentCount) repository = arguments[++index];
            else throw std::runtime_error("usage: dillen_event_test [--repo-root <path>] [--check | --smoke]");
        }
        Require(!(check && smoke), "choose --check or --smoke, not both");
        fs::current_path(Repository(repository));
        EventTest application;
        application.Load();
        if (check || smoke) application.Check();
        if (check) return 0;
        if (!SDL_Init(SDL_INIT_VIDEO)) throw std::runtime_error(SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_Window* window = SDL_CreateWindow("Dillen Event Interactive Test", frameWidth, frameHeight,
            SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | (smoke ? SDL_WINDOW_HIDDEN : 0));
        if (!window)
        {
            const std::string message = SDL_GetError();
            SDL_Quit();
            throw std::runtime_error(message);
        }
        SDL_GLContext context = SDL_GL_CreateContext(window);
        if (!context)
        {
            const std::string message = SDL_GetError();
            SDL_DestroyWindow(window);
            SDL_Quit();
            throw std::runtime_error(message);
        }
        int result = 0;
        try
        {
            auto clearColor = reinterpret_cast<void (*)(float, float, float, float)>(SDL_GL_GetProcAddress("glClearColor"));
            auto clear = reinterpret_cast<void (*)(unsigned int)>(SDL_GL_GetProcAddress("glClear"));
            auto viewport = reinterpret_cast<void (*)(int, int, int, int)>(SDL_GL_GetProcAddress("glViewport"));
            auto readPixels = reinterpret_cast<void (*)(int, int, int, int, unsigned int, unsigned int, void*)>(SDL_GL_GetProcAddress("glReadPixels"));
            Require(clearColor && clear && viewport && readPixels, "OpenGL entry points are unavailable");
            application.OpenRenderer();
            SDL_GL_SetSwapInterval(1);
            if (smoke) { application.Open("choices"); application.ScrollToEnd(); }
            bool running = true;
            int smokePhase = 0;
            while (running)
            {
                int windowWidth = frameWidth, windowHeight = frameHeight;
                SDL_GetWindowSize(window, &windowWidth, &windowHeight);
                const auto mouseX = [&](float coordinate) { return static_cast<int>(std::lround(coordinate * frameWidth / std::max(1, windowWidth))); };
                const auto mouseY = [&](float coordinate) { return static_cast<int>(std::lround(coordinate * frameHeight / std::max(1, windowHeight))); };
                SDL_Event event;
                while (SDL_PollEvent(&event))
                {
                    if (event.type == SDL_EVENT_QUIT) running = false;
                    else if (event.type == SDL_EVENT_KEY_DOWN && event.key.scancode == SDL_SCANCODE_GRAVE)
                    {
                        if (!event.key.repeat)
                        {
                            application.ToggleConsole();
                            SDL_CaptureMouse(false);
                            if (application.ConsoleOpen()) SDL_StartTextInput(window);
                            else SDL_StopTextInput(window);
                        }
                    }
                    else if (event.type == SDL_EVENT_TEXT_INPUT && application.ConsoleOpen())
                    {
                        const std::string_view text(event.text.text);
                        if (text != "~" && text != "`") application.ConsoleText(text);
                    }
                    else if (event.type == SDL_EVENT_KEY_DOWN && application.ConsoleOpen())
                    {
                        application.ConsoleKey(event.key.key);
                        if (!application.ConsoleOpen()) SDL_StopTextInput(window);
                    }
                    else if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE) running = false;
                    else if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
                    {
                        application.CancelInput();
                        SDL_CaptureMouse(false);
                    }
                    else if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED && application.ConsoleOpen()) SDL_StartTextInput(window);
                    else if (application.ConsoleOpen()) continue;
                    else if (event.type == SDL_EVENT_MOUSE_MOTION) application.Move(mouseX(event.motion.x), mouseY(event.motion.y));
                    else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT)
                    {
                        application.Press(mouseX(event.button.x), mouseY(event.button.y));
                        SDL_CaptureMouse(true);
                    }
                    else if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT)
                    {
                        application.Release(mouseX(event.button.x), mouseY(event.button.y));
                        SDL_CaptureMouse(false);
                    }
                    else if (event.type == SDL_EVENT_MOUSE_WHEEL)
                    {
                        const float direction = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -1.0f : 1.0f;
                        application.Scroll(mouseX(event.wheel.mouse_x), mouseY(event.wheel.mouse_y), static_cast<int>(std::lround(-event.wheel.y * direction * 40)));
                    }
                }
                int pixelWidth = 0, pixelHeight = 0;
                SDL_GetWindowSizeInPixels(window, &pixelWidth, &pixelHeight);
                if (pixelWidth <= 0 || pixelHeight <= 0) { SDL_Delay(20); continue; }
                viewport(0, 0, pixelWidth, pixelHeight);
                clearColor(0.05f, 0.07f, 0.10f, 1.0f);
                clear(0x00004000);
                application.Draw(pixelWidth, pixelHeight);
                if (smoke)
                {
                    std::uint8_t pixel[4] = {};
                    if (smokePhase == 1)
                    {
                        Require(application.ConsoleOpen() && application.CurrentEvent() == "1000060", "SDL console text/key events did not open the native Japanese Event with its default test player");
                        readPixels(pixelWidth * 10 / frameWidth, pixelHeight - 1 - pixelHeight * 10 / frameHeight, 1, 1, 0x1908, 0x1401, pixel);
                        Require(std::abs(static_cast<int>(pixel[0]) - 9) <= 3 && std::abs(static_cast<int>(pixel[1]) - 11) <= 3
                            && std::abs(static_cast<int>(pixel[2]) - 17) <= 3, "console overlay was not rendered above the Event");
                        SDL_Event toggle{};
                        toggle.type = SDL_EVENT_KEY_DOWN;
                        toggle.key.scancode = SDL_SCANCODE_GRAVE;
                        toggle.key.key = SDLK_GRAVE;
                        toggle.key.down = true;
                        Require(SDL_PushEvent(&toggle), "cannot queue console close hotkey");
                        smokePhase = 2;
                        SDL_GL_SwapWindow(window);
                        continue;
                    }
                    const auto expected = application.FramebufferSample();
                    readPixels(pixelWidth * expected[0] / frameWidth, pixelHeight - 1 - pixelHeight * expected[1] / frameHeight,
                        1, 1, 0x1908, 0x1401, pixel);
                    Require(std::abs(static_cast<int>(pixel[0]) - expected[2]) <= 3
                        && std::abs(static_cast<int>(pixel[1]) - expected[3]) <= 3
                        && std::abs(static_cast<int>(pixel[2]) - expected[4]) <= 3,
                        "GUI did not produce the native GFX background pixels");
                    if (smokePhase == 0)
                    {
                        SDL_Event toggle{};
                        toggle.type = SDL_EVENT_KEY_DOWN;
                        toggle.key.scancode = SDL_SCANCODE_GRAVE;
                        toggle.key.key = SDLK_GRAVE;
                        toggle.key.down = true;
                        Require(SDL_PushEvent(&toggle), "cannot queue console hotkey");
                        SDL_Event text{};
                        text.type = SDL_EVENT_TEXT_INPUT;
                        text.text.text = "event 1000060";
                        Require(SDL_PushEvent(&text), "cannot queue console text");
                        SDL_Event submit{};
                        submit.type = SDL_EVENT_KEY_DOWN;
                        submit.key.key = SDLK_RETURN;
                        submit.key.scancode = SDL_SCANCODE_RETURN;
                        submit.key.down = true;
                        Require(SDL_PushEvent(&submit), "cannot queue console submission");
                        smokePhase = 1;
                    }
                    else
                    {
                        const bool japanese = smokePhase == 2;
                        Require(!application.ConsoleOpen() && application.CurrentEvent() == (japanese ? "1000060" : "22222"),
                            "captured template lost its Event or retained the console");
                        const auto stride = static_cast<std::size_t>(pixelWidth) * 4;
                        std::vector<std::uint8_t> frame(stride * pixelHeight);
                        readPixels(0, 0, pixelWidth, pixelHeight, 0x1908, 0x1401, frame.data());
                        for (int row = 0; row < pixelHeight / 2; ++row)
                            std::swap_ranges(frame.begin() + row * stride, frame.begin() + (row + 1) * stride,
                                frame.begin() + (pixelHeight - 1 - row) * stride);
                        auto* surface = SDL_CreateSurfaceFrom(pixelWidth, pixelHeight, SDL_PIXELFORMAT_RGBA32, frame.data(), pixelWidth * 4);
                        Require(surface != nullptr, "cannot capture the native-template GL frame");
                        const bool saved = SDL_SaveBMP(surface, japanese ? "Project-Dillen/build-render/event_jap.smoke.bmp"
                            : "Project-Dillen/build-render/event_chc.smoke.bmp");
                        SDL_DestroySurface(surface);
                        Require(saved, "cannot save the native-template GL frame");
                        if (japanese)
                        {
                            application.Open("22222", "CHC");
                            smokePhase = 3;
                        }
                        else
                        {
                            running = false;
                            std::cout << "Event interactive GL smoke: passed (JAP/CHC native templates, real CSV/native Event, SDL console toggle/text/Enter, overlay pixels, real textures/glyphs/scrolling)\n";
                        }
                    }
                }
                SDL_GL_SwapWindow(window);
                SDL_Delay(8);
            }
        }
        catch (const std::exception& error) { std::cerr << "Event test: " << error.what() << '\n'; result = 1; }
        application.CloseRenderer();
        SDL_GL_DestroyContext(context);
        SDL_DestroyWindow(window);
        SDL_Quit();
        return result;
    }
    catch (const std::exception& error)
    {
        std::cerr << "Event test: " << error.what() << '\n';
        return 1;
    }
}
