# OpenHOI3 rendering dependency extraction

Source: the supplied `OpenHOI3-main.zip` snapshot. `UPSTREAM_SOURCES.csv` covers
all 158 C# files in Content, Interface and Gfx. 156 entries name an upstream file
and its original SHA-256; the two new files `CMap.Dillen.cs` and `CDillenBitmap.cs`
are explicitly marked `Dillen integration (new)`, without an invented upstream
hash. All 156 upstream hashes and all 158 destination paths were checked. The
upstream GPL-3.0 license is retained in `LICENSE-OpenHOI3`.

The hashes describe the source snapshot, not byte identity of the adapted files.
For the Chinese runtime resource contract, see [RESOURCE_CONTRACT.md](../../RESOURCE_CONTRACT.md).

The shader parser, preprocessor, FX intermediate representation, Godot shader
writer, map cache geometry builders/readers, texture decoders, river tracing,
river strip generation, shoreline geometry, tree placement and battle-plan
geometry come from that snapshot. Neither OpenHOI3.Sim nor its gameplay runtime
is referenced as a project or binary dependency.

## Integration changes

- `CMap.Dillen.cs` constructs the renderer's geography directly from Dillen's
  dense identity raster. It converts north-first input rows once to OpenHOI3's
  south-first storage. Source province numbers are never substituted for dense
  indices. Adjacency and shapes use the original map algorithms.
- `CTerrainReader.FindTerrain` accepts the original source-specific exception as
  an optional argument. Dillen disables that exception because source province
  1737 does not mean dense index 1737.
- `CDillenBitmap` writes ordinary indexed BMPs and does not encode identities.
  The host's `MapResources.WriteOriginalBitmap` explicitly reverses north-first
  material rows before using it, because OpenHOI3's artwork has geographic north
  at the image bottom. The unchanged original readers consequently produce the
  same south-first coordinates as the province raster. External BMPs default to
  that HOI3 convention; the profile can explicitly select `north_up` for a corpus
  whose external images have already been converted.
- `CMapCache.BuildForDillen`/`OpenPrepared` use the caller's Dillen content
  fingerprint and private cache directory. They never accept an unrelated
  installation's province geometry. Cache completeness uses the upstream manifest.
  `CMapBin` skips the original install-source mtime check only for these validated
  prepared Dillen caches: unrelated positions/provinces/definitions files are not
  sources of the transplanted map. Its binary source-count/bounds validation and
  the prepared-cache stamp/completeness checks remain in place.
- Navigation-distance simulation is outside this rendering module. The
  `CMapDataFiles.NavalTable` simulation-dependent calculation was omitted;
  rendering cache builders and serialization remain intact.
- `Content/Support` holds the exact small value types and random generator that
  the rendering algorithms need. Original namespaces remain for source fidelity;
  these files do not include a game state, country simulation or unit simulation.
  The random generator's country-specific replay hooks were removed; its number
  generation, seed and state behavior are unchanged.
- `CFrontLines` retains polyline relaxation, corner cutting and strip generation.
  Dillen supplies the front polyline; OpenHOI3's world/army ownership decisions
  are not imported. `CHierarchyLines` and `CProjectionMarks` likewise retain
  their pure drawing geometry/constants and omit game-state/unit builders;
  `CEngineTypes` retains the upstream colour/vector conversions.
- `CTextureManager` retains upstream file decoding and format handling. The
  GUI-only sprite alpha-mask and built-in widget painting API were removed.
  `Register` binds decoded Dillen textures to the logical paths referenced by FX.
- The map's `CGuiContext` contains only `Effects` and `Textures`. No original
  GUI screens, localization services, sound or session globals are required.

The map surface and its Dillen projection adaptation are maintained alongside
these dependencies in `OpenHOI3/Map` and `Dillen/Rendering`. Their changes are not
represented as byte-identical upstream code by this inventory.

## Checks performed during extraction

The Content/Interface dependency set compiled under .NET 8 with zero warnings
and errors. Content/Interface/Gfx also compiled against the actual Godot 4.7.2
GodotSharp API. An initial cache exercise checked dense identity orientation and
rejection of an incorrect cache fingerprint.

The later resource integration exercise used an actual Dillen native session
with a 200 x 100 map and three province IDs. Its 16 checks passed, including all
20,000 province/terrain/water pixels sharing the same coordinates, the northern
river source at row 25 appearing at south-first row 74, original border and tile
cache loading, source-ID sea classification, explicit texture-binding priority,
near-colormap tile reconstruction, and configured terrain/tree definition paths
and cache invalidation. This exercises the real `MapResources.Load` and native
bridge, without constructing fake replacements for either. Three additional
river-cache checks confirmed prepared map.bin reuse with the unrelated legacy
source files absent, rejection of a wrong cache stamp, and preservation of the
map.bin source-count/bounds check.

A separate synthetic material fixture passed original FX parsing and Godot
shader emission for five effect files and all 17 required fixture technique
passes, plus decoding of 21 real DDS/TGA fixture images. Those effects and images
are temporary contract inputs, not the original game's materials, and are not
included in the delivered library. Parser/emitter, cache, and metadata checks do
not establish real GPU pixel output, original visual parity, or performance.
