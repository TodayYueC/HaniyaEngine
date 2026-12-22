#include "ContentBindings.hpp"
#include <haniya/base/Digest.hpp>
#include <haniya/world/Random.hpp>
#include <set>

namespace haniya::gameapi {
namespace {
using Json = nlohmann::json;

constexpr const char* kExprTag = "__haniya_gen_expr";
constexpr const char* kValueMeta = "haniya.content.Value";

struct WrappedValue {
    std::shared_ptr<const content::Value> value;
};

int valueGc(lua_State* L) {
    static_cast<WrappedValue*>(lua_touserdata(L, 1))->~WrappedValue();
    return 0;
}

void pushWrappedValue(lua_State* L, std::shared_ptr<const content::Value> value) {
    auto* slot = static_cast<WrappedValue*>(lua_newuserdatauv(L, sizeof(WrappedValue), 0));
    new (slot) WrappedValue{std::move(value)};
    if (luaL_newmetatable(L, kValueMeta)) {
        lua_pushcfunction(L, valueGc);
        lua_setfield(L, -2, "__gc");
    }
    lua_setmetatable(L, -2);
}

const content::Value* checkWrappedValue(lua_State* L, int index) {
    auto* slot = static_cast<WrappedValue*>(luaL_testudata(L, index, kValueMeta));
    return slot ? slot->value.get() : nullptr;
}

// ---------- Audit traps and isolated _ENV ---------------------------------------------------

int auditTrapCall(lua_State* L) {
    const char* name = lua_tostring(L, lua_upvalueindex(1));
    const char* category = lua_tostring(L, lua_upvalueindex(2));
    auto* vm = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(3)));
    vm->failureCode = ErrorCode::Undeclared;
    luaL_where(L, 1);
    lua_pushfstring(L, "access to %s (%s) is forbidden in deterministic generators; declare inputs or use dynamic",
                    category, name);
    lua_concat(L, 2);
    return lua_error(L);
}

int auditTrapIndex(lua_State* L) {
    const char* root = lua_tostring(L, lua_upvalueindex(1));
    const char* category = lua_tostring(L, lua_upvalueindex(2));
    auto* vm = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(3)));
    const char* field = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "?";
    const std::string full = std::string(root) + "." + field;
    vm->failureCode = ErrorCode::Undeclared;
    luaL_where(L, 1);
    lua_pushfstring(L, "access to %s (%s) is forbidden in deterministic generators; declare inputs or use dynamic",
                    category, full.c_str());
    lua_concat(L, 2);
    return lua_error(L);
}

void pushAuditTrapTable(lua_State* L, Vm& vm, const char* root, const char* category) {
    lua_newtable(L);
    lua_newtable(L);
    lua_pushstring(L, root);
    lua_pushstring(L, category);
    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, auditTrapIndex, 3);
    lua_setfield(L, -2, "__index");
    lua_pushstring(L, root);
    lua_pushstring(L, category);
    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, auditTrapCall, 3);
    lua_setfield(L, -2, "__call");
    lua_setmetatable(L, -2);
}

void pushAuditTrapFn(lua_State* L, Vm& vm, const char* name, const char* category) {
    lua_pushstring(L, name);
    lua_pushstring(L, category);
    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, auditTrapCall, 3);
}

void pushMathProxy(lua_State* L, Vm& vm, int realMathIndex) {
    realMathIndex = lua_absindex(L, realMathIndex);
    lua_newtable(L);
    lua_newtable(L);
    lua_pushvalue(L, realMathIndex);
    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, [](lua_State* L) -> int {
        const char* key = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "";
        auto* v = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(2)));
        if (std::strcmp(key, "random") == 0 || std::strcmp(key, "randomseed") == 0) {
            v->failureCode = ErrorCode::Undeclared;
            luaL_where(L, 1);
            lua_pushfstring(L, "access to nondeterministic random (math.%s) is forbidden in generators; use req:random()", key);
            lua_concat(L, 2);
            return lua_error(L);
        }
        lua_pushvalue(L, 2);
        lua_gettable(L, lua_upvalueindex(1));
        return 1;
    }, 2);
    lua_setfield(L, -2, "__index");
    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, [](lua_State* L) -> int {
        static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1)))->failureCode = ErrorCode::Undeclared;
        luaL_where(L, 1);
        lua_pushstring(L, "cannot mutate math library in generator");
        lua_concat(L, 2);
        return lua_error(L);
    }, 1);
    lua_setfield(L, -2, "__newindex");
    lua_setmetatable(L, -2);
}

int safeTostring(lua_State* L) {
    auto* vm = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1)));
    const int t = lua_type(L, 1);
    if (t == LUA_TTABLE || t == LUA_TFUNCTION || t == LUA_TUSERDATA || t == LUA_TLIGHTUSERDATA || t == LUA_TTHREAD) {
        vm->failureCode = ErrorCode::Undeclared;
        luaL_where(L, 1);
        lua_pushstring(L, "pointer-dependent tostring is forbidden in deterministic generators");
        lua_concat(L, 2);
        return lua_error(L);
    }
    luaL_tolstring(L, 1, nullptr);
    return 1;
}

// Deterministic sorted-key pairs() for audited Lua operators so Lua's per-VM hash seed never leaks.
constexpr const char* kSortedPairs = R"(
return function(t)
    if type(t) ~= "table" then error("pairs expects a table", 2) end
    local keys = {}
    local n = 0
    for k in raw_next, t do
        n = n + 1
        keys[n] = k
    end
    table.sort(keys, function(a, b)
        local ta, tb = type(a), type(b)
        if ta ~= tb then return ta < tb end
        if ta == "boolean" then return (not a) and b end
        return a < b
    end)
    local i = 0
    return function()
        i = i + 1
        local k = keys[i]
        if k == nil then return nil end
        return k, t[k]
    end
end
)";

int buildAuditEnv(Vm& vm) {
    lua_State* L = vm.L;
    lua_newtable(L);  // backing table
    const int back = lua_gettop(L);

    for (const char* name : {"string", "table", "utf8", "ipairs", "select", "tonumber", "type", "error", "assert", "pcall", "xpcall"}) {
        lua_getglobal(L, name);
        lua_setfield(L, back, name);
    }
    lua_getglobal(L, "math");
    pushMathProxy(L, vm, -1);
    lua_setfield(L, back, "math");
    lua_pop(L, 1);

    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, safeTostring, 1);
    lua_setfield(L, back, "tostring");

    // Compile sorted pairs helper using raw next captured privately in its closure env.
    if (luaL_loadbufferx(L, kSortedPairs, std::strlen(kSortedPairs), "=sorted_pairs", "t") != LUA_OK)
        throw std::logic_error("sorted_pairs compile");
    lua_newtable(L);
    lua_getglobal(L, "next");
    lua_setfield(L, -2, "raw_next");
    for (const char* k : {"type", "error", "table"}) {
        lua_getglobal(L, k);
        lua_setfield(L, -2, k);
    }
    lua_setupvalue(L, -2, 1);
    if (lua_pcall(L, 0, 1, 0) != LUA_OK) throw std::logic_error("sorted_pairs init");
    lua_setfield(L, back, "pairs");

    if (vm.gen != LUA_NOREF) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, vm.gen);
        lua_setfield(L, back, "gen");
    }

    // Forbidden trap tables and functions.
    for (auto [name, cat] : {std::pair{"os", "wall clock / OS"}, std::pair{"io", "undeclared file I/O"},
                             std::pair{"debug", "debug introspection"}, std::pair{"package", "module loader"},
                             std::pair{"coroutine", "coroutine runtime"}, std::pair{"ctx", "runtime context"}}) {
        pushAuditTrapTable(L, vm, name, cat);
        lua_setfield(L, back, name);
    }
    for (auto [name, cat] : {std::pair{"dofile", "undeclared file"}, std::pair{"loadfile", "undeclared file"},
                             std::pair{"load", "dynamic code loading"}, std::pair{"require", "undeclared module"},
                             std::pair{"collectgarbage", "runtime GC state"}, std::pair{"next", "nondeterministic table traversal"},
                             std::pair{"tick", "runtime state"}, std::pair{"dt", "runtime state"},
                             std::pair{"time", "wall clock"}, std::pair{"clock", "wall clock"}}) {
        pushAuditTrapFn(L, vm, name, cat);
        lua_setfield(L, back, name);
    }

    // Proxy table wrapping `back` so unknown reads and any global writes raise ErrorCode::Undeclared.
    lua_newtable(L);
    lua_newtable(L);  // metatable
    lua_pushvalue(L, back);
    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, [](lua_State* L) -> int {
        lua_pushvalue(L, 2);
        lua_rawget(L, lua_upvalueindex(1));
        if (!lua_isnil(L, -1)) return 1;
        auto* v = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(2)));
        const char* name = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "?";
        v->failureCode = ErrorCode::Undeclared;
        luaL_where(L, 1);
        lua_pushfstring(L, "undeclared global '%s' in deterministic generator; pass via params or inputs", name);
        lua_concat(L, 2);
        return lua_error(L);
    }, 2);
    lua_setfield(L, -2, "__index");
    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, [](lua_State* L) -> int {
        auto* v = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1)));
        const char* name = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "?";
        v->failureCode = ErrorCode::Undeclared;
        luaL_where(L, 1);
        lua_pushfstring(L, "cannot write global variable '%s' in deterministic generator", name);
        lua_concat(L, 2);
        return lua_error(L);
    }, 1);
    lua_setfield(L, -2, "__newindex");
    lua_setmetatable(L, -2);
    lua_remove(L, back);
    return luaL_ref(L, LUA_REGISTRYINDEX);
}

