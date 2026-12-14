using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using Dillen.Map.Interop;
using Vector2 = Godot.Vector2;
using Vector2I = Godot.Vector2I;

namespace Dillen.Map.Host;

internal enum SessionAction { Pointer, MiddleDown, MiddleUp, Key, Editing, Pick, Mode, Step, Toggle, Cancel }

internal readonly record struct SessionInput(SessionAction Action, Vector2I Pixel = default, Vector2 Motion = default,
    uint Flags = 0, double Wheel = 0, uint Code = 0, uint Scan = 0, string? Text = null, long Ticket = 0);

internal sealed record MapClick(long Ticket, Vector2I Pixel, ulong SelectionRevision, uint Begun, bool Secondary, uint Modifiers);

internal sealed record RenderSnapshot(NativeMap.Info State, NativeMap.Camera Camera, Vector2I Size,
    string Mode, byte[] Palette, byte[] Stripes, byte[] Visibility, ushort[] Groups, NativeMap.GuiInfo Gui,
    NativeMap.GuiFrame? Frame, NativeMap.GuiTexture[] Uploads, bool OverGui, bool Dragging, MapClick? Click,
    long Completed, ulong LinkRevision, float[] Links, ulong PathRevision, float[] Paths, uint SelectionCount, Godot.Rect2I Box);

internal sealed class MapSessionWorker : IDisposable
{
    private readonly NativeMap _native;
    private readonly System.Threading.Thread _thread;
    private readonly object _gate = new();
    private readonly ConcurrentQueue<string> _messages;
    private readonly ConcurrentQueue<Exception> _errors = new();
    private readonly TaskCompletionSource<bool> _ready = new(TaskCreationOptions.RunContinuationsAsynchronously);
    private List<SessionInput> _pending = new();
    private bool _pulse = true, _stopping;
    private double _elapsed;
    private Vector2I _size;
    private long _submitted;
    private RenderSnapshot? _latest;
    private bool _overGui, _dragging, _selecting, _secondary;
    private uint _pressModifiers;
    private Vector2I _pressPixel;
    private long _ticket;
    private MapClick? _click;
    private (ulong Palette, ulong Groups, ulong Mode) _versions;
    private readonly Dictionary<uint, ulong> _textureVersions = new();
    private readonly Dictionary<uint, NativeMap.GuiTexture> _unconfirmed = new();
    private uint _acknowledged;
    private bool _gui;

    internal MapSessionWorker(NativeMap session, Vector2I size, ConcurrentQueue<string> messages)
    {
        _native = session;
        _size = size;
        _messages = messages;
        _thread = new System.Threading.Thread(Run,16 * 1024 * 1024) { IsBackground = true, Name = "Dillen session" };
        _thread.Start();
    }

    internal Task Ready => _ready.Task;
    internal RenderSnapshot? Latest => Volatile.Read(ref _latest);
    internal bool TryError(out Exception? error) => _errors.TryDequeue(out error);
    internal void Acknowledge(uint revision) => Volatile.Write(ref _acknowledged, revision);

    internal long Post(SessionInput command)
    {
        lock (_gate)
        {
            if (_stopping) return _submitted;
            if (IsHover(command) && _pending.Count != 0 && IsHover(_pending[^1])) _pending[^1] = command;
            else _pending.Add(command);
            ++_submitted;
            Monitor.Pulse(_gate);
            return _submitted;
        }
    }

    private static bool IsHover(SessionInput command) => command.Action == SessionAction.Pointer &&
        command.Flags == 0 && command.Wheel == 0 && command.Scan == 0;

    internal void Pulse(double elapsed, Vector2I size)
    {
        lock (_gate)
        {
            _elapsed += elapsed;
            _size = size;
            _pulse = true;
            Monitor.Pulse(_gate);
        }
    }

