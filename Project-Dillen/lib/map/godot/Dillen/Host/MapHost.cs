using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using Dillen.Map.Interop;
using Dillen.Rendering;
using Godot;
using OpenHOI3.Content.Map;
using OpenHOI3.Interface.Map;
using OpenHOI3.Map;

namespace Dillen.Map.Host;

/// <summary>Godot owns the window and GPU; the native session owns world, commands, camera policy and identity.</summary>
public partial class MapHost : Node
{
    private MapSessionWorker? _worker;
    private RenderSnapshot? _presented;
    private float _linkPhase;
    private long _lastPickTicket;
    private long _completed;
    private bool _probe;
    private MapResources? _resources;
    private CMapSurface? _surface;
    private DillenMapPicking? _picker;
    private GuiCanvas? _gui;
    private Line2D? _selectionBox;
    private readonly ConcurrentQueue<string> _messages = new();
    private readonly Dictionary<string, string> _arguments = new(StringComparer.Ordinal);
    private Label _status = null!;
    private Label _province = null!;
    private OptionButton _modes = null!;
    private Button _pause = null!;
    private PanelContainer _startPanel = null!;
    private HBoxContainer _toolbar = null!;
    private LineEdit _session = null!, _graphics = null!, _date = null!;
    private bool _busy, _closing;
    private (Vector2I Pixel, ulong Revision, ushort Dense)? _zoomAnchor;
    private byte[]? _palette, _stripes;
    private ushort[]? _groups;
    private uint _selection = uint.MaxValue;
    private double _pickElapsed;
    private Vector2I _lastPointer = new(-1,-1);
    private ulong _lastPickViewRevision = ulong.MaxValue;
    private string? _lastError;
    private bool _failed;
    private bool _worldBegun;

    public override void _Ready()
    {
        try
        {
            ParseArguments();
            BuildControls();
            if (_arguments.TryGetValue("session", out string? session))
            {
                _toolbar.Hide();
                _startPanel.Hide();
                _status.Hide();
                _session.Text = session;
                _graphics.Text = _arguments.GetValueOrDefault("graphics-root", "");
                _date.Text = _arguments.GetValueOrDefault("date", "");
                _ = LoadMap();
            }
        }
        catch (Exception error) { Report(error); }
    }

    private void ParseArguments()
    {
        string[] args = OS.GetCmdlineUserArgs();
        var allowed = new HashSet<string>(new[] { "session", "graphics-root", "content-root", "date", "native", "cache-root", "mode", "capture", "quit-after-ready" });
        for (int i = 0; i < args.Length; i++)
        {
            string name = args[i].StartsWith("--", StringComparison.Ordinal) ? args[i][2..] : "";
            if (!allowed.Contains(name) || i + 1 >= args.Length) throw new ArgumentException("Unknown or incomplete map option: " + args[i]);
            _arguments[name] = args[++i];
        }
    }

