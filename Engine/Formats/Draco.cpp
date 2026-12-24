// Meshes that KHR_draco_mesh_compression packs. `layer` lists what is wanted: "id,type,components;" for every
// attribute, with the component types of glTF. The answer is a mesh of indices and one stream of bytes for each.
#include "Module.hpp"
#include <draco/compression/decode.h>
#include <charconv>

namespace haniya::formats {
namespace {
template<class T> bool copy(const draco::PointAttribute& from, std::size_t points, std::int8_t width, std::vector<std::uint8_t>& to) {
    to.resize(points * std::size_t(width) * sizeof(T));
    auto* out = reinterpret_cast<T*>(to.data());
    for (std::size_t i = 0; i < points; ++i)
        if (!from.ConvertValue<T>(from.mapped_index(draco::PointIndex(std::uint32_t(i))), width, out + i * std::size_t(width))) return false;
    return true;
}

Value readDraco(const Source& source, const Settings& settings, std::vector<Loss>&) {
    draco::DecoderBuffer buffer;
    buffer.Init(source.bytes.data(), source.bytes.size());
    draco::Decoder decoder;
    const auto kind = draco::Decoder::GetEncodedGeometryType(&buffer);
    require(kind.ok() && kind.value() == draco::TRIANGULAR_MESH, {}, "Draco: the data is not a mesh");
    auto result = decoder.DecodeMeshFromBuffer(&buffer);
    if (!result.ok()) fail(ErrorCode::Corrupt, {}, "Draco: " + result.status().error_msg_string());
    const auto mesh = std::move(result).value();
    ModelAsset model;
    auto& data = model.meshes.emplace_back().data;
    const std::size_t points = mesh->num_points(), faces = mesh->num_faces();
    data.vertexCount = std::uint32_t(points);
    afford(settings, {}, double(faces) * 12);
    data.indices.reserve(faces * 3);
    for (std::uint32_t f = 0; f < faces; ++f)
        for (const auto point : mesh->face(draco::FaceIndex(f))) data.indices.push_back(point.value());
    std::string_view list = settings.layer;
    double bytes = double(faces) * 12;
    while (!list.empty()) {
        std::uint32_t asked[3]{};  // Id, component type, components.
        for (auto& value : asked) {
            const auto [end, wrong] = std::from_chars(list.data(), list.data() + list.size(), value);
            list.remove_prefix(std::size_t(end - list.data()) + 1);  // And the comma or semicolon.
        }
        const auto [id, type, width] = asked;
        const auto* from = mesh->GetAttributeByUniqueId(id);
        if (!from) fail(ErrorCode::Corrupt, {}, "Draco: attribute " + std::to_string(id) + " is not in the data");
        afford(settings, {}, bytes += double(points) * width * 4);
        auto& to = data.vertexStreams.emplace_back();
        const auto count = std::int8_t(width);
        const bool fine = type == 5120 ? copy<std::int8_t>(*from, points, count, to) : type == 5121 ? copy<std::uint8_t>(*from, points, count, to)
                        : type == 5122 ? copy<std::int16_t>(*from, points, count, to) : type == 5123 ? copy<std::uint16_t>(*from, points, count, to)
                        : type == 5125 ? copy<std::uint32_t>(*from, points, count, to) : copy<float>(*from, points, count, to);
        if (!fine) fail(ErrorCode::Corrupt, {}, "Draco: attribute " + std::to_string(id) + " has other values than the file says");
    }
    return model;
}

const Reader all[]{{"mesh", readDraco, nullptr}};
}
const std::span<const Reader> readers = all;
}
