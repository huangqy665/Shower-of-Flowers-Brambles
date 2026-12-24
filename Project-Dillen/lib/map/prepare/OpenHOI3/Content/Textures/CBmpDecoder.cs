using System;
using System.Buffers.Binary;
using System.IO;
using System.Numerics;

namespace OpenHOI3.Content.Textures;

internal static class CBmpDecoder
{
    internal static CDecodedImage Decode(ReadOnlySpan<byte> file)
    {
        if (file.Length < 54) throw new InvalidDataException("Incomplete BMP header.");
        int offset = BinaryPrimitives.ReadInt32LittleEndian(file[10..]);
        int header = BinaryPrimitives.ReadInt32LittleEndian(file[14..]);
        int width = BinaryPrimitives.ReadInt32LittleEndian(file[18..]);
        int rows = BinaryPrimitives.ReadInt32LittleEndian(file[22..]);
        int height = Math.Abs(rows);
        int bits = BinaryPrimitives.ReadUInt16LittleEndian(file[28..]);
        int mode = BinaryPrimitives.ReadInt32LittleEndian(file[30..]);
        if (width <= 0 || height == 0 || header < 40 || offset < checked(14 + header)
            || bits is not (1 or 4 or 8 or 16 or 24 or 32)
            || (mode != 0 && !(mode == 3 && bits is 16 or 32)))
            throw new InvalidDataException("Unsupported BMP layout.");
        int stride = checked((width * bits + 31) / 32 * 4);
        if (offset + (long)height * stride > file.Length)
            throw new InvalidDataException("Truncated BMP pixels.");
        var palette = file[(14 + header)..offset];
        uint red = 0x7c00, green = 0x3e0, blue = 0x1f, alpha = 0;
        if (mode == 3)
        {
            if (offset < 66) throw new InvalidDataException("Missing BMP masks.");
            red = BinaryPrimitives.ReadUInt32LittleEndian(file[54..]);
            green = BinaryPrimitives.ReadUInt32LittleEndian(file[58..]);
            blue = BinaryPrimitives.ReadUInt32LittleEndian(file[62..]);
            if (header >= 56) alpha = BinaryPrimitives.ReadUInt32LittleEndian(file[66..]);
        }
        byte[] pixels = new byte[checked(width * height * 4)];
        int output = 0;
        bool anyAlpha = false;
        for (int row = 0; row < height; row++)
        {
            var line = file.Slice(offset + (rows < 0 ? row : height - 1 - row) * stride, stride);
            for (int column = 0; column < width; column++)
            {
                if (bits == 16 || mode == 3)
                {
                    uint value = bits == 16 ? BinaryPrimitives.ReadUInt16LittleEndian(line[(column * 2)..])
                        : BinaryPrimitives.ReadUInt32LittleEndian(line[(column * 4)..]);
                    pixels[output++] = Channel(value, red);
                    pixels[output++] = Channel(value, green);
                    pixels[output++] = Channel(value, blue);
                    pixels[output++] = alpha == 0 ? (byte)255 : Channel(value, alpha);
                    continue;
                }
                int bit = column * bits;
                var colour = bits <= 8
                    ? palette.Slice(((line[bit / 8] >> (8 - bits - bit % 8)) & ((1 << bits) - 1)) * 4, 4)
                    : line[(bit / 8)..];
                pixels[output++] = colour[2];
                pixels[output++] = colour[1];
                pixels[output++] = colour[0];
                pixels[output++] = bits == 32 ? colour[3] : (byte)255;
                anyAlpha |= pixels[output - 1] != 0;
            }
        }
        if (bits == 32 && mode == 0 && !anyAlpha)
            for (int index = 3; index < pixels.Length; index += 4) pixels[index] = 255;
        return new(width, height, pixels);
    }

    private static byte Channel(uint value, uint mask) =>
        CMaskedPixels.Widen((value & mask) >> BitOperations.TrailingZeroCount(mask), BitOperations.PopCount(mask));
}
