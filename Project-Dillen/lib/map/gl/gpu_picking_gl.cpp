#include "gpu_picking_gl.hpp"

#include <cstring>
#include <limits>
#include <new>

#include <SDL3/SDL.h>

namespace dillen::presentation::gl {
namespace {
using GLenum = unsigned int;
using GLuint = unsigned int;
using GLint = int;
using GLsizei = int;
using GLsizeiptr = std::intptr_t;
using GLboolean = unsigned char;

constexpr GLenum kTexture2D = 0x0DE1;
constexpr GLenum kR16ui = 0x8234;
constexpr GLenum kRedInteger = 0x8D94;
constexpr GLenum kUnsignedShort = 0x1403;
constexpr GLenum kMinFilter = 0x2801;
constexpr GLenum kMagFilter = 0x2800;
constexpr GLenum kWrapS = 0x2802;
constexpr GLenum kWrapT = 0x2803;
constexpr GLenum kNearest = 0x2600;
constexpr GLenum kClampToEdge = 0x812F;
constexpr GLenum kUnpackAlignment = 0x0CF5;
constexpr GLenum kPackAlignment = 0x0D05;
constexpr GLenum kPixelPackBuffer = 0x88EB;
constexpr GLenum kPixelPackBufferBinding = 0x88ED;
constexpr GLenum kStreamRead = 0x88E1;
constexpr GLenum kReadOnly = 0x88B8;
constexpr GLenum kReadFramebuffer = 0x8CA8;
constexpr GLenum kReadFramebufferBinding = 0x8CAA;
constexpr GLenum kDrawFramebuffer = 0x8CA9;
constexpr GLenum kDrawFramebufferBinding = 0x8CA6;
constexpr GLenum kReadBuffer = 0x0C02;
constexpr GLenum kColourAttachment0 = 0x8CE0;

// SDL's proc-address function is used only here, never by the headless data,
// map projection, or camera modules.
template <class T>
bool Load(T& slot, const char* name)
{
    slot = reinterpret_cast<T>(SDL_GL_GetProcAddress(name));
    return slot != nullptr;
}
}

struct GpuProvincePicking::Impl
{
    struct Api
    {
        void (*GenTextures)(GLsizei, GLuint*) = nullptr;
        void (*DeleteTextures)(GLsizei, const GLuint*) = nullptr;
        void (*BindTexture)(GLenum, GLuint) = nullptr;
        void (*TexImage2D)(GLenum, GLint, GLint, GLsizei, GLsizei,
            GLint, GLenum, GLenum, const void*) = nullptr;
        void (*TexParameteri)(GLenum, GLenum, GLint) = nullptr;
        void (*PixelStorei)(GLenum, GLint) = nullptr;
        void (*GetIntegerv)(GLenum, GLint*) = nullptr;
        void (*GenBuffers)(GLsizei, GLuint*) = nullptr;
        void (*DeleteBuffers)(GLsizei, const GLuint*) = nullptr;
        void (*BindBuffer)(GLenum, GLuint) = nullptr;
        void (*BufferData)(GLenum, GLsizeiptr, const void*, GLenum) = nullptr;
        void* (*MapBuffer)(GLenum, GLenum) = nullptr;
        GLboolean (*UnmapBuffer)(GLenum) = nullptr;
        void (*BindFramebuffer)(GLenum, GLuint) = nullptr;
        void (*FramebufferTexture2D)(GLenum, GLenum, GLenum, GLuint, GLint) = nullptr;
        void (*ReadBuffer)(GLenum) = nullptr;
        void (*ReadPixels)(GLint, GLint, GLsizei, GLsizei,
            GLenum, GLenum, void*) = nullptr;
    } api;

    GLuint indexTexture = 0;
    GLuint resultTexture = 0;
    GLuint pickBuffers[2] = {0, 0};
    GLuint readFramebuffer = 0;
    unsigned readAttachment = 1;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t cursor = 0;
    bool pending[2] = {false, false};
    std::uint16_t lastPick = 0;
    const MapEntityIndex* entities = nullptr;

