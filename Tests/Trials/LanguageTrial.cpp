// R05 language trial: one native batch implementation, built once against Lua 5.4 and once
// against Luau (TRIAL_LUAU). Prints one JSON object with the measurements used by
// Docs/Decisions/D-001-GameLanguage.md. Not part of the engine.
#include <lua.h>
#include <lualib.h>
#ifdef TRIAL_LUAU
#include <luacode.h>
#else
#include <lauxlib.h>
#endif
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <utility>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
#ifdef TRIAL_LUAU
constexpr const char* language = "luau";
int reference(lua_State* L) {
    const int ref = lua_ref(L, -1);
    lua_pop(L, 1);
    return ref;
}
#else
constexpr const char* language = "lua";
int reference(lua_State* L) { return luaL_ref(L, LUA_REGISTRYINDEX); }
#endif

struct Vm {
    lua_State* L{};
    std::size_t used{};
    static void* allocate(void* user, void* ptr, std::size_t old, std::size_t size) {
        auto& vm = *static_cast<Vm*>(user);
        if (!ptr) old = 0;
        if (!size) {
            std::free(ptr);
            vm.used -= old;
            return nullptr;
        }
        void* next = std::realloc(ptr, size);
        if (next) vm.used = vm.used - old + size;
        return next;
    }
    Vm() {
        L = lua_newstate(allocate, this);
        // The same libraries the engine opens for modules.
        const std::pair<const char*, lua_CFunction> libraries[] = {
            {"", luaopen_base}, {"string", luaopen_string}, {"table", luaopen_table}, {"math", luaopen_math}, {"utf8", luaopen_utf8}};
        for (const auto& [name, open] : libraries) {
#ifdef TRIAL_LUAU
            lua_pushcfunction(L, open, nullptr);
            lua_pushstring(L, name);
            lua_call(L, 1, 0);
#else
            luaL_requiref(L, *name ? name : "_G", open, 1);
            lua_pop(L, 1);
#endif
        }
#ifdef TRIAL_LUAU
        luaL_sandbox(L);
#endif
    }
    ~Vm() { lua_close(L); }
    // Loads and runs a chunk; returns the error text or empty.
    std::string run(const std::string& text, const std::string& chunk) {
#ifdef TRIAL_LUAU
        std::size_t size{};
        char* bytecode = luau_compile(text.data(), text.size(), nullptr, &size);
        const int loaded = luau_load(L, ("@" + chunk).c_str(), bytecode, size, 0);
        std::free(bytecode);
#else
        const int loaded = luaL_loadbufferx(L, text.data(), text.size(), ("@" + chunk).c_str(), "t");
#endif
        if (loaded != 0 || lua_pcall(L, 0, 1, 0) != 0) {
            std::string error = lua_tostring(L, -1);
            lua_pop(L, 1);
            return error;
        }
        return {};
    }
};

std::string read(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path.string());
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

struct Signals {
    std::vector<double> period, phase;
    std::vector<char> green;
    explicit Signals(std::size_t n) : period(n), phase(n), green(n) {
        for (std::size_t i = 0; i < n; ++i) period[i] = 4 + double(i % 7);
    }
};

void column(lua_State* L, const std::vector<double>& values) {
    lua_createtable(L, int(values.size()), 0);
    for (std::size_t i = 0; i < values.size(); ++i) {
        lua_pushnumber(L, values[i]);
        lua_rawseti(L, -2, int(i + 1));
    }
}

