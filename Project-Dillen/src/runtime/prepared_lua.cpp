#include "prepared_lua.hpp"
#include "worker_pool.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

extern "C" {
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}

namespace dillen::runtime {
namespace {

using kernel::MechanismValue;
using kernel::MechanismValueKind;
using Modules = std::map<std::string, std::string>;
using Charge = kernel::PreparedScriptLibrary::Charge;

constexpr std::size_t BootstrapLimit = 32 * 1024 * 1024;
constexpr std::size_t CallLimit = 8 * 1024 * 1024;
constexpr std::size_t CallWork = 2000000;
constexpr std::size_t MaxLanes = 6;
constexpr std::size_t MaxMapFrames = 64;
constexpr std::size_t MaxStringBytes = 2 * 1024 * 1024;
constexpr std::size_t MaxElements = 65536;
constexpr int MaxDepth = 48;
constexpr int HookStep = 64;
constexpr double ExactInteger = 9007199254740991.0;
constexpr const char* Chunks = "dillen.chunks";
constexpr const char* Exports = "dillen.exports";
constexpr const char* Loaded = "dillen.loaded";
constexpr const char* ListMarker = "dillen.list";

struct ArenaRelease
{
    bool tracked = false;

    void operator()(std::byte* base) const noexcept
    {
#ifdef _WIN32
        if (tracked)
        {
            VirtualFree(base, 0, MEM_RELEASE);
            return;
        }
#endif
        delete[] base;
    }
};

using ArenaMemory = std::unique_ptr<std::byte[], ArenaRelease>;

ArenaMemory AllocateArena(std::size_t capacity)
{
#ifdef _WIN32
    if (!std::getenv("DILLEN_LUA_FULL_RESTORE"))
        if (void* pages = VirtualAlloc(nullptr, capacity, MEM_COMMIT | MEM_RESERVE | MEM_WRITE_WATCH, PAGE_READWRITE))
            return ArenaMemory(static_cast<std::byte*>(pages), ArenaRelease{true});
#endif
    return ArenaMemory(new std::byte[capacity]);
}

struct Arena
{
    explicit Arena(std::size_t bootstrap) : memory(AllocateArena(bootstrap + CallLimit)), limit(bootstrap) {}

    ArenaMemory memory;
    std::size_t used = 0;
    std::size_t limit;
    std::size_t work = 0;
    std::size_t maxWork = 8000000;
    bool stopped = false;
    bool denied = false;
    bool memoryExhausted = false;
    const Charge* charge = nullptr;
    std::uint32_t random = 1;
    bool sealed = false;
    std::size_t notices = 0;
    std::array<char, 96> origin{};
    std::array<char, 384> reason{};
#ifdef _WIN32
    std::vector<void*> written;
    DWORD pageSize = 0;
#endif

    void Seal()
    {
        sealed = true;
#ifdef _WIN32
        if (!memory.get_deleter().tracked) return;
        SYSTEM_INFO system{};
        GetSystemInfo(&system);
        pageSize = system.dwPageSize;
        if (pageSize && ResetWriteWatch(memory.get(), used) == 0)
            written.resize((used + pageSize - 1) / pageSize);
#endif
    }

    std::size_t RestoreImage(const std::vector<std::byte>& image) noexcept
    {
#ifdef _WIN32
        if (!written.empty())
        {
            ULONG_PTR count = written.size();
            DWORD granularity = 0;
            if (GetWriteWatch(0, memory.get(), image.size(), written.data(), &count, &granularity) == 0
                && granularity == pageSize && count <= written.size())
            {
                if (!count) return 0;
                std::size_t restored = 0;
                ULONG_PTR index = 0;
                for (; index < count; ++index)
                {
                    const auto offset = reinterpret_cast<std::uintptr_t>(written[index])
                        - reinterpret_cast<std::uintptr_t>(memory.get());
                    if (offset >= image.size() || offset % granularity) break;
                    const auto length = std::min<std::size_t>(granularity, image.size() - offset);
                    std::memcpy(memory.get() + offset, image.data() + offset, length);
                    restored += length;
                }
                if (index == count && ResetWriteWatch(memory.get(), image.size()) == 0) return restored;
            }
            written.clear();
        }
#endif
        std::memcpy(memory.get(), image.data(), image.size());
        return image.size();
    }

