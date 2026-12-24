using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Linq;

namespace OpenHOI3.Content.Textures;

internal sealed class CJpegDecoder(byte[] file)
{
    private static readonly int[] Zigzag =
    [
         0, 1, 8,16, 9, 2, 3,10,17,24,32,25,18,11, 4, 5,
        12,19,26,33,40,48,41,34,27,20,13, 6, 7,14,21,28,
        35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,
        58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63
    ];
    private static readonly double[] Basis = Enumerable.Range(0, 64).Select(index =>
        Math.Cos((2 * (index / 8) + 1) * (index % 8) * Math.PI / 16) *
        (index % 8 == 0 ? Math.Sqrt(0.125) : 0.5)).ToArray();

    private sealed class Plane(int id, int sampling, int table)
    {
        internal readonly int Id = id, Across = sampling >> 4, Down = sampling & 15, Table = table;
        internal int Dc, Ac, Predictor, Stride;
        internal int[] Blocks = [];
        internal byte[] Samples = [];
    }

    private readonly Dictionary<int, int[]> quantizers = new();
    private readonly Dictionary<int, Dictionary<int, byte>> codes = new();
    private readonly List<Plane> planes = new();
    private int offset = 2, width, height, maxAcross, maxDown, columns, rows, restart;
    private int bits, remaining, skip;
    private bool progressive, hasScan;

    internal static CDecodedImage Decode(byte[] file) => new CJpegDecoder(file).Read();

    private int Next()
    {
        if (offset >= file.Length) throw new EndOfStreamException();
        return file[offset++];
    }

    private int Marker()
    {
        if (Next() != 255) throw new InvalidDataException("Missing JPEG marker.");
        int marker;
        do marker = Next(); while (marker == 255);
        return marker;
    }

    private CDecodedImage Read()
    {
        while (true)
        {
            int marker = Marker();
            if (marker == 0xd9) break;
            int length = (Next() << 8 | Next()) - 2;
            var data = file.AsSpan(offset, length);
            offset += length;
            switch (marker)
            {
                case 0xc0 or 0xc1 or 0xc2:
                    progressive = marker == 0xc2;
                    Frame(data);
                    break;
                case 0xdb:
                    while (!data.IsEmpty)
                    {
                        int bytes = data[0] >> 4 == 0 ? 1 : 2;
                        var table = quantizers[data[0] & 15] = new int[64];
                        data = data[1..];
                        for (int index = 0; index < 64; index++, data = data[bytes..])
                            table[index] = bytes == 1 ? data[0] : BinaryPrimitives.ReadUInt16BigEndian(data);
                    }
                    break;
                case 0xc4:
                    while (!data.IsEmpty)
                    {
                        var table = codes[data[0]] = new Dictionary<int, byte>();
                        int code = 1, cursor = 17;
                        for (int size = 1; size <= 16; size++)
                        {
                            code <<= 1;
                            for (int symbol = 0; symbol < data[size]; symbol++) table.Add(code++, data[cursor++]);
                        }
                        data = data[cursor..];
                    }
                    break;
                case 0xdd:
                    restart = BinaryPrimitives.ReadUInt16BigEndian(data);
                    break;
                case 0xda:
                    Scan(data);
                    hasScan = true;
                    break;
                case >= 0xe0 and <= 0xef or 0xfe:
                    break;
                default:
                    throw new InvalidDataException($"Unsupported JPEG marker {marker:X2}.");
            }
        }
        if (!hasScan) throw new InvalidDataException("Missing JPEG image.");
        foreach (var plane in planes) Transform(plane);
        var pixels = new byte[checked(width * height * 4)];
        int output = 0;
        for (int row = 0; row < height; row++)
            for (int column = 0; column < width; column++)
            {
                int luminance = Sample(planes[0], row, column);
                int blue = planes.Count == 1 ? 0 : Sample(planes[1], row, column) - 128;
                int red = planes.Count == 1 ? 0 : Sample(planes[2], row, column) - 128;
                pixels[output++] = Clamp(luminance + 1.402 * red);
                pixels[output++] = Clamp(luminance - 0.344136 * blue - 0.714136 * red);
                pixels[output++] = Clamp(luminance + 1.772 * blue);
                pixels[output++] = 255;
            }
        return new(width, height, pixels);
    }

