#pragma once
#include "ModelParts.hpp"
#include <pugixml.hpp>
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
    std::optional<base::Affine> bind;                            // Of a skin.
};
std::vector<std::uint32_t> addMesh(ModelAsset&, const File&, const Shown&, const std::string& key, float meters, Looks&, const Settings&, double& used, std::vector<Loss>&);
}