    static void* Allocate(void* context, void* pointer, std::size_t previous, std::size_t size) noexcept
    {
        auto& arena = *static_cast<Arena*>(context);
        if (!size) return nullptr;
        if (size <= previous && pointer) return pointer;
        constexpr auto align = alignof(std::max_align_t);
        const auto start = (arena.used + align - 1) & ~(align - 1);
        if (start > arena.limit || size > arena.limit - start)
        {
            if (!arena.stopped) arena.memoryExhausted = true;
            arena.stopped = true;
            return nullptr;
        }
        auto* data = arena.memory.get() + start;
        if (pointer) std::memcpy(data, pointer, previous);
        arena.used = start + size;
        return data;
    }

    static Arena& From(lua_State* state)
    {
        void* context = nullptr;
        lua_getallocf(state, &context);
        return *static_cast<Arena*>(context);
    }

    bool Spend(std::size_t amount)
    {
        if (stopped || amount > maxWork - work)
        {
            stopped = true;
            return false;
        }
        if (charge && !(*charge)(amount))
        {
            denied = true;
            stopped = true;
            return false;
        }
        work += amount;
        return true;
    }

    static void Hook(lua_State* state, lua_Debug*)
    {
        if (!From(state).Spend(HookStep))
        {
            lua_sethook(state, Hook, LUA_MASKCOUNT, 1);
            luaL_error(state, "Lua instruction quota exceeded");
        }
    }
};

int Diagnostic(lua_State* state)
{
    auto& arena = Arena::From(state);
    if (!arena.sealed) return luaL_error(state, "policy diagnostics require an invocation");
    luaL_checktype(state, 1, LUA_TSTRING);
    luaL_checktype(state, 2, LUA_TSTRING);
    if (!arena.Spend(8)) return luaL_error(state, "diagnostic quota exceeded");
    if (arena.notices++ != 0) return 0;
    const auto copy = [&](int slot, auto& destination) {
        std::size_t bytes = 0;
        const char* text = lua_tolstring(state, slot, &bytes);
        const auto count = std::min(destination.size() - 1, bytes);
        for (std::size_t index = 0; index < count; ++index)
        {
            const auto code = static_cast<unsigned char>(text[index]);
            destination[index] = code < 32 || code == 127 ? ' ' : text[index];
        }
        destination[count] = 0;
    };
    copy(1, arena.origin);
    copy(2, arena.reason);
    return 0;
}

std::uint32_t UnsignedWord(lua_State* state, int position)
{
    const auto value = luaL_checknumber(state, position);
    if (!(value >= 0 && value <= 4294967295.0) || std::floor(value) != value)
        luaL_argerror(state, position, "expected an unsigned 32-bit integer");
    return static_cast<std::uint32_t>(value);
}

template<auto Operation>
int WordOperation(lua_State* state)
{
    const auto left = UnsignedWord(state, 1);
    const auto right = UnsignedWord(state, 2);
    lua_pushnumber(state, Operation(left, right));
    return 1;
}

int RandomSeed(lua_State* state)
{
    const auto number = luaL_checknumber(state, 1);
    if (!std::isfinite(number) || std::abs(number) > ExactInteger)
        return luaL_error(state, "unrepresentable Lua random seed");
    Arena::From(state).random = static_cast<std::uint32_t>(static_cast<std::int64_t>(std::nearbyint(number)));
    return 0;
}

int Random(lua_State* state)
{
    auto& seed = Arena::From(state).random;
    seed = seed * 214013U + 2531011U;
    const auto draw = ((seed >> 16) & 32767U) % 32767U;
    const auto fraction = static_cast<float>(draw) / 32767.0f;
    const int count = lua_gettop(state);
    if (count > 2) return luaL_error(state, "too many arguments to math.random");
    if (count == 0) lua_pushnumber(state, fraction);
    else
    {
        const auto lower = count == 1 ? 1 : luaL_checkint(state, 1);
        const auto upper = luaL_checkint(state, count);
        if (upper < lower) return luaL_error(state, "empty random interval");
        const auto width = static_cast<float>(static_cast<std::int64_t>(upper) - lower + 1);
        lua_pushnumber(state, std::floor(fraction * width) + static_cast<float>(lower));
    }
    return 1;
}

int List(lua_State* state)
{
    if (!lua_gettop(state)) lua_newtable(state);
    else luaL_checktype(state, 1, LUA_TTABLE);
    lua_settop(state, 1);
    luaL_getmetatable(state, ListMarker);
    lua_setmetatable(state, 1);
    return 1;
}

int Available(lua_State* state)
{
    luaL_checktype(state, 1, LUA_TSTRING);
    lua_getfield(state, LUA_REGISTRYINDEX, Chunks);
    lua_pushvalue(state, 1);
    lua_rawget(state, -2);
    lua_pushboolean(state, lua_isfunction(state, -1));
    return 1;
}

int Require(lua_State* state)
{
    luaL_checktype(state, 1, LUA_TSTRING);
    lua_settop(state, 1);
    lua_getfield(state, LUA_REGISTRYINDEX, Chunks);
    lua_pushvalue(state, 1);
    lua_rawget(state, 2);
    if (!lua_isfunction(state, 3)) return luaL_error(state, "unmounted module: %s", lua_tostring(state, 1));
    lua_getfield(state, LUA_REGISTRYINDEX, Loaded);
    lua_pushvalue(state, 3);
    lua_rawget(state, 4);
    if (lua_islightuserdata(state, -1)) return luaL_error(state, "circular module: %s", lua_tostring(state, 1));
    if (!lua_isnil(state, -1)) return 1;
    if (Arena::From(state).sealed) return luaL_error(state, "module not initialized: %s", lua_tostring(state, 1));
    lua_pop(state, 1);
    lua_pushvalue(state, 3);
    lua_pushlightuserdata(state, state);
    lua_rawset(state, 4);
    lua_pushvalue(state, 3);
    lua_pushvalue(state, 1);
    lua_call(state, 1, 1);
    if (lua_isnil(state, -1))
    {
        lua_pop(state, 1);
        lua_pushboolean(state, true);
    }
    lua_pushvalue(state, 3);
    lua_pushvalue(state, -2);
    lua_rawset(state, 4);
    return 1;
}

void Install(lua_State* state)
{
    for (const auto open : {luaopen_base, luaopen_table, luaopen_string, luaopen_math})
    {
        lua_pushcfunction(state, open);
        lua_call(state, 0, 0);
    }
    for (const char* key : {"load", "loadstring", "loadfile", "dofile", "getfenv", "setfenv",
        "collectgarbage", "gcinfo", "newproxy", "coroutine", "print"})
    {
        lua_pushnil(state);
        lua_setglobal(state, key);
    }
    lua_getglobal(state, "string");
    lua_pushnil(state);
    lua_setfield(state, -2, "dump");
    lua_pop(state, 1);
    lua_getglobal(state, "math");
    lua_pushcfunction(state, Random);
    lua_setfield(state, -2, "random");
    lua_pushcfunction(state, RandomSeed);
    lua_setfield(state, -2, "randomseed");
    lua_pop(state, 1);
    lua_newtable(state);
    lua_pushliteral(state, "");
    lua_setfield(state, -2, "path");
    lua_setglobal(state, "package");
    luaL_newmetatable(state, ListMarker);
    lua_pop(state, 1);
    lua_newtable(state);
    lua_pushcfunction(state, List);
    lua_setfield(state, -2, "list");
    lua_pushcfunction(state, Available);
    lua_setfield(state, -2, "available");
    lua_pushcfunction(state, WordOperation<[](std::uint32_t left, std::uint32_t right) { return left ^ right; }>);
    lua_setfield(state, -2, "xor32");
    lua_pushcfunction(state, WordOperation<[](std::uint32_t left, std::uint32_t right) { return left & right; }>);
    lua_setfield(state, -2, "and32");
    lua_pushcfunction(state, WordOperation<[](std::uint32_t left, std::uint32_t right) { return left * right; }>);
    lua_setfield(state, -2, "mul32");
    lua_setglobal(state, "script");
    lua_pushcfunction(state, Diagnostic);
    lua_setglobal(state, "dillen_diagnostic");
    lua_pushcfunction(state, Require);
    lua_setglobal(state, "require");
    for (const char* key : {Chunks, Loaded, Exports})
    {
        lua_newtable(state);
        lua_setfield(state, LUA_REGISTRYINDEX, key);
    }
}

struct Module
{
    std::string name;
    std::string alias;
    const std::string* chunk;
};

struct Bootstrap
{
    const std::vector<std::string>& required;
    std::vector<Module> files;
    std::vector<std::string> roots;
    std::size_t count = 0;
};

int Initialize(lua_State* state)
{
    auto& bootstrap = *static_cast<Bootstrap*>(lua_touserdata(state, 1));
    lua_settop(state, 0);
    Install(state);
    lua_getglobal(state, "script");
    lua_createtable(state, static_cast<int>(bootstrap.files.size()), 0);
    int index = 0;
    for (const auto& module : bootstrap.files)
    {
        lua_pushlstring(state, module.name.data(), module.name.size());
        lua_rawseti(state, -2, ++index);
    }
    lua_setfield(state, -2, "modules");
    lua_pop(state, 1);
    lua_getfield(state, LUA_REGISTRYINDEX, Chunks);
    for (const auto& module : bootstrap.files)
    {
        if (luaL_loadbuffer(state, module.chunk->data(), module.chunk->size(), module.name.c_str()) != 0)
            return lua_error(state);
        if (!module.alias.empty())
        {
            lua_pushvalue(state, -1);
            lua_setfield(state, 1, module.alias.c_str());
        }
        lua_setfield(state, 1, module.name.c_str());
    }
    lua_settop(state, 0);
    lua_getfield(state, LUA_REGISTRYINDEX, Exports);
    for (const auto& name : bootstrap.roots)
    {
        lua_pushcfunction(state, Require);
        lua_pushlstring(state, name.data(), name.size());
        lua_call(state, 1, 1);
        if (!lua_istable(state, 2)) return luaL_error(state, "%s must return an export table", name.c_str());
        lua_pushnil(state);
        while (lua_next(state, 2))
        {
            if (lua_type(state, -2) != LUA_TSTRING || !lua_isfunction(state, -1))
                return luaL_error(state, "invalid export in %s", name.c_str());
            lua_pushvalue(state, -2);
            lua_rawget(state, 1);
            if (!lua_isnil(state, -1)) return luaL_error(state, "duplicate export %s", lua_tostring(state, -3));
            lua_pop(state, 1);
            lua_pushvalue(state, -2);
            lua_pushvalue(state, -2);
            lua_rawset(state, 1);
            lua_pop(state, 1);
            ++bootstrap.count;
        }
        lua_pop(state, 1);
    }
    for (const auto& entry : bootstrap.required)
    {
        lua_getfield(state, 1, entry.c_str());
        if (!lua_isfunction(state, -1)) return luaL_error(state, "missing script entry: %s", entry.c_str());
        lua_pop(state, 1);
    }
    return 0;
}

struct Frame
{
    std::string_view entry;
    const MechanismValue& input;
    MechanismValueKind kind;
    MechanismValue& output;
    std::string failure;
    std::array<const void*, MaxDepth> ancestors{};
    std::size_t elements = 0;
    std::size_t bytes = 0;