    private void BuildControls()
    {
        var canvas = new CanvasLayer { Layer = 100 };
        AddChild(canvas);
        var root = new Control { MouseFilter = Control.MouseFilterEnum.Ignore };
        root.SetAnchorsAndOffsetsPreset(Control.LayoutPreset.FullRect);
        canvas.AddChild(root);
        var bar = _toolbar = new HBoxContainer { Position = new Vector2(12,12) };
        root.AddChild(bar);
        _modes = new OptionButton { CustomMinimumSize = new Vector2(160,34), Disabled = true };
        _modes.ItemSelected += index => ChangeMode((int)index);
        bar.AddChild(_modes);
        var terrain = new CheckButton { Text = "地形视图" };
        terrain.Toggled += enabled => { if (_surface is not null) _surface.Style = enabled ? 0 : 2; };
        bar.AddChild(terrain);
        _pause = new Button { Text = "开始", Disabled = true };
        _pause.Pressed += ToggleSimulation;
        bar.AddChild(_pause);
        var step = new Button { Text = "推进一刻", TooltipText = "按 Dillen 会话声明的时钟推进一个 tick。" };
        step.Pressed += () => _worker?.Post(new SessionInput(SessionAction.Step));
        bar.AddChild(step);
        _province = new Label { Text = "", MouseFilter = Control.MouseFilterEnum.Ignore };
        bar.AddChild(_province);
        _status = new Label { Position = new Vector2(14,58), MouseFilter = Control.MouseFilterEnum.Ignore, AutowrapMode = TextServer.AutowrapMode.WordSmart };
        _status.CustomMinimumSize = new Vector2(1100,40);
        root.AddChild(_status);
        _startPanel = new PanelContainer { Position = new Vector2(60,125), CustomMinimumSize = new Vector2(780,280) };
        root.AddChild(_startPanel);
        var box = new VBoxContainer();
        _startPanel.AddChild(box);
        box.AddChild(new Label { Text = "打开 Dillen 地图" });
        _session = AddPath(box, "会话文件", FileDialog.FileModeEnum.OpenFile, "*.dsession ; Dillen session");
        _graphics = AddPath(box, "地图素材目录", FileDialog.FileModeEnum.OpenDir, null);
        var dateRow = new HBoxContainer(); box.AddChild(dateRow);
        dateRow.AddChild(new Label { Text = "开始日期", CustomMinimumSize = new Vector2(125,30) });
        _date = new LineEdit { PlaceholderText = "例如 1936.1.1（无时钟的内容可留空）", SizeFlagsHorizontal = Control.SizeFlags.ExpandFill };
        dateRow.AddChild(_date);
        var load = new Button { Text = "打开", CustomMinimumSize = new Vector2(0,40) };
        load.Pressed += () => { if (!_busy) _ = LoadMap(); };
        box.AddChild(load);
    }

    private LineEdit AddPath(VBoxContainer parent, string label, FileDialog.FileModeEnum mode, string? filter)
    {
        var row = new HBoxContainer(); parent.AddChild(row);
        row.AddChild(new Label { Text = label, CustomMinimumSize = new Vector2(125,32) });
        var input = new LineEdit { SizeFlagsHorizontal = Control.SizeFlags.ExpandFill, CustomMinimumSize = new Vector2(500,32) };
        row.AddChild(input);
        var browse = new Button { Text = "选择" }; row.AddChild(browse);
        var dialog = new FileDialog { FileMode = mode, Access = FileDialog.AccessEnum.Filesystem, Title = label };
        if (filter is not null) dialog.Filters = new[] { filter };
        AddChild(dialog);
        dialog.FileSelected += path => input.Text = path;
        dialog.DirSelected += path => input.Text = path;
        browse.Pressed += () => dialog.PopupCenteredRatio(.75f);
        return input;
    }

