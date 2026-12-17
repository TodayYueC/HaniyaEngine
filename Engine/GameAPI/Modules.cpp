#include <haniya/gameapi/Modules.hpp>
#include "Generated.hpp"
#include <haniya/render/Components.hpp>
// Lua is compiled as C++ (see CMakeLists.txt): errors unwind with exceptions, so the bindings may
// hold C++ objects across Lua calls. Only Failure is caught here; Lua's own exceptions pass through.
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <optional>
#include <set>

namespace haniya::gameapi {
namespace {
using world::Pending;
using world::Phase;
using world::StepContext;
using world::Target;
using world::Transform;
using world::Vec3;

struct Failure : std::runtime_error {
    using std::runtime_error::runtime_error;
};

lua_Integer encode(EntityHandle h) { return h.generation ? lua_Integer((std::uint64_t(h.generation) << 32) | h.slot) : 0; }
EntityHandle decode(std::uint64_t world, lua_Integer id) {
    const auto bits = std::uint64_t(id);
    return {world, std::uint32_t(bits & 0xffffffffu), std::uint32_t(bits >> 32)};
}

bool identifier(std::string_view text) {
    if (text.empty() || text.size() > 64 || !(text[0] >= 'a' && text[0] <= 'z')) return false;
    return std::all_of(text.begin(), text.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}
// module.Name: lowercase module, then letters, digits and dots.
bool qualified(std::string_view name, std::string_view module) {
    if (name.size() <= module.size() + 1 || name.substr(0, module.size()) != module || name[module.size()] != '.') return false;
    return std::all_of(name.begin(), name.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '_'; });
}

Field vectorField(std::string name) {
    Field f;
    f.name = std::move(name);
    f.kind = Kind::Vec3;
    return f;
}

std::size_t width(Kind kind) { return kind == Kind::Vec3 ? 3 : kind == Kind::Entity ? 2 : 1; }

const char* phaseText(Phase phase) { return world::phaseName(phase).data(); }
std::optional<Phase> phaseOf(std::string_view text) {
    for (auto phase : {Phase::Begin, Phase::PreGame, Phase::Physics, Phase::PostGame, Phase::Publish})
        if (world::phaseName(phase) == text) return phase;
    return {};
}

constexpr const char* prelude = R"(
local component, system = ...
local api = {}
for _, kind in ipairs{"number", "integer", "boolean", "vec3", "entity"} do
    api[kind] = function(options)
        if options ~= nil and type(options) ~= "table" then error(kind .. " options must be a table", 2) end
        local spec = {kind = kind}
        for key, value in pairs(options or {}) do spec[key] = value end
        return spec
    end
end
api.component = component
api.system = system
return api
)";
}

struct SystemDecl {
    std::string name;
    Phase phase = Phase::PreGame;
    std::vector<std::string> reads, writes, after, before;
    int ref = LUA_NOREF;
};

struct Module;

// Resources created by systems become live only when the step's commands commit.
struct Staging {
    std::vector<render::Resources::Transaction> transactions;
    ModelCache models, pendingModels;
    void settle(bool committed) {
        for (auto& t : transactions) {
            if (committed) (void)t.commit();
            else t.rollback();
        }
        transactions.clear();
        if (committed) models.merge(pendingModels);
        pendingModels.clear();
    }
};

struct Call {
    StepContext* ctx{};
    Module* module{};
    std::size_t commands{};
    std::vector<Pending> tokens;
    std::optional<render::Resources::Transaction> transaction;
    ModelCache models;
};

struct Vm {
    lua_State* L{};
    std::size_t used{}, limit{};
    std::uint32_t instructions{};
    bool overrun{};
    std::string log;
    std::size_t logLimit{};
    bool truncated{};
    Modules::Impl* host{};
    Module* module{};
    Call* call{};
    int api = LUA_NOREF, ctx = LUA_NOREF;

    static void* allocate(void* user, void* ptr, std::size_t old, std::size_t size) {
        auto& vm = *static_cast<Vm*>(user);
        if (!ptr) old = 0;
        if (!size) {
            std::free(ptr);
            vm.used -= old;
            return nullptr;
        }
        if (size > old && size - old > vm.limit - std::min(vm.limit, vm.used)) return nullptr;
        void* next = std::realloc(ptr, size);
        if (next) vm.used = vm.used - old + size;
        return next;
    }
    static void budget(lua_State* L, lua_Debug*) {
        void* user{};
        lua_getallocf(L, &user);
        static_cast<Vm*>(user)->overrun = true;
        luaL_error(L, "instruction budget exceeded");
    }
    void arm() {
        overrun = false;
        lua_sethook(L, budget, LUA_MASKCOUNT, int(instructions));
    }
    Vm(const Budget& b, Modules::Impl* owner, Module* m) : limit(b.memory), instructions(b.instructions),
                                                            logLimit(b.log), host(owner), module(m) {
        L = lua_newstate(allocate, this);
        if (!L) throw std::bad_alloc();
    }
    ~Vm() {
        if (L) lua_close(L);
    }
    Vm(const Vm&) = delete;
    Vm& operator=(const Vm&) = delete;
};

struct Module {
    Source source;
    lua_Integer version = 1;
    std::vector<std::string> dependencies;
    std::unique_ptr<Vm> vm;
    int table = LUA_NOREF;
    bool save{}, restore{};
    std::vector<Component> components;
    std::vector<SystemDecl> systems;
    bool registering{};
    std::vector<content::Node> generators;
    std::optional<content::Graph> graph;
    std::uint64_t graphSeed{};
};

struct Modules::Impl {
    Simulation* simulation{};
    Budget budget;
    std::vector<std::unique_ptr<Module>> modules;
    std::map<std::string, Component, std::less<>> components;
    std::map<std::string, std::uint32_t, std::less<>> types;
    std::map<std::string, double> metrics;
    std::size_t reloads{};
    std::map<std::string, std::string, std::less<>> assets;  // Imported model path -> digest.
    Services services;
    content::Registry operators = content::Registry::standard();
    std::shared_ptr<Staging> staging = std::make_shared<Staging>();

    world::World& world() { return simulation->world(); }
    Result<std::vector<std::unique_ptr<Module>>> build(std::vector<Source> sources);
    Status install(std::vector<std::unique_ptr<Module>> candidate);
    Status run(Module& module, const SystemDecl& system, StepContext& ctx);
    const Component* find(std::string_view name) const {
        auto it = components.find(name);
        return it == components.end() ? nullptr : &it->second;
    }
};

namespace {
Vm& vmOf(lua_State* L) { return *static_cast<Vm*>(lua_touserdata(L, lua_upvalueindex(1))); }

template<int (*F)(lua_State*, Vm&)>
int guarded(lua_State* L) {
    Vm& vm = vmOf(L);
    try {
        return F(L, vm);
    } catch (const Failure& failure) {
        lua_pushstring(L, failure.what());
    } catch (const std::bad_alloc&) {
        lua_pushstring(L, "out of memory");
    }
    luaL_where(L, 1);
    lua_insert(L, -2);
    lua_concat(L, 2);
    return lua_error(L);
}

template<int (*F)(lua_State*, Vm&)>
void bind(lua_State* L, Vm& vm, const char* name) {
    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, guarded<F>, 1);
    lua_setfield(L, -2, name);
}

std::string stringAt(lua_State* L, int index, const char* what) {
    if (lua_type(L, index) != LUA_TSTRING) throw Failure(std::string(what) + " must be a string");
    std::size_t length{};
    const char* text = lua_tolstring(L, index, &length);
    return {text, length};
}

std::vector<std::string> stringsAt(lua_State* L, int index, const char* what) {
    std::vector<std::string> result;
    if (lua_isnoneornil(L, index)) return result;
    if (lua_type(L, index) != LUA_TTABLE) throw Failure(std::string(what) + " must be an array of strings");
    const auto n = lua_rawlen(L, index);
    for (lua_Unsigned i = 1; i <= n; ++i) {
        lua_rawgeti(L, index, lua_Integer(i));
        result.push_back(stringAt(L, -1, what));
        lua_pop(L, 1);
    }
    return result;
}

std::optional<double> numberField(lua_State* L, int table, const char* key, const std::string& where) {
    lua_getfield(L, table, key);
    std::optional<double> result;
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, -1)))
            throw Failure(where + "." + key + " must be a finite number");
        result = lua_tonumber(L, -1);
    }
    lua_pop(L, 1);
    return result;
}

// Reads one field value at index into out. Raises Failure with a reason.
void readField(lua_State* L, int index, const Field& f, double* out, const std::string& where) {
    index = lua_absindex(L, index);
    const int type = lua_type(L, index);
    auto range = [&](double v) {
        if (f.minimum && v < *f.minimum)
            throw Failure(where + ": " + std::to_string(v) + " is below the minimum " + std::to_string(*f.minimum));
        if (f.maximum && v > *f.maximum)
            throw Failure(where + ": " + std::to_string(v) + " is above the maximum " + std::to_string(*f.maximum));
    };
    switch (f.kind) {
    case Kind::Number:
    case Kind::Integer: {
        if (type != LUA_TNUMBER) throw Failure(where + ": expected a number, got " + luaL_typename(L, index));
        const double v = lua_tonumber(L, index);
        if (!std::isfinite(v)) throw Failure(where + ": expected a finite number");
        if (f.kind == Kind::Integer && v != std::floor(v)) throw Failure(where + ": expected an integer, got " + std::to_string(v));
        range(v);
        out[0] = v;
        return;
    }
    case Kind::Boolean:
        if (type != LUA_TBOOLEAN) throw Failure(where + ": expected a boolean, got " + luaL_typename(L, index));
        out[0] = lua_toboolean(L, index) ? 1 : 0;
        return;
    case Kind::Vec3: {
        if (type != LUA_TTABLE) throw Failure(where + ": expected {x, y, z}, got " + luaL_typename(L, index));
        for (int i = 0; i < 3; ++i) {
            lua_rawgeti(L, index, i + 1);
            if (lua_isnil(L, -1)) {
                lua_pop(L, 1);
                lua_getfield(L, index, i == 0 ? "x" : i == 1 ? "y" : "z");
            }
            if (lua_type(L, -1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, -1)))
                throw Failure(where + ": vector components must be finite numbers");
            out[i] = lua_tonumber(L, -1);
            lua_pop(L, 1);
        }
        return;
    }
    case Kind::Entity: {
        if (type != LUA_TNUMBER || !lua_isinteger(L, index) || lua_tointeger(L, index) < 0)
            throw Failure(where + ": expected an entity id or 0");
        const auto id = lua_tointeger(L, index);
        const auto h = decode(0, id);
        out[0] = h.slot;
        out[1] = h.generation;
        return;
    }
    }
}

// Accepts a valid number, integer or boolean at the top of the stack without building any text.
bool fastField(lua_State* L, const Field& f, double* out) {
    const int type = lua_type(L, -1);
    if (f.kind == Kind::Boolean) {
        if (type != LUA_TBOOLEAN) return false;
        out[0] = lua_toboolean(L, -1) ? 1 : 0;
        return true;
    }
    if ((f.kind != Kind::Number && f.kind != Kind::Integer) || type != LUA_TNUMBER) return false;
    const double v = lua_tonumber(L, -1);
    if (!std::isfinite(v) || (f.kind == Kind::Integer && v != std::floor(v))) return false;
    if ((f.minimum && v < *f.minimum) || (f.maximum && v > *f.maximum)) return false;
    out[0] = v;
    return true;
}

void pushField(lua_State* L, const Field& f, const double* in) {
    switch (f.kind) {
    case Kind::Number: lua_pushnumber(L, in[0]); return;
    case Kind::Integer: lua_pushinteger(L, lua_Integer(in[0])); return;
    case Kind::Boolean: lua_pushboolean(L, in[0] != 0); return;
    case Kind::Vec3:
        lua_createtable(L, 0, 3);
        lua_pushnumber(L, in[0]);
        lua_setfield(L, -2, "x");
        lua_pushnumber(L, in[1]);
        lua_setfield(L, -2, "y");
        lua_pushnumber(L, in[2]);
        lua_setfield(L, -2, "z");
        return;
    case Kind::Entity:
        lua_pushinteger(L, encode({0, std::uint32_t(in[0]), std::uint32_t(in[1])}));
        return;
    }
}

