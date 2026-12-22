#pragma once
// Private internals shared across Engine/GameAPI translation units.
#include <haniya/gameapi/Modules.hpp>
#include "Generated.hpp"
#include <haniya/render/Components.hpp>
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace haniya::gameapi {
// Limit of the frozen Lua surface only (D-006); the engine itself has none.
inline constexpr std::size_t maxSlots = 8;

struct Failure : std::runtime_error {
    ErrorCode code;
    explicit Failure(const std::string& message, ErrorCode errorCode = ErrorCode::Script)
        : std::runtime_error(message), code(errorCode) {}
    explicit Failure(const char* message, ErrorCode errorCode = ErrorCode::Script)
        : std::runtime_error(message), code(errorCode) {}
};

struct SystemDecl {
    std::string name;
    world::Phase phase = world::Phase::PreGame;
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
    world::StepContext* ctx{};
    Module* module{};
    std::size_t commands{};
    std::vector<world::Pending> tokens;
    std::optional<render::Resources::Transaction> transaction;
    ModelCache models;
};

struct Vm {
    lua_State* L{};
    std::size_t used{}, limit{};
    std::uint32_t instructions{};
    bool overrun{};
    ErrorCode failureCode = ErrorCode::Script;
    std::string log;
    std::size_t logLimit{};
    bool truncated{};
    Modules::Impl* host{};
    Module* module{};
    Call* call{};
    int api = LUA_NOREF, ctx = LUA_NOREF, gen = LUA_NOREF, auditEnv = LUA_NOREF;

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
        failureCode = ErrorCode::Script;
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
    content::Registry* candidateOperators{};
    std::vector<content::Node> generators;
    std::optional<content::Graph> graph;
    std::uint64_t graphSeed{};
};

struct Built {
    std::vector<std::unique_ptr<Module>> modules;
    content::Registry operators;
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
    content::Registry baseOperators = content::Registry::standard();
    content::Registry operators = content::Registry::standard();
    std::shared_ptr<Staging> staging = std::make_shared<Staging>();

    world::World& world() { return simulation->world(); }
    Result<Built> build(std::vector<Source> sources);
    Status install(Built candidate);
    Status run(Module& module, const SystemDecl& system, world::StepContext& ctx);
    const Component* find(std::string_view name) const {
        auto it = components.find(name);
        return it == components.end() ? nullptr : &it->second;
    }
};

// Shared Lua helpers defined in Modules.cpp.
Vm& vmOf(lua_State* L);
bool qualified(std::string_view name, std::string_view module);
std::string stringAt(lua_State* L, int index, const char* what);
std::vector<std::string> stringsAt(lua_State* L, int index, const char* what);
void onlyKeys(lua_State* L, int index, const std::string& where, std::initializer_list<const char*> keys);
double numberOpt(lua_State* L, int index, const char* key, double fallback, const std::string& where);
bool booleanOpt(lua_State* L, int index, const char* key, bool fallback, const std::string& where);
std::string textOpt(lua_State* L, int index, const char* key, std::string fallback, const std::string& where);
std::vector<double> numbersOpt(lua_State* L, int index, const char* key, const std::string& where);
Call& callOf(Vm& vm);
void count(Vm& vm, Call& call);
render::Resources& resourcesOf(Vm& vm);
render::Resources::Transaction& transactionOf(Vm& vm, Call& call);
void pushImported(lua_State* L, const Imported& model);
std::string luaPath(const Error& error);
std::string luaLocation(lua_State* L, int level = 1);
Error scriptError(Vm& vm, int status, const std::string& path);

template<int (*F)(lua_State*, Vm&)>
int guarded(lua_State* L) {
    Vm& vm = vmOf(L);
    try {
        return F(L, vm);
    } catch (const Failure& failure) {
        vm.failureCode = failure.code;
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
}