    void PushText(lua_State* state, const std::string& value)
    {
        if (value.size() > MaxStringBytes - bytes) luaL_error(state, "script string budget exceeded");
        bytes += value.size();
        lua_pushlstring(state, value.data(), value.size());
    }

    void Push(lua_State* state, const MechanismValue& value, int depth)
    {
        if (depth >= MaxDepth || ++elements > MaxElements || !Arena::From(state).Spend(1))
            luaL_error(state, "script argument limit exceeded");
        switch (value.Kind())
        {
        case MechanismValueKind::Boolean: lua_pushboolean(state, std::get<bool>(value.data)); break;
        case MechanismValueKind::Integer:
        {
            const auto number = std::get<std::int64_t>(value.data);
            if (number < -9007199254740991LL || number > 9007199254740991LL)
                luaL_error(state, "script integer is not exact");
            lua_pushnumber(state, static_cast<double>(number));
            break;
        }
        case MechanismValueKind::Decimal:
        {
            const double number = std::get<double>(value.data);
            if (!std::isfinite(number)) luaL_error(state, "non-finite script argument");
            lua_pushnumber(state, number);
            break;
        }
        case MechanismValueKind::String: PushText(state, std::get<std::string>(value.data)); break;
        case MechanismValueKind::List:
        {
            const auto& items = std::get<MechanismValue::List>(value.data);
            if (items.size() > MaxElements - elements) luaL_error(state, "script list too large");
            lua_createtable(state, static_cast<int>(items.size()), 0);
            luaL_getmetatable(state, ListMarker);
            lua_setmetatable(state, -2);
            int index = 0;
            for (const auto& item : items)
            {
                Push(state, item, depth + 1);
                lua_rawseti(state, -2, ++index);
            }
            break;
        }
        case MechanismValueKind::Object:
        {
            const auto& fields = std::get<MechanismValue::Object>(value.data);
            if (fields.size() > MaxElements - elements) luaL_error(state, "script object too large");
            lua_createtable(state, 0, static_cast<int>(fields.size()));
            for (const auto& [key, member] : fields)
            {
                PushText(state, key);
                Push(state, member, depth + 1);
                lua_rawset(state, -3);
            }
            break;
        }
        default: luaL_error(state, "null and world handles are not script arguments");
        }
    }

