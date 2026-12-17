// M1-A JS runtime trial (Docs/Decisions/D-007-JsRuntime.md).
// Built twice: TRIAL_BASELINE (empty baseline) and QuickJS-ng v0.18.0. Not part of the engine.
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef TRIAL_BASELINE
#include <quickjs.h>
#endif

namespace {
std::string quote(const std::string& text) {
    std::string out = "\"";
    for (char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        else if (c == '\n') { out += "\\n"; continue; }
        else if (c == '\r') continue;
        else if (c == '\t') { out += "\\t"; continue; }
        out += c;
    }
    return out + "\"";
}

#ifndef TRIAL_BASELINE
struct Vm {
    JSRuntime* rt{};
    JSContext* ctx{};
    std::uint32_t interruptChecks{};
    std::uint32_t interruptLimit{0};

    static int onInterrupt(JSContext*, void* opaque) {
        auto& vm = *static_cast<Vm*>(opaque);
        ++vm.interruptChecks;
        return vm.interruptLimit > 0 && vm.interruptChecks >= vm.interruptLimit ? 1 : 0;
    }

    explicit Vm(std::size_t memoryLimit = 32u << 20, std::size_t maxStack = 256u << 10) {
        rt = JS_NewRuntime();
        if (!rt) throw std::runtime_error("JS_NewRuntime failed");
        JS_SetMemoryLimit(rt, memoryLimit);
        JS_SetMaxStackSize(rt, maxStack);
        JS_SetInterruptHandler(rt, onInterrupt, this);
        ctx = JS_NewContext(rt);
        if (!ctx) {
            JS_FreeRuntime(rt);
            throw std::runtime_error("JS_NewContext failed");
        }
    }
    ~Vm() {
        if (ctx) JS_FreeContext(ctx);
        if (rt) JS_FreeRuntime(rt);
    }
    Vm(const Vm&) = delete;
    Vm& operator=(const Vm&) = delete;

    std::size_t usedBytes() const {
        JSMemoryUsage mu{};
        JS_ComputeMemoryUsage(rt, &mu);
        return static_cast<std::size_t>(mu.malloc_size);
    }

    std::string formatException() const {
        JSValue ex = JS_GetException(ctx);
        const char* msg = JS_ToCString(ctx, ex);
        std::string text = msg ? msg : "unknown error";
        if (msg) JS_FreeCString(ctx, msg);
        JSValue file = JS_GetPropertyStr(ctx, ex, "fileName");
        JSValue line = JS_GetPropertyStr(ctx, ex, "lineNumber");
        JSValue col = JS_GetPropertyStr(ctx, ex, "columnNumber");
        JSValue stack = JS_GetPropertyStr(ctx, ex, "stack");
        std::string loc;
        if (JS_IsString(file)) {
            if (const char* f = JS_ToCString(ctx, file)) {
                loc = f;
                JS_FreeCString(ctx, f);
            }
        }
        std::int32_t ln = -1, cn = -1;
        if (JS_IsNumber(line)) JS_ToInt32(ctx, &ln, line);
        if (JS_IsNumber(col)) JS_ToInt32(ctx, &cn, col);
        std::string stackText;
        if (JS_IsString(stack)) {
            if (const char* s = JS_ToCString(ctx, stack)) {
                stackText = s;
                JS_FreeCString(ctx, s);
            }
        }
        JS_FreeValue(ctx, file);
        JS_FreeValue(ctx, line);
        JS_FreeValue(ctx, col);
        JS_FreeValue(ctx, stack);
        JS_FreeValue(ctx, ex);
        if (!loc.empty() && ln > 0) {
            loc += ":" + std::to_string(ln);
            if (cn > 0) loc += ":" + std::to_string(cn);
            return loc + ": " + text;
        }
        if (!stackText.empty()) {
            const auto firstLineEnd = stackText.find('\n');
            std::string first = stackText.substr(0, firstLineEnd);
            while (!first.empty() && (first.front() == ' ' || first.front() == '\t')) first.erase(first.begin());
            return text + " (" + first + ")";
        }
        return text;
    }

