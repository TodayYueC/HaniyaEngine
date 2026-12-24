// The less common formats: known here by name, extension and signature, decoded by libraries that are loaded
// when the first such file is read.
#include "FormatModule.hpp"
#include "Readers.hpp"
#include <haniya/base/Paths.hpp>
#include <algorithm>
#include <array>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <span>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

namespace haniya::importers {
namespace {
namespace fs = std::filesystem;
using assets::Kind;
using module::Call;
using module::Problem;
using module::Text;
using module::text;

struct Library {
    module::Run decode{}, scan{};
};

// Stays loaded until the program ends, as the code of its decoders may be running.
Library open(std::string_view name) {
    const auto file = moduleFile(name);
    const auto path = programFolder() / base::pathOf(file);
    std::error_code ignored;
    if (!fs::exists(path, ignored))
        fail(ErrorCode::Unsupported, {}, "this needs " + file + ", which is not beside the program; for a release, add \"" + std::string(name) +
                                             "\" to build.formats of the project");
#ifdef _WIN32
    const auto handle = LoadLibraryW(path.c_str());
    const auto symbol = [&](const char* what) { return reinterpret_cast<void*>(GetProcAddress(handle, what)); };
    const auto why = [] { return "system error " + std::to_string(GetLastError()); };
#else
    const auto handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    const auto symbol = [&](const char* what) { return dlsym(handle, what); };
    const auto why = [] { return std::string(dlerror()); };
#endif
    if (!handle) fail(ErrorCode::Unsupported, {}, file + " cannot be loaded: " + why());
    const auto version = reinterpret_cast<module::Version>(symbol("haniya_format_version"));
    if (!version || version() != module::version) fail(ErrorCode::Unsupported, {}, file + " belongs to another version of the engine");
    return {reinterpret_cast<module::Run>(symbol("haniya_format_decode")), reinterpret_cast<module::Run>(symbol("haniya_format_scan"))};
}

struct Libraries {
    std::mutex lock;
    std::map<std::string, Library, std::less<>> loaded;
    std::set<std::string, std::less<>> used;
    static Libraries& all() {
        static Libraries libraries;
        return libraries;
    }
};
Library library(std::string_view name) {
    auto& [lock, loaded, used] = Libraries::all();
    std::scoped_lock guard(lock);
    used.emplace(name);
    auto it = loaded.find(name);
    if (it == loaded.end()) it = loaded.emplace(name, open(name)).first;
    return it->second;
}

// The other end of a call. Everything it hands over stays here until the call is done.
struct Host {
    const Source* source{};
    const Settings* settings{};
    std::vector<Loss>* losses{};
    std::optional<Error> failed{}, asked{};
    std::vector<std::vector<std::uint8_t>> kept{};
    std::optional<Result<Value>> value{};
    assets::Scan found{};