    void ResetQueue() noexcept
    {
        cursor = 0;
        pending[0] = pending[1] = false;
        lastPick = 0;
    }
};

GpuProvincePicking::GpuProvincePicking() = default;
GpuProvincePicking::~GpuProvincePicking() { Close(); }

bool GpuProvincePicking::Open(const MapIndexRaster& raster, std::string& message)
{
    message.clear();
    if (impl_ != nullptr)
    {
        message = "province picking is already open";
        return false;
    }
    if (!raster || raster.width == 0 || raster.height == 0
        || raster.width > static_cast<std::uint32_t>(std::numeric_limits<GLsizei>::max())
        || raster.height > static_cast<std::uint32_t>(std::numeric_limits<GLsizei>::max())
        || raster.indices.size() != static_cast<std::size_t>(raster.width) * raster.height)
    {
        message = "province picking requires a valid dense R16UI raster";
        return false;
    }

    // No implicit window creation. OpenHOI3's future renderer owns the context.
    if (SDL_GL_GetCurrentContext() == nullptr)
    {
        message = "province picking needs an active OpenGL context";
        return false;
    }
    auto* p = new (std::nothrow) Impl();
    if (!p)
    {
        message = "province picking cannot allocate GL state";
        return false;
    }
    impl_ = p;
    auto& a = p->api;
    if (!(Load(a.GenTextures, "glGenTextures")
        && Load(a.DeleteTextures, "glDeleteTextures")
        && Load(a.BindTexture, "glBindTexture")
        && Load(a.TexImage2D, "glTexImage2D")
        && Load(a.TexParameteri, "glTexParameteri")
        && Load(a.PixelStorei, "glPixelStorei")
        && Load(a.GetIntegerv, "glGetIntegerv")
        && Load(a.GenBuffers, "glGenBuffers")
        && Load(a.DeleteBuffers, "glDeleteBuffers")
        && Load(a.BindBuffer, "glBindBuffer")
        && Load(a.BufferData, "glBufferData")
        && Load(a.MapBuffer, "glMapBuffer")
        && Load(a.UnmapBuffer, "glUnmapBuffer")
        && Load(a.BindFramebuffer, "glBindFramebuffer")
        && Load(a.FramebufferTexture2D, "glFramebufferTexture2D")
        && Load(a.ReadBuffer, "glReadBuffer")
        && Load(a.ReadPixels, "glReadPixels")))
    {
        message = "required OpenGL 3.3 province picking entry point unavailable";
        Close();
        return false;
    }

    a.GenTextures(1, &p->indexTexture);
    a.BindTexture(kTexture2D, p->indexTexture);
    GLint priorUnpack = 4;
    a.GetIntegerv(kUnpackAlignment, &priorUnpack);
    a.PixelStorei(kUnpackAlignment, 1);
    a.TexImage2D(kTexture2D, 0, static_cast<GLint>(kR16ui),
        static_cast<GLsizei>(raster.width), static_cast<GLsizei>(raster.height),
        0, kRedInteger, kUnsignedShort, raster.indices.data());
    a.PixelStorei(kUnpackAlignment, priorUnpack);
    a.TexParameteri(kTexture2D, kMinFilter, static_cast<GLint>(kNearest));
    a.TexParameteri(kTexture2D, kMagFilter, static_cast<GLint>(kNearest));
    a.TexParameteri(kTexture2D, kWrapS, static_cast<GLint>(kClampToEdge));
    a.TexParameteri(kTexture2D, kWrapT, static_cast<GLint>(kClampToEdge));
    a.BindTexture(kTexture2D, 0);

    a.GenBuffers(2, p->pickBuffers);
    GLint priorPackBuffer = 0;
    a.GetIntegerv(kPixelPackBufferBinding, &priorPackBuffer);
    for (GLuint buffer : p->pickBuffers)
    {
        a.BindBuffer(kPixelPackBuffer, buffer);
        // Four bytes for a two-byte integer pixel, matching old MapRenderer.
        a.BufferData(kPixelPackBuffer, 4, nullptr, kStreamRead);
    }
    a.BindBuffer(kPixelPackBuffer, static_cast<GLuint>(priorPackBuffer));
    if (!p->indexTexture || !p->pickBuffers[0] || !p->pickBuffers[1])
    {
        message = "GL allocation failed for province identity resources";
        Close();
        return false;
    }
    return true;
}

void GpuProvincePicking::Close() noexcept
{
    auto* p = impl_;
    if (!p) return;
    // Caller must still have the GL context current here.
    if (p->api.DeleteTextures)
    {
        if (p->indexTexture) p->api.DeleteTextures(1, &p->indexTexture);
        if (p->resultTexture) p->api.DeleteTextures(1, &p->resultTexture);
    }
    if (p->api.DeleteBuffers)
    {
        GLuint buffers[2] = {p->pickBuffers[0], p->pickBuffers[1]};
        p->api.DeleteBuffers(2, buffers);
    }
    delete p;
    impl_ = nullptr;
}

bool GpuProvincePicking::IsOpen() const noexcept { return impl_ != nullptr; }

bool GpuProvincePicking::Resize(std::uint32_t width,
    std::uint32_t height, std::string& message)
{
    message.clear();
    if (!impl_ || !width || !height
        || width > static_cast<std::uint32_t>(std::numeric_limits<GLsizei>::max())
        || height > static_cast<std::uint32_t>(std::numeric_limits<GLsizei>::max()))
    {
        message = "invalid GPU picking target size or uninitialised picker";
        return false;
    }
    auto& p = *impl_;
    if (p.width == width && p.height == height && p.resultTexture)
        return true;
    auto& a = p.api;
    if (!p.resultTexture) a.GenTextures(1, &p.resultTexture);
    if (!p.resultTexture)
    {
        message = "could not allocate R16UI picking output";
        return false;
    }
    a.BindTexture(kTexture2D, p.resultTexture);
    a.TexImage2D(kTexture2D, 0, static_cast<GLint>(kR16ui),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height),
        0, kRedInteger, kUnsignedShort, nullptr);
    a.TexParameteri(kTexture2D, kMinFilter, static_cast<GLint>(kNearest));
    a.TexParameteri(kTexture2D, kMagFilter, static_cast<GLint>(kNearest));
    a.TexParameteri(kTexture2D, kWrapS, static_cast<GLint>(kClampToEdge));
    a.TexParameteri(kTexture2D, kWrapT, static_cast<GLint>(kClampToEdge));
    a.BindTexture(kTexture2D, 0);
    p.width = width;
    p.height = height;
    p.ResetQueue();
    return true;
}