// Builds a record from defaults and an optional table of overrides at index (unknown keys fail).
std::vector<double> recordFrom(lua_State* L, int index, const Component& c) {
    std::vector<double> row(c.stride);
    for (const auto& f : c.fields) std::copy_n(f.fallback.begin(), width(f.kind), row.begin() + std::ptrdiff_t(f.offset));
    if (lua_isnoneornil(L, index)) return row;
    index = lua_absindex(L, index);
    if (lua_type(L, index) != LUA_TTABLE) throw Failure(c.name + " values must be a table");
    lua_pushnil(L);
    while (lua_next(L, index)) {
        if (lua_type(L, -2) != LUA_TSTRING) throw Failure(c.name + " field names must be strings");
        const std::string key = lua_tostring(L, -2);
        auto it = std::find_if(c.fields.begin(), c.fields.end(), [&](const Field& f) { return f.name == key; });
        if (it == c.fields.end()) throw Failure(c.name + " has no field " + key);
        readField(L, -1, *it, &row[it->offset], c.name + "." + key);
        lua_pop(L, 1);
    }
    return row;
}

Transform transformFrom(lua_State* L, int index, Transform base) {
    index = lua_absindex(L, index);
    if (lua_type(L, index) != LUA_TTABLE) throw Failure("core.Transform values must be a table");
    auto vec = [&](const char* key, Vec3& out) {
        lua_getfield(L, index, key);
        if (!lua_isnil(L, -1)) {
            double v[3];
            readField(L, -1, vectorField(key), v, std::string("core.Transform.") + key);
            out = {float(v[0]), float(v[1]), float(v[2])};
        }
        lua_pop(L, 1);
    };
    vec("position", base.position);
    vec("scale", base.scale);
    lua_getfield(L, index, "rotation");
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure("core.Transform.rotation must be {x, y, z, w}");
        float q[4];
        for (int i = 0; i < 4; ++i) {
            lua_rawgeti(L, -1, i + 1);
            if (lua_isnil(L, -1)) {
                lua_pop(L, 1);
                lua_getfield(L, -1, i == 0 ? "x" : i == 1 ? "y" : i == 2 ? "z" : "w");
            }
            if (lua_type(L, -1) != LUA_TNUMBER) throw Failure("core.Transform.rotation needs four numbers");
            q[i] = float(lua_tonumber(L, -1));
            lua_pop(L, 1);
        }
        base.rotation = {q[0], q[1], q[2], q[3]};
    }
    lua_pop(L, 1);
    if (!base.valid()) throw Failure("core.Transform needs finite values and a unit quaternion");
    return base;
}

void fail(const Status& status) {
    if (status) throw Failure(status->path + ": " + status->message);
}

// ---------- registration -------------------------------------------------------------------

int declareComponent(lua_State* L, Vm& vm) {
    auto& module = *vm.module;
    if (!module.vm || vm.call) throw Failure("api.component is only available inside register");
    Component c;
    c.name = stringAt(L, 1, "component name");
    c.module = module.source.name;
    if (!qualified(c.name, module.source.name))
        throw Failure("component " + c.name + " must be named " + module.source.name + ".Name");
    for (const auto& other : module.components)
        if (other.name == c.name) throw Failure("component " + c.name + " is declared twice");
    if (lua_type(L, 2) != LUA_TTABLE) throw Failure("component " + c.name + " needs a table of fields");
    lua_pushnil(L);
    while (lua_next(L, 2)) {
        if (lua_type(L, -2) != LUA_TSTRING || !identifier(lua_tostring(L, -2)))
            throw Failure(c.name + ": field names must be lowercase identifiers");
        Field f;
        f.name = lua_tostring(L, -2);
        const auto where = c.name + "." + f.name;
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure(where + ": use api.number{...} and similar specs");
        const int spec = lua_absindex(L, -1);
        lua_pushnil(L);
        while (lua_next(L, spec)) {
            const char* key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
            if (std::strcmp(key, "kind") && std::strcmp(key, "default") && std::strcmp(key, "min") && std::strcmp(key, "max"))
                throw Failure(where + ": unknown option " + std::string(key));
            lua_pop(L, 1);
        }
        lua_getfield(L, spec, "kind");
        const std::string kind = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
        lua_pop(L, 1);
        if (kind == "number") f.kind = Kind::Number;
        else if (kind == "integer") f.kind = Kind::Integer;
        else if (kind == "boolean") f.kind = Kind::Boolean;
        else if (kind == "vec3") f.kind = Kind::Vec3;
        else if (kind == "entity") f.kind = Kind::Entity;
        else throw Failure(where + ": unknown kind '" + kind + "'");
        f.minimum = numberField(L, spec, "min", where);
        f.maximum = numberField(L, spec, "max", where);
        if ((f.minimum || f.maximum) && f.kind != Kind::Number && f.kind != Kind::Integer)
            throw Failure(where + ": min and max apply to numbers and integers only");
        if (f.minimum && f.maximum && *f.minimum > *f.maximum) throw Failure(where + ": min is above max");
        lua_getfield(L, spec, "default");
        if (!lua_isnil(L, -1)) {
            Field check = f;
            readField(L, -1, check, f.fallback.data(), where + ".default");
        } else if (f.minimum && *f.minimum > 0) {
            f.fallback[0] = *f.minimum;
        } else if (f.maximum && *f.maximum < 0) {
            f.fallback[0] = *f.maximum;
        }
        lua_pop(L, 2);
        c.fields.push_back(std::move(f));
    }
    if (c.fields.empty()) throw Failure("component " + c.name + " needs at least one field");
    std::sort(c.fields.begin(), c.fields.end(), [](const Field& a, const Field& b) { return a.name < b.name; });
    for (auto& f : c.fields) {
        f.offset = c.stride;
        c.stride += width(f.kind);
    }
    module.components.push_back(std::move(c));
    return 0;
}

int declareSystem(lua_State* L, Vm& vm) {
    auto& module = *vm.module;
    if (vm.call) throw Failure("api.system is only available inside register");
    if (lua_type(L, 1) != LUA_TTABLE) throw Failure("api.system expects a table");
    SystemDecl s;
    lua_getfield(L, 1, "name");
    s.name = stringAt(L, -1, "system name");
    lua_pop(L, 1);
    if (!qualified(s.name, module.source.name))
        throw Failure("system " + s.name + " must be named " + module.source.name + ".name");
    for (const auto& other : module.systems)
        if (other.name == s.name) throw Failure("system " + s.name + " is declared twice");
    lua_getfield(L, 1, "phase");
    const std::string phase = lua_isnil(L, -1) ? "pregame" : stringAt(L, -1, "phase");
    lua_pop(L, 1);
    const auto parsed = phaseOf(phase);
    if (!parsed) throw Failure(s.name + ": phase must be begin, pregame, physics, postgame or publish");
    s.phase = *parsed;
    for (auto [key, list] : {std::pair{"reads", &s.reads}, std::pair{"writes", &s.writes},
                             std::pair{"after", &s.after}, std::pair{"before", &s.before}}) {
        lua_getfield(L, 1, key);
        *list = stringsAt(L, -1, (s.name + "." + key).c_str());
        lua_pop(L, 1);
    }
    lua_getfield(L, 1, "run");
    if (lua_type(L, -1) != LUA_TFUNCTION) throw Failure(s.name + ": run must be a function(ctx)");
    s.ref = luaL_ref(L, LUA_REGISTRYINDEX);
    module.systems.push_back(std::move(s));
    return 0;
}

// ---------- ctx methods ---------------------------------------------------------------------

Call& callOf(Vm& vm) {
    if (!vm.call) throw Failure("ctx is only valid inside a system run");
    return *vm.call;
}

struct Column {
    std::string name;
    std::uint32_t type{};
    const Component* component{};  // Null for core.Transform.
    bool write{};
};

Column columnOf(Vm& vm, Call& call, const std::string& name) {
    Column c{name};
    if (name == "core.Transform") {
        c.type = *call.ctx->view().typeNamed(name);
    } else {
        c.component = vm.host->find(name);
        if (!c.component) throw Failure("unknown component " + name);
        c.type = vm.host->types.at(name);
    }
    c.write = call.ctx->declared(name, true);
    if (!c.write && !call.ctx->declared(name, false))
        throw Failure("system does not declare reads or writes for " + name);
    return c;
}

template<class F>
void pushColumn(lua_State* L, std::size_t n, F&& value, bool integer, bool boolean) {
    lua_createtable(L, int(n), 0);
    for (std::size_t i = 0; i < n; ++i) {
        const double v = value(i);
        if (boolean) lua_pushboolean(L, v != 0);
        else if (integer) lua_pushinteger(L, lua_Integer(v));
        else lua_pushnumber(L, v);
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
}

template<class F>
void pushVec(lua_State* L, std::size_t n, F&& value, int dims = 3) {
    static const char* names[] = {"x", "y", "z", "w"};
    lua_createtable(L, 0, dims);
    for (int a = 0; a < dims; ++a) {
        pushColumn(L, n, [&](std::size_t i) { return value(i, a); }, false, false);
        lua_setfield(L, -2, names[a]);
    }
}

double columnAt(lua_State* L, int column, std::size_t i, const char* axis, const std::string& where) {
    if (axis) {
        lua_getfield(L, column, axis);
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure(where + "." + axis + " column was replaced");
        lua_rawgeti(L, -1, lua_Integer(i + 1));
        lua_remove(L, -2);
    } else {
        lua_rawgeti(L, column, lua_Integer(i + 1));
    }
    if (lua_type(L, -1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, -1)))
        throw Failure(where + "[" + std::to_string(i + 1) + "]: expected a finite number");
    const double v = lua_tonumber(L, -1);
    lua_pop(L, 1);
    return v;
}

