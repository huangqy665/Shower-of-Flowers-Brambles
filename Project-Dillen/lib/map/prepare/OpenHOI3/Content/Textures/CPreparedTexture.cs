using System;
using System.IO;
using System.Numerics;

namespace OpenHOI3.Content.Textures;

internal sealed record CPreparedTexture(int Width, int Height, byte[] Bytes, int MipCount = 1)
{
    internal static CPreparedTexture Read(string path)
    {
        byte[] file = File.ReadAllBytes(path);
        try
        {
            var format = CTextureSniffer.Sniff(file);
            if (format == ETextureFormat.Dds) return Dds(file);
            var image = format switch
            {
                ETextureFormat.Tga => CTgaDecoder.Decode(file),
                ETextureFormat.Png => CPngDecoder.Decode(file),
                ETextureFormat.Bmp => CBmpDecoder.Decode(file),
                ETextureFormat.Jpeg => CJpegDecoder.Decode(file),
                _ => throw new InvalidDataException("Unknown texture format.")
            };
            return new(image.Width, image.Height, image.Rgba);
        }
        catch (Exception error) when (error is InvalidDataException or ArgumentException or OverflowException or EndOfStreamException)
        {
            throw new InvalidDataException($"Cannot decode {path}: {error.Message}", error);
        }
    }

    private static CPreparedTexture Dds(ReadOnlySpan<byte> file)
    {
        var header = CDdsHeader.Parse(file) ?? throw new InvalidDataException("Incomplete DDS header.");
        int width = header.Width, height = header.Height;
        if (width <= 0 || height <= 0 || header.MipMapCount < 0)
            throw new InvalidDataException("Invalid DDS dimensions or mip count.");
        int size = checked(width * height * 4);
        var top = CDdsDecoder.Decode(file, header);
        bool transparent = header.FourCc == "DXT1" &&
            CDxtBlocks.HasSeeThroughTexels(file[CDdsHeader.Size..], width, height);
        bool recompress = header.IsBlockCompressed && !transparent && CRecompression.Applies(width, height);
        if (recompress) CRecompression.ToNearest565(top.Rgba);
        if (!header.HasMipmaps) return new(width, height, top.Rgba);
        int levels = 1 + BitOperations.Log2((uint)Math.Max(width, height));
        bool rebuild = transparent || recompress || (header.IsBlockCompressed
            ? !header.IsWholeBlocks || header.FourCc is "DXT2" or "DXT4" || header.MipMapCount < levels
            : header.RgbBitCount < 24 || (header.PixelFlags & CDdsHeader.PaletteIndexed8) != 0);

        int fileOffset = CDdsHeader.Size;
        int levelCount = rebuild ? levels : Math.Min(levels, header.MipMapCount);

        int total = size;
        for (int level = 1; level < levelCount; level++)
            total = checked(total + Math.Max(1, width >> level) * Math.Max(1, height >> level) * 4);
        if (header.IsBlockCompressed && !rebuild)
        {
            long required = CDdsHeader.Size;
            for (int level = 0; level < levelCount; level++)
                required += CDxtBlocks.LevelBytes(Math.Max(1, width >> level), Math.Max(1, height >> level), header.BlockBytes);
            rebuild = file.Length < required;
        }
        var bytes = GC.AllocateUninitializedArray<byte>(total);
        top.Rgba.CopyTo(bytes, 0);
        int offset = 0;
        for (int level = 1; level < levelCount; level++)
        {
            int nextWidth = Math.Max(1, width / 2), nextHeight = Math.Max(1, height / 2);
            int nextSize = nextWidth * nextHeight * 4;
            var destination = bytes.AsSpan(offset + size, nextSize);
            if (rebuild)
            {
                Downsample(bytes.AsSpan(offset, size), width, height, destination);
            }
            else
            {
                fileOffset += header.IsBlockCompressed
                    ? CDxtBlocks.LevelBytes(width, height, header.BlockBytes)
                    : width * height * (header.RgbBitCount / 8);
                var decoded = header.IsBlockCompressed
                    ? CDxtBlocks.Decode(file[fileOffset..], nextWidth, nextHeight, header.FourCc)
                    : CMaskedPixels.DecodeLevel(file, header, nextWidth, nextHeight, fileOffset);
                decoded.Rgba.AsSpan().CopyTo(destination);
            }
            offset += size;
            size = nextSize;
            width = nextWidth;
            height = nextHeight;
        }
        return new(header.Width, header.Height, bytes, levelCount);
    }

    private static void Downsample(ReadOnlySpan<byte> source, int width, int height, Span<byte> destination)
    {
        int right = width == 1 ? 0 : 4;
        int down = height == 1 ? 0 : width * 4;
        int output = 0;
        for (int row = 0; row < Math.Max(1, height / 2); row++)
            for (int column = 0; column < Math.Max(1, width / 2); column++)
            {
                int start = (row * width + column) * 8;
                for (int channel = start; channel < start + 4; channel++)
                    destination[output++] = (byte)((source[channel] + source[channel + right]
                        + source[channel + down] + source[channel + down + right] + 2) >> 2);
            }
    }
}