bool GpuProvincePicking::AttachToFramebuffer(std::uint32_t framebuffer,
    unsigned colourAttachment) noexcept
{
    if (!impl_ || !framebuffer || !impl_->resultTexture
        || colourAttachment >= 16) return false;
    auto& p = *impl_;
    GLint previous = 0;
    p.api.GetIntegerv(kDrawFramebufferBinding, &previous);
    p.api.BindFramebuffer(kDrawFramebuffer, framebuffer);
    p.api.FramebufferTexture2D(kDrawFramebuffer,
        kColourAttachment0 + colourAttachment,
        kTexture2D, p.resultTexture, 0);
    p.api.BindFramebuffer(kDrawFramebuffer, static_cast<GLuint>(previous));
    p.readFramebuffer = framebuffer;
    p.readAttachment = colourAttachment;
    p.ResetQueue();
    return true;
}

std::uint32_t GpuProvincePicking::SourceIndexTexture() const noexcept
{ return impl_ ? impl_->indexTexture : 0; }
std::uint32_t GpuProvincePicking::OutputTexture() const noexcept
{ return impl_ ? impl_->resultTexture : 0; }
std::uint32_t GpuProvincePicking::Width() const noexcept
{ return impl_ ? impl_->width : 0; }
std::uint32_t GpuProvincePicking::Height() const noexcept
{ return impl_ ? impl_->height : 0; }

