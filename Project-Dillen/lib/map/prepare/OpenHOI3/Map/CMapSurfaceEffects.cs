using System.Collections.Generic;
using System.Linq;
using Dillen.Rendering;
using OpenHOI3.Content.Map;
using OpenHOI3.Gfx;

namespace OpenHOI3.Map;

public partial class CMapSurface
{
	private const int Ways = 4;
	public const string TerrainFile = "terrain_2_0.fx";
	public const string WaterFile = "water.fx";

	private const string SharedView = "fx_map_view";
	private const string SharedProjection = "fx_map_projection";

	private const string SharedTime = "fx_map_time";

	private static readonly Dictionary<string, string> Shared = new()
	{
		["ViewMatrix"] = SharedView,
		["ProjectionMatrix"] = SharedProjection,
	};

	private static readonly Dictionary<string, string> TimedShared = new(Shared) { ["vTime"] = SharedTime };

	private static (string Land, string Beach, bool Far, bool Political) Way(int way) => way switch
	{
		0 => ("TerrainShader_Graphical", "BeachShader_Graphical", false, false),
		1 => ("TerrainShader_Graphical", "BeachShader_Graphical", true, false),
		2 => ("TerrainShader_General", "BeachShader_General", false, true),
		_ => ("TerrainShader_General_Low", "BeachShader_General_Low", true, true),
	};

	private static readonly Dictionary<string, string> LandStates = Baseline(("ALPHABLENDENABLE", "0"), ("SRCBLEND", "ONE"), ("DESTBLEND", "ZERO"),
		("ALPHATESTENABLE", "0"));
	private static readonly Dictionary<string, string> BeachStates = Baseline(("ALPHABLENDENABLE", "1"), ("SRCBLEND", "SRCALPHA"), ("DESTBLEND", "ZERO"));
	private static readonly Dictionary<string, string> WaterStates = Baseline(("ALPHABLENDENABLE", "1"), ("SRCBLEND", "SRCALPHA"), ("DESTBLEND", "INVSRCALPHA"), ("ZENABLE", "1"));

	private static Dictionary<string, string> Baseline(params (string Name, string Value)[] states)
	{
		var baseline = new Dictionary<string, string>
		{
			["ALPHATESTENABLE"] = "1", ["ALPHAREF"] = "8", ["ALPHAFUNC"] = "GREATEREQUAL", ["ZENABLE"] = "1", ["ZWRITEENABLE"] = "1",
		};
		foreach ((string name, string value) in states)
		{
			baseline[name] = value;
		}
		return baseline;
	}

	public const string WaterBorderFile = "borders_2_0.fx";
	public const string WaterBorderTechnique = "WaterBorderShader";

	private static readonly Dictionary<string, string> WaterBorderStates = Baseline(("ALPHABLENDENABLE", "1"), ("SRCBLEND", "SRCALPHA"),
		("DESTBLEND", "INVSRCALPHA"), ("ZENABLE", "0"), ("ZWRITEENABLE", "1"));

	public const string RiverFile = "river.fx";
	public const string RiverTechnique = "RiverShader";
	public const string SurfFile = "beach.fx";

	private static readonly Dictionary<string, string> RiverStates = Baseline(("ALPHABLENDENABLE", "1"), ("SRCBLEND", "SRCALPHA"),
		("DESTBLEND", "INVSRCALPHA"), ("ZWRITEENABLE", "0"));

	private static readonly Dictionary<string, string> SurfStates = Baseline(("ALPHABLENDENABLE", "1"), ("SRCBLEND", "SRCALPHA"),
		("DESTBLEND", "INVSRCALPHA"));

	public const string TreeTechnique = "TreeShader";

	private static readonly Dictionary<string, string> TreeStates = Baseline(("ALPHABLENDENABLE", "1"), ("SRCBLEND", "SRCALPHA"),
		("DESTBLEND", "INVSRCALPHA"));

