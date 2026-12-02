#include "gui_renderer.hpp"

#include <cstdint>
#include <unordered_map>

#include <SDL3/SDL.h>

namespace dillen::presentation::gl {

namespace {

// GL types and entry points, declared here rather than pulled from a loader
// library or from map_renderer_impl.hpp.
//
// The map renderer declares its own set for the reason its header states: a
// generated loader would be a second vendored dependency for about thirty
// entry points. This file repeats that choice rather than including the map
// renderer's private header, because doing so would drag MapRenderer::Impl and
// the whole map surface into a file that draws rectangles -- and would make
// "delete the GUI renderer" stop being a one-directory operation.
using GLenum = unsigned int;
using GLuint = unsigned int;
using GLint = int;
using GLsizei = int;
using GLfloat = float;
using GLchar = char;
using GLsizeiptr = std::intptr_t;

constexpr GLenum GL_TRIANGLES = 0x0004;
constexpr GLenum GL_DEPTH_TEST = 0x0B71;
constexpr GLenum GL_BLEND = 0x0BE2;
constexpr GLenum GL_SCISSOR_TEST = 0x0C11;
constexpr GLenum GL_SRC_ALPHA = 0x0302;
constexpr GLenum GL_ONE_MINUS_SRC_ALPHA = 0x0303;
constexpr GLenum GL_ARRAY_BUFFER = 0x8892;
constexpr GLenum GL_DYNAMIC_DRAW = 0x88E8;
constexpr GLenum GL_FLOAT = 0x1406;
constexpr GLenum GL_FALSE_ = 0;
constexpr GLenum GL_VERTEX_SHADER = 0x8B31;
constexpr GLenum GL_FRAGMENT_SHADER = 0x8B30;
constexpr GLenum GL_COMPILE_STATUS = 0x8B81;
constexpr GLenum GL_LINK_STATUS = 0x8B82;
constexpr GLenum GL_TEXTURE_2D = 0x0DE1;
constexpr GLenum GL_TEXTURE0 = 0x84C0;
constexpr GLenum GL_RGBA = 0x1908;
constexpr GLenum GL_RGBA8 = 0x8058;
constexpr GLenum GL_UNSIGNED_BYTE = 0x1401;
constexpr GLenum GL_TEXTURE_MIN_FILTER = 0x2801;
constexpr GLenum GL_TEXTURE_MAG_FILTER = 0x2800;
constexpr GLenum GL_TEXTURE_WRAP_S = 0x2802;
constexpr GLenum GL_TEXTURE_WRAP_T = 0x2803;
constexpr GLenum GL_NEAREST = 0x2600;
constexpr GLenum GL_LINEAR = 0x2601;
constexpr GLenum GL_CLAMP_TO_EDGE = 0x812F;
constexpr GLenum GL_REPEAT = 0x2901;
constexpr GLenum GL_UNPACK_ALIGNMENT = 0x0CF5;

struct Api
{
    void (*Viewport)(GLint, GLint, GLsizei, GLsizei) = nullptr;
    void (*Enable)(GLenum) = nullptr;
    void (*Disable)(GLenum) = nullptr;
    void (*Scissor)(GLint, GLint, GLsizei, GLsizei) = nullptr;
    void (*BlendFunc)(GLenum, GLenum) = nullptr;
    void (*PixelStorei)(GLenum, GLint) = nullptr;
    void (*DrawArrays)(GLenum, GLint, GLsizei) = nullptr;
    void (*GenVertexArrays)(GLsizei, GLuint*) = nullptr;
    void (*BindVertexArray)(GLuint) = nullptr;
    void (*DeleteVertexArrays)(GLsizei, const GLuint*) = nullptr;
    void (*GenBuffers)(GLsizei, GLuint*) = nullptr;
    void (*BindBuffer)(GLenum, GLuint) = nullptr;
    void (*BufferData)(GLenum, GLsizeiptr, const void*, GLenum) = nullptr;
    void (*DeleteBuffers)(GLsizei, const GLuint*) = nullptr;
    void (*VertexAttribPointer)(
        GLuint, GLint, GLenum, unsigned char, GLsizei, const void*) = nullptr;
    void (*EnableVertexAttribArray)(GLuint) = nullptr;
    GLuint (*CreateShader)(GLenum) = nullptr;
    void (*ShaderSource)(
        GLuint, GLsizei, const GLchar* const*, const GLint*) = nullptr;
    void (*CompileShader)(GLuint) = nullptr;
    void (*GetShaderiv)(GLuint, GLenum, GLint*) = nullptr;
    void (*GetShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
    GLuint (*CreateProgram)() = nullptr;
    void (*AttachShader)(GLuint, GLuint) = nullptr;
    void (*LinkProgram)(GLuint) = nullptr;
    void (*GetProgramiv)(GLuint, GLenum, GLint*) = nullptr;
    void (*GetProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*) = nullptr;
    void (*UseProgram)(GLuint) = nullptr;
    void (*DeleteShader)(GLuint) = nullptr;
    void (*DeleteProgram)(GLuint) = nullptr;
    GLint (*GetUniformLocation)(GLuint, const GLchar*) = nullptr;
    void (*Uniform1i)(GLint, GLint) = nullptr;
    void (*Uniform2f)(GLint, GLfloat, GLfloat) = nullptr;
    void (*Uniform4f)(GLint, GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
    void (*GenTextures)(GLsizei, GLuint*) = nullptr;
    void (*BindTexture)(GLenum, GLuint) = nullptr;
    void (*DeleteTextures)(GLsizei, const GLuint*) = nullptr;
    void (*TexParameteri)(GLenum, GLenum, GLint) = nullptr;
    void (*GenSamplers)(GLsizei, GLuint*) = nullptr;
    void (*SamplerParameteri)(GLuint, GLenum, GLint) = nullptr;
    void (*BindSampler)(GLuint, GLuint) = nullptr;
    void (*DeleteSamplers)(GLsizei, const GLuint*) = nullptr;
    void (*ActiveTexture)(GLenum) = nullptr;
    void (*TexImage2D)(
        GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum,
        const void*) = nullptr;
};

template <typename T>
bool Load(T& slot, const char* name)
{
    slot = reinterpret_cast<T>(SDL_GL_GetProcAddress(name));
    return slot != nullptr;
}

// Deliberately the same shape as the map renderer's overlay pass: viewport
// pixels in, y down, per-vertex colour, per-vertex `textured` flag. The two
// differences are the whole reason there is a second program.
//
//   * UVs arrive already normalised. The overlay pass divides by a uniform
//     atlas size because it has exactly one atlas; a GUI frame samples many
//     pages of different sizes within one buffer, so the division happens per
//     quad on the CPU where it can be checked.
//   * The sample is RGBA, not coverage. A glyph atlas is one channel and is
//     multiplied into a colour; a sprite carries its own colour and alpha, and
//     the vertex colour tints it.
const char* kVertexShader = R"(#version 330 core
layout(location = 0) in vec2 aPosition;
layout(location = 1) in vec2 aTexture;
layout(location = 2) in vec4 aColour;
layout(location = 3) in float aTextured;
uniform vec2 uViewport;
out vec2 vTexture;
out vec4 vColour;
out float vTextured;
void main()
{
    vTexture = aTexture;
    vColour = aColour;
    vTextured = aTextured;
    vec2 ndc = vec2(
        aPosition.x / uViewport.x * 2.0 - 1.0,
        1.0 - aPosition.y / uViewport.y * 2.0
    );
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)";

const char* kFragmentShader = R"(#version 330 core
in vec2 vTexture;
in vec4 vColour;
in float vTextured;
layout(location = 0) out vec4 oColour;
uniform sampler2D uTexture;
uniform vec4 uAdditive;
uniform vec4 uGrayscale;
void main()
{
    vec4 sampled = vTextured > 0.5 ? texture(uTexture, vTexture)
                                   : vec4(1.0, 1.0, 1.0, 1.0);
    if (uGrayscale.a > 0.5) sampled.rgb = vec3(dot(sampled.rgb, uGrayscale.rgb));
    oColour = (sampled + uAdditive) * vColour;
}
)";

}

struct GuiRenderer::Impl
{
    Api api;
    GLuint program = 0;
    GLuint vao = 0;
    GLuint buffer = 0;
    GLuint pointWrapSampler = 0;
    GLuint linearWrapSampler = 0;
    GLint viewportUniform = -1;
    GLint textureUniform = -1;
    GLint additiveUniform = -1;
    GLint grayscaleUniform = -1;
    std::unordered_map<std::string, GLuint> textures;
    std::unordered_map<std::string, bool> uploaded;
    bool open = false;
};

GuiRenderer::GuiRenderer() = default;

GuiRenderer::~GuiRenderer()
{
    Close();
}

bool GuiRenderer::IsOpen() const noexcept
{
    return impl_ != nullptr && impl_->open;
}

std::size_t GuiRenderer::TextureCount() const noexcept
{
    return impl_ == nullptr ? 0u : impl_->textures.size();
}

bool GuiRenderer::HasTexture(std::string_view name) const
{
    return impl_ != nullptr
        && impl_->textures.find(std::string(name)) != impl_->textures.end();
}

bool GuiRenderer::Open(std::string& message)
{
    Close();
    impl_ = std::make_unique<Impl>();
    Api& api = impl_->api;

    // Every entry point, or none. A table with one null in it fails at the
    // call site, frames later, with no hint that loading was the problem.
    const bool loaded =
        Load(api.Viewport, "glViewport")
        && Load(api.Enable, "glEnable")
        && Load(api.Disable, "glDisable")
        && Load(api.Scissor, "glScissor")
        && Load(api.BlendFunc, "glBlendFunc")
        && Load(api.PixelStorei, "glPixelStorei")
        && Load(api.DrawArrays, "glDrawArrays")
        && Load(api.GenVertexArrays, "glGenVertexArrays")
        && Load(api.BindVertexArray, "glBindVertexArray")
        && Load(api.DeleteVertexArrays, "glDeleteVertexArrays")
        && Load(api.GenBuffers, "glGenBuffers")
        && Load(api.BindBuffer, "glBindBuffer")
        && Load(api.BufferData, "glBufferData")
        && Load(api.DeleteBuffers, "glDeleteBuffers")
        && Load(api.VertexAttribPointer, "glVertexAttribPointer")
        && Load(api.EnableVertexAttribArray, "glEnableVertexAttribArray")
        && Load(api.CreateShader, "glCreateShader")
        && Load(api.ShaderSource, "glShaderSource")
        && Load(api.CompileShader, "glCompileShader")
        && Load(api.GetShaderiv, "glGetShaderiv")
        && Load(api.GetShaderInfoLog, "glGetShaderInfoLog")
        && Load(api.CreateProgram, "glCreateProgram")
        && Load(api.AttachShader, "glAttachShader")
        && Load(api.LinkProgram, "glLinkProgram")
        && Load(api.GetProgramiv, "glGetProgramiv")
        && Load(api.GetProgramInfoLog, "glGetProgramInfoLog")
        && Load(api.UseProgram, "glUseProgram")
        && Load(api.DeleteShader, "glDeleteShader")
        && Load(api.DeleteProgram, "glDeleteProgram")
        && Load(api.GetUniformLocation, "glGetUniformLocation")
        && Load(api.Uniform1i, "glUniform1i")
        && Load(api.Uniform2f, "glUniform2f")
        && Load(api.Uniform4f, "glUniform4f")
        && Load(api.GenTextures, "glGenTextures")
        && Load(api.BindTexture, "glBindTexture")
        && Load(api.DeleteTextures, "glDeleteTextures")
        && Load(api.TexParameteri, "glTexParameteri")
        && Load(api.GenSamplers, "glGenSamplers")
        && Load(api.SamplerParameteri, "glSamplerParameteri")
        && Load(api.BindSampler, "glBindSampler")
        && Load(api.DeleteSamplers, "glDeleteSamplers")
        && Load(api.ActiveTexture, "glActiveTexture")
        && Load(api.TexImage2D, "glTexImage2D");
    if (!loaded)
    {
        message = "the GL entry points the GUI renderer needs are not all "
            "available in the current context";
        impl_.reset();
        return false;
    }

    const auto compile = [&](GLenum stage, const char* source) -> GLuint
    {
        const GLuint shader = api.CreateShader(stage);
        api.ShaderSource(shader, 1, &source, nullptr);
        api.CompileShader(shader);
        GLint compiled = 0;
        api.GetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
        if (compiled == 0)
        {
            char log[1024] = {};
            api.GetShaderInfoLog(shader, sizeof(log), nullptr, log);
            message = std::string("the GUI shader did not compile: ") + log;
            api.DeleteShader(shader);
            return 0;
        }
        return shader;
    };

    const GLuint vertex = compile(GL_VERTEX_SHADER, kVertexShader);
    const GLuint fragment =
        vertex == 0 ? 0 : compile(GL_FRAGMENT_SHADER, kFragmentShader);
    if (vertex == 0 || fragment == 0)
    {
        if (vertex != 0)
        {
            api.DeleteShader(vertex);
        }
        impl_.reset();
        return false;
    }

    impl_->program = api.CreateProgram();
    api.AttachShader(impl_->program, vertex);
    api.AttachShader(impl_->program, fragment);
    api.LinkProgram(impl_->program);
    GLint linked = 0;
    api.GetProgramiv(impl_->program, GL_LINK_STATUS, &linked);
    api.DeleteShader(vertex);
    api.DeleteShader(fragment);
    if (linked == 0)
    {
        char log[1024] = {};
        api.GetProgramInfoLog(impl_->program, sizeof(log), nullptr, log);
        message = std::string("the GUI program did not link: ") + log;
        api.DeleteProgram(impl_->program);
        impl_.reset();
        return false;
    }
    impl_->viewportUniform =
        api.GetUniformLocation(impl_->program, "uViewport");
    impl_->textureUniform =
        api.GetUniformLocation(impl_->program, "uTexture");
    impl_->additiveUniform = api.GetUniformLocation(impl_->program, "uAdditive");
    impl_->grayscaleUniform = api.GetUniformLocation(impl_->program, "uGrayscale");

    api.GenVertexArrays(1, &impl_->vao);
    api.BindVertexArray(impl_->vao);
    api.GenBuffers(1, &impl_->buffer);
    api.BindBuffer(GL_ARRAY_BUFFER, impl_->buffer);
    const GLsizei stride = static_cast<GLsizei>(
        gui::GuiVertexBuffer::kFloatsPerVertex * sizeof(float));
    const auto attribute = [&](GLuint index, GLint size, std::size_t offset)
    {
        api.VertexAttribPointer(
            index,
            size,
            GL_FLOAT,
            static_cast<unsigned char>(GL_FALSE_),
            stride,
            reinterpret_cast<const void*>(offset * sizeof(float))
        );
        api.EnableVertexAttribArray(index);
    };
    attribute(0, 2, 0);   // position
    attribute(1, 2, 2);   // texture coordinate, already normalised
    attribute(2, 4, 4);   // colour
    attribute(3, 1, 8);   // textured flag
    api.BindVertexArray(0);

    const auto makeSampler = [&](GLuint& sampler, GLint filter) {
        api.GenSamplers(1, &sampler);
        api.SamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, filter);
        api.SamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, filter);
        api.SamplerParameteri(sampler, GL_TEXTURE_WRAP_S, GL_REPEAT);
        api.SamplerParameteri(sampler, GL_TEXTURE_WRAP_T, GL_REPEAT);
    };
    makeSampler(impl_->pointWrapSampler, GL_NEAREST);
    makeSampler(impl_->linearWrapSampler, GL_LINEAR);
    impl_->open = true;
    return true;
}

