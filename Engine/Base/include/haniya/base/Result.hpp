#pragma once
#include <string>
#include <string_view>
#include <variant>

namespace haniya::base {
enum class ErrorCode {
    InvalidId, OutOfRange, StaleHandle, Exhausted, ForeignHandle, MissingComponent,
    DuplicateComponent, Locked, Cycle, InvalidValue, Conflict, Undeclared, Script, Expired,
    MissingInput, OutsideRoot, CaseConflict, Unsupported, Corrupt, GpuUnavailable, GpuFeature, GpuFailure,
    ShaderCompile, Unknown
};

constexpr std::string_view codeName(ErrorCode code) noexcept {
    switch (code) {
    case ErrorCode::InvalidId: return "id.invalid";
    case ErrorCode::OutOfRange: return "range.invalid";
    case ErrorCode::StaleHandle: return "handle.stale";
    case ErrorCode::Exhausted: return "counter.exhausted";
    case ErrorCode::ForeignHandle: return "handle.foreign";
    case ErrorCode::MissingComponent: return "component.missing";
    case ErrorCode::DuplicateComponent: return "component.duplicate";
    case ErrorCode::Locked: return "world.locked";
    case ErrorCode::Cycle: return "graph.cycle";
    case ErrorCode::InvalidValue: return "value.invalid";
    case ErrorCode::Conflict: return "schedule.conflict";
    case ErrorCode::Undeclared: return "access.undeclared";
    case ErrorCode::Script: return "script.error";
    case ErrorCode::Expired: return "frame.expired";
    case ErrorCode::MissingInput: return "input.missing";
    case ErrorCode::OutsideRoot: return "path.outside";
    case ErrorCode::CaseConflict: return "path.case";
    case ErrorCode::Unsupported: return "format.unsupported";
    case ErrorCode::Corrupt: return "input.corrupt";
    case ErrorCode::GpuUnavailable: return "gpu.unavailable";
    case ErrorCode::GpuFeature: return "gpu.feature";
    case ErrorCode::GpuFailure: return "gpu.failure";
    case ErrorCode::ShaderCompile: return "shader.compile";
    default: return "unknown";
    }
}

struct Error {
    ErrorCode code;
    std::string path;
    std::string message;
};

// The boundary adapter chooses its wire format. No JSON library crosses this API.
template<class Sink>
void writeError(const Error& error, Sink&& put) {
    put("code", codeName(error.code));
    put("path", std::string_view(error.path));
    put("message", std::string_view(error.message));
}

template<class T> using Result = std::variant<T, Error>;
}
