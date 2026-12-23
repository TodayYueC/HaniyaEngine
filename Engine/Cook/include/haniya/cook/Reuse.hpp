#pragma once
// For tools that run a project while it is being written.
#include <haniya/cook/Project.hpp>

namespace haniya::cook {
// Scripts loaded with this get static generators whose code, values and files are as before from the build
// cache instead of running them. `fonts` tells apart what the host measures text with, as in Hosting.
[[nodiscard]] Result<std::shared_ptr<script::LoadWatch>> reuseGenerators(const runtime::ProjectManifest&, std::string fonts);
}
