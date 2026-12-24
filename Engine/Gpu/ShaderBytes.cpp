#include "ShaderBytes.hpp"
#include <cstring>

namespace haniya::gpu::detail {
namespace {
struct Writer {
    std::string out;
    void number(std::size_t n) {
        const auto small = std::uint32_t(n);
        out.append(reinterpret_cast<const char*>(&small), sizeof small);
    }
    void text(std::string_view t) { number(t.size()), out += t; }
};
struct Reader {
    std::string_view in;
    std::uint32_t number() {
        std::uint32_t n;
        std::memcpy(&n, in.data(), sizeof n);
        in.remove_prefix(sizeof n);
        return n;
    }
    std::string text() {
        const auto size = number();
        std::string out(in.substr(0, size));
        in.remove_prefix(size);
        return out;
    }
};
}

std::string encode(const CompiledShader& shader) {
    Writer w;
    w.number(shader.entries.size());
    for (const auto& e : shader.entries) {
        w.text(e.name), w.number(std::size_t(e.stage)), w.number(e.discards);
        w.text({reinterpret_cast<const char*>(e.spirv.data()), e.spirv.size() * 4});
    }
    w.number(shader.warnings.size());
    for (const auto& d : shader.warnings) w.text(d.file), w.number(d.line), w.number(d.column), w.text(d.code), w.text(d.message);
    w.number(shader.files.size());
    for (const auto& [name, text] : shader.files) w.text(name);
    return std::move(w.out);
}

CompiledShader decode(std::string_view bytes) {
    Reader r{bytes};
    CompiledShader out;
    out.entries.resize(r.number());
    for (auto& e : out.entries) {
        e.name = r.text(), e.stage = Stage(r.number()), e.discards = r.number() != 0;
        const auto code = r.text();
        e.spirv.resize(code.size() / 4);
        std::memcpy(e.spirv.data(), code.data(), code.size());
    }
    out.warnings.resize(r.number());
    for (auto& d : out.warnings) d.file = r.text(), d.line = r.number(), d.column = r.number(), d.code = r.text(), d.message = r.text();
    for (auto left = r.number(); left; --left) out.files[r.text()];
    return out;
}
}
