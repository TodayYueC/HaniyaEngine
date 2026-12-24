#include "ShaderBytes.hpp"
#include <haniya/base/Sha256.hpp>
#include <haniya/gpu/Shaders.hpp>

#include <slang.h>
#include <slang-com-ptr.h>

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstring>
#include <mutex>

namespace haniya::gpu {
namespace {
using base::Error;
using base::ErrorCode;

bool digits(std::string_view s) {
    return !s.empty() && s.find_first_not_of("0123456789") == std::string_view::npos;
}

std::uint32_t number(std::string_view s) {
    std::uint32_t value = 0;
    std::from_chars(s.data(), s.data() + s.size(), value);
    return value;
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == ' '))
        s.remove_suffix(1);
    return s;
}

SlangStage toSlang(Stage s) {
    switch (s) {
    case Stage::Vertex: return SLANG_STAGE_VERTEX;
    case Stage::Fragment: return SLANG_STAGE_FRAGMENT;
    case Stage::Compute: return SLANG_STAGE_COMPUTE;
    }
    return SLANG_STAGE_NONE;
}

std::string text(slang::IBlob* blob) {
    if (!blob)
        return {};
    return std::string(static_cast<const char*>(blob->getBufferPointer()), blob->getBufferSize());
}

// OpKill, OpTerminateInvocation or OpDemoteToHelperInvocation anywhere in the module.
bool mayDiscard(const std::vector<std::uint32_t>& words) {
    constexpr std::uint32_t header = 5, kill = 252, terminateInvocation = 4416, demoteToHelper = 5380;
    for (std::size_t i = header; i < words.size(); i += std::max(1u, words[i] >> 16))
        if (const auto op = words[i] & 0xffffu; op == kill || op == terminateInvocation || op == demoteToHelper)
            return true;
    return false;
}

// The first OpEntryPoint name in a SPIR-V module.
std::string entryName(const std::vector<std::uint32_t>& words) {
    for (std::size_t i = 5; i < words.size();) {
        std::uint32_t count = words[i] >> 16, op = words[i] & 0xffff;
        if (count == 0 || i + count > words.size())
            break;
        if (op == 15 && count > 3)
            return std::string(reinterpret_cast<const char*>(&words[i + 3]),
                               strnlen(reinterpret_cast<const char*>(&words[i + 3]), (count - 3) * 4));
        i += count;
    }
    return {};
}
}

namespace {
// "file:line:col" or "file:line" after a "-->" marker of the current Slang format.
bool location(std::string_view text, Diagnostic& d) {
    auto last = text.rfind(':');
    if (last == std::string_view::npos)
        return false;
    auto before = text.rfind(':', last - 1);
    if (before != std::string_view::npos && digits(text.substr(before + 1, last - before - 1)) && digits(text.substr(last + 1))) {
        d.file = std::string(text.substr(0, before));
        d.line = number(text.substr(before + 1, last - before - 1));
        d.column = number(text.substr(last + 1));
        return true;
    }
    if (digits(text.substr(last + 1))) {
        d.file = std::string(text.substr(0, last));
        d.line = number(text.substr(last + 1));
        return true;
    }
    return false;
}

std::string_view strip(std::string_view s) {
    while (!s.empty() && s.front() == ' ')
        s.remove_prefix(1);
    return trim(s);
}

// "[fatal ](error|warning|note)[E123]: message" of the current Slang format.
bool header(std::string_view line, Diagnostic& d, bool& note) {
    std::string_view rest = line;
    if (rest.starts_with("fatal "))
        rest.remove_prefix(6);
    std::string_view kind;
    for (std::string_view k : {"error", "warning", "note"})
        if (rest.starts_with(k) && rest.size() > k.size() && (rest[k.size()] == '[' || rest[k.size()] == ':')) {
            kind = k;
            break;
        }
    if (kind.empty())
        return false;
    rest.remove_prefix(kind.size());
    if (rest.front() == '[') {
        auto close = rest.find(']');
        if (close == std::string_view::npos)
            return false;
        std::string_view code = rest.substr(1, close - 1);
        if (!code.empty() && code.front() == 'E')
            code.remove_prefix(1);
        d.code = std::string(code);
        rest.remove_prefix(close + 1);
    }
    if (!rest.starts_with(":"))
        return false;
    d.message = std::string(strip(rest.substr(1)));
    d.error = kind == "error";
    note = kind == "note";
    return true;
}
}

