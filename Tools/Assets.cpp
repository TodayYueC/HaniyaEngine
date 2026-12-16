// Lists source dependencies without a window, device or third-party library.
//   haniya_assets list ROOT FILE...            every input reached from FILE..., with errors
//   haniya_assets referrers ROOT PATH FILE...  who references PATH, directly and transitively
// Prints one JSON document. Exit code 0 when the graph has no errors, 1 otherwise, 2 on misuse.
#include <haniya/assets/Dependencies.hpp>
#include <cstdio>
#include <string>
#include <vector>

namespace {
using namespace haniya::assets;

std::string quote(std::string_view text) {
    std::string out = "\"";
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        if (c == '"' || c == '\\') { out += '\\'; out += ch; }
        else if (c < 0x20) {
            char buffer[8];
            std::snprintf(buffer, sizeof buffer, "\\u%04x", c);
            out += buffer;
        } else out += ch;
    }
    return out + "\"";
}

template<class T, class Fn>
std::string list(const T& items, Fn&& each) {
    std::string out = "[";
    for (const auto& item : items) {
        if (out.size() > 1) out += ",";
        out += each(item);
    }
    return out + "]";
}

std::string edge(const Edge& e) {
    return "{\"from\":" + quote(e.from) + ",\"field\":" + quote(e.field) + ",\"to\":" + quote(e.to) +
           ",\"kind\":" + quote(kindName(e.kind)) + "}";
}

std::string error(const Error& e) {
    return "{\"code\":" + quote(haniya::base::codeName(e.code)) + ",\"path\":" + quote(e.path) +
           ",\"message\":" + quote(e.message) + "}";
}

std::string node(const Node& n) {
    return "{\"path\":" + quote(n.path) + ",\"kind\":" + quote(kindName(n.kind)) + ",\"importer\":" + quote(n.importer) +
           ",\"version\":" + std::to_string(n.version) + ",\"bytes\":" + std::to_string(n.bytes) +
           ",\"subresources\":" + list(n.subresources, [](const Subresource& s) { return quote(s.key); }) +
           ",\"id\":" + (n.meta ? quote(n.meta->id.text()) : std::string("null")) +
           ",\"unmapped\":" + list(n.unmapped, quote) + ",\"stale\":" + list(n.stale, quote) + "}";
}
}

int main(int argc, char** argv) {
    const std::string command = argc > 1 ? argv[1] : "";
    const int first = command == "list" ? 3 : command == "referrers" ? 4 : argc;
    if (first >= argc) {
        std::fprintf(stderr, "usage: haniya_assets list ROOT FILE... | referrers ROOT PATH FILE...\n");
        return 2;
    }
    auto opened = SourceRoot::open(argv[2]);
    if (auto* failure = std::get_if<Error>(&opened)) {
        std::printf("{\"ok\":false,\"errors\":[%s]}\n", error(*failure).c_str());
        return 1;
    }
    auto& source = std::get<SourceRoot>(opened);
    std::vector<Entry> entries;
    for (int i = first; i < argc; ++i) entries.push_back({{}, "entry", argv[i], {}});
    const auto importers = Importers::standard();
    const auto graph = collect(source, importers, entries);
    std::vector<Node> nodes;
    for (const auto& [path, n] : graph.nodes) nodes.push_back(n);
    std::string out = "{\"ok\":" + std::string(graph.ok() ? "true" : "false") +
                      ",\"files\":" + list(nodes, node) + ",\"edges\":" + list(graph.edges, edge) +
                      ",\"metadata\":" + list(graph.metadata(), quote) + ",\"errors\":" + list(graph.errors, error);
    if (command == "referrers") {
        out += ",\"referrers\":" + list(graph.referrers(argv[3]), edge) +
               ",\"dependents\":" + list(graph.dependents(argv[3]), quote);
    }
    std::printf("%s}\n", out.c_str());
    return graph.ok() ? 0 : 1;
}
