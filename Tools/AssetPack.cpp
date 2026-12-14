#include "Graphics/RenderAssets.hpp"
#include "Engine/AssetPath.hpp"
#include <cstdio>
#include <filesystem>

// Runs on the build host. Ship neither the packer nor the editor with the game.
int main(int argc, char** argv) try {
    namespace fs = std::filesystem;
    if (argc != 3) throw std::invalid_argument("assetpack scene.json destination");
    SetTraceLogLevel(LOG_NONE);
    const fs::path sceneFile = fs::absolute(argv[1]);
    const auto assets = haniya::inspectAssets(haniya::load(sceneFile), sceneFile);
    fs::create_directories(argv[2]);
    const auto root = fs::canonical(argv[2]);
    auto copy = [&](const auto& asset) {
        const auto relative = haniya::assetPath(asset.at("path").template get<std::string>());
        const auto source = sceneFile.parent_path() / relative;
        const auto dest = root / relative;
        if (fs::weakly_canonical(dest) != dest || fs::is_symlink(dest))
            throw std::invalid_argument("unexpected link in destination: " + dest.string());
        fs::create_directories(dest.parent_path());
        fs::copy_file(source, dest, fs::copy_options::overwrite_existing);
    };
    for (const auto& asset : assets.at("textures")) copy(asset);
    for (const auto& asset : assets.at("models")) copy(asset);
    for (const auto& asset : assets.at("scripts")) copy(asset);
    std::printf("Packed %zu textures, %zu models and %zu scripts\n", assets.at("textures").size(),
                assets.at("models").size(), assets.at("scripts").size());
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "Asset pack failed: %s\n", error.what());
    return 1;
}
