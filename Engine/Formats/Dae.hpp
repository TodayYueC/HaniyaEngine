#pragma once
#include "ModelParts.hpp"
#include <pugixml.hpp>
#include <functional>
#include <memory>

namespace haniya::formats::dae {
using Node = pugi::xml_node;

// The XML of a file. Everything that is wrong with it is reported with its line.
class File {
public:
    explicit File(std::string_view bytes);
    Node root() const { return document_.document_element(); }
    std::string at(Node) const;  // "line 12"
    // What "#id" names. Other files are not followed.
    Node find(std::string_view url, Node from) const;
    Node seek(std::string_view url) const;  // Nothing when there is no such thing.
    Node need(Node parent, const char* child) const;
    std::vector<float> numbers(Node) const;
    std::vector<float> numbers(Node, std::size_t count) const;
    std::vector<std::uint32_t> indices(Node) const;
    std::vector<std::string> names(Node) const;  // Words between spaces.

private:
    std::string own_;  // UTF-16 turned into UTF-8.
    std::string_view bytes_;
    pugi::xml_document document_;
    std::map<std::string, Node, std::less<>> ids_;
};

// "library_effects/effect" and so on, wherever the file has them.
template<class Each> void eachIn(Node root, const char* library, const char* element, Each&& each) {
    for (const auto l : root.children(library))
        for (const auto e : l.children(element)) each(e);
}

std::string nameOf(Node);
std::string imageFile(Node image);  // The path an <image> gives, or empty.

class Looks {
public:
    Looks(const File&, const Source&, const Settings&, std::vector<Loss>&, ModelAsset&);
    // The look of <material>. `sets` says which set of a mesh each name of texture coordinates in the material means.
    const Materials::Draft* of(Node material, const std::map<std::string, std::string>& sets);
    Materials worn;

private:
    struct Property {
        std::optional<render::Color> color;
        std::optional<float> number;
        std::optional<Map> map;
        std::string set;  // The name of the texture coordinates that the picture reads.
    };
    Property property(Node effect, Node parent, const char* name, const std::string& where);
    void surface(Node effect, Materials::Draft&, const std::string& where);
    void picture(Node effect, Node texture, Property&, const std::string& where);

    const File& file_;
    const Source& source_;
    std::vector<Loss>& losses_;
    Surface maps_;
    std::map<std::string, std::unique_ptr<Materials::Draft>> drafts_;
    std::size_t made_ = 0;
};

// What a node shows: a <geometry> with the materials bound to its symbols.
struct Shown {
    Node geometry;
    std::map<std::string, Node> materials;                       // By symbol.
    std::map<std::string, std::map<std::string, std::string>> sets;  // By symbol: names of texture coordinates to set numbers.
    Node skin;                                                   // Whose joints were all found, or none.
    Node morph;
};
// Values that a <source> gives, `stride` numbers for every index.
struct Stream {
    std::vector<float> values;
    std::size_t stride = 1, first = 0, count = 0;
    std::vector<std::size_t> parts;  // Which numbers of an element count, those with a named parameter.
    float at(std::size_t index, std::size_t part) const { return part < parts.size() ? values[first + index * stride + parts[part]] : 0; }
};
Stream readStream(const File&, Node source);
Node inputOf(const File&, Node parent, std::string_view semantic);  // The <source> of an <input>, or nothing.

// Weights and shapes of vertices, which are those `from` of the file. Joints are those of the skin and shapes those of the
// morph until readRig.
void addBends(const File&, const Shown&, const std::vector<std::uint32_t>& from, float meters, const std::string& key, render::MeshData&, std::vector<Loss>&);

// The joints of a skin for a node that shows it. Nothing if one is missing.
std::optional<std::vector<Node>> jointsOf(const File&, Node instance, Node skin);
using Values = std::map<Node, std::vector<float>>;  // The numbers of elements such as <rotate> at some moment.
struct Places {
    struct One {
        std::int32_t node;
        base::Affine before;  // Between its parent and what its own elements say.
    };
    std::map<Node, std::vector<One>> nodes;  // Of the file, in the model.
    struct Bent {
        Node skin, morph;
        std::vector<Node> joints;
        std::vector<std::uint32_t> parts;
    };
    std::vector<Bent> meshes;
    std::function<base::Affine(Node, const Values&)> transform;
};
void readRig(ModelAsset&, const File&, const Places&, float meters, const Settings&, std::vector<Loss>&);
std::vector<std::uint32_t> addMesh(ModelAsset&, const File&, const Shown&, const std::string& key, float meters, Looks&, const Settings&, double& used, std::vector<Loss>&);
}
