// Math.random and the clock, which a recording has to repeat although any code may use them.
#include "Internal.hpp"

extern "C" double (*hn_clock)(JSContext*, double);  // Asked by Date and performance.now with the true time; see cmake/QuickJs.cmake.
extern "C" uint64_t hn_random(JSContext*, uint64_t);  // The state of Math.random; one that is not 0 replaces it.

namespace haniya::script {
namespace {
double told(JSContext* ctx, double now) {
    const auto* inst = static_cast<const Instance*>(JS_GetContextOpaque(ctx));
    // Tasks run whenever a core is free, and tests are no part of the game.
    auto* log = inst && !inst->testing && (inst->registering || inst->stepCtx) ? inst->host->services.clock : nullptr;
    if (!log) return now;
    if (log->plays) {
        if (log->said.empty()) return now;  // The game went another way, which the replay reports.
        now = log->said.front();
        log->said.pop_front();
    } else if (log->keeps) {
        log->said.push_back(now);
    }
    return now;
}
const bool asked = (hn_clock = told, true);
}  // namespace

void seedChance(Instance& inst, std::string_view what, std::uint64_t which) {
    base::Hasher h;
    h.u64(inst.host->sessionSeed).text(what).u64(which);
    (void)hn_random(inst.ctx, h.value() | 1);
}

OutsideGame::OutsideGame(Instance& inst) : inst_(inst), chance_(hn_random(inst.ctx, 0)) { inst_.testing = asked; }
OutsideGame::~OutsideGame() {
    inst_.testing = false;
    (void)hn_random(inst_.ctx, chance_);
}
}  // namespace haniya::script
