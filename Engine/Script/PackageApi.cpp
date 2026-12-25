// definePackage, and asking a package between steps what it is doing; see Lib/Package.js.
#include "Internal.hpp"
#include <haniya/world/Simulation.hpp>
#include <ostream>

namespace haniya::script {
namespace {
Instance& instance(JSContext* ctx) { return *static_cast<Instance*>(JS_GetContextOpaque(ctx)); }

JSValue jsRegisterPackage(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto& inst = instance(ctx);
    if (!inst.registering) return throwError(ctx, Error{ErrorCode::Locked, "definePackage", "packages are defined while modules load"});
    inst.packages.push_back(jsReadString(ctx, argv[0]));
    return JS_UNDEFINED;
}
JSValue jsPackageAsker(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    instance(ctx).packageAsker = JS_DupValue(ctx, argv[0]);
    return JS_UNDEFINED;
}
}  // namespace

void attachPackageNatives(JSContext* ctx, JSValue native) {
    JS_SetPropertyStr(ctx, native, "registerPackage", JS_NewCFunction(ctx, jsRegisterPackage, "registerPackage", 1));
    JS_SetPropertyStr(ctx, native, "packageAsker", JS_NewCFunction(ctx, jsPackageAsker, "packageAsker", 1));
}

std::vector<std::string> Host::packages() const { return impl_->active ? impl_->active->packages : std::vector<std::string>{}; }

Result<std::string> Host::askPackage(const std::string& name, std::string_view question) {
    auto& inst = *impl_->active;
    if (std::ranges::find(inst.packages, name) == inst.packages.end()) {
        std::string all;
        for (const auto& each : inst.packages) all += (all.empty() ? "" : ", ") + each;
        return Error{ErrorCode::MissingInput, name, "the game uses no such package; " + (all.empty() ? "it uses none" : "there are " + all)};
    }
    std::string answer;
    auto error = impl_->simulation->inspect("package", [&](world::StepContext& step) -> Status {
        inst.resetInterrupt();
        inst.enter(step, world::Phase::Publish, "package", inst.entry);
        const OutsideGame asking(inst);
        JSValue args[2]{JS_NewStringLen(inst.ctx, name.data(), name.size()), JS_ParseJSON(inst.ctx, std::string(question).c_str(), question.size(), "question")};
        JSValue ret = JS_Call(inst.ctx, inst.packageAsker, JS_UNDEFINED, 2, args);
        for (auto& each : args) JS_FreeValue(inst.ctx, each);
        inst.stepCtx = nullptr;
        if (JS_IsException(ret)) return formatException(inst.ctx, inst, name);
        answer = jsReadString(inst.ctx, ret);
        JS_FreeValue(inst.ctx, ret);
        return step.violation();
    });
    impl_->finishStepTx(false);
    if (error) return *error;
    return answer;
}

void emitPackageDts(std::ostream& out) {
    out << R"(  /** For the author of a package (package.haniya): called once at the top of its entry, with the name in package.haniya.
      `state` answers { op: "package", name, question } of `haniya v2`: what the package is doing now, as values for JSON;
      say in its description what may be asked. Text under the key `entity` of a question arrives as an EntityId. A package that keeps something between steps has `capture` and `restore`,
      which ctx.capture and ctx.restore call with { packages: true }. `keep` and `find` turn entities into what a saved
      world can hold and back; `find` gives null for one that is gone. */
  export function definePackage(name: string, about: {
    state(question?: unknown): unknown;
    capture?(ctx: StepContext, keep: (entity: EntityId) => SavedPointer): unknown;
    restore?(ctx: StepContext, kept: unknown, find: (saved: SavedPointer) => EntityId | null): void;
  }): void;
)";
}
}  // namespace haniya::script
