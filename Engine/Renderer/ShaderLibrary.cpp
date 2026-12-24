#include "ShaderLibrary.hpp"
#include "DeviceObjects.hpp"
#include <haniya/base/Sha256.hpp>
#include <haniya/render/Names.hpp>
#include <algorithm>
#include <cstring>

namespace haniya::renderer {
namespace detail {
namespace {
using Entry = Materials::Impl::Entry;
constexpr std::string_view magic = "HNYS";
constexpr std::uint32_t version = 2;

std::span<const std::uint8_t> bytesOf(const std::vector<std::uint32_t>& words) {
    return {reinterpret_cast<const std::uint8_t*>(words.data()), words.size() * 4};
}

class Writer {
public:
    std::vector<std::uint8_t> out;
    void operator()(std::uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(std::uint8_t(v >> (8 * i))); }
    void operator()(bool v) { (*this)(std::uint32_t(v)); }
    template<class E> requires std::is_enum_v<E> void operator()(E v) { (*this)(std::uint32_t(v)); }
    void operator()(std::string_view s) {
        (*this)(std::uint32_t(s.size()));
        out.insert(out.end(), s.begin(), s.end());
    }
    template<class T, class Each> void list(const std::vector<T>& all, Each&& each) {
        (*this)(std::uint32_t(all.size()));
        for (const auto& one : all) each(one);
    }
};

// Reads what Writer wrote. After the first thing that cannot be there everything is empty and `bad` is set.
class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> bytes) : rest_(bytes) {}
    bool bad = false;
    bool done() const { return !bad && rest_.empty(); }
    std::uint32_t number() {
        const auto from = take(4);
        std::uint32_t v = 0;
        for (std::size_t i = 0; i < from.size(); ++i) v |= std::uint32_t(from[i]) << (8 * i);
        return v;
    }
    bool flag() { return choice<std::uint32_t>(2) != 0; }
    template<class E> E choice(std::uint32_t count) {
        const auto v = number();
        if (v >= count) bad = true;
        return E(bad ? 0 : v);
    }
    std::string text() {
        const auto from = take(number());
        return {from.begin(), from.end()};
    }
    template<class Each> void list(Each&& each) {
        const auto count = number();
        if (count > rest_.size()) bad = true;  // Every item has bytes.
        for (std::uint32_t i = 0; i < count && !bad; ++i) each();
    }
    std::vector<std::uint32_t> words() {
        const auto from = take(std::size_t(number()) * 4);
        std::vector<std::uint32_t> out(from.size() / 4);
        std::memcpy(out.data(), from.data(), from.size());  // Little endian, as everything the engine runs on.
        return out;
    }

private:
    std::span<const std::uint8_t> take(std::size_t count) {
        if (bad || count > rest_.size()) {
            bad = true;
            return {};
        }
        const auto from = rest_.first(count);
        rest_ = rest_.subspan(count);
        return from;
    }
    std::span<const std::uint8_t> rest_;
};

constexpr std::uint32_t uniformTypes = std::uint32_t(render::UniformType::Mat4) + 1;

void write(Writer& w, const ShaderLibrary::Item& item) {
    const auto& e = item.entry;
    const auto textures = [&](const auto& all) { w.list(all, [&](const auto& t) { w(t.name), w(t.kind); }); };
    const auto names = [&](const std::vector<std::string>& all) { w.list(all, [&](const auto& name) { w(std::string_view(name)); }); };
    w(std::string_view(item.name)), w(item.ready);
    w(e.mode), w(e.hooks);
    for (const auto offset : {e.texturesOffset, e.buffersOffset, e.storageOffset, e.extraBytes, e.features}) w(offset);
    for (const bool flag : {e.readsColor, e.readsDepth, e.readsScene, e.levels}) w(flag);
    names(e.legacyParams);
    w.list(e.uniforms, [&](const auto& u) { w(std::string_view(u.name)), w(u.type), w(u.offset); });
    textures(e.textures), names(e.buffers), names(e.attributes), textures(e.storageTextures);
    w.list(e.outputs, [&](const auto& o) { w(std::string_view(o.name)), w(o.type); });
    w(std::string_view(e.sourceCode));
    w(std::uint32_t(e.shader.entries.size()));
    for (std::size_t i = 0; i < e.shader.entries.size(); ++i) {
        const auto& point = e.shader.entries[i];
        w(std::string_view(e.requiredPoints[i].name)), w(std::string_view(point.name)), w(point.stage), w(point.discards), w(item.modules[i]);
    }
}

ShaderLibrary::Item read(Reader& r, std::size_t modules) {
    ShaderLibrary::Item item;
    auto& e = item.entry;
    const auto kinds = std::uint32_t(render::names<render::TextureKind>().size());
    const auto textures = [&](std::vector<render::ShaderTexture>& into) {
        r.list([&] {
            auto name = r.text();
            into.emplace_back(std::move(name), r.choice<render::TextureKind>(kinds));
        });
    };
    const auto names = [&](std::vector<std::string>& into) { r.list([&] { into.push_back(r.text()); }); };
    item.name = r.text(), item.ready = r.flag();
    e.mode = r.choice<ShaderMode>(std::uint32_t(ShaderMode::Pass) + 1);
    e.hooks = ShaderHook(r.number());
    for (auto* offset : {&e.texturesOffset, &e.buffersOffset, &e.storageOffset, &e.extraBytes, &e.features}) *offset = r.number();
    for (auto* flag : {&e.readsColor, &e.readsDepth, &e.readsScene, &e.levels}) *flag = r.flag();
    names(e.legacyParams);
    r.list([&] { auto name = r.text(); const auto type = r.choice<render::UniformType>(uniformTypes); e.uniforms.push_back({std::move(name), type, r.number()}); });
    textures(e.textures), names(e.buffers), names(e.attributes), textures(e.storageTextures);
    r.list([&] { auto name = r.text(); e.outputs.push_back({std::move(name), r.choice<render::UniformType>(uniformTypes)}); });
    e.sourceCode = r.text();
    e.requiredPoints.clear();
    r.list([&] {
        auto wanted = r.text(), name = r.text();
        const auto stage = r.choice<gpu::Stage>(3);
        const bool discards = r.flag();
        e.requiredPoints.push_back({std::move(wanted), stage});
        e.shader.entries.push_back({std::move(name), stage, {}, discards});
        item.modules.push_back(r.choice<std::uint32_t>(std::uint32_t(modules)));
    });
    return item;
}
}  // namespace

