#pragma once

#include <d3d9.h>

#include <cstdint>
#include <string>

enum class GuiD3D9DrawKind
{
    Primitive,
    IndexedPrimitive,
    PrimitiveUp,
    IndexedPrimitiveUp
};

struct GuiD3D9DrawArguments
{
    GuiD3D9DrawKind kind = GuiD3D9DrawKind::Primitive;
    D3DPRIMITIVETYPE primitiveType = D3DPT_TRIANGLELIST;
    int baseVertexIndex = 0;
    unsigned int minimumVertexIndex = 0;
    unsigned int vertexCount = 0;
    unsigned int startVertex = 0;
    unsigned int startIndex = 0;
    unsigned int primitiveCount = 0;
    unsigned int streamZeroStride = 0;
    D3DFORMAT indexFormat = D3DFMT_UNKNOWN;
    const void* userVertexData = nullptr;
    const void* userIndexData = nullptr;
};

bool IsGuiD3D9RenderTraceEnabled();
bool IsGuiD3D9RenderObserverProfile();
bool ArmGuiD3D9RenderTrace(std::string& message);
void BeginArmedGuiD3D9RenderTrace(IDirect3DDevice9* device);
void FinishGuiD3D9RenderTrace(IDirect3DDevice9* device);
void CancelGuiD3D9RenderTrace(const char* reason);
void ObserveGuiD3D9Draw(
    IDirect3DDevice9* device,
    const GuiD3D9DrawArguments& arguments
);
