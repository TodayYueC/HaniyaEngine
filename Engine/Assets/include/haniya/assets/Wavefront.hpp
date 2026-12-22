#pragma once
// How OBJ and MTL lines name other files. The dependency scan and the decoder share these rules.
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace haniya::assets {
// Index of the first word of a texture map's file name: its options come first, and the name may
// hold spaces. words.size() when there is no name.
std::size_t mapNameAt(std::span<const std::string_view> words);
// The words from `first` on with the text between them, '/' for '\'. They must come from one line.
std::string nameFrom(std::span<const std::string_view> words, std::size_t first);
// The libraries of an mtllib line: several names, or one name with spaces.
std::vector<std::string> libraryNames(std::span<const std::string_view> words);
}
