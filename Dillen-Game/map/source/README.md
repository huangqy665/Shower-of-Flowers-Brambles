# Map Source

This directory is the single source root for map import and rendering
reference material. Generated Dillen Presentation assets remain under
`presentation/map_world`; they are outputs, not map sources.

## Imported data

- Province identity and topology: `provinces.bmp`, `definition.csv`,
  `adjacencies.csv`, `positions.txt`.
- Surface classification: `terrain.bmp`, `terrain.txt`, `rivers.bmp`.
- HOI3 geometry evidence: `cache/quad_index.bin`, `cache/all_quads.bin`.

## Rendering material

The importer currently consumes these files from `terrain/`:

- `texturesheet.tga`, `terrainalpha.tga`
- `borders.tga`
- `colormap_no_shadow.dds`, `colormap.dds`, `colormap_political.dds`
- `colormap_water.dds`, `water.dds`
- `river_body.tga`, `river_movement.tga`
- `base.dds`, `sea_normal.dds`, `noise-2d.dds`
- `map_overlay_tile.dds`, `water_blur_20_pixels_tilable.dds`
- `test_noise.dds`

## Reference shaders

`fx/hoi3/` contains the original map-only FX sources used to recover terrain,
border, coast, river, and water rendering rules. Dillen does not compile these
D3D9 effects at runtime; its renderer implements the recovered generic rules
in its own backend. Keeping the evidence beside the input textures prevents a
second map-source root from forming under `presentation/corpus`.

The migrated set is `terrain.fx`, `terrain_1_1.fx`, `terrain_2_0.fx`,
`borders.fx`, `borders_1_1.fx`, `borders_2_0.fx`, `beach.fx`, `river.fx`,
`water.fx`, `waterdot4.fx`, and `water_include.h`.

UI, flag, object, text, weather, and particle FX remain outside this directory
until those separate systems actually consume them.

## Port geography

`port_links.csv` is derived input, not an independent map. `port_link_import`
uses the shared structured-text parser for `positions.txt` and the existing
province raster importer for `provinces.bmp` / `definition.csv`. The sea/land
classification comes from the authoritative world geography table. It samples
the declared `building_position.naval_base` point with bottom-origin source
coordinates, rejects non-sea and isolated-sea results, and never substitutes
the nearest sea or province centroid. Rows retain the original province
record line and path; their frozen definitions supply `dillen.map.port_sea`.

Validate after editing source geometry:

```
Project-Dillen/build-render/debug/Release/port_link_import.exe --check Dillen-Game
```

Use `--emit` to obtain deterministic replacement CSV on stdout, then review
the diff and update the package digest before freezing. The reference reader
is `00490390`, called by `0048FBB0`; `004A9B70` excludes isolated sea regions.
This is static evidence, not a runtime capture. No port capacity, ownership,
building level or transport availability is inferred from a geometry link.