// ---------- Upvalue audit for Lua operators -------------------------------------------------

struct UpvalueSnap {
    int index{};
    std::string name;
    int type = LUA_TNIL;
    double number{};
    bool boolean{};
    std::string text;
};

void auditFunctionUpvalues(lua_State* L, int fnIndex, Vm& vm, std::vector<UpvalueSnap>* out, int depth) {
    if (depth > 8) throw Failure("operator closure nesting exceeds audit depth 8", ErrorCode::Undeclared);
    fnIndex = lua_absindex(L, fnIndex);
    for (int i = 1;; ++i) {
        const char* name = lua_getupvalue(L, fnIndex, i);
        if (!name) break;
        if (std::strcmp(name, "_ENV") == 0) {
            lua_pop(L, 1);
            continue;
        }
        const int type = lua_type(L, -1);
        if (vm.ctx != LUA_NOREF) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, vm.ctx);
            const bool isCtx = lua_rawequal(L, -1, -2) != 0;
            lua_pop(L, 1);
            if (isCtx) {
                lua_pop(L, 1);
                throw Failure(std::string("operator cannot capture runtime context via '") + name + "'", ErrorCode::Undeclared);
            }
        }
        if (vm.api != LUA_NOREF) {
            lua_rawgeti(L, LUA_REGISTRYINDEX, vm.api);
            const bool isApi = lua_rawequal(L, -1, -2) != 0;
            lua_pop(L, 1);
            if (isApi) {
                lua_pop(L, 1);
                throw Failure(std::string("operator cannot capture api table via '") + name + "'", ErrorCode::Undeclared);
            }
        }
        if (type == LUA_TTABLE || type == LUA_TUSERDATA || type == LUA_TLIGHTUSERDATA || type == LUA_TTHREAD) {
            lua_pop(L, 1);
            throw Failure(std::string("operator cannot capture mutable ") + lua_typename(L, type) +
                          " upvalue '" + name + "'; pass via params or inputs", ErrorCode::Undeclared);
        }
        if (type == LUA_TFUNCTION) {
            auditFunctionUpvalues(L, -1, vm, nullptr, depth + 1);
        } else if (out) {
            UpvalueSnap snap{i, name, type};
            if (type == LUA_TNUMBER) snap.number = lua_tonumber(L, -1);
            else if (type == LUA_TBOOLEAN) snap.boolean = lua_toboolean(L, -1) != 0;
            else if (type == LUA_TSTRING) {
                std::size_t len{};
                const char* s = lua_tolstring(L, -1, &len);
                snap.text.assign(s, len);
            }
            out->push_back(std::move(snap));
        }
        lua_pop(L, 1);
    }
}

Status verifyUpvalues(lua_State* L, int fnIndex, const std::vector<UpvalueSnap>& snaps,
                      const std::string& where, const char* verb) {
    fnIndex = lua_absindex(L, fnIndex);
    for (const auto& s : snaps) {
        const char* name = lua_getupvalue(L, fnIndex, s.index);
        if (!name) return Error{ErrorCode::Undeclared, where, "upvalue missing: " + s.name};
        bool same = lua_type(L, -1) == s.type;
        if (same && s.type == LUA_TNUMBER) same = lua_tonumber(L, -1) == s.number;
        else if (same && s.type == LUA_TBOOLEAN) same = (lua_toboolean(L, -1) != 0) == s.boolean;
        else if (same && s.type == LUA_TSTRING) {
            std::size_t len{};
            const char* p = lua_tolstring(L, -1, &len);
            same = std::string_view(p, len) == s.text;
        }
        lua_pop(L, 1);
        if (!same)
            return Error{ErrorCode::Undeclared, where,
                         std::string("operator ") + verb + " external variable '" + s.name + "'; pass via params or inputs"};
    }
    return {};
}

// ---------- Rings / Mesh / Image parsing helpers --------------------------------------------

constexpr std::size_t maxContourPoints = 2048;  // Of the frozen Lua API only.

std::vector<content::Contour> readRings(lua_State* L, int index, const char* where) {
    index = lua_absindex(L, index);
    if (!lua_istable(L, index)) throw Failure(std::string(where) + " must be an array of contours");
    const auto count = lua_rawlen(L, index);
    if (!count || count > maxContourPoints / 2) throw Failure("invalid contour count");
    std::size_t remaining = maxContourPoints;
    std::vector<content::Contour> rings;
    rings.reserve(count);
    for (std::size_t k = 1; k <= count; ++k) {
        lua_rawgeti(L, index, lua_Integer(k));
        const auto n = lua_rawlen(L, -1);
        if (!lua_istable(L, -1) || n < 6 || (n % 2) != 0 || n / 2 > remaining)
            throw Failure(std::string(where) + "[" + std::to_string(k) + "]: expected finite x,y pairs within point budget");
        remaining -= n / 2;
        auto& ring = rings.emplace_back();
        ring.reserve(n / 2);
        for (std::size_t i = 1; i <= n; i += 2) {
            lua_rawgeti(L, -1, lua_Integer(i));
            lua_rawgeti(L, -2, lua_Integer(i + 1));
            if (lua_type(L, -1) != LUA_TNUMBER || lua_type(L, -2) != LUA_TNUMBER)
                throw Failure(std::string(where) + ": expected numeric coordinates");
            ring.push_back({float(lua_tonumber(L, -2)), float(lua_tonumber(L, -1))});
            lua_pop(L, 2);
        }
        lua_pop(L, 1);
    }
    return rings;
}

std::uint64_t seedOpt(lua_State* L, int index, const char* key, const std::string& where) {
    lua_getfield(L, index, key);
    std::uint64_t out = 0;
    if (!lua_isnil(L, -1)) {
        if (lua_isinteger(L, -1)) {
            const lua_Integer v = lua_tointeger(L, -1);
            if (v < 0) throw Failure(where + "." + key + ": seed must be non-negative");
            out = std::uint64_t(v);
        } else if (lua_type(L, -1) == LUA_TNUMBER) {
            const double v = lua_tonumber(L, -1);
            if (!std::isfinite(v) || v < 0 || v != std::floor(v) || v > 9007199254740992.0)
                throw Failure(where + "." + key + ": expected non-negative integer seed");
            out = std::uint64_t(v);
        } else {
            throw Failure(where + "." + key + ": expected non-negative integer seed");
        }
    }
    lua_pop(L, 1);
    return out;
}

