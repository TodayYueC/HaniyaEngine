#pragma once
// Loads files as a project does: through the operators, from files that are only here.
#include <haniya/import/Import.hpp>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

namespace formattest {
using namespace haniya;
using assets::Kind;
using base::ErrorCode;
using content::ImageAsset;
namespace fs = std::filesystem;

inline void check(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}
inline const auto table = std::make_shared<const assets::Importers>(importers::standard());

inline std::string slurp(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + file.string());
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

using Options = std::map<std::string, std::string>;
struct Loaded {
    std::shared_ptr<const content::Value> value;
    base::Error error{};
    std::vector<content::Loss> losses;
    const ImageAsset& image() const { return std::get<ImageAsset>(*value); }
};
// Through the operator, as a project does it. `files` are those of the project.
inline Loaded load(const std::map<std::string, std::string>& files, const std::string& path, const Options& options = {}, const char* op = "asset.texture") {
    static const auto registry = [] {
        auto all = content::Registry::standard();
        check(!importers::addOperators(all, table), "operators");
        return all;
    }();
    content::Node node;
    node.key = "it";
    node.op = op;
    node.options = {{"path", path}};
    for (const auto& [name, value] : options) {
        const auto* made = &registry.operators().at(op);
        if (made->defaults.contains(name)) node.params[name] = std::stod(value);
        else node.options[name] = value;
    }
    content::Graph graph("test");
    const auto read = [&](std::string_view name) -> base::Result<std::vector<std::uint8_t>> {
        const auto it = files.find(std::string(name));
        if (it == files.end()) return base::Error{ErrorCode::MissingInput, std::string(name), "no such file"};
        return std::vector<std::uint8_t>(it->second.begin(), it->second.end());
    };
    Loaded out;
    if (auto error = graph.update(registry, std::span(&node, 1), 0, {}, read)) return out.error = *error, out;
    const auto& product = graph.products().at("it");
    out.value = product.value;
    if (product.losses) out.losses = *product.losses;
    return out;
}

inline void bad(const Loaded& loaded, ErrorCode code, const std::string& says, const std::string& what) {
    check(!loaded.value, what + " should not load");
    check(loaded.error.code == code && (loaded.error.path + ": " + loaded.error.message).find(says) != std::string::npos,
          what + ": unexpected " + std::string(base::codeName(loaded.error.code)) + " " + loaded.error.path + ": " + loaded.error.message);
}
}
