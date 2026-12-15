#include "Script.hpp"
#include "AssetPath.hpp"
#include "Simulation.hpp"
// Lua is compiled as C++ (see CMakeLists.txt), so its headers are included without extern "C".
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <map>

namespace haniya {
namespace {
constexpr std::size_t maxSource = 256 * 1024;
constexpr std::size_t maxMemory = 4 * 1024 * 1024;
constexpr int maxInstructions = 100000;

struct Machine {
    std::size_t used = 0;
    lua_State* vm = nullptr;
    static void* allocate(void* user, void* ptr, std::size_t oldSize, std::size_t size) {
        auto& bytes = static_cast<Machine*>(user)->used;
        if (!ptr) oldSize = 0; // Lua passes a type tag on first allocation.
        if (!size) {
            std::free(ptr);
            bytes -= oldSize;
            return nullptr;
        }
        if (size > maxMemory - (bytes - oldSize)) return nullptr;
        void* next = std::realloc(ptr,size);
        if (next) bytes = bytes - oldSize + size;
        return next;
    }
    Machine() {
        vm = lua_newstate(allocate,this);
        if (!vm) throw std::bad_alloc();
    }
    ~Machine() { lua_close(vm); }
    Machine(const Machine&) = delete;

    void check(int status, const std::string& file) {
        if (status == LUA_OK) return;
        const char* message = lua_type(vm,-1) == LUA_TSTRING ? lua_tostring(vm,-1) : nullptr;
        throw std::runtime_error(file + ": " + (message ? message : "Lua execution failed"));
    }
    void compile(const Scene& scene) {
        if (!scene.scriptSource || scene.scriptSource->size() > maxSource)
            throw std::invalid_argument("missing or oversized Lua source: " + scene.script);
        const auto& text = *scene.scriptSource;
        check(luaL_loadbufferx(vm,text.data(),text.size(),("@"+scene.script).c_str(),"t"),scene.script);
    }
};

void instructionLimit(lua_State* vm, lua_Debug*) {
    luaL_error(vm,"instruction budget exceeded");
}
}

void loadScript(Scene& scene, const std::filesystem::path& file) {
    scene.scriptSource.reset();
    if (scene.script.empty()) return;
    const auto root = std::filesystem::canonical(std::filesystem::absolute(file).parent_path());
    const auto path = resolveAsset(root,scene.script);
    const auto bytes = std::filesystem::file_size(path);
    if (!bytes || bytes > maxSource) throw std::invalid_argument("Lua source must be 1..262144 bytes");
    std::string text(std::size_t(bytes),'\0');
    if (!std::ifstream(path,std::ios::binary).read(text.data(),std::streamsize(bytes)))
        throw std::runtime_error("cannot read script: " + scene.script);
    scene.scriptSource = std::make_shared<const std::string>(std::move(text));
    Machine{}.compile(scene);
}

struct Script::State {
    struct Metric { char name[49]{}; double value{}; };
    struct Write { std::size_t index; bool tint; Vec3 value; };
    Machine machine;
    std::map<std::string,std::size_t,std::less<>> indices;
    std::array<Metric,64> metrics{};
    std::array<Write,1024> writes{};
    std::size_t writeCount = 0;
    const Scene* current = nullptr;
    bool failed = false;

