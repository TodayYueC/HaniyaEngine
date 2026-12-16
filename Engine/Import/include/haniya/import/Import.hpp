#pragma once
#include <haniya/assets/Sources.hpp>
#include <haniya/content/Content.hpp>

namespace haniya::importers {
struct Settings {
    float scale = 1;
    std::string origin = "source";
    content::Usage usage = content::Usage::Color;
    bool strict = false;
};

// The source-relative path is also the output key. No device or current directory is required.
[[nodiscard]] content::Status importFile(assets::SourceRoot&, std::string_view path, const Settings&, content::Output&);
}
