# Dillen map-core consolidation — OpenHOI3 renderer handoff 2026/12/08

> Historical handoff, not a build guide. Do not apply the archive or its removal
> instructions to the current tree. The [native desktop](MAP_PORT_README.md)
> now uses SDL3/OpenGL and an [offline graphics package](lib/map/prepare/RESOURCE_CONTRACT.md).

## Scope

This change **removes Dillen's previous terrain, border, coastline, river and
water rendering implementation**, while retaining three independent map-core
capabilities:

| Core | Implementation | Retained semantics |
| --- | --- | --- |
| `map_view` | `lib/presentation/geometry/map_view.{hpp,cpp}` | Map UV, continuous flat↔globe projection, tangent/normal, camera-centred longitude, polar-cap padding, reusable GLSL map-space deformation |
| `map_camera` | `lib/presentation/interaction/map_camera.{hpp,cpp}` | Interaction policy, continuous bend, camera state/limits, view matrix, former OpenGL MVP/uniform conversion, SDL-independent input events, camera setting validation |
| `gpu_picking` | `lib/presentation/interaction/gpu_picking.{hpp,cpp}` and `lib/presentation/gl/gpu_picking_gl.{hpp,cpp}` | Province RLE/digest loader, immutable identity raster, GL R16UI source/output, double-PBO hover readback, synchronous click readback, `MapEntityIndex` mapping |

`asset/map_index_raster.hpp` and `interaction/map_camera_controller.hpp`
remain forwarding headers **only** for existing callers and probes. No old
renderer implementation remains in either.

## Removed implementation

- `lib/presentation/gl/map_renderer.{cpp,hpp}`
- `lib/presentation/gl/map_renderer_impl.hpp`
- `lib/presentation/gl/map_renderer_material.cpp`
- `lib/presentation/gl/map_renderer_lines.cpp`
- `lib/presentation/geometry/map_line_mesh.{cpp,hpp}`
- `lib/presentation/asset/map_index_raster.cpp` (logic moved, not deleted)
- `lib/desktop/desktop_map_settings.cpp` (camera validation extracted)
- `lib/desktop/desktop_map_materials.cpp` (old renderer-only material binding)
- `debug/map_renderer_smoke.cpp`, `debug/map_line_mesh_probe.cpp`,
  `debug/river_ribbon_probe.cpp` (their backends have been removed)

## Desktop / build boundary — important

**This ZIP is a deliberate preparatory cleanup, NOT the finished OpenHOI3
renderer. There is temporarily no visible 3D map and no desktop map window.**

`lib/CMakeLists.txt` no longer adds `lib/desktop` because its old
`desktop_map.cpp`, `desktop_window.cpp` and `desktop_gui.hpp` depend directly
on the removed `MapRenderer` interface. Those files are retained as reference
for the follow-on Desktop integration, **but are not in an active CMake target**.
The host CLI's existing `if(TARGET dillen::desktop)` fallback consequently
selects its headless configuration.

`DILLEN_BUILD_MAP_RENDERER` now enables SDL + the independent GUI/GL picking
helpers, not the removed visual map renderer. Re-enable the Desktop target only
once the OpenHOI3-derived renderer and window ownership interface exist.

Do **not** make map_camera or gpu_picking responsible for drawing terrain.
Those modules intentionally have no terrain/river/border algorithm or FX
material state. The new OpenHOI3 Renderer will consume them without adopting
any of Dillen's retired visual approximations.

## Existing functionality intentionally left alone

- `src/` Kernel/Runtime/Parser, world logic and explicit authoring wiring;
- `province_centroids`, `province_projection`, `map_entity_index`, `map_mode`;
- Dillen's map asset schemas and source files outside the presentation backend;
- headless GUI, map-view and camera tests.

The full source archive supplied for this task **did not include its
root-level `CMakeLists.txt`**, so full project CMake configure/build could not
be run from this archive alone. No replacement root CMake file has been
invented or added.

## Test evidence from the isolated Linux container

Passed with GCC C++17:

- `debug/map_view_probe.cpp`
- `debug/map_camera_controller_probe.cpp`
- `debug/map_projection_gpu_probe.cpp` (new projection uniform/polar/shader contract)
- synthetic GPU-picking CPU RLE/digest probe using real
  `package_content_digest.cpp` and `algorithm_semantic_ir.cpp` symbols

The new `gpu_picking_gl.cpp` and the detached GUI smoke target passed C++17
syntax checking against the bundled SDL3 headers. **Actual GPU rendering and
MSVC build/runtime have not been tested**: the OpenHOI3 map renderer does not
yet exist, and there is no graphical context in this handoff stage.

## Applying this archive over an existing working tree

An ordinary ZIP overwrite will not remove files deleted here. From the
`project-Dillen` subdirectory, run:

```powershell
.\apply_map_cleanup_removals.ps1
```

This removes **only the enumerated retired files** and does not touch `src/`,
`Dillen-Game`, existing saves, or the user's root CMakeLists.txt. Back up or
commit your working tree first if there may be local changes to those files.

## Suggested local verification

```powershell
cmake -S . -B build/frontend-test
cmake --build build/frontend-test --config Debug --target map_view_probe map_camera_controller_probe map_projection_gpu_probe map_index_raster_probe --parallel 2
ctest --test-dir build/frontend-test -C Debug -R '^(map_view_probe|map_camera_controller_probe|map_projection_gpu_probe|map_index_raster_probe)$' --output-on-failure
```

The future OpenHOI3 parity renderer should add its own `map_renderer_smoke`
and geometry/FX conformance probes. Old visual tests should not be re-enabled.