content::Value buildMeshValueFromLua(lua_State* L, int tableIndex) {
    tableIndex = lua_absindex(L, tableIndex);
    if (lua_type(L, tableIndex) != LUA_TTABLE) throw Failure("req:mesh expects a table");
    onlyKeys(L, tableIndex, "mesh", {"positions", "indices", "normals", "uvs", "colors", "tangents", "submeshes"});
    render::MeshData m;
    const auto positions = numbersOpt(L, tableIndex, "positions", "mesh");
    if (positions.empty() || positions.size() % 3 != 0)
        throw Failure("mesh.positions: expected non-empty multiple of 3 numbers");
    const auto n = positions.size() / 3;
    m.positions.reserve(n);
    for (std::size_t i = 0; i < n; ++i)
        m.positions.push_back({float(positions[3*i]), float(positions[3*i+1]), float(positions[3*i+2])});
    auto per = [&](const char* key, std::size_t width) {
        auto values = numbersOpt(L, tableIndex, key, "mesh");
        if (!values.empty() && values.size() != n * width)
            throw Failure(std::string("mesh.") + key + ": expected " + std::to_string(n * width) + " numbers");
        return values;
    };
    const auto normals = per("normals", 3), uvs = per("uvs", 2), colors = per("colors", 4), tangents = per("tangents", 4);
    for (std::size_t i = 0; i < normals.size(); i += 3) m.normals.push_back({float(normals[i]), float(normals[i+1]), float(normals[i+2])});
    for (std::size_t i = 0; i < uvs.size(); i += 2) m.uvs.push_back({float(uvs[i]), float(uvs[i+1])});
    for (std::size_t i = 0; i < colors.size(); i += 4) m.colors.push_back({float(colors[i]), float(colors[i+1]), float(colors[i+2]), float(colors[i+3])});
    for (std::size_t i = 0; i < tangents.size(); i += 4) m.tangents.push_back({float(tangents[i]), float(tangents[i+1]), float(tangents[i+2]), float(tangents[i+3])});
    const auto indices = numbersOpt(L, tableIndex, "indices", "mesh");
    if (indices.empty() || indices.size() % 3 != 0) throw Failure("mesh.indices: expected non-empty multiple of 3");
    m.indices.reserve(indices.size());
    for (std::size_t i = 0; i < indices.size(); ++i) {
        const double v = indices[i];
        if (v < 1 || v > double(n) || v != std::floor(v))
            throw Failure("mesh.indices[" + std::to_string(i + 1) + "]: index out of 1.." + std::to_string(n));
        m.indices.push_back(std::uint32_t(v) - 1);
    }
    std::uint32_t maxSlot = 0;
    lua_getfield(L, tableIndex, "submeshes");
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure("mesh.submeshes: expected array of {first, count, slot}");
        const int list = lua_gettop(L);
        for (lua_Unsigned i = 1; i <= lua_rawlen(L, list); ++i) {
            lua_rawgeti(L, list, lua_Integer(i));
            const auto where = "mesh.submeshes[" + std::to_string(i) + "]";
            if (lua_type(L, -1) != LUA_TTABLE) throw Failure(where + ": expected {first, count, slot}");
            const int item = lua_gettop(L);
            onlyKeys(L, item, where, {"first", "count", "slot"});
            const double first = numberOpt(L, item, "first", 1, where), countVal = numberOpt(L, item, "count", 0, where),
                         slot = numberOpt(L, item, "slot", 1, where);
            if (first < 1 || countVal <= 0 || slot < 1 || slot > double(maxSlots) ||
                first != std::floor(first) || countVal != std::floor(countVal) || slot != std::floor(slot))
                throw Failure(where + ": invalid submesh");
            m.submeshes.push_back({std::uint32_t(first) - 1, std::uint32_t(countVal), std::uint32_t(slot) - 1});
            maxSlot = std::max(maxSlot, std::uint32_t(slot) - 1);
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    if (m.normals.empty()) {
        if (auto err = render::computeNormals(m)) throw Failure(luaPath(*err));
    }
    content::ModelAsset model;
    content::MeshAsset part;
    part.key = "mesh/body";
    part.name = "body";
    part.data = std::move(m);
    for (std::uint32_t s = 0; s <= maxSlot; ++s) {
        part.materials.push_back(s);
        model.materials.push_back({"material/slot" + std::to_string(s), "slot" + std::to_string(s), {}, {}});
    }
    model.meshes.push_back(std::move(part));
    model.nodes.push_back({"node/body", "body", -1, {}, {0}});
    if (auto err = content::normalize(model)) throw Failure(luaPath(*err));
    return content::Value{std::move(model)};
}

content::Value buildImageValueFromLua(lua_State* L, int tableIndex) {
    tableIndex = lua_absindex(L, tableIndex);
    if (lua_type(L, tableIndex) != LUA_TTABLE) throw Failure("req:image expects a table");
    onlyKeys(L, tableIndex, "image", {"width", "height", "usage", "pixels"});
    const double w = numberOpt(L, tableIndex, "width", 0, "image"), h = numberOpt(L, tableIndex, "height", 0, "image");
    if (w < 1 || h < 1 || w > 4096 || h > 4096 || w != std::floor(w) || h != std::floor(h))
        throw Failure("image: width and height must be integers 1..4096");
    const auto usageText = textOpt(L, tableIndex, "usage", "color", "image");
    content::Usage usage = content::Usage::Color;
    if (usageText == "data") usage = content::Usage::Data;
    else if (usageText == "normal") usage = content::Usage::Normal;
    else if (usageText != "color") throw Failure("image.usage: expected 'color', 'data' or 'normal'");
    const auto pixels = numbersOpt(L, tableIndex, "pixels", "image");
    const auto expected = std::size_t(w) * std::size_t(h) * 4;
    if (pixels.size() != expected)
        throw Failure("image.pixels: expected " + std::to_string(expected) + " RGBA channel values");
    content::ImageAsset image;
    image.usage = usage;
    image.sourceFormat = "rgba8";
    image.sourceChannels = 4;
    image.bitDepth = 8;
    image.texture.width = std::uint32_t(w);
    image.texture.height = std::uint32_t(h);
    image.texture.srgb = (usage == content::Usage::Color);
    image.texture.pixels.resize(expected);
    for (std::size_t i = 0; i < expected; ++i) {
        if (pixels[i] < 0 || pixels[i] > 255 || pixels[i] != std::floor(pixels[i]))
            throw Failure("image.pixels[" + std::to_string(i + 1) + "]: expected integer 0..255");
        image.texture.pixels[i] = std::uint8_t(pixels[i]);
        if (i % 4 == 3 && image.texture.pixels[i] < 255) image.alpha = true;
    }
    return content::Value{std::move(image)};
}

void pushValueData(lua_State* L, const content::Value& val) {
    if (const auto* model = std::get_if<content::ModelAsset>(&val)) {
        lua_createtable(L, 0, 10);
        lua_pushstring(L, "model"); lua_setfield(L, -2, "kind");
        if (!model->meshes.empty()) {
            const auto& m = model->meshes[0].data;
            lua_pushinteger(L, lua_Integer(m.positions.size())); lua_setfield(L, -2, "vertices");
            lua_pushinteger(L, lua_Integer(m.indices.size() / 3)); lua_setfield(L, -2, "triangles");
            lua_createtable(L, int(m.positions.size() * 3), 0);
            for (std::size_t i = 0; i < m.positions.size(); ++i) {
                lua_pushnumber(L, m.positions[i].x); lua_rawseti(L, -2, lua_Integer(3*i + 1));
                lua_pushnumber(L, m.positions[i].y); lua_rawseti(L, -2, lua_Integer(3*i + 2));
                lua_pushnumber(L, m.positions[i].z); lua_rawseti(L, -2, lua_Integer(3*i + 3));
            }
            lua_setfield(L, -2, "positions");
            lua_createtable(L, int(m.indices.size()), 0);
            for (std::size_t i = 0; i < m.indices.size(); ++i) {
                lua_pushinteger(L, lua_Integer(m.indices[i] + 1)); lua_rawseti(L, -2, lua_Integer(i + 1));
            }
            lua_setfield(L, -2, "indices");
            if (!m.normals.empty()) {
                lua_createtable(L, int(m.normals.size() * 3), 0);
                for (std::size_t i = 0; i < m.normals.size(); ++i) {
                    lua_pushnumber(L, m.normals[i].x); lua_rawseti(L, -2, lua_Integer(3*i + 1));
                    lua_pushnumber(L, m.normals[i].y); lua_rawseti(L, -2, lua_Integer(3*i + 2));
                    lua_pushnumber(L, m.normals[i].z); lua_rawseti(L, -2, lua_Integer(3*i + 3));
                }
                lua_setfield(L, -2, "normals");
            }
            if (!m.uvs.empty()) {
                lua_createtable(L, int(m.uvs.size() * 2), 0);
                for (std::size_t i = 0; i < m.uvs.size(); ++i) {
                    lua_pushnumber(L, m.uvs[i].x); lua_rawseti(L, -2, lua_Integer(2*i + 1));
                    lua_pushnumber(L, m.uvs[i].y); lua_rawseti(L, -2, lua_Integer(2*i + 2));
                }
                lua_setfield(L, -2, "uvs");
            }
            if (!m.tangents.empty()) {
                lua_createtable(L, int(m.tangents.size() * 4), 0);
                for (std::size_t i = 0; i < m.tangents.size(); ++i) {
                    lua_pushnumber(L, m.tangents[i].x); lua_rawseti(L, -2, lua_Integer(4*i + 1));
                    lua_pushnumber(L, m.tangents[i].y); lua_rawseti(L, -2, lua_Integer(4*i + 2));
                    lua_pushnumber(L, m.tangents[i].z); lua_rawseti(L, -2, lua_Integer(4*i + 3));
                    lua_pushnumber(L, m.tangents[i].w); lua_rawseti(L, -2, lua_Integer(4*i + 4));
                }
                lua_setfield(L, -2, "tangents");
            }
            if (!m.colors.empty()) {
                lua_createtable(L, int(m.colors.size() * 4), 0);
                for (std::size_t i = 0; i < m.colors.size(); ++i) {
                    lua_pushnumber(L, m.colors[i].r); lua_rawseti(L, -2, lua_Integer(4*i + 1));
                    lua_pushnumber(L, m.colors[i].g); lua_rawseti(L, -2, lua_Integer(4*i + 2));
                    lua_pushnumber(L, m.colors[i].b); lua_rawseti(L, -2, lua_Integer(4*i + 3));
                    lua_pushnumber(L, m.colors[i].a); lua_rawseti(L, -2, lua_Integer(4*i + 4));
                }
                lua_setfield(L, -2, "colors");
            }
        }
        return;
    }
    if (const auto* image = std::get_if<content::ImageAsset>(&val)) {
        lua_createtable(L, 0, 5);
        lua_pushstring(L, "image"); lua_setfield(L, -2, "kind");
        lua_pushinteger(L, lua_Integer(image->texture.width)); lua_setfield(L, -2, "width");
        lua_pushinteger(L, lua_Integer(image->texture.height)); lua_setfield(L, -2, "height");
        const auto usage = content::usageName(image->usage);
        lua_pushlstring(L, usage.data(), usage.size()); lua_setfield(L, -2, "usage");
        lua_createtable(L, int(image->texture.pixels.size()), 0);
        for (std::size_t i = 0; i < image->texture.pixels.size(); ++i) {
            lua_pushinteger(L, lua_Integer(image->texture.pixels[i])); lua_rawseti(L, -2, lua_Integer(i + 1));
        }
        lua_setfield(L, -2, "pixels");
        return;
    }
    const auto& profile = std::get<content::ContourSet>(val);
    lua_createtable(L, 0, 3);
    lua_pushstring(L, "profile"); lua_setfield(L, -2, "kind");
    lua_pushboolean(L, profile.closed); lua_setfield(L, -2, "closed");
    lua_createtable(L, int(profile.rings.size()), 0);
    for (std::size_t r = 0; r < profile.rings.size(); ++r) {
        const auto& ring = profile.rings[r];
        lua_createtable(L, int(ring.size() * 2), 0);
        for (std::size_t i = 0; i < ring.size(); ++i) {
            lua_pushnumber(L, ring[i].x); lua_rawseti(L, -2, lua_Integer(2*i + 1));
            lua_pushnumber(L, ring[i].y); lua_rawseti(L, -2, lua_Integer(2*i + 2));
        }
        lua_rawseti(L, -2, lua_Integer(r + 1));
    }
    lua_setfield(L, -2, "rings");
}

// ---------- Fluent immutable api.gen --------------------------------------------------------

bool isExpr(lua_State* L, int index) {
    index = lua_absindex(L, index);
    if (lua_type(L, index) != LUA_TTABLE) return false;
    if (!lua_getmetatable(L, index)) return false;
    lua_getfield(L, -1, kExprTag);
    const bool ok = lua_toboolean(L, -1) != 0;
    lua_pop(L, 2);
    return ok;
}

// Unwrap the backing data table of a frozen expression proxy.
void pushExprData(lua_State* L, int exprIndex) {
    lua_getmetatable(L, exprIndex);
    lua_getfield(L, -1, "__data");
    lua_remove(L, -2);
}

int makeExpr(lua_State* L, Vm& vm, const std::string& opName, int firstArg, int baseExprIndex);

int exprPipeMethod(lua_State* L) {
    auto* vm = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1)));
    const char* fixedOp = lua_tostring(L, lua_upvalueindex(2));
    try {
        if (!isExpr(L, 1)) throw Failure("chained method must be called on a gen expression");
        if (fixedOp) return makeExpr(L, *vm, fixedOp, 2, 1);
        const auto opName = stringAt(L, 2, "operator name");
        return makeExpr(L, *vm, opName, 3, 1);
    } catch (const Failure& f) {
        vm->failureCode = f.code;
        lua_pushstring(L, f.what());
    }
    luaL_where(L, 1);
    lua_insert(L, -2);
    lua_concat(L, 2);
    return lua_error(L);
}

