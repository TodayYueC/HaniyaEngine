// Events of extensions: the same channels that TypeScript uses, with values in the types of the C ABI.
#include "Staging.hpp"
#include <haniya/script/Events.hpp>
#include <cmath>

namespace haniya::extensions {
namespace {

using script::FieldKind;
using script::FieldValue;

static_assert(int(HANIYA_FIELD_F32) == int(FieldKind::F32) && int(HANIYA_FIELD_VEC2) == int(FieldKind::Vec2) &&
              int(HANIYA_FIELD_ENTITY) == int(FieldKind::Entity) && int(HANIYA_FIELD_STRING) == int(FieldKind::String));

FieldValue zero(FieldKind kind) {
    switch (kind) {
    case FieldKind::F32: return 0.0f;
    case FieldKind::F64: return 0.0;
    case FieldKind::I32: return std::int32_t(0);
    case FieldKind::Bool: return false;
    case FieldKind::Vec2: return std::array<float, 2>{};
    case FieldKind::Vec3: return std::array<float, 3>{};
    case FieldKind::Vec4: return std::array<float, 4>{};
    case FieldKind::Entity: return std::uint64_t(0);
    case FieldKind::String: return std::string();
    }
    return 0.0f;
}

HaniyaValue toC(const FieldValue& value) {
    HaniyaValue out{};
    std::visit([&](const auto& v) {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, bool>) { out.kind = HANIYA_ARG_BOOL; out.as.b = v; }
        else if constexpr (std::is_arithmetic_v<T> && !std::is_same_v<T, std::uint64_t>) { out.kind = HANIYA_ARG_F64; out.as.f64 = double(v); }
        else if constexpr (std::is_same_v<T, std::uint64_t>) { out.kind = HANIYA_ARG_U64; out.as.u64 = v; }
        else if constexpr (std::is_same_v<T, std::string>) { out.kind = HANIYA_ARG_STRING; out.as.str = {v.c_str(), v.size()}; }
        else { out.kind = HANIYA_ARG_BUFFER; out.as.buf = {v.data(), v.size(), HANIYA_DTYPE_F32, 0}; }
    }, value);
    return out;
}

// Stores the value when it suits the type that `to` holds.
const char* fromC(const HaniyaValue& in, FieldValue& to) {
    const char* wrong = nullptr;
    std::visit([&](auto& v) {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, bool>) {
            if (in.kind == HANIYA_ARG_BOOL) v = in.as.b != 0;
            else wrong = "expected a HANIYA_ARG_BOOL";
        } else if constexpr (std::is_same_v<T, std::uint64_t>) {
            if (in.kind == HANIYA_ARG_U64) v = in.as.u64;
            else wrong = "expected an entity as HANIYA_ARG_U64";
        } else if constexpr (std::is_same_v<T, std::string>) {
            if (in.kind == HANIYA_ARG_STRING && (in.as.str.ptr || !in.as.str.len)) v.assign(in.as.str.ptr ? in.as.str.ptr : "", in.as.str.len);
            else wrong = "expected a HANIYA_ARG_STRING";
        } else if constexpr (std::is_same_v<T, std::int32_t>) {
            if (in.kind != HANIYA_ARG_F64 || in.as.f64 != std::floor(in.as.f64) || std::abs(in.as.f64 + 0.5) > 2147483647.5)
                wrong = "expected a 32-bit integer in HANIYA_ARG_F64";
            else v = static_cast<T>(in.as.f64);
        } else if constexpr (std::is_arithmetic_v<T>) {
            if (in.kind != HANIYA_ARG_F64 || !std::isfinite(in.as.f64)) wrong = "expected a finite HANIYA_ARG_F64";
            else v = static_cast<T>(in.as.f64);
        } else {
            const auto& b = in.as.buf;  // A writable view has the same layout.
            if ((in.kind != HANIYA_ARG_BUFFER && in.kind != HANIYA_ARG_MUT_BUFFER) || b.dtype != HANIYA_DTYPE_F32 || b.count != v.size() || !b.data) {
                wrong = "expected a HANIYA_ARG_BUFFER of as many F32 as the vector has";
                return;
            }
            const auto* from = static_cast<const float*>(b.data);
            for (std::size_t i = 0; i < v.size(); ++i) {
                if (!std::isfinite(from[i])) wrong = "expected finite numbers";
                v[i] = from[i];
            }
        }
    }, to);
    return wrong;
}

}  // namespace

