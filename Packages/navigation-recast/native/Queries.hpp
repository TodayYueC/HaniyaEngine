#pragma once
// Arguments of functions that scripts call; src/ is the only caller, so what is wrong here is a mistake of the package.
#include "Navigation.hpp"

namespace nav {
struct Args {
    const HaniyaValue* all;
    std::uint32_t count;
    const HaniyaValue& at(std::uint32_t i) const {
        if (i >= count) wrong("an argument is missing");
        return all[i];
    }
    double number(std::uint32_t i) const {
        if (at(i).kind == HANIYA_ARG_BOOL) return at(i).as.b;
        if (at(i).kind != HANIYA_ARG_F64) wrong("expected a number");
        return at(i).as.f64;
    }
    std::string text(std::uint32_t i) const {
        if (at(i).kind != HANIYA_ARG_STRING) wrong("expected text");
        return {at(i).as.str.ptr, at(i).as.str.len};
    }
    Entity entity(std::uint32_t i) const {
        if (at(i).kind != HANIYA_ARG_U64) wrong("expected an entity");
        return at(i).as.u64;
    }
    template<class T> std::span<const T> span(std::uint32_t i) const {
        std::span<const T> out;
        if (!haniya::ext::asSpan(at(i), out)) wrong("expected a TypedArray of another type");
        return out;
    }
    V3 place(std::uint32_t i, std::size_t from = 0) const {
        const auto v = span<float>(i);
        if (v.size() < from + 3) wrong("expected three numbers");
        return {v[from], v[from + 1], v[from + 2]};
    }
};
using Fn = void (*)(Navigation&, const Args&, HaniyaValue& out);
template<Fn fn> std::int32_t run(void* user, const HaniyaValue* args, std::uint32_t count, HaniyaValue* out, HaniyaExtError* err) {
    return haniya::ext::caught(err, [&] { fn(*static_cast<Navigation*>(user), {args, count}, *out); });
}
inline void give(Navigation& n, HaniyaValue& out) { out = haniya::ext::makeBuffer(std::span<const float>(n.answers.numbers)); }

std::int32_t registerQueries(const haniya::ext::Host& host, Navigation* n, HaniyaExtError* err);
std::int32_t registerBaking(const haniya::ext::Host& host, HaniyaExtError* err);
// The meshes in the data that gen.navmesh made.
std::shared_ptr<const BakedCells> unpack(std::string_view bytes, Settings& settings);
// Three heights and more: side x side of them, row after row, as triangles.
std::shared_ptr<Source> heights(std::span<const float> values, std::uint32_t side, float width, float depth);
}