std::vector<Diagnostic> parseDiagnostics(std::string_view all) {
    std::vector<Diagnostic> out;
    bool attached = false;  // the last header was a note folded into the previous diagnostic
    while (!all.empty()) {
        auto end = all.find('\n');
        std::string_view line = trim(all.substr(0, end));
        all = end == std::string_view::npos ? std::string_view{} : all.substr(end + 1);
        std::string_view bare = strip(line);
        if (bare.empty() || bare == "|" || bare == "--'")
            continue;
        if (bare.starts_with("abort compilation:"))
            continue;
        Diagnostic d;
        bool note = false;
        if (header(line, d, note)) {
            if (note && !out.empty()) {
                out.back().message += "\n" + std::string(line);
                attached = true;
            } else {
                out.push_back(std::move(d));
                attached = false;
            }
            continue;
        }
        if (bare.starts_with("--> ")) {
            Diagnostic where;
            if (!attached && !out.empty() && out.back().line == 0 && location(strip(bare.substr(4)), where)) {
                out.back().file = where.file;
                out.back().line = where.line;
                out.back().column = where.column;
            } else if (!out.empty()) {
                out.back().message += "\n" + std::string(bare);
            }
            continue;
        }
        // file(line[,col]): (error|warning|note) N: message — the older Slang format.
        auto close = line.find("): ");
        auto open = close == std::string_view::npos ? std::string_view::npos : line.rfind('(', close);
        if (open != std::string_view::npos) {
            std::string_view where = line.substr(open + 1, close - open - 1);
            std::string_view rest = line.substr(close + 3);
            auto comma = where.find(',');
            std::string_view lineText = where.substr(0, comma);
            std::string_view columnText = comma == std::string_view::npos ? std::string_view{} : strip(where.substr(comma + 1));
            bool error = rest.starts_with("error"), warning = rest.starts_with("warning"), isNote = rest.starts_with("note");
            if (digits(lineText) && (columnText.empty() || digits(columnText)) && (error || warning || isNote)) {
                d.file = std::string(line.substr(0, open));
                d.line = number(lineText);
                d.column = columnText.empty() ? 0 : number(columnText);
                d.error = error;
                rest.remove_prefix(error ? 5 : warning ? 7 : 4);
                rest = strip(rest);
                auto colon = rest.find(": ");
                if (colon != std::string_view::npos && digits(rest.substr(0, colon))) {
                    d.code = std::string(rest.substr(0, colon));
                    rest.remove_prefix(colon + 2);
                } else if (!rest.empty() && rest.front() == ':') {
                    rest = strip(rest.substr(1));
                }
                d.message = std::string(rest);
                if (isNote && !out.empty()) {
                    out.back().message += "\n" + std::string(line);
                } else {
                    out.push_back(std::move(d));
                }
                attached = isNote;
                continue;
            }
        }
        if (!out.empty())
            out.back().message += "\n" + std::string(line);
        else
            out.push_back(Diagnostic{{}, 0, 0, line.find("error") != std::string_view::npos, {}, std::string(line)});
    }
    return out;
}

namespace {
// What Slang asks for goes to the host, so that no file is read behind its back.
class HostFiles final : public ISlangFileSystem {
public:
    SLANG_NO_THROW SlangResult SLANG_MCALL queryInterface(const SlangUUID& id, void** out) override {
        *out = id == ISlangUnknown::getTypeGuid() || id == ISlangCastable::getTypeGuid() || id == ISlangFileSystem::getTypeGuid() ? this : nullptr;
        return *out ? SLANG_OK : SLANG_E_NO_INTERFACE;
    }
    SLANG_NO_THROW uint32_t SLANG_MCALL addRef() override { return 1; }  // Lives as long as the compiler.
    SLANG_NO_THROW uint32_t SLANG_MCALL release() override { return 1; }
    SLANG_NO_THROW void* SLANG_MCALL castAs(const SlangUUID& id) override {
        return id == ISlangFileSystem::getTypeGuid() ? this : nullptr;
    }
    SLANG_NO_THROW SlangResult SLANG_MCALL loadFile(const char* path, ISlangBlob** out) override {
        const auto& text = asked[path] = find(path);
        if (!text) return SLANG_E_NOT_FOUND;
        *out = slang_createBlob(text->data(), text->size());
        return *out ? SLANG_OK : SLANG_E_OUT_OF_MEMORY;
    }
    std::optional<std::string> find(const std::string& path) const {
        if (const auto known = library.find(path); known != library.end()) return known->second;
        if (!files) return {};
        auto text = files(path);
        if (auto* found = std::get_if<std::string>(&text)) return std::move(*found);
        return {};
    }
    ShaderFiles files;
    std::map<std::string, std::string, std::less<>> library;
    std::map<std::string, std::optional<std::string>> asked;  // In this compilation; without a text where nothing was found.
};
}  // namespace

