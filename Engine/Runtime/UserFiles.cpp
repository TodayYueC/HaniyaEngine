#include <haniya/runtime/UserFiles.hpp>
#include <haniya/base/Paths.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

namespace haniya::runtime {
namespace fs = std::filesystem;
using script::Arrival;
using script::FileRequest;
namespace {
using Closed = std::unique_ptr<std::FILE, int (*)(std::FILE*)>;

Closed open(const fs::path& file, bool write) {
#if defined(_WIN32)
    std::FILE* out = nullptr;
    if (const auto error = _wfopen_s(&out, file.c_str(), write ? L"wb" : L"rb")) errno = error;
#else
    std::FILE* out = std::fopen(file.c_str(), write ? "wb" : "rb");
#endif
    return {out, std::fclose};
}
bool onDisk(std::FILE* file) {
#if defined(_WIN32)
    return _commit(_fileno(file)) == 0;
#else
    return fsync(fileno(file)) == 0;
#endif
}

FileFailure failure(const std::error_code& why) {
    const auto is = [&](std::errc e) { return why == e; };
    const char* code = is(std::errc::no_such_file_or_directory) || is(std::errc::not_a_directory) ? "missing"
                     : is(std::errc::no_space_on_device) ? "full"
                     : is(std::errc::permission_denied) || is(std::errc::operation_not_permitted) || is(std::errc::read_only_file_system) ? "denied" : "failed";
    return {code, why.default_error_condition().message()};  // Plain ASCII, whatever the language of the system.
}
FileFailure lastFailure() { return failure({errno ? errno : EIO, std::generic_category()}); }

// Symbolic links could lead out of the folder.
std::optional<FileFailure> inside(const fs::path& root, const fs::path& file) {
    std::error_code ec;
    const auto home = fs::weakly_canonical(root, ec);
    if (ec) return failure(ec);
    const auto real = fs::weakly_canonical(file, ec);
    if (ec) return failure(ec);
    if (std::mismatch(home.begin(), home.end(), real.begin(), real.end()).first != home.end()) return FileFailure{"denied", "a link leads out of the folder of the player"};
    return {};
}

std::optional<FileFailure> read(const fs::path& file, script::Bytes& out) {
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (ec) return failure(ec);
    errno = 0;
    const auto in = open(file, false);
    if (!in) return lastFailure();
    out.resize(std::size_t(size));
    if (std::fread(out.data(), 1, out.size(), in.get()) != out.size()) return lastFailure();
    return {};
}

std::optional<FileFailure> list(const fs::path& folder, std::string& out) {
    std::error_code ec;
    std::vector<nlohmann::json> found;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const bool isFolder = it->is_directory(ec);
        if (ec) break;
        const auto size = isFolder ? 0 : it->file_size(ec);
        if (ec) break;
        const auto time = it->last_write_time(ec);
        if (ec) break;
#if defined(_WIN32)
        const auto utc = std::chrono::clock_cast<std::chrono::system_clock>(time).time_since_epoch();
#else
        const auto utc = std::chrono::file_clock::to_sys(time).time_since_epoch();  // clock_cast needs GCC 13.
#endif
        found.push_back({{"name", base::pathText(it->path().filename())}, {"folder", isFolder}, {"size", size},
                         {"modified", std::chrono::duration_cast<std::chrono::milliseconds>(utc).count()}});
    }
    if (ec) return failure(ec);
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.at("name") < b.at("name"); });
    out = nlohmann::json(std::move(found)).dump();
    return {};
}

Arrival carryOut(const fs::path& root, FileRequest& request) {
    Arrival out{request.id};
    const auto done = [&](std::optional<FileFailure> failed) {
        if (failed) {
            out.kind = Arrival::Kind::Failed;
            out.code = std::move(failed->code);
            out.text = (request.path.empty() ? std::string("the folder of the player") : request.path) + ": " + failed->message;
        }
        return out;
    };
    if (root.empty()) return done(FileFailure{"unavailable", "this run keeps no files"});
    const auto file = root / base::pathOf(request.path);
    if (auto outside = inside(root, file)) return done(std::move(outside));
    std::error_code ec;
    switch (request.kind) {
    case FileRequest::Kind::Read: {
        auto data = std::make_shared<script::Bytes>();
        auto failed = read(file, *data);
        if (!failed) out.data = std::move(data);
        return done(std::move(failed));
    }
    case FileRequest::Kind::Write: return done(replaceFile(file, request.data));
    case FileRequest::Kind::List:
        if (request.path.empty() && !fs::exists(root, ec)) {  // Nothing was written yet.
            out.text = "[]";
            return out;
        }
        return done(list(file, out.text));
    case FileRequest::Kind::Remove: {
        const auto count = fs::remove_all(file, ec);
        if (ec) return done(failure(ec));
        return done(count ? std::optional<FileFailure>{} : failure(std::make_error_code(std::errc::no_such_file_or_directory)));
    }
    }
    return out;
}
}  // namespace

std::optional<FileFailure> replaceFile(const fs::path& file, std::span<const std::uint8_t> data) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    if (ec) return failure(ec);
    auto next = file;
    next += ".new";
    errno = 0;
    {
        auto out = open(next, true);
        const bool written = out && std::fwrite(data.data(), 1, data.size(), out.get()) == data.size() && std::fflush(out.get()) == 0 && onDisk(out.get());
        if (!written) {
            const auto failed = lastFailure();
            out.reset();
            fs::remove(next, ec);
            return failed;
        }
    }
    fs::rename(next, file, ec);
    if (!ec) return {};
    const auto failed = failure(ec);
    fs::remove(next, ec);
    return failed;
}

struct UserFiles::State {
    fs::path folder;
    std::mutex lock;
    std::condition_variable work, idle;
    std::deque<FileRequest> asked;
    std::vector<Arrival> ready;
    bool busy = false, ending = false;
    std::thread thread;

    void run() {
        std::unique_lock held(lock);
        for (;;) {
            work.wait(held, [&] { return ending || !asked.empty(); });
            if (asked.empty()) return;
            auto request = std::move(asked.front());
            asked.pop_front();
            busy = true;
            held.unlock();
            auto result = carryOut(folder, request);
            held.lock();
            busy = false;
            ready.push_back(std::move(result));
            idle.notify_all();
        }
    }
};

UserFiles::UserFiles(fs::path folder) : state_(std::make_unique<State>()) { state_->folder = std::move(folder); }

UserFiles::~UserFiles() {
    if (!state_->thread.joinable()) return;
    {
        const std::lock_guard held(state_->lock);
        state_->ending = true;
    }
    state_->work.notify_all();
    state_->thread.join();
}

void UserFiles::ask(FileRequest request) {
    const std::lock_guard held(state_->lock);
    state_->asked.push_back(std::move(request));
    if (!state_->thread.joinable()) state_->thread = std::thread([state = state_.get()] { state->run(); });
    state_->work.notify_one();
}

void UserFiles::cancel(std::uint64_t id) {
    const std::lock_guard held(state_->lock);
    std::erase_if(state_->asked, [&](const FileRequest& r) { return r.id == id; });
}

void UserFiles::finish() {
    std::unique_lock held(state_->lock);
    state_->idle.wait(held, [&] { return state_->asked.empty() && !state_->busy; });
}

std::vector<Arrival> UserFiles::take() {
    const std::lock_guard held(state_->lock);
    return std::exchange(state_->ready, {});
}
}  // namespace haniya::runtime