    private void Run()
    {
        var commands = new List<SessionInput>();
        try
        {
            _gui = _native.GetGuiInfo().Available != 0;
            while (true)
            {
                double elapsed;
                Vector2I size;
                long completed;
                lock (_gate)
                {
                    while (!_stopping && !_pulse && _pending.Count == 0) Monitor.Wait(_gate);
                    if (_stopping) return;
                    (commands,_pending) = (_pending,commands);
                    completed = _submitted;
                    elapsed = _elapsed;
                    size = _size;
                    _pulse = false;
                    _elapsed = 0;
                }
                foreach (var command in commands)
                {
                    try { Dispatch(command); }
                    catch (Exception error) { PauseOnFailure(error); }
                }
                commands.Clear();
                if (_gui && elapsed > 0)
                {
                    try { _native.UpdateGui(elapsed); }
                    catch (Exception error) { PauseOnFailure(error); }
                }
                var snapshot = Capture(size,completed);
                Volatile.Write(ref _latest,snapshot);
                _ready.TrySetResult(true);
            }
        }
        catch (Exception error)
        {
            if (!_ready.TrySetException(error)) _errors.Enqueue(error);
        }
        finally
        {
            lock (_gate) _stopping = true;
            _native.Dispose();
            _ready.TrySetCanceled();
        }
    }

    private void PauseOnFailure(Exception error)
    {
        _errors.Enqueue(error);
        _native.SetPaused(true);
    }

    private void Dispatch(SessionInput input)
    {
        switch (input.Action)
        {
            case SessionAction.Cancel:
                _native.CancelGesture();
                _dragging = _selecting = false;
                _click = null;
                break;
            case SessionAction.MiddleDown:
                _native.CancelGesture();
                _overGui = _gui && _native.GuiPointer(input.Pixel.X,input.Pixel.Y,0);
                _dragging = !_overGui;
                _selecting = false;
                _click = null;
                break;
            case SessionAction.MiddleUp:
                _dragging = false;
                break;
            case SessionAction.Pointer:
                Pointer(input);
                break;
            case SessionAction.Key:
                _native.CancelGesture();
                _click = null;
                _selecting = false;
                bool used = _native.GuiKey(input.Code,input.Flags,input.Scan);
                if (input.Text != null && (!used || (input.Code == 10 && _native.GetGuiInfo().WantsTextInput != 0)))
                    _native.GuiText(input.Text);
                break;
            case SessionAction.Editing:
                _native.GuiEditing(input.Text!,input.Code,input.Scan);
                break;
            case SessionAction.Pick:
                if (_click is not { } pending || pending.Ticket != input.Ticket) break;
                _click = null;
                if (pending.Begun != _native.GetInfo().Begun || pending.SelectionRevision != _native.OverlayDetails().Revision) break;
                bool accepted = !_gui || (pending.Secondary ? _native.GuiSecondaryPick(input.Code,pending.Modifiers) : _native.GuiPick(input.Code,input.Pixel.X,input.Pixel.Y));
                var result = _native.ResolvePick(input.Code,!_gui);
                _messages.Enqueue($"DILLEN_MAP_PICK dense={result.DenseIndex} source={result.SourceId} entity={result.EntityId} accepted={accepted}");
                break;
            case SessionAction.Mode:
                _native.Refresh(input.Text!);
                break;
            case SessionAction.Step:
                if (_native.GetInfo().Begun == 0) _native.Begin();
                _native.SetPaused(false);
                try { _native.Advance(1); } finally { _native.SetPaused(true); }
                break;
            case SessionAction.Toggle:
                var state = _native.GetInfo();
                if (state.Begun == 0) _native.Begin();
                _native.SetPaused(state.Begun != 0 && state.Paused == 0);
                break;
        }
    }