    static Host& of(void* p) { return *static_cast<Host*>(p); }
    bool refuse(Error error, Problem* out) {
        asked = std::move(error);
        *out = {std::int32_t(asked->code), text(asked->path), text(asked->message)};
        return false;
    }
    static bool file(void* self, Text path, Text* bytes, Problem* problem) {
        auto read = of(self).source->file(path.view());
        if (auto* error = std::get_if<Error>(&read)) return of(self).refuse(std::move(*error), problem);
        *bytes = text(std::get<std::string_view>(read));
        return true;
    }
    static bool image(void* self, Text path, Text bytes, std::uint32_t usage, Text* value, Problem* problem) try {
        auto& host = of(self);
        Settings settings;
        settings.usage = Usage(usage);
        settings.strict = host.settings->strict;
        settings.limit = host.settings->limit;
        const auto& encoded = host.kept.emplace_back(content::encode(Value(
            readEmbedded(*host.source, path.view(), bytes.view(), std::string(path.view()), settings, *host.losses))));
        *value = {reinterpret_cast<const char*>(encoded.data()), encoded.size()};
        return true;
    } catch (Error& error) {
        return of(self).refuse(std::move(error), problem);
    }
    Call call(std::string_view format) {
        Call c{};
        c.format = text(format);
        c.path = text(source->path);
        c.bytes = text(source->bytes);
        c.host = this;
        c.file = file;
        c.image = image;
        c.loss = [](void* self, Text where, Text what) { of(self).losses->push_back({std::string(where.view()), std::string(what.view())}); };
        c.fail = [](void* self, const Problem* p) { of(self).failed = Error{ErrorCode(p->code), std::string(p->where.view()), std::string(p->what.view())}; };
        c.value = [](void* self, Text v) { of(self).value = content::decodeValue({reinterpret_cast<const std::uint8_t*>(v.data), v.size}, {}); };
        c.reference = [](void* self, Text field, Text uri, std::int32_t kind) {
            of(self).found.references.push_back({std::string(field.view()), std::string(uri.view()), Kind(kind)});
        };
        return c;
    }
};

using Matches = bool (*)(std::string_view);
struct Known {
    std::string_view name, module;
    Kind kind;
    std::vector<std::string_view> extensions;
    Matches matches;
    bool scans = false;  // Its files name others.
};

bool starts(std::string_view b, std::string_view with) { return b.starts_with(with); }
// XML whose root element, after comments and declarations, is `name`.
bool root(std::string_view b, std::string_view name) {
    if (starts(b, "\xEF\xBB\xBF")) b.remove_prefix(3);
    for (;;) {
        const auto open = b.find_first_not_of(" \t\r\n");
        if (open == b.npos || b[open] != '<') return false;
        b.remove_prefix(open + 1);
        const bool comment = starts(b, "!--");
        if (!comment && !starts(b, "?") && !starts(b, "!")) {
            const auto end = b.find_first_of(" \t\r\n/>:");
            if (end != b.npos && b[end] == ':') b.remove_prefix(end + 1);  // A namespace.
            return starts(b, name) && b.size() > name.size() && std::string_view(" \t\r\n/>").find(b[name.size()]) != std::string_view::npos;
        }
        const auto close = b.find('>');
        const std::string_view last = comment ? "-->" : b.substr(0, close).find('[') != b.npos ? "]>" : ">";  // A document type may bring declarations in brackets.
        const auto end = b.find(last);
        if (end == b.npos) return false;
        b.remove_prefix(end + last.size());
    }
}

const std::vector<Known>& known() {
    static const std::vector<Known> all{
        {"webp", "webp", Kind::Image, {".webp"}, [](std::string_view b) { return starts(b, "RIFF") && b.size() > 12 && b.substr(8, 4) == "WEBP"; }},
        {"exr", "exr", Kind::Image, {".exr"}, [](std::string_view b) { return starts(b, "\x76\x2F\x31\x01"); }},
        {"svg", "svg", Kind::Image, {".svg"}, [](std::string_view b) { return root(b, "svg"); }, true},
        {"psd", "psd", Kind::Image, {".psd", ".psb"}, [](std::string_view b) { return starts(b, "8BPS"); }},
        {"dds", "textures", Kind::Image, {".dds"}, [](std::string_view b) { return starts(b, "DDS "); }},
        {"ktx", "textures", Kind::Image, {".ktx"}, [](std::string_view b) { return starts(b, "\xABKTX 11\xBB\r\n\x1A\n"); }},
        {"fbx", "fbx", Kind::Model, {".fbx"}, [](std::string_view b) {
            return starts(b, "Kaydara FBX Binary") || starts(b, "; FBX ") || b.substr(0, 4096).find("FBXHeaderExtension:") != b.npos;
        }, true},
        {"dae", "dae", Kind::Model, {".dae"}, [](std::string_view b) {
            if (!starts(b, "\xFF\xFE") && !starts(b, "\xFE\xFF")) return root(b, "COLLADA");
            std::string plain;  // UTF-16; what matters here is ASCII.
            for (const char c : b.substr(2, 8192)) if (c) plain += c;
            return root(plain, "COLLADA");
        }, true},
        {"woff", "fonts", Kind::Font, {".woff"}, [](std::string_view b) { return starts(b, "wOFF"); }},
        {"woff2", "fonts", Kind::Font, {".woff2"}, [](std::string_view b) { return starts(b, "wOF2"); }},
        {"bmfont", "fonts", Kind::Font, {".fnt"}, [](std::string_view b) {
            return starts(b, "BMF") || ((starts(b, "info ") || starts(b, "\xEF\xBB\xBFinfo ")) && b.find("lineHeight=") != b.npos) || (root(b, "font") && b.find("lineHeight=") != b.npos);
        }, true},
        {"ktx2", "textures", Kind::Image, {".ktx2"}, [](std::string_view b) { return starts(b, "\xABKTX 20\xBB\r\n\x1A\n"); }},
    };
    return all;
}

class Remote final : public Decoder {
public:
    explicit Remote(const Known& known) : known_(known) {}
    std::string_view name() const noexcept override { return known_.name; }
    std::uint32_t version() const noexcept override { return 1; }
    Kind kind() const noexcept override { return known_.kind; }
    std::vector<std::string_view> extensions() const override { return known_.extensions; }
    bool matches(std::string_view bytes) const override { return known_.matches(bytes); }