int makeExpr(lua_State* L, Vm& vm, const std::string& opName, int firstArg, int baseExprIndex) {
    const int top = lua_gettop(L);
    lua_createtable(L, 0, 8);
    const int data = lua_gettop(L);
    lua_pushlstring(L, opName.data(), opName.size());
    lua_setfield(L, data, "op");
    const auto loc = luaLocation(L, 1);
    lua_pushlstring(L, loc.data(), loc.size());
    lua_setfield(L, data, "location");

    lua_newtable(L);
    const int inputs = lua_gettop(L);
    lua_Integer inputCount = 0;
    if (baseExprIndex > 0) {
        lua_pushvalue(L, baseExprIndex);
        lua_rawseti(L, inputs, ++inputCount);
    }

    int specTable = 0;
    for (int i = firstArg; i <= top; ++i) {
        if (isExpr(L, i)) {
            lua_pushvalue(L, i);
            lua_rawseti(L, inputs, ++inputCount);
        } else if (lua_type(L, i) == LUA_TSTRING) {
            lua_pushvalue(L, i);
            lua_rawseti(L, inputs, ++inputCount);
        } else if (lua_type(L, i) == LUA_TTABLE && i == top && !specTable) {
            specTable = i;
        } else if (!lua_isnil(L, i)) {
            throw Failure("gen." + opName + ": expected expression inputs and optional spec table");
        }
    }

    lua_newtable(L); const int params = lua_gettop(L);
    lua_newtable(L); const int options = lua_gettop(L);
    lua_newtable(L); const int arrays = lua_gettop(L);
    if (specTable) {
        lua_pushnil(L);
        while (lua_next(L, specTable)) {
            const auto key = stringAt(L, -2, "gen spec key");
            if (key == "rings") {
                lua_pushvalue(L, -1);
                lua_setfield(L, data, "rings");
            } else if (key == "inputs") {
                if (lua_type(L, -1) != LUA_TTABLE) throw Failure("gen." + opName + ".inputs must be an array");
                const auto n = lua_rawlen(L, -1);
                for (lua_Unsigned k = 1; k <= n; ++k) {
                    lua_rawgeti(L, -1, lua_Integer(k));
                    if (!isExpr(L, -1) && lua_type(L, -1) != LUA_TSTRING)
                        throw Failure("gen." + opName + ".inputs must contain gen expressions or generator keys");
                    lua_rawseti(L, inputs, ++inputCount);
                }
            } else if (key == "seed") {
                lua_pushvalue(L, -1);
                lua_setfield(L, data, "seed");
            } else if (key == "files") {
                lua_pushvalue(L, -1);
                lua_setfield(L, data, "files");
            } else if (key == "params") {
                if (lua_type(L, -1) != LUA_TTABLE) throw Failure("gen." + opName + ".params must be a table");
                lua_pushnil(L);
                while (lua_next(L, -2)) {
                    const auto pk = stringAt(L, -2, "param");
                    lua_pushvalue(L, -1);
                    lua_setfield(L, params, pk.c_str());
                    lua_pop(L, 1);
                }
            } else if (key == "options") {
                if (lua_type(L, -1) != LUA_TTABLE) throw Failure("gen." + opName + ".options must be a table");
                lua_pushnil(L);
                while (lua_next(L, -2)) {
                    const auto ok = stringAt(L, -2, "option");
                    lua_pushvalue(L, -1);
                    lua_setfield(L, options, ok.c_str());
                    lua_pop(L, 1);
                }
            } else if (key == "arrays") {
                if (lua_type(L, -1) != LUA_TTABLE) throw Failure("gen." + opName + ".arrays must be a table");
                lua_pushnil(L);
                while (lua_next(L, -2)) {
                    const auto ak = stringAt(L, -2, "array");
                    lua_pushvalue(L, -1);
                    lua_setfield(L, arrays, ak.c_str());
                    lua_pop(L, 1);
                }
            } else if (lua_type(L, -1) == LUA_TNUMBER) {
                lua_pushvalue(L, -1);
                lua_setfield(L, params, key.c_str());
            } else if (lua_type(L, -1) == LUA_TBOOLEAN) {
                lua_pushnumber(L, lua_toboolean(L, -1) ? 1.0 : 0.0);
                lua_setfield(L, params, key.c_str());
            } else if (lua_type(L, -1) == LUA_TSTRING) {
                lua_pushvalue(L, -1);
                lua_setfield(L, options, key.c_str());
            } else if (lua_type(L, -1) == LUA_TTABLE) {
                lua_pushvalue(L, -1);
                lua_setfield(L, arrays, key.c_str());
            } else {
                throw Failure("gen." + opName + "." + key + ": unsupported value type " + luaL_typename(L, -1));
            }
            lua_pop(L, 1);
        }
    }
    lua_setfield(L, data, "arrays");
    lua_setfield(L, data, "options");
    lua_setfield(L, data, "params");
    lua_setfield(L, data, "inputs");

    // Wrap `data` in an immutable proxy table with dynamic method chaining.
    lua_newtable(L);  // proxy
    lua_newtable(L);  // metatable
    lua_pushboolean(L, 1); lua_setfield(L, -2, kExprTag);
    lua_pushvalue(L, data); lua_setfield(L, -2, "__data");
    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, [](lua_State* L) -> int {
        auto* v = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1)));
        const char* key = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : nullptr;
        if (!key) return 0;
        if (std::strcmp(key, "pipe") == 0) {
            lua_pushlightuserdata(L, v);
            lua_pushnil(L);
            lua_pushcclosure(L, exprPipeMethod, 2);
            return 1;
        }
        if (std::strcmp(key, "op") == 0 || std::strcmp(key, "location") == 0) {
            pushExprData(L, 1);
            lua_getfield(L, -1, key);
            return 1;
        }
        lua_pushlightuserdata(L, v);
        lua_pushstring(L, key);
        lua_pushcclosure(L, exprPipeMethod, 2);
        return 1;
    }, 1);
    lua_setfield(L, -2, "__index");
    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, [](lua_State* L) -> int {
        static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1)))->failureCode = ErrorCode::InvalidValue;
        luaL_where(L, 1);
        lua_pushstring(L, "gen expressions are immutable");
        lua_concat(L, 2);
        return lua_error(L);
    }, 1);
    lua_setfield(L, -2, "__newindex");
    lua_setmetatable(L, -2);
    lua_remove(L, data);
    return 1;
}

