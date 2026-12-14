#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace haniya::projects {
struct Project {
    std::string name;
    std::filesystem::path root;
    std::filesystem::path entry;
    std::vector<std::filesystem::path> scenes;
};

Project create(const std::filesystem::path& directory, const std::string& name,
               const std::string& type, const std::filesystem::path& examples);
Project open(const std::filesystem::path& rootOrManifest);
Project addScene(const Project&, const std::string& name, const std::string& type);
Project setEntry(const Project&, const std::filesystem::path& scene);
void remember(const Project&);
std::vector<std::filesystem::path> recent();
std::filesystem::path defaultRoot();
}
