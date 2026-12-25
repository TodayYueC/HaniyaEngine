#pragma once
// Arguments of functions that scripts call; src/ is the only caller, so what is wrong here is a mistake of the package.
#include "Physics2D.hpp"

namespace physics2d {
struct Args {
    const HaniyaValue* all;
    uint32_t count;
    const HaniyaValue& at(uint32_t i) const {
        if (i >= count) wrong("an argument is missing");
        return all[i];
    }
    double number(uint32_t i) const {
        if (at(i).kind == HANIYA_ARG_BOOL) return at(i).as.b;
        if (at(i).kind != HANIYA_ARG_F64) wrong("expected a number");
        return at(i).as.f64;
    }
    std::string_view text(uint32_t i) const {
        if (at(i).kind != HANIYA_ARG_STRING) wrong("expected text");
        return {at(i).as.str.ptr, at(i).as.str.len};
    }
    Entity entity(uint32_t i) const { return at(i).kind == HANIYA_ARG_U64 ? at(i).as.u64 : 0; }
    template<class T> std::span<const T> span(uint32_t i) const {
        std::span<const T> out;
        if (!haniya::ext::asSpan(at(i), out)) wrong("expected a TypedArray of another type");
        return out;
    }
};
}
