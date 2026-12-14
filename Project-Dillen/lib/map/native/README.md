# Dillen map native bridge

`dillen_map_bridge.h` is the C ABI used by the Godot .NET map host. It calls
the existing Dillen resource loaders, `DeclaredSession`, `MapEntityIndex`,
`MapModeSet`, projection functions and `MapCameraController`. It contains no
SDL dependency, no map drawing implementation and no HOI3 simulation rules.

## Lifetime and calls

Call `dillen_map_create`, then `dillen_map_prepare(session_path, content_root)`.
Preparation compiles the session's content, resolves its `desktop_map` asset
and verifies the province raster and source-ID payload digests. Large visual
resources are decoded lazily by `dillen_map_get_buffer`; camera changes do
not decode or reload them. A failed prepare leaves an already loaded handle
unchanged.

A nonempty `content_root` argument overrides the authored location. Otherwise
the root is `desktop_view.content_root` relative to the session file, or the
session's directory for map-only content without that property.

Call `dillen_map_select(year, month, day)` to build and publish the selected
world. Year 0 means an undated world and is rejected by a session with a
declared clock. The bridge resolves the actual dense-index → source-ID →
Entity mapping and evaluates the declared map mode and boundary-group query.
It does not derive Entities from index arithmetic or invent ownership.

`dillen_map_begin` completes deferred initialization. The session remains
paused until `dillen_map_set_paused(handle, 0)`. Advance with
`dillen_map_advance`, which refreshes the map state after successful ticks.
Switch modes using `dillen_map_refresh(handle, mode_id)`. Picking returns
the source ID and Entity ID; selection is presentation state and does not
write into the authoritative world.

Use a handle on one owner thread at a time. Ownership can move after a worker
finishes preparing/loading; concurrent calls on that handle are unsupported.
All exported operations catch exceptions.
On a zero status, read `dillen_map_error` immediately, before another bridge
call clears the last error. Destroy handles before unloading the DLL.

## Buffers and metadata

Initialize the `struct_size` member of all output structures. ABI version is
1 and structures use natural alignment. All strings and paths at the API
boundary are UTF-8. Buffer pointers are borrowed: copy data before a mutating
call, releasing a resource or destroying the handle. Call
`dillen_map_release_resource` after uploading a decoded texture if keeping a
second CPU copy is unnecessary; a subsequent request will decode it again.

| Kind | Representation |
| --- | --- |
| 1 | Dense province raster, top-down `uint16_t` |
| 2 | Dense-to-source lookup, `uint32_t`, index 0 reserved |
| 3 | Dense-to-Entity lookup, `uint64_t`, unresolved is 0 |
| 4 / 5 | Primary / pattern palette, packed `0xAABBGGRR`; little-endian bytes are RGBA8 |
| 6 | Dynamic boundary groups, `uint16_t` |
| 10 | Decoded one-byte raster selected by resource index |
| 11 | Decoded RGBA8 texture selected by resource index |
| 12 | Digest-verified raw resource bytes (for example a DDS pattern mask) |

Raster and texture shapes are returned in `dillen_map_buffer`. A texture's
`element_size` is 1 and `byte_count` includes all RGBA channels and layers.
Palette `element_size` is 4. Index and lookup buffers contain index 0 in
addition to `province_count` provinces.

Metadata JSON contains `schema`, `map`, `resources`, `modes`, `current_mode`
and `polar_colour`. Every resource has a stable index for the loaded map,
canonical `name`, `kind`, resolved `path`, digest, `buffer_kind`, dimensions,
atlas/grid dimensions, all original `properties`, and terrain `categories`
with `name`, `colour` and `is_water`. Pure declarations have buffer kind 0.

## Camera and backend conventions

The native camera remains the authority for dragging, wheel anchoring,
equatorial flattening limits and orientation locking. `camera_bend` returning
0 with the equatorial-band message is a refused input, not a graphics fault.

