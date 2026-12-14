#pragma once
#include "../Projects.hpp"
#include <optional>

namespace haniya::studio {
class ProjectHub {
public:
    explicit ProjectHub(const std::filesystem::path& examples);
    std::filesystem::path draw();
    void error(const char* message) { error_=message; }

private:
    enum class Page { Create, Open, Scenes };
    Page page_ = Page::Create;
    std::filesystem::path examples_, selected_;
    std::vector<std::filesystem::path> recent_;
    std::optional<projects::Project> project_;
    std::string error_;
    char name_[256] = "MyProject", parent_[4096]{}, manifest_[4096]{}, scene_[256]{};
    int source_ = 0, dimension_ = 0;
    bool adding_ = false;
    void select(const std::filesystem::path& path);
    std::filesystem::path content();
};
}