    private async Task LoadMap()
    {
        if (_busy || _worker is not null) return;
        _busy = true;
        NativeMap? loading = null;
        try
        {
            string session = Path.GetFullPath(_session.Text.Trim());
            string graphics = _graphics.Text.Trim();
            if (!File.Exists(session)) throw new FileNotFoundException("找不到会话文件：" + session);
            if (graphics.Length != 0 && !Directory.Exists(graphics)) throw new DirectoryNotFoundException("找不到地图素材目录：" + graphics);
            string contentRoot = _arguments.GetValueOrDefault("content-root", "");
            string cache = _arguments.GetValueOrDefault("cache-root", ProjectSettings.GlobalizePath("user://map-cache"));
            (int year,int month,int day) = ParseDate(_date.Text);
            string? library = _arguments.GetValueOrDefault("native");
            string? mode = _arguments.GetValueOrDefault("mode");
            _status.Text = "正在载入地图……";
            var elapsed = System.Diagnostics.Stopwatch.StartNew();
            MapResources resources = await Task.Run(() =>
            {
                loading = new NativeMap(library);
                loading.Prepare(session, contentRoot);
                _messages.Enqueue($"DILLEN_PREPARED elapsed_ms={elapsed.ElapsedMilliseconds}");
                loading.Select(year,month,day);
                _messages.Enqueue($"DILLEN_SELECTED elapsed_ms={elapsed.ElapsedMilliseconds}");
                if (!string.IsNullOrEmpty(mode)) loading.Refresh(mode);
                loading.OpenGui();
                _messages.Enqueue($"DILLEN_GUI_PRELOADED elapsed_ms={elapsed.ElapsedMilliseconds}");
                return MapResources.Load(loading,graphics,cache,message => _messages.Enqueue(message));
            });
            NativeMap ready = loading ?? throw new InvalidOperationException("The native map session did not finish loading.");
            if (_closing) { ready.Dispose(); return; }
            _resources = resources;
            var rendering = resources.CreateRenderingContext(ready);
            rendering.Effects.Strict = true;
            ValidateEffects(resources, rendering);
            _surface = new CMapSurface();
            _surface.Setup(resources.Map,rendering,resources.Cache,resources.Tiles,resources.Map.Width / CQuadTile.Size + 1,
                simpleWater:false,waves:true,trees:true,resources.Corners);
            AddChild(_surface);
            _surface.EnsureDillenReady();
            _surface.SetupDillenPaths(resources.Directories);
            _picker = new DillenMapPicking(); AddChild(_picker);
            _picker.Setup(_surface,resources.Raster,resources.Map.Width,resources.Map.Height);
            _picker.PickCompleted += HoverCompleted;
            _modes.Clear();
            for (int i = 0; i < resources.Modes.Length; i++) _modes.AddItem(resources.Modes[i].Label.Length == 0 ? resources.Modes[i].Id : resources.Modes[i].Label,i);
            using (var metadata = ready.Metadata())
            {
                if (metadata.RootElement.TryGetProperty("polar_colour",out var polar) && polar.ValueKind == System.Text.Json.JsonValueKind.Number && polar.TryGetUInt32(out uint colour))
                    _surface.SetDillenPolarColour(new Color(((colour>>16)&255)/255f,((colour>>8)&255)/255f,(colour&255)/255f));
            }
            var guiLayer = new CanvasLayer { Layer = 50 };
            AddChild(guiLayer);
            _gui = new GuiCanvas(); guiLayer.AddChild(_gui);
            _selectionBox = new Line2D { Name = "SelectionBox", Visible = false, Width = 2, DefaultColor = Colors.White, Closed = true };
            guiLayer.AddChild(_selectionBox);
            _gui.Failed += Report;
            _probe = !string.IsNullOrEmpty(System.Environment.GetEnvironmentVariable("DILLEN_PROBE_OUTPUT"));
            var worker = new MapSessionWorker(ready,ViewportSize(),_messages);
            _worker = worker;
            loading = null;
            await worker.Ready;
            if (_closing) return;
            var first = worker.Latest!;
            _gui.Setup(worker,first.Gui.Available != 0);
            _toolbar.Visible = !_gui.Available;
            _status.Visible = !_gui.Available;
            _modes.Disabled = false; _pause.Disabled = false;
            _startPanel.Hide();
            _palette = _stripes = null;
            _groups = null;
            _selection = uint.MaxValue;
            _zoomAnchor = null;
            _presented = null;
            _lastPickTicket = _completed = 0;
            Present(first);
            if (_probe) SetMeta("dillen_ready",true);
            _busy = false;
            _status.Text = "拖动地图，滚轮缩放；点击省份选择。";
            GD.Print($"DILLEN_MAP_READY width={resources.Map.Width} height={resources.Map.Height} provinces={resources.Map.ProvinceCount-1} tiles={resources.Tiles.Count} gui={_gui.Available} elapsed_ms={elapsed.ElapsedMilliseconds}");
            if (_arguments.TryGetValue("capture", out string? capture))
            {
                if (DisplayServer.GetName() == "headless") throw new InvalidOperationException("截图需要图形渲染设备；headless 启动只能检查加载与数据接线。");
                await ToSignal(RenderingServer.Singleton,RenderingServer.SignalName.FramePostDraw);
                using Image image = GetViewport().GetTexture().GetImage();
                if (image.IsEmpty()) throw new InvalidOperationException("The selected rendering device cannot capture a frame.");
                Error saved = image.SavePng(Path.GetFullPath(capture));
                if (saved != Error.Ok) throw new IOException("Screenshot failed: " + saved);
            }
            if (_arguments.TryGetValue("quit-after-ready", out string? wait))
            {
                await ToSignal(GetTree().CreateTimer(double.Parse(wait,CultureInfo.InvariantCulture)),SceneTreeTimer.SignalName.Timeout);
                GetTree().Quit(_failed ? 1 : 0);
            }
        }
        catch (Exception error)
        {
            if (_closing) { loading?.Dispose(); return; }
            Report(error);
            if (_gui is not null) { _gui.GetParent().QueueFree(); _gui = null; }
            _picker?.QueueFree(); _picker = null;
            _surface?.QueueFree(); _surface = null;
            loading?.Dispose(); _worker?.Dispose(); _worker = null; _resources = null; _presented = null;
            _startPanel.Show();
            _toolbar.Show();
            if (_arguments.ContainsKey("quit-after-ready")) GetTree().Quit(1);
        }
        finally { _busy = false; }
    }