int query(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    if (lua_type(L, 2) != LUA_TTABLE) throw Failure("query expects an array of component names");
    if (lua_type(L, 3) != LUA_TFUNCTION) throw Failure("query expects a function(batch)");
    std::vector<Column> columns;
    for (const auto& name : stringsAt(L, 2, "component name")) columns.push_back(columnOf(vm, call, name));
    if (columns.empty()) throw Failure("query needs at least one component");
    std::vector<std::uint32_t> types;
    std::vector<char> writes;
    for (const auto& c : columns) {
        types.push_back(c.type);
        writes.push_back(c.write ? 1 : 0);
    }
    std::vector<EntityHandle> handles;
    fail(call.ctx->join(types, writes, handles));
    const auto& view = call.ctx->view();
    const auto n = handles.size();

    lua_createtable(L, 0, int(2 + 2 * columns.size()));
    const int batch = lua_gettop(L);
    lua_pushinteger(L, lua_Integer(n));
    lua_setfield(L, batch, "n");
    pushColumn(L, n, [&](std::size_t i) { return double(encode(handles[i])); }, true, false);
    lua_setfield(L, batch, "entity");
    std::set<std::string> aliases{"n", "entity"};
    // Values as handed to Lua. Only values the callback changed are written back, so ctx:set calls
    // made inside the callback are not overwritten by untouched batch values.
    std::vector<std::vector<Transform>> originalTransforms(columns.size());
    std::vector<std::vector<double>> originalRecords(columns.size());
    for (std::size_t k = 0; k < columns.size(); ++k) {
        const auto& c = columns[k];
        lua_createtable(L, 0, 4);
        if (!c.component) {
            std::vector<const Transform*> rows;
            for (auto h : handles) rows.push_back(view.find<Transform>(h));
            for (auto* row : rows) originalTransforms[k].push_back(*row);
            pushVec(L, n, [&](std::size_t i, int a) { return double(a == 0 ? rows[i]->position.x : a == 1 ? rows[i]->position.y : rows[i]->position.z); });
            lua_setfield(L, -2, "position");
            pushVec(L, n, [&](std::size_t i, int a) { return double(a == 0 ? rows[i]->scale.x : a == 1 ? rows[i]->scale.y : rows[i]->scale.z); });
            lua_setfield(L, -2, "scale");
            pushVec(L, n, [&](std::size_t i, int a) {
                const auto& q = rows[i]->rotation;
                return double(a == 0 ? q.x : a == 1 ? q.y : a == 2 ? q.z : q.w);
            }, 4);
            lua_setfield(L, -2, "rotation");
        } else {
            std::vector<const double*> rows;
            for (auto h : handles) rows.push_back(view.record(c.type, h));
            for (auto* row : rows) originalRecords[k].insert(originalRecords[k].end(), row, row + c.component->stride);
            for (const auto& f : c.component->fields) {
                if (f.kind == Kind::Vec3)
                    pushVec(L, n, [&](std::size_t i, int a) { return rows[i][f.offset + std::size_t(a)]; });
                else if (f.kind == Kind::Entity)
                    pushColumn(L, n, [&](std::size_t i) {
                        return double(encode({0, std::uint32_t(rows[i][f.offset]), std::uint32_t(rows[i][f.offset + 1])}));
                    }, true, false);
                else
                    pushColumn(L, n, [&](std::size_t i) { return rows[i][f.offset]; }, f.kind == Kind::Integer,
                               f.kind == Kind::Boolean);
                lua_setfield(L, -2, f.name.c_str());
            }
        }
        lua_pushvalue(L, -1);
        lua_setfield(L, batch, c.name.c_str());
        const auto alias = c.name.substr(c.name.rfind('.') + 1);
        if (aliases.insert(alias).second) lua_setfield(L, batch, alias.c_str());
        else lua_pop(L, 1);
    }
    lua_pushvalue(L, 3);
    lua_pushvalue(L, batch);
    lua_call(L, 1, 0);

    // Parse every column first so a bad value leaves the whole batch untouched. Read-only columns
    // are compared with the world so a write the system did not declare is reported, not dropped.
    auto changed = [&](const Column& c, std::size_t i, std::string_view field) {
        throw Failure("system declares only reads for " + c.name + " but changed " + c.name + "." + std::string(field) +
                      " of entity slot " + std::to_string(handles[i].slot) + "; add it to writes");
    };
    std::vector<std::vector<Transform>> transforms(columns.size());
    std::vector<std::vector<double>> records(columns.size());
    for (std::size_t k = 0; k < columns.size(); ++k) {
        const auto& c = columns[k];
        lua_getfield(L, batch, c.name.c_str());
        const int table = lua_gettop(L);
        if (lua_type(L, table) != LUA_TTABLE) throw Failure(c.name + " batch table was replaced");
        if (!c.component) {
            auto& next = transforms[k];
            next.resize(n);
            for (std::size_t i = 0; i < n; ++i) {
                auto& t = next[i];
                for (auto [key, out] : {std::pair{"position", &t.position}, std::pair{"scale", &t.scale}}) {
                    lua_getfield(L, table, key);
                    const int col = lua_gettop(L);
                    const auto where = c.name + "." + key;
                    *out = {float(columnAt(L, col, i, "x", where)), float(columnAt(L, col, i, "y", where)),
                            float(columnAt(L, col, i, "z", where))};
                    lua_pop(L, 1);
                }
                lua_getfield(L, table, "rotation");
                const int col = lua_gettop(L);
                const auto where = c.name + ".rotation";
                t.rotation = {float(columnAt(L, col, i, "x", where)), float(columnAt(L, col, i, "y", where)),
                              float(columnAt(L, col, i, "z", where)), float(columnAt(L, col, i, "w", where))};
                lua_pop(L, 1);
                const auto& old = originalTransforms[k][i];
                if (!c.write && !(t == old)) changed(c, i, "position, rotation or scale");
                if (!t.valid())
                    throw Failure(c.name + " of entity slot " + std::to_string(handles[i].slot) +
                                  ": needs finite values and a unit quaternion");
            }
        } else {
            const auto& comp = *c.component;
            auto& next = records[k];
            next.resize(n * comp.stride);
            for (const auto& f : comp.fields) {
                lua_getfield(L, table, f.name.c_str());
                const int col = lua_gettop(L);
                const auto where = c.name + "." + f.name;
                if (lua_type(L, col) != LUA_TTABLE) throw Failure(where + " column was replaced");
                for (std::size_t i = 0; i < n; ++i) {
                    double* out = &next[i * comp.stride + f.offset];
                    // The diagnostic text is built only when a value is rejected.
                    auto at = [&] { return where + " of entity slot " + std::to_string(handles[i].slot); };
                    if (f.kind == Kind::Vec3) {
                        for (int a = 0; a < 3; ++a) out[a] = columnAt(L, col, i, a == 0 ? "x" : a == 1 ? "y" : "z", where);
                    } else {
                        lua_rawgeti(L, col, lua_Integer(i + 1));
                        if (!c.write && lua_type(L, -1) == LUA_TNUMBER && f.kind != Kind::Entity) {
                            // Read-only: compare as handed out, without range checks.
                            if (lua_tonumber(L, -1) != originalRecords[k][i * comp.stride + f.offset]) changed(c, i, f.name);
                            out[0] = lua_tonumber(L, -1);
                        } else if (!fastField(L, f, out)) {
                            readField(L, -1, f, out, at());
                        }
                        lua_pop(L, 1);
                    }
                    if (!c.write && !std::equal(out, out + width(f.kind), &originalRecords[k][i * comp.stride + f.offset]))
                        changed(c, i, f.name);
                }
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
    }
    for (std::size_t k = 0; k < columns.size(); ++k) {
        const auto& c = columns[k];
        if (!c.write) continue;
        if (!c.component) {
            for (std::size_t i = 0; i < n; ++i)
                if (!(transforms[k][i] == originalTransforms[k][i])) fail(call.ctx->setTransform(handles[i], transforms[k][i]));
            continue;
        }
        const auto stride = c.component->stride;
        std::vector<double*> rows(n);
        fail(call.ctx->writeRecords(c.type, handles, rows));
        for (std::size_t i = 0; i < n; ++i) {
            const double* next = &records[k][i * stride];
            const double* old = &originalRecords[k][i * stride];
            if (std::equal(next, next + stride, old)) continue;
            double* row = rows[i];
            if (!row) throw Failure(c.name + ": entity lost the component during the batch");
            for (const auto& f : c.component->fields)
                if (!std::equal(next + f.offset, next + f.offset + width(f.kind), old + f.offset))
                    std::copy_n(next + f.offset, width(f.kind), row + f.offset);
        }
    }
    lua_pushinteger(L, lua_Integer(n));
    return 1;
}

EntityHandle entityAt(lua_State* L, int index, Call& call) {
    if (lua_type(L, index) != LUA_TNUMBER || !lua_isinteger(L, index) || lua_tointeger(L, index) <= 0)
        throw Failure("expected an entity id");
    return decode(call.ctx->view().id(), lua_tointeger(L, index));
}

Target targetAt(lua_State* L, int index, Call& call) {
    if (lua_type(L, index) == LUA_TNUMBER && lua_isinteger(L, index) && lua_tointeger(L, index) < 0) {
        const auto token = -lua_tointeger(L, index) - 1;
        if (token >= lua_Integer(call.tokens.size()))
            throw Failure("spawn token is not from this system run");
        return call.tokens[std::size_t(token)];
    }
    return entityAt(L, index, call);
}

void count(Vm& vm, Call& call) {
    if (++call.commands > vm.host->budget.commands)
        throw Failure("command budget of " + std::to_string(vm.host->budget.commands) + " per system run exceeded");
}

// ---------- render resources and engine components -----------------------------------------

enum ResourceKind : std::uint64_t { MeshId = 1, TextureId = 2, MaterialId = 3 };
const char* resourceName(std::uint64_t kind) {
    return kind == MeshId ? "mesh" : kind == TextureId ? "texture" : kind == MaterialId ? "material" : "unknown";
}

// Resource ids carry their kind in the top byte so a material passed as a mesh is diagnosed.
template<class H>
lua_Integer encodeResource(H h, ResourceKind kind) {
    if (h.generation >= (1u << 24)) throw Failure("resource generation overflow; restart the preview");
    return lua_Integer((std::uint64_t(kind) << 56) | (std::uint64_t(h.generation) << 32) | h.slot);
}

template<class H>
H resourceAt(lua_State* L, int index, ResourceKind kind, const std::string& where) {
    if (lua_type(L, index) != LUA_TNUMBER || !lua_isinteger(L, index) || lua_tointeger(L, index) <= 0)
        throw Failure(where + ": expected a " + resourceName(kind) + " id");
    const auto bits = std::uint64_t(lua_tointeger(L, index));
    if ((bits >> 56) != kind)
        throw Failure(where + ": expected a " + resourceName(kind) + " id, got a " + resourceName(bits >> 56) + " id");
    return H{std::uint32_t(bits & 0xffffffffu), std::uint32_t((bits >> 32) & 0xffffffu)};
}

render::Resources& resourcesOf(Vm& vm) {
    if (!vm.host->services.resources) throw Failure("rendering is not enabled for this game");
    return *vm.host->services.resources;
}

render::Resources::Transaction& transactionOf(Vm& vm, Call& call) {
    if (!call.transaction) call.transaction.emplace(resourcesOf(vm).begin());
    return *call.transaction;
}

// Error paths from render validation count from 0; Lua tables count from 1.
std::string luaPath(const Error& error) {
    std::string path = error.path;
    const auto open = path.rfind('['), close = path.rfind(']');
    if (open != std::string::npos && close != std::string::npos && close > open + 1) {
        const auto inner = path.substr(open + 1, close - open - 1);
        if (std::all_of(inner.begin(), inner.end(), [](char c) { return c >= '0' && c <= '9'; }))
            path = path.substr(0, open + 1) + std::to_string(std::stoull(inner) + 1) + path.substr(close);
    }
    return path + ": " + error.message;
}

void onlyKeys(lua_State* L, int index, const std::string& where, std::initializer_list<const char*> keys) {
    index = lua_absindex(L, index);
    lua_pushnil(L);
    while (lua_next(L, index)) {
        if (lua_type(L, -2) != LUA_TSTRING) throw Failure(where + " keys must be strings");
        const char* key = lua_tostring(L, -2);
        if (std::none_of(keys.begin(), keys.end(), [&](const char* k) { return std::strcmp(k, key) == 0; })) {
            std::string list;
            for (auto* k : keys) list += std::string(list.empty() ? "" : ", ") + k;
            throw Failure(where + " has no field " + key + " (fields: " + list + ")");
        }
        lua_pop(L, 1);
    }
}

double numberOpt(lua_State* L, int index, const char* key, double fallback, const std::string& where) {
    lua_getfield(L, index, key);
    double v = fallback;
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, -1)))
            throw Failure(where + "." + key + ": expected a finite number, got " + luaL_typename(L, -1));
        v = lua_tonumber(L, -1);
    }
    lua_pop(L, 1);
    return v;
}

bool booleanOpt(lua_State* L, int index, const char* key, bool fallback, const std::string& where) {
    lua_getfield(L, index, key);
    bool v = fallback;
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TBOOLEAN) throw Failure(where + "." + key + ": expected a boolean, got " + luaL_typename(L, -1));
        v = lua_toboolean(L, -1);
    }
    lua_pop(L, 1);
    return v;
}

std::string textOpt(lua_State* L, int index, const char* key, std::string fallback, const std::string& where) {
    lua_getfield(L, index, key);
    if (!lua_isnil(L, -1)) fallback = stringAt(L, -1, (where + "." + key).c_str());
    lua_pop(L, 1);
    return fallback;
}

std::uint32_t maskOpt(lua_State* L, int index, const char* key, std::uint32_t fallback, const std::string& where) {
    const double v = numberOpt(L, index, key, fallback, where);
    if (v < 0 || v > 4294967295.0 || v != std::floor(v)) throw Failure(where + "." + key + ": expected an integer mask");
    return std::uint32_t(v);
}

// Flat array of numbers, for example positions = {x1, y1, z1, x2, ...}.
std::vector<double> numbersOpt(lua_State* L, int index, const char* key, const std::string& where) {
    std::vector<double> out;
    lua_getfield(L, index, key);
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure(where + "." + key + ": expected an array of numbers");
        const auto n = lua_rawlen(L, -1);
        out.reserve(n);
        for (lua_Unsigned i = 1; i <= n; ++i) {
            lua_rawgeti(L, -1, lua_Integer(i));
            if (lua_type(L, -1) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, -1)))
                throw Failure(where + "." + key + "[" + std::to_string(i) + "]: expected a finite number, got " + luaL_typename(L, -1));
            out.push_back(lua_tonumber(L, -1));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    return out;
}

// {r, g, b[, a]} or {r = , g = , b = [, a = ]}.
render::Color colorOpt(lua_State* L, int index, const char* key, render::Color fallback, const std::string& where) {
    lua_getfield(L, index, key);
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure(where + "." + key + ": expected {r, g, b, a}");
        float c[4]{fallback.r, fallback.g, fallback.b, 1};
        for (int i = 0; i < 4; ++i) {
            lua_rawgeti(L, -1, i + 1);
            if (lua_isnil(L, -1)) {
                lua_pop(L, 1);
                lua_getfield(L, -1, i == 0 ? "r" : i == 1 ? "g" : i == 2 ? "b" : "a");
            }
            if (lua_type(L, -1) == LUA_TNUMBER) c[i] = float(lua_tonumber(L, -1));
            else if (i < 3 || !lua_isnil(L, -1)) throw Failure(where + "." + key + ": expected {r, g, b, a} numbers");
            lua_pop(L, 1);
        }
        fallback = {c[0], c[1], c[2], c[3]};
    }
    lua_pop(L, 1);
    return fallback;
}