    bool evalModule(const std::string& code, const char* filename, JSValue& outNs, std::string& error) {
        JSValue func = JS_Eval(ctx, code.data(), code.size(), filename, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
        if (JS_IsException(func)) {
            error = formatException();
            return false;
        }
        auto* mod = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(func));
        if (JS_ResolveModule(ctx, func) < 0) {
            JS_FreeValue(ctx, func);
            error = formatException();
            return false;
        }
        JSValue res = JS_EvalFunction(ctx, func);
        if (JS_IsException(res)) {
            error = formatException();
            return false;
        }
        if (JS_IsPromise(res)) {
            JSContext* pending{};
            while (JS_ExecutePendingJob(rt, &pending) > 0) {}
            if (JS_PromiseState(ctx, res) == JS_PROMISE_REJECTED) {
                JSValue reason = JS_PromiseResult(ctx, res);
                JS_FreeValue(ctx, res);
                JS_Throw(ctx, reason);
                error = formatException();
                return false;
            }
        }
        JS_FreeValue(ctx, res);
        outNs = JS_GetModuleNamespace(ctx, mod);
        if (JS_IsException(outNs)) {
            error = formatException();
            return false;
        }
        return true;
    }
};

struct SignalsF64 {
    std::vector<double> period, phase;
    std::vector<std::uint8_t> green;
    explicit SignalsF64(std::size_t n) : period(n), phase(n), green(n) {
        for (std::size_t i = 0; i < n; ++i) period[i] = 4.0 + double(i % 7);
    }
};

struct SignalsF32 {
    std::vector<float> period, phase;
    std::vector<std::uint8_t> green;
    explicit SignalsF32(std::size_t n) : period(n), phase(n), green(n) {
        for (std::size_t i = 0; i < n; ++i) period[i] = 4.0f + float(i % 7);
    }
};

JSValue wrapBuffer(JSContext* ctx, void* ptr, std::size_t bytes, JSTypedArrayEnum kind, std::vector<JSValue>& buffers) {
    static std::uint8_t dummy = 0;
    auto* raw = bytes ? static_cast<std::uint8_t*>(ptr) : &dummy;
    JSValue ab = JS_NewArrayBuffer(ctx, raw, bytes, 0, nullptr, nullptr, false);
    buffers.push_back(ab);
    JSValue ta = JS_NewTypedArray(ctx, 1, &ab, kind);
    return ta;
}

template<class T, JSTypedArrayEnum Kind>
std::string runBatchTick(Vm& vm, JSValueConst fn, std::vector<T>& period, std::vector<T>& phase,
                         std::vector<std::uint8_t>& green, double dt) {
    const std::size_t n = period.size();
    std::vector<T> nextPeriod = period, nextPhase = phase;
    std::vector<std::uint8_t> nextGreen = green;
    std::vector<JSValue> buffers;
    buffers.reserve(3);
    JSValue batch = JS_NewObject(vm.ctx);
    JS_SetPropertyStr(vm.ctx, batch, "n", JS_NewUint32(vm.ctx, static_cast<std::uint32_t>(n)));
    JS_SetPropertyStr(vm.ctx, batch, "period", wrapBuffer(vm.ctx, nextPeriod.data(), nextPeriod.size() * sizeof(T), Kind, buffers));
    JS_SetPropertyStr(vm.ctx, batch, "phase", wrapBuffer(vm.ctx, nextPhase.data(), nextPhase.size() * sizeof(T), Kind, buffers));
    JS_SetPropertyStr(vm.ctx, batch, "green", wrapBuffer(vm.ctx, nextGreen.data(), nextGreen.size(), JS_TYPED_ARRAY_UINT8, buffers));
    JSValue args[2] = {batch, JS_NewFloat64(vm.ctx, dt)};
    JSValue ret = JS_Call(vm.ctx, fn, JS_UNDEFINED, 2, args);
    for (JSValue ab : buffers) {
        JS_DetachArrayBuffer(vm.ctx, ab);
        JS_FreeValue(vm.ctx, ab);
    }
    JS_FreeValue(vm.ctx, args[0]);
    JS_FreeValue(vm.ctx, args[1]);
    if (JS_IsException(ret)) return vm.formatException();
    JS_FreeValue(vm.ctx, ret);
    for (std::size_t i = 0; i < n; ++i) {
        if (!std::isfinite(nextPeriod[i]) || !std::isfinite(nextPhase[i]))
            return "non-finite value at index " + std::to_string(i);
    }
    period.swap(nextPeriod);
    phase.swap(nextPhase);
    green.swap(nextGreen);
    return {};
}

bool unpackStrictU64(JSContext* ctx, JSValueConst val, std::uint64_t& out) {
    if (!JS_IsBigInt(val)) return false;
    if (JS_ToBigUint64(ctx, &out, val) != 0) return false;
    JSValue roundtrip = JS_NewBigUint64(ctx, out);
    const bool exact = JS_IsStrictEqual(ctx, val, roundtrip);
    JS_FreeValue(ctx, roundtrip);
    return exact;
}
#endif
}  // namespace

