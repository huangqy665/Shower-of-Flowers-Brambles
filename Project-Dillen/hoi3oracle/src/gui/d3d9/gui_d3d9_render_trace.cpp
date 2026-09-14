#include "gui_d3d9_render_trace.h"

#include <windows.h>

#include <array>
#include <atomic>
#include <cstring>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "gui_diagnostics.h"

namespace
{

constexpr std::size_t MaximumDrawCount = 4096;
constexpr std::size_t TextureStageCount = 8;
constexpr std::size_t MaximumShaderByteCount = 1024 * 1024;
constexpr std::size_t MaximumMapGeometryCapturesPerPass = 2;
constexpr std::size_t MaximumRiverGeometryCaptures = 8;
constexpr std::size_t MaximumBorderGeometryCaptures = 1;
constexpr uint64_t BorderPixelShaderHash = 0xC01783C81AE7C692ull;

constexpr uint64_t TerrainGraphicalVertexShaderHash = 0x5E2C2F8766C705CDull;
constexpr uint64_t TerrainGraphicalPixelShaderHash = 0xA03819D13DEC625Aull;
constexpr uint64_t TerrainGeneralVertexShaderHash = 0x8E49CE2B1F515AFDull;
constexpr uint64_t TerrainGeneralPixelShaderHash = 0x8D7FE812DC8FA2AAull;
constexpr uint64_t TerrainBeachGraphicalVertexShaderHash =
    0x86ACA54FB6E580F4ull;
constexpr uint64_t TerrainBeachGraphicalPixelShaderHash =
    0xE8BE21E664FA80D2ull;
constexpr uint64_t TerrainBeachGeneralVertexShaderHash =
    0xF9F296050F09E9A5ull;
constexpr uint64_t TerrainBeachGeneralPixelShaderHash =
    0x09D699D828705D2Cull;
constexpr uint64_t RiverVertexShaderHash = 0xA647859A4D6B2FA5ull;
constexpr uint64_t RiverPixelShaderHash = 0x54D38122495EC49Full;
constexpr uint64_t TerrainBorderVertexShaderHash = 0x285019FD7F9EF3C7ull;
constexpr uint64_t TerrainBorderPixelShaderHash = 0xC01783C81AE7C692ull;
constexpr uint64_t WaterVertexShaderHash = 0xBDDE422BA8D1656Bull;
constexpr uint64_t WaterPixelShaderHash = 0x99B86BE98DC891E4ull;
constexpr uint64_t BeachVertexShaderHash = 0x7725A22D5D62B65Cull;
constexpr uint64_t BeachPixelShaderHash = 0x64C462C5ECFBFB67ull;
constexpr uint64_t WaterBorderVertexShaderHash = 0xC7803419F48EE4FCull;
constexpr uint64_t WaterBorderPixelShaderHash = 0x30E6AA3B4746E441ull;

enum class MapPass : std::size_t
{
    Unknown,
    Terrain,
    TerrainBeach,
    River,
    TerrainBorder,
    Water,
    Beach,
    WaterBorder,
    Count
};

constexpr std::size_t MapPassCount = static_cast<std::size_t>(MapPass::Count);

enum class CapturePhase
{
    Idle,
    Armed,
    Capturing
};

struct TextureDescription
{
    uintptr_t object = 0;
    D3DRESOURCETYPE type = D3DRTYPE_FORCE_DWORD;
    unsigned int width = 0;
    unsigned int height = 0;
    unsigned int depth = 0;
    unsigned int levels = 0;
    D3DFORMAT format = D3DFMT_UNKNOWN;
    DWORD usage = 0;
    D3DPOOL pool = D3DPOOL_DEFAULT;
};

struct TextureBinding
{
    TextureDescription description;
    DWORD minFilter = D3DTEXF_NONE;
    DWORD magFilter = D3DTEXF_NONE;
    DWORD mipFilter = D3DTEXF_NONE;
    DWORD addressU = D3DTADDRESS_WRAP;
    DWORD addressV = D3DTADDRESS_WRAP;
    DWORD maxAnisotropy = 1;
};

struct ShaderDescription
{
    uintptr_t object = 0;
    uint64_t hash = 0;
    std::vector<uint8_t> bytecode;
};

struct DrawSnapshot
{
    GuiD3D9DrawArguments arguments;
    MapPass mapPass = MapPass::Unknown;
    DWORD threadId = 0;
    D3DVIEWPORT9 viewport{};
    RECT scissor{};
    DWORD scissorEnabled = FALSE;
    uintptr_t renderTarget = 0;
    unsigned int renderTargetWidth = 0;
    unsigned int renderTargetHeight = 0;
    D3DFORMAT renderTargetFormat = D3DFMT_UNKNOWN;
    DWORD zEnable = FALSE;
    DWORD zWriteEnable = FALSE;
    DWORD alphaBlendEnable = FALSE;
    DWORD sourceBlend = D3DBLEND_ONE;
    DWORD destinationBlend = D3DBLEND_ZERO;
    DWORD cullMode = D3DCULL_CCW;
    DWORD fillMode = D3DFILL_SOLID;
    uintptr_t vertexShader = 0;
    uint64_t vertexShaderHash = 0;
    uintptr_t pixelShader = 0;
    uint64_t pixelShaderHash = 0;
    DWORD fvf = 0;
    uintptr_t vertexDeclaration = 0;
    uint64_t vertexDeclarationHash = 0;
    std::vector<D3DVERTEXELEMENT9> vertexDeclarationElements;
    uintptr_t streamZero = 0;
    unsigned int streamZeroOffset = 0;
    unsigned int streamZeroStride = 0;
    unsigned int vertexBufferBytes = 0;
    bool mapGeometryCapture = false;
    HRESULT mapVertexLockResult = E_NOTIMPL;
    unsigned int mapVertexFirst = 0;
    unsigned int mapVertexCount = 0;
    std::vector<uint8_t> mapVertexData;
    HRESULT mapIndexLockResult = E_NOTIMPL;
    unsigned int mapIndexFirst = 0;
    unsigned int mapIndexCount = 0;
    std::vector<uint8_t> mapIndexData;
    std::vector<float> mapVertexConstants;
    std::vector<float> mapPixelConstants;
    HRESULT riverVertexLockResult = E_NOTIMPL;
    unsigned int riverVertexFirst = 0;
    unsigned int riverVertexCount = 0;
    std::vector<uint8_t> riverVertexData;
    std::vector<float> riverVertexConstants;
    std::vector<float> riverPixelConstants;
    bool borderCapture = false;
    HRESULT borderVertexLockResult = E_NOTIMPL;
    unsigned int borderVertexFirst = 0;
    unsigned int borderVertexCount = 0;
    std::vector<uint8_t> borderVertexData;
    HRESULT borderIndexLockResult = E_NOTIMPL;
    unsigned int borderIndexFirst = 0;
    unsigned int borderIndexCount = 0;
    std::vector<uint8_t> borderIndexData;
    HRESULT borderDirectionLockResult = E_NOTIMPL;
    unsigned int borderDirectionPitch = 0;
    std::vector<uint8_t> borderDirectionData;
    uintptr_t indexBuffer = 0;
    unsigned int indexBufferBytes = 0;
    D3DFORMAT indexBufferFormat = D3DFMT_UNKNOWN;
    std::array<TextureBinding, TextureStageCount> textures{};
};

struct FrameCapture
{
    uint64_t id = 0;
    uint64_t startedMilliseconds = 0;
    uintptr_t device = 0;
    std::vector<DrawSnapshot> draws;
    std::unordered_map<uintptr_t, TextureDescription> textureCache;
    std::unordered_map<uintptr_t, ShaderDescription> vertexShaders;
    std::unordered_map<uintptr_t, ShaderDescription> pixelShaders;
    uint64_t droppedDraws = 0;
    std::array<std::size_t, MapPassCount> mapGeometryCaptures{};
    std::size_t riverGeometryCaptures = 0;
    std::size_t borderGeometryCaptures = 0;
};

struct RenderTraceState
{
    std::mutex mutex;
    std::atomic<CapturePhase> phase{CapturePhase::Idle};
    uint64_t nextCaptureId = 1;
    FrameCapture capture;
};

RenderTraceState& State()
{
    static RenderTraceState state;
    return state;
}

bool EnvironmentFlagEnabled(const wchar_t* name)
{
    std::array<wchar_t, 32> value{};
    const DWORD length = GetEnvironmentVariableW(
        name,
        value.data(),
        static_cast<DWORD>(value.size())
    );
    if (length == 0 || length >= value.size())
    {
        return false;
    }
    const std::wstring text(value.data(), length);
    return text == L"1"
        || text == L"true"
        || text == L"TRUE"
        || text == L"yes"
        || text == L"YES";
}

uint64_t HashBytes(const void* data, std::size_t size)
{
    constexpr uint64_t Offset = 1469598103934665603ull;
    constexpr uint64_t Prime = 1099511628211ull;
    uint64_t hash = Offset;
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (std::size_t index = 0; index < size; ++index)
    {
        hash ^= bytes[index];
        hash *= Prime;
    }
    return hash;
}

std::string HexValue(uint64_t value)
{
    std::ostringstream output;
    output << "0x" << std::hex << std::uppercase << value;
    return output.str();
}

const char* DrawKindName(GuiD3D9DrawKind kind)
{
    switch (kind)
    {
    case GuiD3D9DrawKind::Primitive:
        return "DrawPrimitive";
    case GuiD3D9DrawKind::IndexedPrimitive:
        return "DrawIndexedPrimitive";
    case GuiD3D9DrawKind::PrimitiveUp:
        return "DrawPrimitiveUP";
    case GuiD3D9DrawKind::IndexedPrimitiveUp:
        return "DrawIndexedPrimitiveUP";
    }
    return "Unknown";
}

const char* PrimitiveTypeName(D3DPRIMITIVETYPE type)
{
    switch (type)
    {
    case D3DPT_POINTLIST:
        return "point_list";
    case D3DPT_LINELIST:
        return "line_list";
    case D3DPT_LINESTRIP:
        return "line_strip";
    case D3DPT_TRIANGLELIST:
        return "triangle_list";
    case D3DPT_TRIANGLESTRIP:
        return "triangle_strip";
    case D3DPT_TRIANGLEFAN:
        return "triangle_fan";
    default:
        return "unknown";
    }
}

const char* MapPassName(MapPass pass)
{
    switch (pass)
    {
    case MapPass::Terrain:
        return "terrain";
    case MapPass::TerrainBeach:
        return "terrain_beach";
    case MapPass::River:
        return "river";
    case MapPass::TerrainBorder:
        return "terrain_border";
    case MapPass::Water:
        return "water";
    case MapPass::Beach:
        return "beach";
    case MapPass::WaterBorder:
        return "water_border";
    case MapPass::Unknown:
    case MapPass::Count:
        return "unknown";
    }
    return "unknown";
}

MapPass ClassifyMapPass(uint64_t vertexShaderHash, uint64_t pixelShaderHash)
{
    if ((vertexShaderHash == TerrainGraphicalVertexShaderHash
         && pixelShaderHash == TerrainGraphicalPixelShaderHash)
        || (vertexShaderHash == TerrainGeneralVertexShaderHash
            && pixelShaderHash == TerrainGeneralPixelShaderHash))
    {
        return MapPass::Terrain;
    }
    if ((vertexShaderHash == TerrainBeachGraphicalVertexShaderHash
         && pixelShaderHash == TerrainBeachGraphicalPixelShaderHash)
        || (vertexShaderHash == TerrainBeachGeneralVertexShaderHash
            && pixelShaderHash == TerrainBeachGeneralPixelShaderHash))
    {
        return MapPass::TerrainBeach;
    }
    if (vertexShaderHash == RiverVertexShaderHash
        && pixelShaderHash == RiverPixelShaderHash)
    {
        return MapPass::River;
    }
    if (vertexShaderHash == TerrainBorderVertexShaderHash
        && pixelShaderHash == TerrainBorderPixelShaderHash)
    {
        return MapPass::TerrainBorder;
    }
    if (vertexShaderHash == WaterVertexShaderHash
        && pixelShaderHash == WaterPixelShaderHash)
    {
        return MapPass::Water;
    }
    if (vertexShaderHash == BeachVertexShaderHash
        && pixelShaderHash == BeachPixelShaderHash)
    {
        return MapPass::Beach;
    }
    if (vertexShaderHash == WaterBorderVertexShaderHash
        && pixelShaderHash == WaterBorderPixelShaderHash)
    {
        return MapPass::WaterBorder;
    }
    return MapPass::Unknown;
}

const char* MapShaderVariantName(
    uint64_t vertexShaderHash,
    uint64_t pixelShaderHash
)
{
    if (vertexShaderHash == TerrainGraphicalVertexShaderHash
        && pixelShaderHash == TerrainGraphicalPixelShaderHash)
    {
        return "terrain_graphical";
    }
    if (vertexShaderHash == TerrainGeneralVertexShaderHash
        && pixelShaderHash == TerrainGeneralPixelShaderHash)
    {
        return "terrain_general";
    }
    if (vertexShaderHash == TerrainBeachGraphicalVertexShaderHash
        && pixelShaderHash == TerrainBeachGraphicalPixelShaderHash)
    {
        return "terrain_beach_graphical";
    }
    if (vertexShaderHash == TerrainBeachGeneralVertexShaderHash
        && pixelShaderHash == TerrainBeachGeneralPixelShaderHash)
    {
        return "terrain_beach_general";
    }
    return MapPassName(ClassifyMapPass(vertexShaderHash, pixelShaderHash));
}

unsigned int PrimitiveElementCount(
    D3DPRIMITIVETYPE type,
    unsigned int primitiveCount
)
{
    switch (type)
    {
    case D3DPT_POINTLIST:
        return primitiveCount;
    case D3DPT_LINELIST:
        return primitiveCount * 2u;
    case D3DPT_LINESTRIP:
        return primitiveCount + 1u;
    case D3DPT_TRIANGLELIST:
        return primitiveCount * 3u;
    case D3DPT_TRIANGLESTRIP:
    case D3DPT_TRIANGLEFAN:
        return primitiveCount + 2u;
    default:
        return 0u;
    }
}

const char* FormatName(D3DFORMAT format)
{
    switch (format)
    {
    case D3DFMT_A8R8G8B8:
        return "A8R8G8B8";
    case D3DFMT_X8R8G8B8:
        return "X8R8G8B8";
    case D3DFMT_R5G6B5:
        return "R5G6B5";
    case D3DFMT_A1R5G5B5:
        return "A1R5G5B5";
    case D3DFMT_A4R4G4B4:
        return "A4R4G4B4";
    case D3DFMT_A8:
        return "A8";
    case D3DFMT_L8:
        return "L8";
    case D3DFMT_A8L8:
        return "A8L8";
    case D3DFMT_DXT1:
        return "DXT1";
    case D3DFMT_DXT2:
        return "DXT2";
    case D3DFMT_DXT3:
        return "DXT3";
    case D3DFMT_DXT4:
        return "DXT4";
    case D3DFMT_DXT5:
        return "DXT5";
    case D3DFMT_D16:
        return "D16";
    case D3DFMT_D24S8:
        return "D24S8";
    case D3DFMT_D24X8:
        return "D24X8";
    case D3DFMT_INDEX16:
        return "INDEX16";
    case D3DFMT_INDEX32:
        return "INDEX32";
    case D3DFMT_UNKNOWN:
        return "UNKNOWN";
    default:
        return "OTHER";
    }
}

TextureDescription DescribeTexture(IDirect3DBaseTexture9* texture)
{
    TextureDescription result;
    if (!texture)
    {
        return result;
    }
    result.object = reinterpret_cast<uintptr_t>(texture);
    result.type = texture->GetType();
    result.levels = texture->GetLevelCount();
    if (result.type == D3DRTYPE_TEXTURE)
    {
        D3DSURFACE_DESC description{};
        auto* texture2D = static_cast<IDirect3DTexture9*>(texture);
        if (SUCCEEDED(texture2D->GetLevelDesc(0, &description)))
        {
            result.width = description.Width;
            result.height = description.Height;
            result.format = description.Format;
            result.usage = description.Usage;
            result.pool = description.Pool;
        }
    }
    else if (result.type == D3DRTYPE_CUBETEXTURE)
    {
        D3DSURFACE_DESC description{};
        auto* cube = static_cast<IDirect3DCubeTexture9*>(texture);
        if (SUCCEEDED(cube->GetLevelDesc(0, &description)))
        {
            result.width = description.Width;
            result.height = description.Height;
            result.format = description.Format;
            result.usage = description.Usage;
            result.pool = description.Pool;
        }
    }
    else if (result.type == D3DRTYPE_VOLUMETEXTURE)
    {
        D3DVOLUME_DESC description{};
        auto* volume = static_cast<IDirect3DVolumeTexture9*>(texture);
        if (SUCCEEDED(volume->GetLevelDesc(0, &description)))
        {
            result.width = description.Width;
            result.height = description.Height;
            result.depth = description.Depth;
            result.format = description.Format;
            result.usage = description.Usage;
            result.pool = description.Pool;
        }
    }
    return result;
}

template <typename Shader>
ShaderDescription DescribeShader(Shader* shader)
{
    ShaderDescription result;
    if (!shader)
    {
        return result;
    }
    result.object = reinterpret_cast<uintptr_t>(shader);
    UINT byteCount = 0;
    if (FAILED(shader->GetFunction(nullptr, &byteCount))
        || byteCount == 0
        || byteCount > MaximumShaderByteCount)
    {
        return result;
    }
    result.bytecode.resize(byteCount);
    if (FAILED(shader->GetFunction(result.bytecode.data(), &byteCount)))
    {
        result.bytecode.clear();
        return result;
    }
    result.bytecode.resize(byteCount);
    result.hash = HashBytes(result.bytecode.data(), result.bytecode.size());
    return result;
}

uint64_t DescribeVertexDeclaration(
    IDirect3DDevice9* device,
    uintptr_t& object,
    std::vector<D3DVERTEXELEMENT9>& elements
)
{
    elements.clear();
    IDirect3DVertexDeclaration9* declaration = nullptr;
    if (FAILED(device->GetVertexDeclaration(&declaration)) || !declaration)
    {
        return 0;
    }
    object = reinterpret_cast<uintptr_t>(declaration);
    UINT elementCount = 0;
    uint64_t hash = 0;
    if (SUCCEEDED(declaration->GetDeclaration(nullptr, &elementCount))
        && elementCount > 0
        && elementCount <= MAXD3DDECLLENGTH + 1)
    {
        elements.resize(elementCount);
        if (SUCCEEDED(declaration->GetDeclaration(
                elements.data(),
                &elementCount
            )))
        {
            elements.resize(elementCount);
            hash = HashBytes(
                elements.data(),
                elementCount * sizeof(D3DVERTEXELEMENT9)
            );
        }
        else
        {
            elements.clear();
        }
    }
    declaration->Release();
    return hash;
}

void CaptureRenderTarget(
    IDirect3DDevice9* device,
    DrawSnapshot& snapshot
)
{
    IDirect3DSurface9* surface = nullptr;
    if (FAILED(device->GetRenderTarget(0, &surface)) || !surface)
    {
        return;
    }
    snapshot.renderTarget = reinterpret_cast<uintptr_t>(surface);
    D3DSURFACE_DESC description{};
    if (SUCCEEDED(surface->GetDesc(&description)))
    {
        snapshot.renderTargetWidth = description.Width;
        snapshot.renderTargetHeight = description.Height;
        snapshot.renderTargetFormat = description.Format;
    }
    surface->Release();
}

void CaptureShaders(
    IDirect3DDevice9* device,
    FrameCapture& capture,
    DrawSnapshot& snapshot
)
{
    IDirect3DVertexShader9* vertexShader = nullptr;
    if (SUCCEEDED(device->GetVertexShader(&vertexShader)) && vertexShader)
    {
        snapshot.vertexShader = reinterpret_cast<uintptr_t>(vertexShader);
        auto found = capture.vertexShaders.find(snapshot.vertexShader);
        if (found == capture.vertexShaders.end())
        {
            found = capture.vertexShaders.emplace(
                snapshot.vertexShader,
                DescribeShader(vertexShader)
            ).first;
        }
        snapshot.vertexShaderHash = found->second.hash;
        vertexShader->Release();
    }

    IDirect3DPixelShader9* pixelShader = nullptr;
    if (SUCCEEDED(device->GetPixelShader(&pixelShader)) && pixelShader)
    {
        snapshot.pixelShader = reinterpret_cast<uintptr_t>(pixelShader);
        auto found = capture.pixelShaders.find(snapshot.pixelShader);
        if (found == capture.pixelShaders.end())
        {
            found = capture.pixelShaders.emplace(
                snapshot.pixelShader,
                DescribeShader(pixelShader)
            ).first;
        }
        snapshot.pixelShaderHash = found->second.hash;
        pixelShader->Release();
    }
}

void PrepareMapGeometryCapture(
    IDirect3DDevice9* device,
    FrameCapture& capture,
    DrawSnapshot& snapshot
)
{
    if (snapshot.mapPass == MapPass::Unknown)
    {
        return;
    }
    const std::size_t passIndex = static_cast<std::size_t>(snapshot.mapPass);
    if (capture.mapGeometryCaptures[passIndex]
        >= MaximumMapGeometryCapturesPerPass)
    {
        return;
    }
    ++capture.mapGeometryCaptures[passIndex];
    snapshot.mapGeometryCapture = true;
    snapshot.mapVertexConstants.resize(256u * 4u);
    if (FAILED(device->GetVertexShaderConstantF(
            0, snapshot.mapVertexConstants.data(), 256u)))
    {
        snapshot.mapVertexConstants.clear();
    }
    snapshot.mapPixelConstants.resize(224u * 4u);
    if (FAILED(device->GetPixelShaderConstantF(
            0, snapshot.mapPixelConstants.data(), 224u)))
    {
        snapshot.mapPixelConstants.clear();
    }
}

void CaptureGeometry(
    IDirect3DDevice9* device,
    FrameCapture& capture,
    DrawSnapshot& snapshot
)
{
    device->GetFVF(&snapshot.fvf);
    snapshot.vertexDeclarationHash = DescribeVertexDeclaration(
        device,
        snapshot.vertexDeclaration,
        snapshot.vertexDeclarationElements
    );

    if (snapshot.mapGeometryCapture
        && (snapshot.arguments.kind == GuiD3D9DrawKind::PrimitiveUp
            || snapshot.arguments.kind
                == GuiD3D9DrawKind::IndexedPrimitiveUp))
    {
        snapshot.streamZeroStride = snapshot.arguments.streamZeroStride;
        snapshot.mapVertexFirst = snapshot.arguments.minimumVertexIndex;
        snapshot.mapVertexCount = PrimitiveElementCount(
            snapshot.arguments.primitiveType,
            snapshot.arguments.primitiveCount
        );
        if (snapshot.arguments.kind == GuiD3D9DrawKind::IndexedPrimitiveUp)
        {
            snapshot.mapVertexCount = snapshot.arguments.vertexCount;
        }
        const std::uint64_t vertexBytes =
            static_cast<std::uint64_t>(snapshot.mapVertexCount)
                * snapshot.streamZeroStride;
        if (snapshot.arguments.userVertexData
            && vertexBytes != 0u
            && vertexBytes <= MaximumShaderByteCount)
        {
            const auto* first = static_cast<const uint8_t*>(
                snapshot.arguments.userVertexData
            );
            snapshot.mapVertexData.assign(
                first,
                first + static_cast<std::size_t>(vertexBytes)
            );
            snapshot.mapVertexLockResult = S_OK;
            snapshot.vertexBufferBytes = static_cast<unsigned int>(
                vertexBytes
            );
        }
        if (snapshot.arguments.kind
                == GuiD3D9DrawKind::IndexedPrimitiveUp
            && snapshot.arguments.userIndexData
            && (snapshot.arguments.indexFormat == D3DFMT_INDEX16
                || snapshot.arguments.indexFormat == D3DFMT_INDEX32))
        {
            const unsigned int indexBytes = snapshot.arguments.indexFormat
                    == D3DFMT_INDEX16
                ? 2u
                : 4u;
            snapshot.mapIndexCount = PrimitiveElementCount(
                snapshot.arguments.primitiveType,
                snapshot.arguments.primitiveCount
            );
            const std::uint64_t totalIndexBytes =
                static_cast<std::uint64_t>(snapshot.mapIndexCount)
                    * indexBytes;
            if (totalIndexBytes != 0u
                && totalIndexBytes <= MaximumShaderByteCount)
            {
                const auto* first = static_cast<const uint8_t*>(
                    snapshot.arguments.userIndexData
                );
                snapshot.mapIndexData.assign(
                    first,
                    first + static_cast<std::size_t>(totalIndexBytes)
                );
                snapshot.mapIndexLockResult = S_OK;
                snapshot.indexBufferBytes = static_cast<unsigned int>(
                    totalIndexBytes
                );
                snapshot.indexBufferFormat = snapshot.arguments.indexFormat;
            }
        }
        return;
    }

    IDirect3DVertexBuffer9* vertexBuffer = nullptr;
    if (SUCCEEDED(device->GetStreamSource(
            0,
            &vertexBuffer,
            &snapshot.streamZeroOffset,
            &snapshot.streamZeroStride
        )) && vertexBuffer)
    {
        snapshot.streamZero = reinterpret_cast<uintptr_t>(vertexBuffer);
        D3DVERTEXBUFFER_DESC description{};
        if (SUCCEEDED(vertexBuffer->GetDesc(&description)))
        {
            snapshot.vertexBufferBytes = description.Size;
        }
        if (snapshot.mapGeometryCapture
            && snapshot.streamZeroStride != 0u
            && (snapshot.arguments.kind == GuiD3D9DrawKind::Primitive
                || snapshot.arguments.kind
                    == GuiD3D9DrawKind::IndexedPrimitive))
        {
            std::int64_t firstVertex = snapshot.arguments.startVertex;
            snapshot.mapVertexCount = PrimitiveElementCount(
                snapshot.arguments.primitiveType,
                snapshot.arguments.primitiveCount
            );
            if (snapshot.arguments.kind
                == GuiD3D9DrawKind::IndexedPrimitive)
            {
                firstVertex = static_cast<std::int64_t>(
                    snapshot.arguments.baseVertexIndex
                ) + snapshot.arguments.minimumVertexIndex;
                snapshot.mapVertexCount = snapshot.arguments.vertexCount;
            }
            if (firstVertex >= 0
                && firstVertex <= UINT_MAX
                && snapshot.mapVertexCount != 0u)
            {
                snapshot.mapVertexFirst = static_cast<unsigned int>(
                    firstVertex
                );
                const std::uint64_t firstByte =
                    static_cast<std::uint64_t>(snapshot.streamZeroOffset)
                    + static_cast<std::uint64_t>(snapshot.mapVertexFirst)
                        * snapshot.streamZeroStride;
                const std::uint64_t requestedBytes =
                    static_cast<std::uint64_t>(snapshot.mapVertexCount)
                        * snapshot.streamZeroStride;
                if (firstByte < snapshot.vertexBufferBytes
                    && requestedBytes
                        <= snapshot.vertexBufferBytes - firstByte
                    && requestedBytes <= MaximumShaderByteCount)
                {
                    void* vertices = nullptr;
                    snapshot.mapVertexLockResult = vertexBuffer->Lock(
                        static_cast<UINT>(firstByte),
                        static_cast<UINT>(requestedBytes),
                        &vertices,
                        D3DLOCK_READONLY
                    );
                    if (FAILED(snapshot.mapVertexLockResult))
                    {
                        snapshot.mapVertexLockResult = vertexBuffer->Lock(
                            static_cast<UINT>(firstByte),
                            static_cast<UINT>(requestedBytes),
                            &vertices,
                            0
                        );
                    }
                    if (SUCCEEDED(snapshot.mapVertexLockResult) && vertices)
                    {
                        const auto* first = static_cast<const uint8_t*>(
                            vertices
                        );
                        snapshot.mapVertexData.assign(
                            first,
                            first + static_cast<std::size_t>(requestedBytes)
                        );
                        vertexBuffer->Unlock();
                    }
                }
            }
        }
        if (snapshot.pixelShaderHash == RiverPixelShaderHash
            && snapshot.arguments.kind == GuiD3D9DrawKind::Primitive
            && snapshot.arguments.primitiveType == D3DPT_TRIANGLESTRIP
            && snapshot.streamZeroStride != 0u
            && capture.riverGeometryCaptures < MaximumRiverGeometryCaptures)
        {
            snapshot.riverVertexFirst = snapshot.arguments.startVertex;
            snapshot.riverVertexCount = snapshot.arguments.primitiveCount + 2u;
            const std::uint64_t firstByte =
                static_cast<std::uint64_t>(snapshot.streamZeroOffset)
                + static_cast<std::uint64_t>(snapshot.riverVertexFirst)
                    * snapshot.streamZeroStride;
            const std::uint64_t requestedBytes =
                static_cast<std::uint64_t>(snapshot.riverVertexCount)
                    * snapshot.streamZeroStride;
            if (firstByte < snapshot.vertexBufferBytes
                && requestedBytes <= snapshot.vertexBufferBytes - firstByte
                && requestedBytes <= MaximumShaderByteCount)
            {
                void* vertices = nullptr;
                snapshot.riverVertexLockResult = vertexBuffer->Lock(
                    static_cast<UINT>(firstByte),
                    static_cast<UINT>(requestedBytes),
                    &vertices,
                    D3DLOCK_READONLY
                );
                if (FAILED(snapshot.riverVertexLockResult))
                {
                    snapshot.riverVertexLockResult = vertexBuffer->Lock(
                        static_cast<UINT>(firstByte),
                        static_cast<UINT>(requestedBytes),
                        &vertices,
                        0
                    );
                }
                if (SUCCEEDED(snapshot.riverVertexLockResult) && vertices)
                {
                    const auto* first = static_cast<const uint8_t*>(vertices);
                    snapshot.riverVertexData.assign(
                        first, first + static_cast<std::size_t>(requestedBytes));
                    vertexBuffer->Unlock();
                }
                ++capture.riverGeometryCaptures;
            }
            snapshot.riverVertexConstants.resize(256u * 4u);
            if (FAILED(device->GetVertexShaderConstantF(
                    0, snapshot.riverVertexConstants.data(), 256u)))
            {
                snapshot.riverVertexConstants.clear();
            }
            snapshot.riverPixelConstants.resize(224u * 4u);
            if (FAILED(device->GetPixelShaderConstantF(
                    0, snapshot.riverPixelConstants.data(), 224u)))
            {
                snapshot.riverPixelConstants.clear();
            }
        }
        if (snapshot.pixelShaderHash == BorderPixelShaderHash
            && snapshot.arguments.kind
                == GuiD3D9DrawKind::IndexedPrimitive
            && snapshot.arguments.primitiveType == D3DPT_TRIANGLELIST
            && snapshot.streamZeroStride != 0u
            && capture.borderGeometryCaptures
                < MaximumBorderGeometryCaptures)
        {
            snapshot.borderCapture = true;
            snapshot.borderVertexFirst =
                snapshot.arguments.minimumVertexIndex;
            snapshot.borderVertexCount = snapshot.arguments.vertexCount;
            const std::uint64_t firstByte =
                static_cast<std::uint64_t>(snapshot.streamZeroOffset)
                + static_cast<std::uint64_t>(snapshot.borderVertexFirst)
                    * snapshot.streamZeroStride;
            const std::uint64_t requestedBytes =
                static_cast<std::uint64_t>(snapshot.borderVertexCount)
                    * snapshot.streamZeroStride;
            if (firstByte < snapshot.vertexBufferBytes
                && requestedBytes <= snapshot.vertexBufferBytes - firstByte
                && requestedBytes <= MaximumShaderByteCount)
            {
                void* vertices = nullptr;
                snapshot.borderVertexLockResult = vertexBuffer->Lock(
                    static_cast<UINT>(firstByte),
                    static_cast<UINT>(requestedBytes),
                    &vertices,
                    D3DLOCK_READONLY
                );
                if (FAILED(snapshot.borderVertexLockResult))
                {
                    snapshot.borderVertexLockResult = vertexBuffer->Lock(
                        static_cast<UINT>(firstByte),
                        static_cast<UINT>(requestedBytes),
                        &vertices,
                        0
                    );
                }
                if (SUCCEEDED(snapshot.borderVertexLockResult) && vertices)
                {
                    const auto* first = static_cast<const uint8_t*>(vertices);
                    snapshot.borderVertexData.assign(
                        first,
                        first + static_cast<std::size_t>(requestedBytes));
                    vertexBuffer->Unlock();
                }
            }
            ++capture.borderGeometryCaptures;
        }
        vertexBuffer->Release();
    }

    IDirect3DIndexBuffer9* indexBuffer = nullptr;
    if (SUCCEEDED(device->GetIndices(&indexBuffer)) && indexBuffer)
    {
        snapshot.indexBuffer = reinterpret_cast<uintptr_t>(indexBuffer);
        D3DINDEXBUFFER_DESC description{};
        if (SUCCEEDED(indexBuffer->GetDesc(&description)))
        {
            snapshot.indexBufferBytes = description.Size;
            snapshot.indexBufferFormat = description.Format;
        }
        if (snapshot.mapGeometryCapture
            && snapshot.arguments.kind
                == GuiD3D9DrawKind::IndexedPrimitive
            && (snapshot.indexBufferFormat == D3DFMT_INDEX16
                || snapshot.indexBufferFormat == D3DFMT_INDEX32))
        {
            const unsigned int indexBytes = snapshot.indexBufferFormat
                    == D3DFMT_INDEX16
                ? 2u
                : 4u;
            snapshot.mapIndexFirst = snapshot.arguments.startIndex;
            snapshot.mapIndexCount = PrimitiveElementCount(
                snapshot.arguments.primitiveType,
                snapshot.arguments.primitiveCount
            );
            const std::uint64_t firstByte =
                static_cast<std::uint64_t>(snapshot.mapIndexFirst)
                    * indexBytes;
            const std::uint64_t requestedBytes =
                static_cast<std::uint64_t>(snapshot.mapIndexCount)
                    * indexBytes;
            if (firstByte < snapshot.indexBufferBytes
                && requestedBytes <= snapshot.indexBufferBytes - firstByte
                && requestedBytes <= MaximumShaderByteCount)
            {
                void* indices = nullptr;
                snapshot.mapIndexLockResult = indexBuffer->Lock(
                    static_cast<UINT>(firstByte),
                    static_cast<UINT>(requestedBytes),
                    &indices,
                    D3DLOCK_READONLY
                );
                if (FAILED(snapshot.mapIndexLockResult))
                {
                    snapshot.mapIndexLockResult = indexBuffer->Lock(
                        static_cast<UINT>(firstByte),
                        static_cast<UINT>(requestedBytes),
                        &indices,
                        0
                    );
                }
                if (SUCCEEDED(snapshot.mapIndexLockResult) && indices)
                {
                    const auto* first = static_cast<const uint8_t*>(indices);
                    snapshot.mapIndexData.assign(
                        first,
                        first + static_cast<std::size_t>(requestedBytes)
                    );
                    indexBuffer->Unlock();
                }
            }
        }
        if (snapshot.borderCapture
            && (snapshot.indexBufferFormat == D3DFMT_INDEX16
                || snapshot.indexBufferFormat == D3DFMT_INDEX32))
        {
            const unsigned int indexBytes = snapshot.indexBufferFormat
                    == D3DFMT_INDEX16
                ? 2u
                : 4u;
            snapshot.borderIndexFirst = snapshot.arguments.startIndex;
            snapshot.borderIndexCount = snapshot.arguments.primitiveCount * 3u;
            const std::uint64_t firstByte =
                static_cast<std::uint64_t>(snapshot.borderIndexFirst)
                    * indexBytes;
            const std::uint64_t requestedBytes =
                static_cast<std::uint64_t>(snapshot.borderIndexCount)
                    * indexBytes;
            if (firstByte < snapshot.indexBufferBytes
                && requestedBytes <= snapshot.indexBufferBytes - firstByte
                && requestedBytes <= MaximumShaderByteCount)
            {
                void* indices = nullptr;
                snapshot.borderIndexLockResult = indexBuffer->Lock(
                    static_cast<UINT>(firstByte),
                    static_cast<UINT>(requestedBytes),
                    &indices,
                    D3DLOCK_READONLY
                );
                if (FAILED(snapshot.borderIndexLockResult))
                {
                    snapshot.borderIndexLockResult = indexBuffer->Lock(
                        static_cast<UINT>(firstByte),
                        static_cast<UINT>(requestedBytes),
                        &indices,
                        0
                    );
                }
                if (SUCCEEDED(snapshot.borderIndexLockResult) && indices)
                {
                    const auto* first = static_cast<const uint8_t*>(indices);
                    snapshot.borderIndexData.assign(
                        first,
                        first + static_cast<std::size_t>(requestedBytes));
                    indexBuffer->Unlock();
                }
            }
        }
        indexBuffer->Release();
    }
}

void CaptureBorderDirectionTexture(
    IDirect3DBaseTexture9* texture,
    DrawSnapshot& snapshot
)
{
    if (!texture || !snapshot.borderCapture)
    {
        return;
    }
    IDirect3DTexture9* texture2d = nullptr;
    if (FAILED(texture->QueryInterface(
            __uuidof(IDirect3DTexture9),
            reinterpret_cast<void**>(&texture2d)
        )) || !texture2d)
    {
        return;
    }
    D3DSURFACE_DESC description{};
    if (FAILED(texture2d->GetLevelDesc(0, &description))
        || (description.Format != D3DFMT_A8R8G8B8
            && description.Format != D3DFMT_X8R8G8B8))
    {
        texture2d->Release();
        return;
    }
    const std::uint64_t rowBytes =
        static_cast<std::uint64_t>(description.Width) * 4u;
    const std::uint64_t byteCount = rowBytes * description.Height;
    if (byteCount == 0u || byteCount > MaximumShaderByteCount)
    {
        texture2d->Release();
        return;
    }
    D3DLOCKED_RECT locked{};
    snapshot.borderDirectionLockResult = texture2d->LockRect(
        0, &locked, nullptr, D3DLOCK_READONLY);
    if (FAILED(snapshot.borderDirectionLockResult))
    {
        snapshot.borderDirectionLockResult = texture2d->LockRect(
            0, &locked, nullptr, 0);
    }
    if (SUCCEEDED(snapshot.borderDirectionLockResult) && locked.pBits
        && locked.Pitch >= static_cast<INT>(rowBytes))
    {
        snapshot.borderDirectionPitch = static_cast<unsigned int>(rowBytes);
        snapshot.borderDirectionData.resize(
            static_cast<std::size_t>(byteCount));
        const auto* source = static_cast<const uint8_t*>(locked.pBits);
        for (UINT row = 0; row < description.Height; ++row)
        {
            std::memcpy(
                snapshot.borderDirectionData.data()
                    + static_cast<std::size_t>(row) * rowBytes,
                source + static_cast<std::size_t>(row) * locked.Pitch,
                static_cast<std::size_t>(rowBytes));
        }
        texture2d->UnlockRect(0);
    }
    texture2d->Release();
}

void CaptureTextures(
    IDirect3DDevice9* device,
    FrameCapture& capture,
    DrawSnapshot& snapshot
)
{
    for (DWORD stage = 0; stage < TextureStageCount; ++stage)
    {
        IDirect3DBaseTexture9* texture = nullptr;
        if (SUCCEEDED(device->GetTexture(stage, &texture)) && texture)
        {
            const uintptr_t object = reinterpret_cast<uintptr_t>(texture);
            auto found = capture.textureCache.find(object);
            if (found == capture.textureCache.end())
            {
                found = capture.textureCache.emplace(
                    object,
                    DescribeTexture(texture)
                ).first;
            }
            snapshot.textures[stage].description = found->second;
            if (stage == 0u)
            {
                CaptureBorderDirectionTexture(texture, snapshot);
            }
            texture->Release();
        }
        device->GetSamplerState(
            stage,
            D3DSAMP_MINFILTER,
            &snapshot.textures[stage].minFilter
        );
        device->GetSamplerState(
            stage,
            D3DSAMP_MAGFILTER,
            &snapshot.textures[stage].magFilter
        );
        device->GetSamplerState(
            stage,
            D3DSAMP_MIPFILTER,
            &snapshot.textures[stage].mipFilter
        );
        device->GetSamplerState(
            stage,
            D3DSAMP_ADDRESSU,
            &snapshot.textures[stage].addressU
        );
        device->GetSamplerState(
            stage,
            D3DSAMP_ADDRESSV,
            &snapshot.textures[stage].addressV
        );
        device->GetSamplerState(
            stage,
            D3DSAMP_MAXANISOTROPY,
            &snapshot.textures[stage].maxAnisotropy
        );
    }
}

DrawSnapshot CaptureDraw(
    IDirect3DDevice9* device,
    FrameCapture& capture,
    const GuiD3D9DrawArguments& arguments
)
{
    DrawSnapshot snapshot;
    snapshot.arguments = arguments;
    snapshot.threadId = GetCurrentThreadId();
    device->GetViewport(&snapshot.viewport);
    device->GetScissorRect(&snapshot.scissor);
    device->GetRenderState(
        D3DRS_SCISSORTESTENABLE,
        &snapshot.scissorEnabled
    );
    device->GetRenderState(D3DRS_ZENABLE, &snapshot.zEnable);
    device->GetRenderState(D3DRS_ZWRITEENABLE, &snapshot.zWriteEnable);
    device->GetRenderState(
        D3DRS_ALPHABLENDENABLE,
        &snapshot.alphaBlendEnable
    );
    device->GetRenderState(D3DRS_SRCBLEND, &snapshot.sourceBlend);
    device->GetRenderState(D3DRS_DESTBLEND, &snapshot.destinationBlend);
    device->GetRenderState(D3DRS_CULLMODE, &snapshot.cullMode);
    device->GetRenderState(D3DRS_FILLMODE, &snapshot.fillMode);
    CaptureRenderTarget(device, snapshot);
    CaptureShaders(device, capture, snapshot);
    snapshot.mapPass = ClassifyMapPass(
        snapshot.vertexShaderHash,
        snapshot.pixelShaderHash
    );
    PrepareMapGeometryCapture(device, capture, snapshot);
    CaptureGeometry(device, capture, snapshot);
    CaptureTextures(device, capture, snapshot);
    snapshot.arguments.userVertexData = nullptr;
    snapshot.arguments.userIndexData = nullptr;
    return snapshot;
}

void WriteTextureJson(
    std::ostream& output,
    std::size_t stage,
    const TextureBinding& texture
)
{
    output
        << "{\"stage\":" << stage
        << ",\"object\":\"" << HexValue(texture.description.object)
        << "\",\"type\":" << static_cast<unsigned int>(
            texture.description.type
        )
        << ",\"width\":" << texture.description.width
        << ",\"height\":" << texture.description.height
        << ",\"depth\":" << texture.description.depth
        << ",\"levels\":" << texture.description.levels
        << ",\"format\":\"" << FormatName(texture.description.format)
        << "\",\"format_value\":" << static_cast<unsigned int>(
            texture.description.format
        )
        << ",\"usage\":" << texture.description.usage
        << ",\"pool\":" << static_cast<unsigned int>(
            texture.description.pool
        )
        << ",\"min_filter\":" << texture.minFilter
        << ",\"mag_filter\":" << texture.magFilter
        << ",\"mip_filter\":" << texture.mipFilter
        << ",\"address_u\":" << texture.addressU
        << ",\"address_v\":" << texture.addressV
        << ",\"max_anisotropy\":" << texture.maxAnisotropy
        << '}';
}

void WriteDrawJson(
    std::ostream& output,
    std::size_t ordinal,
    const DrawSnapshot& draw
)
{
    output
        << "{\"record\":\"draw\",\"ordinal\":" << ordinal
        << ",\"map_pass\":\"" << MapPassName(draw.mapPass) << '"'
        << ",\"map_shader_variant\":\""
        << MapShaderVariantName(
            draw.vertexShaderHash,
            draw.pixelShaderHash
        ) << '"'
        << ",\"method\":\"" << DrawKindName(draw.arguments.kind)
        << "\",\"primitive_type\":\""
        << PrimitiveTypeName(draw.arguments.primitiveType)
        << "\",\"primitive_type_value\":"
        << static_cast<unsigned int>(draw.arguments.primitiveType)
        << ",\"primitive_count\":" << draw.arguments.primitiveCount
        << ",\"base_vertex_index\":"
        << draw.arguments.baseVertexIndex
        << ",\"minimum_vertex_index\":"
        << draw.arguments.minimumVertexIndex
        << ",\"vertex_count\":" << draw.arguments.vertexCount
        << ",\"start_vertex\":" << draw.arguments.startVertex
        << ",\"start_index\":" << draw.arguments.startIndex
        << ",\"thread_id\":" << draw.threadId
        << ",\"viewport\":{\"x\":" << draw.viewport.X
        << ",\"y\":" << draw.viewport.Y
        << ",\"width\":" << draw.viewport.Width
        << ",\"height\":" << draw.viewport.Height
        << ",\"min_z\":" << draw.viewport.MinZ
        << ",\"max_z\":" << draw.viewport.MaxZ << '}'
        << ",\"scissor\":{\"enabled\":"
        << (draw.scissorEnabled ? "true" : "false")
        << ",\"left\":" << draw.scissor.left
        << ",\"top\":" << draw.scissor.top
        << ",\"right\":" << draw.scissor.right
        << ",\"bottom\":" << draw.scissor.bottom << '}'
        << ",\"render_target\":{\"object\":\""
        << HexValue(draw.renderTarget)
        << "\",\"width\":" << draw.renderTargetWidth
        << ",\"height\":" << draw.renderTargetHeight
        << ",\"format\":\"" << FormatName(draw.renderTargetFormat)
        << "\"}"
        << ",\"render_state\":{\"z_enable\":" << draw.zEnable
        << ",\"z_write\":" << draw.zWriteEnable
        << ",\"alpha_blend\":" << draw.alphaBlendEnable
        << ",\"source_blend\":" << draw.sourceBlend
        << ",\"destination_blend\":" << draw.destinationBlend
        << ",\"cull_mode\":" << draw.cullMode
        << ",\"fill_mode\":" << draw.fillMode << '}'
        << ",\"vertex_shader\":{\"object\":\""
        << HexValue(draw.vertexShader)
        << "\",\"hash\":\"" << HexValue(draw.vertexShaderHash)
        << "\"}"
        << ",\"pixel_shader\":{\"object\":\""
        << HexValue(draw.pixelShader)
        << "\",\"hash\":\"" << HexValue(draw.pixelShaderHash)
        << "\"}"
        << ",\"geometry\":{\"fvf\":" << draw.fvf
        << ",\"declaration\":\"" << HexValue(draw.vertexDeclaration)
        << "\",\"declaration_hash\":\""
        << HexValue(draw.vertexDeclarationHash)
        << "\",\"declaration_elements\":[";
    for (std::size_t elementIndex = 0;
         elementIndex < draw.vertexDeclarationElements.size();
         ++elementIndex)
    {
        if (elementIndex != 0u)
        {
            output << ',';
        }
        const D3DVERTEXELEMENT9& element =
            draw.vertexDeclarationElements[elementIndex];
        output << "{\"stream\":" << element.Stream
            << ",\"offset\":" << element.Offset
            << ",\"type\":" << static_cast<unsigned int>(element.Type)
            << ",\"method\":"
            << static_cast<unsigned int>(element.Method)
            << ",\"usage\":"
            << static_cast<unsigned int>(element.Usage)
            << ",\"usage_index\":"
            << static_cast<unsigned int>(element.UsageIndex) << '}';
    }
    output << "]"
        << ",\"stream_zero\":\"" << HexValue(draw.streamZero)
        << "\",\"stream_zero_offset\":" << draw.streamZeroOffset
        << ",\"stream_zero_stride\":" << draw.streamZeroStride
        << ",\"vertex_buffer_bytes\":" << draw.vertexBufferBytes
        << ",\"map_capture\":"
        << (draw.mapGeometryCapture ? "true" : "false")
        << ",\"map_vertex_lock_result\":"
        << static_cast<long>(draw.mapVertexLockResult)
        << ",\"map_vertex_first\":" << draw.mapVertexFirst
        << ",\"map_vertex_count\":" << draw.mapVertexCount
        << ",\"map_vertex_captured_bytes\":"
        << draw.mapVertexData.size()
        << ",\"map_index_lock_result\":"
        << static_cast<long>(draw.mapIndexLockResult)
        << ",\"map_index_first\":" << draw.mapIndexFirst
        << ",\"map_index_count\":" << draw.mapIndexCount
        << ",\"map_index_captured_bytes\":"
        << draw.mapIndexData.size()
        << ",\"map_vs_constant_float_count\":"
        << draw.mapVertexConstants.size()
        << ",\"map_ps_constant_float_count\":"
        << draw.mapPixelConstants.size()
        << ",\"river_vertex_lock_result\":"
        << static_cast<long>(draw.riverVertexLockResult)
        << ",\"river_vertex_first\":" << draw.riverVertexFirst
        << ",\"river_vertex_count\":" << draw.riverVertexCount
        << ",\"river_vertex_captured_bytes\":"
        << draw.riverVertexData.size()
        << ",\"border_capture\":"
        << (draw.borderCapture ? "true" : "false")
        << ",\"border_vertex_lock_result\":"
        << static_cast<long>(draw.borderVertexLockResult)
        << ",\"border_vertex_first\":" << draw.borderVertexFirst
        << ",\"border_vertex_count\":" << draw.borderVertexCount
        << ",\"border_vertex_captured_bytes\":"
        << draw.borderVertexData.size()
        << ",\"border_index_lock_result\":"
        << static_cast<long>(draw.borderIndexLockResult)
        << ",\"border_index_first\":" << draw.borderIndexFirst
        << ",\"border_index_count\":" << draw.borderIndexCount
        << ",\"border_index_captured_bytes\":"
        << draw.borderIndexData.size()
        << ",\"border_direction_lock_result\":"
        << static_cast<long>(draw.borderDirectionLockResult)
        << ",\"border_direction_pitch\":"
        << draw.borderDirectionPitch
        << ",\"border_direction_captured_bytes\":"
        << draw.borderDirectionData.size()
        << ",\"index_buffer\":\"" << HexValue(draw.indexBuffer)
        << "\",\"index_buffer_bytes\":" << draw.indexBufferBytes
        << ",\"index_buffer_format\":\""
        << FormatName(draw.indexBufferFormat) << "\"}"
        << ",\"textures\":[";
    bool first = true;
    for (std::size_t stage = 0; stage < draw.textures.size(); ++stage)
    {
        const TextureBinding& texture = draw.textures[stage];
        if (!texture.description.object)
        {
            continue;
        }
        if (!first)
        {
            output << ',';
        }
        first = false;
        WriteTextureJson(output, stage, texture);
    }
    output << "]}\n";
}

std::array<std::size_t, MapPassCount> CountMapPassDraws(
    const std::vector<DrawSnapshot>& draws
)
{
    std::array<std::size_t, MapPassCount> counts{};
    for (const DrawSnapshot& draw : draws)
    {
        ++counts[static_cast<std::size_t>(draw.mapPass)];
    }
    return counts;
}

void WriteMapPassCountsJson(
    std::ostream& output,
    const std::array<std::size_t, MapPassCount>& counts
)
{
    output << '{';
    bool first = true;
    for (std::size_t index = static_cast<std::size_t>(MapPass::Terrain);
         index < static_cast<std::size_t>(MapPass::Count);
         ++index)
    {
        if (!first)
        {
            output << ',';
        }
        first = false;
        const MapPass pass = static_cast<MapPass>(index);
        output << '"' << MapPassName(pass) << "\":" << counts[index];
    }
    output << '}';
}

void WriteMapPassRuns(
    std::ostream& output,
    const std::vector<DrawSnapshot>& draws
)
{
    std::size_t index = 0;
    while (index < draws.size())
    {
        const MapPass pass = draws[index].mapPass;
        if (pass == MapPass::Unknown)
        {
            ++index;
            continue;
        }
        const std::size_t firstDraw = index;
        while (index + 1u < draws.size()
               && draws[index + 1u].mapPass == pass)
        {
            ++index;
        }
        const std::size_t lastDraw = index;
        output
            << "{\"record\":\"map_pass_run\",\"map_pass\":\""
            << MapPassName(pass)
            << "\",\"first_draw\":" << firstDraw
            << ",\"last_draw\":" << lastDraw
            << ",\"draw_count\":" << (lastDraw - firstDraw + 1u)
            << "}\n";
        ++index;
    }
}

void WriteShaderFiles(
    const std::filesystem::path& directory,
    const char* prefix,
    const std::unordered_map<uintptr_t, ShaderDescription>& shaders
)
{
    for (const auto& entry : shaders)
    {
        const ShaderDescription& shader = entry.second;
        if (shader.bytecode.empty())
        {
            continue;
        }
        const std::filesystem::path path = directory
            / (std::string(prefix) + "_" + HexValue(shader.hash) + ".bin");
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output.write(
            reinterpret_cast<const char*>(shader.bytecode.data()),
            static_cast<std::streamsize>(shader.bytecode.size())
        );
    }
}

bool WriteCapture(FrameCapture capture, std::filesystem::path& tracePath)
{
    const std::filesystem::path directory = GetGuiDiagnosticsRoot()
        / "new_core"
        / "observations"
        / "d3d9"
        / ("capture_" + std::to_string(capture.startedMilliseconds)
           + "_" + std::to_string(capture.id));
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error)
    {
        return false;
    }
    tracePath = directory / "frame.jsonl";
    std::ofstream output(tracePath, std::ios::trunc);
    if (!output)
    {
        return false;
    }
    const auto mapPassCounts = CountMapPassDraws(capture.draws);
    output
        << "{\"record\":\"capture\",\"schema\":\""
        << "hoi3_oracle.d3d9_frame.v2\",\"capture_id\":"
        << capture.id
        << ",\"started_ms\":" << capture.startedMilliseconds
        << ",\"device\":\"" << HexValue(capture.device)
        << "\",\"draw_count\":" << capture.draws.size()
        << ",\"dropped_draws\":" << capture.droppedDraws
        << ",\"vertex_shader_count\":" << capture.vertexShaders.size()
        << ",\"pixel_shader_count\":" << capture.pixelShaders.size()
        << ",\"texture_count\":" << capture.textureCache.size()
        << ",\"map_pass_counts\":";
    WriteMapPassCountsJson(output, mapPassCounts);
    output << "}\n";
    for (std::size_t index = 0; index < capture.draws.size(); ++index)
    {
        WriteDrawJson(output, index, capture.draws[index]);
    }
    WriteMapPassRuns(output, capture.draws);
    output
        << "{\"record\":\"summary\",\"capture_id\":"
        << capture.id
        << ",\"draw_count\":" << capture.draws.size()
        << ",\"dropped_draws\":" << capture.droppedDraws
        << ",\"map_pass_counts\":";
    WriteMapPassCountsJson(output, mapPassCounts);
    output << "}\n";
    output.close();
    WriteShaderFiles(directory, "vs", capture.vertexShaders);
    WriteShaderFiles(directory, "ps", capture.pixelShaders);
    for (std::size_t index = 0; index < capture.draws.size(); ++index)
    {
        const DrawSnapshot& draw = capture.draws[index];
        if (draw.mapGeometryCapture)
        {
            const std::string mapStem = std::string(MapPassName(draw.mapPass))
                + "_draw_" + std::to_string(index);
            if (!draw.mapVertexData.empty())
            {
                std::ofstream vertices(
                    directory / (mapStem + "_vertices.bin"),
                    std::ios::binary | std::ios::trunc);
                vertices.write(
                    reinterpret_cast<const char*>(draw.mapVertexData.data()),
                    static_cast<std::streamsize>(draw.mapVertexData.size()));
            }
            if (!draw.mapIndexData.empty())
            {
                std::ofstream indices(
                    directory / (mapStem + "_indices.bin"),
                    std::ios::binary | std::ios::trunc);
                indices.write(
                    reinterpret_cast<const char*>(draw.mapIndexData.data()),
                    static_cast<std::streamsize>(draw.mapIndexData.size()));
            }
            if (!draw.mapVertexConstants.empty())
            {
                std::ofstream constants(
                    directory / (mapStem + "_vs_constants.bin"),
                    std::ios::binary | std::ios::trunc);
                constants.write(
                    reinterpret_cast<const char*>(
                        draw.mapVertexConstants.data()),
                    static_cast<std::streamsize>(
                        draw.mapVertexConstants.size() * sizeof(float)));
            }
            if (!draw.mapPixelConstants.empty())
            {
                std::ofstream constants(
                    directory / (mapStem + "_ps_constants.bin"),
                    std::ios::binary | std::ios::trunc);
                constants.write(
                    reinterpret_cast<const char*>(
                        draw.mapPixelConstants.data()),
                    static_cast<std::streamsize>(
                        draw.mapPixelConstants.size() * sizeof(float)));
            }
        }
        const std::string stem = "river_draw_" + std::to_string(index);
        if (!draw.riverVertexData.empty())
        {
            std::ofstream vertices(
                directory / (stem + "_vertices.bin"),
                std::ios::binary | std::ios::trunc);
            vertices.write(
                reinterpret_cast<const char*>(draw.riverVertexData.data()),
                static_cast<std::streamsize>(draw.riverVertexData.size()));
        }
        if (!draw.riverVertexConstants.empty())
        {
            std::ofstream constants(
                directory / (stem + "_vs_constants.bin"),
                std::ios::binary | std::ios::trunc);
            constants.write(
                reinterpret_cast<const char*>(draw.riverVertexConstants.data()),
                static_cast<std::streamsize>(
                    draw.riverVertexConstants.size() * sizeof(float)));
        }
        if (!draw.riverPixelConstants.empty())
        {
            std::ofstream constants(
                directory / (stem + "_ps_constants.bin"),
                std::ios::binary | std::ios::trunc);
            constants.write(
                reinterpret_cast<const char*>(draw.riverPixelConstants.data()),
                static_cast<std::streamsize>(
                    draw.riverPixelConstants.size() * sizeof(float)));
        }
        if (draw.borderCapture)
        {
            const std::string borderStem =
                "border_draw_" + std::to_string(index);
            if (!draw.borderVertexData.empty())
            {
                std::ofstream vertices(
                    directory / (borderStem + "_vertices.bin"),
                    std::ios::binary | std::ios::trunc);
                vertices.write(
                    reinterpret_cast<const char*>(
                        draw.borderVertexData.data()),
                    static_cast<std::streamsize>(
                        draw.borderVertexData.size()));
            }
            if (!draw.borderIndexData.empty())
            {
                std::ofstream indices(
                    directory / (borderStem + "_indices.bin"),
                    std::ios::binary | std::ios::trunc);
                indices.write(
                    reinterpret_cast<const char*>(
                        draw.borderIndexData.data()),
                    static_cast<std::streamsize>(
                        draw.borderIndexData.size()));
            }
            if (!draw.borderDirectionData.empty())
            {
                std::ofstream direction(
                    directory / (borderStem + "_direction_bgra.bin"),
                    std::ios::binary | std::ios::trunc);
                direction.write(
                    reinterpret_cast<const char*>(
                        draw.borderDirectionData.data()),
                    static_cast<std::streamsize>(
                        draw.borderDirectionData.size()));
            }
        }
    }
    return true;
}

}

