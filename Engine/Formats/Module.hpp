#pragma once
// What a format module is made of: `readers` names the formats of one library and how each is read, with the
// same types and helpers as the importers of the engine itself.
#include "../Import/Readers.hpp"
#include <span>

namespace haniya::formats {
using namespace importers;
struct Reader {
    std::string_view format;
    Value (*decode)(const Source&, const Settings&, std::vector<Loss>&);
    assets::Scan (*scan)(std::string_view bytes) = nullptr;  // Of models that name other files.
};
extern const std::span<const Reader> readers;  // Defined by each module.
}
