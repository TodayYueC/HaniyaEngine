#pragma once
// cgltf data with every buffer in memory and every accessor checked, and typed reads from it.
#include "Readers.hpp"
#include <cgltf.h>
#include <map>
#include <memory>
#include <span>

namespace haniya::importers {
class GltfData {
public:
    GltfData(const Source&, bool binary, const assets::Scan&, const Settings&);
    const cgltf_data& operator*() const noexcept { return *data_; }
    const cgltf_data* operator->() const noexcept { return data_.get(); }

    // Sparse, normalized and quantized values become plain floats, `width` per element.
    std::vector<float> floats(const cgltf_accessor&, std::size_t width, const std::string& where) const;
    std::vector<std::uint32_t> indices(const cgltf_accessor&, const std::string& where) const;
    struct File {
        std::string path;
        std::string_view bytes;
    };
    File image(const cgltf_image&);
    std::vector<std::uint8_t> view(std::size_t index, const std::string& where) const;  // The bytes of a buffer view.
    std::string key(const char* kind, std::size_t index) const;

private:
    // A referenced file; a failure names the first node that needs it.
    std::string_view external(const std::string& field, std::string& path) const;
    std::string owner(const std::string& field) const;
    std::string_view keep(const char* uri, const std::string& field);
    void check(const cgltf_accessor&, const std::string& where) const;

    const Source& source_;
    const Settings& settings_;
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data_;
    std::map<std::string, const assets::Reference*> references_;
    std::map<std::pair<std::string, std::size_t>, std::string> keys_;
    std::map<std::string, std::string> embedded_;  // Decoded data: URIs by field.
};
}
