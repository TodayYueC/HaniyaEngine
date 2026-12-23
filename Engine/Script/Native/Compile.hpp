#pragma once
// The scripts of a release as C code: its modules and the JavaScript half of @haniya/engine. For tools; games get the
// library that a C compiler makes of it through Services::compiled.
#include <haniya/base/Result.hpp>
#include <map>
#include <string>
#include <vector>

namespace haniya::script::native {
struct Code {
    std::vector<std::string> sources;            // C files, to be compiled one by one and linked into one library.
    std::map<std::string, std::string> headers;  // What they include, by name.
    int compiled{}, interpreted{};             // Functions.
    std::vector<std::string> refused{};        // "dist/main.js:3 name: why it stays interpreted"
};
// `modules`: path and text, exactly as the release has them. They must be modules that load.
base::Result<Code> compileScripts(const std::map<std::string, std::string>& modules);
}
