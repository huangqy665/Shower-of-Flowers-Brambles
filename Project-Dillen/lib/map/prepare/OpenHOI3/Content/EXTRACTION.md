# Offline OpenHOI3 graphics preparation

The sources are derived from Dillen's rendering extraction of the supplied
`OpenHOI3-main.zip` snapshot. `UPSTREAM_SOURCES.csv` retains the upstream SHA-256
values for retained sources, **not** hashes of the modified files. Extracted paths
are relative to `prepare/OpenHOI3`. The two renamed shader sources are identified
by their original directory and SHA-256. The texture manager entry identifies the
source of the DDS loading policy, not a graphics device dependency. See
`LICENSE-OpenHOI3` for the upstream license.

The surface, effect and cache adapters, package writer and PNG, BMP and JPEG
decoders are not represented as byte-identical upstream sources. The small
value types and random generator in `Support` keep the original namespaces.
There is no simulation, world selection or graphics device in this project.

## Build boundary

Run `Graphics.dll --input DIR --output FILE --cache-root DIR [--graphics-root DIR]`
with the .NET 8 SDK at build time. The input directory is the static native map
export: `metadata.json`, north-first dense UInt16 raster `1.bin`, UInt32 source
table `2.bin` (slot zero reserved), `icon-anchors.json` and `resource-INDEX.bin` payloads. The native
exporter owns the manifest digest. The compiler checks the duplicate dimensions,
buffer sizes, dense ranges, source ID uniqueness and sea definitions. It preserves
the manifest digest verbatim and separately keys geography by its material inputs.
Only a fully written package replaces the destination.

## DILGL005 (current native package)

Little-endian BinaryWriter layout; strings use a 7-bit encoded UTF-8 byte length.
The header is eight raw ASCII bytes, Int32 width and height, an Int32 count and
that many UInt32 source IDs, UInt32 polar colour (`0xffffffff` if absent; zero
is valid), then the `map_digest` string. An Int32 anchor group count follows.
Each group stores its name, Int32 point count, the dense UInt32 IDs, an Int32
coordinate count (twice the point count), then interleaved Float64 coordinate
pairs in the same order. See the [writer](../../Dillen/Host/MapResources.cs#L193)
and [reader](../../../gl/surface_renderer.cpp#L206). Rebuild older packages;
the runtime does not translate them.

The Int32 picture count precedes entries containing logical
name, Int32 width and height, the string `RGBA8`, Int32 byte length, raw bytes and
Int32 level count **including level zero**. Levels are contiguous, largest first,
without row padding, halving each dimension down to a minimum of one. Effects,
surface (including the border corner data), the `pattern_ground_mode` string,
the `pattern_obscured_scale` Single (finite, in [0, 1]) and paths follow, in that order.

The graphics raster orientation applies to the material BMP inputs, not DDS
payloads. The dense raster and material rasters enter the map algorithms south
first. Array textures are untiled before any declared north-up to south-up flip.
Encoded textures are recognized by their contents; a logical TGA may resolve to
a DDS. DDS channels are unpacked by their masks or DXT blocks. Transparent DXT1,
short compressed chains and non-power-of-two recompression follow the extracted
texture policy. Generated terrain-index tiles keep their south-first order and
one level. The native reader should not flip rows or regenerate mipmaps.
