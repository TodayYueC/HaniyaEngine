#pragma once
#include "Scene.hpp"
#include <memory>

namespace haniya {
struct Input;
class Script {
public:
    explicit Script(const Scene& world);
    ~Script();
    Script(Script&&) noexcept;
    Script& operator=(Script&&) noexcept;
    void step(Scene& world, std::uint64_t tick, Input& input, std::size_t collected);
    nlohmann::json metrics() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};

// Resolve relative to the owning scene. Compile only; never execute during packaging.
void loadScript(Scene& scene, const std::filesystem::path& sceneFile);
}
