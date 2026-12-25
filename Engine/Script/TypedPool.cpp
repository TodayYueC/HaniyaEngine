#include "Internal.hpp"
#include <algorithm>
#include <atomic>
#include <stdexcept>

namespace haniya::script {
namespace {
std::uint64_t nextVersion() noexcept {
    static std::atomic<std::uint64_t> last{0};
    return ++last;
}
}

TypedPool::TypedPool(ComponentDesc desc) : PoolBase(desc.name), desc_(std::move(desc)) {
    cols_.reserve(desc_.fields.size());
    for (const auto& f : desc_.fields) {
        Column c;
        c.kind = f.kind;
        cols_.push_back(std::move(c));
    }
}

void TypedPool::hashSlot(std::uint32_t slot, base::Hasher& h) const {
    const std::size_t row = indexOf(slot);
    for (std::size_t i = 0; i < cols_.size(); ++i) {
        const auto& col = cols_[i];
        switch (col.kind) {
        case FieldKind::F32: h.f32(col.f32[row]); break;
        case FieldKind::F64: h.f64(col.f64[row]); break;
        case FieldKind::I32: h.i64(col.i32[row]); break;
        case FieldKind::Bool: h.boolean(col.u8[row] != 0); break;
        case FieldKind::Vec2: h.f32(col.f32[row * 2]).f32(col.f32[row * 2 + 1]); break;
        case FieldKind::Vec3: h.f32(col.f32[row * 3]).f32(col.f32[row * 3 + 1]).f32(col.f32[row * 3 + 2]); break;
        case FieldKind::Vec4:
            h.f32(col.f32[row * 4]).f32(col.f32[row * 4 + 1]).f32(col.f32[row * 4 + 2]).f32(col.f32[row * 4 + 3]);
            break;
        case FieldKind::Entity: h.u64(col.u64[row]); break;
        case FieldKind::String: h.text(col.str[row]); break;
        }
    }
}

void TypedPool::insertRow(EntityHandle handle, const std::vector<FieldValue>& values) {
    for (std::size_t i = 0; i < cols_.size(); ++i) {
        auto& col = cols_[i];
        const auto& v = values[i];
        switch (col.kind) {
        case FieldKind::F32: col.f32.push_back(std::get<float>(v)); break;
        case FieldKind::F64: col.f64.push_back(std::get<double>(v)); break;
        case FieldKind::I32: col.i32.push_back(std::get<std::int32_t>(v)); break;
        case FieldKind::Bool: col.u8.push_back(std::get<bool>(v) ? 1u : 0u); break;
        case FieldKind::Vec2: {
            const auto a = std::get<std::array<float, 2>>(v);
            col.f32.insert(col.f32.end(), a.begin(), a.end());
            break;
        }
        case FieldKind::Vec3: {
            const auto a = std::get<std::array<float, 3>>(v);
            col.f32.insert(col.f32.end(), a.begin(), a.end());
            break;
        }
        case FieldKind::Vec4: {
            const auto a = std::get<std::array<float, 4>>(v);
            col.f32.insert(col.f32.end(), a.begin(), a.end());
            break;
        }
        case FieldKind::Entity: col.u64.push_back(std::get<std::uint64_t>(v)); break;
        case FieldKind::String: col.str.push_back(std::get<std::string>(v)), col.version = nextVersion(); break;
        }
    }
    try {
        link(handle);
    } catch (...) {
        popData();
        throw;
    }
}

void TypedPool::insertDefault(EntityHandle handle) {
    std::vector<FieldValue> defs;
    defs.reserve(desc_.fields.size());
    for (const auto& f : desc_.fields) defs.push_back(f.fallback);
    insertRow(handle, defs);
}

std::vector<FieldValue> TypedPool::readRow(std::size_t row) const {
    std::vector<FieldValue> out;
    out.reserve(cols_.size());
    for (const auto& col : cols_) {
        switch (col.kind) {
        case FieldKind::F32: out.emplace_back(col.f32[row]); break;
        case FieldKind::F64: out.emplace_back(col.f64[row]); break;
        case FieldKind::I32: out.emplace_back(col.i32[row]); break;
        case FieldKind::Bool: out.emplace_back(col.u8[row] != 0); break;
        case FieldKind::Vec2: out.emplace_back(std::array<float, 2>{col.f32[row * 2], col.f32[row * 2 + 1]}); break;
        case FieldKind::Vec3:
            out.emplace_back(std::array<float, 3>{col.f32[row * 3], col.f32[row * 3 + 1], col.f32[row * 3 + 2]});
            break;
        case FieldKind::Vec4:
            out.emplace_back(std::array<float, 4>{col.f32[row * 4], col.f32[row * 4 + 1], col.f32[row * 4 + 2], col.f32[row * 4 + 3]});
            break;
        case FieldKind::Entity: out.emplace_back(col.u64[row]); break;
        case FieldKind::String: out.emplace_back(col.str[row]); break;
        }
    }
    return out;
}

void TypedPool::writeRow(std::size_t row, const std::vector<FieldValue>& values) {
    for (std::size_t i = 0; i < cols_.size(); ++i) writeField(row, i, values[i]);
}

void TypedPool::writeField(std::size_t row, std::size_t field, const FieldValue& v) {
    auto& col = cols_[field];
    switch (col.kind) {
    case FieldKind::F32: col.f32[row] = std::get<float>(v); break;
    case FieldKind::F64: col.f64[row] = std::get<double>(v); break;
    case FieldKind::I32: col.i32[row] = std::get<std::int32_t>(v); break;
    case FieldKind::Bool: col.u8[row] = std::get<bool>(v) ? 1u : 0u; break;
    case FieldKind::Vec2: {
        const auto a = std::get<std::array<float, 2>>(v);
        col.f32[row * 2] = a[0]; col.f32[row * 2 + 1] = a[1];
        break;
    }
    case FieldKind::Vec3: {
        const auto a = std::get<std::array<float, 3>>(v);
        col.f32[row * 3] = a[0]; col.f32[row * 3 + 1] = a[1]; col.f32[row * 3 + 2] = a[2];
        break;
    }
    case FieldKind::Vec4: {
        const auto a = std::get<std::array<float, 4>>(v);
        col.f32[row * 4] = a[0]; col.f32[row * 4 + 1] = a[1]; col.f32[row * 4 + 2] = a[2]; col.f32[row * 4 + 3] = a[3];
        break;
    }
    case FieldKind::Entity: col.u64[row] = std::get<std::uint64_t>(v); break;
    case FieldKind::String:
        if (const auto& text = std::get<std::string>(v); col.str[row] != text) col.str[row] = text, col.version = nextVersion();
        break;
    }
}

void TypedPool::moveData(std::size_t from, std::size_t to) {
    for (auto& col : cols_) {
        const auto n = kindComponents(col.kind);
        switch (col.kind) {
        case FieldKind::F32:
        case FieldKind::Vec2:
        case FieldKind::Vec3:
        case FieldKind::Vec4:
            std::copy_n(&col.f32[from * n], n, &col.f32[to * n]);
            break;
        case FieldKind::F64: col.f64[to] = col.f64[from]; break;
        case FieldKind::I32: col.i32[to] = col.i32[from]; break;
        case FieldKind::Bool: col.u8[to] = col.u8[from]; break;
        case FieldKind::Entity: col.u64[to] = col.u64[from]; break;
        case FieldKind::String: col.str[to] = std::move(col.str[from]), col.version = nextVersion(); break;
        }
    }
}

void TypedPool::popData() {
    for (auto& col : cols_) {
        const auto n = kindComponents(col.kind);
        switch (col.kind) {
        case FieldKind::F32:
        case FieldKind::Vec2:
        case FieldKind::Vec3:
        case FieldKind::Vec4:
            col.f32.resize(col.f32.size() - n);
            break;
        case FieldKind::F64: col.f64.pop_back(); break;
        case FieldKind::I32: col.i32.pop_back(); break;
        case FieldKind::Bool: col.u8.pop_back(); break;
        case FieldKind::Entity: col.u64.pop_back(); break;
        case FieldKind::String: col.str.pop_back(), col.version = nextVersion(); break;
        }
    }
}

void TypedPool::migrateFrom(const TypedPool& old) {
    std::vector<std::optional<std::size_t>> map(desc_.fields.size());
    for (std::size_t i = 0; i < desc_.fields.size(); ++i) {
        for (std::size_t j = 0; j < old.desc_.fields.size(); ++j) {
            if (desc_.fields[i].name == old.desc_.fields[j].name && desc_.fields[i].kind == old.desc_.fields[j].kind) {
                map[i] = j;
                break;
            }
        }
    }
    const auto oldHandles = old.handles();
    for (std::size_t r = 0; r < oldHandles.size(); ++r) {
        const auto oldVals = old.readRow(r);
        std::vector<FieldValue> fresh;
        fresh.reserve(desc_.fields.size());
        for (std::size_t i = 0; i < desc_.fields.size(); ++i)
            fresh.push_back(map[i] ? oldVals[*map[i]] : desc_.fields[i].fallback);
        insertRow(oldHandles[r], fresh);
    }
}

std::vector<float>& TypedPool::f32Col(std::size_t f) { return cols_[f].f32; }
std::vector<double>& TypedPool::f64Col(std::size_t f) { return cols_[f].f64; }
std::vector<std::int32_t>& TypedPool::i32Col(std::size_t f) { return cols_[f].i32; }
std::vector<std::uint8_t>& TypedPool::boolCol(std::size_t f) { return cols_[f].u8; }
std::vector<std::uint64_t>& TypedPool::entityCol(std::size_t f) { return cols_[f].u64; }
std::vector<std::string>& TypedPool::strCol(std::size_t f) {
    cols_[f].version = nextVersion();
    return cols_[f].str;
}
const std::vector<float>& TypedPool::f32Col(std::size_t f) const { return cols_[f].f32; }
const std::vector<double>& TypedPool::f64Col(std::size_t f) const { return cols_[f].f64; }
const std::vector<std::int32_t>& TypedPool::i32Col(std::size_t f) const { return cols_[f].i32; }
const std::vector<std::uint8_t>& TypedPool::boolCol(std::size_t f) const { return cols_[f].u8; }
const std::vector<std::uint64_t>& TypedPool::entityCol(std::size_t f) const { return cols_[f].u64; }
const std::vector<std::string>& TypedPool::strCol(std::size_t f) const { return cols_[f].str; }

namespace {
struct AddTypedPayload final : world::detail::Payload {
    std::uint32_t type;
    std::vector<FieldValue> values;
    AddTypedPayload(std::uint32_t t, std::vector<FieldValue> v) : type(t), values(std::move(v)) {}
    Status apply(world::World& world, EntityHandle handle) override {
        auto* p = dynamic_cast<TypedPool*>(world.mutablePool(type));
        if (!p) return Error{ErrorCode::MissingComponent, "component", "typed component pool not registered"};
        if (auto e = world.check(handle)) return e;
        if (auto e = world.checkStructural("add")) return e;
        if (p->contains(handle.slot)) return Error{ErrorCode::DuplicateComponent, p->name(), "entity already has this component"};
        p->insertRow(handle, values);
        world.bumpStructureVersion();
        return {};
    }
};

struct RemoveTypedPayload final : world::detail::Payload {
    std::uint32_t type;
    explicit RemoveTypedPayload(std::uint32_t t) : type(t) {}
    Status apply(world::World& world, EntityHandle handle) override {
        auto* p = dynamic_cast<TypedPool*>(world.mutablePool(type));
        if (!p) return Error{ErrorCode::MissingComponent, "component", "typed component pool not registered"};
        if (auto e = world.check(handle)) return e;
        if (auto e = world.checkStructural("remove")) return e;
        if (!p->contains(handle.slot)) return Error{ErrorCode::MissingComponent, p->name(), "entity does not have this component"};
        p->erase(handle.slot);
        world.bumpStructureVersion();
        return {};
    }
};
}  // namespace

std::shared_ptr<world::detail::Payload> makeAddTypedPayload(std::uint32_t type, std::vector<FieldValue> values) {
    return std::make_shared<AddTypedPayload>(type, std::move(values));
}

std::shared_ptr<world::detail::Payload> makeRemoveTypedPayload(std::uint32_t type) {
    return std::make_shared<RemoveTypedPayload>(type);
}

}  // namespace haniya::script
