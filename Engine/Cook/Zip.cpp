#include "Zip.hpp"
#include "Files.hpp"
#include <haniya/base/Paths.hpp>
#include <haniya/runtime/Project.hpp>
#include <miniz.h>
#include <algorithm>
#include <ctime>
#include <fstream>
#include <set>

namespace haniya::cook {
namespace fs = std::filesystem;
namespace {
std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}
std::uint32_t number(const std::vector<std::uint8_t>& bytes, std::size_t at, int size) {
    std::uint32_t out = 0;
    for (int i = 0; i < size; ++i) out |= std::uint32_t(bytes[at + std::size_t(i)]) << (8 * i);
    return out;
}

struct Source {
    std::ifstream in;
    const std::function<bool()>* stop;
    static std::size_t read(void* self, mz_uint64 at, void* to, std::size_t size) {
        auto& [in, stop] = *static_cast<Source*>(self);
        if (*stop && (*stop)()) return 0;
        in.clear();
        in.seekg(std::streamoff(at));
        in.read(static_cast<char*>(to), std::streamsize(size));
        return std::size_t(in.gcount());
    }
};
std::size_t writeAt(void* stream, mz_uint64 at, const void* from, std::size_t size) {
    auto& out = *static_cast<std::fstream*>(stream);
    out.seekp(std::streamoff(at));
    out.write(static_cast<const char*>(from), std::streamsize(size));
    return out ? size : 0;
}

class Reader {
public:
    explicit Reader(const fs::path& zip) : in_(zip, std::ios::binary) {
        std::error_code ec;
        const auto size = fs::file_size(zip, ec);
        archive_.m_pIO_opaque = this;
        archive_.m_pRead = [](void* self, mz_uint64 at, void* to, std::size_t size) {
            auto& in = static_cast<Reader*>(self)->in_;
            in.clear();
            in.seekg(std::streamoff(at));
            in.read(static_cast<char*>(to), std::streamsize(size));
            return std::size_t(in.gcount());
        };
        open_ = !ec && in_ && mz_zip_reader_init(&archive_, size, 0);
    }
    ~Reader() { if (open_) mz_zip_reader_end(&archive_); }
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
    explicit operator bool() const { return open_; }
    mz_zip_archive* get() { return &archive_; }

private:
    std::ifstream in_;
    mz_zip_archive archive_{};
    bool open_ = false;
};

// Miniz has no word for the rights of files, which programs need on Linux.
bool markPrograms(std::fstream& file, std::uint64_t directory, std::uint64_t end, const std::vector<ZipFile>& files) {
    std::vector<std::uint8_t> bytes(std::size_t(end - directory));
    file.seekg(std::streamoff(directory));
    file.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()));
    std::size_t at = 0;
    for (const auto& each : files) {
        if (at + 46 > bytes.size() || number(bytes, at, 4) != 0x02014b50) return false;
        const std::uint32_t rights = (each.program ? 0100755u : 0100644u) << 16;
        bytes[at + 5] = 3;  // Made on Unix.
        for (int i = 0; i < 4; ++i) bytes[at + 38 + std::size_t(i)] = std::uint8_t(rights >> (8 * i));
        at += 46 + number(bytes, at + 28, 2) + number(bytes, at + 30, 2) + number(bytes, at + 32, 2);
    }
    file.seekp(std::streamoff(directory));
    file.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    return bool(file.flush());
}
}  // namespace

Status writeZip(const fs::path& zip, const fs::path& folder, const std::vector<ZipFile>& files, const std::function<bool()>& stop) {
    std::error_code ec;
    fs::create_directories(zip.parent_path(), ec);
    std::fstream out(zip, std::ios::binary | std::ios::in | std::ios::out | std::ios::trunc);
    mz_zip_archive archive{};
    archive.m_pWrite = writeAt;
    archive.m_pRead = nullptr;
    archive.m_pIO_opaque = &out;
    if (!out || !mz_zip_writer_init_v2(&archive, 0, 0)) return Error{ErrorCode::MissingInput, shown(zip), "cannot be written"};
    struct End {
        mz_zip_archive& archive;
        ~End() { mz_zip_writer_end(&archive); }
    } end{archive};
    std::tm day{};
    day.tm_year = 126, day.tm_mday = 1, day.tm_isdst = -1;
    const MZ_TIME_T time = std::mktime(&day);  // The archive has the time of the clock on the wall.
    for (const auto& file : files) {
        const auto path = folder / base::pathOf(file.name);
        Source source{std::ifstream(path, std::ios::binary), &stop};
        const auto size = fs::file_size(path, ec);
        if (ec || !source.in) return Error{ErrorCode::MissingInput, shown(path), "cannot be read"};
        const bool added = mz_zip_writer_add_read_buf_callback(&archive, file.name.c_str(), Source::read, &source, size, &time, nullptr, 0, 6, nullptr, 0, nullptr, 0);
        if (stop && stop()) return Error{ErrorCode::Conflict, shown(zip), "was stopped"};
        if (!added) return Error{ErrorCode::MissingInput, shown(zip), std::string("cannot be written: ") + mz_zip_get_error_string(mz_zip_get_last_error(&archive)) + "; the disk may be full"};
    }
    const auto directory = archive.m_archive_size;
    if (!mz_zip_writer_finalize_archive(&archive) || !out.flush() || !markPrograms(out, directory, archive.m_archive_size, files))
        return Error{ErrorCode::MissingInput, shown(zip), "cannot be written; the disk may be full"};
    return {};
}

Result<std::vector<std::string>> readZip(const fs::path& zip, const fs::path& folder) {
    Reader reader(zip);
    const auto damaged = [&](const std::string& name) {
        return Error{ErrorCode::Corrupt, shown(zip), (name.empty() ? "is no ZIP file: " : name + " is damaged: ") + std::string(mz_zip_get_error_string(mz_zip_get_last_error(reader.get())))};
    };
    if (!reader) return damaged({});
    std::vector<std::string> names;
    std::set<std::string> seen;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(reader.get()); ++i) {
        std::string name(mz_zip_reader_get_filename(reader.get(), i, nullptr, 0), '\0');
        mz_zip_reader_get_filename(reader.get(), i, name.data(), mz_uint(name.size()));
        name.resize(std::min(name.find('\0'), name.size()));
        if (name.ends_with('/')) continue;
        if (!runtime::isCleanRelativePath(name)) return Error{ErrorCode::InvalidValue, shown(zip), "the name \"" + name + "\" leads out of its folder"};
        if (!seen.insert(lower(name)).second) return Error{ErrorCode::CaseConflict, shown(zip), name + " is there twice"};
        const auto path = folder / base::pathOf(name);
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
        std::ofstream out(path, std::ios::binary);
        const auto write = [](void* stream, mz_uint64, const void* from, std::size_t size) {
            return static_cast<std::ofstream*>(stream)->write(static_cast<const char*>(from), std::streamsize(size)) ? size : 0;
        };
        if (!mz_zip_reader_extract_to_callback(reader.get(), i, write, &out, 0)) {
            if (!out) return Error{ErrorCode::MissingInput, shown(path), "cannot be written; the disk may be full"};
            return damaged(name);
        }
        if (!out.flush()) return Error{ErrorCode::MissingInput, shown(path), "cannot be written; the disk may be full"};
        names.push_back(std::move(name));
    }
    return names;
}

bool zipHas(const fs::path& zip, const std::vector<std::string>& names) {
    Reader reader(zip);
    return reader && std::all_of(names.begin(), names.end(), [&](const auto& name) { return mz_zip_reader_locate_file(reader.get(), name.c_str(), nullptr, 0) >= 0; });
}
}
