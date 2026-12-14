using System;
using System.Collections.Generic;
using Dillen.Map.Interop;
using Godot;

namespace Dillen.Map.Host;

/// <summary>Godot canvas backend for Dillen's existing GUI interpreter and ordered vertex batches.</summary>
public partial class GuiCanvas : Control
{
    private MapSessionWorker? _worker;
    private NativeMap.GuiFrame? _lastFrame;
    private Vector2I _lastSize;
    private readonly List<GuiCanvasBatch> _batches = new();
    private readonly Dictionary<uint,(ImageTexture Texture,ulong Revision,bool Linear)> _textures = new();
    private readonly Dictionary<(bool Linear,bool Repeat),Shader> _shaders = new();
    private bool _ime;
    private uint _textureRevision;
    public event Action<Exception>? Failed;
    public bool Available { get; private set; }
    internal void Setup(MapSessionWorker worker,bool available)
    {
        _worker = worker;
        MouseFilter = MouseFilterEnum.Ignore;
        SetAnchorsAndOffsetsPreset(LayoutPreset.FullRect);
        Available = available;
        SetProcessInput(Available);
    }
    internal void Present(RenderSnapshot snapshot)
    {
        if (!Available || snapshot.Frame is not { } frame || _worker is null) return;
        try
        {
            var info = snapshot.Gui;
            if (info.QuitRequested != 0) GetTree().Quit();
            bool ime = info.WantsTextInput != 0;
            if ((_ime != ime || ime) && DisplayServer.GetName() != "headless")
            {
                int window = GetWindow().GetWindowId();
                if (_ime != ime) { _ime = ime; DisplayServer.WindowSetImeActive(ime,window); }
                if (ime) DisplayServer.WindowSetImePosition(new Vector2I(info.TextX,info.TextY+info.TextHeight),window);
            }
            if (_lastFrame == frame && _lastSize == snapshot.Size && info.TextureRevision == _textureRevision) return;
            Vector2 size = snapshot.Size;
            if (info.TextureRevision != _textureRevision || _textures.Count != frame.TextureCount)
            {
                foreach (var data in snapshot.Uploads)
                {
                    uint id = data.Id;
                    if (_textures.TryGetValue(id,out var prior) && prior.Revision == data.Revision) continue;
                    using Image image = Image.CreateFromData((int)data.Width,(int)data.Height,false,Image.Format.Rgba8,data.Rgba);
                    ImageTexture texture;
                    if (prior.Texture is not null && prior.Texture.GetWidth() == data.Width && prior.Texture.GetHeight() == data.Height)
                    { texture = prior.Texture; texture.Update(image); }
                    else { prior.Texture?.Dispose(); texture = ImageTexture.CreateFromImage(image); }
                    _textures[id] = (texture,data.Revision,data.LinearFilter);
                }
                _textureRevision = info.TextureRevision;
                _worker.Acknowledge(_textureRevision);
            }
            while (_batches.Count < frame.Batches.Length)
            {
                var batch = new GuiCanvasBatch { MouseFilter = MouseFilterEnum.Ignore };
                AddChild(batch); _batches.Add(batch);
            }
            for (int i = 0; i < _batches.Count; i++)
            {
                GuiCanvasBatch canvas = _batches[i];
                if (i >= frame.Batches.Length) { canvas.Hide(); continue; }
                var draw = frame.Batches[i];
                var batch = draw.Batch;
                var texture = batch.TextureId == 0 ? default : _textures[batch.TextureId];
                bool linear = batch.Sampler == 2 || (batch.Sampler == 0 && texture.Linear);
                bool repeat = batch.Sampler != 0;
                canvas.SetBatch(draw,texture.Texture,ShaderFor(linear,repeat),size);
                if (!canvas.Visible) canvas.Show();
            }
            _lastFrame = frame;
            _lastSize = snapshot.Size;
        }
        catch (Exception error) { Failed?.Invoke(error); }
    }
    private Shader ShaderFor(bool linear,bool repeat)
    {
        if (_shaders.TryGetValue((linear,repeat),out Shader? shader)) return shader;
        string filter = linear ? "filter_linear" : "filter_nearest";
        string wrap = repeat ? "repeat_enable" : "repeat_disable";
        shader = new Shader { Code = "shader_type canvas_item;\nrender_mode unshaded, blend_mix;\n"+
            $"uniform sampler2D gui_texture : {filter}, {wrap};\n"+
            "uniform bool textured = false;\nuniform bool grayscale = false;\nuniform vec4 additive;\nuniform vec3 grayscale_weights;\n"+
            "void fragment() { vec4 sampled = textured ? texture(gui_texture,UV) : vec4(1.0); if (grayscale) { float value=dot(sampled.rgb,grayscale_weights); sampled.rgb=vec3(value); } COLOR=(sampled+additive)*COLOR; }" };
        _shaders[(linear,repeat)] = shader;
        return shader;
    }
    public override void _Input(InputEvent input)
    {
        if (_worker is null || !Available) return;
        try
        {
            if (input is InputEventKey key && key.Pressed)
            {
                uint flags = (key.ShiftPressed?1u:0)|(key.CtrlPressed?2u:0)|(key.AltPressed?4u:0)|(key.Echo?8u:0);
                uint semantic = key.Keycode switch { Key.Left=>1,Key.Right=>2,Key.Home=>3,Key.End=>4,Key.Backspace=>5,
                    Key.Delete=>6,Key.Tab=>7,Key.Enter or Key.KpEnter=>8,Key.Escape=>9,Key.Space=>10,
                    Key.A when key.CtrlPressed || key.MetaPressed=>12,_=>0 };
                string? text = key.Unicode >= 32 && !key.CtrlPressed && !key.AltPressed && !key.MetaPressed
                    ? char.ConvertFromUtf32((int)key.Unicode) : null;
                _worker.Post(new SessionInput(SessionAction.Key,Flags:flags,Code:semantic,Scan:Scancode(key.PhysicalKeycode),Text:text));
                GetViewport().SetInputAsHandled();
            }
        }
        catch (Exception error) { Failed?.Invoke(error); GetViewport().SetInputAsHandled(); }
    }
    public override void _Notification(int what)
    {
        if (what != NotificationOsImeUpdate) return;
        if (_worker is null || !_ime) return;
        try
        {
            Vector2I selection = DisplayServer.ImeGetSelection();
            _worker.Post(new SessionInput(SessionAction.Editing,Code:(uint)Math.Max(0,selection.X),
                Scan:(uint)Math.Max(0,selection.Y),Text:DisplayServer.ImeGetText()));
        }
        catch (Exception error) { Failed?.Invoke(error); }
    }
    private static uint Scancode(Key key)
    {
        if (key >= Key.A && key <= Key.Z) return 4u+(uint)(key-Key.A);
        if (key >= Key.Key1 && key <= Key.Key9) return 30u+(uint)(key-Key.Key1);
        if (key >= Key.F1 && key <= Key.F12) return 58u+(uint)(key-Key.F1);
        return key switch { Key.Key0=>39,Key.Enter=>40,Key.Escape=>41,Key.Backspace=>42,Key.Tab=>43,Key.Space=>44,
            Key.Minus=>45,Key.Equal=>46,Key.Bracketleft=>47,Key.Bracketright=>48,Key.Backslash=>49,
            Key.Semicolon=>51,Key.Apostrophe=>52,Key.Quoteleft=>53,Key.Comma=>54,Key.Period=>55,Key.Slash=>56,
            Key.Insert=>73,Key.Home=>74,Key.Pageup=>75,Key.Delete=>76,Key.End=>77,Key.Pagedown=>78,
            Key.Right=>79,Key.Left=>80,Key.Down=>81,Key.Up=>82,_=>0 };
    }
    public override void _ExitTree()
    {
        if (_ime && DisplayServer.GetName() != "headless") DisplayServer.WindowSetImeActive(false,GetWindow().GetWindowId());
        foreach (var texture in _textures.Values) texture.Texture.Dispose();
        foreach (Shader shader in _shaders.Values) shader.Dispose();
        _textures.Clear(); _shaders.Clear(); _worker = null;
    }
}

