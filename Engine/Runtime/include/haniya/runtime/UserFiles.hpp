#pragma once
// The files a game keeps for the person playing it.
#include <haniya/base/Result.hpp>
#include <haniya/script/Outside.hpp>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace haniya::runtime {
// Replaces a file, making its folders. The new contents are on the disk before they take the place of the old ones, so
// neither a crash nor a full disk leaves half a file. The error names the reason as script::Arrival::code does.
struct FileFailure {
    std::string code, message;
};
[[nodiscard]] std::optional<FileFailure> replaceFile(const std::filesystem::path& file, std::span<const std::uint8_t> data);

// Carries out requests one after the other on a thread of its own, which starts with the first of them.
class UserFiles {
public:
    // Without a folder every request fails as "unavailable".
    explicit UserFiles(std::filesystem::path folder);
    ~UserFiles();  // Finishes what was asked for.
    UserFiles(const UserFiles&) = delete;
    UserFiles& operator=(const UserFiles&) = delete;

    void ask(script::FileRequest request);
    void cancel(std::uint64_t id);  // Unless it has begun.
    void finish();                  // Waits until nothing is left to do.
    std::vector<script::Arrival> take();

private:
    struct State;
    std::unique_ptr<State> state_;
};
}  // namespace haniya::runtime