Vec3 vec3Opt(lua_State* L, int index, const char* key, Vec3 fallback, const std::string& where) {
    lua_getfield(L, index, key);
    if (!lua_isnil(L, -1)) {
        double v[3];
        readField(L, -1, vectorField(key), v, where + "." + key);
        fallback = {float(v[0]), float(v[1]), float(v[2])};
    }
    lua_pop(L, 1);
    return fallback;
}

// Up to four numbers, for shader params; exact requires all four.
std::array<float, 4> fourOpt(lua_State* L, int index, const char* key, std::array<float, 4> fallback, const std::string& where,
                             bool exact = false) {
    lua_getfield(L, index, key);
    const bool present = !lua_isnil(L, -1);
    lua_pop(L, 1);
    if (!present) return fallback;
    const auto v = numbersOpt(L, index, key, where);
    if (exact ? v.size() != 4 : v.size() > 4)
        throw Failure(where + "." + key + ": expected " + (exact ? "4 numbers" : "at most 4 numbers") + ", got " + std::to_string(v.size()));
    std::array<float, 4> out{};
    for (std::size_t i = 0; i < v.size(); ++i) out[i] = float(v[i]);
    return out;
}

std::int32_t integerOpt(lua_State* L, int index, const char* key, std::int32_t fallback, const std::string& where) {
    const double v = numberOpt(L, index, key, fallback, where);
    if (v != std::floor(v) || v < -2147483648.0 || v > 2147483647.0) throw Failure(where + "." + key + ": expected a 32-bit integer");
    return std::int32_t(v);
}

void pushFour(lua_State* L, const std::array<float, 4>& v) {
    lua_createtable(L, 4, 0);
    for (int i = 0; i < 4; ++i) {
        lua_pushnumber(L, v[std::size_t(i)]);
        lua_rawseti(L, -2, i + 1);
    }
}

void pushColor(lua_State* L, render::Color c) {
    lua_createtable(L, 4, 0);
    const float v[4]{c.r, c.g, c.b, c.a};
    for (int i = 0; i < 4; ++i) {
        lua_pushnumber(L, v[i]);
        lua_rawseti(L, -2, i + 1);
    }
}

void pushVec3(lua_State* L, Vec3 v) {
    const double d[3]{v.x, v.y, v.z};
    pushField(L, vectorField(""), d);
}

int mesh(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    count(vm, call);
    if (lua_type(L, 2) != LUA_TTABLE) throw Failure("ctx:mesh expects a table");
    onlyKeys(L, 2, "mesh", {"name", "positions", "indices", "normals", "uvs", "colors", "submeshes"});
    render::MeshData m;
    const auto positions = numbersOpt(L, 2, "positions", "mesh");
    if (positions.size() % 3) throw Failure("mesh.positions: " + std::to_string(positions.size()) + " numbers is not a multiple of 3");
    const auto n = positions.size() / 3;
    for (std::size_t i = 0; i < n; ++i)
        m.positions.push_back({float(positions[3 * i]), float(positions[3 * i + 1]), float(positions[3 * i + 2])});
    auto per = [&](const char* key, std::size_t width) {
        auto values = numbersOpt(L, 2, key, "mesh");
        if (!values.empty() && values.size() != n * width)
            throw Failure(std::string("mesh.") + key + ": " + std::to_string(values.size()) + " numbers for " + std::to_string(n) +
                          " vertices, expected " + std::to_string(n * width));
        return values;
    };
    const auto normals = per("normals", 3), uvs = per("uvs", 2), colors = per("colors", 4);
    for (std::size_t i = 0; i < normals.size(); i += 3) m.normals.push_back({float(normals[i]), float(normals[i + 1]), float(normals[i + 2])});
    for (std::size_t i = 0; i < uvs.size(); i += 2) m.uvs.push_back({float(uvs[i]), float(uvs[i + 1])});
    for (std::size_t i = 0; i < colors.size(); i += 4)
        m.colors.push_back({float(colors[i]), float(colors[i + 1]), float(colors[i + 2]), float(colors[i + 3])});
    const auto indices = numbersOpt(L, 2, "indices", "mesh");
    for (std::size_t i = 0; i < indices.size(); ++i) {
        const double v = indices[i];
        if (v < 1 || v > double(n) || v != std::floor(v))
            throw Failure("mesh.indices[" + std::to_string(i + 1) + "]: index " + std::to_string(std::llround(v)) + " is outside 1.." +
                          std::to_string(n) + " (indices start at 1)");
        m.indices.push_back(std::uint32_t(v) - 1);
    }
    lua_getfield(L, 2, "submeshes");
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure("mesh.submeshes: expected an array of {first, count, slot}");
        const int list = lua_gettop(L);
        for (lua_Unsigned i = 1; i <= lua_rawlen(L, list); ++i) {
            lua_rawgeti(L, list, lua_Integer(i));
            const auto where = "mesh.submeshes[" + std::to_string(i) + "]";
            if (lua_type(L, -1) != LUA_TTABLE) throw Failure(where + ": expected {first, count, slot}");
            const int item = lua_gettop(L);
            onlyKeys(L, item, where, {"first", "count", "slot"});
            const double first = numberOpt(L, item, "first", 1, where), count = numberOpt(L, item, "count", 0, where),
                         slot = numberOpt(L, item, "slot", 1, where);
            if (first < 1 || count < 0 || slot < 1 || slot > double(render::maxSlots) || first != std::floor(first) ||
                count != std::floor(count) || slot != std::floor(slot))
                throw Failure(where + ": first and slot start at 1, slot is at most " + std::to_string(render::maxSlots));
            m.submeshes.push_back({std::uint32_t(first) - 1, std::uint32_t(count), std::uint32_t(slot) - 1});
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    if (m.normals.empty() && !m.positions.empty() && !m.indices.empty()) fail(render::computeNormals(m));
    const auto name = textOpt(L, 2, "name", {}, "mesh");
    auto handle = transactionOf(vm, call).mesh(std::move(m), name);
    if (auto* error = std::get_if<Error>(&handle)) throw Failure(luaPath(*error));
    lua_pushinteger(L, encodeResource(std::get<render::MeshHandle>(handle), MeshId));
    return 1;
}

int texture(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    count(vm, call);
    if (lua_type(L, 2) != LUA_TTABLE) throw Failure("ctx:texture expects a table");
    onlyKeys(L, 2, "texture", {"name", "width", "height", "format", "srgb", "filter", "wrap", "pixels"});
    render::TextureData t;
    const double w = numberOpt(L, 2, "width", 0, "texture"), h = numberOpt(L, 2, "height", 0, "texture");
    if (w < 1 || h < 1 || w > 16384 || h > 16384 || w != std::floor(w) || h != std::floor(h))
        throw Failure("texture: width and height must be integers 1..16384");
    t.width = std::uint32_t(w);
    t.height = std::uint32_t(h);
    const auto format = textOpt(L, 2, "format", "rgba8", "texture"), filter = textOpt(L, 2, "filter", "linear", "texture"),
               wrap = textOpt(L, 2, "wrap", "repeat", "texture");
    if (format != "rgba8" && format != "r8") throw Failure("texture.format: expected 'rgba8' or 'r8'");
    if (filter != "linear" && filter != "nearest") throw Failure("texture.filter: expected 'linear' or 'nearest'");
    if (wrap != "repeat" && wrap != "clamp") throw Failure("texture.wrap: expected 'repeat' or 'clamp'");
    t.format = format == "r8" ? render::PixelFormat::R8 : render::PixelFormat::RGBA8;
    t.filter = filter == "nearest" ? render::Filter::Nearest : render::Filter::Linear;
    t.wrap = wrap == "clamp" ? render::Wrap::Clamp : render::Wrap::Repeat;
    t.srgb = booleanOpt(L, 2, "srgb", t.format == render::PixelFormat::RGBA8, "texture");
    const auto pixels = numbersOpt(L, 2, "pixels", "texture");
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        if (pixels[i] < 0 || pixels[i] > 255 || pixels[i] != std::floor(pixels[i]))
            throw Failure("texture.pixels[" + std::to_string(i + 1) + "]: expected an integer 0..255");
        t.pixels.push_back(std::uint8_t(pixels[i]));
    }
    auto handle = transactionOf(vm, call).texture(std::move(t), textOpt(L, 2, "name", {}, "texture"));
    if (auto* error = std::get_if<Error>(&handle)) throw Failure(luaPath(*error));
    lua_pushinteger(L, encodeResource(std::get<render::TextureHandle>(handle), TextureId));
    return 1;
}

int material(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    count(vm, call);
    if (lua_type(L, 2) != LUA_TTABLE) throw Failure("ctx:material expects a table");
    onlyKeys(L, 2, "material", {"name", "base_color", "texture", "metallic", "roughness", "emissive", "normal_texture",
                                "alpha", "cutoff", "double_sided", "unlit", "shader", "params"});
    render::MaterialData m;
    m.baseColor = colorOpt(L, 2, "base_color", m.baseColor, "material");
    m.metallic = float(numberOpt(L, 2, "metallic", m.metallic, "material"));
    m.roughness = float(numberOpt(L, 2, "roughness", m.roughness, "material"));
    m.cutoff = float(numberOpt(L, 2, "cutoff", m.cutoff, "material"));
    m.emissive = vec3Opt(L, 2, "emissive", m.emissive, "material");
    m.doubleSided = booleanOpt(L, 2, "double_sided", false, "material");
    m.unlit = booleanOpt(L, 2, "unlit", false, "material");
    m.shader = textOpt(L, 2, "shader", {}, "material");
    m.params = fourOpt(L, 2, "params", m.params, "material");
    const auto alpha = textOpt(L, 2, "alpha", "opaque", "material");
    if (alpha != "opaque" && alpha != "mask" && alpha != "blend") throw Failure("material.alpha: expected 'opaque', 'mask' or 'blend'");
    m.alpha = alpha == "mask" ? render::AlphaMode::Mask : alpha == "blend" ? render::AlphaMode::Blend : render::AlphaMode::Opaque;
    for (auto [key, out] : {std::pair{"texture", &m.baseTexture}, std::pair{"normal_texture", &m.normalTexture}}) {
        lua_getfield(L, 2, key);
        if (!lua_isnil(L, -1)) *out = resourceAt<render::TextureHandle>(L, -1, TextureId, std::string("material.") + key);
        lua_pop(L, 1);
    }
    auto handle = transactionOf(vm, call).material(m, textOpt(L, 2, "name", {}, "material"));
    if (auto* error = std::get_if<Error>(&handle)) throw Failure(luaPath(*error));
    lua_pushinteger(L, encodeResource(std::get<render::MaterialHandle>(handle), MaterialId));
    return 1;
}

