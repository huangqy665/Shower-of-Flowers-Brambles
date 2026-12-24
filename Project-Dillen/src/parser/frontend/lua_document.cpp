#include "lua_document.hpp"

#include <memory>
#include <utility>

extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include "language_ids.hpp"

namespace dillen::frontend {
namespace {

int WriteChunk(lua_State*, const void* bytes, std::size_t count, void* output) noexcept
{
    auto& chunk = *static_cast<std::string*>(output);
    if (count > 16 * 1024 * 1024 - chunk.size()) return 1;
    try { chunk.append(static_cast<const char*>(bytes), count); }
    catch (...) { return 1; }
    return 0;
}

bool ParseLua(std::shared_ptr<const parser::SourceBuffer> source,
    parser::DiagnosticBag& diagnostics, parser::ParseArtifact& artifact)
{
    if (!source) return false;
    auto bytes = source->Bytes();
    if (bytes.substr(0, 3) == "\xEF\xBB\xBF") bytes.remove_prefix(3);
    const auto path = "@" + std::string(source->VirtualPath());
    if (bytes.size() > 4 * 1024 * 1024 || bytes.find('\0') != std::string_view::npos
        || (!bytes.empty() && bytes.front() == LUA_SIGNATURE[0]))
    {
        diagnostics.Error("frontend.lua_source", path + ": expected Lua text up to 4 MiB");
        return false;
    }
    std::unique_ptr<lua_State, decltype(&lua_close)> compiler(luaL_newstate(), lua_close);
    if (!compiler) throw std::bad_alloc();
    if (luaL_loadbuffer(compiler.get(), bytes.data(), bytes.size(), path.c_str()) != 0)
    {
        const char* message = lua_tostring(compiler.get(), -1);
        diagnostics.Error("frontend.lua_syntax", message ? message : path + ": compilation failed");
        return false;
    }
    LuaDocument document;
    if (lua_dump(compiler.get(), WriteChunk, &document.bytecode) != 0)
    {
        diagnostics.Error("frontend.lua_chunk", path + ": unable to store compiled module");
        return false;
    }
    artifact.type = authoring::kLuaDocumentType;
    artifact.value = std::move(document);
    return true;
}

}

bool RegisterLuaFrontend(parser::TemplateRegistry& templates, parser::ParserRegistry& parsers)
{
    parser::FileTemplate file;
    file.id = 0x44494C4C454E3013ULL;
    file.name = "dillen_lua_source";
    file.pattern = "**/*.lua";
    file.parser = authoring::kLuaParser;
    file.dialect = authoring::kDillenAuthoringDialect;
    file.priority = 1000;
    parser::ParserDescriptor descriptor;
    descriptor.id = file.parser;
    descriptor.name = file.name;
    descriptor.inputDialect = file.dialect;
    descriptor.outputType = authoring::kLuaDocumentType;
    descriptor.schemaVersion = 1;
    descriptor.parseSource = ParseLua;
    return templates.Register(std::move(file)) && parsers.Register(std::move(descriptor));
}

}
