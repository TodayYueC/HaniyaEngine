// Validates and loads compiled shader sets, whether baked or produced by the development compiler.
#include "Materials.hpp"

#include <cstring>

namespace haniya::renderer {

Materials::Materials(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Materials::~Materials() = default;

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

std::size_t Materials::compilations() const {
    return impl_->compilations;
}
}  // namespace haniya::renderer
