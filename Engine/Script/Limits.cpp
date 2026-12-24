// Script memory, stack and execution budgets. Each one is a runaway guard that a project can
// raise in project.haniya, so every message names its setting.
#include "Internal.hpp"
#include "Native/Describe.h"
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <pthread.h>
#include <sys/resource.h>
#endif

namespace haniya::script {
namespace {

// Each block carries its size in front, which keeps usage exact on every platform.
constexpr std::size_t header = alignof(std::max_align_t);
static_assert(header >= sizeof(std::size_t));

std::size_t sizeOf(const void* block);

void* allocate(ScriptMemory& memory, std::size_t size, bool zero) {
    if (memory.arriving) {
        void* block = std::exchange(memory.arriving, nullptr);
        memory.used += sizeOf(block);
        return block;
    }
    if (size > memory.limit - std::min(memory.limit, memory.used)) {
        memory.refused = size;
        return nullptr;
    }
    auto* raw = static_cast<std::byte*>(zero ? std::calloc(1, size + header) : std::malloc(size + header));
    if (!raw) {
        memory.refused = size;
        return nullptr;
    }
    std::memcpy(raw, &size, sizeof size);
    memory.used += size;
    return raw + header;
}
std::size_t sizeOf(const void* block) {
    std::size_t size = 0;
    if (block) std::memcpy(&size, static_cast<const std::byte*>(block) - header, sizeof size);
    return size;
}

void* scriptCalloc(void* opaque, std::size_t count, std::size_t size) {
    if (size && count > SIZE_MAX / 2 / size) return nullptr;
    return allocate(*static_cast<ScriptMemory*>(opaque), count * size, true);
}
void* scriptMalloc(void* opaque, std::size_t size) { return allocate(*static_cast<ScriptMemory*>(opaque), size, false); }
void scriptFree(void* opaque, void* block) {
    if (!block) return;
    auto& memory = *static_cast<ScriptMemory*>(opaque);
    memory.used -= sizeOf(block);
    if (block == memory.leaving) {
        memory.leaving = nullptr;
        return;
    }
    std::free(static_cast<std::byte*>(block) - header);
}
void* scriptRealloc(void* opaque, void* block, std::size_t size) {
    if (!block) return scriptMalloc(opaque, size);
    if (!size) {
        scriptFree(opaque, block);
        return nullptr;
    }
    auto& memory = *static_cast<ScriptMemory*>(opaque);
    const auto old = sizeOf(block);
    if (size > old && size - old > memory.limit - std::min(memory.limit, memory.used)) {
        memory.refused = size;
        return nullptr;
    }
    auto* raw = static_cast<std::byte*>(std::realloc(static_cast<std::byte*>(block) - header, size + header));
    if (!raw) {
        memory.refused = size;
        return nullptr;
    }
    std::memcpy(raw, &size, sizeof size);
    memory.used += size - old;
    return raw + header;
}

// Bytes left on this thread's native stack, which JavaScript calls also consume.
std::size_t nativeStackLeft(std::size_t wanted) {
    const volatile char here = 0;
    const auto now = reinterpret_cast<std::uintptr_t>(&here);
#if defined(_WIN32)
    (void)wanted;
    ULONG_PTR low = 0, high = 0;
    GetCurrentThreadStackLimits(&low, &high);
    return now - low;
#else
    // The main thread's stack grows up to the soft limit, which may be raised to the hard one.
    rlimit limit{};
    if (getrlimit(RLIMIT_STACK, &limit) == 0 && limit.rlim_cur != RLIM_INFINITY && limit.rlim_cur < wanted + (1u << 20) &&
        (limit.rlim_max == RLIM_INFINITY || limit.rlim_max >= wanted + (1u << 20))) {
        limit.rlim_cur = wanted + (1u << 20);
        (void)setrlimit(RLIMIT_STACK, &limit);
    }
    pthread_attr_t attributes;
    void* low = nullptr;
    std::size_t size = 0;
    if (pthread_getattr_np(pthread_self(), &attributes) != 0) return wanted;
    pthread_attr_getstack(&attributes, &low, &size);
    pthread_attr_destroy(&attributes);
    return size ? now - reinterpret_cast<std::uintptr_t>(low) : wanted;
#endif
}

std::string mib(std::size_t bytes) {
    char text[32];
    std::snprintf(text, sizeof text, "%.1f MiB", double(bytes) / double(1 << 20));
    return text;
}
std::string megaOps(std::uint64_t checks) { return std::to_string(checks / Budget::checksPerMegaOp) + " million"; }

}  // namespace

Block::~Block() {
    if (raw_) std::free(static_cast<std::byte*>(raw_) - header);
}

Block Block::take(JSContext* ctx, JSValueConst buffer) {
    auto& memory = static_cast<Instance*>(JS_GetContextOpaque(ctx))->memory;
    Block out;
    auto* data = JS_GetArrayBuffer(ctx, &out.size_, buffer);
    memory.leaving = hnBlockOf(data, out.size_);
    if (!memory.leaving) out.small_.assign(data, data + out.size_);
    void* raw = memory.leaving;
    JS_DetachArrayBuffer(ctx, buffer);
    if (raw && !memory.leaving) {
        out.raw_ = raw;
        out.data_ = data;
        return out;
    }
    if (std::exchange(memory.leaving, nullptr)) out.small_.assign(data, data + out.size_);  // Not of this heap, and still there.
    out.data_ = out.small_.data();
    return out;
}

JSValue Block::adopt(JSContext* ctx) && {
    if (!raw_) return JS_NewArrayBufferCopy(ctx, data_, size_);
    auto& memory = static_cast<Instance*>(JS_GetContextOpaque(ctx))->memory;
    memory.arriving = std::exchange(raw_, nullptr);
    auto* data = static_cast<std::uint8_t*>(js_malloc_rt(JS_GetRuntime(ctx), size_));
    return JS_NewArrayBuffer(ctx, data, size_, 0, [](JSRuntime* rt, void*, void* at, std::size_t size) { return js_realloc_rt(rt, at, size); }, nullptr, false);
}

static constexpr std::size_t reserve = 512u << 10;  // Engine functions called from the deepest script frame.

std::size_t stackHere(std::size_t wanted) {
    const auto left = nativeStackLeft(wanted + reserve);
    const auto kept = reserve + (64u << 10);  // What asks for it is called a little deeper.
    return std::min(wanted, left - std::min(left, kept));
}

namespace {
Status enoughStack(const Budget& budget) {
    if (const auto left = nativeStackLeft(budget.maxStack + reserve); left < budget.maxStack + reserve)
        return Error{ErrorCode::Exhausted, "limits.scriptStackKiB",
                     "needs " + std::to_string((budget.maxStack + reserve) >> 10) + " KiB of native stack but this program has " +
                         std::to_string(left >> 10) + " KiB left; lower limits.scriptStackKiB in project.haniya"};
    return {};
}
}  // namespace

Status moveToThisThread(Instance& inst, const Budget& budget) {
    if (auto err = enoughStack(budget)) return err;
    JS_UpdateStackTop(inst.rt);
    return {};
}

Status createRuntime(Instance& inst, const Budget& budget) {
    if (auto err = enoughStack(budget)) return err;
    static const JSMallocFunctions functions{scriptCalloc, scriptMalloc, scriptFree, scriptRealloc, sizeOf};
    inst.memory.limit = budget.memory;
    inst.rt = JS_NewRuntime2(&functions, &inst.memory);
    if (!inst.rt) return Error{ErrorCode::Exhausted, "script", memoryMessage(inst)};
    JS_SetMaxStackSize(inst.rt, budget.maxStack);
    return {};
}

std::string memoryMessage(const Instance& inst) {
    return "script memory budget exceeded: limit " + mib(inst.memory.limit) + ", in use " + mib(inst.memory.used) +
           ", this allocation needs " + mib(inst.memory.refused) +
           "; drop references to unused data or raise limits.scriptMemoryMiB in project.haniya";
}

std::string executionMessage(const Instance& inst) {
    const auto& budget = inst.host->budget;
    const auto checks = inst.registering ? budget.loadInterrupts : budget.interrupts;
    return std::string(inst.registering ? "script loading" : "this system run") + " was stopped after " + megaOps(checks) +
           " loop iterations and calls; look for an endless loop, or raise limits." +
           (inst.registering ? "scriptLoadMegaOps" : "scriptStepMegaOps") + " (now " +
           std::to_string(checks / Budget::checksPerMegaOp) + ") in project.haniya";
}

std::string stackMessage(const Instance& inst) {
    return "call stack exceeded " + std::to_string(inst.host->budget.maxStack >> 10) +
           " KiB; look for endless recursion, or raise limits.scriptStackKiB in project.haniya";
}

// Structural commands have no count limit; what they hold counts against script memory.
bool chargeCommand(JSContext* ctx, Instance& inst, std::size_t extra) {
    constexpr std::size_t perCommand = 256;  // Command record, origin and payload bookkeeping.
    inst.stepCommandBytes += perCommand + extra;
    const auto limit = inst.host->budget.memory;
    if (inst.stepCommandBytes <= limit) return true;
    throwError(ctx, Error{ErrorCode::Exhausted, "commands",
                          "structural commands of this system run hold " + mib(inst.stepCommandBytes) + " but the script memory limit is " +
                              mib(limit) + "; spread them over several steps or raise limits.scriptMemoryMiB in project.haniya"});
    return false;
}

}  // namespace haniya::script
