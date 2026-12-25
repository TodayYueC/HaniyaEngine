// What scripts set up: meshes, kinds of ground and what they cost.
#include "Navigation.hpp"
#include <thread>

namespace nav {
void Navigation::configure(const Options& o) {
    options = o;
    const auto threads = o.threads ? o.threads : std::max(1u, std::thread::hardware_concurrency() / 2);
    if (workers.size() != threads) workers.resize(threads);
    crowd.threads(threads + 1);
    for (auto& m : meshes) m->threads(threads + 1);
}

void Navigation::declare(const std::string& name, const Settings& s, const std::string& bakedKey) {
    s.check(name);
    const auto same = [&](const std::string& n, const Settings& other, const std::string& key) { return n == name && key == bakedKey && (other == s || !key.empty()); };
    for (const auto& w : toLoad_) if (same(w.name, w.settings, w.key)) return;
    const auto old = std::find_if(meshes.begin(), meshes.end(), [&](const auto& m) { return m->name == name; });
    if (old != meshes.end() && same((*old)->name, (*old)->settings, (*old)->bakedKey)) return;
    std::erase_if(toLoad_, [&](const Waiting& w) { return w.name == name; });
    auto next = std::make_unique<Mesh>(name, ++eras_, s, nullptr);
    next->bakedKey = bakedKey;
    if (!bakedKey.empty()) toLoad_.push_back({name, bakedKey, s});
    next->threads(workers.size() + 1);
    everything(*next);
    if (old == meshes.end()) meshes.push_back(std::move(next));
    else crowd.leave(**old), *old = std::move(next);
}

std::uint8_t Navigation::area(const std::string& name) {
    if (name.empty()) return kPlain;
    const auto it = std::find(areas.begin(), areas.end(), name);
    if (it != areas.end()) return static_cast<std::uint8_t>(it - areas.begin() + 1);
    // Recast keeps them in 6 bits: blocked, plain, and these.
    if (areas.size() == kPlain - 1) wrong("navigation: \"" + name + "\" is the 63rd kind of ground, and a mesh can hold 62 that have names");
    areas.push_back(name);
    return static_cast<std::uint8_t>(areas.size());
}
std::string Navigation::areaName(std::uint8_t number) const { return number == kPlain || number == kBlocked || number > areas.size() ? "" : areas[number - std::size_t{1}]; }

void Navigation::filter(const std::string& name, const std::vector<std::string>& names, std::span<const float> costs) {
    Filter f;
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (!(costs[i] >= 0)) wrong("nav.filter(\"" + name + "\"): the cost of \"" + names[i] + "\" is not a number from 0 on");
        f.costs[area(names[i])] = costs[i];
    }
    auto& known = filters[name];
    if (known.costs == f.costs) return;
    known = f;
    for (auto& m : meshes) ++m->version;  // Ways that go where one may not walk any more are looked for again.
}
const Filter& Navigation::filterOf(std::string_view name) const {
    static const Filter plain;
    if (name.empty()) return plain;
    const auto it = filters.find(name);
    if (it == filters.end()) wrong("there is no filter \"" + std::string(name) + "\"; nav.filter makes it", HANIYA_EXT_MISSING);
    return it->second;
}

Mesh& Navigation::mesh(std::string_view name) {
    if (meshes.empty()) wrong("there is no navigation mesh yet; nav.mesh(\"people\", { radius: 0.4, height: 1.8 }) makes one", HANIYA_EXT_MISSING);
    if (name.empty()) return *meshes[0];
    for (auto& m : meshes) if (m->name == name) return *m;
    std::string all;
    for (const auto& m : meshes) all += (all.empty() ? "" : ", ") + m->name;
    wrong("there is no navigation mesh \"" + std::string(name) + "\"; there are: " + all, HANIYA_EXT_MISSING);
}

void Navigation::source(const std::string& name, std::shared_ptr<const Source> next) {
    const auto it = put.find(name);
    if (it != put.end() && next && it->second->hash == next->hash) return;
    if (it != put.end()) dirty(it->second->bounds), put.erase(it);
    if (next) dirty(next->bounds), put.emplace(name, std::move(next));
    world_ = nullptr;
}
}
