#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace haniya {

using Vec3 = std::array<float, 3>;
enum class Body { None, Static, Kinematic };
enum class Trigger { None, Collect, Finish, Hazard };

struct Cue {
    std::string path;
    float gain = 1;
    float pan = 0;
};
using AudioCues = std::array<Cue,4>; // Indexed by Trigger. None is unused.

struct Clip {
    unsigned first = 0, count = 1, ticks = 1;
};

struct SpriteSheet {
    unsigned columns = 1, rows = 1;
    Clip idle;
    std::optional<Clip> move;
    bool faceMotion = false;
};

// Transient render pose. The authoring document contains only the clip definitions.
struct Pose {
    unsigned frame = 0;
    bool moving = false;
    bool flipped = false;
};

struct Entity {
    std::string id;
    std::string kind;
    Vec3 position{};
    Vec3 size{};
    Vec3 velocity{};
    std::string color;
    Body body = Body::None;
    std::string parent{};
    Trigger trigger = Trigger::None;
    std::string texture{};
    std::string model{};
    std::shared_ptr<const SpriteSheet> animation{};
    Pose pose{};
    Vec3 rotation{}; // Local Euler angles in degrees, applied X then Y then Z.

    bool flat() const noexcept { return kind == "rect" || kind == "disc"; }
};

struct CameraRig {
    Vec3 position{9,10,13};
    Vec3 target{};
    float fov = 42;
    float span = 14;
    bool orthographic = false;
    std::string follow{};
};

struct Scene {
    std::uint64_t revision{};
    std::vector<Entity> entities;
    CameraRig camera{};
    std::string script{};
    std::shared_ptr<const std::string> scriptSource{};
    AudioCues audio{};
};

nlohmann::json cameraJson(const CameraRig& camera);
Scene parseScene(const nlohmann::json& document);
nlohmann::json serialize(const Scene& scene);
// Applies all operations in order, advancing the revision once on success.
Scene apply(const Scene& scene, const nlohmann::json& patch);
Scene load(const std::filesystem::path& path);
// Create only, or replace an existing matching revision with a newer one.
// Writers coordinate through a persistent sibling .lock file.
void save(const std::filesystem::path& path, const Scene& scene,
          std::optional<std::uint64_t> expected = std::nullopt,
          std::string_view expectedContent = {});

} // namespace haniya