    private static (int,int,int) ParseDate(string text)
    {
        if (string.IsNullOrWhiteSpace(text)) return (0,0,0);
        string[] pieces = text.Trim().Split(new[] { '.', '-', '/' });
        if (pieces.Length != 3 || !int.TryParse(pieces[0],out int year) || !int.TryParse(pieces[1],out int month) || !int.TryParse(pieces[2],out int day))
            throw new ArgumentException("日期格式应为 年.月.日。");
        return (year,month,day);
    }

    private static void ValidateEffects(MapResources resources, OpenHOI3.Gui.CGuiContext rendering)
    {
        var techniques = new Dictionary<string,List<string>>(StringComparer.Ordinal)
        {
            [CMapSurface.TerrainFile] = new() { "TerrainShader_Graphical", "BeachShader_Graphical", "TerrainShader_General", "BeachShader_General", "TerrainShader_General_Low", "BeachShader_General_Low", CMapSurface.BorderTechnique },
            [CMapSurface.WaterFile] = new() { "WaterNear", "WaterFar", "WaterNearColor", "WaterFarColor" },
            [CMapSurface.SurfFile] = new() { "BeachShader", "BeachShaderColor" }
        };
        if (resources.Corners.WaterBorders.Any(tile => tile.Count != 0)) techniques[CMapSurface.WaterBorderFile] = new() { CMapSurface.WaterBorderTechnique };
        if (resources.Map.RiversFile is not null) techniques[CMapSurface.RiverFile] = new() { CMapSurface.RiverTechnique };
        if (resources.Map.TreeTypes.Count > 0) techniques[CMapSurface.TerrainFile].Add(CMapSurface.TreeTechnique);
        foreach (var (file,names) in techniques)
        {
            var effect = rendering.Effects.Effect(file) ?? throw new FileNotFoundException("缺少地图效果文件：gfx/FX/"+file);
            if (effect.Problems.Count > 0) throw new InvalidDataException("地图效果文件无法解析："+file+"\n"+string.Join("\n",effect.Problems));
            foreach (string name in names)
                if (effect.Technique(name) is not { Passes.Count: > 0 })
                    throw new InvalidDataException("地图效果缺少 technique："+file+" / "+name);
        }
        var textures = new HashSet<string>(new[] { "base.dds", "colormap.dds", "colormap_water.dds", "colormap_political.dds", "texturesheet.tga", "texturesheet2.tga", "map_overlay_tile.dds", "noise_test2.dds", "sea_normal.dds", "stripes.dds", "shore.tga", "shore_alpha.tga", "shore_alpha_outline.tga" },StringComparer.Ordinal);
        for (int border = 0; border <= resources.Map.BorderHeights.Count; border++) textures.Add(border == 0 ? "borders.tga" : $"borders{border+1}.tga");
        if (techniques.ContainsKey(CMapSurface.WaterBorderFile)) { textures.Add("water_borders.dds"); textures.Add("water_diag_borders.dds"); }
        if (resources.Map.RiversFile is not null) { textures.Add("river_body.tga"); textures.Add("river_movement.tga"); textures.Add("river_exit.dds"); }
        foreach (string texture in textures)
            RequireTexture("map/terrain/"+texture);
        foreach (var tree in resources.Map.TreeTypes) RequireTexture("map/"+tree.Texture);
        void RequireTexture(string path)
        {
            if (rendering.Textures.LoadFromGamePath(path) is null)
                throw new FileNotFoundException("缺少地图材质资源："+path);
        }
    }