int32_t registerEvent(void* host, const HaniyaEventDesc* desc, HaniyaExtError* err) {
    auto& self = *static_cast<Staging*>(host);
    if (!desc || desc->struct_size < sizeof(HaniyaEventDesc) || !plainName(desc->name) || (desc->field_count && !desc->fields))
        return refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid HaniyaEventDesc");
    script::ComponentDesc event{desc->name, self.path, {}};
    for (const auto& other : self.events)
        if (other.name == event.name) return refuse(err, HANIYA_EXT_CONFLICT, "duplicate event: " + event.name);
    for (uint32_t i = 0; i < desc->field_count; ++i) {
        const auto& f = desc->fields[i];
        if (!plainName(f.name) || f.type > HANIYA_FIELD_STRING)
            return refuse(err, HANIYA_EXT_INVALID_VALUE, event.name + ": invalid field " + (f.name ? f.name : "without a name"));
        for (const auto& other : event.fields)
            if (other.name == f.name) return refuse(err, HANIYA_EXT_CONFLICT, event.name + ": duplicate field " + f.name);
        event.fields.push_back({f.name, FieldKind(f.type), zero(FieldKind(f.type))});
    }
    self.events.push_back(std::move(event));
    return HANIYA_EXT_OK;
}

int32_t emitEvent(world::StepContext& step, const char* event, const HaniyaNamedValue* fields, uint32_t count, HaniyaExtError* err) {
    if (!event || (count && !fields)) return refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid emit arguments");
    auto found = script::openEvent(step, event, true);
    if (const auto* error = std::get_if<Error>(&found)) return refuse(err, codeOf(error->code), error->path + ": " + error->message);
    auto& channel = *std::get<script::EventRows*>(found);
    script::EventRow row;
    for (const auto& f : channel.fields()) row.push_back(f.fallback);
    for (uint32_t i = 0; i < count; ++i) {
        const std::string name = fields[i].name ? fields[i].name : "";
        std::size_t at = 0;
        while (at < row.size() && channel.fields()[at].name != name) ++at;
        if (at == row.size()) return refuse(err, HANIYA_EXT_MISSING, std::string(event) + " has no field '" + name + "'");
        if (const auto* wrong = fromC(fields[i].value, row[at]))
            return refuse(err, HANIYA_EXT_INVALID_VALUE, std::string(event) + "." + name + ": " + wrong);
    }
    channel.emitRow(std::move(row));
    return HANIYA_EXT_OK;
}

int32_t readEvents(world::StepContext& step, const char* event, HaniyaEventFn run, void* user, HaniyaExtError* err) {
    if (!event || !run) return refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid events arguments");
    auto found = script::openEvent(step, event, false);
    if (const auto* error = std::get_if<Error>(&found)) return refuse(err, codeOf(error->code), error->path + ": " + error->message);
    auto& channel = *std::get<script::EventRows*>(found);
    std::vector<HaniyaNamedValue> values(channel.fields().size());
    for (const auto& row : channel.readRows()) {
        for (std::size_t i = 0; i < row.size(); ++i) values[i] = {channel.fields()[i].name.c_str(), toC(row[i])};
        if (const auto code = run(user, values.data(), static_cast<uint32_t>(values.size()), err)) return code;
    }
    return HANIYA_EXT_OK;
}

}  // namespace haniya::extensions
