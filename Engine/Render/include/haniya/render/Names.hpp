#pragma once
// The names enum values have in TypeScript, JSON and files. One table each, in Names.cpp.
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace haniya::render {
template<class E> using NameTable = std::span<const std::pair<std::string_view, E>>;
template<class E> NameTable<E> names() noexcept;

template<class E> std::optional<E> named(std::string_view name) noexcept {
    for (const auto& [known, value] : names<E>())
        if (known == name) return value;
    return {};
}
template<class E> std::string_view nameOf(E value) noexcept {
    for (const auto& [name, known] : names<E>())
        if (known == value) return name;
    return {};
}
// For error messages: "expected 'a', 'b' or 'c'".
template<class E> std::string expected() {
    std::string out = "expected ";
    const auto all = names<E>();
    for (std::size_t i = 0; i < all.size(); ++i)
        out += (i == 0 ? "'" : i + 1 == all.size() ? " or '" : ", '") + std::string(all[i].first) + "'";
    return out;
}
// The TypeScript type: "a" | "b" | "c".
template<class E> std::string nameUnion() {
    std::string out;
    for (const auto& [name, value] : names<E>()) out += (out.empty() ? "\"" : " | \"") + std::string(name) + "\"";
    return out;
}
}
