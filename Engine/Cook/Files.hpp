#pragma once
// Paths and errors of the operating system as text, and putting a finished folder in the place of another.
#include <haniya/cook/Store.hpp>
#include <filesystem>
#include <string>

namespace haniya::cook {
std::string shown(const std::filesystem::path&);   // UTF-8, with forward slashes.
std::string reason(const std::error_code&);        // UTF-8 whatever the code page of the system is.

std::string environment(const std::string& name);    // A variable in UTF-8, empty when there is none.

// A release and its map appear together or not at all: until commit() succeeds the earlier ones stay as they are.
class Replacement {
public:
    Replacement(std::filesystem::path folder, std::filesystem::path map);
    ~Replacement();  // Removes what was not committed.
    Replacement(const Replacement&) = delete;
    Replacement& operator=(const Replacement&) = delete;

    // Brings back the earlier release if a build was killed while it put the next one there.
    Status recover() const;
    const std::filesystem::path& work() const noexcept { return work_; }        // The folder to fill.
    const std::filesystem::path& workMap() const noexcept { return workMap_; }  // The map to write.
    Status commit();

private:
    std::filesystem::path folder_, map_, work_, workMap_, previous_, trash_;
};
}