`view_row_major` is a right-handed view matrix in camera-centred grid space.
`map_offset` is the independent periodic longitude offset. The additional
`gl_view_projection_column_major` field uses OpenGL clip coordinates; a
Godot backend must apply its own projection convention rather than uploading
this matrix unchanged. `dillen_map_project` exposes the same CPU surface and
normal used as the specification for shader deformation.

`dillen_map_camera_configure` supports an isolated rendering harness before
any content is prepared. It creates neither a simulation world nor fake
province identities. Once prepared, map dimensions come from the raster.

## Existing Dillen GUI and commands

`dillen_gui_bridge.h` extends the same handle. After select, call
`dillen_gui_open`. Missing `desktop_view` or `gui_source` declarations are an
optional unavailable state (`available == 0`, reason from `dillen_gui_status`);
malformed declared GUI returns an error. GUI close/reopen does not replace
the Dillen session. Preparing a different session closes the prior GUI.

This path reuses `DesktopGui` layout, text, lists, masks, nine-slice sprites,
hover/drag routing and edit-box handling, plus `DesktopModel` query publication,
conditions, localization and declared commands. `GuiBackend` is the small
texture-upload/ordered-draw interface shared with the optional GL GUI helper.
The native implementation captures these CPU outputs for Godot Canvas, with
no SDL window, SDL runtime linkage or GL context. Bitmap/TrueType fonts use
the existing text atlas; authored native system font providers retain their
existing Windows-only behavior. JPEG sprites use the bundled stb decoder.

Call `dillen_gui_draw` with the actual viewport size. Copy its 9-float
`x,y,u,v,r,g,b,a,textured` vertex data and ordered `dillen_gui_batch` records
before another mutation. Coordinates and texture rows start at the top.
Each batch has one texture, optional scissor, additive/grayscale effect and
sampler. Texture ID 0 means every vertex in that batch is an untextured fill;
other batches are textured. Preserve ordering, straight alpha blending,
scissor and sampler/effect semantics. Upload RGBA8 pages obtained from
`dillen_gui_get_texture` only when their revision changes. IDs are dense from
1 and stable until GUI close/reopen or a new prepare.

Call `dillen_gui_update(handle, elapsed_seconds)` once per host frame. The
existing `desktop_view.tick_interval_source` supplies milliseconds and
`tick_enabled_when` controls whether the begun, unpaused world may advance.
Disabled/paused time is discarded; each update advances at most one tick
through `DesktopModel::Advance`. Missing clock policy means no automatic
advance. The rendering host must not substitute a fixed tick rate.

Send ordered pointer events first and forward unconsumed events to the map.
Physical keys use the published enum; the optional scancode preserves authored
desktop profile shortcuts. UTF-8 commits and IME preedit are separate calls;
`dillen_gui_get_info` supplies the text-input request and focused rectangle.
The host owns platform IME activation. Route an unconsumed map click through
`dillen_gui_map_pick`: its real dense/source/Entity correspondence is validated,
then the existing declared pick binding receives the source ID. Explicit
`dillen_gui_action` calls also use `DesktopModel`'s normal command and session
validation. No game command is invented by the rendering host.

GUI actions automatically refresh the current model, map mode, selection,
identity, palettes and boundary groups. Palette evaluation occurs only when
the world publication or mode changes; text edits and pointer motion do not
reload static map resources. Begin/pause/select/return/save/load continue to
use the one `DeclaredSession` and existing storage rules. `quit_requested`
allows the host to close its window. When a GUI action returns to selection,
the world identity and palette buffers are cleared until a world is selected.

## Build

Configure the normal project with `DILLEN_BUILD_MAP_RENDERER=ON`. CMake target
`project_dillen_map_native` builds `dillen_map_bridge` as a shared library and
includes the map bridge, CPU GUI adapter, and reused desktop model sources.
It links `dillen::host`, `dillen::presentation`, and `dillen::interaction_adapter`;
static dependencies require PIC on ELF platforms. Windows also links `gdi32`
for the existing native system-font provider. The optional GL `GuiRenderer`
still implements the same CPU backend interface but is not linked by this
native bridge. The host resolves `dillen_map_bridge.dll`,
`libdillen_map_bridge.so`, or `libdillen_map_bridge.dylib`.
