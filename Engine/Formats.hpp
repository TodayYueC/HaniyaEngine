#pragma once
#include <algorithm>
#include <array>
#include <string>
#include <string_view>

namespace haniya {
inline constexpr std::array imageFormats{".png",".jpg",".jpeg",".bmp",".tga",".gif"};
inline constexpr std::array modelFormats{".glb",".gltf",".obj"};
inline constexpr std::array audioFormats{".wav",".mp3",".ogg",".flac"};

inline std::string formatOf(std::string_view path, const auto& allowed) {
    const auto dot = path.rfind('.');
    if (dot == path.npos || path.size()-dot > 5) return {};
    std::string ext(path.substr(dot));
    for (auto& c : ext) if (c >= 'A' && c <= 'Z') c = char(c-'A'+'a');
    return std::find(allowed.begin(),allowed.end(),ext) != allowed.end() ? ext : std::string{};
}
inline std::string imageFormat(std::string_view path) { return formatOf(path,imageFormats); }
inline std::string modelFormat(std::string_view path) { return formatOf(path,modelFormats); }
inline std::string audioFormat(std::string_view path) { return formatOf(path,audioFormats); }
}