	public const string HierarchyFile = "hierarchy.fx";
	public const string HierarchyTechnique = "Hierarchy";
	public const string HierarchyPicture = "gfx/mapitems/hierarchy_line.tga";
	public const string CircleFile = "circle.fx";
	public const string FrontFile = "front.fx";
	public const string FrontTechnique = "Front";
	public const string FrontPicture = "gfx/mapitems/front_arrow.tga";
	public const string CirclePicture = "map/Sector.dds";

	private static readonly Dictionary<string, string> OverlayStates = Baseline(("ALPHABLENDENABLE", "1"), ("SRCBLEND", "SRCALPHA"),
		("DESTBLEND", "INVSRCALPHA"), ("ZENABLE", "0"), ("ZWRITEENABLE", "0"));

	private static Dictionary<string, string> MarkStates(bool additive) => Baseline(("ALPHABLENDENABLE", "1"),
		("SRCBLEND", additive ? "ONE" : "SRCALPHA"), ("DESTBLEND", additive ? "ONE" : "INVSRCALPHA"), ("ZENABLE", "0"),
		("ZWRITEENABLE", "0"));

	public const string BorderTechnique = "TerrainShader_Border";

	private static readonly Dictionary<string, string> BorderStates = Baseline(("ALPHABLENDENABLE", "1"), ("SRCBLEND", "SRCALPHA"), ("DESTBLEND", "INVSRCALPHA"));

	public const string BattleArrowFile = "battlearrow.fx";
	public const string BattleArrowTechnique = "BattleArrow";
	public const string MapInfoFile = "mapinfo.fx";
	public const string MapInfoTechnique = "MapInfo";

	private const int PlanStencilLayers = 50;

	private static readonly Dictionary<string, string> PlanStates = Baseline(("ALPHABLENDENABLE", "1"), ("SRCBLEND", "SRCALPHA"), ("DESTBLEND", "INVSRCALPHA"));

	private static readonly string[] WaterTechniques =
		{ "WaterNear", "WaterFar", "WaterNearColor", "WaterFarColor", "WaterSimple", "WaterSimpleColor" };

	internal static IEnumerable<CEffectRequest> EffectRequests(CMap map, CBorderCache corners, DillenPathGraphics.Prepared paths)
	{
		for (int way = 0; way < Ways; way++)
		{
			var names = Way(way);
			yield return new(TerrainFile, names.Land, LandStates, Shared, Identity: true);
			yield return new(TerrainFile, names.Beach, BeachStates, Shared, Identity: true);
		}
		yield return new(TerrainFile, BorderTechnique, BorderStates, Shared);
		if (map.TreeTypes.Count > 0) yield return new(TerrainFile, TreeTechnique, TreeStates, Shared);
		foreach (string name in WaterTechniques) yield return new(WaterFile, name, WaterStates, Identity: true);
		if (corners.WaterBorders.Any(tile => tile.Count > 0))
			yield return new(WaterBorderFile, WaterBorderTechnique, WaterBorderStates);
		if (map.RiversFile != null) yield return new(RiverFile, RiverTechnique, RiverStates, TimedShared);
		yield return new(SurfFile, "BeachShader", SurfStates, TimedShared);
		yield return new(SurfFile, "BeachShaderColor", SurfStates, TimedShared);
		yield return new(FrontFile, FrontTechnique, OverlayStates, Optional: true);
		yield return new(HierarchyFile, HierarchyTechnique, OverlayStates, Optional: true, Overlay: true);
		yield return new(CircleFile, "Standard", OverlayStates, Shared, Optional: true);
		foreach (bool additive in new[] { false, true })
			yield return new(CProjectionType.EffectFile, CProjectionType.Technique, MarkStates(additive), Shared, Layer: additive ? 1 : 0, Optional: true);
		yield return new(MapInfoFile, MapInfoTechnique, PlanStates, Optional: true);
		for (int layer = 0; layer < PlanStencilLayers; layer++)
			for (int pass = 0; pass < 2; pass++)
				yield return new(BattleArrowFile, BattleArrowTechnique, PlanStates, Pass: pass, Layer: layer, Optional: true);
		foreach (var request in paths.Requests(OverlayStates)) yield return request;
	}
}