void pushImported(lua_State* L, const Imported& model) {
    lua_createtable(L, 0, 4);
    lua_pushinteger(L, encodeResource(model.mesh, MeshId));
    lua_setfield(L, -2, "mesh");
    lua_createtable(L, int(model.materials.size()), 0);
    for (std::size_t i = 0; i < model.materials.size(); ++i) {
        lua_pushinteger(L, encodeResource(model.materials[i], MaterialId));
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    lua_setfield(L, -2, "materials");
    pushVec3(L, model.bounds.low);
    lua_setfield(L, -2, "low");
    pushVec3(L, model.bounds.high);
    lua_setfield(L, -2, "high");
}

// Imports once per path; later calls return the same resources.
// Digest of imported model data, so a replay notices a changed asset file.
std::uint64_t assetDigest(const render::ModelData& model) {
    base::Hasher h;
    const auto& m = model.mesh;
    h.u64(m.positions.size()).u64(m.indices.size());
    for (const auto& p : m.positions) hashValue(h, p);
    for (const auto& n : m.normals) hashValue(h, n);
    for (const auto& uv : m.uvs) h.f32(uv.x).f32(uv.y);
    for (const auto& c : m.colors) render::hashValue(h, c);
    for (const auto i : m.indices) h.u64(i);
    for (const auto& s : m.submeshes) h.u64(s.first).u64(s.count).u64(s.slot);
    for (const auto& material : model.materials) {
        render::hashValue(h, material.baseColor);
        h.f32(material.metallic).f32(material.roughness).u64(std::uint64_t(material.alpha)).f32(material.cutoff);
        hashValue(h, material.emissive);
        h.boolean(material.doubleSided).boolean(material.unlit).boolean(material.distanceField).text(material.shader);
        render::hashFour(h, material.params);
    }
    return h.value();
}

int declareGenerator(lua_State* L, Vm& vm) {
    if (!vm.module->registering) throw Failure("api.generator is only available inside register");
    if (lua_type(L, 1) != LUA_TTABLE) throw Failure("api.generator expects a table");
    onlyKeys(L, 1, "generator", {"key", "op", "params", "inputs", "seed", "lifetime", "rings"});
    content::Node node;
    node.key = textOpt(L, 1, "key", "", "generator");
    node.op = textOpt(L, 1, "op", "", "generator");
    node.seed = maskOpt(L, 1, "seed", 0, "generator");
    const auto lifetime = textOpt(L, 1, "lifetime", "static", "generator");
    if (lifetime == "load") node.lifetime = content::Lifetime::Load;
    else if (lifetime != "static") throw Failure("api.generator expects lifetime static or load");
    lua_getfield(L, 1, "inputs");
    node.inputs = stringsAt(L, -1, "generator.inputs");
    lua_pop(L, 1);
    lua_getfield(L, 1, "rings");
    if (!lua_isnil(L, -1)) {
        if (!lua_istable(L,-1)) throw Failure("generator.rings must be an array of contours");
        const auto count = lua_rawlen(L,-1);
        if (!count || count > content::maxContourPoints/3) throw Failure("invalid contour count");
        std::size_t remaining = content::maxContourPoints;
        for (std::size_t k = 1; k <= count; ++k) {
            lua_rawgeti(L,-1,lua_Integer(k));
            const auto n = lua_rawlen(L,-1);
            if (!lua_istable(L,-1) || n < 6 || n%2 || n/2 > remaining)
                throw Failure("generator.rings[" + std::to_string(k) + "]: expected finite x,y pairs within point budget");
            remaining -= n/2;
            auto& ring = node.rings.emplace_back();
            ring.reserve(n/2);
            for (std::size_t i = 1; i <= n; i += 2) {
                lua_rawgeti(L,-1,lua_Integer(i));
                lua_rawgeti(L,-2,lua_Integer(i+1));
                if (lua_type(L,-1) != LUA_TNUMBER || lua_type(L,-2) != LUA_TNUMBER)
                    throw Failure("generator.rings: expected numeric coordinates");
                ring.push_back({float(lua_tonumber(L,-2)),float(lua_tonumber(L,-1))});
                lua_pop(L,2);
            }
            lua_pop(L,1);
        }
    }
    lua_pop(L,1);
    lua_getfield(L, 1, "params");
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure("generator.params must be a table");
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            const auto name = stringAt(L, -2, "generator parameter name");
            if (lua_type(L, -1) != LUA_TNUMBER) throw Failure("generator.params." + name + " must be a number");
            node.params.emplace(name, lua_tonumber(L, -1));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    luaL_where(L, 1);
    node.location = lua_tostring(L, -1);
    while (!node.location.empty() && (node.location.back() == ':' || node.location.back() == ' ')) node.location.pop_back();
    lua_pop(L, 1);
    vm.module->generators.push_back(std::move(node));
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

int model(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    const auto path = stringAt(L, 2, "model path");
    if (path.find('\0') != std::string::npos) throw Failure("model path contains NUL");
    auto& resources = resourcesOf(vm);
    auto& staging = *vm.host->staging;
    for (auto* cache : {&call.models, &staging.pendingModels, &staging.models}) {
        auto it = cache->find(path);
        if (it != cache->end() && resources.known(it->second.mesh)) {
            pushImported(L, it->second);
            return 1;
        }
    }
    if (!vm.host->services.importModel) throw Failure("model import is not enabled for this game");
    count(vm, call);
    auto imported = vm.host->services.importModel(path);
    if (auto* error = std::get_if<Error>(&imported)) throw Failure("model " + path + ": " + error->message);
    auto& data = std::get<render::ModelData>(imported);
    vm.host->assets[path] = base::hex(assetDigest(data));
    auto& transaction = transactionOf(vm, call);
    Imported entry;
    entry.bounds = render::bounds(data.mesh);
    auto meshHandle = transaction.mesh(std::move(data.mesh), path);
    if (auto* error = std::get_if<Error>(&meshHandle)) throw Failure("model " + path + ": " + luaPath(*error));
    entry.mesh = std::get<render::MeshHandle>(meshHandle);
    for (std::size_t i = 0; i < data.materials.size(); ++i) {
        auto materialHandle = transaction.material(data.materials[i], path + "#" + std::to_string(i + 1));
        if (auto* error = std::get_if<Error>(&materialHandle)) throw Failure("model " + path + ": " + luaPath(*error));
        entry.materials.push_back(std::get<render::MaterialHandle>(materialHandle));
    }
    call.models[path] = entry;
    pushImported(L, entry);
    return 1;
}

render::MeshInstance instanceFrom(lua_State* L, int index, Vm& vm, render::MeshInstance base) {
    const std::string where = "core.MeshInstance";
    index = lua_absindex(L, index);
    if (lua_type(L, index) != LUA_TTABLE) throw Failure(where + " values must be a table");
    onlyKeys(L, index, where, {"mesh", "materials", "tint", "layers", "cast_shadows", "pickable", "params"});
    auto& resources = resourcesOf(vm);
    lua_getfield(L, index, "mesh");
    if (!lua_isnil(L, -1)) base.mesh = resourceAt<render::MeshHandle>(L, -1, MeshId, where + ".mesh");
    lua_pop(L, 1);
    lua_getfield(L, index, "materials");
    if (!lua_isnil(L, -1)) {
        if (lua_type(L, -1) != LUA_TTABLE) throw Failure(where + ".materials: expected an array of material ids");
        base.materials = {};
        const auto n = lua_rawlen(L, -1);
        if (n > render::maxSlots) throw Failure(where + ".materials: at most " + std::to_string(render::maxSlots) + " slots");
        for (lua_Unsigned i = 1; i <= n; ++i) {
            lua_rawgeti(L, -1, lua_Integer(i));
            base.materials[i - 1] = resourceAt<render::MaterialHandle>(L, -1, MaterialId, where + ".materials[" + std::to_string(i) + "]");
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    base.tint = colorOpt(L, index, "tint", base.tint, where);
    base.layers = maskOpt(L, index, "layers", base.layers, where);
    base.castShadows = booleanOpt(L, index, "cast_shadows", base.castShadows, where);
    base.pickable = booleanOpt(L, index, "pickable", base.pickable, where);
    base.params = fourOpt(L, index, "params", base.params, where);
    if (!resources.known(base.mesh)) throw Failure(where + ".mesh: mesh was released, rolled back or never created");
    const auto* mesh = resources.staged(base.mesh);
    std::array<bool, render::maxSlots> used{};
    if (mesh->submeshes.empty()) used[0] = true;
    for (const auto& s : mesh->submeshes) used[s.slot] = true;
    for (std::size_t slot = 0; slot < render::maxSlots; ++slot) {
        if (!used[slot]) continue;
        const auto at = where + ".materials[" + std::to_string(slot + 1) + "]";
        if (!base.materials[slot]) throw Failure(at + ": the mesh uses this slot but no material is given");
        if (!resources.known(base.materials[slot])) throw Failure(at + ": material was released, rolled back or never created");
    }
    const auto& c = base.tint;
    if (!std::isfinite(c.r) || !std::isfinite(c.g) || !std::isfinite(c.b) || !(c.a >= 0 && c.a <= 1))
        throw Failure(where + ".tint: must be finite with alpha within 0..1");
    return base;
}

void pushInstance(lua_State* L, const render::MeshInstance& instance) {
    lua_createtable(L, 0, 7);
    lua_pushinteger(L, encodeResource(instance.mesh, MeshId));
    lua_setfield(L, -2, "mesh");
    lua_createtable(L, int(render::maxSlots), 0);
    for (std::size_t i = 0; i < render::maxSlots; ++i)
        if (instance.materials[i]) {
            lua_pushinteger(L, encodeResource(instance.materials[i], MaterialId));
            lua_rawseti(L, -2, lua_Integer(i + 1));
        }
    lua_setfield(L, -2, "materials");
    pushColor(L, instance.tint);
    lua_setfield(L, -2, "tint");
    lua_pushinteger(L, instance.layers);
    lua_setfield(L, -2, "layers");
    lua_pushboolean(L, instance.castShadows);
    lua_setfield(L, -2, "cast_shadows");
    lua_pushboolean(L, instance.pickable);
    lua_setfield(L, -2, "pickable");
    pushFour(L, instance.params);
    lua_setfield(L, -2, "params");
}

render::Canvas canvasFrom(lua_State* L, int index, Vm&, render::Canvas base) {
    const std::string where = "core.Canvas";
    index = lua_absindex(L, index);
    if (lua_type(L, index) != LUA_TTABLE) throw Failure(where + " values must be a table");
    onlyKeys(L, index, where, {"layer", "order"});
    base.layer = integerOpt(L, index, "layer", base.layer, where);
    base.order = integerOpt(L, index, "order", base.order, where);
    return base;
}

void pushCanvas(lua_State* L, const render::Canvas& canvas) {
    lua_createtable(L, 0, 2);
    lua_pushinteger(L, canvas.layer);
    lua_setfield(L, -2, "layer");
    lua_pushinteger(L, canvas.order);
    lua_setfield(L, -2, "order");
}

render::Light lightFrom(lua_State* L, int index, Vm&, render::Light base) {
    const std::string where = "core.Light";
    index = lua_absindex(L, index);
    if (lua_type(L, index) != LUA_TTABLE) throw Failure(where + " values must be a table");
    onlyKeys(L, index, where, {"kind", "color", "intensity", "range", "inner", "outer", "cast_shadows"});
    const auto kind = textOpt(L, index, "kind", std::string(render::kindName(base.kind)), where);
    if (kind == "directional") base.kind = render::LightKind::Directional;
    else if (kind == "point") base.kind = render::LightKind::Point;
    else if (kind == "spot") base.kind = render::LightKind::Spot;
    else throw Failure(where + ".kind: expected 'directional', 'point' or 'spot'");
    base.color = vec3Opt(L, index, "color", base.color, where);
    base.intensity = float(numberOpt(L, index, "intensity", base.intensity, where));
    base.range = float(numberOpt(L, index, "range", base.range, where));
    base.inner = float(numberOpt(L, index, "inner", base.inner, where));
    base.outer = float(numberOpt(L, index, "outer", base.outer, where));
    base.castShadows = booleanOpt(L, index, "cast_shadows", base.castShadows, where);
    fail(render::validate(base));
    return base;
}

void pushLight(lua_State* L, const render::Light& light) {
    lua_createtable(L, 0, 7);
    lua_pushstring(L, render::kindName(light.kind).data());
    lua_setfield(L, -2, "kind");
    pushVec3(L, light.color);
    lua_setfield(L, -2, "color");
    for (auto [key, v] : {std::pair{"intensity", light.intensity}, std::pair{"range", light.range},
                          std::pair{"inner", light.inner}, std::pair{"outer", light.outer}}) {
        lua_pushnumber(L, v);
        lua_setfield(L, -2, key);
    }
    lua_pushboolean(L, light.castShadows);
    lua_setfield(L, -2, "cast_shadows");
}

render::Lens lensFrom(lua_State* L, int index, Vm&, render::Lens base) {
    const std::string where = "core.Lens";
    index = lua_absindex(L, index);
    if (lua_type(L, index) != LUA_TTABLE) throw Failure(where + " values must be a table");
    onlyKeys(L, index, where, {"orthographic", "fov", "height", "near", "far", "layers", "viewport", "order"});
    base.orthographic = booleanOpt(L, index, "orthographic", base.orthographic, where);
    base.fovY = float(numberOpt(L, index, "fov", base.fovY, where));
    base.height = float(numberOpt(L, index, "height", base.height, where));
    base.nearPlane = float(numberOpt(L, index, "near", base.nearPlane, where));
    base.farPlane = float(numberOpt(L, index, "far", base.farPlane, where));
    base.layers = maskOpt(L, index, "layers", base.layers, where);
    base.viewport = fourOpt(L, index, "viewport", base.viewport, where, true);
    base.order = integerOpt(L, index, "order", base.order, where);
    fail(render::validate(base));
    return base;
}

void pushLens(lua_State* L, const render::Lens& lens) {
    lua_createtable(L, 0, 6);
    lua_pushboolean(L, lens.orthographic);
    lua_setfield(L, -2, "orthographic");
    for (auto [key, v] : {std::pair{"fov", lens.fovY}, std::pair{"height", lens.height}, std::pair{"near", lens.nearPlane},
                          std::pair{"far", lens.farPlane}}) {
        lua_pushnumber(L, v);
        lua_setfield(L, -2, key);
    }
    lua_pushinteger(L, lens.layers);
    lua_setfield(L, -2, "layers");
    pushFour(L, lens.viewport);
    lua_setfield(L, -2, "viewport");
    lua_pushinteger(L, lens.order);
    lua_setfield(L, -2, "order");
}

// Engine components with Lua bindings. Batches cover module components and core.Transform only.
template<class T, T (*From)(lua_State*, int, Vm&, T), void (*Push)(lua_State*, const T&)>
struct Engine {
    static void installed(Call& call, const std::string& name) {
        if (!call.ctx->view().hasComponentName(name)) throw Failure(name + " is not installed in this game");
    }
    static void declared(Call& call, const std::string& name, bool write) {
        installed(call, name);
        if (!call.ctx->declared(name, write))
            throw Failure("system does not declare " + std::string(write ? "writes" : "reads") + " for " + name);
    }
    static int get(lua_State* L, Call& call, EntityHandle h, const std::string& name) {
        declared(call, name, false);
        const auto* value = call.ctx->read<T>(h);
        if (!value) return 0;
        Push(L, *value);
        return 1;
    }
    static void set(lua_State* L, Vm& vm, Call& call, EntityHandle h, const std::string& name, int index) {
        declared(call, name, true);
        auto* value = call.ctx->write<T>(h);
        if (!value) throw Failure("entity has no " + name);
        *value = From(L, index, vm, *value);
    }
    static void add(lua_State* L, Vm& vm, Call& call, Target target, const std::string& name, int index) {
        installed(call, name);
        call.ctx->commands().add<T>(target, From(L, index, vm, T{}));
    }
    static void remove(Call& call, Target target, const std::string& name) {
        installed(call, name);
        call.ctx->commands().remove<T>(target);
    }
};
using InstanceBinding = Engine<render::MeshInstance, instanceFrom, pushInstance>;
using LightBinding = Engine<render::Light, lightFrom, pushLight>;
using LensBinding = Engine<render::Lens, lensFrom, pushLens>;
using CanvasBinding = Engine<render::Canvas, canvasFrom, pushCanvas>;

// Runs f with the binding for an engine component name; returns false for other names.
template<class F>
bool withEngine(const std::string& name, F&& f) {
    if (name == "core.MeshInstance") return f(InstanceBinding{}), true;
    if (name == "core.Light") return f(LightBinding{}), true;
    if (name == "core.Lens") return f(LensBinding{}), true;
    if (name == "core.Canvas") return f(CanvasBinding{}), true;
    return false;
}

int get(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    const auto h = entityAt(L, 2, call);
    const auto name = stringAt(L, 3, "component name");
    int pushed = 0;
    if (withEngine(name, [&](auto binding) { pushed = binding.get(L, call, h, name); })) return pushed;
    const auto c = columnOf(vm, call, name);
    if (!c.component) {
        const auto* t = call.ctx->view().find<Transform>(h);
        if (!t || !call.ctx->view().alive(h)) return 0;
        lua_createtable(L, 0, 3);
        const double p[3]{t->position.x, t->position.y, t->position.z}, s[3]{t->scale.x, t->scale.y, t->scale.z};
        pushField(L, vectorField(""), p);
        lua_setfield(L, -2, "position");
        pushField(L, vectorField(""), s);
        lua_setfield(L, -2, "scale");
        lua_createtable(L, 4, 0);
        const float q[4]{t->rotation.x, t->rotation.y, t->rotation.z, t->rotation.w};
        for (int i = 0; i < 4; ++i) {
            lua_pushnumber(L, q[i]);
            lua_rawseti(L, -2, i + 1);
        }
        lua_setfield(L, -2, "rotation");
        return 1;
    }
    const double* row = call.ctx->view().record(c.type, h);
    if (!row) return 0;
    lua_createtable(L, 0, int(c.component->fields.size()));
    for (const auto& f : c.component->fields) {
        pushField(L, f, row + f.offset);
        lua_setfield(L, -2, f.name.c_str());
    }
    return 1;
}

int set(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    const auto h = entityAt(L, 2, call);
    const auto name = stringAt(L, 3, "component name");
    if (withEngine(name, [&](auto binding) { binding.set(L, vm, call, h, name, 4); })) return 0;
    const auto c = columnOf(vm, call, name);
    if (!c.write) throw Failure("system does not declare writes for " + c.name);
    if (!c.component) {
        const auto* t = call.ctx->view().find<Transform>(h);
        if (!t) throw Failure("entity has no core.Transform; add one with ctx:add");
        fail(call.ctx->setTransform(h, transformFrom(L, 4, *t)));
        return 0;
    }
    double* row = call.ctx->writeRecord(c.type, h);
    if (!row) throw Failure("entity has no " + c.name);
    if (lua_type(L, 4) != LUA_TTABLE) throw Failure(c.name + " values must be a table");
    std::vector<double> next(row, row + c.component->stride);
    lua_pushnil(L);
    while (lua_next(L, 4)) {
        const std::string key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "";
        auto it = std::find_if(c.component->fields.begin(), c.component->fields.end(), [&](const Field& f) { return f.name == key; });
        if (it == c.component->fields.end()) throw Failure(c.name + " has no field " + key);
        readField(L, -1, *it, &next[it->offset], c.name + "." + key);
        lua_pop(L, 1);
    }
    std::copy(next.begin(), next.end(), row);
    return 0;
}

void addTo(lua_State* L, Vm& vm, Call& call, Target target, const std::string& name, int values) {
    count(vm, call);
    if (withEngine(name, [&](auto binding) { binding.add(L, vm, call, target, name, values); })) return;
    if (name == "core.Transform") {
        call.ctx->commands().setTransform(target, transformFrom(L, values, {}));
        return;
    }
    const auto* c = vm.host->find(name);
    if (!c) throw Failure("unknown component " + name);
    call.ctx->commands().addRecord(target, vm.host->types.at(name), recordFrom(L, values, *c));
}

int spawn(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    count(vm, call);
    const auto token = call.ctx->commands().spawn();
    call.tokens.push_back(token);
    bool origin = false;
    if (!lua_isnoneornil(L, 2)) {
        if (lua_type(L, 2) != LUA_TTABLE) throw Failure("spawn expects a table of components");
        std::vector<std::string> names;
        lua_pushnil(L);
        while (lua_next(L, 2)) {
            names.push_back(stringAt(L, -2, "component name"));
            lua_pop(L, 1);
        }
        std::sort(names.begin(), names.end());  // Deterministic command order.
        for (const auto& name : names) {
            lua_getfield(L, 2, name.c_str());
            addTo(L, vm, call, token, name, lua_gettop(L));
            lua_pop(L, 1);
        }
        origin = std::find(names.begin(), names.end(), "core.Origin") != names.end();
    }
    // Games that install core.Origin learn which code made each entity.
    if (!origin && call.ctx->view().componentName<world::Origin>()) {
        world::Origin o;
        o.module = call.module->source.name;
        if (!lua_isnoneornil(L, 3)) o.member = stringAt(L, 3, "generated member key");
        o.system = call.ctx->system();
        luaL_where(L, 1);
        o.location = lua_tostring(L, -1);
        lua_pop(L, 1);
        while (!o.location.empty() && (o.location.back() == ':' || o.location.back() == ' ')) o.location.pop_back();
        o.tick = call.ctx->tick();
        call.ctx->commands().add(token, std::move(o));
    }
    lua_pushinteger(L, -lua_Integer(call.tokens.size()));
    return 1;
}

int add(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    addTo(L, vm, call, targetAt(L, 2, call), stringAt(L, 3, "component name"), 4);
    return 0;
}

int remove(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    const auto target = targetAt(L, 2, call);
    const auto name = stringAt(L, 3, "component name");
    count(vm, call);
    if (withEngine(name, [&](auto binding) { binding.remove(call, target, name); })) return 0;
    const auto* c = vm.host->find(name);
    if (!c) throw Failure("only module and engine components can be removed, not " + name);
    call.ctx->commands().removeRecord(target, vm.host->types.at(name));
    return 0;
}

int destroy(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    const auto target = targetAt(L, 2, call);
    count(vm, call);
    call.ctx->commands().destroy(target);
    return 0;
}

int alive(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    lua_pushboolean(L, lua_isinteger(L, 2) && lua_tointeger(L, 2) > 0 &&
                           call.ctx->alive(decode(call.ctx->view().id(), lua_tointeger(L, 2))));
    return 1;
}

int action(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    lua_pushnumber(L, call.ctx->actions().value(stringAt(L, 2, "action name")));
    return 1;
}
int pressed(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    lua_pushboolean(L, call.ctx->actions().pressed(stringAt(L, 2, "action name")));
    return 1;
}
int released(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    lua_pushboolean(L, call.ctx->actions().released(stringAt(L, 2, "action name")));
    return 1;
}

// ctx:random() in [0, 1), ctx:random(m) in 1..m, ctx:random(m, n) in m..n, like math.random but
// drawn from the system's own seeded stream.
int random(lua_State* L, Vm& vm) {
    auto& call = callOf(vm);
    auto& stream = call.ctx->random();
    const int arguments = lua_gettop(L) - 1;
    if (arguments == 0) {
        lua_pushnumber(L, stream.uniform());
        return 1;
    }
    auto integer = [&](int index) {
        if (!lua_isinteger(L, index)) throw Failure("random bounds must be integers");
        return lua_tointeger(L, index);
    };
    const lua_Integer low = arguments == 1 ? 1 : integer(2), high = integer(arguments == 1 ? 2 : 3);
    if (arguments > 2) throw Failure("random takes at most two bounds");
    if (low > high) throw Failure("random interval is empty");
    lua_pushinteger(L, stream.range(low, high));
    return 1;
}

int metric(lua_State* L, Vm& vm) {
    callOf(vm);
    const auto name = stringAt(L, 2, "metric name");
    if (name.empty() || name.size() > 48) throw Failure("metric names have 1 to 48 characters");
    if (lua_type(L, 3) != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, 3))) throw Failure("metric value must be finite");
    auto& metrics = vm.host->metrics;
    if (!metrics.contains(name) && metrics.size() >= vm.host->budget.metrics)
        throw Failure("metric budget of " + std::to_string(vm.host->budget.metrics) + " exceeded");
    metrics[name] = lua_tonumber(L, 3);
    return 0;
}

int print(lua_State* L, Vm& vm) {
    std::string line;
    for (int i = 1; i <= lua_gettop(L); ++i) {
        if (i > 1) line += '\t';
        std::size_t length{};
        const char* text = luaL_tolstring(L, i, &length);
        line.append(text, length);
        lua_pop(L, 1);
    }
    line += '\n';
    if (vm.log.size() + line.size() > vm.logLimit) {
        vm.truncated = true;
        return 0;
    }
    vm.log += line;
    return 0;
}

// Copies plain data between VMs for save and restore. Functions and userdata are refused.
void copyValue(lua_State* from, int index, lua_State* to, int depth, std::size_t& budget, const std::string& path) {
    index = lua_absindex(from, index);
    if (!--budget) throw Failure("saved state is too large");
    switch (lua_type(from, index)) {
    case LUA_TNIL: lua_pushnil(to); return;
    case LUA_TBOOLEAN: lua_pushboolean(to, lua_toboolean(from, index)); return;
    case LUA_TNUMBER:
        if (lua_isinteger(from, index)) lua_pushinteger(to, lua_tointeger(from, index));
        else lua_pushnumber(to, lua_tonumber(from, index));
        return;
    case LUA_TSTRING: {
        std::size_t length{};
        const char* text = lua_tolstring(from, index, &length);
        lua_pushlstring(to, text, length);
        return;
    }
    case LUA_TTABLE:
        if (depth > 32) throw Failure("saved state nests deeper than 32 tables at " + path);
        lua_newtable(to);
        lua_pushnil(from);
        while (lua_next(from, index)) {
            const auto key = lua_type(from, -2) == LUA_TSTRING ? std::string(lua_tostring(from, -2)) : std::string("[]");
            copyValue(from, -2, to, depth + 1, budget, path + "." + key);
            copyValue(from, -1, to, depth + 1, budget, path + "." + key);
            lua_rawset(to, -3);
            lua_pop(from, 1);
        }
        return;
    default:
        throw Failure("saved state contains a " + std::string(luaL_typename(from, index)) + " at " + path);
    }
}

Error scriptError(Vm& vm, int status, const std::string& path) {
    std::string message = lua_type(vm.L, -1) == LUA_TSTRING ? lua_tostring(vm.L, -1) : "error object is not a string";
    lua_pop(vm.L, 1);
    if (status == LUA_ERRMEM)
        return Error{ErrorCode::Exhausted, path, "memory budget of " + std::to_string(vm.limit) + " bytes exceeded"};
    if (vm.overrun)
        return Error{ErrorCode::Exhausted, path, "instruction budget of " + std::to_string(vm.instructions) + " exceeded: " + message};
    return Error{ErrorCode::Script, path, message};
}

// Opens the sandboxed libraries, the api table and the ctx object.
void prepare(Vm& vm) {
    lua_State* L = vm.L;
    using Library = std::pair<const char*, lua_CFunction>;
    for (auto [name, open] : {Library{"_G", luaopen_base}, Library{"string", luaopen_string},
                              Library{"table", luaopen_table}, Library{"math", luaopen_math},
                              Library{"utf8", luaopen_utf8}}) {
        luaL_requiref(L, name, open, 1);
        lua_pop(L, 1);
    }
    for (auto name : {"dofile", "loadfile", "load", "collectgarbage", "require"}) {
        lua_pushnil(L);
        lua_setglobal(L, name);
    }
    lua_getglobal(L, "math");
    for (auto name : {"random", "randomseed"}) {
        lua_pushnil(L);
        lua_setfield(L, -2, name);
    }
    lua_pop(L, 1);
    lua_getglobal(L, "string");
    lua_pushnil(L);
    lua_setfield(L, -2, "dump");
    lua_pop(L, 1);
    lua_pushglobaltable(L);
    bind<print>(L, vm, "print");
    lua_pop(L, 1);

    if (luaL_loadbufferx(L, prelude, std::strlen(prelude), "=api", "t") != LUA_OK) throw std::logic_error("api prelude");
    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, guarded<declareComponent>, 1);
    lua_pushlightuserdata(L, &vm);
    lua_pushcclosure(L, guarded<declareSystem>, 1);
    if (lua_pcall(L, 2, 1, 0) != LUA_OK) throw std::logic_error("api prelude");
    bind<declareGenerator>(L, vm, "generator");
    vm.api = luaL_ref(L, LUA_REGISTRYINDEX);

    lua_createtable(L, 0, 16);
    bind<query>(L, vm, "query");
    bind<get>(L, vm, "get");
    bind<set>(L, vm, "set");
    bind<spawn>(L, vm, "spawn");
    bind<add>(L, vm, "add");
    bind<remove>(L, vm, "remove");
    bind<destroy>(L, vm, "destroy");
    bind<alive>(L, vm, "alive");
    bind<action>(L, vm, "action");
    bind<pressed>(L, vm, "pressed");
    bind<released>(L, vm, "released");
    bind<metric>(L, vm, "metric");
    bind<random>(L, vm, "random");
    bind<mesh>(L, vm, "mesh");
    bind<texture>(L, vm, "texture");
    bind<material>(L, vm, "material");
    bind<model>(L, vm, "model");
    bind<generated>(L, vm, "generated");
    vm.ctx = luaL_ref(L, LUA_REGISTRYINDEX);
}
}

