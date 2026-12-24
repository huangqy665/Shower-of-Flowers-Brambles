using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace OpenHOI3.Content;

internal static class CPreparedFile
{
    internal static string Key<T>(T value) => Convert.ToHexString(SHA256.HashData(JsonSerializer.SerializeToUtf8Bytes(value)));

    internal static string Folder(string root) =>
        Path.Combine(root, "prepared", typeof(CPreparedFile).Module.ModuleVersionId.ToString("N"));

    internal static T? Read<T>(string path, Func<BinaryReader, T?> read, Action<string> status) where T : class
    {
        if (!File.Exists(path)) return null;
        try
        {
            using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete, 65536);
            Span<byte> expected = stackalloc byte[32];
            stream.ReadExactly(expected);
            if (!SHA256.HashData(stream).AsSpan().SequenceEqual(expected))
                throw new InvalidDataException("checksum mismatch");
            stream.Position = expected.Length;
            using var reader = new BinaryReader(stream);
            T? result = read(reader);
            if (result != null && stream.Position != stream.Length) throw new InvalidDataException("unexpected trailing data");
            return result;
        }
        catch (Exception error) when (error is IOException or InvalidDataException or JsonException or OverflowException or ArgumentException)
        {
            status($"Ignoring invalid prepared file {path}: {error.Message}");
            return null;
        }
    }

    internal static void Write(string path, Action<BinaryWriter> write, Action<string> status)
    {
        string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None, 65536))
            using (var hash = SHA256.Create())
            {
                stream.Position = 32;
                using (var digest = new CryptoStream(stream, hash, CryptoStreamMode.Write, leaveOpen: true))
                using (var writer = new BinaryWriter(digest, Encoding.UTF8, leaveOpen: true))
                    write(writer);
                stream.Position = 0;
                stream.Write(hash.Hash!);
            }
            File.Move(temporary, path, overwrite: true);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            status($"Could not persist {path}: {error.Message}");
        }
        finally
        {
            try { File.Delete(temporary); }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException) { status(error.Message); }
        }
    }

    internal static void WriteArray<T>(this BinaryWriter writer, T[]? values) where T : unmanaged
    {
        writer.Write(values?.Length ?? -1);
        if (values != null) writer.Write(MemoryMarshal.AsBytes(values.AsSpan()));
    }

    internal static T[] ReadArray<T>(this BinaryReader reader, int? length = null) where T : unmanaged
    {
        return ReadValues<T>(reader, reader.ReadInt32(), length);
    }

    internal static T[]? ReadOptionalArray<T>(this BinaryReader reader, int length) where T : unmanaged
    {
        int count = reader.ReadInt32();
        return count == -1 ? null : ReadValues<T>(reader, count, length);
    }

    private static T[] ReadValues<T>(BinaryReader reader, int count, int? length) where T : unmanaged
    {
        if (count < 0 || (length.HasValue && length.Value != count)
            || (long)count * System.Runtime.CompilerServices.Unsafe.SizeOf<T>() > reader.BaseStream.Length - reader.BaseStream.Position)
            throw new InvalidDataException("Invalid prepared array length.");
        var values = GC.AllocateUninitializedArray<T>(count);
        reader.BaseStream.ReadExactly(MemoryMarshal.AsBytes(values.AsSpan()));
        return values;
    }
}