    private void Pointer(SessionInput input)
    {
        if (_dragging && input.Scan != 0)
        {
            _native.Drag(input.Motion.X,input.Motion.Y);
            return;
        }
        if (_selecting && _secondary && (input.Pixel - _pressPixel).LengthSquared() >= 16) _selecting = false;
        _overGui = _gui && _native.GuiPointer(input.Pixel.X,input.Pixel.Y,input.Flags,input.Wheel);
        uint flags = input.Flags & 31u;
        if (flags is 2 or 16)
        {
            if (_selecting && !_overGui && _secondary == (flags == 16))
                _click = new MapClick(++_ticket,input.Pixel,_native.OverlayDetails().Revision,_native.GetInfo().Begun,_secondary,_pressModifiers);
            _selecting = false;
        }
        else if (flags is 1 or 8)
        {
            _secondary = flags == 8;
            _pressModifiers = input.Flags & 0x300u;
            _selecting = !_dragging && !_overGui && (!_secondary || _gui);
            _pressPixel = input.Pixel;
            _click = null;
        }
        else if (!_overGui && input.Wheel != 0)
        {
            _click = null;
            _native.Zoom(input.Wheel,input.Code);
        }
    }

    private RenderSnapshot Capture(Vector2I size, long completed)
    {
        var prior = _latest;
        var camera = _native.GetCamera((uint)size.X,(uint)size.Y);
        var frame = _gui ? _native.DrawGui((uint)size.X,(uint)size.Y,prior?.Frame) : null;
        var gui = _gui ? _native.GetGuiInfo() : default;
        var state = _native.GetInfo();
        var versions = _native.LayerVersions();
        string mode;
        if (prior == null || versions.Mode != _versions.Mode)
        {
            using var metadata = _native.Metadata();
            mode = metadata.RootElement.GetProperty("current_mode").GetString()!;
        }
        else mode = prior.Mode;
        bool colours = prior == null || versions.Palette != _versions.Palette;
        var palette = colours ? _native.ReadBuffer<byte>(4) : prior!.Palette;
        var stripes = colours ? _native.ReadBuffer<byte>(5) : prior!.Stripes;
        var visibility = colours ? _native.ReadBuffer<byte>(7) : prior!.Visibility;
        var groups = prior == null || versions.Groups != _versions.Groups ? _native.ReadBuffer<ushort>(6) : prior.Groups;
        var uploads = CaptureTextures(gui,prior);
        var linkRevision = _native.OverlayState().Links;
        var links = prior == null || linkRevision != prior.LinkRevision ? _native.ReadBuffer<float>(8) : prior.Links;
        var details = _native.OverlayDetails();
        var paths = prior == null || details.Paths != prior.PathRevision ? _native.ReadBuffer<float>(9) : prior.Paths;
        _versions = versions;
        return new RenderSnapshot(state,camera,size,mode,palette,stripes,visibility,groups,gui,frame,uploads,_overGui,_dragging,_click,
            completed,linkRevision,links,details.Paths,paths,details.Count,details.Box);
    }

    private NativeMap.GuiTexture[] CaptureTextures(NativeMap.GuiInfo gui, RenderSnapshot? prior)
    {
        if (prior != null && Volatile.Read(ref _acknowledged) == prior.Gui.TextureRevision)
            _unconfirmed.Clear();
        if (prior != null && gui.TextureRevision == prior.Gui.TextureRevision && gui.TextureCount == prior.Gui.TextureCount)
            return _unconfirmed.Count == 0 ? Array.Empty<NativeMap.GuiTexture>() : prior.Uploads;
        for (uint id = 1; id <= gui.TextureCount; ++id)
        {
            var data = _native.ReadGuiTexture(id,_textureVersions.GetValueOrDefault(id,ulong.MaxValue));
            if (data == null) continue;
            _unconfirmed[id] = data;
            _textureVersions[id] = data.Revision;
        }
        var changes = new NativeMap.GuiTexture[_unconfirmed.Count];
        _unconfirmed.Values.CopyTo(changes,0);
        return changes;
    }

    public void Dispose()
    {
        lock (_gate)
        {
            _stopping = true;
            Monitor.Pulse(_gate);
        }
        _thread.Join();
    }
}
