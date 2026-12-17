#pragma once
#include "Internal.hpp"

namespace haniya::gameapi {
// Install api.generator, api.operator, api.gen, and the isolated audit environment on vm.
void installContentApi(Vm& vm, int apiTableIndex);
// Install ctx:generated and ctx:generatedData on ctxTableIndex.
void installContentCtx(Vm& vm, int ctxTableIndex);

// Temporarily installs audit traps for os/io/debug/package/coroutine/math.random during register(api),
// restoring the standard system sandbox on destruction.
class RegisterAuditGuard {
public:
    explicit RegisterAuditGuard(Vm& vm);
    ~RegisterAuditGuard();
    RegisterAuditGuard(const RegisterAuditGuard&) = delete;
    RegisterAuditGuard& operator=(const RegisterAuditGuard&) = delete;
private:
    Vm& vm_;
    int savedMath_ = LUA_NOREF;
};

// Serialize operator registry metadata and module generator products into JSON for Modules::describe().
void describeContent(const Modules::Impl& impl, nlohmann::json& operatorsOut, nlohmann::json& generatorsOut);
}
