#pragma once
// The contents of a shader library; see haniya/renderer/Library.hpp.
#include "Materials.hpp"
#include <haniya/renderer/Library.hpp>

namespace haniya::renderer::detail {
struct ShaderLibrary {
    using Digests = std::array<std::string, 3>;  // Of a material, a fog and an output hook, either may be empty.
    struct Item {
        std::string name;
        Materials::Impl::Entry entry;  // Its modules are empty; they are in `modules`.
        std::vector<std::uint32_t> modules;
        bool ready = false;
    };
    std::vector<std::vector<std::uint32_t>> modules;  // SPIR-V, each once.
    std::map<std::string, Item> shaders;
    std::map<Digests, Item> variants;
    std::map<std::string, Item> skyCubes;

    void put(std::map<std::string, Item>& into, const std::string& digest, std::string name, Materials::Impl::Entry entry);
    void put(const Digests& digests, std::string name, Materials::Impl::Entry entry);
    Materials::Impl::Entry take(const Item& item) const;

private:
    Item intern(std::string name, Materials::Impl::Entry entry);
    std::map<std::string, std::uint32_t> known_;  // Modules by their digest.
};
std::vector<std::uint8_t> encode(const ShaderLibrary& library);
Result<ShaderLibrary> decode(std::span<const std::uint8_t> bytes);
}
