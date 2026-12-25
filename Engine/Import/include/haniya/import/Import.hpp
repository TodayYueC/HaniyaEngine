#pragma once
// The importer table: every supported source format, how its files refer to others and how it is
// decoded into normalized content. Content decides the format; the file name only settles ties.
#include <haniya/assets/Importer.hpp>
#include <haniya/assets/Sources.hpp>
#include <haniya/content/Graph.hpp>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>

namespace haniya::importers {
using content::Loss;
using content::Value;
template<class T> using Result = base::Result<T>;

// What becomes of the frames of an animated image: the first alone, all as the layers of an array, or all beside
// each other in rows from the top left.
enum class Frames : std::uint32_t { First, Array, Sheet };

struct Settings {
    float scale = 1;                 // Models.
    std::string origin = "source";
    bool lights = false, cameras = false;  // Models: whether those of the file come along.
    float lightScale = 1;             // Models: times the intensity of their lights.
    bool skipMissing = false;        // Models: pictures that are not there are left out instead of being an error.
    content::Usage usage = content::Usage::Color;  // Images.
    Frames frames = Frames::First;
    float size = 0;                  // The longer side of a vector drawing in pixels; 0 is what it asks for.
    std::string layer;               // Which picture of a file that holds several; empty is its first.
    std::uint32_t face = 0;          // Which font of a collection.
    std::optional<std::uint32_t> track;  // Which of the sounds that play at the same time in an Ogg file; none is the first, and the others are losses.
    bool strict = false;             // Fail instead of leaving something out.
    content::ByteLimit limit{};      // For everything decoded from one file.
};

// One file and the way to the files it names. A view returned by `file` lasts as long as the source.
struct Source {
    std::string_view path, bytes;
    std::function<Result<std::string_view>(std::string_view path)> file;
    const assets::Importers* table{};  // For files inside this one, such as the images of a GLB.
};

// An importer that also decodes. An asset is decoded by the same table entry that lists its inputs.
class Decoder : public assets::Importer {
public:
    // Errors name the place inside the file; whatever is left out is added to `losses`.
    [[nodiscard]] virtual Result<Value> decode(const Source&, const Settings&, std::vector<Loss>& losses) const = 0;
};

// Every format the engine reads. Extensions add theirs with Importers::add. The less common ones are decoded by
// libraries in the folder "formats" beside the running program; a release has those its project asks for, and a
// file that needs another says so when it is read.
assets::Importers standard();
struct Module {
    std::string_view name;      // Of its library in "formats", and in "build.formats" of a project.
    std::vector<std::string_view> formats;
};
std::span<const Module> modules();
std::string moduleFile(std::string_view name);  // "formats/webp.dll", or .so.
std::filesystem::path programFolder();         // Where "formats" is.
std::vector<std::string> takeUsedModules();     // Those that decoded something since the last call.

// Decodes a file as `kind`. Errors and losses name "<path>#<place>".
[[nodiscard]] Result<Value> load(const assets::Importers&, const Source&, assets::Kind kind, const Settings&, std::vector<Loss>& losses);

// Root-relative files that `bytes` names directly. Empty for a file no importer accepts.
std::vector<std::string> references(const assets::Importers&, std::string_view path, std::string_view bytes);

// "Art/wall" is the one file of that name with an extension that some importer decodes. A name with an
// extension of its own is that file.
[[nodiscard]] Result<std::vector<std::uint8_t>> findFile(const assets::Importers&, const content::FileReader& read, std::string_view path);

// Decodes a file below a root. The source-relative path is also the output key. No device or current
// directory is required.
[[nodiscard]] content::Status importFile(assets::SourceRoot&, std::string_view path, const Settings&, content::Output&);
[[nodiscard]] Result<Value> loadFile(assets::SourceRoot&, std::string_view path, assets::Kind kind, const Settings& = {});

// A model as one .glb file. Every program reads what glTF 2.0 and its common extensions describe; what only
// the engine knows (shaders, components, vertex layouts and so on) is in "extras", from which asset.model
// makes the same model again. `losses` lists what other programs will not show.
[[nodiscard]] Result<std::vector<std::uint8_t>> writeGlb(const content::ModelAsset&, std::vector<Loss>& losses);

// Block compression, by the module "textures". `as` is a format such as "bc7", or "auto" for what suits the image,
// which may be to stay as it is. A compressed image without smaller levels gets them.
[[nodiscard]] Result<content::ImageAsset> compress(const content::ImageAsset&, std::string_view as, std::vector<Loss>& losses);
[[nodiscard]] Result<content::ImageAsset> uncompress(const content::ImageAsset&);

// Adds asset.texture, asset.model, asset.sound and asset.font, which read any format in the table, and asset.data.
[[nodiscard]] content::Status addOperators(content::Registry&, std::shared_ptr<const assets::Importers> table);

// At most two channels, for playback: others are folded into left and right.
std::vector<float> stereo(const content::SoundAsset&);
}