int genNamespaceIndex(lua_State* L) {
    auto* vm = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1)));
    const char* name = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : nullptr;
    if (!name) return 0;
    lua_pushlightuserdata(L, vm);
    lua_pushstring(L, name);
    lua_pushcclosure(L, [](lua_State* L) -> int {
        auto* v = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1)));
        const char* op = lua_tostring(L, lua_upvalueindex(2));
        try {
            return makeExpr(L, *v, op, 1, 0);
        } catch (const Failure& f) {
            v->failureCode = f.code;
            lua_pushstring(L, f.what());
        }
        luaL_where(L, 1);
        lua_insert(L, -2);
        lua_concat(L, 2);
        return lua_error(L);
    }, 2);
    return 1;
}

void readNodeFields(lua_State* L, int tbl, content::Node& node, const std::string& where) {
    lua_getfield(L, tbl, "rings");
    if (!lua_isnil(L, -1)) node.rings = readRings(L, -1, (where + ".rings").c_str());
    lua_pop(L, 1);

    lua_getfield(L, tbl, "params");
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure(where + ".params must be a table");
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            const auto name = stringAt(L, -2, "generator parameter name");
            if (lua_type(L, -1) == LUA_TBOOLEAN) node.params.emplace(name, lua_toboolean(L, -1) ? 1.0 : 0.0);
            else if (lua_type(L, -1) == LUA_TNUMBER) node.params.emplace(name, lua_tonumber(L, -1));
            else throw Failure(where + ".params." + name + " must be a number");
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    lua_getfield(L, tbl, "options");
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure(where + ".options must be a table");
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            const auto name = stringAt(L, -2, "generator option name");
            node.options.emplace(name, stringAt(L, -1, (where + ".options." + name).c_str()));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    lua_getfield(L, tbl, "arrays");
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure(where + ".arrays must be a table");
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            const auto name = stringAt(L, -2, "generator array name");
            if (lua_type(L, -1) != LUA_TTABLE) throw Failure(where + ".arrays." + name + " must be an array of numbers");
            const auto n = lua_rawlen(L, -1);
            std::vector<double> vals;
            vals.reserve(n);
            for (lua_Unsigned i = 1; i <= n; ++i) {
                lua_rawgeti(L, -1, lua_Integer(i));
                if (lua_type(L, -1) != LUA_TNUMBER) throw Failure(where + ".arrays." + name + " must contain numbers");
                vals.push_back(lua_tonumber(L, -1));
                lua_pop(L, 1);
            }
            node.arrays.emplace(name, std::move(vals));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    lua_getfield(L, tbl, "files");
    if (!lua_isnil(L, -1)) node.declaredFiles = stringsAt(L, -1, (where + ".files").c_str());
    lua_pop(L, 1);
}

