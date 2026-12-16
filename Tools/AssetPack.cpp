#include "AssetManifest.hpp"
#include "Engine/AssetPath.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>

// Runs on the build host. Ship neither the packer nor the editor with the game.
//   assetpack scene.json destination [dependencies.json]
// Copies the scene's dependency closure (C01) and, when asked, writes the references for the
// package manifest with the scene renamed to its packaged name, scene.json.
int main(int argc, char** argv) try {
    namespace fs = std::filesystem;
    if (argc != 3 && argc != 4) throw std::invalid_argument("assetpack scene.json destination [dependencies.json]");
    SetTraceLogLevel(LOG_NONE);
    const fs::path sceneFile = fs::absolute(argv[1]);
    const auto assets = haniya::inspectAssets(haniya::load(sceneFile), sceneFile);
    const auto& dependencies = assets.at("dependencies");
    fs::create_directories(argv[2]);
    const auto root = fs::canonical(argv[2]);
    for (const auto& asset : dependencies.at("files")) {
        const auto relative = haniya::assetPath(asset.at("path").get<std::string>());
        const auto source = sceneFile.parent_path() / relative;
        const auto dest = root / relative;
        if (fs::weakly_canonical(dest) != dest || fs::is_symlink(dest))
            throw std::invalid_argument("unexpected link in destination: " + dest.string());
        fs::create_directories(dest.parent_path());
        fs::copy_file(source, dest, fs::copy_options::overwrite_existing);
    }
    std::printf("Packed %zu files\n", dependencies.at("files").size());
    if (argc == 4) {
        const auto name = sceneFile.filename().generic_u8string();
        auto references = dependencies.at("references");
        for (auto& reference : references)
            if (reference.at("from") == std::string(name.begin(), name.end())) reference["from"] = "scene.json";
        std::ofstream(argv[3], std::ios::binary) << references.dump() << '\n';
    }
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "Asset pack failed: %s\n", error.what());
    return 1;
}