    Result<assets::Scan> scan(std::string_view bytes) const override try {
        if (!known_.matches(bytes)) return Error{ErrorCode::Corrupt, {}, "content is not a " + std::string(known_.name) + " file"};
        if (!known_.scans) return assets::Scan{};
        const Source source{{}, bytes, {}, nullptr};
        Host host{&source};
        const auto call = host.call(known_.name);
        library(known_.module).scan(&call);
        if (host.failed) return *host.failed;
        return std::move(host.found);
    } catch (const Error& error) {
        return error;
    }

    Result<Value> decode(const Source& source, const Settings& settings, std::vector<Loss>& losses) const override try {
        if (!known_.matches(source.bytes)) return Error{ErrorCode::Corrupt, {}, "content is not a " + std::string(known_.name) + " file"};
        Host host{&source, &settings, &losses};
        auto call = host.call(known_.name);
        call.origin = text(settings.origin);
        call.layer = text(settings.layer);
        call.scale = settings.scale;
        call.lightScale = settings.lightScale;
        call.size = settings.size;
        call.usage = std::uint32_t(settings.usage);
        call.face = settings.face;
        call.frames = std::uint32_t(settings.frames);
        call.strict = settings.strict;
        call.lights = settings.lights;
        call.cameras = settings.cameras;
        call.skipMissing = settings.skipMissing;
        call.limit = settings.limit.bytes;
        library(known_.module).decode(&call);
        if (host.failed) return *host.failed;
        return std::move(*host.value);
    } catch (const Error& error) {
        return error;
    }

private:
    const Known& known_;
};
}

fs::path programFolder() {
#ifdef _WIN32
    std::wstring name(32768, L'\0');
    name.resize(GetModuleFileNameW(nullptr, name.data(), DWORD(name.size())));
    return fs::path(name).parent_path();
#else
    std::error_code failed;
    return fs::read_symlink("/proc/self/exe", failed).parent_path();
#endif
}

std::vector<std::string> takeUsedModules() {
    auto& libraries = Libraries::all();
    std::scoped_lock guard(libraries.lock);
    std::vector<std::string> out(libraries.used.begin(), libraries.used.end());
    libraries.used.clear();
    return out;
}

std::string moduleFile(std::string_view name) {
#ifdef _WIN32
    return "formats/" + std::string(name) + ".dll";
#else
    return "formats/" + std::string(name) + ".so";
#endif
}

std::span<const Module> modules() {
    static const auto all = [] {
        std::vector<Module> out;
        for (const auto& format : known()) {
            auto it = std::find_if(out.begin(), out.end(), [&](const Module& m) { return m.name == format.module; });
            if (it == out.end()) it = out.insert(out.end(), {format.module, {}});
            it->formats.push_back(format.name);
        }
        out.push_back({"draco", {"draco"}});  // Meshes inside glTF, not files.
        return out;
    }();
    return all;
}

namespace {
// Calls a module for something that is not a file of its own.
Result<Value> use(std::string_view module, std::string_view reader, std::string_view bytes, std::string_view what, const Settings& settings, std::vector<Loss>& losses) try {
    const Source source{what, bytes, {}, nullptr};
    Host host{&source, &settings, &losses};
    auto call = host.call(reader);
    call.layer = text(what);
    call.limit = settings.limit.bytes;
    library(module).decode(&call);
    if (host.failed) return *host.failed;
    return std::move(*host.value);
} catch (const Error& error) {
    return error;
}
Result<ImageAsset> repack(const ImageAsset& image, std::string_view reader, std::string_view as, std::vector<Loss>& losses) {
    const auto encoded = content::encode(Value(image));
    auto made = use("textures", reader, {reinterpret_cast<const char*>(encoded.data()), encoded.size()}, as, {}, losses);
    if (auto* error = std::get_if<Error>(&made)) return std::move(*error);
    return std::get<ImageAsset>(std::get<Value>(std::move(made)));
}
}
Result<ImageAsset> compress(const ImageAsset& image, std::string_view as, std::vector<Loss>& losses) { return repack(image, "compress", as, losses); }
Result<ImageAsset> uncompress(const ImageAsset& image) {
    std::vector<Loss> none;
    return repack(image, "uncompress", {}, none);
}
Result<render::MeshData> unpackMesh(std::string_view bytes, std::string_view wanted, const Settings& settings) {
    std::vector<Loss> none;
    auto made = use("draco", "mesh", bytes, wanted, settings, none);
    if (auto* error = std::get_if<Error>(&made)) return std::move(*error);
    return std::move(std::get<ModelAsset>(std::get<Value>(made)).meshes.at(0).data);
}

void addModules(assets::Importers& table) {
    for (const auto& format : known()) (void)table.add(std::make_unique<Remote>(format));
}
}