std::string lowerExpr(lua_State* L, int exprIdx, const std::string& rootKey, content::Lifetime lifetime,
                      std::uint64_t seed, const std::vector<std::string>& extraFiles,
                      const std::vector<std::string>& memberPath, bool isRoot,
                      std::vector<content::Node>& out, std::map<const void*, std::string>& memo,
                      std::size_t& counter) {
    exprIdx = lua_absindex(L, exprIdx);
    const void* ptr = lua_topointer(L, exprIdx);
    if (!isRoot) {
        if (auto it = memo.find(ptr); it != memo.end()) return it->second;
    }
    pushExprData(L, exprIdx);
    const int data = lua_gettop(L);

    content::Node node;
    node.op = textOpt(L, data, "op", "", "gen");
    node.location = textOpt(L, data, "location", "", "gen");
    node.lifetime = lifetime;
    node.seed = seedOpt(L, data, "seed", "gen");
    if (isRoot && seed != 0) node.seed = seed;
    else if (!isRoot && node.seed == 0) node.seed = seed;
    readNodeFields(L, data, node, "gen." + node.op);
    if (isRoot) {
        for (const auto& f : extraFiles) node.declaredFiles.push_back(f);
        node.memberPath = memberPath;
    }

    lua_getfield(L, data, "inputs");
    const int inTbl = lua_gettop(L);
    const auto n = lua_rawlen(L, inTbl);
    for (lua_Unsigned i = 1; i <= n; ++i) {
        lua_rawgeti(L, inTbl, lua_Integer(i));
        if (isExpr(L, -1)) {
            const auto childKey = lowerExpr(L, -1, rootKey, lifetime, seed, {}, {}, false, out, memo, counter);
            node.inputs.push_back(childKey);
        } else if (lua_type(L, -1) == LUA_TSTRING) {
            node.inputs.push_back(lua_tostring(L, -1));
        } else {
            throw Failure("gen." + node.op + ": invalid input");
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 2);  // inTbl, data

    node.key = isRoot ? rootKey : (rootKey + "/_n" + std::to_string(++counter));
    node.internal = !isRoot;
    const auto key = node.key;
    out.push_back(std::move(node));
    if (!isRoot) memo.emplace(ptr, key);
    return key;
}

// ---------- api.generator / api.operator / ctx:generated ------------------------------------

int declareGenerator(lua_State* L, Vm& vm) {
    if (!vm.module->registering) throw Failure("api.generator is only available inside register");
    // Shorthand: api.generator(key, expr[, opts])
    if (lua_type(L, 1) == LUA_TSTRING && isExpr(L, 2)) {
        const auto key = stringAt(L, 1, "generator key");
        content::Lifetime lifetime = content::Lifetime::Static;
        std::uint64_t seed = 0;
        std::vector<std::string> files, member;
        if (!lua_isnoneornil(L, 3)) {
            if (lua_type(L, 3) != LUA_TTABLE) throw Failure("api.generator options must be a table");
            onlyKeys(L, 3, "generator", {"seed", "lifetime", "files", "member"});
            seed = seedOpt(L, 3, "seed", "generator");
            const auto lt = textOpt(L, 3, "lifetime", "static", "generator");
            if (lt == "load") lifetime = content::Lifetime::Load;
            else if (lt == "dynamic")
                throw Failure("lifetime 'dynamic' runtime scheduling is planned for P05; use 'static' or 'load' in Lua or native content::Graph",
                              ErrorCode::Unsupported);
            else if (lt != "static") throw Failure("api.generator expects lifetime static or load");
            lua_getfield(L, 3, "files"); files = stringsAt(L, -1, "generator.files"); lua_pop(L, 1);
            lua_getfield(L, 3, "member"); member = stringsAt(L, -1, "generator.member"); lua_pop(L, 1);
        }
        std::map<const void*, std::string> memo;
        std::size_t counter = 0;
        lowerExpr(L, 2, key, lifetime, seed, files, member, true, vm.module->generators, memo, counter);
        return 0;
    }

    if (lua_type(L, 1) != LUA_TTABLE) throw Failure("api.generator expects a table or (key, expr[, opts])");
    onlyKeys(L, 1, "generator", {"key", "op", "node", "params", "options", "arrays", "inputs", "seed", "lifetime", "rings", "files", "member"});
    const auto key = textOpt(L, 1, "key", "", "generator");
    const auto seed = seedOpt(L, 1, "seed", "generator");
    const auto lifetimeText = textOpt(L, 1, "lifetime", "static", "generator");
    content::Lifetime lifetime = content::Lifetime::Static;
    if (lifetimeText == "load") lifetime = content::Lifetime::Load;
    else if (lifetimeText == "dynamic")
        throw Failure("lifetime 'dynamic' runtime scheduling is planned for P05; use 'static' or 'load' in Lua or native content::Graph",
                      ErrorCode::Unsupported);
    else if (lifetimeText != "static") throw Failure("api.generator expects lifetime static or load");
    lua_getfield(L, 1, "files");
    auto files = stringsAt(L, -1, "generator.files");
    lua_pop(L, 1);
    lua_getfield(L, 1, "member");
    auto member = stringsAt(L, -1, "generator.member");
    lua_pop(L, 1);

    lua_getfield(L, 1, "node");
    if (!lua_isnil(L, -1)) {
        if (!isExpr(L, -1)) throw Failure("generator.node must be a gen expression");
        std::map<const void*, std::string> memo;
        std::size_t counter = 0;
        lowerExpr(L, -1, key, lifetime, seed, files, member, true, vm.module->generators, memo, counter);
        lua_pop(L, 1);
        return 0;
    }
    lua_pop(L, 1);

    content::Node node;
    node.key = key;
    node.op = textOpt(L, 1, "op", "", "generator");
    node.seed = seed;
    node.lifetime = lifetime;
    node.declaredFiles = std::move(files);
    node.memberPath = std::move(member);
    lua_getfield(L, 1, "inputs");
    node.inputs = stringsAt(L, -1, "generator.inputs");
    lua_pop(L, 1);
    readNodeFields(L, 1, node, "generator");
    node.location = luaLocation(L, 1);
    vm.module->generators.push_back(std::move(node));
    return 0;
}

int declareOperator(lua_State* L, Vm& vm) {
    if (!vm.module->registering || !vm.module->candidateOperators)
        throw Failure("api.operator is only available inside register");
    if (lua_type(L, 1) != LUA_TTABLE) throw Failure("api.operator expects a table");
    onlyKeys(L, 1, "operator", {"name", "version", "params", "options", "arrays", "inputs", "maxInputs",
                                "inputKinds", "output", "rings", "category", "summary", "example", "evaluate"});
    const auto name = textOpt(L, 1, "name", "", "operator");
    if (!qualified(name, vm.module->source.name))
        throw Failure("operator '" + name + "' must be named " + vm.module->source.name + ".name");
    const double versionD = numberOpt(L, 1, "version", 1, "operator");
    if (versionD < 1 || versionD > 1e9 || versionD != std::floor(versionD))
        throw Failure("operator.version must be a positive integer");

    content::Operator op;
    op.version = std::uint32_t(versionD);
    op.owner = vm.module->source.name;
    op.category = textOpt(L, 1, "category", "game", "operator");
    op.summary = textOpt(L, 1, "summary", "", "operator");
    op.example = textOpt(L, 1, "example", "", "operator");
    op.outputKind = textOpt(L, 1, "output", "any", "operator");
    op.contours = booleanOpt(L, 1, "rings", false, "operator");
    const double inputsD = numberOpt(L, 1, "inputs", 0, "operator");
    if (inputsD < 0 || inputsD > 64 || inputsD != std::floor(inputsD))
        throw Failure("operator.inputs must be an integer in 0..64");
    op.inputs = std::size_t(inputsD);
    lua_getfield(L, 1, "maxInputs");
    if (!lua_isnil(L, -1)) {
        const double maxD = numberOpt(L, 1, "maxInputs", inputsD, "operator");
        if (maxD < inputsD || maxD > 64 || maxD != std::floor(maxD))
            throw Failure("operator.maxInputs must be an integer >= inputs");
        op.maxInputs = std::size_t(maxD);
    }
    lua_pop(L, 1);
    lua_getfield(L, 1, "inputKinds");
    op.inputKinds = stringsAt(L, -1, "operator.inputKinds");
    lua_pop(L, 1);

    lua_getfield(L, 1, "params");
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure("operator.params must be a table of default numbers");
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            const auto pk = stringAt(L, -2, "operator param");
            if (lua_type(L, -1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, -1)))
                throw Failure("operator.params." + pk + " must be a finite number");
            op.defaults.emplace(pk, lua_tonumber(L, -1));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    lua_getfield(L, 1, "options");
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure("operator.options must be a table of default strings");
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            const auto ok = stringAt(L, -2, "operator option");
            op.stringDefaults.emplace(ok, stringAt(L, -1, ("operator.options." + ok).c_str()));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    lua_getfield(L, 1, "arrays");
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure("operator.arrays must be a table of default arrays");
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            const auto ak = stringAt(L, -2, "operator array");
            if (lua_type(L, -1) != LUA_TTABLE) throw Failure("operator.arrays." + ak + " must be an array");
            std::vector<double> vals;
            const auto n = lua_rawlen(L, -1);
            for (lua_Unsigned i = 1; i <= n; ++i) {
                lua_rawgeti(L, -1, lua_Integer(i));
                if (lua_type(L, -1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, -1)))
                    throw Failure("operator.arrays." + ak + " must contain finite numbers");
                vals.push_back(lua_tonumber(L, -1));
                lua_pop(L, 1);
            }
            op.arrayDefaults.emplace(ak, std::move(vals));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);

    lua_getfield(L, 1, "evaluate");
    if (lua_type(L, -1) != LUA_TFUNCTION) throw Failure("operator.evaluate must be a function(req)");
    std::vector<UpvalueSnap> snaps;
    auditFunctionUpvalues(L, -1, vm, &snaps, 0);
    const int fnRef = luaL_ref(L, LUA_REGISTRYINDEX);
    const std::string declLoc = luaLocation(L, 1);

    auto* vmPtr = &vm;
    auto* modPtr = vm.module;
    op.evaluate = [vmPtr, modPtr, fnRef, snaps = std::move(snaps), name, declLoc]
                  (const content::Request& req) -> content::Result<content::Value> {
        lua_State* L = vmPtr->L;
        const int savedTop = lua_gettop(L);
        struct StackRestore {
            lua_State* L; int top;
            ~StackRestore() { lua_settop(L, top); }
        } restore{L, savedTop};

        lua_rawgeti(L, LUA_REGISTRYINDEX, fnRef);
        const int fnIdx = lua_gettop(L);
        if (req.lifetime != content::Lifetime::Dynamic) {
            if (auto err = verifyUpvalues(L, fnIdx, snaps, declLoc, "read mutated")) return *err;
        }

        // Swap _ENV upvalue to isolated audit environment (restored on scope exit).
        int envUpIdx = 0;
        int origEnvRef = LUA_NOREF;
        for (int i = 1;; ++i) {
            const char* uname = lua_getupvalue(L, fnIdx, i);
            if (!uname) break;
            if (std::strcmp(uname, "_ENV") == 0) {
                envUpIdx = i;
                origEnvRef = luaL_ref(L, LUA_REGISTRYINDEX);
                lua_rawgeti(L, LUA_REGISTRYINDEX, vmPtr->auditEnv);
                lua_setupvalue(L, fnIdx, i);
                break;
            }
            lua_pop(L, 1);
        }
        struct EnvRestore {
            lua_State* L; int fnIdx, envUpIdx, origEnvRef;
            ~EnvRestore() {
                if (envUpIdx > 0 && origEnvRef != LUA_NOREF) {
                    lua_rawgeti(L, LUA_REGISTRYINDEX, origEnvRef);
                    lua_setupvalue(L, fnIdx, envUpIdx);
                    luaL_unref(L, LUA_REGISTRYINDEX, origEnvRef);
                }
            }
        } envRestore{L, fnIdx, envUpIdx, origEnvRef};

        // Build `req` table with audited methods and properties.
        world::Random rng(req.seed, req.key.empty() ? std::string_view(name) : req.key);
        lua_createtable(L, 0, 12);
        const int reqTbl = lua_gettop(L);

        lua_pushinteger(L, lua_Integer(req.seed));
        lua_setfield(L, reqTbl, "seed");

        // params
        lua_createtable(L, 0, int(req.params.size()));
        for (const auto& [k, v] : req.params) {
            lua_pushnumber(L, v);
            lua_setfield(L, -2, k.c_str());
        }
        lua_setfield(L, reqTbl, "params");

        // options
        lua_createtable(L, 0, req.options ? int(req.options->size()) : 0);
        if (req.options) {
            for (const auto& [k, v] : *req.options) {
                lua_pushlstring(L, v.data(), v.size());
                lua_setfield(L, -2, k.c_str());
            }
        }
        lua_setfield(L, reqTbl, "options");

        // arrays
        lua_createtable(L, 0, req.arrays ? int(req.arrays->size()) : 0);
        if (req.arrays) {
            for (const auto& [k, vals] : *req.arrays) {
                lua_createtable(L, int(vals.size()), 0);
                for (std::size_t i = 0; i < vals.size(); ++i) {
                    lua_pushnumber(L, vals[i]);
                    lua_rawseti(L, -2, lua_Integer(i + 1));
                }
                lua_setfield(L, -2, k.c_str());
            }
        }
        lua_setfield(L, reqTbl, "arrays");

        // rings
        lua_createtable(L, int(req.rings.size()), 0);
        for (std::size_t r = 0; r < req.rings.size(); ++r) {
            lua_createtable(L, int(req.rings[r].size() * 2), 0);
            for (std::size_t i = 0; i < req.rings[r].size(); ++i) {
                lua_pushnumber(L, req.rings[r][i].x); lua_rawseti(L, -2, lua_Integer(2*i + 1));
                lua_pushnumber(L, req.rings[r][i].y); lua_rawseti(L, -2, lua_Integer(2*i + 2));
            }
            lua_rawseti(L, -2, lua_Integer(r + 1));
        }
        lua_setfield(L, reqTbl, "rings");

        // inputs (read-only data snapshots)
        lua_createtable(L, int(req.inputs.size()), 0);
        for (std::size_t i = 0; i < req.inputs.size(); ++i) {
            pushValueData(L, *req.inputs[i]);
            lua_rawseti(L, -2, lua_Integer(i + 1));
        }
        lua_setfield(L, reqTbl, "inputs");

        // req:random([m[, n]])
        lua_pushlightuserdata(L, &rng);
        lua_pushlightuserdata(L, vmPtr);
        lua_pushcclosure(L, [](lua_State* L) -> int {
            auto& stream = *static_cast<world::Random*>(lua_touserdata(L, lua_upvalueindex(1)));
            auto* v = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(2)));
            const int argc = lua_gettop(L) - 1;
            if (argc == 0) { lua_pushnumber(L, stream.uniform()); return 1; }
            auto getInt = [&](int idx) {
                if (!lua_isinteger(L, idx)) { v->failureCode = ErrorCode::InvalidValue; luaL_error(L, "random bounds must be integers"); }
                return lua_tointeger(L, idx);
            };
            const lua_Integer lo = argc == 1 ? 1 : getInt(2), hi = getInt(argc == 1 ? 2 : 3);
            if (argc > 2 || lo > hi) { v->failureCode = ErrorCode::InvalidValue; luaL_error(L, "invalid random bounds"); }
            lua_pushinteger(L, stream.range(lo, hi));
            return 1;
        }, 2);
        lua_setfield(L, reqTbl, "random");

        // req:file(path) -> string bytes (strictly audited against declaredFiles)
        lua_pushlightuserdata(L, const_cast<content::Request*>(&req));
        lua_pushlightuserdata(L, vmPtr);
        lua_pushcclosure(L, [](lua_State* L) -> int {
            const auto& r = *static_cast<const content::Request*>(lua_touserdata(L, lua_upvalueindex(1)));
            auto* v = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(2)));
            if (lua_type(L, 2) != LUA_TSTRING) {
                v->failureCode = ErrorCode::InvalidValue;
                luaL_where(L, 1); lua_pushstring(L, "req:file expects a string path"); lua_concat(L, 2);
                return lua_error(L);
            }
            auto res = r.readFile(lua_tostring(L, 2));
            if (auto* err = std::get_if<Error>(&res)) {
                v->failureCode = err->code;
                luaL_where(L, 1);
                lua_pushlstring(L, err->message.data(), err->message.size());
                lua_concat(L, 2);
                return lua_error(L);
            }
            const auto& bytes = std::get<std::vector<std::uint8_t>>(res);
            lua_pushlstring(L, reinterpret_cast<const char*>(bytes.data()), bytes.size());
            return 1;
        }, 2);
        lua_setfield(L, reqTbl, "file");

        // req:mesh{...}, req:image{...}, req:profile(rings[, closed])
        lua_pushlightuserdata(L, vmPtr);
        lua_pushcclosure(L, [](lua_State* L) -> int {
            auto* v = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1)));
            try {
                pushWrappedValue(L, std::make_shared<const content::Value>(buildMeshValueFromLua(L, 2)));
                return 1;
            } catch (const Failure& f) {
                v->failureCode = f.code;
                luaL_where(L, 1); lua_pushstring(L, f.what()); lua_concat(L, 2);
                return lua_error(L);
            }
        }, 1);
        lua_setfield(L, reqTbl, "mesh");

        lua_pushlightuserdata(L, vmPtr);
        lua_pushcclosure(L, [](lua_State* L) -> int {
            auto* v = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1)));
            try {
                pushWrappedValue(L, std::make_shared<const content::Value>(buildImageValueFromLua(L, 2)));
                return 1;
            } catch (const Failure& f) {
                v->failureCode = f.code;
                luaL_where(L, 1); lua_pushstring(L, f.what()); lua_concat(L, 2);
                return lua_error(L);
            }
        }, 1);
        lua_setfield(L, reqTbl, "image");

        lua_pushlightuserdata(L, vmPtr);
        lua_pushcclosure(L, [](lua_State* L) -> int {
            auto* v = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1)));
            try {
                content::ContourSet cs;
                cs.rings = readRings(L, 2, "profile.rings");
                cs.closed = lua_isnoneornil(L, 3) ? true : lua_toboolean(L, 3) != 0;
                if (auto err = content::validate(cs)) throw Failure(err->message, err->code);
                pushWrappedValue(L, std::make_shared<const content::Value>(std::move(cs)));
                return 1;
            } catch (const Failure& f) {
                v->failureCode = f.code;
                luaL_where(L, 1); lua_pushstring(L, f.what()); lua_concat(L, 2);
                return lua_error(L);
            }
        }, 1);
        lua_setfield(L, reqTbl, "profile");

        // req:eval(expr) -> evaluates a gen expression inline using the active/candidate registry.
        lua_pushlightuserdata(L, vmPtr);
        lua_pushlightuserdata(L, modPtr);
        lua_pushlightuserdata(L, const_cast<content::Request*>(&req));
        lua_pushcclosure(L, [](lua_State* L) -> int {
            auto* v = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1)));
            auto* mod = static_cast<Module*>(lua_touserdata(L, lua_upvalueindex(2)));
            const auto& r = *static_cast<const content::Request*>(lua_touserdata(L, lua_upvalueindex(3)));
            try {
                if (!isExpr(L, 2)) throw Failure("req:eval expects a gen expression");
                const auto& reg = mod->candidateOperators ? *mod->candidateOperators : v->host->operators;
                std::vector<content::Node> nodes;
                std::map<const void*, std::string> memo;
                std::size_t counter = 0;
                lowerExpr(L, 2, "inline", r.lifetime, r.seed, {}, {}, true, nodes, memo, counter);
                content::Graph sub("inline", {v->limit});
                content::FileReader reader;
                if (r.readFileFn && *r.readFileFn) reader = *r.readFileFn;
                if (auto err = sub.update(reg, nodes, 0, r.tick.value_or(base::Tick{}), std::move(reader)))
                    throw Failure(err->path + ": " + err->message, err->code);
                pushWrappedValue(L, sub.products().at("inline").value);
                return 1;
            } catch (const Failure& f) {
                v->failureCode = f.code;
                luaL_where(L, 1); lua_pushstring(L, f.what()); lua_concat(L, 2);
                return lua_error(L);
            }
        }, 3);
        lua_setfield(L, reqTbl, "eval");

        // Metatable on req so accessing req.tick on static/load triggers ErrorCode::Undeclared with file:line.
        lua_newtable(L);
        lua_pushlightuserdata(L, const_cast<content::Request*>(&req));
        lua_pushlightuserdata(L, vmPtr);
        lua_pushcclosure(L, [](lua_State* L) -> int {
            const auto& r = *static_cast<const content::Request*>(lua_touserdata(L, lua_upvalueindex(1)));
            auto* v = static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(2)));
            const char* k = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "";
            if (std::strcmp(k, "tick") == 0) {
                auto t = r.readTick();
                if (auto* err = std::get_if<Error>(&t)) {
                    v->failureCode = err->code;
                    luaL_where(L, 1);
                    lua_pushlstring(L, err->message.data(), err->message.size());
                    lua_concat(L, 2);
                    return lua_error(L);
                }
                lua_pushinteger(L, lua_Integer(std::get<base::Tick>(t).value));
                return 1;
            }
            return 0;
        }, 2);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, reqTbl);

        lua_pushvalue(L, fnIdx);
        lua_pushvalue(L, reqTbl);
        vmPtr->arm();
        const int status = lua_pcall(L, 1, 1, 0);
        if (status != LUA_OK) return scriptError(*vmPtr, status, modPtr->source.path);
        if (req.lifetime != content::Lifetime::Dynamic) {
            if (auto err = verifyUpvalues(L, fnIdx, snaps, declLoc, "mutated")) return *err;
        }
        if (const auto* wrapped = checkWrappedValue(L, -1)) return *wrapped;
        return Error{ErrorCode::InvalidValue, declLoc,
                     "operator '" + name + "' must return a value created by req:mesh, req:image, req:profile, or req:eval"};
    };

    if (auto err = vm.module->candidateOperators->add(name, std::move(op)))
        throw Failure(err->message, err->code);
    return 0;
}

