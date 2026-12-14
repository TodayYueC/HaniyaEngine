#pragma once
#include <filesystem>
#include <nlohmann/json.hpp>

namespace haniya {
// Shared strict JSON reader and create-only atomic publication.
nlohmann::json readDocument(const std::filesystem::path& path);
void createDocument(const std::filesystem::path& path, const nlohmann::json& document);
}
