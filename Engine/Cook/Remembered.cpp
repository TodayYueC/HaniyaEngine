#include "Internal.hpp"
#include <haniya/base/Sha256.hpp>
#include <haniya/cook/Remembered.hpp>
#include <sstream>

namespace haniya::cook {
namespace {
std::string keyOf(const std::string& recipe, const std::map<std::string, std::string>& files) {
    base::Sha256 sum;
    sum.text("haniya remembered 1").text(recipe).u64(files.size());
    for (const auto& [file, digest] : files) sum.text(file).text(digest);
    return sum.hex();
}
}

Result<std::shared_ptr<Remembered>> Remembered::open(const runtime::ProjectManifest& manifest) {
    auto store = Store::open(cacheOf(manifest, {}));
    if (auto* error = std::get_if<Error>(&store)) return *error;
    return std::shared_ptr<Remembered>(new Remembered(std::get<0>(std::move(store))));
}

std::optional<std::string> Remembered::find(const std::string& recipe, const std::function<std::string(const std::string&)>& digest) {
    for (const auto& name : store_->list(Kind::Inputs, recipe)) {
        const auto list = store_->text(Kind::Inputs, name);
        if (!list) continue;
        std::map<std::string, std::string> files;
        std::istringstream lines(*list);
        for (std::string file; std::getline(lines, file);) files[file] = digest(file);
        const auto product = store_->text(Kind::Result, keyOf(recipe, files));
        if (!product) continue;
        if (const auto found = store_->product(*product); found.state == Lookup::Found) return std::string(found.bytes->begin(), found.bytes->end());
    }
    return {};
}

Status Remembered::keep(const std::string& recipe, const std::map<std::string, std::string>& files, std::string_view bytes) {
    const auto product = base::sha256(bytes);
    std::string list;
    for (const auto& [file, digest] : files) list += file + "\n";
    if (auto error = store_->addProduct(product, {reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()})) return error;
    if (auto error = store_->addText(Kind::Result, keyOf(recipe, files), product)) return error;
    return store_->addText(Kind::Inputs, recipe + "/" + base::sha256(list), list);
}
}
