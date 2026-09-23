#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "gui_action_bridge.hpp"
#include "gui_asset_catalog.hpp"
#include "gui_draw_list.hpp"
#include "gui_render_queue.hpp"
#include "gui_runtime.hpp"
#include "gui_vertex_builder.hpp"
#include "control_tree.hpp"
#include "map_command.hpp"
#include "map_entity_index.hpp"
#include "presentation_compiler.hpp"
#include "presentation_schema.hpp"
#include "presentation_view.hpp"
#include "standalone_session.hpp"

namespace {

namespace fs = std::filesystem;
using namespace dillen;

int failures = 0;

void Check(bool condition, const std::string& message)
{
    if (!condition)
    {
        std::cerr << "gui product path: " << message << '\n';
        ++failures;
    }
}

const presentation_contract::PresentationAsset* FindAsset(
    const std::vector<presentation_contract::PresentationAsset>& assets,
    const std::string& kind
)
{
    for (const presentation_contract::PresentationAsset& asset : assets)
    {
        if (asset.kind == kind)
        {
            return &asset;
        }
    }
    return nullptr;
}

}

int main()
{
    host::StandaloneSessionConfig config;
    config.sources.push_back({
        "world_map_contracts", fs::path("Dillen-Game/map/contracts"),
        0, {}, {}, {}
    });
    config.sources.push_back({
        "world_map_mechanisms", fs::path("Dillen-Game/production/map_world"),
        50, {}, {}, {}
    });
    config.sources.push_back({
        "world_map_content", fs::path("Dillen-Game/map/world"),
        100, {}, {}, {}
    });
    config.sources.push_back({
        "world_map_presentation", fs::path("Dillen-Game/presentation/map_world"),
        200, {}, {}, {}
    });
    config.sources.push_back({
        "runtime_gui_presentation",
        fs::path("Dillen-Game/presentation/runtime_gui"),
        210, {}, {}, {}
    });
    config.rulesets.root = {
        kernel::StableRulesetId("dillen.map.world_root"),
        "dillen.map.world_root",
        1
    };
    config.rulesets.requireExplicitPackageRoles = true;

    host::StandaloneSession session;
    host::StandaloneSessionReport sessionReport;
    if (!session.Start(config, sessionReport))
    {
        for (const std::string& diagnostic : sessionReport.diagnostics)
        {
            std::cerr << "gui product path: " << diagnostic << '\n';
        }
        return 1;
    }

    std::string message;
    presentation::PresentationSchemaRegistry schema;
    Check(presentation::RegisterBuiltinControls(schema),
        "the builtin control schema did not freeze");
    presentation::PresentationCompiler compiler;
    presentation::FrozenPresentationCatalog presentationCatalog;
    Check(
        compiler.Compile(
            schema,
            session.PresentationAssets(),
            session.Catalog(),
            presentationCatalog,
            message
        ) == presentation::PresentationCompileStatus::Ok,
        "the committed Presentation Package did not compile: " + message);
    const presentation_contract::PresentationAsset* binding =
        FindAsset(session.PresentationAssets(), "ui_binding");
    const presentation_contract::PresentationAsset* provinceIds =
        FindAsset(session.PresentationAssets(), "map_province_ids");
    Check(binding != nullptr && provinceIds != nullptr,
        "the map Package is missing its binding or entity index");

    presentation::ControlTree tree;
    if (binding != nullptr)
    {
        Check(
            tree.Bind(
                presentationCatalog,
                presentation::StablePresentationViewId(
                    binding->canonicalName),
                session.Catalog(),
                message
            ) == presentation::ControlTreeStatus::Ok,
            "the Package control tree did not bind: " + message);
    }
    presentation::PresentationView worldView;
    worldView.Advance(std::make_shared<const runtime::WorldQuerySnapshot>(
        session.Runtime().Query()));
    presentation::MapEntityIndex entityIndex;
    if (provinceIds != nullptr)
    {
        Check(
            entityIndex.Bind(session.Catalog(), *provinceIds, message)
                    == presentation::MapEntityIndexStatus::Ok
                && entityIndex.Resolve(worldView)
                    == presentation::MapEntityIndexStatus::Ok,
            "the Package entity index did not bind: " + message);
    }
    presentation::MapCommandTranslator translator;
    if (tree.IsBound())
    {
        presentation::MapCommandSpec commandSpec;
        commandSpec.definition = tree.Definition();
        commandSpec.roleName = tree.SubjectRole();
        Check(
            translator.Bind(session.Catalog(), commandSpec, message)
                    == presentation::MapCommandStatus::Ok
                && translator.Resolve(worldView)
                    == presentation::MapCommandStatus::Ok,
            "the Package command path did not bind: " + message);
    }

    presentation::GuiAssetCatalog catalog;
    Check(
        catalog.Load(session.PresentationAssets(), message)
            == presentation::GuiAssetCatalogStatus::Ok,
        "the committed Presentation Package did not load: " + message);
    Check(catalog.DefaultWindow() == "dillen_map_runtime_gui",
        "the committed Package did not select its GUI entry window");

    presentation::gui::GuiLayoutContext layoutContext;
    layoutContext.rootClientRect = {0, 0, 1280, 720};
    layoutContext.hasRootClientRect = true;
    const std::vector<presentation::gui::GuiResolvedWidget> widgets =
        catalog.Interpreter().ResolveWindowLayout(
            std::string(catalog.DefaultWindow()), layoutContext);
    const std::vector<presentation::gui::GuiRenderCommand> commands =
        presentation::gui::BuildGuiRenderQueue(widgets, {});
    presentation::gui::GuiDrawListContext drawContext;
    drawContext.textureSize = [](
        std::string_view, int&, int&)
    {
        return false;
    };
    presentation::gui::GuiDrawListReport drawReport;
    const std::vector<presentation::gui::GuiDrawQuad> quads =
        presentation::gui::BuildGuiDrawList(
            catalog.Interpreter(), commands, drawContext, drawReport);
    Check(quads.size() == 2u,
        "the committed GUI did not produce both command quads");
    if (quads.size() == 2u)
    {
        Check(quads.front().destination.x == 1236
                && quads.front().destination.y == 12
                && quads.front().destination.width == 32
                && quads.front().destination.height == 20,
            "the Package GUI was not laid out against the viewport");
    }
    const presentation::gui::GuiVertexBuffer vertices =
        presentation::gui::BuildGuiVertices(quads, drawContext.textureSize);
    Check(vertices.VertexCount() == 12u && vertices.batches.size() == 1u,
        "the Package GUI did not reach the backend-ready vertex buffer");

    // The action string is authored by the GUI Package and names the id of a
    // typed control in the ui_binding asset. The host performs no business
    // switch: the compiled control produces an intent and the ordinary
    // translator turns it into the same transaction any other client uses.
    presentation::gui::GuiRuntimeInputState inputState;
    presentation::gui::GuiEventRouter router;
    const std::vector<presentation::gui::GuiActionEvent> events =
        router.ProcessPress(widgets, inputState, 1240, 18);
    bool translated = false;
    presentation::gui::GuiLuaActionBridge bridge;
    bridge.SetFallbackInvoker(
        [&](const presentation::gui::GuiActionContext& action)
        {
            const std::uint32_t control = tree.Find(action.action);
            presentation::MapIntent intent;
            kernel::WorldTransaction transaction;
            translated = control != UINT32_MAX
                && tree.IntentFor(control, entityIndex.EntityFor(1), intent)
                && translator.Translate(intent, transaction)
                    == presentation::MapCommandStatus::Ok;
            return translated;
        });
    Check(
        bridge.DispatchEvents("dillen_map_runtime_gui", events, 1240, 18)
            == 1u
            && translated,
        "the Package GUI action did not reach a typed WorldTransaction");

    if (failures != 0)
    {
        std::cerr << "gui product path: " << failures << " failure(s)\n";
        return 2;
    }
    std::cout << "gui product path: passed (Package -> Session -> interpreter"
                 " -> layout -> vertices, Query -> intent -> transaction)\n";
    return 0;
}
