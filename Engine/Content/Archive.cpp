#include <haniya/content/Archive.hpp>
#include "Layout.hpp"
#include <haniya/base/Sha256.hpp>

namespace haniya::content {
namespace {
using namespace layout;
constexpr std::size_t alignment = 64, smallest = 1024;  // Blocks below stay with the rest of their product.
constexpr std::uint32_t inside = UINT32_MAX;            // Instead of the number of a chunk.

struct Header {
    char magic[4];
    std::uint32_t version;
    Holds holds;
    std::uint32_t reserved;
    std::uint64_t index, indexBytes;
};
static_assert(sizeof(Header) == 32);

using Digest = std::array<std::uint8_t, 32>;
std::span<const std::uint8_t> bytesOf(const auto& value) { return {reinterpret_cast<const std::uint8_t*>(&value), sizeof value}; }
Error damaged(const std::string& path) { return {ErrorCode::Corrupt, path, "differs from what the build wrote; build the project again, or install the game again"}; }
}  // namespace

namespace layout {
template<class S> void item(S& s, Chunk& c) {
    all(s, c.at, c.bytes);
    s.raw(c.sha256.data(), c.sha256.size());
}
}

class ArchiveWriter::Parts : public Writer {
public:
    static constexpr bool parts = true;
    explicit Parts(ArchiveWriter& owner) : owner_(owner) {}
    template<class T> bool part(std::vector<T>& v) {
        const std::span bytes(reinterpret_cast<const std::uint8_t*>(v.data()), v.size() * sizeof(T));
        const auto number = bytes.size() < smallest ? inside : owner_.chunk(bytes);
        raw(&number, sizeof number);
        return number != inside;
    }

private:
    ArchiveWriter& owner_;
};

ArchiveWriter::ArchiveWriter(const std::filesystem::path& file) : out_(file, std::ios::binary), at_(sizeof(Header)) {
    constexpr char empty[sizeof(Header)]{};
    out_.write(empty, sizeof empty);
}

std::uint32_t ArchiveWriter::chunk(std::span<const std::uint8_t> bytes) {
    const auto digest = base::Sha256{}.bytes(bytes).digest();
    const auto [known, added] = known_.emplace(digest, std::uint32_t(chunks_.size()));
    if (!added) return known->second;
    constexpr char nothing[alignment]{};
    const auto gap = (alignment - at_ % alignment) % alignment;
    out_.write(nothing, std::streamsize(gap));
    out_.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    chunks_.push_back({at_ + gap, bytes.size(), digest});
    at_ += gap + bytes.size();
    return known->second;
}

void ArchiveWriter::add(Node node, std::uint64_t fingerprint, const Value* value) {
    std::uint32_t number = 0;
    if (value) {
        Parts parts(*this);
        item(parts, const_cast<Value&>(*value));  // Writing leaves it as it is.
        number = chunk(parts.out);
    }
    products_.push_back({std::move(node), fingerprint, value != nullptr, number});
}

std::optional<std::string> ArchiveWriter::finish() {
    Writer index;
    all(index, products_, chunks_);
    Header header{{}, codecVersion, Holds::Archive, 0, at_, index.out.size()};
    std::memcpy(header.magic, magic, sizeof magic);
    out_.write(reinterpret_cast<const char*>(index.out.data()), std::streamsize(index.out.size()));
    at_ += index.out.size();
    out_.seekp(0);
    out_.write(reinterpret_cast<const char*>(&header), sizeof header);
    out_.close();
    if (!out_) return {};
    return base::Sha256{}.bytes(bytesOf(header)).bytes(index.out).hex();
}

class Archive::Parts : public Reader {
public:
    static constexpr bool parts = true;
    Parts(const Archive& from, ByteView bytes) : Reader(bytes), from_(from) {}
    template<class T> bool part(std::vector<T>& v) {
        std::uint32_t number = 0;
        raw(&number, sizeof number);
        if (number == inside) return false;
        v.resize(std::size_t(size(from_, number)) / sizeof(T));
        read(from_, number, {reinterpret_cast<std::uint8_t*>(v.data()), v.size() * sizeof(T)});
        return true;
    }
    static std::uint64_t size(const Archive& from, std::uint32_t number) {
        if (number >= from.chunks_.size()) throw Damaged{};
        return from.chunks_[number].bytes;
    }
    static void read(const Archive& from, std::uint32_t number, std::span<std::uint8_t> to) {
        const auto& chunk = from.chunks_[number];
        if (to.size() != chunk.bytes || !from.read(chunk.at, to) || base::Sha256{}.bytes(to).digest() != chunk.sha256) throw Damaged{};
    }

private:
    const Archive& from_;
};

Result<std::shared_ptr<const Archive>> Archive::open(const std::filesystem::path& path, std::string name, const std::string& sha256) {
    auto out = std::make_shared<Archive>();
    out->name_ = name;
    out->file_.open(path, std::ios::binary | std::ios::ate);
    if (!out->file_) return Error{ErrorCode::MissingInput, std::move(name), "file not found"};
    const auto size = std::uint64_t(out->file_.tellg());
    Header header{};
    if (size < sizeof header || !out->read(0, {reinterpret_cast<std::uint8_t*>(&header), sizeof header}) || std::memcmp(header.magic, magic, sizeof magic) != 0)
        return damaged(name);
    if (header.version != codecVersion)
        return Error{ErrorCode::Unsupported, name, "content of layout " + std::to_string(header.version) + ", this engine reads " + std::to_string(codecVersion) + "; build the project again"};
    // The index ends the file, so that a cut or longer one shows here and not in the middle of the game.
    if (header.holds != Holds::Archive || header.index > size || header.indexBytes != size - header.index) return damaged(name);
    std::vector<std::uint8_t> index(std::size_t(header.indexBytes));
    if (!out->read(header.index, index) || base::Sha256{}.bytes(bytesOf(header)).bytes(index).hex() != sha256) return damaged(name);
    try {
        Reader s(index);
        all(s, out->products_, out->chunks_);
        if (!s.left.empty()) return damaged(name);
    } catch (const Damaged&) {
        return damaged(name);
    }
    return std::shared_ptr<const Archive>(std::move(out));
}

bool Archive::read(std::uint64_t at, std::span<std::uint8_t> to) const {
    const std::lock_guard held(lock_);
    file_.clear();
    file_.seekg(std::streamoff(at));
    return bool(file_.read(reinterpret_cast<char*>(to.data()), std::streamsize(to.size())));
}

Result<std::shared_ptr<const Value>> Archive::load(const Packed& product) const {
    try {
        std::vector<std::uint8_t> bytes(std::size_t(Parts::size(*this, product.chunk)));
        Parts::read(*this, product.chunk, bytes);
        Parts s(*this, bytes);
        auto value = std::make_shared<Value>();
        item(s, *value);
        if (!s.left.empty()) throw Damaged{};
        return std::shared_ptr<const Value>(std::move(value));
    } catch (const Damaged&) {
        return damaged(name_ + ": " + product.node.key);
    }
}
}
