#pragma once
// Paths and errors of the operating system as text, and putting a finished folder in the place of another.
#include <haniya/cook/Store.hpp>
#include <filesystem>
#include <string>
#include <vector>

namespace haniya::cook {
std::string shown(const std::filesystem::path&);   // UTF-8, with forward slashes.
std::string reason(const std::error_code&);        // UTF-8 whatever the code page of the system is.

std::string environment(const std::string& name);    // A variable in UTF-8, empty when there is none.

// A folder for temporary files, gone with this.
class WorkFolder {
public:
    explicit WorkFolder(const char* purpose);
    ~WorkFolder();
    WorkFolder(const WorkFolder&) = delete;
    WorkFolder& operator=(const WorkFolder&) = delete;
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

// A release and the files beside it appear together or not at all: until commit() succeeds the earlier ones stay as
// they are.
class Replacement {
public:
    // Paths of `files` may be empty; those are left out.
    Replacement(std::filesystem::path folder, const std::vector<std::filesystem::path>& files);
    ~Replacement();  // Removes what was not committed.
    Replacement(const Replacement&) = delete;
    Replacement& operator=(const Replacement&) = delete;

    // Brings back the earlier release if a build was killed while it put the next one there.
    Status recover() const;
    const std::filesystem::path& work() const noexcept { return items_[0].work; }  // The folder to fill.
    std::filesystem::path work(const std::filesystem::path& file) const;           // Where to write one of the files.
    Status commit();

private:
    struct Item {
        explicit Item(std::filesystem::path at);
        std::filesystem::path place, work, previous;
    };
    std::vector<Item> items_;  // The folder first; it is replaced last, and that decides.
    std::filesystem::path trash_;
};
}