std::string_view kindName(Kind kind) noexcept {
    switch (kind) {
    case Kind::Number: return "number";
    case Kind::Integer: return "integer";
    case Kind::Boolean: return "boolean";
    case Kind::Vec3: return "vec3";
    case Kind::Entity: return "entity";
    }
    return "unknown";
}

Result<std::vector<std::unique_ptr<Module>>> Modules::Impl::build(std::vector<Source> sources) {
    std::vector<std::unique_ptr<Module>> loaded;
    std::map<std::string, Module*, std::less<>> byName;
    for (auto& source : sources) {
        if (!identifier(source.name))
            return Error{ErrorCode::InvalidValue, source.path, "module name '" + source.name + "' must be a lowercase identifier"};
        if (byName.contains(source.name)) return Error{ErrorCode::DuplicateComponent, source.path, "module " + source.name + " listed twice"};
        auto module = std::make_unique<Module>();
        module->source = std::move(source);
        const auto& path = module->source.path;
        module->vm = std::make_unique<Vm>(budget, this, module.get());
        auto& vm = *module->vm;
        prepare(vm);
        lua_State* L = vm.L;
        const auto& text = module->source.text;
        if (int status = luaL_loadbufferx(L, text.data(), text.size(), ("@" + path).c_str(), "t"); status != LUA_OK)
            return scriptError(vm, status, path);
        vm.arm();
        if (int status = lua_pcall(L, 0, 1, 0); status != LUA_OK) return scriptError(vm, status, path);
        if (lua_type(L, -1) != LUA_TTABLE) return Error{ErrorCode::Script, path, "the module must return a table"};
        auto field = [&](const char* key) { lua_getfield(L, -1, key); return lua_type(L, -1); };
        if (field("name") != LUA_TSTRING || module->source.name != lua_tostring(L, -1))
            return Error{ErrorCode::InvalidValue, path, "module table name must be '" + module->source.name + "'"};
        lua_pop(L, 1);
        if (field("version") != LUA_TNIL) {
            if (!lua_isinteger(L, -1) || lua_tointeger(L, -1) < 1)
                return Error{ErrorCode::InvalidValue, path, "version must be a positive integer"};
            module->version = lua_tointeger(L, -1);
        }
        lua_pop(L, 1);
        try {
            field("requires");
            module->dependencies = stringsAt(L, -1, "requires");
        } catch (const Failure& failure) {
            return Error{ErrorCode::InvalidValue, path, failure.what()};
        }
        lua_pop(L, 1);
        if (field("register") != LUA_TFUNCTION) return Error{ErrorCode::InvalidValue, path, "register must be a function(api)"};
        lua_pop(L, 1);
        module->save = field("save") == LUA_TFUNCTION;
        lua_pop(L, 1);
        module->restore = field("restore") == LUA_TFUNCTION;
        lua_pop(L, 1);
        module->table = luaL_ref(L, LUA_REGISTRYINDEX);
        byName.emplace(module->source.name, module.get());
        loaded.push_back(std::move(module));
    }

    // Dependency order, reporting the whole cycle.
    std::vector<std::unique_ptr<Module>> ordered;
    std::map<std::string, int, std::less<>> state;  // 1 visiting, 2 done
    std::vector<std::string> stack;
    std::optional<Error> problem;
    std::function<void(Module&)> visit = [&](Module& m) {
        if (problem) return;
        const auto& name = m.source.name;
        if (state[name] == 2) return;
        if (state[name] == 1) {
            auto at = std::find(stack.begin(), stack.end(), name);
            std::string cycle;
            for (; at != stack.end(); ++at) cycle += *at + " -> ";
            problem = Error{ErrorCode::Cycle, m.source.path, "module dependency cycle: " + cycle + name};
            return;
        }
        state[name] = 1;
        stack.push_back(name);
        for (const auto& dependency : m.dependencies) {
            auto it = byName.find(dependency);
            if (it == byName.end()) {
                problem = Error{ErrorCode::MissingComponent, m.source.path, "requires unknown module " + dependency};
                return;
            }
            visit(*it->second);
        }
        stack.pop_back();
        state[name] = 2;
        for (auto& owned : loaded)
            if (owned.get() == &m) ordered.push_back(std::move(owned));
    };
    std::vector<Module*> roots;
    for (auto& m : loaded) roots.push_back(m.get());
    std::sort(roots.begin(), roots.end(), [](Module* a, Module* b) { return a->source.name < b->source.name; });
    for (auto* m : roots) visit(*m);
    if (problem) return *problem;

    std::set<std::string> declared;
    for (auto& module : ordered) {
        auto& vm = *module->vm;
        lua_State* L = vm.L;
        lua_rawgeti(L, LUA_REGISTRYINDEX, module->table);
        lua_getfield(L, -1, "register");
        lua_rawgeti(L, LUA_REGISTRYINDEX, vm.api);
        vm.arm();
        module->registering = true;
        const int status = lua_pcall(L, 1, 0, 0);
        module->registering = false;
        if (status != LUA_OK) return scriptError(vm, status, module->source.path);
        lua_pop(L, 1);
        if (!module->generators.empty()) {
            for (const auto& old : modules)
                if (old->source.name == module->source.name) module->graph = old->graph;
            if (!module->graph) module->graph.emplace(module->source.name, budget.memory);
            module->graphSeed = simulation->seed();
            if (auto error = module->graph->update(operators, module->generators, module->graphSeed)) return *error;
        }
        for (const auto& c : module->components)
            if (!declared.insert(c.name).second)
                return Error{ErrorCode::DuplicateComponent, module->source.path, "component " + c.name + " declared twice"};
    }
    return ordered;
}

