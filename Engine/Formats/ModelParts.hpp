#pragma once
// What the readers of model files have in common.
#include "../Import/Surface.hpp"
#include "Module.hpp"

namespace haniya::formats {
// Names of the parts of a file: "<kind>/<name>", or "<kind>/#<index>"; later duplicates get "#<index>" at the end.
class Keys {
public:
    std::string add(std::string_view kind, std::string_view name, std::size_t index);

private:
    std::set<std::string, std::less<>> used_;
};

// Models name pictures by where they were on the computer that made them. These are the places near the model where
// such a file ends up, as references from the model: the name itself where it is one, and its last part beside the
// model and in the usual folders.
std::vector<std::string> placesOf(std::string_view name);
// The same from the project's folder, for the model at `from`.
std::vector<std::string> placesOf(std::string_view from, std::string_view name);

// Joins vertices that are alike in everything. `mesh` has no indices yet: every three vertices are a triangle, or
// every two a line. `from` says which vertex of the file every corner is; those of different ones stay apart.
void weld(render::MeshData& mesh, std::vector<std::uint32_t>* from = nullptr);

// Where a texture lies, from the matrix that takes coordinates counted from the bottom left to places in the picture:
// (x y) = (a c; b d) (u v) + (e f). `straight` is false for a shear, which the engine does not have.
render::TextureUv uvFrom(double a, double b, double c, double d, double e, double f, bool& straight);

std::string unitName(double meters);

// Materials name sets of texture coordinates, meshes order them, and the engine draws with two at a time.
class Materials {
public:
    explicit Materials(ModelAsset& model, std::vector<Loss>& losses) : model_(model), losses_(losses) {}
    struct Draft {
        MaterialAsset asset;                      // Without a key.
        std::map<std::string, std::string> sets;  // By role: the set its texture reads. Unknown names mean the first.
        std::size_t index = 0;                    // In the file, for its key.
    };
    // What a mesh with the sets `has` wears by slot, as indices into the materials of the model. `take` says which of
    // the sets become the first and the second of the engine; -1 is none.
    std::vector<std::uint32_t> wear(const std::vector<const Draft*>& slots, const std::vector<std::string>& has, const std::string& mesh, int (&take)[2]);

private:
    ModelAsset& model_;
    std::vector<Loss>& losses_;
    Keys keys_;
    std::map<std::pair<const Draft*, std::vector<int>>, std::uint32_t> made_;
};
}
