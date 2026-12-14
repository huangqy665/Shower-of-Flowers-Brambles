using System.Collections.Generic;
using System.IO;
using Godot;
using OpenHOI3.Content;
using OpenHOI3.Content.Shaders;

namespace OpenHOI3.Gfx;

/// <summary>
/// The install's effect files as Godot shaders: each read through the layers - a mod's over the install's - the first
/// time it is asked for, each pass of a technique translated for the target asked and made a <see cref="Shader"/> once,
/// and what a translation reports told once. A technique the file does not have, or a file no layer has, gives none.
/// See <c>docs/mechanics/shaders.md</c>.
/// </summary>
public sealed class CEffectShaders
{
	private readonly CDirectorySettings _directories;

	/// <summary>Set before requesting map effects; canvas effects are unaffected.</summary>
	public CSpatialShaderAdapter? SpatialAdapter { get; set; }
	/// <summary>
	/// Dillen's required map materials fail loading on a missing or unsupported effect.
	/// The default retains the upstream diagnostic-and-null behaviour for optional callers.
	/// </summary>
	public bool Strict { get; set; }
	private readonly Dictionary<string, CFxEffect?> _effects = new(System.StringComparer.OrdinalIgnoreCase);
	private readonly Dictionary<(string File, string Technique, int Pass, EShaderTarget Target, string? Drawn, string States, int StencilLayer), (Shader? Shader, CGodotShader? Translation)> _shaders = new();

	public CEffectShaders(CDirectorySettings directories)
	{
		_directories = directories;
	}

	/// <summary>
	/// An effect file as read, or null where no layer has it - reported once, at <paramref name="namedIn"/> and
	/// <paramref name="line"/> where the first asker knows where the file is named (<c>docs/mechanics/logs.md</c>, section 4).
	/// </summary>
	public CFxEffect? Effect(string file, string namedIn = "", int line = 0)
	{
		if (!_effects.TryGetValue(file, out CFxEffect? effect))
		{
			effect = CFxEffectReader.Read(_directories, file);
			_effects[file] = effect;
			if (effect is null)
			{
				Content.CDiagnostics.Problem(namedIn, line, $"shaders: no layer has gfx/FX/{file}");
			}
			else
			{
				foreach (string problem in effect.Problems)
				{
					Content.CDiagnostics.Warn($"shaders: {file}: {problem}");
				}
			}
		}
		if (Strict)
		{
			if (effect is null) throw new InvalidDataException($"Missing required map effect: gfx/FX/{file}");
			if (effect.Problems.Count != 0)
				throw new InvalidDataException($"Cannot parse required map effect gfx/FX/{file}: {string.Join("; ", effect.Problems)}");
		}
		return effect;
	}

	/// <summary>
	/// A pass of a technique of an effect file as a Godot shader, with its translation - what the engine is to set on it -
	/// or nulls where there is no such technique. <paramref name="device"/> is the device's render states around the draw,
	/// which the pass's own override (<c>shaders.md</c>, section 3.7), and <paramref name="shared"/> the parameters made
	/// Godot's global uniforms and their names, which the caller registers first (section 3.11), and
	/// <paramref name="stencilLayer"/> how many times the engine has cleared the stencil before the draw (section 3.7).
	/// <paramref name="namedIn"/> and <paramref name="line"/> are where the content names the file, where it does: a fault
	/// is reported there.
	/// </summary>
	public (Shader? Shader, CGodotShader? Translation) Get(string file, string technique, EShaderTarget target,
		string? drawnTexture = null, int pass = 0, IReadOnlyDictionary<string, string>? device = null,
		IReadOnlyDictionary<string, string>? shared = null, int stencilLayer = 0, string namedIn = "", int line = 0)
	{
		CFxEffect? effect = Effect(file, namedIn, line);
		CFxTechnique? found = effect?.Technique(technique);
		if (Strict && found is null)
			throw new InvalidDataException($"Required map effect gfx/FX/{file} has no technique '{technique}'.");
		if (Strict && (pass < 0 || pass >= found!.Passes.Count))
			throw new InvalidDataException($"Required map effect gfx/FX/{file}, technique '{technique}', has no pass {pass}.");
		string states = device is null ? "" : string.Join(";", System.Linq.Enumerable.Select(
			System.Linq.Enumerable.OrderBy(device, s => s.Key, System.StringComparer.Ordinal), s => s.Key + "=" + s.Value));
		states += "|" + (shared is null ? "" : string.Join(";", System.Linq.Enumerable.Select(
			System.Linq.Enumerable.OrderBy(shared, s => s.Key, System.StringComparer.Ordinal), s => s.Key + "=" + s.Value)));
		states += "|spatial=" + (target == EShaderTarget.Spatial ? SpatialAdapter?.Key ?? "" : "");
		var key = (file, technique, pass, target, drawnTexture, states, stencilLayer);
		if (_shaders.TryGetValue(key, out var made))
		{
			if (Strict && (made.Translation is null || made.Translation.Problems.Count != 0))
				throw new InvalidDataException($"Cannot translate required map effect gfx/FX/{file}, technique '{technique}', pass {pass}: "
					+ (made.Translation is null ? "no translated shader" : string.Join("; ", made.Translation.Problems)));
			return made;
		}
		made = (null, null);
		if (effect is not null && found is not null && pass >= 0 && pass < found.Passes.Count)
		{
			CGodotShader translation = CGodotShaderWriter.Write(effect, found, found.Passes[pass], target, drawnTexture, device, shared, stencilLayer, SpatialAdapter);
			foreach (string problem in translation.Problems)
			{
				Content.CDiagnostics.Warn($"shaders: {file} {technique}.{found.Passes[pass].Name}: {problem}");
			}
			if (Strict && translation.Problems.Count != 0)
				throw new InvalidDataException($"Cannot translate required map effect gfx/FX/{file}, technique '{technique}', pass '{found.Passes[pass].Name}': {string.Join("; ", translation.Problems)}");
			made = (new Shader { Code = translation.Code }, translation);
		}
		else if (effect is not null)
		{
			Content.CDiagnostics.Problem(namedIn, line, $"shaders: gfx/FX/{file} has no technique '{technique}'");
		}
		_shaders[key] = made;
		return made;
	}
}