void GuiRenderer::Close()
{
    if (impl_ == nullptr)
    {
        return;
    }
    Api& api = impl_->api;
    if (impl_->open)
    {
        api.DeleteSamplers(1, &impl_->pointWrapSampler);
        api.DeleteSamplers(1, &impl_->linearWrapSampler);
        for (const auto& entry : impl_->textures)
        {
            GLuint texture = entry.second;
            api.DeleteTextures(1, &texture);
        }
        if (impl_->buffer != 0)
        {
            api.DeleteBuffers(1, &impl_->buffer);
        }
        if (impl_->vao != 0)
        {
            api.DeleteVertexArrays(1, &impl_->vao);
        }
        if (impl_->program != 0)
        {
            api.DeleteProgram(impl_->program);
        }
    }
    impl_.reset();
}

bool GuiRenderer::UploadTexture(
    std::string_view name,
    int width,
    int height,
    const std::vector<std::uint8_t>& rgba,
    std::string& message,
    bool linearFilter
)
{
    if (!IsOpen())
    {
        message = "the GUI renderer is not open";
        return false;
    }
    if (width <= 0 || height <= 0
        || rgba.size()
            != static_cast<std::size_t>(width) * height * 4u)
    {
        message = "the page for '" + std::string(name)
            + "' is not width * height * 4 bytes";
        return false;
    }
    Api& api = impl_->api;
    const std::string key(name);
    GLuint texture = 0;
    const auto existing = impl_->textures.find(key);
    if (existing != impl_->textures.end())
    {
        texture = existing->second;
    }
    else
    {
        api.GenTextures(1, &texture);
        impl_->textures.emplace(key, texture);
    }
    api.BindTexture(GL_TEXTURE_2D, texture);
    // A sprite page's rows are four bytes per pixel, so the default unpack
    // alignment of four never bites here -- set anyway, because the one place
    // it would (a single-channel page) is a change away and the failure is a
    // drifting row offset rather than an error.
    api.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    api.TexImage2D(
        GL_TEXTURE_2D,
        0,
        static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width),
        static_cast<GLsizei>(height),
        0,
        GL_RGBA,
        GL_UNSIGNED_BYTE,
        rgba.data()
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linearFilter ? GL_LINEAR : GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linearFilter ? GL_LINEAR : GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    api.BindTexture(GL_TEXTURE_2D, 0);
    return true;
}

