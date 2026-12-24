using System;
using System.Buffers.Binary;
using System.IO;
using System.IO.Compression;

namespace OpenHOI3.Content.Textures;

internal static class CPngDecoder
{
    private static readonly (int Left, int Top, int Step, int Rows)[] Adam7 =
        [(0, 0, 8, 8), (4, 0, 8, 8), (0, 4, 4, 8), (2, 0, 4, 4), (0, 2, 2, 4), (1, 0, 2, 2), (0, 1, 1, 2)];

    internal static CDecodedImage Decode(ReadOnlySpan<byte> file)
    {
        if (file.Length < 33 || !file[12..16].SequenceEqual("IHDR"u8) || BinaryPrimitives.ReadInt32BigEndian(file[8..]) != 13)
            throw new InvalidDataException("Invalid PNG header.");
        int width = BinaryPrimitives.ReadInt32BigEndian(file[16..]);
        int height = BinaryPrimitives.ReadInt32BigEndian(file[20..]);
        int depth = file[24], type = file[25];
        int channels = type switch { 0 or 3 => 1, 2 => 3, 4 => 2, 6 => 4, _ => 0 };
        if (width <= 0 || height <= 0 || channels == 0 || file[26] != 0 || file[27] != 0 || file[28] > 1
            || depth is not (1 or 2 or 4 or 8 or 16) || (channels > 1 && depth < 8) || (type == 3 && depth > 8))
            throw new InvalidDataException("Unsupported PNG layout.");
        ReadOnlySpan<byte> palette = default, transparency = default;
        using var encoded = new MemoryStream();
        int offset = 33;
        while (true)
        {
            if (file.Length - offset < 12) throw new InvalidDataException("Truncated PNG chunk.");
            int length = BinaryPrimitives.ReadInt32BigEndian(file[offset..]);
            var name = file.Slice(offset + 4, 4);
            var data = file.Slice(offset + 8, length);
            if (name.SequenceEqual("IEND"u8)) break;
            if (name.SequenceEqual("PLTE"u8)) palette = data;
            if (name.SequenceEqual("tRNS"u8)) transparency = data;
            if (name.SequenceEqual("IDAT"u8)) encoded.Write(data);
            offset = checked(offset + 12 + length);
        }
        encoded.Position = 0;
        using var stream = new ZLibStream(encoded, CompressionMode.Decompress);
        byte[] pixels = new byte[checked(width * height * 4)];
        int bits = depth * channels;
        int step = (bits + 7) / 8;
        Span<int> samples = stackalloc int[4];
        for (int pass = file[28] == 0 ? -1 : 0; pass < Adam7.Length; pass++)
        {
            var (left, top, across, down) = pass < 0 ? (0, 0, 1, 1) : Adam7[pass];
            if (left >= width || top >= height) continue;
            int columns = (width - left + across - 1) / across;
            byte[] line = new byte[checked((columns * bits + 7) / 8)];
            byte[] prior = new byte[line.Length];
            for (int row = top; row < height; row += down)
            {
                int filter = stream.ReadByte();
                stream.ReadExactly(line);
                for (int index = 0; index < line.Length; index++)
                {
                    int before = index < step ? 0 : line[index - step];
                    int above = prior[index];
                    int diagonal = index < step ? 0 : prior[index - step];
                    int prediction = filter switch
                    {
                        0 => 0, 1 => before, 2 => above, 3 => (before + above) / 2,
                        4 => Paeth(before, above, diagonal),
                        _ => throw new InvalidDataException("Unknown PNG filter.")
                    };
                    line[index] = unchecked((byte)(line[index] + prediction));
                }
                int bit = 0;
                for (int column = left; column < width; column += across)
                {
                    for (int channel = 0; channel < channels; channel++, bit += depth)
                        samples[channel] = depth == 16 ? BinaryPrimitives.ReadUInt16BigEndian(line.AsSpan(bit / 8))
                            : (line[bit / 8] >> (8 - depth - bit % 8)) & ((1 << depth) - 1);
                    var pixel = pixels.AsSpan((row * width + column) * 4, 4);
                    if (type == 3)
                    {
                        int entry = samples[0];
                        palette.Slice(entry * 3, 3).CopyTo(pixel);
                        pixel[3] = entry < transparency.Length ? transparency[entry] : (byte)255;
                        continue;
                    }
                    bool transparent = type is 0 or 2 && transparency.Length == channels * 2;
                    for (int channel = 0; transparent && channel < channels; channel++)
                        transparent = samples[channel] == BinaryPrimitives.ReadUInt16BigEndian(transparency[(channel * 2)..]);
                    for (int channel = 0; channel < 3; channel++)
                        pixel[channel] = CMaskedPixels.Widen((uint)samples[channels <= 2 ? 0 : channel], depth);
                    pixel[3] = type is 4 or 6 ? CMaskedPixels.Widen((uint)samples[channels - 1], depth)
                        : transparent ? (byte)0 : (byte)255;
                }
                (prior, line) = (line, prior);
            }
            if (pass < 0) break;
        }
        if (stream.ReadByte() != -1) throw new InvalidDataException("Trailing PNG image data.");
        return new(width, height, pixels);
    }

    private static int Paeth(int left, int above, int diagonal)
    {
        int horizontal = Math.Abs(above - diagonal), vertical = Math.Abs(left - diagonal);
        int corner = Math.Abs(left + above - 2 * diagonal);
        return horizontal <= vertical && horizontal <= corner ? left : vertical <= corner ? above : diagonal;
    }
}