    private Vector2I ViewportSize()
    {
        Vector2 size = GetViewport().GetVisibleRect().Size;
        return new Vector2I(Math.Max(1,(int)size.X),Math.Max(1,(int)size.Y));
    }

    private void Present(RenderSnapshot snapshot)
    {
        if (_surface == null || _resources == null || _worker == null || ReferenceEquals(snapshot,_presented)) return;
        var camera = snapshot.Camera;
        var previous = _presented;
        if (previous == null || previous.Size != snapshot.Size || previous.Camera.LookAtU != camera.LookAtU ||
            previous.Camera.LookAtV != camera.LookAtV || previous.Camera.Bend != camera.Bend ||
            previous.Camera.Distance != camera.Distance || previous.Camera.OrientationV != camera.OrientationV)
            _surface.SetDillenView(new DillenMapView(camera.LookAtU,camera.LookAtV,camera.Distance,camera.Bend,camera.WorldTransform(),snapshot.Size));
        var info = snapshot.State;
        bool styleChanged = false;
        if (previous == null || previous.Mode != snapshot.Mode)
        {
            string mode = snapshot.Mode;
            if (_probe) SetMeta("dillen_mode",mode);
            int index = Array.FindIndex(_resources.Modes, item => item.Id == mode);
            if (index >= 0 && _modes.Selected != index) _modes.Select(index);
            if (_resources.Profile.TryGetValue("graphical_mode", out string? graphical))
            {
                int style = mode == graphical ? 0 : 2;
                styleChanged = style != _surface.Style;
                _surface.Style = style;
            }
        }
        if (styleChanged || !ReferenceEquals(snapshot.Visibility,previous?.Visibility) || !ReferenceEquals(snapshot.Palette,_palette) || !ReferenceEquals(snapshot.Stripes,_stripes))
        {
            var palette = snapshot.Palette;
            var stripes = snapshot.Stripes.Length == 0 ? palette : snapshot.Stripes;
            using Image first = MapResources.LookupImage(palette), second = MapResources.LookupImage(stripes);
            var visibility = snapshot.Visibility;
            _surface.SetColours(first,second,index => visibility.Length == 0 || index <= 0 ||
                (index < visibility.Length && visibility[index] != 0) ? 1f : 0f);
            _palette = palette;
            _stripes = snapshot.Stripes;
        }
        ushort[] groups = snapshot.Groups;
        if (!ReferenceEquals(groups,_groups))
        {
            _surface.SetBorders((a,b) => a >= 0 && b >= 0 && a < groups.Length && b < groups.Length && groups[a] != 0 && groups[a] == groups[b]);
            _groups = groups;
        }
        if (_selection != info.SelectedDense)
        {
            _selection = info.SelectedDense;
            _surface.SelectDense(checked((int)_selection));
        }
        if (!ReferenceEquals(snapshot.Links,previous?.Links))
        {
            var links = new List<CHierarchyLine>(snapshot.Links.Length / 6);
            var coordinates = snapshot.Links;
            for (int offset = 0; offset + 5 < coordinates.Length; offset += 6)
            {
                int tint = (int)coordinates[offset+5];
                links.Add(new CHierarchyLine(new(coordinates[offset],coordinates[offset+1]),
                    new(coordinates[offset+2],coordinates[offset+3]),coordinates[offset+4],
                    new((tint >> 16 & 255)/255f,(tint >> 8 & 255)/255f,(tint & 255)/255f),false));
            }
            _surface.SetHierarchy(links);
            if (_probe) SetMeta("dillen_links",links.Count);
        }
        _surface.SetDillenPaths(snapshot.Paths);
        if (_selectionBox is not null && snapshot.Box != previous?.Box)
        {
            var box = snapshot.Box;
            _selectionBox.Visible = box.Size != Vector2I.Zero;
            if (_selectionBox.Visible)
                _selectionBox.Points = new Vector2[] { box.Position, new(box.End.X,box.Position.Y), box.End, new(box.Position.X,box.End.Y) };
        }
        _gui?.Present(snapshot);
        _presented = snapshot;
        if (_probe)
        {
            SetMeta("dillen_distance",camera.Distance);
            SetMeta("dillen_selection_count",(long)snapshot.SelectionCount);
            SetMeta("dillen_box",snapshot.Box);
            SetMeta("dillen_path_values",snapshot.Paths.Length);
            SetMeta("dillen_path_bands",_surface.DillenPathCount);
            SetMeta("dillen_path_pointers",_surface.DillenPointerCount);
            SetMeta("dillen_focus",new Vector2((float)camera.LookAtU,(float)camera.LookAtV));
            if (!ReferenceEquals(snapshot.Visibility,previous?.Visibility))
            {
                SetMeta("dillen_visible",Array.FindAll(snapshot.Visibility, cell => cell != 0).Length);
                SetMeta("dillen_cells",snapshot.Visibility.Length);
            }
        }
        if (_probe && previous?.State.Paused != info.Paused) SetMeta("dillen_paused", info.Paused != 0);
        if (_probe && previous?.State.Publication != info.Publication) SetMeta("dillen_publication", (long)info.Publication);
        if (_probe && _completed != snapshot.Completed)
        {
            _completed = snapshot.Completed;
            SetMeta("dillen_completed",_completed);
        }
        if (_gui?.Available != true && (previous?.State.Paused != info.Paused || previous?.State.Begun != info.Begun))
            _pause.Text = info.Begun == 0 ? "开始" : info.Paused != 0 ? "继续" : "暂停";
        if (snapshot.Click is { } click && click.Ticket != _lastPickTicket)
        {
            _lastPickTicket = click.Ticket;
            if (click.Begun == info.Begun && snapshot.Size == ViewportSize()) _ = SelectAt(click);
        }
        if (_worldBegun != (info.Begun != 0))
        {
            _worldBegun = info.Begun != 0;
            GD.Print($"DILLEN_MAP_WORLD begun={_worldBegun} paused={info.Paused != 0}");
        }
    }

