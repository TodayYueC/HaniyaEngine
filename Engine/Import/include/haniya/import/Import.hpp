#pragma once
// The importer table: every supported source format, how its files refer to others and how it is
// decoded into normalized content. Content decides the format; the file name only settles ties.
#include <haniya/assets/Importer.hpp>
#include <haniya/assets/Sources.hpp>
#include <haniya/content/Graph.hpp>
#include <functional>

namespace haniya::importers {
using content::Loss;
using content::Value;
template<class T> using Result = base::Result<T>;

struct Settings {
    float scale = 1;                 // Models.
    std::string origin = "source";
    content::Usage usage = content::Usage::Color;  // Images.
    std::uint32_t face = 0;          // Which font of a collection.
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

// Every format the engine reads. Extensions add theirs with Importers::add.
assets::Importers standard();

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

// Adds asset.texture, asset.model, asset.sound and asset.font, which read any format in the table.
[[nodiscard]] content::Status addOperators(content::Registry&, std::shared_ptr<const assets::Importers> table);

// At most two channels, for playback: others are folded into left and right.
std::vector<float> stereo(const content::SoundAsset&);
}