    private void Frame(ReadOnlySpan<byte> data)
    {
        height = BinaryPrimitives.ReadUInt16BigEndian(data[1..]);
        width = BinaryPrimitives.ReadUInt16BigEndian(data[3..]);
        if (planes.Count != 0 || data[0] != 8 || data[5] is not (1 or 3) || width == 0 || height == 0
            || data.Length != 6 + data[5] * 3)
            throw new InvalidDataException("Unsupported JPEG frame.");
        for (int index = 6; index < data.Length; index += 3)
        {
            var plane = new Plane(data[index], data[index + 1], data[index + 2]);
            if (plane.Across is < 1 or > 4 || plane.Down is < 1 or > 4)
                throw new InvalidDataException("Invalid JPEG sampling.");
            planes.Add(plane);
            maxAcross = Math.Max(maxAcross, plane.Across);
            maxDown = Math.Max(maxDown, plane.Down);
        }
        columns = (width + maxAcross * 8 - 1) / (maxAcross * 8);
        rows = (height + maxDown * 8 - 1) / (maxDown * 8);
        foreach (var plane in planes)
        {
            plane.Stride = columns * plane.Across;
            plane.Blocks = new int[checked(plane.Stride * rows * plane.Down * 64)];
        }
    }

    private int Bits(int count)
    {
        int result = 0;
        while (count-- > 0)
        {
            if (remaining == 0)
            {
                bits = Next();
                if (bits == 255 && Next() != 0) throw new InvalidDataException("Unexpected marker in JPEG scan.");
                remaining = 8;
            }
            result = (result << 1) | ((bits >> --remaining) & 1);
        }
        return result;
    }

    private int Symbol(int key)
    {
        if (!codes.TryGetValue(key, out var table)) throw new InvalidDataException("Missing JPEG Huffman table.");
        int code = 1;
        for (int size = 1; size <= 16; size++)
        {
            code = (code << 1) | Bits(1);
            if (table.TryGetValue(code, out byte symbol)) return symbol;
        }
        throw new InvalidDataException("Invalid JPEG Huffman code.");
    }

    private int Signed(int count)
    {
        if (count > 16) throw new InvalidDataException("Invalid JPEG magnitude.");
        if (count == 0) return 0;
        int value = Bits(count);
        return value < (1 << (count - 1)) ? value + 1 - (1 << count) : value;
    }

    private void Scan(ReadOnlySpan<byte> data)
    {
        if (data[0] < 1 || data[0] > planes.Count || data.Length != 4 + 2 * data[0])
            throw new InvalidDataException("Invalid JPEG scan.");
        var selected = new Plane[data[0]];
        for (int index = 0; index < selected.Length; index++)
        {
            int id = data[1 + index * 2], tables = data[2 + index * 2];
            var plane = planes.Find(item => item.Id == id) ?? throw new InvalidDataException("Unknown JPEG component.");
            plane.Dc = tables >> 4;
            plane.Ac = 16 | (tables & 15);
            selected[index] = plane;
        }
        int first = data[^3], last = data[^2], high = data[^1] >> 4, low = data[^1] & 15;
        if (first > last || last > 63 || (high != 0 && high != low + 1)
            || (!progressive && (first != 0 || last != 63 || low != 0)))
            throw new InvalidDataException("Invalid JPEG scan parameters.");
        bool interleaved = selected.Length > 1;
        int across = interleaved ? columns : (width * selected[0].Across + 8 * maxAcross - 1) / (8 * maxAcross);
        int down = interleaved ? rows : (height * selected[0].Down + 8 * maxDown - 1) / (8 * maxDown);
        for (int unit = 0; unit < across * down; unit++)
        {
            if (unit == 0 || (restart > 0 && unit % restart == 0))
            {
                remaining = skip = 0;
                foreach (var plane in selected) plane.Predictor = 0;
                if (unit != 0 && Marker() is not (>= 0xd0 and <= 0xd7))
                    throw new InvalidDataException("Missing JPEG restart marker.");
            }
            foreach (var plane in selected)
            {
                int wide = interleaved ? plane.Across : 1, tall = interleaved ? plane.Down : 1;
                for (int row = 0; row < tall; row++)
                    for (int column = 0; column < wide; column++)
                    {
                        int block = (unit / across * tall + row) * plane.Stride + unit % across * wide + column;
                        Block(plane, plane.Blocks.AsSpan(block * 64, 64), first, last, high, low);
                    }
            }
        }
    }

