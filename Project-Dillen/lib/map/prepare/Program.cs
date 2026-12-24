using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Text;
using Dillen.Map.Host;

CultureInfo.DefaultThreadCurrentCulture = CultureInfo.InvariantCulture;
CultureInfo.DefaultThreadCurrentUICulture = CultureInfo.InvariantCulture;

try
{
    var options = new Dictionary<string, string>(StringComparer.Ordinal);
    for (int index = 0; index < args.Length; index += 2)
    {
        string key = args[index];
        if (key is not ("--input" or "--output" or "--cache-root" or "--graphics-root")
            || index + 1 == args.Length || string.IsNullOrWhiteSpace(args[index + 1])
            || args[index + 1].StartsWith("--", StringComparison.Ordinal)
            || !options.TryAdd(key, Path.GetFullPath(args[index + 1])))
            throw new ArgumentException("Invalid, repeated or incomplete option: " + key);
    }
    if (!options.TryGetValue("--input", out string? input)
        || !options.TryGetValue("--output", out string? output)
        || !options.TryGetValue("--cache-root", out string? cacheRoot))
        throw new ArgumentException("Usage: Graphics --input DIR --output FILE --cache-root DIR [--graphics-root DIR]");
    if (!BitConverter.IsLittleEndian)
        throw new PlatformNotSupportedException("Graphics requires a little-endian build host.");

    Directory.CreateDirectory(Path.GetDirectoryName(output)!);
    string temporary = output + "." + Guid.NewGuid().ToString("N") + ".tmp";
    try
    {
        using (var stream = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None, 65536))
        using (var writer = new BinaryWriter(stream, Encoding.UTF8))
            MapResources.Write(writer, input, options.GetValueOrDefault("--graphics-root", ""), cacheRoot, Console.WriteLine);
        File.Move(temporary, output, overwrite: true);
    }
    finally
    {
        File.Delete(temporary);
    }
    return 0;
}
catch (Exception error)
{
    Console.Error.WriteLine($"Graphics: {error}");
    return 1;
}