Status Modules::Impl::run(Module& module, const SystemDecl& system, StepContext& ctx) {
    // A host may set its session seed after loading modules, until the first tick.
    if (module.graph && module.graphSeed != simulation->seed()) {
        if (auto error = module.graph->update(operators, module.generators, simulation->seed())) return error;
        module.graphSeed = simulation->seed();
    }
    auto& vm = *module.vm;
    lua_State* L = vm.L;
    Call call{&ctx, &module, 0, {}, {}, {}};
    vm.call = &call;
    lua_rawgeti(L, LUA_REGISTRYINDEX, system.ref);
    lua_rawgeti(L, LUA_REGISTRYINDEX, vm.ctx);
    lua_pushinteger(L, lua_Integer(ctx.tick().value));
    lua_setfield(L, -2, "tick");
    lua_pushnumber(L, ctx.dt());
    lua_setfield(L, -2, "dt");
    vm.arm();
    const int status = lua_pcall(L, 1, 0, 0);
    vm.call = nullptr;
    if (status == LUA_OK) {
        if (call.transaction && call.transaction->size()) staging->transactions.push_back(std::move(*call.transaction));
        staging->pendingModels.merge(call.models);
        return {};
    }
    auto error = scriptError(vm, status, module.source.path);
    error.path = "";
    return error;
}