void GuiRenderer::Draw(
    const gui::GuiVertexBuffer& buffer,
    int viewportWidth,
    int viewportHeight,
    DrawReport& report
)
{
    report = {};
    if (!IsOpen() || buffer.vertices.empty() || viewportWidth <= 0
        || viewportHeight <= 0)
    {
        return;
    }
    Api& api = impl_->api;

    api.Viewport(0, 0,
        static_cast<GLsizei>(viewportWidth),
        static_cast<GLsizei>(viewportHeight));
    api.Disable(GL_DEPTH_TEST);
    api.Enable(GL_BLEND);
    api.BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    api.UseProgram(impl_->program);
    api.Uniform2f(
        impl_->viewportUniform,
        static_cast<GLfloat>(viewportWidth),
        static_cast<GLfloat>(viewportHeight)
    );
    api.Uniform1i(impl_->textureUniform, 0);
    api.ActiveTexture(GL_TEXTURE0);
    api.BindVertexArray(impl_->vao);
    api.BindBuffer(GL_ARRAY_BUFFER, impl_->buffer);
    api.BufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(buffer.vertices.size() * sizeof(float)),
        buffer.vertices.data(),
        GL_DYNAMIC_DRAW
    );

    bool scissorOn = false;
    for (const gui::GuiVertexBatch& batch : buffer.batches)
    {
        if (batch.vertexCount == 0)
        {
            continue;
        }
        GLuint texture = 0;
        if (!batch.texture.empty())
        {
            const auto found = impl_->textures.find(batch.texture);
            if (found == impl_->textures.end())
            {
                // Never uploaded. Skipped rather than drawn with whatever is
                // still bound from the previous batch, which would paint this
                // sprite with the last one's page.
                ++report.skippedBatches;
                continue;
            }
            texture = found->second;
        }
        api.BindTexture(GL_TEXTURE_2D, texture);
        const auto& effect = batch.effect;
        const GLuint sampler = effect.sampler == gui::GuiSampler::PointWrap ? impl_->pointWrapSampler
            : effect.sampler == gui::GuiSampler::LinearWrap ? impl_->linearWrapSampler : 0;
        api.BindSampler(0, sampler);
        api.Uniform4f(impl_->additiveUniform, effect.additive[0], effect.additive[1],
            effect.additive[2], effect.additive[3]);
        api.Uniform4f(impl_->grayscaleUniform, effect.grayscaleWeights[0], effect.grayscaleWeights[1],
            effect.grayscaleWeights[2], effect.grayscale ? 1.0f : 0.0f);

        if (batch.hasClip)
        {
            if (!scissorOn)
            {
                api.Enable(GL_SCISSOR_TEST);
                scissorOn = true;
            }
            // GL's scissor origin is the BOTTOM left; the clip rect, like
            // everything else here, is top-left with y down. Flipped once,
            // here, rather than anywhere the rect is computed.
            api.Scissor(
                static_cast<GLint>(batch.clip.x),
                static_cast<GLint>(
                    viewportHeight - batch.clip.y - batch.clip.height),
                static_cast<GLsizei>(batch.clip.width),
                static_cast<GLsizei>(batch.clip.height)
            );
        }
        else if (scissorOn)
        {
            api.Disable(GL_SCISSOR_TEST);
            scissorOn = false;
        }

        api.DrawArrays(
            GL_TRIANGLES,
            static_cast<GLint>(batch.firstVertex),
            static_cast<GLsizei>(batch.vertexCount)
        );
        ++report.batches;
        report.vertices += batch.vertexCount;
    }

    if (scissorOn)
    {
        api.Disable(GL_SCISSOR_TEST);
    }
    api.BindVertexArray(0);
    api.BindSampler(0, 0);
    api.BindTexture(GL_TEXTURE_2D, 0);
    api.Disable(GL_BLEND);
}

}
