// Runs a module inside QuickJS-ng, the runtime of the engine, and prints what it prints.
//   host work.js [--emit folder] [--with work.dll] [--times]
// --emit writes the C files of its functions, --with runs them compiled.
#include "Compile.hpp"
#include "Program.hpp"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {
int fail(JSContext* context) {
    JSValue error = JS_GetException(context);
    const char* text = JS_ToCString(context, error);
    JSValue stack = JS_GetPropertyStr(context, error, "stack");
    const char* where = JS_ToCString(context, stack);
    std::printf("thrown %s\n%s", text ? text : "?", where ? where : "");
    return 1;
}
JSValue print(JSContext* context, JSValueConst, int count, JSValueConst* values) {
    for (int i = 0; i < count; ++i) std::printf("%s%s", i ? " " : "", JS_ToCString(context, values[i]));
    std::printf("\n"), std::fflush(stdout);
    return JS_UNDEFINED;
}
JSValue now(JSContext*, JSValueConst, int, JSValueConst*) {
    return JS_NewFloat64(nullptr, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
const HnImage* open(const char* path) {
#ifdef _WIN32
    HMODULE file = LoadLibraryA(path);
    return file ? reinterpret_cast<const HnImage*>(GetProcAddress(file, "haniyaScripts")) : nullptr;
#else
    void* file = dlopen(path, RTLD_NOW);
    return file ? static_cast<const HnImage*>(dlsym(file, "haniyaScripts")) : nullptr;
#endif
}

// Every module, in the order the runtime asks for them.
struct Modules {
    haniya::script::native::Program* program{};
    const HnImage* image{};
    int bound{};
    bool wrong{};
};
Modules modules;
// What tests of the runtime ask of its own command line program.
constexpr const char* standard = "export const gc = globalThis.gc, exit = () => {}, evalScript = undefined; export const platform = 'none';";

JSValue compile(JSContext* context, const char* name, const std::string& source) {
    JSValue module = JS_Eval(context, source.c_str(), source.size(), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(module)) return module;
    if (modules.program) modules.program->add(context, name, module);
    if (modules.image) {
        const int bound = hnBind(context, module, name, modules.image);
        if (bound < 0) modules.wrong = true, std::fprintf(stderr, "%s not bound: %d\n", name, bound);
        else modules.bound += bound;
    }
    return module;
}
JSModuleDef* load(JSContext* context, const char* name, void*, JSValueConst) {
    std::string source = standard;
    if (std::strncmp(name, "qjs:", 4)) {
        std::ifstream file(name, std::ios::binary);
        if (!file) return JS_ThrowReferenceError(context, "no module %s", name), nullptr;
        source.assign(std::istreambuf_iterator<char>(file), {});
    }
    JSValue module = compile(context, name, source);
    if (JS_IsException(module)) return nullptr;
    auto* const made = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(module));
    JS_FreeValue(context, module);  // The context keeps it.
    return made;
}
JSValue collect(JSContext* context, JSValueConst, int, JSValueConst*) {
    JS_RunGC(JS_GetRuntime(context));
    return JS_UNDEFINED;
}
void write(const std::filesystem::path& folder, const std::vector<std::string>& files) {
    std::filesystem::create_directories(folder);
    for (std::size_t i = 0; i < files.size(); ++i) std::ofstream(folder / ("scripts" + std::to_string(i) + ".c"), std::ios::binary) << files[i];
}
}  // namespace

int main(int count, char** arguments) {
    if (count < 2) return 2;
    const char *emit = nullptr, *with = nullptr;
    for (int i = 2; i + 1 < count; ++i) {
        if (!std::strcmp(arguments[i], "--emit")) emit = arguments[++i];
        else if (!std::strcmp(arguments[i], "--with")) with = arguments[++i];
    }
    if (emit && std::filesystem::is_directory(arguments[1])) {  // A release: what haniya build compiles.
        std::map<std::string, std::string> texts;
        for (const auto& each : std::filesystem::recursive_directory_iterator(std::filesystem::path(arguments[1]) / "dist")) {
            if (each.path().extension() != ".js") continue;
            std::ifstream in(each.path(), std::ios::binary);
            texts[std::filesystem::relative(each.path(), arguments[1]).generic_string()].assign(std::istreambuf_iterator<char>(in), {});
        }
        const auto code = std::get<haniya::script::native::Code>(haniya::script::native::compileScripts(texts));
        write(emit, code.sources);
        return 0;
    }
    std::ifstream file(arguments[1], std::ios::binary);
    const std::string source{std::istreambuf_iterator<char>(file), {}};
    JSRuntime* runtime = JS_NewRuntime();
    JSContext* context = JS_NewContext(runtime);
    JS_SetMaxStackSize(runtime, 512 * 1024);
    JS_SetModuleLoaderFunc2(runtime, nullptr, load, nullptr, nullptr);
    JSValue global = JS_GetGlobalObject(context);
    JS_SetPropertyStr(context, global, "print", JS_NewCFunction(context, print, "print", 1));
    JS_SetPropertyStr(context, global, "now", JS_NewCFunction(context, now, "now", 0));
    JS_SetPropertyStr(context, global, "gc", JS_NewCFunction(context, collect, "gc", 0));
    JS_FreeValue(context, global);
    // Built-in functions come into being when they are first read; here they all do, so that what is left can be compared.
    const std::string_view all = "for (const o of [Math, Array.prototype, Map.prototype, [][Symbol.iterator]().__proto__, Object.getPrototypeOf(Int8Array.prototype)])"
                                 " for (const k of Reflect.ownKeys(o)) Object.getOwnPropertyDescriptor(o, k);";
    JS_FreeValue(context, JS_Eval(context, all.data(), all.size(), "all", JS_EVAL_TYPE_GLOBAL));
    haniya::script::native::Program program;
    if (emit) modules.program = &program;
    if (with && !(modules.image = open(with))) return std::fprintf(stderr, "cannot open %s\n", with), 3;
    JSValue module = compile(context, arguments[1], source);
    if (JS_IsException(module)) return fail(context);
    if (emit) {
        if (JS_ResolveModule(context, module) < 0) return fail(context);
        program.link();
        const auto made = translate(program, JS_GetVersion());
        write(emit, made.files);
        for (const auto& r : made.refused) std::fprintf(stderr, "%s\n", r.c_str());
        return 0;
    }
    JSValue result = JS_EvalFunction(context, module);
    int status = 0;
    for (JSContext* at = nullptr; JS_ExecutePendingJob(runtime, &at) > 0;) {}
    if (JS_IsException(result)) status = fail(context);
    else if (JS_PromiseState(context, result) == JS_PROMISE_REJECTED) JS_Throw(context, JS_PromiseResult(context, result)), status = fail(context);
    JS_FreeValue(context, result);
    std::uint32_t rests{}, retired{};
    hnCounts(runtime, &rests, &retired);
    if (with) std::fprintf(stderr, "back to the interpreter: %u, given up: %u\n", rests, retired);
    // Values that were not let go would show here and nowhere else.
    JS_RunGC(runtime);
    JSMemoryUsage left;
    JS_ComputeMemoryUsage(runtime, &left);
    std::printf("left: %lld objects, %lld strings, %lld properties\n", (long long)left.obj_count, (long long)left.str_count, (long long)left.prop_count);
    std::fflush(stdout);
    JS_FreeContext(context);
    JS_FreeRuntime(runtime);
    return modules.wrong ? 3 : status;
}
