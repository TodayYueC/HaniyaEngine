// Tests written in TypeScript: defineTest, and what the host needs to run one between steps. Development only.
#include "Internal.hpp"
#include <haniya/world/Replay.hpp>
#include <haniya/world/Simulation.hpp>
#include <ostream>

namespace haniya::script {
namespace {
JSValue jsRegisterTest(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst->registering) return throwError(ctx, Error{ErrorCode::Locked, "defineTest", "tests are defined while modules load"});
    if (!inst->host->services.tests) return JS_UNDEFINED;
    auto name = jsReadString(ctx, argv[0]);
    for (const auto& t : inst->tests)
        if (t.about.name == name) return throwError(ctx, Error{ErrorCode::Conflict, "defineTest", "there are two tests named \"" + name + "\"; the other is at " + t.about.location});
    TestInfo about{std::move(name), callerSource(ctx), 0, {}};
    std::int64_t steps = 0, count = 0;
    JS_ToInt64(ctx, &steps, argv[2]);
    about.maxSteps = std::uint64_t(steps);
    JS_GetLength(ctx, argv[3], &count);
    for (std::int64_t i = 0; i < count; ++i) {
        JSValue each = JS_GetPropertyInt64(ctx, argv[3], i);
        about.arguments.push_back(jsReadString(ctx, each));
        JS_FreeValue(ctx, each);
    }
    inst->tests.push_back({std::move(about), JS_DupValue(ctx, argv[1])});
    return JS_UNDEFINED;
}

JSValue jsTestDriver(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    static_cast<Instance*>(JS_GetContextOpaque(ctx))->testDriver = JS_DupValue(ctx, argv[0]);
    return JS_UNDEFINED;
}

JSValue jsCheckInput(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto control = controlNamed(jsReadString(ctx, argv[0]));
    if (auto* err = std::get_if<Error>(&control)) return throwError(ctx, *err);
    return JS_UNDEFINED;
}

JSValue jsFindMember(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    const auto member = jsReadString(ctx, argv[0]);
    std::vector<EntityHandle> found;
    if (auto err = inst->stepCtx->each<const world::Origin>([&](EntityHandle h, const world::Origin& o) { if (o.member == member) found.push_back(h); }))
        return throwError(ctx, *err);
    if (found.size() == 1) return packEntity(ctx, found[0]);
    return throwError(ctx, Error{ErrorCode::MissingInput, "find", found.empty()
        ? "no entity was spawned with { member: \"" + member + "\" }"
        : std::to_string(found.size()) + " entities were spawned with { member: \"" + member + "\" }; use ctx.query to choose one"});
}

JSValue jsNameOf(JSContext* ctx, JSValueConst, int, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    auto live = unpackLive(ctx, argv[0], *inst, "entity");
    if (auto* err = std::get_if<Error>(&live)) return throwError(ctx, *err);
    const auto handle = std::get<EntityHandle>(live);
    std::string name = "entity " + std::to_string((std::uint64_t(handle.generation) << 32) | handle.slot);
    if (const auto* origin = world::originOf(inst->stepCtx->view(), handle)) {
        if (!origin->member.empty()) name = "\"" + origin->member + "\" (" + name + ")";
        name += ", spawned by " + origin->system + " at " + toSource(inst->maps, origin->location);
    }
    return JS_NewStringLen(ctx, name.data(), name.size());
}

JSValue stringList(JSContext* ctx, std::span<const std::string> list) {
    JSValue out = JS_NewArray(ctx);
    for (std::size_t i = 0; i < list.size(); ++i) JS_SetPropertyUint32(ctx, out, std::uint32_t(i), JS_NewStringLen(ctx, list[i].data(), list[i].size()));
    return out;
}
}  // namespace

void attachTestNatives(JSContext* ctx, JSValue native, Instance& inst) {
    JS_SetPropertyStr(ctx, native, "registerTest", JS_NewCFunction(ctx, jsRegisterTest, "registerTest", 4));
    JS_SetPropertyStr(ctx, native, "testDriver", JS_NewCFunction(ctx, jsTestDriver, "testDriver", 1));
    JS_SetPropertyStr(ctx, native, "checkInput", JS_NewCFunction(ctx, jsCheckInput, "checkInput", 1));
    JS_SetPropertyStr(ctx, native, "findMember", JS_NewCFunction(ctx, jsFindMember, "findMember", 1));
    JS_SetPropertyStr(ctx, native, "nameOf", JS_NewCFunction(ctx, jsNameOf, "nameOf", 1));
    JS_SetPropertyStr(ctx, native, "actions", stringList(ctx, inst.host->services.actions));
    const auto buttons = gamepadButtonNames();
    const std::vector<std::string> names(buttons.begin(), buttons.end());
    JS_SetPropertyStr(ctx, native, "padButtons", stringList(ctx, names));
}

