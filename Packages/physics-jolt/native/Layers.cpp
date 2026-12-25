#include "Physics.hpp"

namespace physics {
void Layers::set(std::vector<std::string> names, std::span<const std::uint32_t> ignored) {
    names_ = std::move(names);
    const auto n = names_.size();
    matrix_.assign(n * n, 1);
    for (std::size_t i = 0; i + 1 < ignored.size(); i += 2)
        matrix_[ignored[i] * n + ignored[i + 1]] = matrix_[ignored[i + 1] * n + ignored[i]] = 0;
    groups.clear();
    for (std::uint32_t i = 0; i < n; ++i) groups.push_back({i});
    regroup();
}

void Layers::regroup() {
    const auto n = groups.size();
    pairs_.assign(n * n, 0);
    for (std::size_t a = 0; a < n; ++a)
        for (std::size_t b = 0; b < n; ++b)
            for (const auto x : groups[a])
                for (const auto y : groups[b])
                    if (meet(x, y)) pairs_[a * n + b] = 1;
}

std::uint32_t Layers::index(std::string_view name) const {
    const auto found = std::find(names_.begin(), names_.end(), name);
    if (found != names_.end()) return std::uint32_t(found - names_.begin());
    std::string known;
    for (const auto& one : names_) known += (known.empty() ? "" : ", ") + one;
    wrong("there is no layer '" + std::string(name) + "'; there are " + known + "; physics.configure({ layers: [...] }) names them");
}

JPH::ObjectLayer Layers::of(std::vector<std::uint32_t> layers, bool moving, bool sensor) {
    std::sort(layers.begin(), layers.end());
    layers.erase(std::unique(layers.begin(), layers.end()), layers.end());
    auto group = std::uint32_t(std::find(groups.begin(), groups.end(), layers) - groups.begin());
    if (group == groups.size()) {
        groups.push_back(std::move(layers));
        regroup();
    }
    return JPH::ObjectLayer(group << 2 | (sensor ? 2 : 0) | (moving ? 1 : 0));
}

bool Layers::among(JPH::ObjectLayer layer, const std::vector<std::uint8_t>& wanted) const {
    if (wanted.empty()) return true;
    const auto& group = groups[layer >> 2];
    return std::any_of(group.begin(), group.end(), [&](auto one) { return wanted[one] != 0; });
}
}
