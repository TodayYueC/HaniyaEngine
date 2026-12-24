#pragma once
#include <haniya/render/Shading.hpp>
#include <map>
#include <optional>
#include <string>

namespace haniya::renderer::detail {
using render::ShaderSource;
// The first stage that reads an input nobody bound. `files` are those the shader includes, by name.
[[nodiscard]] std::optional<base::Error> findUnbound(const ShaderSource& source, const std::map<std::string, std::string, std::less<>>& files);
}
