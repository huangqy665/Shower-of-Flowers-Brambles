#include "surface_device.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <tuple>
#include <unordered_map>

namespace dillen::map_host {

Reader::Reader(const std::filesystem::path& path) : input_(path, std::ios::binary)
{
    static_assert(std::endian::native == std::endian::little && sizeof(int) == 4);
    if (!input_) throw std::runtime_error("Missing native graphics package: " + path.string() + " (build project_dillen_graphics)");
    remaining_ = std::filesystem::file_size(path);
    input_.exceptions(std::ios::failbit | std::ios::badbit);
}

void Reader::Read(void* destination, std::size_t bytes)
{
    if (bytes > remaining_) throw std::runtime_error("Truncated native graphics package");
    if (bytes) input_.read(static_cast<char*>(destination), static_cast<std::streamsize>(bytes));
    remaining_ -= bytes;
}

void Reader::Skip(std::size_t bytes)
{
    if (bytes > remaining_) throw std::runtime_error("Native graphics offset out of range");
    input_.seekg(static_cast<std::streamoff>(bytes), std::ios::cur);
    remaining_ -= bytes;
}

void Reader::End()
{
    if (remaining_) throw std::runtime_error("Trailing bytes in native graphics package");
}

int Reader::Int() { int value; Read(&value, sizeof(value)); return value; }
std::uint32_t Reader::UInt() { std::uint32_t value; Read(&value, sizeof(value)); return value; }
float Reader::Float() { float value; Read(&value, sizeof(value)); return value; }

bool Reader::Bool()
{
    std::uint8_t value;
    Read(&value, 1);
    if (value > 1) throw std::runtime_error("Invalid graphics flag");
    return value != 0;
}

int Reader::Count(int limit)
{
    const int value = Int();
    if (value < 0 || value > limit) throw std::runtime_error("Invalid graphics count: " + std::to_string(value));
    return value;
}

std::string Reader::String()
{
    std::size_t length = 0;
    for (unsigned shift = 0; shift <= 21; shift += 7)
    {
        std::uint8_t part;
        Read(&part, 1);
        length |= static_cast<std::size_t>(part & 127) << shift;
        if (part < 128 && length <= 8388608 && length <= remaining_)
        {
            std::string result(length, '\0');
            Read(result.data(), length);
            return result;
        }
    }
    throw std::runtime_error("Invalid graphics string length");
}

namespace {

template<typename Proc> Proc Entry(const char* name)
{
    auto proc = SDL_GL_GetProcAddress(name);
    if (!proc) throw std::runtime_error(std::string("OpenGL 4.3 required: ") + name);
    return reinterpret_cast<Proc>(proc);
}

struct Functions {
    PFNGLACTIVETEXTUREPROC ActiveTexture = Entry<PFNGLACTIVETEXTUREPROC>("glActiveTexture");
    PFNGLGENSAMPLERSPROC GenSamplers = Entry<PFNGLGENSAMPLERSPROC>("glGenSamplers");
    PFNGLDELETESAMPLERSPROC DeleteSamplers = Entry<PFNGLDELETESAMPLERSPROC>("glDeleteSamplers");
    PFNGLBINDSAMPLERPROC BindSampler = Entry<PFNGLBINDSAMPLERPROC>("glBindSampler");
    PFNGLSAMPLERPARAMETERIPROC SamplerParameteri = Entry<PFNGLSAMPLERPARAMETERIPROC>("glSamplerParameteri");
    PFNGLGENBUFFERSPROC GenBuffers = Entry<PFNGLGENBUFFERSPROC>("glGenBuffers");
    PFNGLDELETEBUFFERSPROC DeleteBuffers = Entry<PFNGLDELETEBUFFERSPROC>("glDeleteBuffers");
    PFNGLBINDBUFFERPROC BindBuffer = Entry<PFNGLBINDBUFFERPROC>("glBindBuffer");
    PFNGLGETBUFFERSUBDATAPROC GetBufferSubData = Entry<PFNGLGETBUFFERSUBDATAPROC>("glGetBufferSubData");
    PFNGLFENCESYNCPROC FenceSync = Entry<PFNGLFENCESYNCPROC>("glFenceSync");
    PFNGLCLIENTWAITSYNCPROC ClientWaitSync = Entry<PFNGLCLIENTWAITSYNCPROC>("glClientWaitSync");
    PFNGLDELETESYNCPROC DeleteSync = Entry<PFNGLDELETESYNCPROC>("glDeleteSync");
    PFNGLBUFFERDATAPROC BufferData = Entry<PFNGLBUFFERDATAPROC>("glBufferData");
    PFNGLMAPBUFFERRANGEPROC MapBufferRange = Entry<PFNGLMAPBUFFERRANGEPROC>("glMapBufferRange");
    PFNGLUNMAPBUFFERPROC UnmapBuffer = Entry<PFNGLUNMAPBUFFERPROC>("glUnmapBuffer");
    PFNGLGENVERTEXARRAYSPROC GenVertexArrays = Entry<PFNGLGENVERTEXARRAYSPROC>("glGenVertexArrays");
    PFNGLDELETEVERTEXARRAYSPROC DeleteVertexArrays = Entry<PFNGLDELETEVERTEXARRAYSPROC>("glDeleteVertexArrays");
    PFNGLBINDVERTEXARRAYPROC BindVertexArray = Entry<PFNGLBINDVERTEXARRAYPROC>("glBindVertexArray");
    PFNGLENABLEVERTEXATTRIBARRAYPROC EnableVertexAttribArray = Entry<PFNGLENABLEVERTEXATTRIBARRAYPROC>("glEnableVertexAttribArray");
    PFNGLVERTEXATTRIBPOINTERPROC VertexAttribPointer = Entry<PFNGLVERTEXATTRIBPOINTERPROC>("glVertexAttribPointer");
    PFNGLVERTEXATTRIBDIVISORPROC VertexAttribDivisor = Entry<PFNGLVERTEXATTRIBDIVISORPROC>("glVertexAttribDivisor");
    PFNGLCREATEPROGRAMPROC CreateProgram = Entry<PFNGLCREATEPROGRAMPROC>("glCreateProgram");
    PFNGLDELETEPROGRAMPROC DeleteProgram = Entry<PFNGLDELETEPROGRAMPROC>("glDeleteProgram");
    PFNGLCREATESHADERPROC CreateShader = Entry<PFNGLCREATESHADERPROC>("glCreateShader");
    PFNGLSHADERSOURCEPROC ShaderSource = Entry<PFNGLSHADERSOURCEPROC>("glShaderSource");
    PFNGLCOMPILESHADERPROC CompileShader = Entry<PFNGLCOMPILESHADERPROC>("glCompileShader");
    PFNGLATTACHSHADERPROC AttachShader = Entry<PFNGLATTACHSHADERPROC>("glAttachShader");
    PFNGLDELETESHADERPROC DeleteShader = Entry<PFNGLDELETESHADERPROC>("glDeleteShader");
    PFNGLGETSHADERIVPROC GetShaderiv = Entry<PFNGLGETSHADERIVPROC>("glGetShaderiv");
    PFNGLGETSHADERINFOLOGPROC GetShaderInfoLog = Entry<PFNGLGETSHADERINFOLOGPROC>("glGetShaderInfoLog");
    PFNGLLINKPROGRAMPROC LinkProgram = Entry<PFNGLLINKPROGRAMPROC>("glLinkProgram");
    PFNGLGETPROGRAMIVPROC GetProgramiv = Entry<PFNGLGETPROGRAMIVPROC>("glGetProgramiv");
    PFNGLGETPROGRAMINFOLOGPROC GetProgramInfoLog = Entry<PFNGLGETPROGRAMINFOLOGPROC>("glGetProgramInfoLog");
    PFNGLUSEPROGRAMPROC UseProgram = Entry<PFNGLUSEPROGRAMPROC>("glUseProgram");
    PFNGLGETUNIFORMLOCATIONPROC GetUniformLocation = Entry<PFNGLGETUNIFORMLOCATIONPROC>("glGetUniformLocation");
    PFNGLUNIFORM1IPROC Uniform1i = Entry<PFNGLUNIFORM1IPROC>("glUniform1i");
    PFNGLUNIFORM1FPROC Uniform1f = Entry<PFNGLUNIFORM1FPROC>("glUniform1f");
    PFNGLUNIFORM2FVPROC Uniform2fv = Entry<PFNGLUNIFORM2FVPROC>("glUniform2fv");
    PFNGLUNIFORM3FVPROC Uniform3fv = Entry<PFNGLUNIFORM3FVPROC>("glUniform3fv");
    PFNGLUNIFORM4FVPROC Uniform4fv = Entry<PFNGLUNIFORM4FVPROC>("glUniform4fv");
    PFNGLUNIFORMMATRIX4FVPROC UniformMatrix4fv = Entry<PFNGLUNIFORMMATRIX4FVPROC>("glUniformMatrix4fv");
    PFNGLGETFRAGDATALOCATIONPROC GetFragDataLocation = Entry<PFNGLGETFRAGDATALOCATIONPROC>("glGetFragDataLocation");
    PFNGLGENFRAMEBUFFERSPROC GenFramebuffers = Entry<PFNGLGENFRAMEBUFFERSPROC>("glGenFramebuffers");
    PFNGLDELETEFRAMEBUFFERSPROC DeleteFramebuffers = Entry<PFNGLDELETEFRAMEBUFFERSPROC>("glDeleteFramebuffers");
    PFNGLBINDFRAMEBUFFERPROC BindFramebuffer = Entry<PFNGLBINDFRAMEBUFFERPROC>("glBindFramebuffer");
    PFNGLCHECKFRAMEBUFFERSTATUSPROC CheckFramebufferStatus = Entry<PFNGLCHECKFRAMEBUFFERSTATUSPROC>("glCheckFramebufferStatus");
    PFNGLFRAMEBUFFERTEXTURE2DPROC FramebufferTexture2D = Entry<PFNGLFRAMEBUFFERTEXTURE2DPROC>("glFramebufferTexture2D");
    PFNGLFRAMEBUFFERRENDERBUFFERPROC FramebufferRenderbuffer = Entry<PFNGLFRAMEBUFFERRENDERBUFFERPROC>("glFramebufferRenderbuffer");
    PFNGLGENRENDERBUFFERSPROC GenRenderbuffers = Entry<PFNGLGENRENDERBUFFERSPROC>("glGenRenderbuffers");
    PFNGLBINDRENDERBUFFERPROC BindRenderbuffer = Entry<PFNGLBINDRENDERBUFFERPROC>("glBindRenderbuffer");
    PFNGLRENDERBUFFERSTORAGEPROC RenderbufferStorage = Entry<PFNGLRENDERBUFFERSTORAGEPROC>("glRenderbufferStorage");
    PFNGLDELETERENDERBUFFERSPROC DeleteRenderbuffers = Entry<PFNGLDELETERENDERBUFFERSPROC>("glDeleteRenderbuffers");
    PFNGLDRAWBUFFERSPROC DrawBuffers = Entry<PFNGLDRAWBUFFERSPROC>("glDrawBuffers");
    PFNGLCLEARBUFFERFVPROC ClearBufferfv = Entry<PFNGLCLEARBUFFERFVPROC>("glClearBufferfv");
    PFNGLCLEARBUFFERUIVPROC ClearBufferuiv = Entry<PFNGLCLEARBUFFERUIVPROC>("glClearBufferuiv");
    PFNGLBLITFRAMEBUFFERPROC BlitFramebuffer = Entry<PFNGLBLITFRAMEBUFFERPROC>("glBlitFramebuffer");
    PFNGLTEXSTORAGE3DPROC TexStorage3D = Entry<PFNGLTEXSTORAGE3DPROC>("glTexStorage3D");
    PFNGLTEXSUBIMAGE3DPROC TexSubImage3D = Entry<PFNGLTEXSUBIMAGE3DPROC>("glTexSubImage3D");
    PFNGLMULTIDRAWELEMENTSINDIRECTPROC MultiDrawElementsIndirect = Entry<PFNGLMULTIDRAWELEMENTSINDIRECTPROC>("glMultiDrawElementsIndirect");
};

void CheckGpu(std::string_view stage)
{
    const GLenum error = glGetError();
    if (error != GL_NO_ERROR) throw std::runtime_error(std::string(stage) + ": GL error " + std::to_string(error));
}

std::string Key(std::string_view value)
{
    std::string name(value);
    for (auto& ch : name)
    {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        else if (ch == '\\') ch = '/';
    }
    return name;
}

struct Picture {
    GLuint texture = 0;
    int width = 0, height = 0;
};

struct Binding {
    std::string variable, name, original, path;
    GLuint unit, sampler;
};

using ProgramKey = std::tuple<std::string,std::string,int,int>;
struct Program {
    GLuint id = 0;
    std::map<std::string, GLint, std::less<>> locations;
    std::vector<Binding> bindings;
    bool depth = true, write = true, blend = false, identity = false, stencil = false;
    GLenum src = GL_ONE, dst = GL_ZERO;
    int ref = 0;
};

GLenum Factor(const std::string& value)
{
    if (value == "SRCALPHA") return GL_SRC_ALPHA;
    if (value == "INVSRCALPHA") return GL_ONE_MINUS_SRC_ALPHA;
    if (value == "ONE") return GL_ONE;
    if (value == "ZERO") return GL_ZERO;
    if (value == "SRCCOLOR") return GL_SRC_COLOR;
    if (value == "DESTCOLOR") return GL_DST_COLOR;
    throw std::runtime_error("Unsupported FX blend factor: " + value);
}

struct Draw {
    GLuint count, instances, first, base, index;
};

struct Attributes {
    std::array<float, 4> tile, rect;
    float shift;
};

struct Geometry {
    GLuint vao{}, vertices{}, indices{};
    unsigned mask{};
    std::uint32_t vertexCount{};
    std::vector<Slice> slices;
};

constexpr std::array<unsigned,8> components{3,2,2,4,4,4,4,4};
constexpr int identityUnit = 15;

void Bounds(GLenum type, int maxLevel)
{
    glTexParameteri(type, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(type, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(type, GL_TEXTURE_MAX_LEVEL, maxLevel);
    glTexParameteri(type, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(type, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

}

struct Device::State {
    Functions api;
    std::vector<GLuint> textures, shaders;
    std::map<int, GLuint> samplers;
    std::map<std::string,Picture,std::less<>> pictures;
    std::unordered_map<int, TileTexture> tiles;
    std::map<ProgramKey,Program> programs;
    Program* active = nullptr;
    GLuint framebuffer{}, colour{}, dense{}, depth{}, raster{}, attributes{}, commands{};
    int width{}, height{};
    float time{};
    SurfaceView view{};
    std::size_t calls = 0;
    bool sealed = false;
    struct VariantSpan {
        std::uint32_t bank, first, count;
    };
    std::vector<std::vector<VariantSpan>> variantCells;
    std::vector<Geometry> banks;
    Geometry dynamic;
    std::vector<Attributes> instanceData;
    std::vector<Draw> draws;
    struct Run {
        std::uint32_t bank;
        std::size_t offset;
        GLsizei count;
    };
    std::vector<Run> runs;

    struct Readback {
        GLuint buffer{};
        GLsync fence{};
        HoverResult point{};
    };
    std::array<Readback, 3> hover;
    std::size_t nextHover{};

    void ReadPixel(int pixelX, int pixelY, void* destination)
    {
        api.BindFramebuffer(GL_READ_FRAMEBUFFER,framebuffer);
        glReadBuffer(GL_COLOR_ATTACHMENT1);
        glPixelStorei(GL_PACK_ALIGNMENT,1);
        glReadPixels(pixelX,height-1-pixelY,1,1,GL_RED_INTEGER,GL_UNSIGNED_SHORT,destination);
        api.BindFramebuffer(GL_READ_FRAMEBUFFER,0);
    }

    ~State()
    {
        api.UseProgram(0);
        for (const auto shader : shaders) api.DeleteProgram(shader);
        for (const auto& pair : samplers) api.DeleteSamplers(1, &pair.second);
        glDeleteTextures(static_cast<GLsizei>(textures.size()), textures.data());
        api.DeleteFramebuffers(1, &framebuffer);
        api.DeleteRenderbuffers(1, &depth);
        for (auto& pending : hover)
        {
            if (pending.fence) api.DeleteSync(pending.fence);
            api.DeleteBuffers(1,&pending.buffer);
        }
        api.DeleteBuffers(1, &attributes);
        api.DeleteBuffers(1, &commands);
        const auto freeGeometry = [&](Geometry& data) {
            api.DeleteVertexArrays(1, &data.vao);
            api.DeleteBuffers(1, &data.vertices);
            api.DeleteBuffers(1, &data.indices);
        };
        freeGeometry(dynamic);
        for (auto& bank : banks) freeGeometry(bank);
    }

    GLuint NewTexture(GLenum type = GL_TEXTURE_2D)
    {
        textures.push_back(0);
        glGenTextures(1, &textures.back());
        glBindTexture(type, textures.back());
        Bounds(type, 0);
        return textures.back();
    }

    GLuint Sampler(const std::string& filter, bool repeat)
    {
        const bool linear = filter.find("linear") != std::string::npos;
        const bool mips = filter.find("mipmap") != std::string::npos;
        auto& handle = samplers[linear + 2 * mips + 4 * repeat];
        if (!handle)
        {
            api.GenSamplers(1, &handle);
            const auto mag = linear ? GL_LINEAR : GL_NEAREST;
            api.SamplerParameteri(handle, GL_TEXTURE_MAG_FILTER, mag);
            api.SamplerParameteri(handle, GL_TEXTURE_MIN_FILTER, mips ?
                (linear ? GL_LINEAR_MIPMAP_LINEAR : GL_NEAREST_MIPMAP_LINEAR) : mag);
            for (GLenum axis : {GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T})
                api.SamplerParameteri(handle, axis, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
        }
        return handle;
    }

    void Images(Reader& reader)
    {
        struct TilePixels { int id, width, height; std::vector<std::uint8_t> bytes; };
        std::map<std::pair<int,int>,std::vector<TilePixels>> arrays;
        constexpr std::string_view prefix = "quad_textures/quad_texture_";
        GLint maxSize{}, maxLayers{};
        glGetIntegerv(GL_MAX_TEXTURE_SIZE,&maxSize);
        glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS,&maxLayers);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        for (int count = reader.Count(100000); count; --count)
        {
            const auto name = Key(reader.String());
            const int wide = reader.Count(maxSize);
            const int high = reader.Count(maxSize);
            if (!wide || !high || reader.String() != "RGBA8") throw std::runtime_error("Invalid picture " + name);
            auto pixels = reader.Array<std::uint8_t>(1073741824);
            const int levels = reader.Count(static_cast<int>(std::bit_width(static_cast<unsigned>(std::max(wide, high)))));
            if (!levels) throw std::runtime_error("Missing image level " + name);
            if (name.starts_with(prefix))
            {
                int index = 0;
                const auto parsed = std::from_chars(name.data()+prefix.size(),name.data()+name.size(),index);
                if (parsed.ec != std::errc{} || std::string_view(parsed.ptr) != ".dds" || levels != 1
                    || pixels.size() != std::size_t(wide)*high*4) throw std::runtime_error("Invalid index texture " + name);
                const auto side = [](int length) {return std::bit_ceil(static_cast<unsigned>(length));};
                arrays[{side(wide),side(high)}].push_back({index,wide,high,std::move(pixels)});
                continue;
            }
            const auto handle = NewTexture();
            std::size_t offset = 0;
            for (int level = 0; level < levels; ++level)
            {
                const int columns = std::max(1,wide>>level), rows = std::max(1,high>>level);
                const auto bytes = std::size_t(columns)*rows*4;
                if (offset+bytes > pixels.size()) throw std::runtime_error("Incomplete mip data " + name);
                glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA8, columns, rows, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data()+offset);
                offset += bytes;
            }
            if (offset != pixels.size()) throw std::runtime_error("Unexpected picture length " + name);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,levels-1);
            pictures.emplace(name, Picture{handle,wide,high});
            CheckGpu(name);
        }
        for (const auto& [size,group] : arrays)
        {
            const auto [columns,rows] = size;
            for (std::size_t first = 0; first < group.size(); first += maxLayers)
            {
                const int length = static_cast<int>(std::min<std::size_t>(maxLayers, group.size()-first));
                const auto handle = NewTexture(GL_TEXTURE_2D_ARRAY);
                api.TexStorage3D(GL_TEXTURE_2D_ARRAY,1,GL_RGBA8,columns,rows,length);
                for (int layer=0; layer<length; ++layer)
                {
                    const auto& item = group[first + layer];
                    api.TexSubImage3D(GL_TEXTURE_2D_ARRAY,0,0,0,layer,item.width,item.height,1,GL_RGBA,GL_UNSIGNED_BYTE,item.bytes.data());
                    if (!tiles.emplace(item.id,TileTexture{handle,static_cast<GLuint>(layer),item.width,item.height}).second)
                        throw std::runtime_error("Duplicate tile texture");
                }
            }
        }
        CheckGpu("Terrain arrays");
    }

    GLuint Link(const std::string& label, const std::string& vertex, const std::string& fragment)
    {
        const auto handle = api.CreateProgram();
        shaders.push_back(handle);
        std::array<GLchar,8192> log{};
        for (const GLenum stage : {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER})
        {
            const auto shader = api.CreateShader(stage);
            const char* text = stage == GL_VERTEX_SHADER ? vertex.c_str() : fragment.c_str();
            api.ShaderSource(shader, 1, &text, nullptr);
            api.CompileShader(shader);
            GLint compiled{};
            api.GetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
            if (!compiled)
            {
                api.GetShaderInfoLog(shader,static_cast<GLsizei>(log.size()),nullptr,log.data());
                api.DeleteShader(shader);
                throw std::runtime_error(label + (stage == GL_VERTEX_SHADER ? " vertex: " : " fragment: ") + log.data());
            }
            api.AttachShader(handle,shader);
            api.DeleteShader(shader);
        }
        api.LinkProgram(handle);
        GLint linked{};
        api.GetProgramiv(handle,GL_LINK_STATUS,&linked);
        if (!linked)
        {
            api.GetProgramInfoLog(handle,static_cast<GLsizei>(log.size()),nullptr,log.data());
            throw std::runtime_error(label + " link: " + log.data());
        }
        return handle;
    }

    void Programs(Reader& reader)
    {
        std::vector<std::pair<std::string,std::string>> sources(reader.Count(4096));
        for (auto& [vertex,fragment] : sources)
        {
            vertex = reader.String();
            fragment = reader.String();
        }
        std::vector<GLuint> shared(sources.size());
        const auto total = reader.Count(4096);
        for (int index = 0; index < total; ++index)
        {
            const auto file = Key(reader.String());
            const auto technique = reader.String();
            const int pass = reader.Int(), layer = reader.Int();
            const auto label = file + ":" + technique;
            const auto sourceIndex = reader.UInt();
            if (sourceIndex >= sources.size()) throw std::runtime_error(label + " invalid shader reference");
            auto& handle = shared[sourceIndex];
            if (!handle) handle = Link(label,sources[sourceIndex].first,sources[sourceIndex].second);
            Program program;
            program.id = handle;
            api.UseProgram(handle);
            const auto location = [&](const std::string& name) { return api.GetUniformLocation(handle,name.c_str()); };
            for (int field = reader.Count(4096); field; --field)
            {
                auto source = reader.String(), target = reader.String();
                program.locations.emplace(source, location(target));
                program.locations.emplace(target, location(target));
            }
            for (const char* name : {"dillen_vp","dillen_camera_eye","dillen_map_parameters","dillen_legacy_inverse",
                    "dillen_legacy_projection_scale","dillen_copy_shift","fx_map_view","fx_map_projection",
                    "fx_map_time","fx_canvas_transform","dillen_polar_colour"})
                program.locations.emplace(name, location(name));
            const auto target = location("dillen_identity");
            program.identity = api.GetFragDataLocation(handle,"denseId") == 1;
            if (target >= 0) api.Uniform1i(target,identityUnit);
            for (int field = reader.Count(256); field; --field)
            {
                Binding binding{};
                binding.name = reader.String();
                binding.original = reader.String();
                binding.variable = reader.String();
                binding.path = Key(reader.String());
                const auto filter = reader.String();
                const bool repeat = reader.Bool();
                const auto slot = location(binding.original);
                if (slot < 0) continue;
                binding.sampler = Sampler(filter,repeat);
                binding.unit = static_cast<GLuint>(program.bindings.size());
                if (binding.unit >= identityUnit) throw std::runtime_error(label + " too many active samplers");
                api.Uniform1i(slot,static_cast<GLint>(binding.unit));
                program.bindings.push_back(std::move(binding));
            }
            const auto drawn = location("fx_drawn");
            if (drawn >= 0)
            {
                auto unit = static_cast<GLuint>(program.bindings.size());
                api.Uniform1i(drawn,static_cast<GLint>(unit));
                program.bindings.push_back({"tex0","fx_drawn","fx_drawn",{},unit,Sampler("linear",false)});
            }
            for (int state = reader.Count(512); state; --state)
            {
                const auto key = reader.String(), value = reader.String();
                const bool enabled = value == "1" || value == "TRUE";
                if (key == "ALPHABLENDENABLE") program.blend = enabled;
                else if (key == "ZENABLE") program.depth = enabled;
                else if (key == "ZWRITEENABLE") program.write = enabled;
                else if (key == "SRCBLEND") program.src = Factor(value);
                else if (key == "DESTBLEND") program.dst = Factor(value);
                else if (key == "STENCILENABLE") program.stencil = enabled;
                else if (key == "STENCILREF") program.ref = std::stoi(value,nullptr,0);
            }
            for (int field = reader.Count(128); field; --field)
            {
                reader.String();
                reader.String();
                reader.Int();
            }
            if (program.stencil) program.ref += layer;
            if (!programs.emplace(ProgramKey{file,technique,pass,layer},std::move(program)).second)
                throw std::runtime_error(label + " ambiguous effect key for pass and layer");
        }
        api.UseProgram(0);
        CheckGpu("Prepared shaders");
        std::clog << "DILLEN_GL_PREPARED variants=" << total << " programs=" << shaders.size()
                  << " textures=" << textures.size() << " tiles=" << tiles.size() << '\n';
    }

    void Allocate(Geometry& geometry, bool instanced)
    {
        api.GenVertexArrays(1,&geometry.vao);
        api.BindVertexArray(geometry.vao);
        api.GenBuffers(1,&geometry.vertices);
        api.GenBuffers(1,&geometry.indices);
        api.BindBuffer(GL_ELEMENT_ARRAY_BUFFER,geometry.indices);
        api.BindBuffer(GL_ARRAY_BUFFER,geometry.vertices);
        GLsizei stride = 0;
        for (unsigned slot = 0; slot < components.size(); ++slot)
            if (geometry.mask & (1u << slot)) stride += components[slot] * sizeof(float);
        std::uintptr_t offset = 0;
        for (unsigned slot = 0; slot < components.size(); ++slot)
        {
            if (!(geometry.mask & (1u << slot))) continue;
            api.EnableVertexAttribArray(slot);
            api.VertexAttribPointer(slot,components[slot],GL_FLOAT,GL_FALSE,stride,reinterpret_cast<void*>(offset));
            offset += components[slot]*sizeof(float);
        }
        if (instanced)
        {
            api.BindBuffer(GL_ARRAY_BUFFER,attributes);
            for (unsigned slot = 8; slot <= 10; ++slot)
            {
                api.EnableVertexAttribArray(slot);
                const std::uintptr_t position = (slot - 8) * sizeof(float)*4;
                api.VertexAttribPointer(slot,slot == 10 ? 1 : 4,GL_FLOAT,GL_FALSE,sizeof(Attributes),reinterpret_cast<void*>(position));
                api.VertexAttribDivisor(slot,1);
            }
        }
    }

    void ReadBanks(Reader& reader)
    {
        constexpr std::size_t limit = 16 * 1024 * 1024;
        const auto count = reader.Count(4096);
        banks.reserve(count);
        for (int index = 0; index < count; ++index)
        {
            auto& bank = banks.emplace_back();
            bank.mask = reader.UInt();
            if (!(bank.mask & 1u) || bank.mask > 255) throw std::runtime_error("Invalid geometry channels");
            std::size_t stride = 0;
            for (unsigned slot = 0; slot < components.size(); ++slot)
                if (bank.mask & (1u << slot)) stride += components[slot];
            std::size_t vertices = 0, elements = 0;
            bank.slices.resize(reader.Count());
            if (bank.slices.empty()) throw std::runtime_error("Empty geometry bank");
            for (auto& slice : bank.slices)
            {
                const auto points = reader.UInt(), triangles = reader.UInt();
                slice = {static_cast<GLuint>(index),triangles,static_cast<GLuint>(elements),static_cast<GLuint>(vertices)};
                if (!points || !triangles || triangles % 3 || points > limit || triangles > limit)
                    throw std::runtime_error("Invalid surface slice");
                vertices += points;
                elements += triangles;
                if (vertices*stride + elements > limit) throw std::runtime_error("Oversized geometry bank");
            }
            bank.vertexCount = static_cast<std::uint32_t>(vertices);
            Allocate(bank,true);
            {
                std::vector<float> data(vertices*stride);
                reader.Read(data.data(), data.size()*sizeof(float));
                api.BindBuffer(GL_ARRAY_BUFFER,bank.vertices);
                api.BufferData(GL_ARRAY_BUFFER,data.size()*sizeof(float),data.data(),GL_STATIC_DRAW);
            }
            std::vector<GLuint> indices(elements);
            reader.Read(indices.data(),elements*sizeof(GLuint));
            auto end = vertices;
            for (auto slice = bank.slices.rbegin(); slice != bank.slices.rend(); ++slice)
            {
                const auto first = indices.data() + slice->first;
                if (*std::max_element(first,first+slice->count) >= end-slice->base)
                    throw std::runtime_error("Invalid surface triangle indices");
                end = slice->base;
            }
            api.BufferData(GL_ELEMENT_ARRAY_BUFFER,elements*sizeof(GLuint),indices.data(),GL_STATIC_DRAW);
            CheckGpu("Static surface buffers");
        }
    }

    void Resize(int wide, int high)
    {
        if (wide == width && high == height) return;
        if (wide <= 0 || high <= 0) throw std::runtime_error("Invalid surface viewport");
        width = wide;
        height = high;
        api.ActiveTexture(GL_TEXTURE0);
        const auto attach = [&](GLuint& texture, GLenum attachment, GLint format, GLenum componentsType, GLenum dataType) {
            if (!texture) texture = NewTexture();
            glBindTexture(GL_TEXTURE_2D,texture);
            glTexImage2D(GL_TEXTURE_2D,0,format,wide,high,0,componentsType,dataType,nullptr);
            api.FramebufferTexture2D(GL_FRAMEBUFFER,attachment,GL_TEXTURE_2D,texture,0);
        };
        attach(colour,GL_COLOR_ATTACHMENT0,GL_SRGB8_ALPHA8,GL_RGBA,GL_UNSIGNED_BYTE);
        attach(dense,GL_COLOR_ATTACHMENT1,GL_R16UI,GL_RED_INTEGER,GL_UNSIGNED_SHORT);
        api.BindRenderbuffer(GL_RENDERBUFFER,depth);
        api.RenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH24_STENCIL8,width,height);
        api.FramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_RENDERBUFFER,depth);
        if (api.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            throw std::runtime_error("Incomplete map framebuffer");
    }

    void Bind(const Binding& binding, GLenum type, GLuint texture)
    {
        api.ActiveTexture(GL_TEXTURE0 + binding.unit);
        glBindTexture(type, texture);
        api.BindSampler(binding.unit,binding.sampler);
    }
};

Device::Device() : state_(std::make_unique<State>()) {}
Device::~Device() = default;

void Device::Prepare(Reader& reader, int width, int height, std::span<const std::uint16_t> indices)
{
    auto& gpu = *state_;
    if (gpu.sealed || gpu.raster || std::size_t(width)*height != indices.size())
        throw std::runtime_error("Invalid graphics preparation");
    gpu.api.ActiveTexture(GL_TEXTURE0);
    gpu.raster = gpu.NewTexture();
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    glTexImage2D(GL_TEXTURE_2D,0,GL_R16UI,width,height,0,GL_RED_INTEGER,GL_UNSIGNED_SHORT,indices.data());
    CheckGpu("Surface identities");
    gpu.Images(reader);
    gpu.Programs(reader);
    gpu.api.GenFramebuffers(1,&gpu.framebuffer);
    gpu.api.GenRenderbuffers(1,&gpu.depth);
    gpu.api.GenBuffers(1,&gpu.attributes);
    gpu.api.GenBuffers(1,&gpu.commands);
    for (auto& pending : gpu.hover)
    {
        gpu.api.GenBuffers(1,&pending.buffer);
        gpu.api.BindBuffer(GL_PIXEL_PACK_BUFFER,pending.buffer);
        gpu.api.BufferData(GL_PIXEL_PACK_BUFFER,sizeof(pending.point.dense),nullptr,GL_STREAM_READ);
    }
    gpu.api.BindBuffer(GL_PIXEL_PACK_BUFFER,0);
    gpu.ReadBanks(reader);
    gpu.dynamic.mask = 255;
    gpu.Allocate(gpu.dynamic,false);
    static_assert(sizeof(MapVertex) == sizeof(float)*27);
}

Slice Device::Mesh(Reader& reader)
{
    auto& gpu = *state_;
    if (gpu.sealed) throw std::logic_error("Static GPU geometry is sealed");
    const auto bank = reader.Int();
    if (bank == -1) return {};
    const auto slice = reader.UInt();
    if (bank < 0 || static_cast<std::size_t>(bank) >= gpu.banks.size() || slice >= gpu.banks[bank].slices.size())
        throw std::runtime_error("Invalid static geometry reference");
    return gpu.banks[bank].slices[slice];
}

void Device::RegisterVariants(Slice mesh, std::span<const std::int32_t> cells, std::size_t cellCount)
{
    auto& gpu = *state_;
    if (!mesh.count || cells.empty()) return;
    if (gpu.sealed) throw std::logic_error("Static GPU geometry is sealed");
    const auto& bank = gpu.banks.at(mesh.bank);
    const auto after = std::upper_bound(bank.slices.begin(), bank.slices.end(), mesh.base,
        [](auto base, const Slice& slice) { return base < slice.base; });
    const auto vertices = (after == bank.slices.end() ? bank.vertexCount : after->base) - mesh.base;
    if (!(bank.mask & 2u) || !vertices || vertices % cells.size())
        throw std::runtime_error("Invalid surface variant mesh");
    if (gpu.variantCells.empty()) gpu.variantCells.resize(cellCount);
    const auto stride = static_cast<std::uint32_t>(vertices / cells.size());
    auto first = mesh.base;
    for (const auto cell : cells) {
        if (cell < 0 || static_cast<std::size_t>(cell) >= gpu.variantCells.size())
            throw std::runtime_error("Invalid surface variant cell");
        auto& ranges = gpu.variantCells[cell];
        if (!ranges.empty() && ranges.back().bank == mesh.bank && ranges.back().first + ranges.back().count == first)
            ranges.back().count += stride;
        else
            ranges.push_back({mesh.bank, first, stride});
        first += stride;
    }
}

void Device::ApplyVariants(std::span<const std::uint8_t> previous, std::span<const std::uint8_t> next)
{
    auto& gpu = *state_;
    if (gpu.variantCells.empty()) return;
    if ((!previous.empty() && previous.size() != gpu.variantCells.size())
        || (!next.empty() && next.size() != gpu.variantCells.size()))
        throw std::runtime_error("Surface variant layout does not match the map");
    struct Change { std::uint32_t first, count; float offset; };
    std::vector<std::vector<Change>> changes(gpu.banks.size());
    for (std::size_t cell = 1; cell < gpu.variantCells.size(); ++cell) {
        const int before = previous.empty() ? 0 : previous[cell];
        const int after = next.empty() ? 0 : next[cell];
        if (before == after) continue;
        for (const auto& range : gpu.variantCells[cell])
            changes[range.bank].push_back({range.first, range.count, static_cast<float>(after - before) * 0.5f});
    }
    for (std::size_t index = 0; index < changes.size(); ++index) {
        if (changes[index].empty()) continue;
        const auto& bank = gpu.banks[index];
        std::size_t stride = 0;
        for (unsigned slot = 0; slot < components.size(); ++slot)
            if (bank.mask & (1u << slot)) stride += components[slot];
        auto first = bank.vertexCount;
        std::uint32_t end = 0;
        for (const auto& change : changes[index]) {
            first = std::min(first, change.first);
            end = std::max(end, change.first + change.count);
        }
        gpu.api.BindBuffer(GL_ARRAY_BUFFER, bank.vertices);
        auto* vertices = static_cast<float*>(gpu.api.MapBufferRange(GL_ARRAY_BUFFER,
            static_cast<GLintptr>(first * stride * sizeof(float)),
            static_cast<GLsizeiptr>((end - first) * stride * sizeof(float)), GL_MAP_READ_BIT | GL_MAP_WRITE_BIT));
        if (!vertices) throw std::runtime_error("Could not map surface variant vertices");
        for (const auto& change : changes[index])
            for (auto vertex = change.first; vertex < change.first + change.count; ++vertex)
                vertices[(vertex - first) * stride + components[0]] += change.offset;
        if (!gpu.api.UnmapBuffer(GL_ARRAY_BUFFER)) throw std::runtime_error("Surface variant upload failed");
    }
}

void Device::Seal()
{
    auto& gpu = *state_;
    for (auto& bank : gpu.banks) std::vector<Slice>().swap(bank.slices);
    gpu.api.BindVertexArray(0);
    gpu.sealed = true;
    std::clog << "DILLEN_GL_GEOMETRY banks=" << gpu.banks.size() << '\n';
}

TileTexture Device::Tile(int index) const
{
    const auto found = state_->tiles.find(index);
    if (found == state_->tiles.end()) throw std::runtime_error("No terrain texture for tile " + std::to_string(index));
    return found->second;
}

void Device::Begin(const SurfaceView& view, float time, int width, int height)
{
    auto& gpu = *state_;
    if (!gpu.sealed) throw std::logic_error("Incomplete graphics preparation");
    gpu.calls = 0;
    gpu.view = view;
    gpu.time = time;
    gpu.api.BindFramebuffer(GL_FRAMEBUFFER,gpu.framebuffer);
    gpu.Resize(width,height);
    glViewport(0,0,width,height);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LEQUAL);
    glStencilMask(0xff);
    glDisable(GL_FRAMEBUFFER_SRGB);
    const GLenum attachments[]{GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1};
    gpu.api.DrawBuffers(2,attachments);
    const GLfloat background[]{0.08f,0.10f,0.13f,1.f};
    const GLuint vacant[]{0,0,0,0};
    gpu.api.ClearBufferfv(GL_COLOR,0,background);
    gpu.api.ClearBufferuiv(GL_COLOR,1,vacant);
    glClear(GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT);
    glEnable(GL_FRAMEBUFFER_SRGB);
    gpu.api.ActiveTexture(GL_TEXTURE0+identityUnit);
    glBindTexture(GL_TEXTURE_2D,gpu.raster);
    gpu.api.BindSampler(identityUnit,0);
    gpu.api.BindBuffer(GL_DRAW_INDIRECT_BUFFER,gpu.commands);
}

void Device::Present()
{
    auto& gpu = *state_;
    glDisable(GL_FRAMEBUFFER_SRGB);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    gpu.api.UseProgram(0);
    gpu.api.BindVertexArray(0);
    gpu.api.BindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    gpu.api.BlitFramebuffer(0,0,gpu.width,gpu.height,0,0,gpu.width,gpu.height,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    gpu.api.BindFramebuffer(GL_READ_FRAMEBUFFER,0);
    gpu.api.ActiveTexture(GL_TEXTURE0);
    gpu.api.BindSampler(0,0);
    CheckGpu("Map presentation");
}

std::uint32_t Device::Pick(int pixelX, int pixelY)
{
    auto& gpu = *state_;
    if (pixelX < 0 || pixelY < 0 || pixelX >= gpu.width || pixelY >= gpu.height) return 0;
    std::uint16_t dense{};
    gpu.ReadPixel(pixelX,pixelY,&dense);
    return dense;
}

void Device::QueueHover(int pixelX, int pixelY, std::uint64_t revision)
{
    auto& gpu = *state_;
    if (pixelX < 0 || pixelY < 0 || pixelX >= gpu.width || pixelY >= gpu.height) return;
    auto& pending = gpu.hover[gpu.nextHover];
    gpu.nextHover = (gpu.nextHover + 1) % gpu.hover.size();
    gpu.api.BindBuffer(GL_PIXEL_PACK_BUFFER,pending.buffer);
    if (pending.fence)
    {
        gpu.api.DeleteSync(pending.fence);
        gpu.api.BufferData(GL_PIXEL_PACK_BUFFER,sizeof(pending.point.dense),nullptr,GL_STREAM_READ);
    }
    pending.point = {pixelX,pixelY,revision};
    gpu.ReadPixel(pixelX,pixelY,nullptr);
    pending.fence = gpu.api.FenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
    gpu.api.BindBuffer(GL_PIXEL_PACK_BUFFER,0);
    if (!pending.fence) throw std::runtime_error("Could not fence map hover readback");
}

std::optional<HoverResult> Device::PollHover()
{
    auto& gpu = *state_;
    for (std::size_t offset = 0; offset < gpu.hover.size(); ++offset)
    {
        auto& pending = gpu.hover[(gpu.nextHover + offset) % gpu.hover.size()];
        if (!pending.fence) continue;
        const auto status = gpu.api.ClientWaitSync(pending.fence,0,0);
        if (status == GL_TIMEOUT_EXPIRED) return {};
        if (status == GL_WAIT_FAILED) throw std::runtime_error("Could not poll map hover readback");
        gpu.api.DeleteSync(pending.fence);
        pending.fence = nullptr;
        gpu.api.BindBuffer(GL_PIXEL_PACK_BUFFER,pending.buffer);
        gpu.api.GetBufferSubData(GL_PIXEL_PACK_BUFFER,0,sizeof(pending.point.dense),&pending.point.dense);
        gpu.api.BindBuffer(GL_PIXEL_PACK_BUFFER,0);
        return pending.point;
    }
    return {};
}

void Device::Use(std::string_view file, std::string_view technique, int pass, int layer)
{
    auto& gpu = *state_;
    const auto found = gpu.programs.find({Key(file),std::string(technique),pass,layer});
    if (found == gpu.programs.end())
        throw std::runtime_error("Requested effect was not prepared: " + std::string(file) + ":" + std::string(technique));
    auto& program = found->second;
    gpu.active = &program;
    gpu.api.UseProgram(program.id);
    const GLenum attachments[]{GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1};
    gpu.api.DrawBuffers(program.identity ? 2 : 1,attachments);
    if (program.depth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    glDepthMask(program.write ? GL_TRUE : GL_FALSE);
    if (program.blend)
    {
        glEnable(GL_BLEND);
        glBlendFunc(program.src,program.dst);
    }
    else glDisable(GL_BLEND);
    if (program.stencil)
    {
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(GL_EQUAL,program.ref,255);
        glStencilOp(GL_KEEP,GL_KEEP,GL_INCR);
    }
    else glDisable(GL_STENCIL_TEST);
    for (const auto& binding : program.bindings)
    {
        const auto texture = gpu.pictures.find(binding.path);
        if (texture != gpu.pictures.end()) gpu.Bind(binding,GL_TEXTURE_2D,texture->second.texture);
    }
    Set("dillen_map_parameters",gpu.view.dillen_map_parameters);
    Set("dillen_camera_eye",gpu.view.dillen_camera_eye);
    Set("dillen_vp",gpu.view.dillen_vp);
    Set("dillen_legacy_inverse",gpu.view.dillen_legacy_inverse);
    Set("dillen_legacy_projection_scale",gpu.view.dillen_legacy_projection_scale);
    Set("fx_map_view",gpu.view.fx_map_view);
    Set("fx_map_projection",gpu.view.fx_map_projection);
    Set("fx_map_time",gpu.time);
    Set("dillen_copy_shift",0.f);
}

void Device::Set(std::string_view fxName, float value)
{
    const auto& locations = state_->active->locations;
    const auto found = locations.find(fxName);
    if (found != locations.end() && found->second >= 0) state_->api.Uniform1f(found->second,value);
}

void Device::Set(std::string_view fxName, std::span<const float> value)
{
    const auto& locations = state_->active->locations;
    const auto found = locations.find(fxName);
    if (found == locations.end() || found->second < 0) return;
    const auto slot = found->second;
    auto& api = state_->api;
    switch (value.size())
    {
    case 2: api.Uniform2fv(slot,1,value.data()); break;
    case 3: api.Uniform3fv(slot,1,value.data()); break;
    case 4: api.Uniform4fv(slot,1,value.data()); break;
    case 16: api.UniformMatrix4fv(slot,1,GL_FALSE,value.data()); break;
    default: throw std::runtime_error("Unsupported FX uniform rank");
    }
}

void Device::Texture(std::string_view fxName, std::string_view path)
{
    auto& gpu = *state_;
    for (const auto& binding : gpu.active->bindings)
    {
        if (binding.variable != fxName && binding.name != fxName && binding.original != fxName) continue;
        const auto found = gpu.pictures.find(Key(path));
        if (found == gpu.pictures.end()) throw std::runtime_error("Texture not prepared: " + std::string(path));
        gpu.Bind(binding, GL_TEXTURE_2D, found->second.texture);
    }
}

void Device::BindTile(std::uint32_t texture)
{
    auto& gpu = *state_;
    for (const auto& binding : gpu.active->bindings)
        if (binding.variable == "tex1" || binding.name == "QuadIndexTexture")
            gpu.Bind(binding, GL_TEXTURE_2D_ARRAY,texture);
}

void Device::Update(std::string_view path, int width, int height, std::span<const std::uint8_t> pixels)
{
    auto& gpu = *state_;
    const auto size = std::size_t(width)*height;
    if (!size || (pixels.size() != size && pixels.size() != size*4))
        throw std::runtime_error("Invalid surface lookup dimensions");
    auto& texture = gpu.pictures[Key(path)];
    if (!texture.texture) texture.texture = gpu.NewTexture();
    glBindTexture(GL_TEXTURE_2D,texture.texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    const auto format = pixels.size() == size ? GL_RED : GL_RGBA;
    if (texture.width != width || texture.height != height)
    {
        texture.width = width;
        texture.height = height;
        glTexImage2D(GL_TEXTURE_2D,0,format == GL_RED ? GL_R8 : GL_RGBA8,width,height,0,format,GL_UNSIGNED_BYTE,pixels.data());
        if (format == GL_RED)
        {
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_G,GL_RED);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_B,GL_RED);
        }
    }
    else glTexSubImage2D(GL_TEXTURE_2D,0,0,0,width,height,format,GL_UNSIGNED_BYTE,pixels.data());
}

void Device::UpdatePixel(std::string_view path, std::uint32_t index, std::span<const std::uint8_t> pixels)
{
    if (!index) return;
    const auto& texture = state_->pictures.at(Key(path));
    const auto size = std::size_t(texture.width) * texture.height;
    if (pixels.size() != size*4 || index >= size) throw std::runtime_error("Invalid surface lookup index");
    glBindTexture(GL_TEXTURE_2D,texture.texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT,1);
    glTexSubImage2D(GL_TEXTURE_2D,0,index % texture.width,index / texture.width,1,1,
                    GL_RGBA,GL_UNSIGNED_BYTE,pixels.data()+4*index);
}

void Device::BeginVisibility()
{
    state_->runs.clear();
    state_->draws.clear();
    state_->instanceData.clear();
}

BatchRange Device::Stage(std::span<const SliceInstance> instances)
{
    auto& gpu = *state_;
    const auto first = gpu.runs.size();
    for (const auto& instance : instances)
    {
        const auto& mesh = instance.mesh;
        if (!mesh.count) continue;
        if (gpu.runs.size() == first || gpu.runs.back().bank != mesh.bank)
            gpu.runs.push_back({mesh.bank,gpu.draws.size()*sizeof(Draw),0});
        ++gpu.runs.back().count;
        gpu.draws.push_back({mesh.count,1,mesh.first,mesh.base,static_cast<GLuint>(gpu.instanceData.size())});
        gpu.instanceData.push_back({instance.tile,instance.rect,instance.shift});
    }
    return {first,gpu.runs.size()-first};
}

void Device::UploadVisibility()
{
    auto& gpu = *state_;
    if (gpu.draws.empty()) return;
    gpu.api.BindBuffer(GL_ARRAY_BUFFER,gpu.attributes);
    gpu.api.BufferData(GL_ARRAY_BUFFER,gpu.instanceData.size()*sizeof(Attributes),gpu.instanceData.data(),GL_DYNAMIC_DRAW);
    gpu.api.BindBuffer(GL_DRAW_INDIRECT_BUFFER,gpu.commands);
    gpu.api.BufferData(GL_DRAW_INDIRECT_BUFFER,gpu.draws.size()*sizeof(Draw),gpu.draws.data(),GL_DYNAMIC_DRAW);
}

void Device::Batch(BatchRange range)
{
    auto& gpu = *state_;
    for (std::size_t index = range.first; index < range.first + range.count; ++index)
    {
        const auto& run = gpu.runs.at(index);
        gpu.api.BindVertexArray(gpu.banks.at(run.bank).vao);
        gpu.api.MultiDrawElementsIndirect(GL_TRIANGLES,GL_UNSIGNED_INT,reinterpret_cast<const void*>(run.offset),run.count,0);
        ++gpu.calls;
    }
}

void Device::Dynamic(std::span<const MapVertex> vertices, std::span<const std::uint32_t> indices)
{
    if (indices.empty() || vertices.empty()) return;
    auto& gpu = *state_;
    gpu.api.BindVertexArray(gpu.dynamic.vao);
    gpu.api.BindBuffer(GL_ARRAY_BUFFER,gpu.dynamic.vertices);
    gpu.api.BufferData(GL_ARRAY_BUFFER,vertices.size_bytes(),vertices.data(),GL_STREAM_DRAW);
    gpu.api.BufferData(GL_ELEMENT_ARRAY_BUFFER,indices.size_bytes(),indices.data(),GL_STREAM_DRAW);
    glDrawElements(GL_TRIANGLES,static_cast<GLsizei>(indices.size()),GL_UNSIGNED_INT,nullptr);
    ++gpu.calls;
}

std::pair<int,int> Device::Dimensions(std::string_view path) const
{
    const auto found = state_->pictures.find(Key(path));
    if (found == state_->pictures.end()) return {};
    return {found->second.width,found->second.height};
}

std::size_t Device::DrawCalls() const { return state_->calls; }

}