int main(int argc, char** argv) {
    (void)argc;
    const auto exeBytes = std::filesystem::file_size(argv[0]);
#ifdef TRIAL_BASELINE
    std::cout << "{\"runtime\": \"baseline\", \"executableBytes\": " << exeBytes << "}\n";
    return 0;
#else
    try {
        using clock = std::chrono::steady_clock;
        const std::string goodMod = R"(
export function cycle(b, dt) {
  const n = b.n;
  const period = b.period;
  const phase = b.phase;
  const green = b.green;
  for (let i = 0; i < n; i++) {
    let p = phase[i] + dt;
    const per = period[i];
    if (p >= per) p -= per;
    phase[i] = p;
    green[i] = p < per * 0.5 ? 1 : 0;
  }
}
export function echo64(id, seed, arr) {
  arr[0] = id;
  arr[1] = seed;
  return [id, seed];
}
)";
        // 1. Cold start: runtime + context + module compile & eval (300x).
        constexpr int starts = 300;
        std::string err;
        auto t0 = clock::now();
        for (int i = 0; i < starts; ++i) {
            Vm vm;
            JSValue ns = JS_UNDEFINED;
            if (!vm.evalModule(goodMod, "traffic.js", ns, err)) throw std::runtime_error(err);
            JS_FreeValue(vm.ctx, ns);
        }
        const double startUs = std::chrono::duration<double, std::micro>(clock::now() - t0).count() / starts;

        // 2. Empty VM memory, loaded memory, and 10k TypedArray batch ticks (f64 + f32).
        Vm vm;
        const std::size_t emptyBytes = vm.usedBytes();
        JSValue ns = JS_UNDEFINED;
        if (!vm.evalModule(goodMod, "traffic.js", ns, err)) throw std::runtime_error(err);
        const std::size_t loadedBytes = vm.usedBytes();
        JSValue cycleFn = JS_GetPropertyStr(vm.ctx, ns, "cycle");

        SignalsF64 s64(10'000);
        if (auto e = runBatchTick<double, JS_TYPED_ARRAY_FLOAT64>(vm, cycleFn, s64.period, s64.phase, s64.green, 1.0 / 60.0); !e.empty())
            throw std::runtime_error(e);
        constexpr int ticks = 100;
        t0 = clock::now();
        for (int i = 0; i < ticks; ++i)
            if (auto e = runBatchTick<double, JS_TYPED_ARRAY_FLOAT64>(vm, cycleFn, s64.period, s64.phase, s64.green, 1.0 / 60.0); !e.empty())
                throw std::runtime_error(e);
        const double tickMs10k = std::chrono::duration<double, std::milli>(clock::now() - t0).count() / ticks;
        double checksum = 0;
        for (std::size_t i = 0; i < s64.phase.size(); ++i) checksum += s64.phase[i] * double(i % 13 + 1) + s64.green[i];

        SignalsF32 s32(10'000);
        if (auto e = runBatchTick<float, JS_TYPED_ARRAY_FLOAT32>(vm, cycleFn, s32.period, s32.phase, s32.green, 1.0 / 60.0); !e.empty())
            throw std::runtime_error(e);
        t0 = clock::now();
        for (int i = 0; i < ticks; ++i)
            if (auto e = runBatchTick<float, JS_TYPED_ARRAY_FLOAT32>(vm, cycleFn, s32.period, s32.phase, s32.green, 1.0 / 60.0); !e.empty())
                throw std::runtime_error(e);
        const double tickMs10kF32 = std::chrono::duration<double, std::milli>(clock::now() - t0).count() / ticks;
        const std::size_t afterBatchBytes = vm.usedBytes();

        // 3. 64-bit EntityHandle (> 2^53) and Seed64 round-trip precision + reject raw JS number.
        constexpr std::uint64_t highHandle = (std::uint64_t(0x12345678u) << 32) | 0x9ABCDEF1ull;
        constexpr std::uint64_t maxHandle = 0xFFFFFFFFFFFFFFFFull;
        constexpr std::uint64_t highSeed = 0xFFFFFFFFFFFFFFFDull;
        const bool numberLosesPrecision = static_cast<std::uint64_t>(static_cast<double>(highHandle)) != highHandle;
        JSValue echoFn = JS_GetPropertyStr(vm.ctx, ns, "echo64");
        std::vector<std::uint64_t> u64Buf(2, 0);
        std::vector<JSValue> bufs;
        JSValue args[3] = {
            JS_NewBigUint64(vm.ctx, highHandle),
            JS_NewBigUint64(vm.ctx, highSeed),
            wrapBuffer(vm.ctx, u64Buf.data(), u64Buf.size() * sizeof(std::uint64_t), JS_TYPED_ARRAY_BIG_UINT64, bufs)
        };
        JSValue pair = JS_Call(vm.ctx, echoFn, JS_UNDEFINED, 3, args);
        for (JSValue ab : bufs) { JS_DetachArrayBuffer(vm.ctx, ab); JS_FreeValue(vm.ctx, ab); }
        for (JSValue a : args) JS_FreeValue(vm.ctx, a);
        std::uint64_t outId = 0, outSeed = 0, outMax = 0;
        JSValue v0 = JS_GetPropertyUint32(vm.ctx, pair, 0);
        JSValue v1 = JS_GetPropertyUint32(vm.ctx, pair, 1);
        JSValue maxVal = JS_NewBigUint64(vm.ctx, maxHandle);
        JSValue rawNum = JS_NewFloat64(vm.ctx, 42.0);
        const bool handleExact = unpackStrictU64(vm.ctx, v0, outId) && outId == highHandle &&
                                 unpackStrictU64(vm.ctx, v1, outSeed) && outSeed == highSeed &&
                                 unpackStrictU64(vm.ctx, maxVal, outMax) && outMax == maxHandle &&
                                 u64Buf[0] == highHandle && u64Buf[1] == highSeed;
        std::uint64_t rejected = 0;
        const bool numberRejected = !unpackStrictU64(vm.ctx, rawNum, rejected);
        JS_FreeValue(vm.ctx, v0);
        JS_FreeValue(vm.ctx, v1);
        JS_FreeValue(vm.ctx, maxVal);
        JS_FreeValue(vm.ctx, rawNum);
        JS_FreeValue(vm.ctx, pair);
        JS_FreeValue(vm.ctx, echoFn);

        // 4. Syntax error with file:line:col; interrupt, memory, and stack limits; old VM intact.
        std::string syntaxErr;
        {
            Vm bad;
            JSValue badNs = JS_UNDEFINED;
            bad.evalModule("export const a = 1;\nexport function f( {\n  return a;\n}\n", "broken.js", badNs, syntaxErr);
        }
        bool interruptOk = false, memOk = false, stackOk = false;
        {
            Vm lim;
            lim.interruptLimit = 200;
            JSValue r = JS_Eval(lim.ctx, "for (;;) {}", 11, "loop.js", JS_EVAL_TYPE_GLOBAL);
            interruptOk = JS_IsException(r);
            if (interruptOk) (void)lim.formatException();
            else JS_FreeValue(lim.ctx, r);
        }
        {
            Vm lim(1u << 20);
            const char* alloc = "const a = []; for (let i = 0; i < 100000; i++) a.push(new Uint8Array(1024));";
            JSValue r = JS_Eval(lim.ctx, alloc, std::strlen(alloc), "oom.js", JS_EVAL_TYPE_GLOBAL);
            memOk = JS_IsException(r);
            if (memOk) (void)lim.formatException();
            else JS_FreeValue(lim.ctx, r);
        }
        {
            Vm lim(32u << 20, 256u << 10);
            const char* rec = "function f(n) { return f(n + 1); } f(0);";
            JSValue r = JS_Eval(lim.ctx, rec, std::strlen(rec), "stack.js", JS_EVAL_TYPE_GLOBAL);
            stackOk = JS_IsException(r);
            if (stackOk) (void)lim.formatException();
            else JS_FreeValue(lim.ctx, r);
        }
        const bool oldKeepsRunning = runBatchTick<double, JS_TYPED_ARRAY_FLOAT64>(
            vm, cycleFn, s64.period, s64.phase, s64.green, 1.0 / 60.0).empty();

        JS_FreeValue(vm.ctx, cycleFn);
        JS_FreeValue(vm.ctx, ns);

        std::cout << "{\"runtime\": \"quickjs-ng\", \"version\": \"0.18.0\""
                  << ", \"executableBytes\": " << exeBytes
                  << ", \"emptyVmBytes\": " << emptyBytes
                  << ", \"vmBytesLoaded\": " << loadedBytes
                  << ", \"vmBytesAfterBatch\": " << afterBatchBytes
                  << ", \"startUs\": " << startUs
                  << ", \"tickMs10k\": " << tickMs10k
                  << ", \"tickMs10kF32\": " << tickMs10kF32
                  << ", \"checksum\": " << checksum
                  << ", \"handle64Exact\": " << (handleExact ? "true" : "false")
                  << ", \"numberLosesPrecision\": " << (numberLosesPrecision ? "true" : "false")
                  << ", \"rawNumberRejected\": " << (numberRejected ? "true" : "false")
                  << ", \"syntaxError\": " << quote(syntaxErr)
                  << ", \"interruptTriggered\": " << (interruptOk ? "true" : "false")
                  << ", \"memoryLimitTriggered\": " << (memOk ? "true" : "false")
                  << ", \"stackLimitTriggered\": " << (stackOk ? "true" : "false")
                  << ", \"oldKeepsRunning\": " << (oldKeepsRunning ? "true" : "false")
                  << "}\n";
        return (handleExact && numberLosesPrecision && numberRejected && !syntaxErr.empty() &&
                interruptOk && memOk && stackOk && oldKeepsRunning) ? 0 : 2;
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
#endif
}