    static State& self(lua_State* vm) {
        return *static_cast<State*>(lua_touserdata(vm,lua_upvalueindex(1)));
    }
    // Lua errors unwind as C++ exceptions. Writes are still committed only after pcall succeeds.
    static std::size_t index(lua_State* vm) {
        auto& state = self(vm);
        if (!state.current) luaL_error(vm,"entity access requires an active tick");
        luaL_checktype(vm,1,LUA_TSTRING);
        std::size_t length;
        const char* id = lua_tolstring(vm,1,&length);
        {
            const auto it = state.indices.find(std::string_view(id,length));
            if (it != state.indices.end()) return it->second;
        }
        return luaL_error(vm,"unknown entity: %s",id);
    }
    static int position(lua_State* vm) {
        const auto i = index(vm);
        for (float value : self(vm).current->entities[i].position) lua_pushnumber(vm,value);
        return 3;
    }
    static int write(lua_State* vm, bool tint) {
        auto& state = self(vm);
        const auto i = index(vm);
        if (!tint && state.current->entities[i].body != Body::Kinematic)
            return luaL_error(vm,"velocity requires a kinematic body");
        if (state.writeCount == state.writes.size()) return luaL_error(vm,"tick write limit exceeded");
        Vec3 value{};
        for (int a = 0; a < 3; ++a) {
            luaL_checktype(vm,a+2,LUA_TNUMBER);
            const auto n = lua_tonumber(vm,a+2);
            if (!std::isfinite(n) || (tint ? (n < 0 || n > 255 || n != std::floor(n)) : std::abs(n) > 1000000))
                return luaL_error(vm,"invalid color or velocity component");
            value[a] = float(n);
        }
        state.writes[state.writeCount++] = {i,tint,value};
        return 0;
    }
    static int metric(lua_State* vm) {
        auto& state = self(vm);
        luaL_checktype(vm,1,LUA_TSTRING);
        luaL_checktype(vm,2,LUA_TNUMBER);
        std::size_t length;
        const char* name = lua_tolstring(vm,1,&length);
        const double value = lua_tonumber(vm,2);
        if (!length || length > 48 || !std::isfinite(value))
            return luaL_error(vm,"invalid metric name or value");
        for (std::size_t i = 0; i < length; ++i)
            if (name[i] < 33 || name[i] > 126) return luaL_error(vm,"expected printable ASCII metric name");
        for (auto& m : state.metrics) {
            if (m.name[0] && std::string_view(m.name) != name) continue;
            std::copy_n(name,length+1,m.name);
            m.value = value;
            return 0;
        }
        return luaL_error(vm,"too many metrics");
    }
    explicit State(const Scene& scene) {
        for (std::size_t i = 0; i < scene.entities.size(); ++i) indices.emplace(scene.entities[i].id,i);
        auto* vm = machine.vm;
        luaL_requiref(vm,"math",luaopen_math,1);
        for (auto key : {"random","randomseed"}) { lua_pushnil(vm); lua_setfield(vm,-2,key); }
        lua_pop(vm,1);
        auto expose = [&](const char* key, lua_CFunction function) {
            lua_pushlightuserdata(vm,this);
            lua_pushcclosure(vm,function,1);
            lua_setglobal(vm,key);
        };
        expose("position",position);
        expose("velocity",[](lua_State* l){ return write(l,false); });
        expose("tint",[](lua_State* l){ return write(l,true); });
        expose("metric",metric);
        machine.compile(scene);
        lua_sethook(vm,instructionLimit,LUA_MASKCOUNT,maxInstructions);
        machine.check(lua_pcall(vm,0,1,0),scene.script);
        if (!lua_isfunction(vm,1)) throw std::invalid_argument(scene.script + ": expected a returned tick function");
    }
};

Script::Script(const Scene& scene) {
    if (!scene.script.empty()) state_ = std::make_unique<State>(scene);
}
Script::~Script() = default;
Script::Script(Script&&) noexcept = default;
Script& Script::operator=(Script&&) noexcept = default;

void Script::step(Scene& world, std::uint64_t tick, Input& input, std::size_t collected) {
    if (!state_) return;
    auto& s = *state_;
    if (s.failed) throw std::runtime_error("restart after Lua error");
    s.failed = true;
    s.writeCount = 0;
    auto* vm = s.machine.vm;
    lua_sethook(vm,instructionLimit,LUA_MASKCOUNT,maxInstructions);
    lua_pushvalue(vm,1);
    lua_pushinteger(vm,lua_Integer(tick));
    lua_pushnumber(vm,tickSeconds);
    lua_pushnumber(vm,input.right);
    lua_pushnumber(vm,input.forward);
    lua_pushinteger(vm,lua_Integer(collected));
    s.current = &world;
    const int status = lua_pcall(vm,5,2,0);
    s.current = nullptr;
    s.machine.check(status,world.script);
    if (!lua_isnil(vm,2) || !lua_isnil(vm,3)) {
        const double x = lua_tonumber(vm,2), y = lua_tonumber(vm,3);
        if (lua_type(vm,2) != LUA_TNUMBER || lua_type(vm,3) != LUA_TNUMBER ||
            !(std::abs(x) <= 1 && std::abs(y) <= 1))
            throw std::runtime_error(world.script + ": expected two input axes in [-1,1] or no return");
        input = {float(x),float(y)};
    }
    lua_settop(vm,1);
    for (std::size_t i = 0; i < s.writeCount; ++i) {
        const auto& op = s.writes[i];
        auto& e = world.entities[op.index];
        if (!op.tint) e.velocity = op.value;
        else {
            constexpr char hex[] = "0123456789ABCDEF";
            for (int a = 0; a < 3; ++a) {
                const auto component = unsigned(op.value[a]);
                e.color[2*a+1] = hex[component >> 4];
                e.color[2*a+2] = hex[component & 15];
            }
        }
    }
    s.failed = false;
}

nlohmann::json Script::metrics() const {
    auto data = nlohmann::json::object();
    if (state_) for (const auto& m : state_->metrics) if (m.name[0]) data[m.name] = m.value;
    return data;
}
}