    public override void _Process(double delta)
    {
        if (_closing) return;
        while (_messages.TryDequeue(out string? message)) GD.Print(message);
        if (_busy || _worker is null || _surface is null) return;
        try
        {
            _worker.Pulse(delta,ViewportSize());
            while (_worker.TryError(out var error)) Report(error!);
            if (_worker.Latest is { } snapshot) Present(snapshot);
            if (_presented?.Links.Length > 0)
            {
                _linkPhase = (_linkPhase + (float)delta * CHierarchyLines.PhaseASecond) % CHierarchyLines.PhaseEnd;
                _surface.SetHierarchyPhase(_linkPhase);
            }
            _pickElapsed += delta;
            Vector2 mouse = GetViewport().GetMousePosition();
            var pixel = new Vector2I((int)mouse.X,(int)mouse.Y);
            if (DisplayServer.GetName() != "headless" && _presented?.Dragging != true && _pickElapsed >= .075 && (pixel != _lastPointer || _lastPickViewRevision != _surface.DillenViewRevision)
                && _presented?.OverGui != true && GetViewport().GuiGetHoveredControl() is null)
            {
                _pickElapsed = 0; _lastPointer = pixel; _lastPickViewRevision = _surface.DillenViewRevision; _picker?.RequestPick(pixel);
            }
        }
        catch (Exception error) { Report(error); }
    }

    private void ChangeMode(int index)
    {
        if (_busy || _worker is null || _resources is null || index < 0 || index >= _resources.Modes.Length) return;
        _worker.Post(new SessionInput(SessionAction.Mode,Text:_resources.Modes[index].Id));
    }

    private void ToggleSimulation() => _worker?.Post(new SessionInput(SessionAction.Toggle));

