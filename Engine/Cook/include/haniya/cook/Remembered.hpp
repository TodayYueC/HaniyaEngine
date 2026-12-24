#pragma once
// Results in the build cache that are no nodes of a build, such as shaders compiled while a project is being written.
#include <haniya/cook/Store.hpp>
#include <haniya/runtime/Project.hpp>
#include <functional>
#include <map>

namespace haniya::cook {
class Remembered {
public:
    static Result<std::shared_ptr<Remembered>> open(const runtime::ProjectManifest&);
    // What the recipe gave when the files it read had the digests that `digest` gives now. The recipe is a digest of
    // everything else that the result depends on.
    std::optional<std::string> find(const std::string& recipe, const std::function<std::string(const std::string& file)>& digest);
    [[nodiscard]] Status keep(const std::string& recipe, const std::map<std::string, std::string>& files, std::string_view bytes);

private:
    explicit Remembered(std::unique_ptr<Store> store) : store_(std::move(store)) {}
    std::unique_ptr<Store> store_;
};
}