std::uint16_t GpuProvincePicking::PickAt(
    std::uint32_t x, std::uint32_t y) noexcept
{
    if (!impl_ || !impl_->readFramebuffer
        || x >= impl_->width || y >= impl_->height) return 0;
    auto& p = *impl_;
    auto& a = p.api;
    GLint previousFramebuffer = 0, previousBuffer = 0;
    GLint previousPbo = 0, previousPack = 4;
    a.GetIntegerv(kReadFramebufferBinding, &previousFramebuffer);
    a.GetIntegerv(kReadBuffer, &previousBuffer);
    a.GetIntegerv(kPixelPackBufferBinding, &previousPbo);
    a.GetIntegerv(kPackAlignment, &previousPack);
    a.BindFramebuffer(kReadFramebuffer, p.readFramebuffer);
    a.ReadBuffer(kColourAttachment0 + p.readAttachment);
    a.BindBuffer(kPixelPackBuffer, 0);
    a.PixelStorei(kPackAlignment, 1);
    std::uint16_t pixel = 0;
    a.ReadPixels(static_cast<GLint>(x),
        static_cast<GLint>(p.height - 1 - y), 1, 1,
        kRedInteger, kUnsignedShort, &pixel);
    a.PixelStorei(kPackAlignment, previousPack);
    a.BindBuffer(kPixelPackBuffer, static_cast<GLuint>(previousPbo));
    a.BindFramebuffer(kReadFramebuffer, static_cast<GLuint>(previousFramebuffer));
    a.ReadBuffer(static_cast<GLenum>(previousBuffer));
    return pixel;
}

void GpuProvincePicking::RequestPick(
    std::uint32_t x, std::uint32_t y) noexcept
{
    if (!impl_ || !impl_->readFramebuffer
        || x >= impl_->width || y >= impl_->height) return;
    auto& p = *impl_;
    auto& a = p.api;
    const unsigned collect = p.cursor;
    const unsigned issue = 1u - p.cursor;

    GLint previousFramebuffer = 0, previousBuffer = 0;
    GLint previousPbo = 0, previousPack = 4;
    a.GetIntegerv(kReadFramebufferBinding, &previousFramebuffer);
    a.GetIntegerv(kReadBuffer, &previousBuffer);
    a.GetIntegerv(kPixelPackBufferBinding, &previousPbo);
    a.GetIntegerv(kPackAlignment, &previousPack);
    if (p.pending[collect])
    {
        a.BindBuffer(kPixelPackBuffer, p.pickBuffers[collect]);
        if (const void* bytes = a.MapBuffer(kPixelPackBuffer, kReadOnly))
        {
            std::memcpy(&p.lastPick, bytes, sizeof(p.lastPick));
            a.UnmapBuffer(kPixelPackBuffer);
        }
        p.pending[collect] = false;
    }
    a.BindFramebuffer(kReadFramebuffer, p.readFramebuffer);
    a.ReadBuffer(kColourAttachment0 + p.readAttachment);
    a.BindBuffer(kPixelPackBuffer, p.pickBuffers[issue]);
    a.PixelStorei(kPackAlignment, 1);
    a.ReadPixels(static_cast<GLint>(x),
        static_cast<GLint>(p.height - 1 - y), 1, 1,
        kRedInteger, kUnsignedShort, nullptr);
    p.pending[issue] = true;
    p.cursor = issue;
    a.PixelStorei(kPackAlignment, previousPack);
    a.BindBuffer(kPixelPackBuffer, static_cast<GLuint>(previousPbo));
    a.BindFramebuffer(kReadFramebuffer, static_cast<GLuint>(previousFramebuffer));
    a.ReadBuffer(static_cast<GLenum>(previousBuffer));
}

std::uint16_t GpuProvincePicking::LastPick() const noexcept
{ return impl_ ? impl_->lastPick : 0; }
void GpuProvincePicking::SetEntityIndex(const MapEntityIndex* index) noexcept
{ if (impl_) impl_->entities = index; }
kernel::EntityId GpuProvincePicking::PickEntityAt(
    std::uint32_t x, std::uint32_t y) noexcept
{ return impl_ && impl_->entities ? impl_->entities->EntityFor(PickAt(x,y)) : kernel::EntityId{}; }
kernel::EntityId GpuProvincePicking::LastPickedEntity() const noexcept
{ return impl_ && impl_->entities ? impl_->entities->EntityFor(LastPick()) : kernel::EntityId{}; }

} // namespace dillen::presentation::gl
