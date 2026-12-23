#pragma once
// Named actions and the controls that drive them: the project's defaults and what the player changed.
#include <haniya/script/Input.hpp>
#include <map>

namespace haniya::runtime {
class ActionMap {
public:
    using Bindings = std::vector<script::ActionBinding>;
    using Map = std::map<std::string, Bindings>;
    ActionMap() = default;
    explicit ActionMap(Map defaults) : defaults_(std::move(defaults)) {}

    std::vector<std::string> names() const;
    base::Result<Bindings> bindings(std::string_view action) const;
    // Without bindings the project's own return.
    [[nodiscard]] std::optional<base::Error> rebind(const std::string& action, std::optional<Bindings> bindings);
    const Map& changed() const noexcept { return changed_; }
    // Takes over the player's bindings; returns those that no longer make sense and are left out.
    std::vector<base::Error> restore(Map changed);

    // Values of the actions that differ from the last call.
    std::vector<std::pair<std::string, float>> update(const script::InputState& input);

private:
    double read(const script::ActionBinding& binding, const script::InputState& input, double& moved) const;
    void followTouches(const script::InputState& input);

    Map defaults_, changed_;
    std::map<std::string, float, std::less<>> values_;
    struct Origin { float x{}, y{}; };
    std::map<std::uint64_t, Origin> touches_;  // Where each finger came down.
};

// { "jump": ["key:Space", { "input": "pad:south" }] }, as in project.haniya. `path` starts errors.
base::Result<ActionMap::Map> parseBindings(std::string_view json, const std::string& path);
std::string encodeBindings(const ActionMap::Map& map);
}