Status Modules::Impl::install(std::vector<std::unique_ptr<Module>> candidate) {
    auto& world = this->world();
    // Plan record changes.
    std::map<std::string, const Component*, std::less<>> next;
    for (const auto& m : candidate)
        for (const auto& c : m->components) next.emplace(c.name, &c);
    std::set<std::string> added, removed;
    std::vector<std::pair<std::string, const Component*>> reshaped;
    for (const auto& [name, c] : next) {
        const auto* old = find(name);
        if (!old) {
            if (world.hasComponentName(name) || simulation->hasChannel(name))
                return Error{ErrorCode::DuplicateComponent, name, "name is already used by the engine or another layer"};
            added.insert(name);
            continue;
        }
        for (const auto& f : c->fields) {
            auto it = std::find_if(old->fields.begin(), old->fields.end(), [&](const Field& o) { return o.name == f.name; });
            if (it != old->fields.end() && it->kind != f.kind)
                return Error{ErrorCode::InvalidValue, name + "." + f.name,
                             "field changed from " + std::string(kindName(it->kind)) + " to " + std::string(kindName(f.kind)) +
                                 "; restart the preview to apply"};
        }
        if (old->fields != c->fields) reshaped.emplace_back(name, c);
    }
    for (const auto& [name, c] : components)
        if (!next.contains(name)) removed.insert(name);

    // Systems are checked against the names that will exist after the swap.
    std::vector<std::string> oldSystems;
    for (const auto& m : modules)
        for (const auto& s : m->systems) oldSystems.push_back(s.name);
    std::vector<world::System> systems;
    for (auto& m : candidate)
        for (std::size_t i = 0; i < m->systems.size(); ++i) {
            const auto& s = m->systems[i];
            auto* module = m.get();
            systems.push_back({s.name, s.phase, s.reads, s.writes, s.after, s.before,
                               [this, module, i](StepContext& ctx) { return run(*module, module->systems[i], ctx); }});
        }
    const auto known = [&](std::string_view name) {
        if (added.contains(std::string(name))) return true;
        if (removed.contains(std::string(name))) return false;
        return world.hasComponentName(name) || simulation->hasChannel(name);
    };
    if (auto error = simulation->checkReplace(oldSystems, systems, known)) return error;

    // Module state moves from each old VM into its successor before anything is committed.
    for (auto& m : candidate) {
        auto old = std::find_if(modules.begin(), modules.end(), [&](const auto& o) { return o->source.name == m->source.name; });
        if (old == modules.end() || !(*old)->save) continue;
        if (!m->restore)
            return Error{ErrorCode::InvalidValue, m->source.path,
                         "the running version saves state but this version has no restore; restart the preview"};
        auto& from = *(*old)->vm;
        lua_rawgeti(from.L, LUA_REGISTRYINDEX, (*old)->table);
        lua_getfield(from.L, -1, "save");
        from.arm();
        if (int status = lua_pcall(from.L, 0, 1, 0); status != LUA_OK) {
            auto error = scriptError(from, status, (*old)->source.path);
            lua_pop(from.L, 1);
            return error;
        }
        auto& to = *m->vm;
        lua_rawgeti(to.L, LUA_REGISTRYINDEX, m->table);
        lua_getfield(to.L, -1, "restore");
        try {
            std::size_t values = 100000;
            copyValue(from.L, -1, to.L, 0, values, "state");
        } catch (const Failure& failure) {
            lua_pop(from.L, 2);
            lua_pop(to.L, 2);
            return Error{ErrorCode::InvalidValue, (*old)->source.path, failure.what()};
        }
        lua_pop(from.L, 2);
        lua_pushinteger(to.L, (*old)->version);
        to.arm();
        if (int status = lua_pcall(to.L, 2, 0, 0); status != LUA_OK) {
            auto error = scriptError(to, status, m->source.path);
            lua_pop(to.L, 1);
            return error;
        }
        lua_pop(to.L, 1);
    }

    // Only revisit products already requested by running systems. Stage all
    // replacements before publishing any resource or changing a live entity.
    if (services.resources && !staging->models.empty()) {
        std::map<std::string, Revision> revisions;
        for (const auto& old : modules) {
            if (!old->graph) continue;
            const auto& name = old->source.name;
            const auto found = std::find_if(candidate.begin(), candidate.end(),
                [&](const auto& m) { return m->source.name == name; });
            for (const auto& [key, product] : old->graph->products()) {
                const content::Product* replacement = nullptr;
                if (found != candidate.end() && (*found)->graph) {
                    const auto& products = (*found)->graph->products();
                    if (auto it = products.find(key); it != products.end()) replacement = &it->second;
                }
                if (!replacement || product.fingerprint != replacement->fingerprint)
                    revisions.emplace(generatedKey(product), Revision{replacement, key});
            }
        }
        if (auto error = refreshGenerated(world, *services.resources, staging->models, revisions)) return error;
    }

    // Commit. Nothing below is expected to fail after the checks above.
    for (const auto& [name, c] : reshaped) {
        const auto* old = find(name);
        std::vector<std::pair<std::size_t, std::size_t>> copies;  // new offset <- old offset
        for (const auto& f : c->fields) {
            auto it = std::find_if(old->fields.begin(), old->fields.end(), [&](const Field& o) { return o.name == f.name; });
            if (it != old->fields.end()) copies.emplace_back(f.offset, it->offset);
        }
        const auto* fresh = c;
        if (auto error = world.reshapeRecord(types.at(name), c->stride, [&](const double* from, double* to) {
                for (const auto& f : fresh->fields) std::copy_n(f.fallback.begin(), width(f.kind), to + f.offset);
                for (const auto& f : fresh->fields)
                    for (auto [n, o] : copies)
                        if (n == f.offset) std::copy_n(from + o, width(f.kind), to + n);
            }))
            return error;
    }
    for (const auto& name : removed) {
        if (auto error = world.unregisterRecord(types.at(name))) return error;
        types.erase(types.find(name));
    }
    for (const auto& name : added) {
        auto type = world.registerRecord(name, next.at(name)->stride);
        if (auto* error = std::get_if<Error>(&type)) return *error;
        types[name] = std::get<std::uint32_t>(type);
    }
    if (auto error = simulation->replaceSystems(oldSystems, std::move(systems), known)) return error;
    components.clear();
    for (const auto& [name, c] : next) components.emplace(name, *c);
    // The live systems now point at candidate modules; old VMs close here.
    modules = std::move(candidate);
    for (auto& m : modules) m->vm->host = this;
    return {};
}

Modules::Modules() : impl_(std::make_unique<Impl>()) {}
Modules::~Modules() = default;

Result<std::unique_ptr<Modules>> Modules::load(Simulation& simulation, std::vector<Source> sources, Budget budget,
                                               Services services) {
    if (simulation.started()) return Error{ErrorCode::Locked, "modules", "load modules before Simulation::start; reload afterwards"};
    std::unique_ptr<Modules> modules(new Modules());
    modules->impl_->simulation = &simulation;
    modules->impl_->budget = budget;
    modules->impl_->services = std::move(services);
    simulation.observeCommits([staging = modules->impl_->staging](bool committed) { staging->settle(committed); });
    auto built = modules->impl_->build(std::move(sources));
    if (auto* error = std::get_if<Error>(&built)) return *error;
    if (auto error = modules->impl_->install(std::move(std::get<std::vector<std::unique_ptr<Module>>>(built)))) return *error;
    return modules;
}

Status Modules::reload(std::vector<Source> sources) {
    auto built = impl_->build(std::move(sources));
    if (auto* error = std::get_if<Error>(&built)) return *error;
    if (auto error = impl_->install(std::move(std::get<std::vector<std::unique_ptr<Module>>>(built)))) return error;
    ++impl_->reloads;
    return {};
}

const Component* Modules::component(std::string_view name) const { return impl_->find(name); }
std::map<std::string, double> Modules::metrics() const { return impl_->metrics; }
std::size_t Modules::reloads() const noexcept { return impl_->reloads; }

std::vector<world::Binding> Modules::bindings() const {
    std::vector<world::Binding> out;
    for (const auto& m : impl_->modules) {
        base::Hasher h;
        h.text(m->source.path).text(m->source.text);
        out.push_back({"module", m->source.name, base::hex(h.value())});
        if (m->graph)
            for (const auto& [key, product] : m->graph->products())
                out.push_back({"generator", product.id.text(), base::hex(product.fingerprint)});
    }
    for (const auto& [path, value] : impl_->assets) out.push_back({"asset", path, value});
    std::sort(out.begin(), out.end());
    return out;
}

world::FieldNames Modules::fieldNames() const {
    auto components = impl_->components;
    return [components](std::string_view component, std::size_t index) -> std::string {
        const auto it = components.find(component);
        if (it == components.end()) return {};
        static constexpr const char* axes[] = {"x", "y", "z"};
        for (const auto& f : it->second.fields) {
            const std::size_t width = f.kind == Kind::Vec3 ? 3 : 1;
            if (index >= f.offset && index < f.offset + width) {
                auto name = it->second.name + "." + f.name;
                if (width == 3) name += std::string(".") + axes[index - f.offset];
                return name;
            }
        }
        return {};
    };
}

std::string Modules::log(std::string_view module) const {
    for (const auto& m : impl_->modules)
        if (m->source.name == module) return m->vm->log + (m->vm->truncated ? "[log truncated]\n" : "");
    return {};
}

std::string Modules::describe() const {
    using Json = nlohmann::json;
    Json modules = Json::array(), components = Json::array(), systems = Json::array(), generators = Json::array();
    Json operators = Json::object();
    for (const auto& [name, op] : impl_->operators.operators())
        operators[name] = {{"version",op.version},{"params",op.defaults},{"inputs",op.inputs},{"rings",op.contours}};
    for (const auto& m : impl_->modules) {
        modules.push_back({{"name", m->source.name}, {"path", m->source.path}, {"version", m->version},
                           {"requires", m->dependencies}, {"save", m->save}, {"restore", m->restore}});
        for (const auto& node : m->generators) {
            const auto& p = m->graph->products().at(node.key);
            generators.push_back({{"module",m->source.name},{"key",node.key},{"op",node.op},{"inputs",node.inputs},
                                  {"id",p.id.text()},{"recipe",base::hex(p.recipe)},{"location",p.location},
                                  {"params",node.params},{"seed",node.seed},{"digest",base::hex(p.fingerprint)},
                                  {"lifetime",p.lifetime == content::Lifetime::Static ? "static" : "load"}});
        }
        for (const auto& s : m->systems)
            systems.push_back({{"name", s.name}, {"module", m->source.name}, {"phase", phaseText(s.phase)},
                               {"reads", s.reads}, {"writes", s.writes}, {"after", s.after}, {"before", s.before}});
    }
    for (const auto& [name, c] : impl_->components) {
        Json fields = Json::array();
        for (const auto& f : c.fields) {
            Json field{{"name", f.name}, {"kind", kindName(f.kind)}};
            if (f.kind == Kind::Vec3) field["default"] = f.fallback;
            else if (f.kind == Kind::Boolean) field["default"] = f.fallback[0] != 0;
            else if (f.kind != Kind::Entity) field["default"] = f.fallback[0];
            if (f.minimum) field["min"] = *f.minimum;
            if (f.maximum) field["max"] = *f.maximum;
            fields.push_back(field);
        }
        components.push_back({{"name", name}, {"module", c.module}, {"fields", fields}});
    }
    const auto& b = impl_->budget;
    Json api = {
        {"module", "return {name = 'm', version = 1, requires = {}, register = function(api) end, save = function() end, restore = function(state, fromVersion) end}"},
        {"register", {"api.component(name, {field = api.number{default, min, max} | api.integer{...} | api.boolean{default} | api.vec3{default} | api.entity()})",
                      "api.generator{key, op, params, inputs, rings = {{x1,y1,x2,y2,...}, ...}, seed, lifetime = 'static|load'}",
                      "api.system{name, phase = 'begin|pregame|physics|postgame|publish', reads, writes, after, before, run = function(ctx) end}"}},
        {"ctx", {"ctx.tick", "ctx.dt", "ctx:query({names}, function(batch) end) -> count",
                 "batch.n, batch.entity[i], batch.Name.field[i], vec3 fields as batch.Name.field.x[i]",
                 "core.Transform columns: position, rotation (x, y, z, w), scale",
                 "ctx:get(entity, name) -> table|nil", "ctx:set(entity, name, {field = value})",
                 "ctx:spawn({[name] = {field = value}}, optionalMemberKey) -> token", "ctx:add(entity|token, name, values)",
                 "ctx:remove(entity|token, name)", "ctx:destroy(entity|token)", "ctx:alive(entity)",
                 "ctx:action(name)", "ctx:pressed(name)", "ctx:released(name)", "ctx:metric(name, value)",
                 "ctx:random() -> [0, 1); ctx:random(m) -> 1..m; ctx:random(m, n) -> m..n, from the system's seeded stream",
                 "ctx:mesh{positions = {x, y, z, ...}, indices = {1-based}, normals, uvs, colors, submeshes = {{first, count, slot}}, name} -> mesh id",
                 "ctx:texture{width, height, format = 'rgba8|r8', srgb, filter = 'linear|nearest', wrap = 'repeat|clamp', pixels, name} -> texture id",
                 "ctx:material{base_color = {r, g, b, a}, texture, metallic, roughness, emissive, normal_texture, alpha = 'opaque|mask|blend', cutoff, double_sided, shader, params = {x, y, z, w}, name} -> material id",
                 "ctx:model(path) -> {mesh, materials, low, high}",
                 "ctx:generated(key) -> {mesh, materials, low, high}",
                 "core.MeshInstance {mesh, materials = {per slot}, tint, layers, cast_shadows, pickable, params = {x, y, z, w}}",
                 "core.Canvas {layer, order}: draw the instance in the 2D pass, above 3D, by layer then order",
                 "core.Light {kind = 'directional|point|spot', color, intensity, range, inner, outer, cast_shadows}",
                 "core.Lens {orthographic, fov, height, near, far, layers, viewport = {x, y, w, h}, order}"}},
        {"rules", {"Names are module.Name; fields are lowercase identifiers sorted by name.",
                   "Written batch columns are validated before any value is stored.",
                   "Structural calls apply at the commit after postgame and are checked as one group.",
                   "Resources made in a step become live only if that step commits; otherwise they are rolled back.",
                   "Engine components (core.MeshInstance, core.Canvas, core.Light, core.Lens) use get, set, spawn, add and remove, not batches.",
                   "Libraries: base (no load, dofile, loadfile, collectgarbage), string (no dump), table, math (no random: use ctx:random), utf8. Spawned entities get core.Origin when the game installs it."}}};
    return Json{{"version", 1},
                {"modules", modules},
                {"components", components},
                {"operators", operators}, {"generators", generators},
                {"systems", systems},
                {"api", api},
                {"limits", {{"memory", b.memory}, {"instructions", b.instructions}, {"commands", b.commands},
                            {"metrics", b.metrics}, {"log", b.log}}}}
        .dump(2);
}
}
