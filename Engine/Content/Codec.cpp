#include "Layout.hpp"

namespace haniya::content {
namespace {
using namespace layout;

template<class T> std::vector<std::uint8_t> write(Holds what, const T& value) {
    Writer s;
    s.raw(magic, sizeof magic);
    s.raw(&codecVersion, sizeof codecVersion);
    s.raw(&what, sizeof what);
    item(s, const_cast<T&>(value));  // Writing leaves it as it is.
    return std::move(s.out);
}
template<class T> Result<T> read(Holds expected, ByteView bytes, const std::string& path) {
    try {
        Reader s(bytes);
        char start[4]{};
        std::uint32_t version = 0;
        Holds what{};
        s.raw(start, sizeof start);
        s.raw(&version, sizeof version);
        s.raw(&what, sizeof what);
        if (std::memcmp(start, magic, sizeof magic) != 0 || what != expected) throw Damaged{};
        if (version != codecVersion)
            return Error{ErrorCode::Unsupported, path, "content of layout " + std::to_string(version) + ", this engine reads " +
                                                           std::to_string(codecVersion) + "; build the project again"};
        T out;
        item(s, out);
        if (!s.left.empty()) throw Damaged{};
        return out;
    } catch (const Damaged&) {
        return Error{ErrorCode::Corrupt, path, "the content is damaged; build the project again"};
    }
}
}  // namespace

std::vector<std::uint8_t> encode(const Value& value) { return write(Holds::Value, value); }
std::vector<std::uint8_t> encode(const std::vector<Node>& nodes) { return write(Holds::Nodes, nodes); }
std::vector<std::uint8_t> encode(const BakeJob& job) { return write(Holds::Bake, job); }
Result<BakeJob> decodeBakeJob(ByteView bytes, const std::string& path) { return read<BakeJob>(Holds::Bake, bytes, path); }
Result<Value> decodeValue(ByteView bytes, const std::string& path) { return read<Value>(Holds::Value, bytes, path); }
Result<std::vector<Node>> decodeNodes(ByteView bytes, const std::string& path) { return read<std::vector<Node>>(Holds::Nodes, bytes, path); }
}