int generated(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    const auto key = stringAt(L, 2, "generator key");
    const auto& graph = vm.module->graph;
    if (!graph || !graph->products().contains(key)) throw Failure("undeclared generator " + key);
    const auto& product = graph->products().at(key);
    const auto path = generatedKey(product);
    auto& staging = *vm.host->staging;
    auto& resources = resourcesOf(vm);
    for (auto* cache : {&call.models, &staging.pendingModels, &staging.models}) {
        auto it = cache->find(path);
        if (it != cache->end() && resources.known(it->second.mesh)) {
            pushImported(L, it->second);
            return 1;
        }
    }
    count(vm, call);
    auto staged = stageProduct(product, key, transactionOf(vm, call));
    if (auto* error = std::get_if<Error>(&staged)) throw Failure(luaPath(*error));
    auto& entry = std::get<Imported>(staged);
    call.models[path] = entry;
    pushImported(L, entry);
    return 1;
}

int generatedData(lua_State* L, Vm& vm) {
    callOf(vm);
    const auto key = stringAt(L, 2, "generator key");
    const auto& graph = vm.module->graph;
    if (!graph || !graph->products().contains(key)) throw Failure("undeclared generator " + key);
    const auto& product = graph->products().at(key);
    pushValueData(L, *product.value);
    const auto id = product.id.text();
    lua_pushlstring(L, id.data(), id.size()); lua_setfield(L, -2, "id");
    const auto recipe = base::hex(product.recipe);
    lua_pushlstring(L, recipe.data(), recipe.size()); lua_setfield(L, -2, "recipe");
    const auto dig = base::hex(product.fingerprint);
    lua_pushlstring(L, dig.data(), dig.size()); lua_setfield(L, -2, "digest");
    const auto lt = content::lifetimeName(product.lifetime);
    lua_pushlstring(L, lt.data(), lt.size()); lua_setfield(L, -2, "lifetime");
    lua_pushlstring(L, product.location.data(), product.location.size()); lua_setfield(L, -2, "location");
    return 1;
}
}