std::string Host::source(std::string text) const { return impl_->active ? toSource(impl_->active->maps, std::move(text)) : text; }

std::vector<TestInfo> Host::tests() const {
    std::vector<TestInfo> out;
    if (impl_->active)
        for (const auto& t : impl_->active->tests) out.push_back(t.about);
    return out;
}

Result<std::string> Host::resumeTest(std::size_t index, std::string_view answer, bool fresh) {
    auto& inst = *impl_->active;
    std::string turn;
    // Tests look at the world between steps and act on it only through input, as a player would.
    auto error = impl_->simulation->inspect("test", [&](world::StepContext& step) -> Status {
        inst.resetInterrupt();
        inst.enter(step, world::Phase::Publish, "test", inst.entry);
        const OutsideGame test(inst);
        JSValue args[4]{inst.tests.at(index).fn, buildStepContext(inst.ctx, inst), JS_ParseJSON(inst.ctx, std::string(answer).c_str(), answer.size(), "answer"),
                        JS_NewBool(inst.ctx, fresh)};
        JSValue ret = JS_Call(inst.ctx, inst.testDriver, JS_UNDEFINED, 4, args);
        JS_FreeValue(inst.ctx, args[1]);
        JS_FreeValue(inst.ctx, args[2]);
        inst.stepCtx = nullptr;
        if (JS_IsException(ret)) return formatException(inst.ctx, inst, "test");
        turn = jsReadString(inst.ctx, ret);
        JS_FreeValue(inst.ctx, ret);
        return step.violation();
    });
    impl_->finishStepTx(false);
    if (error) return *error;
    return toSource(impl_->active->maps, std::move(turn));
}

void emitTestingDts(std::ostream& out) {
    out << R"(  export type JsonValue = null | boolean | number | string | readonly JsonValue[] | { readonly [key: string]: JsonValue };
  /** An operation of `haniya v2`, such as { op: "capture", path: "a.png" } or { op: "query", x: 10, y: 10 }. */
  export interface TestRequest { readonly op: string; readonly [key: string]: JsonValue | undefined; }
  /** Looks at the world between steps and acts on it through input. A failed check ends the test and reports the step, the
      object, the expected and the actual value, and the line. */
  export interface TestContext {
    /** Everything systems see, for reading: query, get, events, input, action. New at every yield. */
    readonly ctx: StepContext;
    /** Steps done so far. */
    readonly step: number;
    /** An action, or an input such as "key:KeyW", "mouse:left" or "pad:leftX", until release. */
    hold(input: ActionName | ControlName, value?: number): void;
    release(input: ActionName | ControlName): void;
    /** Held for the next step only. */
    press(input: ActionName | ControlName, value?: number): void;
    mouse(x: number, y: number): void; wheel(y: number, x?: number): void; type(text: string): void;
    /** The fields of the "input" operation of `haniya v2`, for touches, several gamepads and the rest. */
    input(state: Readonly<Record<string, JsonValue>>): void;
    /** The one entity spawned with this member. */
    find(member: string): EntityId;
    get: StepContext["get"];
    /** Compares the given fields of a component; numbers may differ by the tolerance, 0.0001 by default. */
    check<S extends ComponentSchema>(entity: EntityId, component: ComponentRef<string, S>, expected: Partial<ComponentState<S>>, tolerance?: number): void;
    /** Compares lists and objects field by field; an expected object lists only the fields that matter. */
    equal(actual: unknown, expected: unknown, what?: string): void;
    near(actual: number | ArrayLike<number>, expected: number | ArrayLike<number>, tolerance: number, what?: string): void;
    ok(value: unknown, what?: string): void;
    fail(what: string): never;
    /** yield* t.until(ctx => ..., 300, "the door opens"): steps until it is true and fails after that many steps (600). */
    until(condition: (ctx: StepContext) => unknown, steps?: number, what?: string): Generator<number, number, JsonValue>;
  }
  /** A test for `haniya test`, run in a fresh game: yield n runs n steps, yield alone one, and yield { op: ... } answers a request.
      Files named *.test.ts are loaded for tests only and are not packed.
      maxSteps: how many steps it may take, instead of --max-steps (36000). arguments: what the game is started with, see input.launch. */
  export function defineTest(name: string, options: { maxSteps?: number; arguments?: readonly string[] },
    run: (t: TestContext) => Generator<number | void | TestRequest, void, JsonValue>): void;
  export function defineTest(name: string, run: (t: TestContext) => Generator<number | void | TestRequest, void, JsonValue>): void;

)";
}

}  // namespace haniya::script
