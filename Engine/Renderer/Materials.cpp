// Validates and loads compiled shader sets, whether baked or produced by the development compiler.
#include "Materials.hpp"
#include "DeviceObjects.hpp"
#include "ShaderLibrary.hpp"

#include <cstring>

namespace haniya::renderer {

Materials::Materials(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Materials::~Materials() = default;
Materials::Impl::Impl() = default;
Materials::Impl::~Impl() = default;

namespace {
// Check the actual OpEntryPoint as well as the label: swapped modules can have valid SPIR-V headers.
bool matchesEntry(const gpu::CompiledEntry& entry) {
    const auto& words = entry.spirv;
    if (words.size() < 5 || words[0] != 0x07230203u)
        return false;
    const unsigned model = entry.stage == gpu::Stage::Vertex ? 0 : entry.stage == gpu::Stage::Fragment ? 4 : 5;
    bool found = false;
    for (std::size_t i = 5; i < words.size();) {
        const auto count = words[i] >> 16;
        if (!count || count > words.size() - i)
            return false;
        if ((words[i] & 0xffff) == 15 && count >= 4 && words[i + 1] == model &&
            (count - 3) * sizeof(std::uint32_t) > entry.name.size() &&
            std::memcmp(&words[i + 3], entry.name.c_str(), entry.name.size() + 1) == 0)
            found = true;
        i += count;
    }
    return found;
}

Status validateModule(const std::string& path, const gpu::CompiledShader& shader, const std::vector<gpu::EntryPoint>& required) {
    for (const auto& point : required) {
        const auto* entry = shader.find(point.name);
        if (!entry)
            return Error{ErrorCode::InvalidValue, path + "." + point.name, "missing shader variant"};
        if (entry->stage != point.stage || !matchesEntry(*entry))
            return Error{ErrorCode::InvalidValue, path + "." + point.name, "invalid SPIR-V or mismatched entry point/stage"};
    }
    if (shader.entries.size() != required.size())
        return Error{ErrorCode::InvalidValue, path, "unexpected or duplicate shader variant"};
    return {};
}
}

Status Materials::Impl::validate() const {
    auto standard = entries.find("");
    if (standard == entries.end())
        return Error{ErrorCode::InvalidValue, "shader.standard", "missing standard material"};
    if (auto error = validateModule("shader.standard", standard->second.shader, detail::standardPoints))
        return error;
    for (const auto& [name, material] : entries)
        if (!name.empty())
            if (auto error = validateModule("shader." + name, material.shader, material.requiredPoints))
                return error;
    if (auto error = validateModule("shader.culling", cull, detail::cullPoints))
        return error;
    if (auto error = validateModule("shader.clusters", clusters, detail::clusterPoints))
        return error;
    if (auto error = validateModule("shader.ibl", ibl, detail::iblPoints))
        return error;
    if (auto e = validateModule("shader.atmosphere", atmosphere, detail::atmospherePoints)) return e;
    return validateModule("shader.smoothing", smoothing, detail::smoothingPoints);
}

Result<std::unique_ptr<Materials>> Materials::Impl::load(std::unique_ptr<Impl> impl) {
    if (auto error = impl->validate())
        return *error;
    return std::unique_ptr<Materials>(new Materials(std::move(impl)));
}

bool Materials::hasEffect(std::string_view name) const {
    return impl_->effects.contains(name);
}

bool Materials::has(std::string_view name) const {
    return !name.empty() && impl_->entries.contains(name);
}

Status Materials::inputsOf(const render::MaterialData& m, std::string_view name, const SharedUniforms& shared) const { return impl_->inputsOf(m, name, shared); }

Status Materials::Impl::inputsOf(const render::MaterialData& m, std::string_view name, const SharedUniforms& shared) const {
    const auto found = m.shader.empty() ? entries.end() : entries.find(m.shader);
    if (found == entries.end()) return {};  // Drawing shows what comes later.
    const auto error = [&](ErrorCode code, const char* what, const std::string& input, const std::string& message) {
        return Error{code, "material." + std::string(name) + "." + what + "." + input, message + " shader '" + m.shader + "'"};
    };
    for (const auto& u : found->second.uniforms) {
        const auto* value = uniformOf(m.uniforms, shared, u.name);
        if (!value) return error(ErrorCode::MissingInput, "uniforms", u.name, "missing required uniform '" + u.name + "' for");
        if (value->type != u.type) return error(ErrorCode::InvalidValue, "uniforms", u.name, "uniform '" + u.name + "' type does not match");
    }
    for (const auto& [texture, kind] : found->second.textures)
        if (const auto it = m.textures.find(texture); it == m.textures.end() || !it->second.texture)
            return error(ErrorCode::MissingInput, "textures", texture, "missing required texture '" + texture + "' for");
    for (const auto& buffer : found->second.buffers)
        if (const auto it = m.buffers.find(buffer); it == m.buffers.end() || !it->second)
            return error(ErrorCode::MissingInput, "buffers", buffer, "missing required buffer '" + buffer + "' for");
    return {};
}

std::size_t Materials::compilations() const {
    return impl_->compilations;
}

Status Materials::add(std::span<const std::uint8_t> library) {
    HANIYA_TRY(read, detail::decode(library));
    impl_->library = std::make_unique<const detail::ShaderLibrary>(std::move(read));
    for (const auto& [digest, item] : impl_->library->shaders) {
        if (auto error = validateModule("shader." + item.name, impl_->library->take(item).shader, item.entry.requiredPoints)) return error;
        if (item.ready) impl_->use(digest);
    }
    return {};
}

void Materials::Impl::use(const std::string& digest) {
    const auto& item = library->shaders.at(digest);
    auto entry = library->take(item);
    entry.digest = digest;
    entry.generation = ++generation;
    entries[item.name] = std::move(entry);
}

Status Materials::compile(const ShaderSource& source) {
    if (impl_->library) {
        const auto digest = shaderDigest(source);
        if (impl_->library->shaders.contains(digest)) {
            impl_->use(digest);
            return {};
        }
    }
    if (impl_->compile.source) return impl_->compile.source(source);
    return Error{ErrorCode::Unsupported, "shader." + source.name,
                 "the build of this game did not see this shader, and players have no compiler: declare it with defineShader at the top of a module, or set build.shaderCompiler in "
                 "project.haniya for shaders that are written while the game runs"};
}

bool Materials::Impl::knows(const Variant& names) const {
    std::array<std::uint64_t, 3> generations{};
    detail::ShaderLibrary::Digests digests;
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (names[i].empty()) continue;
        const auto it = entries.find(names[i]);
        if (it == entries.end()) return false;
        generations[i] = it->second.generation;
        digests[i] = it->second.digest;
    }
    const auto it = variants.find(names);
    return (it != variants.end() && it->second.first == generations) || (library && library->variants.contains(digests));
}

Result<const Materials::Impl::Entry*> Materials::Impl::variant(const Variant& names) {
    std::array<std::uint64_t, 3> generations{};
    detail::ShaderLibrary::Digests digests;
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (names[i].empty()) continue;
        const auto it = entries.find(names[i]);
        if (it == entries.end()) return Error{ErrorCode::MissingInput, "shader." + names[i], "shader not found"};
        generations[i] = it->second.generation;
        digests[i] = it->second.digest;
    }
    if (const auto it = variants.find(names); it != variants.end() && it->second.first == generations) return &it->second.second;
    auto made = [&]() -> Result<Entry> {
        if (library)
            if (const auto it = library->variants.find(digests); it != library->variants.end()) return library->take(it->second);
        if (compile.variant) return compile.variant(names);
        return Error{ErrorCode::Unsupported, "shader." + names[0], "not compiled together with " + (names[1].empty() ? names[2] : names[1]) + "; build the game again"};
    }();
    HANIYA_TRY(entry, std::move(made));
    entry.generation = ++generation;
    auto& slot = variants[names];
    slot = {generations, std::move(entry)};
    return &slot.second;
}

Result<const gpu::CompiledShader*> Materials::Impl::skyCube(const std::string& sky) {
    const auto it = entries.find(sky);
    if (it == entries.end()) return Error{ErrorCode::MissingInput, "shader." + sky, "sky shader not found"};
    auto& slot = skyCubeVariants[sky];
    if (slot.first == it->second.generation) return &slot.second;
    if (library)
        if (const auto known = library->skyCubes.find(it->second.digest); known != library->skyCubes.end()) {
            slot = {it->second.generation, library->take(known->second).shader};
            return &slot.second;
        }
    if (!compile.skyCube) return Error{ErrorCode::Unsupported, "shader." + sky, "not compiled as the light of a sky; build the game again"};
    HANIYA_TRY(shader, compile.skyCube(sky));
    slot = {it->second.generation, std::move(shader)};
    return &slot.second;
}
}  // namespace haniya::renderer