    std::string Text(lua_State* state, int index)
    {
        std::size_t length = 0;
        const auto* text = lua_tolstring(state, index, &length);
        if (length > MaxStringBytes - bytes) throw std::runtime_error("script result strings too large");
        bytes += length;
        return std::string(text, length);
    }

    MechanismValue Read(lua_State* state, int depth)
    {
        if (depth >= MaxDepth || ++elements > MaxElements || !Arena::From(state).Spend(1))
            throw std::runtime_error("script result limit exceeded");
        switch (lua_type(state, -1))
        {
        case LUA_TBOOLEAN: return MechanismValue(lua_toboolean(state, -1) != 0);
        case LUA_TNUMBER:
        {
            const double number = lua_tonumber(state, -1);
            if (!std::isfinite(number)) throw std::runtime_error("non-finite script result");
            if ((depth || kind != MechanismValueKind::Decimal) && std::trunc(number) == number
                && std::abs(number) <= ExactInteger)
                return MechanismValue(static_cast<std::int64_t>(number));
            return MechanismValue(number);
        }
        case LUA_TSTRING: return MechanismValue(Text(state, -1));
        case LUA_TTABLE: break;
        default: throw std::runtime_error("script returned a non-data value");
        }
        const auto index = lua_gettop(state);
        const auto* table = lua_topointer(state, index);
        if (std::find(ancestors.begin(), ancestors.begin() + depth, table) != ancestors.begin() + depth)
            throw std::runtime_error("cyclic script result");
        ancestors[depth] = table;
        bool list = false;
        if (lua_getmetatable(state, index))
        {
            luaL_getmetatable(state, ListMarker);
            list = lua_rawequal(state, -1, -2) != 0;
            lua_pop(state, 2);
            if (!list) throw std::runtime_error("script result must be plain data");
        }
        const auto length = lua_objlen(state, index);
        if (length > MaxElements - elements) throw std::runtime_error("script result array too large");
        std::size_t count = 0;
        MechanismValue::Object object;
        lua_pushnil(state);
        while (lua_next(state, index))
        {
            if (lua_type(state, -2) == LUA_TNUMBER)
            {
                const double key = lua_tonumber(state, -2);
                if (key < 1 || key > static_cast<double>(length) || std::trunc(key) != key)
                    throw std::runtime_error("script list must be dense and one-based");
                list = true;
                ++count;
            }
            else if (lua_type(state, -2) == LUA_TSTRING && !list)
            {
                auto key = Text(state, -2);
                if (key.empty()) throw std::runtime_error("empty script object key");
                object.emplace(std::move(key), Read(state, depth + 1));
            }
            else throw std::runtime_error("invalid script table key");
            lua_pop(state, 1);
        }
        if (!list) return MechanismValue(std::move(object));
        if (!object.empty() || count != length) throw std::runtime_error("mixed or sparse script list");
        MechanismValue::List items;
        items.reserve(length);
        for (std::size_t item = 1; item <= length; ++item)
        {
            lua_rawgeti(state, index, static_cast<int>(item));
            items.push_back(Read(state, depth + 1));
            lua_pop(state, 1);
        }
        return MechanismValue(std::move(items));
    }

