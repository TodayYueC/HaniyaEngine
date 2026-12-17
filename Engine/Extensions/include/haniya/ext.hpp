#pragma once
// Header-only C++20 thin wrapper over haniya/ext_abi.h. Zero engine library link dependencies.
#include <haniya/ext_abi.h>
#include <algorithm>
#include <cstring>
#include <span>
#include <string_view>
#include <type_traits>

namespace haniya::ext {

inline int32_t fail(HaniyaExtError* err, HaniyaExtStatus code, std::string_view msg) noexcept {
    if (err) {
        err->code = static_cast<int32_t>(code);
        if (err->message && err->capacity > 0) {
            const std::size_t n = std::min(msg.size(), static_cast<std::size_t>(err->capacity - 1));
            std::memcpy(err->message, msg.data(), n);
            err->message[n] = '\0';
        }
    }
    return static_cast<int32_t>(code);
}

inline double paramOf(const HaniyaOpRequest* req, std::string_view name, double fallback = 0.0) noexcept {
    if (!req || !req->params) return fallback;
    for (uint32_t i = 0; i < req->param_count; ++i) {
        if (req->params[i].name && name == req->params[i].name) return req->params[i].default_value;
    }
    return fallback;
}

template<class T>
constexpr HaniyaDType dtypeOf() noexcept {
    if constexpr (std::is_same_v<T, float>) return HANIYA_DTYPE_F32;
    else if constexpr (std::is_same_v<T, double>) return HANIYA_DTYPE_F64;
    else if constexpr (std::is_same_v<T, int32_t>) return HANIYA_DTYPE_I32;
    else if constexpr (std::is_same_v<T, uint32_t>) return HANIYA_DTYPE_U32;
    else if constexpr (std::is_same_v<T, uint8_t>) return HANIYA_DTYPE_U8;
    else if constexpr (std::is_same_v<T, uint64_t>) return HANIYA_DTYPE_U64;
    else { static_assert(!sizeof(T), "unsupported HaniyaDType"); }
}

template<class T>
inline bool asMutSpan(const HaniyaValue& v, std::span<T>& out) noexcept {
    if (v.kind != HANIYA_ARG_MUT_BUFFER || v.as.mut_buf.dtype != static_cast<uint32_t>(dtypeOf<T>())) return false;
    out = std::span<T>(static_cast<T*>(v.as.mut_buf.data), v.as.mut_buf.count);
    return true;
}

template<class T>
inline bool asSpan(const HaniyaValue& v, std::span<const T>& out) noexcept {
    if (v.kind == HANIYA_ARG_BUFFER && v.as.buf.dtype == static_cast<uint32_t>(dtypeOf<T>())) {
        out = std::span<const T>(static_cast<const T*>(v.as.buf.data), v.as.buf.count);
        return true;
    }
    if (v.kind == HANIYA_ARG_MUT_BUFFER && v.as.mut_buf.dtype == static_cast<uint32_t>(dtypeOf<T>())) {
        out = std::span<const T>(static_cast<const T*>(v.as.mut_buf.data), v.as.mut_buf.count);
        return true;
    }
    return false;
}

inline HaniyaValue makeF64(double v) noexcept {
    HaniyaValue out{};
    out.kind = HANIYA_ARG_F64;
    out.as.f64 = v;
    return out;
}

inline HaniyaValue makeBool(bool v) noexcept {
    HaniyaValue out{};
    out.kind = HANIYA_ARG_BOOL;
    out.as.b = v ? 1u : 0u;
    return out;
}

inline HaniyaValue makeU64(uint64_t v) noexcept {
    HaniyaValue out{};
    out.kind = HANIYA_ARG_U64;
    out.as.u64 = v;
    return out;
}

class Host {
public:
    explicit Host(const HaniyaHostApi* api) noexcept : api_(api) {}

    bool valid() const noexcept {
        return api_ && api_->abi_version == HANIYA_EXT_ABI_VERSION && api_->struct_size >= sizeof(HaniyaHostApi);
    }

    int32_t registerFunction(const char* name, const char* dtsSig, HaniyaTsNativeFn fn,
                             void* user = nullptr, HaniyaExtError* err = nullptr) const noexcept {
        HaniyaTsFnDesc d{sizeof(HaniyaTsFnDesc), name, dtsSig, fn, user};
        return api_->register_ts_function(api_->host_ctx, &d, err);
    }

    int32_t registerOperator(const char* name, uint32_t version, std::span<const HaniyaOpParamDesc> defaults,
                             HaniyaOperatorEvalMeshFn fn, void* user = nullptr, HaniyaExtError* err = nullptr) const noexcept {
        HaniyaOperatorDesc d{sizeof(HaniyaOperatorDesc), name, version,
                             defaults.empty() ? nullptr : defaults.data(),
                             static_cast<uint32_t>(defaults.size()), fn, user};
        return api_->register_operator(api_->host_ctx, &d, err);
    }

    int32_t registerSystem(const char* name, HaniyaPhase phase,
                           std::span<const char* const> reads, std::span<const char* const> writes,
                           HaniyaSystemRunFn fn, void* user = nullptr,
                           std::span<const char* const> after = {}, std::span<const char* const> before = {},
                           HaniyaExtError* err = nullptr) const noexcept {
        HaniyaSystemDesc d{
            sizeof(HaniyaSystemDesc), name, static_cast<uint32_t>(phase),
            reads.empty() ? nullptr : reads.data(), static_cast<uint32_t>(reads.size()),
            writes.empty() ? nullptr : writes.data(), static_cast<uint32_t>(writes.size()),
            after.empty() ? nullptr : after.data(), static_cast<uint32_t>(after.size()),
            before.empty() ? nullptr : before.data(), static_cast<uint32_t>(before.size()),
            fn, user};
        return api_->register_system(api_->host_ctx, &d, err);
    }

    void log(int32_t level, const char* msg) const noexcept {
        if (api_ && api_->log) api_->log(api_->host_ctx, level, msg);
    }

private:
    const HaniyaHostApi* api_{};
};

}  // namespace haniya::ext