    private void HoverCompleted(ushort dense,Vector2I pixel,ulong revision)
    {
        if (_surface?.DillenViewRevision != revision || _presented?.Dragging == true
            || (Vector2I)GetViewport().GetMousePosition() != pixel || _presented?.OverGui == true) return;
        _zoomAnchor = (pixel, revision, dense);
        if (_gui?.Available != true && _resources != null)
            _province.Text = dense == 0 || dense >= _resources.SourceIds.Length ? "" : "省份 " + _resources.SourceIds[dense].ToString(CultureInfo.InvariantCulture);
    }

    public override void _Input(InputEvent input)
    {
        if (_gui?.Available == true) RoutePointer(input);
    }

    public override void _UnhandledInput(InputEvent input)
    {
        if (_gui?.Available != true) RoutePointer(input);
    }

    public override void _Notification(int what)
    {
        if (what == NotificationApplicationFocusOut) _worker?.Post(new SessionInput(SessionAction.Cancel));
    }

    private void RoutePointer(InputEvent input)
    {
        if (_busy || _worker == null || _surface == null || input is not InputEventMouse mouse) return;
        var pixel = (Vector2I)mouse.Position;
        SessionInput command;
        if (mouse is InputEventMouseMotion motion)
        {
            command = new SessionInput(SessionAction.Pointer,pixel,motion.Relative,
                (motion.ButtonMask & MouseButtonMask.Left) != 0 ? 4u : 0u,
                Scan:(motion.ButtonMask & MouseButtonMask.Middle) != 0 ? 1u : 0u);
        }
        else if (mouse is InputEventMouseButton button)
        {
            uint modifiers = (button.ShiftPressed ? 0x100u : 0u) | (button.CtrlPressed ? 0x200u : 0u);
            switch (button.ButtonIndex)
            {
                case MouseButton.Middle:
                    command = new SessionInput(button.Pressed ? SessionAction.MiddleDown : SessionAction.MiddleUp,pixel);
                    break;
                case MouseButton.Left:
                    command = new SessionInput(SessionAction.Pointer,pixel,Flags:(button.Pressed ? 1u : 2u) | modifiers);
                    break;
                case MouseButton.Right:
                    command = new SessionInput(SessionAction.Pointer,pixel,Flags:(button.Pressed ? 8u : 16u) | modifiers);
                    break;
                case MouseButton.WheelUp:
                case MouseButton.WheelDown:
                    if (!button.Pressed) return;
                    uint anchor = _zoomAnchor is { } hit && hit.Pixel == pixel && hit.Revision == _surface.DillenViewRevision
                        ? hit.Dense : 0u;
                    command = new SessionInput(SessionAction.Pointer,pixel,
                        Wheel:button.ButtonIndex == MouseButton.WheelUp ? button.Factor : -button.Factor,Code:anchor);
                    break;
                default: return;
            }
        }
        else return;
        long sequence = _worker.Post(command);
        if (_probe) SetMeta("dillen_submitted",sequence);
        GetViewport().SetInputAsHandled();
    }

    private async Task SelectAt(MapClick click)
    {
        var worker = _worker;
        if (_picker is null || worker is null || _surface is null) return;
        try
        {
            if (_probe) SetMeta("dillen_picking",true);
            ulong view = _surface.DillenViewRevision;
            ushort dense = await _picker.PickAsync(click.Pixel);
            if (_closing || _worker != worker || _surface?.DillenViewRevision != view ||
                _presented?.State.Begun != click.Begun || _lastPickTicket != click.Ticket) return;
            _zoomAnchor = (click.Pixel,view,dense);
            long sequence = worker.Post(new SessionInput(SessionAction.Pick,click.Pixel,Code:dense,Ticket:click.Ticket));
            if (_probe) SetMeta("dillen_submitted",sequence);
        }
        catch (Exception error) { if (!_closing) Report(error); }
        finally { if (_probe && !_closing && _lastPickTicket == click.Ticket) SetMeta("dillen_picking",false); }
    }

    private void Report(Exception error)
    {
        _failed = true;
        if (_lastError != error.Message) GD.PushError(error.ToString());
        _lastError = error.Message;
        if (_status is not null && _gui?.Available != true) { _status.Show(); _status.Text = error.Message; }
    }
    public override void _ExitTree()
    {
        _closing = true;
        _worker?.Dispose();
        _worker = null;
        _presented = null;
    }
}
