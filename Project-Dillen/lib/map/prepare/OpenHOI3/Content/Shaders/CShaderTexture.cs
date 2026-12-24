namespace OpenHOI3.Content.Shaders;

public sealed record CShaderTexture(string FxSampler, string Name, string? Texture, string? File, string Filter, bool Repeat);
