using OpenHOI3.Gfx;

namespace OpenHOI3.Gui;

/// <summary>Map rendering services only; no HOI3 simulation, GUI declarations or session globals.</summary>
public sealed class CGuiContext
{
	public required CTextureManager Textures { get; init; }
	public required CEffectShaders Effects { get; init; }
}
