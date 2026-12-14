using System;
using System.Runtime.InteropServices;

namespace Dillen.Map.Interop;

public sealed unsafe partial class NativeMap
{
    [StructLayout(LayoutKind.Sequential)]
    public struct GuiInfo
    {
        public uint StructSize, Available, TextureCount, WantsTextInput, QuitRequested, LogicalWidth, LogicalHeight, TextureRevision;
        public ulong FrameRevision;
        public int TextX, TextY, TextWidth, TextHeight;
    }
    [StructLayout(LayoutKind.Sequential)]
    public struct GuiBatch
    {
        public uint TextureId, FirstVertex, VertexCount, Flags;
        public int ClipX, ClipY, ClipWidth, ClipHeight;
        public fixed float Additive[4];
        public fixed float GrayscaleWeights[3];
        public uint Sampler;
        public Godot.Color AdditiveColour()
        {
            fixed (float* a = Additive) return new Godot.Color(a[0],a[1],a[2],a[3]);
        }
        public Godot.Vector3 GrayWeights()
        {
            fixed (float* a = GrayscaleWeights) return new Godot.Vector3(a[0],a[1],a[2]);
        }
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct GuiFrameView
    {
        public uint StructSize, Width, Height, Available;
        public IntPtr Vertices, Batches;
        public ulong VertexCount;
        public uint BatchCount, TextureCount;
        public ulong Revision;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct GuiTextureView
    {
        public uint StructSize, TextureId, Width, Height;
        public IntPtr Rgba;
        public ulong ByteCount, Revision;
        public uint LinearFilter, Reserved;
    }
    public sealed record GuiDraw(GuiBatch Batch, float[] Vertices);
    public sealed record GuiFrame(GuiDraw[] Batches, uint TextureCount, ulong Revision);
    public sealed record GuiTexture(uint Id,uint Width,uint Height,byte[] Rgba,ulong Revision,bool LinearFilter);

    public void OpenGui() => Check(dillen_gui_open(_handle));
    public void CloseGui() => Check(dillen_gui_close(_handle));
    public void UpdateGui(double elapsedSeconds) => Check(dillen_gui_update(_handle,elapsedSeconds));
    public string GuiStatus => Marshal.PtrToStringUTF8(dillen_gui_status(_handle)) ?? "";
    public GuiInfo GetGuiInfo()
    {
        GuiInfo info = new() { StructSize = (uint)sizeof(GuiInfo) };
        Check(dillen_gui_get_info(_handle,ref info));
        return info;
    }
    public GuiFrame DrawGui(uint width,uint height,GuiFrame? previous)
    {
        GuiFrameView view = new() { StructSize = (uint)sizeof(GuiFrameView) };
        Check(dillen_gui_draw(_handle,width,height,ref view));
        if (previous?.Revision == view.Revision && previous.TextureCount == view.TextureCount) return previous;
        if (view.Available == 0) return new GuiFrame(Array.Empty<GuiDraw>(),0,view.Revision);
        if (view.VertexCount > int.MaxValue/9 || view.BatchCount > int.MaxValue)
            throw new InvalidOperationException("GUI geometry exceeds the managed buffer limit.");
        var vertices = new ReadOnlySpan<float>((void*)view.Vertices,checked((int)view.VertexCount*9));
        var batches = new ReadOnlySpan<GuiBatch>((void*)view.Batches,checked((int)view.BatchCount));
        var draws = new GuiDraw[batches.Length];
        for (int index = 0; index < batches.Length; ++index)
        {
            GuiBatch batch = batches[index];
            if (batch.VertexCount % 3 != 0 || (ulong)batch.FirstVertex + batch.VertexCount > view.VertexCount)
                throw new InvalidOperationException("Invalid native GUI triangle range.");
            var data = vertices.Slice((int)batch.FirstVertex * 9,(int)batch.VertexCount * 9);
            batch.FirstVertex = 0;
            GuiDraw? prior = previous != null && index < previous.Batches.Length ? previous.Batches[index] : null;
            if (prior != null && data.SequenceEqual(prior.Vertices))
            {
                var style = prior.Batch;
                bool same = new ReadOnlySpan<byte>(&style,sizeof(GuiBatch)).SequenceEqual(new ReadOnlySpan<byte>(&batch,sizeof(GuiBatch)));
                draws[index] = same ? prior : new GuiDraw(batch,prior.Vertices);
            }
            else draws[index] = new GuiDraw(batch,data.ToArray());
        }
        return new GuiFrame(draws,view.TextureCount,view.Revision);
    }
    public GuiTexture? ReadGuiTexture(uint id,ulong knownRevision = ulong.MaxValue)
    {
        GuiTextureView view = new() { StructSize = (uint)sizeof(GuiTextureView) };
        Check(dillen_gui_get_texture(_handle,id,ref view));
        if (knownRevision == view.Revision) return null;
        if (view.ByteCount != (ulong)view.Width*view.Height*4 || view.ByteCount > int.MaxValue || view.Rgba == IntPtr.Zero)
            throw new InvalidOperationException("Invalid GUI RGBA texture.");
        return new GuiTexture(view.TextureId,view.Width,view.Height,new ReadOnlySpan<byte>((void*)view.Rgba,(int)view.ByteCount).ToArray(),view.Revision,view.LinearFilter != 0);
    }
    public bool GuiPointer(int x,int y,uint flags,double wheel = 0)
    { Check(dillen_gui_pointer(_handle,x,y,flags,wheel,out uint used)); return used != 0; }
    public bool GuiKey(uint key,uint flags,uint scancode = 0)
    { Check(dillen_gui_key_input(_handle,key,flags,scancode,out uint used)); return used != 0; }
    public bool GuiText(string text)
    { Check(dillen_gui_text_input(_handle,text,out uint used)); return used != 0; }
    public bool GuiEditing(string text,uint start,uint length)
    { Check(dillen_gui_text_editing(_handle,text,start,length,out uint used)); return used != 0; }
    public bool GuiSecondaryPick(uint dense, uint modifiers)
    { Check(dillen_gui_secondary_pick_modified(_handle,dense,modifiers,out uint used)); return used != 0; }
    public bool GuiPick(uint dense,int x,int y)
    { Check(dillen_gui_map_pick(_handle,dense,x,y,out uint used)); return used != 0; }
    public void GuiAction(string action) => Check(dillen_gui_action(_handle,action));

    [DllImport(Library,CallingConvention=CallingConvention.Cdecl)] private static extern int dillen_gui_open(IntPtr handle);
    [DllImport(Library,CallingConvention=CallingConvention.Cdecl)] private static extern int dillen_gui_close(IntPtr handle);
    [DllImport(Library,CallingConvention=CallingConvention.Cdecl)] private static extern int dillen_gui_update(IntPtr handle,double elapsedSeconds);
    [DllImport(Library,CallingConvention=CallingConvention.Cdecl)] private static extern IntPtr dillen_gui_status(IntPtr handle);
    [DllImport(Library,CallingConvention=CallingConvention.Cdecl)] private static extern int dillen_gui_get_info(IntPtr handle,ref GuiInfo output);
    [DllImport(Library,CallingConvention=CallingConvention.Cdecl)] private static extern int dillen_gui_draw(IntPtr handle,uint width,uint height,ref GuiFrameView output);
    [DllImport(Library,CallingConvention=CallingConvention.Cdecl)] private static extern int dillen_gui_get_texture(IntPtr handle,uint id,ref GuiTextureView output);
    [DllImport(Library,CallingConvention=CallingConvention.Cdecl)] private static extern int dillen_gui_pointer(IntPtr handle,int x,int y,uint flags,double wheel,out uint consumed);
    [DllImport(Library,CallingConvention=CallingConvention.Cdecl)] private static extern int dillen_gui_key_input(IntPtr handle,uint key,uint flags,uint scancode,out uint consumed);
    [DllImport(Library,CallingConvention=CallingConvention.Cdecl)] private static extern int dillen_gui_text_input(IntPtr handle,[MarshalAs(UnmanagedType.LPUTF8Str)]string text,out uint consumed);
    [DllImport(Library,CallingConvention=CallingConvention.Cdecl)] private static extern int dillen_gui_text_editing(IntPtr handle,[MarshalAs(UnmanagedType.LPUTF8Str)]string text,uint start,uint length,out uint consumed);
    [DllImport(Library,CallingConvention=CallingConvention.Cdecl)] private static extern int dillen_gui_secondary_pick_modified(IntPtr handle,uint dense,uint modifiers,out uint consumed);
    [DllImport(Library,CallingConvention=CallingConvention.Cdecl)] private static extern int dillen_gui_map_pick(IntPtr handle,uint dense,int x,int y,out uint consumed);
    [DllImport(Library,CallingConvention=CallingConvention.Cdecl)] private static extern int dillen_gui_action(IntPtr handle,[MarshalAs(UnmanagedType.LPUTF8Str)]string action);
}