public partial class GuiCanvasBatch : Control
{
    private Vector2[] _positions = Array.Empty<Vector2>(), _uv = Array.Empty<Vector2>();
    private Color[] _colours = Array.Empty<Color>();
    private int[] _indices = Array.Empty<int>();
    private ShaderMaterial? _material;
    private NativeMap.GuiDraw? _draw;
    private Texture2D? _texture;
    private Vector2 _viewport;
    public void SetBatch(NativeMap.GuiDraw draw,Texture2D? texture,Shader shader,Vector2 viewport)
    {
        if (ReferenceEquals(_draw,draw) && ReferenceEquals(texture,_texture) && _viewport == viewport && _material?.Shader == shader) return;
        _draw = draw;
        _texture = texture;
        _viewport = viewport;
        var batch = draw.Batch;
        var vertices = draw.Vertices;
        bool clipped = (batch.Flags&1)!=0;
        Vector2 offset = clipped?new Vector2(batch.ClipX,batch.ClipY):Vector2.Zero;
        Position = offset;
        Size = clipped?new Vector2(Math.Max(0,batch.ClipWidth),Math.Max(0,batch.ClipHeight)):viewport;
        ClipContents = clipped;
        int count = checked((int)batch.VertexCount);
        if (_positions.Length != count)
        {
            _positions = new Vector2[count]; _uv = new Vector2[count]; _colours = new Color[count]; _indices = new int[count];
            for (int i=0;i<count;i++) _indices[i]=i;
        }
        for (int i=0;i<count;i++)
        {
            int at=checked(((int)batch.FirstVertex+i)*9);
            _positions[i]=new Vector2(vertices[at],vertices[at+1])-offset;
            _uv[i]=new Vector2(vertices[at+2],vertices[at+3]);
            _colours[i]=new Color(vertices[at+4],vertices[at+5],vertices[at+6],vertices[at+7]);
        }
        _material ??= new ShaderMaterial(); _material.Shader=shader;
        _material.SetShaderParameter("gui_texture",texture is null ? default(Variant) : texture);
        _material.SetShaderParameter("textured",batch.TextureId!=0);
        _material.SetShaderParameter("grayscale",(batch.Flags&2)!=0);
        _material.SetShaderParameter("additive",batch.AdditiveColour());
        _material.SetShaderParameter("grayscale_weights",batch.GrayWeights());
        Material=_material; QueueRedraw();
    }
    public override void _Draw()
    {
        if (_indices.Length==0 || (ClipContents && (Size.X<=0 || Size.Y<=0))) return;
        RenderingServer.CanvasItemAddTriangleArray(GetCanvasItem(),_indices,_positions,_colours,_uv);
    }
    public override void _ExitTree() { _material?.Dispose(); _material=null; }
}
