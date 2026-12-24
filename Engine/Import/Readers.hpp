#pragma once
#include <haniya/import/Import.hpp>

namespace haniya::importers {
using namespace content;
// Every reader throws base::Error with the place inside the file as its path.
ImageAsset readImage(std::string_view bytes, std::string_view format, const Settings&, std::vector<Loss>&);
SoundAsset readWave(std::string_view bytes, const Settings&);
SoundAsset readMp3(std::string_view bytes, const Settings&);
SoundAsset readFlac(std::string_view bytes, const Settings&);
SoundAsset readOgg(std::string_view bytes, const Settings&, std::vector<Loss>&);
FontAsset readFont(std::string_view bytes, const Settings&);
ModelAsset readGltf(const Source&, bool binary, const assets::Scan&, const Settings&, std::vector<Loss>&);
ModelAsset readObj(const Source&, const Settings&, std::vector<Loss>&);

void addModules(assets::Importers&);  // The formats of modules().

[[noreturn]] inline void fail(ErrorCode code, std::string where, std::string why) { throw Error{code, std::move(where), std::move(why)}; }
inline void require(bool ok, const std::string& where, const char* why, ErrorCode code = ErrorCode::Corrupt) {
    if (!ok) throw Error{code, where, why};
}
inline void afford(const Settings& s, std::string where, double bytes) {
    if (auto error = s.limit.check(std::move(where), bytes)) throw *error;
}
template<class T> T take(Result<T> result) {
    if (auto* error = std::get_if<Error>(&result)) throw *error;
    return std::get<T>(std::move(result));
}

// A lamp whose light falls off with the square of the distance, as in nature: `intensity` arrives one meter away, and
// range is 0 where the file gives none. The engine's lights end at their range, so this one is as bright a quarter of
// the way there and close to it elsewhere.
void setLamp(render::Light&, base::Vec3 color, float intensity, float range);

// An image a model refers to, by its place in the model file.
ImageAsset readEmbedded(const Source&, std::string_view path, std::string_view bytes, const std::string& where, const Settings&, std::vector<Loss>&);
}
