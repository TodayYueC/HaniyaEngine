#include "AssetManifest.hpp"
#include "Engine/AssetPath.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;

// Install prefixes may already contain a player and unrelated files. Stage each output
// on its own filesystem (the references can be outside the prefix), then undo renames
// in reverse order if any publication fails.
class Package {
    struct Output {
        fs::path target, staging;
        bool backedUp = false, installed = false;
    };
    std::vector<Output> outputs;
    std::set<fs::path> targets;
    std::vector<fs::path> created;
    bool committed = false;

public:
    void ensureDirectory(const fs::path& path) {
        if (fs::is_directory(path)) return;
        if (path == path.parent_path() || fs::exists(fs::symlink_status(path)))
            throw std::runtime_error("not a directory: " + path.string());
        ensureDirectory(path.parent_path());
        created.push_back(path);
        std::error_code error;
        if (!fs::create_directory(path, error)) created.pop_back();
        if (error) throw fs::filesystem_error("cannot create directory", path, error);
    }

    fs::path stage(const fs::path& target) {
        const auto status = fs::symlink_status(target);
        if (fs::exists(status) && !fs::is_regular_file(status))
            throw std::runtime_error("not a regular output file: " + target.string());
        if (!targets.insert(target).second)
            throw std::runtime_error("duplicate output: " + target.string());
        outputs.push_back({target, {}});
        auto dir = target.parent_path() / (".assetpack-" + std::to_string(std::random_device{}()));
        if (!fs::create_directory(dir)) throw std::runtime_error("cannot stage " + target.string());
        outputs.back().staging = std::move(dir);
        return outputs.back().staging / "new";
    }

    void publish() {
        for (auto& output : outputs) {
            if (fs::exists(output.target)) {
                fs::rename(output.target, output.staging / "old");
                output.backedUp = true;
            }
            fs::rename(output.staging / "new", output.target);
            output.installed = true;
        }
        committed = true;
    }

    ~Package() {
        std::error_code error;
        for (auto it = outputs.rbegin(); it != outputs.rend(); ++it) {
            if (it->staging.empty()) continue;
            if (!committed) {
                if (it->installed) fs::remove(it->target, error);
                if (it->backedUp) {
                    fs::rename(it->staging / "old", it->target, error);
                    if (error) {
                        std::fprintf(stderr, "Could not restore backup in %s\n", it->staging.string().c_str());
                        continue;
                    }
                }
            }
            fs::remove_all(it->staging, error);
        }
        if (!committed)
            for (auto it = created.rbegin(); it != created.rend(); ++it) fs::remove(*it, error);
    }
};
}

// Runs on the build host. Ship neither the packer nor the editor with the game.
//   assetpack scene.json destination [dependencies.json]
// Copies the scene's dependency closure (C01) and, when asked, writes the references for the
// package manifest with the scene renamed to its packaged name, scene.json.
int main(int argc, char** argv) try {
    if (argc != 3 && argc != 4) throw std::invalid_argument("assetpack scene.json destination [dependencies.json]");
    const fs::path sceneFile = fs::absolute(argv[1]);
    const auto assets = haniya::inspectAssets(haniya::load(sceneFile), sceneFile);
    const auto& dependencies = assets.at("dependencies");
    Package package;
    package.ensureDirectory(fs::absolute(argv[2]));
    const auto root = fs::canonical(argv[2]);
    for (const auto& asset : dependencies.at("files")) {
        const auto relative = haniya::assetPath(asset.at("path").get<std::string>());
        const auto source = sceneFile.parent_path() / relative;
        const auto dest = root / relative;
        if (fs::weakly_canonical(dest) != dest || fs::is_symlink(dest))
            throw std::invalid_argument("unexpected link in destination: " + dest.string());
        package.ensureDirectory(dest.parent_path());
        fs::copy_file(source, package.stage(dest));
    }
    if (argc == 4) {
        const auto name = sceneFile.filename().generic_u8string();
        auto references = dependencies.at("references");
        for (auto& reference : references)
            if (reference.at("from") == std::string(name.begin(), name.end())) reference["from"] = "scene.json";
        const auto manifest = fs::absolute(argv[3]);
        const auto target = fs::canonical(manifest.parent_path()) / manifest.filename();
        std::ofstream stream;
        stream.exceptions(std::ios::failbit | std::ios::badbit);
        stream.open(package.stage(target), std::ios::binary);
        stream << references.dump() << '\n';
        stream.close();
    }
    package.publish();
    std::printf("Packed %zu files\n", dependencies.at("files").size());
    return 0;
} catch (const std::exception& error) {
    std::fprintf(stderr, "Asset pack failed: %s\n", error.what());
    return 1;
}
