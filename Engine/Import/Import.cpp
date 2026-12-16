#include "Readers.hpp"

namespace haniya::importers {
Status importFile(assets::SourceRoot& source, std::string_view path, const Settings& settings, Output& out) {
    const std::string key(path);
    const auto ext = assets::extension(path);
    if (ext != ".png" && ext != ".wav" && ext != ".glb" && ext != ".gltf")
        return Error{ErrorCode::Unsupported, key, "expected PNG, WAV, GLB or glTF"};
    auto input = source.read(path);
    if (auto* error = std::get_if<Error>(&input)) return *error;
    const auto& bytes = std::get<std::string>(input);
    std::vector<Loss> losses;
    std::vector<std::string> dependencies{key};
    auto local = [&](Error error) {
        error.path = key + "#" + error.path;
        return error;
    };
    auto publish = [&](auto decoded, auto emit) -> Status {
        if (auto* error = std::get_if<Error>(&decoded)) return local(*error);
        if (settings.strict && !losses.empty())
            return local({ErrorCode::Unsupported, losses.front().where, losses.front().what});
        auto& asset = std::get<0>(decoded);
        if (auto error = validate(asset)) return local(*error);
        if (auto error = (out.*emit)(key, std::move(asset))) return error;
        for (auto& loss : losses) {
            loss.where = key + "#" + loss.where;
            out.loss(std::move(loss));
        }
        for (auto& dependency : dependencies) out.dependency(std::move(dependency));
        return {};
    };
    if (ext == ".png") return publish(png(bytes, settings.usage, losses), &Output::image);
    if (ext == ".wav") return publish(wav(bytes), &Output::sound);

    // C01 owns URI decoding and subresource names. Never ask cgltf to open a path.
    const auto registry = assets::Importers::standard();
    auto scanned = registry.find(path)->scan(bytes);
    if (auto* error = std::get_if<Error>(&scanned)) return local(*error);
    const auto& scan = std::get<assets::Scan>(scanned);
    return publish(gltf(source, path, bytes, scan, settings, losses, dependencies), &Output::model);
}
}