ShaderLibrary::Item ShaderLibrary::intern(std::string name, Entry entry) {
    Item item{std::move(name), std::move(entry), {}};
    for (auto& point : item.entry.shader.entries) {
        const auto [it, fresh] = known_.emplace(base::sha256(bytesOf(point.spirv)), std::uint32_t(modules.size()));
        if (fresh) modules.push_back(std::move(point.spirv));
        item.modules.push_back(it->second);
        point.spirv.clear();
    }
    item.entry.shader.warnings.clear(), item.entry.shader.files.clear();
    return item;
}
void ShaderLibrary::put(std::map<std::string, Item>& into, const std::string& digest, std::string name, Entry entry) {
    into.insert_or_assign(digest, intern(std::move(name), std::move(entry)));
}
void ShaderLibrary::put(const Digests& digests, std::string name, Entry entry) { variants.insert_or_assign(digests, intern(std::move(name), std::move(entry))); }

Entry ShaderLibrary::take(const Item& item) const {
    auto entry = item.entry;
    for (std::size_t i = 0; i < item.modules.size(); ++i) entry.shader.entries[i].spirv = modules[item.modules[i]];
    return entry;
}

std::vector<std::uint8_t> encode(const ShaderLibrary& library) {
    Writer w;
    w.out.insert(w.out.end(), magic.begin(), magic.end());
    w(version);
    w.list(library.modules, [&](const auto& words) {
        w(std::uint32_t(words.size()));
        const auto bytes = bytesOf(words);
        w.out.insert(w.out.end(), bytes.begin(), bytes.end());
    });
    const auto all = [&](const std::map<std::string, ShaderLibrary::Item>& items) {
        w(std::uint32_t(items.size()));
        for (const auto& [digest, item] : items) w(std::string_view(digest)), write(w, item);
    };
    all(library.shaders);
    w(std::uint32_t(library.variants.size()));
    for (const auto& [digests, item] : library.variants) {
        for (const auto& digest : digests) w(std::string_view(digest));
        write(w, item);
    }
    all(library.skyCubes);
    return std::move(w.out);
}