    private void Block(Plane plane, Span<int> block, int first, int last, int high, int low)
    {
        if (first == 0)
        {
            if (high == 0)
            {
                plane.Predictor += Signed(Symbol(plane.Dc));
                block[0] = plane.Predictor << low;
            }
            else block[0] |= Bits(1) << low;
            first++;
        }
        int index = first;
        while (index <= last && skip == 0)
        {
            int symbol = Symbol(plane.Ac), run = symbol >> 4, size = symbol & 15;
            if (size == 0 && run != 15)
            {
                skip = (1 << run) + Bits(run);
                break;
            }
            if (high == 0)
            {
                index += run;
                if (size != 0)
                {
                    if (index > last) throw new InvalidDataException("Invalid JPEG run length.");
                    block[index] = Signed(size) << low;
                }
                index++;
            }
            else
            {
                int newValue = size == 0 ? 0 : Signed(1) << low;
                while (index <= last)
                {
                    if (block[index] != 0) Refine(ref block[index], low);
                    else if (run-- == 0)
                    {
                        block[index++] = newValue;
                        break;
                    }
                    index++;
                }
            }
        }
        if (skip > 0)
        {
            if (high != 0)
                for (; index <= last; index++) if (block[index] != 0) Refine(ref block[index], low);
            skip--;
        }
    }

    private void Refine(ref int value, int shift)
    {
        if (Bits(1) != 0) value += Math.Sign(value) << shift;
    }

    private void Transform(Plane plane)
    {
        if (!quantizers.TryGetValue(plane.Table, out var table)) throw new InvalidDataException("Missing JPEG quantizer.");
        plane.Samples = new byte[plane.Blocks.Length];
        Span<double> coefficients = stackalloc double[64];
        Span<double> intermediate = stackalloc double[64];
        for (int start = 0; start < plane.Blocks.Length; start += 64)
        {
            for (int index = 0; index < 64; index++)
                coefficients[Zigzag[index]] = (double)plane.Blocks[start + index] * table[index];
            for (int row = 0; row < 8; row++)
                for (int column = 0; column < 8; column++)
                {
                    double total = 0;
                    for (int term = 0; term < 8; term++)
                        total += coefficients[row * 8 + term] * Basis[column * 8 + term];
                    intermediate[row * 8 + column] = total;
                }
            for (int row = 0; row < 8; row++)
                for (int column = 0; column < 8; column++)
                {
                    double total = 128;
                    for (int term = 0; term < 8; term++)
                        total += intermediate[term * 8 + column] * Basis[row * 8 + term];
                    plane.Samples[start + row * 8 + column] = Clamp(total);
                }
        }
        plane.Blocks = [];
    }

    private int Sample(Plane plane, int row, int column)
    {
        row = row * plane.Down / maxDown;
        column = column * plane.Across / maxAcross;
        int block = row / 8 * plane.Stride + column / 8;
        return plane.Samples[block * 64 + row % 8 * 8 + column % 8];
    }

    private static byte Clamp(double value) => (byte)Math.Clamp(value + 0.5, 0, 255);
}