    static int Run(lua_State* state)
    {
        auto& frame = *static_cast<Frame*>(lua_touserdata(state, 1));
        lua_settop(state, 0);
        if (!lua_checkstack(state, 4 * MaxDepth + 16)) return luaL_error(state, "script stack quota exceeded");
        lua_getfield(state, LUA_REGISTRYINDEX, Exports);
        lua_pushlstring(state, frame.entry.data(), frame.entry.size());
        lua_rawget(state, 1);
        if (!lua_isfunction(state, -1)) return luaL_error(state, "unregistered script entry");
        frame.Push(state, frame.input, 0);
        if (lua_istable(state, -1))
        {
            lua_pushliteral(state, "seed");
            lua_rawget(state, -2);
            if (lua_type(state, -1) == LUA_TNUMBER)
            {
                lua_pushcfunction(state, RandomSeed);
                lua_pushvalue(state, -2);
                lua_call(state, 1, 0);
            }
            lua_pop(state, 1);
        }
        lua_call(state, 1, 1);
        try { frame.output = frame.Read(state, 0); }
        catch (const std::exception& error)
        {
            frame.failure = error.what();
        }
        return 0;
    }
};

struct ScalarMemo
{
    std::string key;
    MechanismValue result;
    std::size_t cost = 0;
};

struct SmallCallKey
{
    std::array<char, 512> bytes;
    std::size_t used = 0;