Result<ShaderLibrary> decode(std::span<const std::uint8_t> bytes) {
    const Error corrupt{ErrorCode::Corrupt, "shaders", "not a shader library of this engine; build the project again"};
    if (bytes.size() < magic.size() || !std::equal(magic.begin(), magic.end(), bytes.begin())) return corrupt;
    Reader r(bytes.subspan(magic.size()));
    if (r.number() != version) return corrupt;
    ShaderLibrary out;
    r.list([&] { out.modules.push_back(r.words()); });
    const auto all = [&](std::map<std::string, ShaderLibrary::Item>& items) {
        r.list([&] { auto digest = r.text(); items.emplace(std::move(digest), read(r, out.modules.size())); });
    };
    all(out.shaders);
    r.list([&] {
        ShaderLibrary::Digests digests;
        for (auto& digest : digests) digest = r.text();
        out.variants.emplace(std::move(digests), read(r, out.modules.size()));
    });
    all(out.skyCubes);
    if (!r.done()) return corrupt;
    return out;
}
}  // namespace detail

namespace {
// Without the names of things in the source, which nothing but tools for developers reads.
void strip(std::vector<std::uint32_t>& spirv) {
    std::size_t to = 5;
    for (std::size_t at = 5; at < spirv.size();) {
        const auto count = spirv[at] >> 16, op = spirv[at] & 0xffff;
        const bool named = op >= 2 && op <= 6;  // OpSourceContinued, OpSource, OpSourceExtension, OpName and OpMemberName.
        if (!named) std::copy_n(spirv.begin() + std::ptrdiff_t(at), count, spirv.begin() + std::ptrdiff_t(to)), to += count;
        at += count;
    }
    spirv.resize(to);
}
}

std::string shaderDigest(const ShaderSource& s) {
    base::Sha256 sha;
    const auto names = [&](const std::vector<std::string>& all) { sha.u64(all.size()); for (const auto& name : all) sha.text(name); };
    const auto textures = [&](const auto& all) { sha.u64(all.size()); for (const auto& t : all) sha.text(t.name).u64(std::uint64_t(t.kind)); };
    const auto typed = [&](const auto& all) { sha.u64(all.size()); for (const auto& t : all) sha.text(t.name).u64(std::uint64_t(t.type)); };
    sha.text(s.name).text(s.code).u64(std::uint64_t(s.mode)).u64(std::uint64_t(s.hooks)).u64(s.levels);
    names(s.params), typed(s.uniforms), textures(s.textures), names(s.buffers), names(s.attributes), textures(s.storageTextures), typed(s.outputs);
    return sha.hex();
}

std::vector<ShaderUse> usesOf(std::span<const ShaderSource> shaders) {
    const auto hooks = [](const ShaderSource& s, ShaderHook hook) { return s.mode == ShaderMode::Hooks && hasHook(s.hooks, hook); };
    std::vector<ShaderUse> out;
    std::vector<const ShaderSource*> materials{nullptr}, fogs{nullptr}, outputs{nullptr};
    for (const auto& s : shaders) {
        out.push_back({&s});
        if (hooks(s, ShaderHook::Sky)) out.push_back({&s, nullptr, nullptr, true});
        else if (hooks(s, ShaderHook::Output)) outputs.push_back(&s);
        else if (s.mode == ShaderMode::Hooks) materials.push_back(&s);
        if (hooks(s, ShaderHook::Fog)) fogs.push_back(&s);
    }
    for (const auto* material : materials)
        for (const auto* fog : fogs)
            for (const auto* output : outputs)
                // A material with a fog of its own keeps it.
                if ((fog || output) && !(fog && material && hooks(*material, ShaderHook::Fog))) out.push_back({material, fog, output});
    return out;
}

Result<std::vector<std::uint8_t>> joinLibraries(std::span<const std::span<const std::uint8_t>> parts, std::span<const ShaderSource> ready) {
    detail::ShaderLibrary all;
    const auto take = [&](const detail::ShaderLibrary& from, const detail::ShaderLibrary::Item& item) {
        auto entry = from.take(item);
        for (auto& point : entry.shader.entries) strip(point.spirv);
        return entry;
    };
    for (const auto& bytes : parts) {
        HANIYA_TRY(part, detail::decode(bytes));
        for (const auto& [digest, item] : part.shaders) all.put(all.shaders, digest, item.name, take(part, item));
        for (const auto& [digests, item] : part.variants) all.put(digests, item.name, take(part, item));
        for (const auto& [digest, item] : part.skyCubes) all.put(all.skyCubes, digest, item.name, take(part, item));
    }
    for (const auto& source : ready) all.shaders.at(shaderDigest(source)).ready = true;
    return detail::encode(all);
}
}  // namespace haniya::renderer
