#pragma once
// For tools that run a project while it is being written.
#include <haniya/cook/Project.hpp>

namespace haniya::cook {
// Scripts loaded with this get static generators whose code, values and files are as before from the build
// cache instead of running them. `fonts` tells apart what the host measures text with, as in Hosting.
// `slow` is told, after each load, what took a while and runs every time because its result cannot be reused, and why.
using SlowContent = std::function<void(std::vector<std::string> lines)>;
[[nodiscard]] Result<std::shared_ptr<script::LoadWatch>> reuseGenerators(const runtime::ProjectManifest&, std::string fonts, SlowContent slow = {});
}
