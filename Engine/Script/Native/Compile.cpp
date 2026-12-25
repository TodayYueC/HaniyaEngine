#include "Compile.hpp"
#include "NativeHeaders.inc"
#include "Program.hpp"
#include "ScriptLibrary.inc"
#include <memory>

namespace haniya::script::native {
base::Result<Code> compileScripts(const std::map<std::string, std::string>& modules, const std::map<std::string, std::string>& unwanted) {
    const std::unique_ptr<JSRuntime, decltype(&JS_FreeRuntime)> runtime(JS_NewRuntime(), JS_FreeRuntime);
    const std::unique_ptr<JSContext, decltype(&JS_FreeContext)> context(JS_NewContext(runtime.get()), JS_FreeContext);
    auto* const ctx = context.get();
    // Each module is looked at on its own; what it imports only has to be there.
    JS_SetModuleLoaderFunc(runtime.get(), nullptr, [](JSContext* c, const char* name, void*) { return JS_NewCModule(c, name, [](JSContext*, JSModuleDef*) { return 0; }); }, nullptr);
    Program program;
    // As Library.cpp and Runtime.cpp of the script host do it.
    const auto add = [&](const std::string& name, const char* text, std::size_t size, int kind) -> std::string {
        JSValue made = JS_Eval(ctx, text, size, name.c_str(), kind | JS_EVAL_FLAG_COMPILE_ONLY);
        std::string error;
        if (JS_IsException(made)) {
            JSValue thrown = JS_GetException(ctx);
            const char* const why = JS_ToCString(ctx, thrown);
            error = why ? why : "does not load";
            JS_FreeCString(ctx, why);
            JS_FreeValue(ctx, thrown);
        } else {
            program.add(ctx, name, made);
        }
        if (JS_VALUE_GET_TAG(made) != JS_TAG_MODULE) JS_FreeValue(ctx, made);  // The context keeps modules.
        return error;
    };
    for (const auto& file : librarySources)
        if (const auto error = add(file.name, reinterpret_cast<const char*>(file.code), file.size, JS_EVAL_TYPE_GLOBAL); !error.empty())
            return base::Error{base::ErrorCode::Script, file.name, error};
    for (const auto& [path, text] : modules)
        if (const auto error = add(path, text.c_str(), text.size(), JS_EVAL_TYPE_MODULE); !error.empty())
            return base::Error{base::ErrorCode::Script, path, error};
    program.link();
    for (auto& f : program.functions)
        if (const auto it = unwanted.find(program.place(f)); it != unwanted.end() && f.refused.empty()) f.refused = it->second;
    auto made = translate(program, JS_GetVersion());
    Code out;
    out.compiled = made.compiled, out.interpreted = made.interpreted, out.refused = std::move(made.refused);
    for (const auto& file : nativeHeaders) out.headers.emplace(file.name, std::string(reinterpret_cast<const char*>(file.code), file.size));
    out.sources = std::move(made.files);
    return out;
}
}  // namespace haniya::script::native