bool IsGuiD3D9RenderTraceEnabled()
{
    static const bool enabled = EnvironmentFlagEnabled(
        L"HOI3_ORACLE_D3D9_TRACE"
    );
    return enabled;
}

bool IsGuiD3D9RenderObserverProfile()
{
    static const bool enabled = []
    {
        std::array<wchar_t, 64> value{};
        const DWORD length = GetEnvironmentVariableW(
            L"HOI3_ORACLE_PROFILE",
            value.data(),
            static_cast<DWORD>(value.size())
        );
        return length > 0
            && length < value.size()
            && _wcsicmp(value.data(), L"render_observer") == 0;
    }();
    return enabled;
}

bool ArmGuiD3D9RenderTrace(std::string& message)
{
    if (!IsGuiD3D9RenderTraceEnabled())
    {
        message = "D3D9 render trace is disabled";
        return false;
    }
    RenderTraceState& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    const CapturePhase phase = state.phase.load(std::memory_order_acquire);
    if (phase != CapturePhase::Idle)
    {
        message = phase == CapturePhase::Armed
            ? "D3D9 render trace is already armed"
            : "D3D9 render trace is already capturing";
        return false;
    }
    state.phase.store(CapturePhase::Armed, std::memory_order_release);
    message = "D3D9 render trace armed for the next complete game frame";
    return true;
}