    template <class Number>
    bool NumberPart(Number value)
    {
        if (sizeof(value) > bytes.size() - used) return false;
        std::memcpy(bytes.data() + used, &value, sizeof(value));
        used += sizeof(value);
        return true;
    }

    bool TextPart(std::string_view text)
    {
        if (!NumberPart(text.size()) || text.size() > bytes.size() - used) return false;
        if (!text.empty()) std::memcpy(bytes.data() + used, text.data(), text.size());
        used += text.size();
        return true;
    }

    bool Append(const MechanismValue& value, unsigned depth = 0)
    {
        if (depth > 4 || !NumberPart(value.Kind())) return false;
        switch (value.Kind())
        {
        case MechanismValueKind::Boolean: return NumberPart(std::get<bool>(value.data));
        case MechanismValueKind::Integer: return NumberPart(std::get<std::int64_t>(value.data));
        case MechanismValueKind::Decimal: return NumberPart(std::get<double>(value.data));
        case MechanismValueKind::String: return TextPart(std::get<std::string>(value.data));
        case MechanismValueKind::List:
        {
            const auto& items = std::get<MechanismValue::List>(value.data);
            if (items.size() > 24 || !NumberPart(items.size())) return false;
            for (const auto& item : items)
                if (!Append(item, depth + 1)) return false;
            return true;
        }
        case MechanismValueKind::Object:
        {
            const auto& fields = std::get<MechanismValue::Object>(value.data);
            if (fields.size() > 24 || !NumberPart(fields.size())) return false;
            for (const auto& [name, field] : fields)
                if (!TextPart(name) || !Append(field, depth + 1)) return false;
            return true;
        }
        default: return false;
        }
    }
};

struct Payload
{
    std::size_t elements = 0;
    std::size_t bytes = 0;
};

class LuaInstance
{
public:
    LuaInstance(const Modules& modules, const std::vector<std::string>& required, std::size_t bootstrapBytes)
        : arena_(bootstrapBytes)
    {
        Bootstrap bootstrap{required, {}, {}};
        std::map<std::string, std::size_t> aliases;
        for (const auto& [path, bytes] : modules)
        {
            if (!path.ends_with(".lua") || !bytes.starts_with(LUA_SIGNATURE))
                throw std::runtime_error("Invalid prepared Lua module: " + path);
            auto name = path.substr(0, path.size() - 4);
            auto alias = name.substr(name.find_last_of('/') + 1);
            ++aliases[alias];
            if (name.ends_with(".entry")) bootstrap.roots.push_back(name);
            bootstrap.files.push_back({std::move(name), std::move(alias), &bytes});
        }
        for (auto& module : bootstrap.files)
            if (aliases.at(module.alias) != 1 || module.name == module.alias) module.alias.clear();
        if (bootstrap.roots.empty()) throw std::runtime_error("Mounted Lua content needs an explicit *.entry.lua");
        state_ = lua_newstate(Arena::Allocate, &arena_);
        if (!state_) throw std::bad_alloc();
        lua_gc(state_, LUA_GCSTOP, 0);
        lua_sethook(state_, Arena::Hook, LUA_MASKCOUNT, HookStep);
        if (lua_cpcall(state_, Initialize, &bootstrap) != 0 || arena_.stopped)
            throw std::runtime_error("Lua initialization: " + Error());
        if (!bootstrap.count) throw std::runtime_error("Lua entry modules exported no functions");
        lua_sethook(state_, Arena::Hook, LUA_MASKCOUNT, HookStep);
        image_.assign(arena_.memory.get(), arena_.memory.get() + arena_.used);
        arena_.Seal();
        entries_ = bootstrap.count;
    }

