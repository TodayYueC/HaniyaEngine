#pragma once
// Skeletons and clips of models, and the clips that one model can play: its own, and those of others brought onto its skeleton.
#include "Maths.hpp"
#include <haniya/ext_table.hpp>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace anim {
using haniya::ext::wrong;

struct Joint {
    std::string name;
    int parent = -1;
    Place rest;
};
struct Track {
    enum Of : std::uint8_t { Position, Rotation, Scale, Morph };
    enum Between : std::uint8_t { Linear, Step, Cubic };
    Of of = Position;
    Between between = Linear;
    std::uint32_t index = 0;
    std::vector<float> times, values;
    std::size_t width() const noexcept { return of == Rotation ? 4 : of == Morph ? 1 : 3; }
    void at(float time, float* out) const noexcept;
};
struct Clip {
    std::string name;
    float seconds = 0;
    std::vector<Track> tracks;
};

// The places of all joints in their parents, and how much of each shape is there.
struct Pose {
    std::vector<Place> joints;
    std::vector<float> morphs;
};

struct Model {
    std::string key;
    std::uint64_t version = 0;
    Matrix base;
    std::vector<Joint> joints;
    std::vector<std::string> morphs;
    std::vector<Clip> clips;
    Pose rest;
    std::vector<Matrix> restJoints;  // In the model.

    Model(std::string key, std::uint64_t version, const HaniyaRig&);
    int joint(std::string_view name) const;  // -1 when there is none,
    int need(std::string_view name) const;   // or an error that says which there are.
    int morph(std::string_view name) const;
    // Where joints are in the model.
    void stand(const Pose&, std::vector<Matrix>& out, std::size_t from = 0) const;
    std::vector<Quat> turns(const Pose&) const;  // Of the joints in the model, whatever their scales are.
};
void sample(const Clip&, float time, const Pose& rest, Pose& out);

// Retarget.cpp. `names` says which joints of `to` do what others of `from` do where the names alone do not.
using Names = std::map<std::string, std::string, std::less<>>;
Clip retarget(const Clip&, const Model& from, const Model& to, const Names& names);

struct Library {
    std::shared_ptr<const Model> model;
    std::vector<std::shared_ptr<const Model>> sources;
    std::map<std::string, Clip, std::less<>> clips;
    const Clip& need(std::string_view name) const;
};

// Everything loaded, made anew when the content was.
class Libraries {
public:
    // Lists are separated by line ends: keys of models, and "their joint=joint of this model".
    std::shared_ptr<const Library> find(const HaniyaSystemCtx*, const std::string& model, const std::string& sources, const std::string& names);

private:
    std::shared_ptr<const Model> model(const HaniyaSystemCtx*, const std::string& key);
    std::map<std::string, std::shared_ptr<const Model>> models_;
    std::map<std::string, std::shared_ptr<const Library>> all_;
};
std::vector<std::string> lines(std::string_view text);
}