// The same native batch path for both VMs: build columns, call, validate every value, store.
std::string tick(lua_State* L, int cycle, Signals& s, double dt) {
    const auto n = s.period.size();
    lua_rawgeti(L, LUA_REGISTRYINDEX, cycle);
    lua_createtable(L, 0, 2);
    lua_pushnumber(L, double(n));
    lua_setfield(L, -2, "n");
    lua_createtable(L, 0, 3);
    column(L, s.period);
    lua_setfield(L, -2, "period");
    column(L, s.phase);
    lua_setfield(L, -2, "phase");
    lua_createtable(L, int(n), 0);
    for (std::size_t i = 0; i < n; ++i) {
        lua_pushboolean(L, s.green[i]);
        lua_rawseti(L, -2, int(i + 1));
    }
    lua_setfield(L, -2, "green");
    lua_pushvalue(L, -1);
    const int signal = lua_gettop(L) - 1;  // Signal table stays below the batch for readback.
    lua_setfield(L, -3, "Signal");
    lua_insert(L, -3);  // stack: Signal, cycle, batch
    lua_pushnumber(L, dt);
    if (lua_pcall(L, 2, 0, 0) != 0) {
        std::string error = lua_tostring(L, -1);
        lua_pop(L, 2);
        return error;
    }
    (void)signal;
    Signals next = s;
    const char* names[] = {"period", "phase", "green"};
    for (int f = 0; f < 3; ++f) {
        lua_getfield(L, -1, names[f]);
        for (std::size_t i = 0; i < n; ++i) {
            lua_rawgeti(L, -1, int(i + 1));
            const int type = lua_type(L, -1);
            if (f == 2) {
                if (type != LUA_TBOOLEAN) {
                    std::string error = std::string("Signal.green of entity ") + std::to_string(i) + ": expected a boolean, got " + lua_typename(L, type);
                    lua_pop(L, 3);
                    return error;
                }
                next.green[i] = char(lua_toboolean(L, -1));
            } else {
                if (type != LUA_TNUMBER || !std::isfinite(lua_tonumber(L, -1))) {
                    std::string error = std::string("Signal.") + names[f] + " of entity " + std::to_string(i) + ": expected a number, got " + lua_typename(L, type);
                    lua_pop(L, 3);
                    return error;
                }
                (f == 0 ? next.period : next.phase)[i] = lua_tonumber(L, -1);
            }
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    s = std::move(next);
    return {};
}

int load(Vm& vm, const std::string& text, const std::string& chunk, std::string& error) {
    error = vm.run(text, chunk);
    if (!error.empty()) return -1;
    lua_getfield(vm.L, -1, "cycle");
    const int ref = reference(vm.L);
    lua_pop(vm.L, 1);
    return ref;
}

std::string quote(const std::string& text) {
    std::string out = "\"";
    for (char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        if (c == '\n') {
            out += "\\n";
            continue;
        }
        out += c;
    }
    return out + "\"";
}
}

int main(int argc, char** argv) {
    try {
        if (argc < 2) throw std::runtime_error("usage: LanguageTrial <scripts dir>");
        const std::filesystem::path dir = argv[1];
        const std::string ext = language == std::string("luau") ? ".luau" : ".lua";
        const auto good = read(dir / ("traffic" + ext)), bad = read(dir / ("traffic_bad" + ext)),
                   broken = read(dir / ("traffic_broken" + ext));
        using clock = std::chrono::steady_clock;
        std::string error;

        // Cold start: VM, libraries, compile and run the module chunk.
        constexpr int starts = 300;
        auto t0 = clock::now();
        for (int i = 0; i < starts; ++i) {
            Vm vm;
            if (load(vm, good, "traffic", error) < 0) throw std::runtime_error(error);
        }
        const double startUs = std::chrono::duration<double, std::micro>(clock::now() - t0).count() / starts;

        // 10 000 records written through the batch path.
        Vm vm;
        const int cycle = load(vm, good, "traffic", error);
        if (cycle < 0) throw std::runtime_error(error);
        const std::size_t emptyBytes = vm.used;
        Signals signals(10'000);
        if (auto e = tick(vm.L, cycle, signals, 1.0 / 60); !e.empty()) throw std::runtime_error(e);
        constexpr int ticks = 100;
        t0 = clock::now();
        for (int i = 0; i < ticks; ++i)
            if (auto e = tick(vm.L, cycle, signals, 1.0 / 60); !e.empty()) throw std::runtime_error(e);
        const double tickMs = std::chrono::duration<double, std::milli>(clock::now() - t0).count() / ticks;
        double checksum = 0;
        for (std::size_t i = 0; i < signals.phase.size(); ++i) checksum += signals.phase[i] * double(i % 13 + 1) + signals.green[i];
        const std::size_t batchBytes = vm.used;

        // A bad field value, found at runtime by the native validation.
        Vm badVm;
        const int badCycle = load(badVm, bad, "traffic_bad", error);
        if (badCycle < 0) throw std::runtime_error(error);
        Signals small(4);
        const auto badError = tick(badVm.L, badCycle, small, 1.0 / 60);
        // A syntax error during reload: the old VM keeps running.
        Vm brokenVm;
        load(brokenVm, broken, "traffic_broken", error);
        const auto brokenError = error;
        const bool oldKeepsRunning = tick(vm.L, cycle, signals, 1.0 / 60).empty();

        std::cout << "{\"language\": " << quote(language) << ", \"startUs\": " << startUs << ", \"tickMs10k\": " << tickMs
                  << ", \"vmBytesLoaded\": " << emptyBytes << ", \"vmBytesAfterBatch\": " << batchBytes
                  << ", \"checksum\": " << checksum << ", \"badFieldRuntime\": " << quote(badError)
                  << ", \"syntaxError\": " << quote(brokenError) << ", \"oldKeepsRunning\": " << (oldKeepsRunning ? "true" : "false")
                  << ", \"executableBytes\": " << std::filesystem::file_size(argv[0]) << "}\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
}
