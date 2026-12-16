#pragma once
#include <haniya/import/Import.hpp>
#include <haniya/assets/Importer.hpp>

namespace haniya::importers {
using namespace content;
Result<ImageAsset> png(std::string_view, Usage, std::vector<Loss>&);
Result<SoundAsset> wav(std::string_view);
Result<ModelAsset> gltf(assets::SourceRoot&, std::string_view path, std::string_view bytes, const assets::Scan&,
                        const Settings&, std::vector<Loss>&, std::vector<std::string>& dependencies);
}
