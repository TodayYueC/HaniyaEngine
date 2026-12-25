#pragma once
// Content as an operator of an extension sees it: descriptions like those it hands over, pointing into what the graph holds.
#include "RigView.hpp"
#include <haniya/content/Content.hpp>
#include <deque>

namespace haniya::extensions {
class ContentView {
public:
    static HaniyaSoundDesc soundOf(const content::SoundAsset&);
    // Unpacks compressed images. Throws base::Error. The value must outlive this.
    explicit ContentView(const content::Value&);
    ContentView(const ContentView&) = delete;
    ContentView& operator=(const ContentView&) = delete;
    HaniyaContentView get();
    // Only what is needed to touch a mesh; `store` holds positions that the mesh has in another form.
    static HaniyaMeshDesc positions(const render::MeshData&, std::vector<float>& store);

private:
    void image(const content::ImageAsset&);
    void material(const content::MaterialAsset&);
    void mesh(const content::MeshAsset&);
    void node(const content::NodeAsset&);
    const float* values(const render::MeshData&, const render::VertexAttribute&, std::size_t width);

    HaniyaContentKind kind_;
    std::vector<HaniyaImageDesc> images_;
    std::vector<HaniyaMaterialDesc> materials_;
    std::vector<HaniyaMeshDesc> meshes_;
    std::vector<HaniyaNodeDesc> nodes_;
    HaniyaSoundDesc sound_{};
    const content::FontAsset* font_ = nullptr;
    const content::DataAsset* data_ = nullptr;
    std::vector<const render::TextureData*> textures_;
    // What the descriptions point to and the content does not hold in that form.
    std::deque<content::ImageAsset> unpacked_;
    std::deque<std::vector<float>> floats_;
    std::deque<std::vector<HaniyaSubmesh>> parts_;
    std::deque<std::vector<HaniyaVertexValues>> named_;
    std::deque<BendView> bends_;
    std::optional<RigView> rig_;
};
}