    std::size_t Entries() const noexcept { return entries_; }
    std::size_t ImageBytes() const noexcept { return image_.size(); }

    ~LuaInstance()
    {
        Restore();
        lua_close(state_);
    }

    bool Invoke(std::string_view entry, const MechanismValue& argument, MechanismValueKind kind,
        const Charge& charge, MechanismValue& result, std::string& diagnostic, Payload* payload = nullptr) const
    {
        const std::lock_guard lock(mutex_);
        SmallCallKey buffer;
        std::string_view key;
        ScalarMemo* slot = nullptr;
        if (!payload && kind != MechanismValueKind::List && kind != MechanismValueKind::Object
            && buffer.TextPart(entry) && buffer.NumberPart(kind) && buffer.Append(argument))
        {
            key = std::string_view(buffer.bytes.data(), buffer.used);
            slot = &memo_[std::hash<std::string_view>{}(key) % memo_.size()];
            if (slot->key == key)
            {
                if (!charge(slot->cost))
                {
                    diagnostic = "parent work budget or execution cancelled";
                    return false;
                }
                result = slot->result;
                diagnostic.clear();
                if (trace_) std::fprintf(stderr, "DILLEN_LUA call=%.*s work=%zu bytes=0 cached=yes status=ok\n",
                    static_cast<int>(entry.size()), entry.data(), slot->cost);
                return true;
            }
        }
        const auto restored = Restore();
        arena_.charge = &charge;
        MechanismValue returned;
        Frame frame{entry, argument, kind, returned, {}};
        const auto status = lua_cpcall(state_, Frame::Run, &frame);
        arena_.charge = nullptr;
        if (arena_.notices && (trace_ || reports_ < 16))
        {
            ++reports_;
            std::fprintf(stderr, "DILLEN_LUA_NOTICE call=%.*s count=%zu scope=%s reason=%s%s\n",
                static_cast<int>(entry.size()), entry.data(), arena_.notices, arena_.origin.data(), arena_.reason.data(),
                !trace_ && reports_ == 16 ? " (further notices require DILLEN_LUA_TRACE)" : "");
        }
        if (payload) *payload = {frame.elements, frame.bytes};
        if (arena_.denied) diagnostic = "parent work budget or execution cancelled";
        else if (arena_.memoryExhausted) diagnostic = "Lua memory quota exceeded";
        else if (arena_.stopped) diagnostic = "Lua instruction quota exceeded";
        else if (status != 0) diagnostic = Error();
        else if (!frame.failure.empty()) diagnostic = std::move(frame.failure);
        else if (returned.Kind() != kind) diagnostic = "Lua return type does not match declaration";
        else
        {
            result = std::move(returned);
            diagnostic.clear();
            if (slot && !arena_.notices && frame.bytes <= buffer.bytes.size())
                *slot = ScalarMemo{std::string(key), result, arena_.work};
        }
        if (trace_) std::fprintf(stderr, "DILLEN_LUA call=%.*s work=%zu bytes=%zu restored=%zu status=%s\n",
            static_cast<int>(entry.size()), entry.data(), arena_.work, arena_.used - image_.size(), restored,
            diagnostic.empty() ? "ok" : diagnostic.c_str());
        return diagnostic.empty();
    }

private:
    std::string Error() const
    {
        return lua_type(state_, -1) == LUA_TSTRING ? lua_tostring(state_, -1) : "script failed";
    }

    std::size_t Restore() const
    {
        const auto restored = arena_.RestoreImage(image_);
        arena_.used = image_.size();
        arena_.limit = image_.size() + CallLimit;
        arena_.work = 0;
        arena_.notices = 0;
        arena_.maxWork = CallWork;
        arena_.stopped = false;
        arena_.denied = false;
        arena_.memoryExhausted = false;
        arena_.random = 1;
        return restored;
    }