void installContentApi(Vm& vm, int apiTableIndex) {
    lua_State* L = vm.L;
    apiTableIndex = lua_absindex(L, apiTableIndex);
    lua_pushvalue(L, apiTableIndex);
    bind<declareGenerator>(L, vm, "generator");
    bind<declareOperator>(L, vm, "operator");

    // Immutable fluent api.gen builder table.
    lua_newtable(L);
    lua_newtable(L);
    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, genNamespaceIndex, 1);
    lua_setfield(L, -2, "__index");
    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, [](lua_State* L) -> int {
        static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1)))->failureCode = ErrorCode::InvalidValue;
        luaL_where(L, 1);
        lua_pushstring(L, "api.gen is read-only");
        lua_concat(L, 2);
        return lua_error(L);
    }, 1);
    lua_setfield(L, -2, "__newindex");
    lua_setmetatable(L, -2);
    lua_pushvalue(L, -1);
    vm.gen = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_setfield(L, -2, "gen");
    lua_pop(L, 1);

    vm.auditEnv = buildAuditEnv(vm);
}

void installContentCtx(Vm& vm, int ctxTableIndex) {
    lua_State* L = vm.L;
    lua_pushvalue(L, lua_absindex(L, ctxTableIndex));
    bind<generated>(L, vm, "generated");
    bind<generatedData>(L, vm, "generatedData");
    lua_pop(L, 1);
}

RegisterAuditGuard::RegisterAuditGuard(Vm& vm) : vm_(vm) {
    lua_State* L = vm_.L;
    lua_getglobal(L, "math");
    savedMath_ = luaL_ref(L, LUA_REGISTRYINDEX);
    lua_rawgeti(L, LUA_REGISTRYINDEX, savedMath_);
    pushMathProxy(L, vm_, -1);
    lua_setglobal(L, "math");
    lua_pop(L, 1);
    for (auto [name, cat] : {std::pair{"os", "wall clock / OS"}, std::pair{"io", "undeclared file I/O"},
                             std::pair{"debug", "debug introspection"}, std::pair{"package", "module loader"},
                             std::pair{"coroutine", "coroutine runtime"}}) {
        pushAuditTrapTable(L, vm_, name, cat);
        lua_setglobal(L, name);
    }
    for (auto [name, cat] : {std::pair{"dofile", "undeclared file"}, std::pair{"loadfile", "undeclared file"},
                             std::pair{"load", "dynamic code loading"}, std::pair{"require", "undeclared module"},
                             std::pair{"collectgarbage", "runtime GC state"}}) {
        pushAuditTrapFn(L, vm_, name, cat);
        lua_setglobal(L, name);
    }
}

RegisterAuditGuard::~RegisterAuditGuard() {
    lua_State* L = vm_.L;
    if (savedMath_ != LUA_NOREF) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, savedMath_);
        lua_setglobal(L, "math");
        luaL_unref(L, LUA_REGISTRYINDEX, savedMath_);
    }
    for (const char* name : {"os", "io", "debug", "package", "coroutine", "dofile", "loadfile", "load", "require", "collectgarbage"}) {
        lua_pushnil(L);
        lua_setglobal(L, name);
    }
}

void describeContent(const Modules::Impl& impl, Json& operatorsOut, Json& generatorsOut) {
    for (const auto& [name, op] : impl.operators.operators()) {
        Json item{{"version", op.version},
                  {"owner", op.owner.empty() ? "builtin" : op.owner},
                  {"category", op.category},
                  {"summary", op.summary},
                  {"example", op.example},
                  {"params", op.defaults},
                  {"options", op.stringDefaults},
                  {"inputs", op.inputs},
                  {"maxInputs", op.maxInputs.value_or(op.inputs)},
                  {"inputKinds", op.inputKinds},
                  {"output", op.outputKind},
                  {"rings", op.contours}};
        if (!op.arrayDefaults.empty()) {
            Json arrNames = Json::array();
            for (const auto& [ak, _] : op.arrayDefaults) arrNames.push_back(ak);
            item["arrays"] = std::move(arrNames);
        }
        if (!op.paramMeta.empty()) {
            Json meta = Json::object();
            for (const auto& [pk, pm] : op.paramMeta) {
                Json m{{"description", pm.description}, {"integer", pm.integer}};
                if (pm.min) m["min"] = *pm.min;
                if (pm.max) m["max"] = *pm.max;
                if (!pm.choices.empty()) m["choices"] = pm.choices;
                meta[pk] = std::move(m);
            }
            item["paramMeta"] = std::move(meta);
        }
        operatorsOut[name] = std::move(item);
    }
    for (const auto& m : impl.modules) {
        for (const auto& node : m->generators) {
            const auto& p = m->graph->products().at(node.key);
            Json g{{"module", m->source.name}, {"key", node.key}, {"op", node.op}, {"inputs", node.inputs},
                   {"id", p.id.text()}, {"recipe", base::hex(p.recipe)}, {"location", p.location},
                   {"params", node.params}, {"seed", node.seed}, {"digest", base::hex(p.fingerprint)},
                   {"lifetime", content::lifetimeName(p.lifetime)}, {"kind", p.kind()}, {"internal", p.internal}};
            if (!node.options.empty()) g["options"] = node.options;
            if (!node.declaredFiles.empty()) g["files"] = node.declaredFiles;
            if (!node.memberPath.empty()) g["member"] = node.memberPath;
            generatorsOut.push_back(std::move(g));
        }
    }
}
}