void BeginArmedGuiD3D9RenderTrace(IDirect3DDevice9* device)
{
    if (!device || !IsGuiD3D9RenderTraceEnabled())
    {
        return;
    }
    RenderTraceState& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.phase.load(std::memory_order_acquire) != CapturePhase::Armed)
    {
        return;
    }
    state.capture = {};
    state.capture.id = state.nextCaptureId++;
    state.capture.startedMilliseconds = GetTickCount64();
    state.capture.device = reinterpret_cast<uintptr_t>(device);
    state.capture.draws.reserve(MaximumDrawCount);
    state.phase.store(CapturePhase::Capturing, std::memory_order_release);
    WriteGuiDiagnostic(
        "D3D9 render trace capture "
        + std::to_string(state.capture.id)
        + " started"
    );
}

void FinishGuiD3D9RenderTrace(IDirect3DDevice9* device)
{
    RenderTraceState& state = State();
    if (state.phase.load(std::memory_order_acquire)
        != CapturePhase::Capturing)
    {
        return;
    }
    FrameCapture capture;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        if (state.phase.load(std::memory_order_acquire)
            != CapturePhase::Capturing
            || state.capture.device != reinterpret_cast<uintptr_t>(device))
        {
            return;
        }
        capture = std::move(state.capture);
        state.capture = {};
        state.phase.store(CapturePhase::Idle, std::memory_order_release);
    }
    std::filesystem::path tracePath;
    if (WriteCapture(std::move(capture), tracePath))
    {
        WriteGuiDiagnostic(
            "D3D9 render trace completed: " + tracePath.string()
        );
    }
    else
    {
        WriteGuiDiagnostic("D3D9 render trace failed to write capture");
    }
}

void CancelGuiD3D9RenderTrace(const char* reason)
{
    RenderTraceState& state = State();
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.phase.load(std::memory_order_acquire) == CapturePhase::Idle)
    {
        return;
    }
    state.capture = {};
    state.phase.store(CapturePhase::Idle, std::memory_order_release);
    WriteGuiDiagnostic(
        std::string("D3D9 render trace cancelled: ")
        + (reason ? reason : "unspecified")
    );
}

void ObserveGuiD3D9Draw(
    IDirect3DDevice9* device,
    const GuiD3D9DrawArguments& arguments
)
{
    RenderTraceState& state = State();
    if (!device
        || state.phase.load(std::memory_order_acquire)
            != CapturePhase::Capturing)
    {
        return;
    }
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.phase.load(std::memory_order_acquire)
            != CapturePhase::Capturing
        || state.capture.device != reinterpret_cast<uintptr_t>(device))
    {
        return;
    }
    if (state.capture.draws.size() >= MaximumDrawCount)
    {
        ++state.capture.droppedDraws;
        return;
    }
    state.capture.draws.push_back(
        CaptureDraw(device, state.capture, arguments)
    );
}