    mutable std::mutex mutex_;
    mutable std::array<ScalarMemo, 128> memo_;
    mutable Arena arena_;
    mutable std::size_t reports_ = 0;
    std::vector<std::byte> image_;
    lua_State* state_ = nullptr;
    std::size_t entries_ = 0;
    bool trace_ = std::getenv("DILLEN_LUA_TRACE") != nullptr;
};

class LuaProgram final : public kernel::PreparedScriptLibrary
{
public:
    LuaProgram(const Modules& modules, const std::vector<std::string>& required, std::size_t workers)
    {
        instances_.push_back(std::make_unique<LuaInstance>(modules, required, BootstrapLimit));
        const auto& first = *instances_.front();
        const auto bootstrap = std::min(BootstrapLimit, first.ImageBytes() + 1024 * 1024);
        const auto capacity = 1 + (96 * 1024 * 1024) / (bootstrap + CallLimit + first.ImageBytes());
        const auto count = std::min({workers, MaxLanes, capacity});
        for (std::size_t index = 1; index < count; ++index)
            instances_.push_back(std::make_unique<LuaInstance>(modules, required, bootstrap));
        if (std::getenv("DILLEN_LUA_TRACE"))
            std::fprintf(stderr, "DILLEN_LUA ready modules=%zu entries=%zu image_bytes=%zu lanes=%zu\n",
                modules.size(), first.Entries(), first.ImageBytes(), instances_.size());
    }

    bool Invoke(std::string_view entry, const MechanismValue& argument, MechanismValueKind kind,
        const Charge& charge, MechanismValue& result, std::string& diagnostic) const override
    {
        return instances_.front()->Invoke(entry, argument, kind, charge, result, diagnostic);
    }

    bool InvokeIndexed(std::string_view entry, const MechanismValue::Object& frames, MechanismValueKind kind,
        const kernel::WorkerPool* workers, std::uint64_t remaining, const Charge& charge,
        MechanismValue& result, std::string& diagnostic) const override
    {
        if (frames.size() > MaxMapFrames)
        {
            diagnostic = "Lua argument map exceeds its frame limit";
            return false;
        }
        struct Item
        {
            const MechanismValue::Object::value_type* source = nullptr;
            MechanismValue output;
            std::size_t work = 0;
            Payload payload;
            std::string error;
            bool success = false;
        };
        const auto lanes = workers && !kernel::WorkerPool::InsideTask()
            ? std::min(instances_.size(), workers->Threads()) : std::size_t{1};
        MechanismValue::Object indexed;
        Payload total;
        auto next = frames.begin();
        while (next != frames.end())
        {
            std::array<Item, MaxLanes> batch;
            const auto admitted = std::max<std::size_t>(1, std::min(lanes, static_cast<std::size_t>(remaining / CallWork)));
            std::size_t count = 0;
            while (count < admitted && next != frames.end())
            {
                batch[count++].source = &*next;
                ++next;
            }
            const auto run = [&](std::size_t lane) {
                auto& item = batch[lane];
                const auto account = [&](std::size_t amount) {
                    item.work += amount;
                    return count != 1 || (charge(amount) && item.work <= remaining);
                };
                item.success = instances_[lane]->Invoke(entry, item.source->second, kind, account,
                    item.output, item.error, &item.payload);
            };
            if (count > 1) workers->ParallelFor(count, run);
            else run(0);
            for (std::size_t index = 0; index < count; ++index)
            {
                auto& item = batch[index];
                if (count > 1 && !charge(item.work))
                {
                    diagnostic = "parent work budget or execution cancelled";
                    return false;
                }
                if (!item.success)
                {
                    diagnostic = "key " + item.source->first + ": " + item.error;
                    return false;
                }
                remaining -= item.work;
                total.elements += item.payload.elements;
                total.bytes += item.payload.bytes;
                if (total.elements > 16 * MaxElements || total.bytes > 16 * MaxStringBytes)
                {
                    diagnostic = "Lua map payload exceeds its aggregate limit";
                    return false;
                }
                indexed.emplace(item.source->first, std::move(item.output));
            }
        }
        diagnostic.clear();
        result = MechanismValue(std::move(indexed));
        return true;
    }

private:
    std::vector<std::unique_ptr<LuaInstance>> instances_;
};

}

std::shared_ptr<const kernel::PreparedScriptLibrary> PrepareLua(
    const Modules& modules, const std::vector<std::string>& requiredEntries, std::size_t workers)
{
    if (modules.empty() && requiredEntries.empty()) return {};
    return std::make_shared<const LuaProgram>(modules, requiredEntries, workers);
}

}
