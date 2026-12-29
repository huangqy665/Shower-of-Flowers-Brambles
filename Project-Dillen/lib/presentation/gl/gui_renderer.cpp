#include "gui_renderer.hpp"

#include <algorithm>
#include <cstdint>
#include <unordered_map>

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>

namespace dillen::presentation::gl {

namespace {

struct Api
{
    decltype(&glViewport) Viewport = nullptr;
    decltype(&glEnable) Enable = nullptr;
    decltype(&glDisable) Disable = nullptr;
    decltype(&glScissor) Scissor = nullptr;
    decltype(&glPixelStorei) PixelStorei = nullptr;
    decltype(&glDrawArrays) DrawArrays = nullptr;
    PFNGLGENVERTEXARRAYSPROC GenVertexArrays = nullptr;
    PFNGLBINDVERTEXARRAYPROC BindVertexArray = nullptr;
    PFNGLDELETEVERTEXARRAYSPROC DeleteVertexArrays = nullptr;
    PFNGLGENBUFFERSPROC GenBuffers = nullptr;
    PFNGLBINDBUFFERPROC BindBuffer = nullptr;
    PFNGLBUFFERDATAPROC BufferData = nullptr;
    PFNGLDELETEBUFFERSPROC DeleteBuffers = nullptr;
    PFNGLVERTEXATTRIBPOINTERPROC VertexAttribPointer = nullptr;
    PFNGLENABLEVERTEXATTRIBARRAYPROC EnableVertexAttribArray = nullptr;
    PFNGLCREATESHADERPROC CreateShader = nullptr;
    PFNGLSHADERSOURCEPROC ShaderSource = nullptr;
    PFNGLCOMPILESHADERPROC CompileShader = nullptr;
    PFNGLGETSHADERIVPROC GetShaderiv = nullptr;
    PFNGLGETSHADERINFOLOGPROC GetShaderInfoLog = nullptr;
    PFNGLCREATEPROGRAMPROC CreateProgram = nullptr;
    PFNGLATTACHSHADERPROC AttachShader = nullptr;
    PFNGLLINKPROGRAMPROC LinkProgram = nullptr;
    PFNGLGETPROGRAMIVPROC GetProgramiv = nullptr;
    PFNGLGETPROGRAMINFOLOGPROC GetProgramInfoLog = nullptr;
    PFNGLUSEPROGRAMPROC UseProgram = nullptr;
    PFNGLDELETESHADERPROC DeleteShader = nullptr;
    PFNGLDELETEPROGRAMPROC DeleteProgram = nullptr;
    PFNGLGETUNIFORMLOCATIONPROC GetUniformLocation = nullptr;
    PFNGLUNIFORM1IPROC Uniform1i = nullptr;
    PFNGLUNIFORM2FPROC Uniform2f = nullptr;
    PFNGLUNIFORM4FPROC Uniform4f = nullptr;
    decltype(&glGenTextures) GenTextures = nullptr;
    decltype(&glBindTexture) BindTexture = nullptr;
    decltype(&glDeleteTextures) DeleteTextures = nullptr;
    decltype(&glTexParameteri) TexParameteri = nullptr;
    PFNGLGENSAMPLERSPROC GenSamplers = nullptr;
    PFNGLSAMPLERPARAMETERIPROC SamplerParameteri = nullptr;
    PFNGLBINDSAMPLERPROC BindSampler = nullptr;
    PFNGLDELETESAMPLERSPROC DeleteSamplers = nullptr;
    PFNGLACTIVETEXTUREPROC ActiveTexture = nullptr;
    decltype(&glTexImage2D) TexImage2D = nullptr;
    PFNGLBUFFERSUBDATAPROC BufferSubData = nullptr;
    decltype(&glTexSubImage2D) TexSubImage2D = nullptr;
    PFNGLBLENDEQUATIONPROC BlendEquation = nullptr;
    PFNGLBLENDFUNCSEPARATEPROC BlendFuncSeparate = nullptr;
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
uniform bool uPointClamp;
uniform vec4 uAdditive;
uniform vec4 uGrayscale;
void main()
{
    vec4 sampled = vec4(1.0);
    if (vTextured > 0.5)
    {
        if (uPointClamp)
        {
            ivec2 extent = textureSize(uTexture, 0);
            ivec2 pixel = ivec2(floor(vTexture * vec2(extent)));
            sampled = texelFetch(uTexture, clamp(pixel, ivec2(0), extent - ivec2(1)), 0);
        }
        else sampled = texture(uTexture, vTexture);
    }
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
    GLint pointClampUniform = -1;
    GLint additiveUniform = -1;
    GLint grayscaleUniform = -1;
    struct Page
    {
        GLuint texture = 0;
        int width = 0;
        int height = 0;
    };
    std::unordered_map<std::string, Page> textures;
    std::vector<Page> pages;
    std::size_t capacity = 0;
    int viewportHeight = 0;
    bool scissorOn = false;
    bool open = false;

    void Upload(Page& page, int width, int height, const std::vector<std::uint8_t>& rgba, bool linearFilter);
    void DrawBatch(GLuint texture, const gui::GuiVertexBatch& batch);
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
        && Load(api.BlendEquation, "glBlendEquation")
        && Load(api.BlendFuncSeparate, "glBlendFuncSeparate")
        && Load(api.BufferSubData, "glBufferSubData")
        && Load(api.TexSubImage2D, "glTexSubImage2D")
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
    impl_->pointClampUniform = api.GetUniformLocation(impl_->program, "uPointClamp");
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
            GL_FALSE,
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
            api.DeleteTextures(1, &entry.second.texture);
        }
        for (const auto& page : impl_->pages)
        {
            if (page.texture) api.DeleteTextures(1, &page.texture);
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
    impl_->Upload(impl_->textures[std::string(name)], width, height, rgba, linearFilter);
    return true;
}

bool GuiRenderer::UploadTexture(
    std::uint32_t id, int width, int height, const std::vector<std::uint8_t>& rgba,
    std::string& message, bool linearFilter)
{
    if (!IsOpen() || !id || width <= 0 || height <= 0
        || rgba.size() != static_cast<std::size_t>(width) * height * 4u)
    {
        message = "Invalid indexed GUI texture upload";
        return false;
    }
    if (impl_->pages.size() < id) impl_->pages.resize(id);
    impl_->Upload(impl_->pages[id - 1], width, height, rgba, linearFilter);
    return true;
}

void GuiRenderer::Impl::Upload(Page& page, int width, int height,
    const std::vector<std::uint8_t>& rgba, bool linearFilter)
{
    if (!page.texture) api.GenTextures(1, &page.texture);
    api.ActiveTexture(GL_TEXTURE0);
    api.BindTexture(GL_TEXTURE_2D, page.texture);
    api.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    api.PixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    if (page.width == width && page.height == height)
    {
        api.TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    }
    else
    {
        api.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        page.width = width;
        page.height = height;
    }
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linearFilter ? GL_LINEAR : GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linearFilter ? GL_LINEAR : GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    api.BindTexture(GL_TEXTURE_2D, 0);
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
    BeginDraw(viewportWidth, viewportHeight, buffer.VertexCount());
    UpdateVertices(0, buffer.vertices);
    for (const auto& batch : buffer.batches)
    {
        if (!batch.vertexCount) continue;
        GLuint texture = 0;
        if (!batch.texture.empty())
        {
            const auto found = impl_->textures.find(batch.texture);
            if (found == impl_->textures.end())
            {
                ++report.skippedBatches;
                continue;
            }
            texture = found->second.texture;
        }
        impl_->DrawBatch(texture, batch);
        ++report.batches;
        report.vertices += batch.vertexCount;
    }
    EndDraw();
}

bool GuiRenderer::BeginDraw(int viewportWidth, int viewportHeight, std::size_t vertexCount)
{
    Api& api = impl_->api;
    impl_->viewportHeight = viewportHeight;
    impl_->scissorOn = false;
    api.Viewport(0, 0, viewportWidth, viewportHeight);
    api.Disable(GL_DEPTH_TEST);
    api.Disable(GL_CULL_FACE);
    api.Disable(GL_SCISSOR_TEST);
    api.Enable(GL_BLEND);
    api.BlendEquation(GL_FUNC_ADD);
    api.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    api.UseProgram(impl_->program);
    api.Uniform2f(impl_->viewportUniform, static_cast<GLfloat>(viewportWidth), static_cast<GLfloat>(viewportHeight));
    api.Uniform1i(impl_->textureUniform, 0);
    api.ActiveTexture(GL_TEXTURE0);
    api.BindVertexArray(impl_->vao);
    api.BindBuffer(GL_ARRAY_BUFFER, impl_->buffer);
    if (vertexCount <= impl_->capacity) return false;
    impl_->capacity = (std::max)(vertexCount, impl_->capacity * 2);
    api.BufferData(GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(impl_->capacity * gui::GuiVertexBuffer::kFloatsPerVertex * sizeof(float)),
        nullptr, GL_DYNAMIC_DRAW);
    return true;
}

void GuiRenderer::UpdateVertices(std::size_t firstVertex, const std::vector<float>& vertices)
{
    impl_->api.BufferSubData(GL_ARRAY_BUFFER,
        static_cast<GLintptr>(firstVertex * gui::GuiVertexBuffer::kFloatsPerVertex * sizeof(float)),
        static_cast<GLsizeiptr>(vertices.size() * sizeof(float)), vertices.data());
}

void GuiRenderer::DrawBatch(std::uint32_t textureId, const gui::GuiVertexBatch& batch)
{
    if (textureId > impl_->pages.size() || !batch.vertexCount) return;
    const GLuint texture = textureId ? impl_->pages[textureId - 1].texture : 0;
    if (textureId && !texture) return;
    impl_->DrawBatch(texture, batch);
}

void GuiRenderer::Impl::DrawBatch(GLuint texture, const gui::GuiVertexBatch& batch)
{
    api.BindTexture(GL_TEXTURE_2D, texture);
    const auto& effect = batch.effect;
    const GLuint sampler = effect.sampler == gui::GuiSampler::PointWrap ? pointWrapSampler
        : effect.sampler == gui::GuiSampler::LinearWrap ? linearWrapSampler : 0;
    api.BindSampler(0, sampler);
    api.Uniform1i(pointClampUniform, effect.sampler == gui::GuiSampler::PointClamp);
    api.Uniform4f(additiveUniform, effect.additive[0], effect.additive[1],
        effect.additive[2], effect.additive[3]);
    api.Uniform4f(grayscaleUniform, effect.grayscaleWeights[0], effect.grayscaleWeights[1],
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
            (std::max)(0, batch.clip.width),
            (std::max)(0, batch.clip.height)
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
}

void GuiRenderer::EndDraw()
{
    Api& api = impl_->api;
    if (impl_->scissorOn) api.Disable(GL_SCISSOR_TEST);
    api.BindVertexArray(0);
    api.BindSampler(0, 0);
    api.BindTexture(GL_TEXTURE_2D, 0);
    api.Disable(GL_BLEND);
}

}
