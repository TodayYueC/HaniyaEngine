#pragma once
// Materials of formats that give one picture per property, as MTL, FBX and COLLADA do, put into the slots of the
// engine's metallic-roughness material. Pictures that several materials use are read once.
#include "ImageParts.hpp"
#include <map>
#include <set>

namespace haniya::importers {
struct Map {
    std::string file;                  // As the model names it.
    std::vector<std::string> places;   // Where to look for it, from the project's folder; the first that exists counts.
    std::string_view embedded{};       // Its bytes, when they are inside the model.
    std::string where;                 // The place in the model, for messages.
    render::TextureUv uv{};
    render::Wrap wrap = render::Wrap::Repeat, wrapV = render::Wrap::Repeat;
};
enum class Mask { Opacity, Transparency };  // What white means.

class Surface {
public:
    Surface(const Source&, const Settings&, std::vector<Loss>&, ModelAsset&);

    // Whether there is such a picture. False, and reported, only where the settings leave missing ones out: the material
    // is then as if it had none.
    bool has(const Map&);
    void bind(MaterialAsset&, const char* role, const Map&, Usage, const char* channels);
    // The colour with its opacity, which may come from a picture of its own or from the alpha of the same one. Sets how
    // the material blends when something in it can be seen through.
    void base(MaterialAsset&, const Map* color, const Map* mask, Mask);
    // Gray pictures, or one that holds roughness in green and metalness in blue.
    void roughness(MaterialAsset&, const Map* rough, const Map* metal, bool gloss);
    void normal(MaterialAsset&, const Map&, float strength);
    // Heights become a normal map, unless the picture turns out to be one already.
    void bump(MaterialAsset&, const Map&, float strength);
    void lost(const Map&, std::string what);

private:
    struct Found {
        std::string path;
        std::string_view bytes;
    };
    Found find(const Map&) const;
    ImageAsset read(const Map&, Usage);
    std::uint32_t keep(ImageAsset);
    void slot(MaterialAsset&, const char* role, std::uint32_t image, const char* channels, const render::TextureUv&);
    std::optional<std::uint32_t> once(const Map&, const std::string& as, const std::function<std::optional<ImageAsset>()>& make);
    void sameUv(const Map&, const Map&);

    const Source& source_;
    const Settings& settings_;
    std::vector<Loss>& losses_;
    ModelAsset& model_;
    std::map<std::string, std::optional<std::uint32_t>> images_;
    std::set<std::string> missing_;
    double used_ = 0;
};
}