struct ShaderCompiler::Impl {
    HostFiles files;
    Slang::ComPtr<slang::IGlobalSession> global;
    std::vector<Diagnostic> diagnostics;
    ShaderCache cache;
    std::mutex lock;
};

ShaderCompiler::ShaderCompiler(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ShaderCompiler::~ShaderCompiler() = default;
const std::vector<Diagnostic>& ShaderCompiler::diagnostics() const noexcept { return impl_->diagnostics; }

void ShaderCompiler::setFiles(ShaderFiles files) {
    std::scoped_lock guard(impl_->lock);
    impl_->files.files = std::move(files);
}

void ShaderCompiler::setLibrary(std::map<std::string, std::string, std::less<>> files) {
    std::scoped_lock guard(impl_->lock);
    impl_->files.library = std::move(files);
}

void ShaderCompiler::setCache(ShaderCache cache) {
    std::scoped_lock guard(impl_->lock);
    impl_->cache = std::move(cache);
}

std::string ShaderCompiler::version() const {
    const char* v = impl_->global->getBuildTagString();
    return v ? v : "";
}

base::Result<std::unique_ptr<ShaderCompiler>> ShaderCompiler::create() {
    auto impl = std::make_unique<Impl>();
    if (SLANG_FAILED(slang::createGlobalSession(impl->global.writeRef())) || !impl->global)
        return Error{ErrorCode::GpuUnavailable, "shader.compiler", "the Slang compiler library could not be started"};
    // Slang loads slang-glslang with the first shader. That library must be loaded and unloaded by the same thread: when
    // it was loaded by a worker, the program crashes as it exits. Asking for it loads it here.
    if (SLANG_FAILED(impl->global->checkPassThroughSupport(SLANG_PASS_THROUGH_SPIRV_OPT)))
        return Error{ErrorCode::GpuUnavailable, "shader.compiler", "the slang-glslang library that belongs to Slang could not be loaded"};
    return std::unique_ptr<ShaderCompiler>(new ShaderCompiler(std::move(impl)));
}

base::Result<CompiledShader> ShaderCompiler::compile(std::string_view source, std::string_view path, const std::vector<EntryPoint>& entries) {
    std::scoped_lock guard(impl_->lock);
    impl_->diagnostics.clear();
    impl_->files.asked.clear();
    const std::string file(path.empty() ? "shader.slang" : path);
    if (entries.empty())
        return Error{ErrorCode::InvalidValue, file, "no entry points requested"};
    if (!impl_->cache.find) return translate(source, file, entries);

    std::string all = "1";  // Counts what translate and encode do otherwise than before.
    const auto add = [&](std::string_view part) { all += std::to_string(part.size()) + ":" + std::string(part); };
    add(version());
    add(file);
    for (const auto& entry : entries) add(entry.name), add(std::to_string(int(entry.stage)));
    for (const auto& [name, text] : impl_->files.library) add(name), add(text);
    add(source);
    const auto recipe = base::sha256(all);
    const auto digest = [](const std::optional<std::string>& text) { return text ? base::sha256(*text) : std::string("absent"); };
    if (const auto kept = impl_->cache.find(recipe, [&](const std::string& name) { return digest(impl_->files.find(name)); })) {
        auto out = detail::decode(*kept);
        for (auto& [name, text] : out.files) text = impl_->files.find(name).value();
        impl_->diagnostics = out.warnings;
        return out;
    }
    auto made = translate(source, file, entries);
    if (const auto* out = std::get_if<CompiledShader>(&made)) {
        std::map<std::string, std::string> files;
        for (const auto& [name, text] : impl_->files.asked) files[name] = digest(text);
        impl_->cache.keep(recipe, files, detail::encode(*out));
    }
    return made;
}

base::Result<CompiledShader> ShaderCompiler::translate(std::string_view source, const std::string& file, const std::vector<EntryPoint>& entries) {
    slang::TargetDesc target{};
    target.format = SLANG_SPIRV;
    target.profile = impl_->global->findProfile("spirv_1_6");
    slang::CompilerOptionEntry options[2]{};
    options[0].name = slang::CompilerOptionName::VulkanUseEntryPointName;
    options[0].value.kind = slang::CompilerOptionValueKind::Int;
    options[0].value.intValue0 = 1;
    options[1].name = slang::CompilerOptionName::EmitSpirvDirectly;
    options[1].value.kind = slang::CompilerOptionValueKind::Int;
    options[1].value.intValue0 = 1;
    target.compilerOptionEntries = options;
    target.compilerOptionEntryCount = 2;
    slang::SessionDesc desc{};
    desc.targets = &target;
    desc.targetCount = 1;
    desc.fileSystem = &impl_->files;
    desc.defaultMatrixLayoutMode = SLANG_MATRIX_LAYOUT_COLUMN_MAJOR;
    Slang::ComPtr<slang::ISession> session;
    if (SLANG_FAILED(impl_->global->createSession(desc, session.writeRef())))
        return Error{ErrorCode::GpuFailure, file, "could not create a Slang session"};

    std::string all;
    auto collect = [&](slang::IBlob* blob) { all += text(blob); };
    auto fail = [&](std::string fallback) -> Error {
        impl_->diagnostics = parseDiagnostics(all);
        for (auto& d : impl_->diagnostics)
            if (d.error)
                return Error{ErrorCode::ShaderCompile,
                             (d.file.empty() ? file : d.file) + ":" + std::to_string(d.line) + ":" + std::to_string(d.column),
                             d.message};
        return Error{ErrorCode::ShaderCompile, file, all.empty() ? std::move(fallback) : all};
    };

    std::string source0(source);
    std::string moduleName = file;
    for (char& c : moduleName)
        if (!std::isalnum(static_cast<unsigned char>(c)))
            c = '_';
    Slang::ComPtr<slang::IBlob> diag;
    slang::IModule* module = session->loadModuleFromSourceString(moduleName.c_str(), file.c_str(), source0.c_str(), diag.writeRef());
    collect(diag);
    if (!module)
        return fail("module did not compile");

    std::vector<Slang::ComPtr<slang::IEntryPoint>> points(entries.size());
    std::vector<slang::IComponentType*> components{module};
    for (std::size_t i = 0; i < entries.size(); ++i) {
        Slang::ComPtr<slang::IBlob> d;
        if (SLANG_FAILED(module->findAndCheckEntryPoint(entries[i].name.c_str(), toSlang(entries[i].stage), points[i].writeRef(), d.writeRef())) ||
            !points[i]) {
            collect(d);
            impl_->diagnostics = parseDiagnostics(all);
            std::string detail;
            std::string loc = file;
            for (auto& diagnostic : impl_->diagnostics)
                if (diagnostic.error && detail.empty()) {
                    detail = diagnostic.message;
                    if (diagnostic.line > 0)
                        loc = (diagnostic.file.empty() ? file : diagnostic.file) + ":" +
                              std::to_string(diagnostic.line) + ":" + std::to_string(diagnostic.column);
                }
            return Error{ErrorCode::ShaderCompile, std::move(loc),
                         "entry point '" + entries[i].name + "' was not found or has the wrong signature" +
                             (detail.empty() ? std::string() : " (" + detail + ")")};
        }
        collect(d);
        components.push_back(points[i]);
    }
    Slang::ComPtr<slang::IComponentType> composite, linked;
    Slang::ComPtr<slang::IBlob> d1, d2;
    if (SLANG_FAILED(session->createCompositeComponentType(components.data(), static_cast<SlangInt>(components.size()), composite.writeRef(), d1.writeRef()))) {
        collect(d1);
        return fail("composition failed");
    }
    collect(d1);
    if (SLANG_FAILED(composite->link(linked.writeRef(), d2.writeRef()))) {
        collect(d2);
        return fail("linking failed");
    }
    collect(d2);

    CompiledShader out;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        Slang::ComPtr<slang::IBlob> code, d;
        if (SLANG_FAILED(linked->getEntryPointCode(static_cast<SlangInt>(i), 0, code.writeRef(), d.writeRef())) || !code) {
            collect(d);
            return fail("code generation failed for '" + entries[i].name + "'");
        }
        collect(d);
        CompiledEntry entry;
        entry.stage = entries[i].stage;
        entry.spirv.resize(code->getBufferSize() / 4);
        std::memcpy(entry.spirv.data(), code->getBufferPointer(), entry.spirv.size() * 4);
        entry.name = entryName(entry.spirv);
        if (entry.name.empty())
            entry.name = entries[i].name;
        entry.discards = entry.stage == Stage::Fragment && mayDiscard(entry.spirv);
        out.entries.push_back(std::move(entry));
    }
    impl_->diagnostics = parseDiagnostics(all);
    for (auto& diagnostic : impl_->diagnostics)
        if (!diagnostic.error)
            out.warnings.push_back(diagnostic);
    for (auto& [name, text] : impl_->files.asked)
        if (text) out.files[name] = *text;
    return out;
}
}
