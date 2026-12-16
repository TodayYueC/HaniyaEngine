#pragma once
#include <nlohmann/json.hpp>

namespace haniya {
// Development tools only. Pass the original argv: haniya module <project> <request.json>.
nlohmann::json moduleCommand(int argc, char** argv);
}
