#include "Staging.hpp"
#include <haniya/script/Events.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace haniya::extensions {
namespace {

bool mapPhase(uint32_t p, world::Phase& out) {
    switch (p) {
    case HANIYA_PHASE_BEGIN: out = world::Phase::Begin; return true;
    case HANIYA_PHASE_PRE_GAME: out = world::Phase::PreGame; return true;
    case HANIYA_PHASE_PHYSICS: out = world::Phase::Physics; return true;
    case HANIYA_PHASE_POST_GAME: out = world::Phase::PostGame; return true;
    case HANIYA_PHASE_PUBLISH: out = world::Phase::Publish; return true;
    default: return false;
    }
}

int32_t give(const Result<script::ColumnView>& found, HaniyaMutBufferView* out, HaniyaExtError* err) {
    if (const auto* error = std::get_if<Error>(&found)) return refuse(err, codeOf(error->code), error->path + ": " + error->message);
    const auto& view = std::get<script::ColumnView>(found);
    *out = {view.data, view.count, static_cast<uint32_t>(view.dtype), 0};
    return HANIYA_EXT_OK;
}

}  // namespace

int32_t refuse(HaniyaExtError* err, int32_t code, std::string_view message) {
    if (!err) return code;
    err->code = code;
    if (err->message && err->capacity > 0) {
        const std::size_t n = std::min(message.size(), static_cast<std::size_t>(err->capacity - 1));
        std::memcpy(err->message, message.data(), n);
        err->message[n] = '\0';
    }
    return code;
}

int32_t codeOf(ErrorCode code) {
    switch (code) {
    case ErrorCode::InvalidValue: return HANIYA_EXT_INVALID_VALUE;
    case ErrorCode::OutOfRange: return HANIYA_EXT_OUT_OF_RANGE;
    case ErrorCode::MissingInput: case ErrorCode::MissingComponent: return HANIYA_EXT_MISSING;
    case ErrorCode::Unsupported: return HANIYA_EXT_UNSUPPORTED;
    case ErrorCode::Conflict: return HANIYA_EXT_CONFLICT;
    case ErrorCode::Undeclared: return HANIYA_EXT_UNDECLARED;
    default: return HANIYA_EXT_ERROR;
    }
}

bool plainName(const char* text) { return text && *text && !std::strpbrk(text, "\r\n"); }

HaniyaHostApi Staging::api() {
    return {HANIYA_EXT_ABI_VERSION, sizeof(HaniyaHostApi), registerFunction, registerOperator, registerSystem, registerImporter,
            registerGpuOperator, registerEvent, [](void*, int32_t, const char* text) { if (text) std::fprintf(stderr, "[ext] %s\n", text); }, this};
}

int32_t registerFunction(void* host, const HaniyaTsFnDesc* desc, HaniyaExtError* err) {
    auto& self = *static_cast<Staging*>(host);
    if (!desc || desc->struct_size < sizeof(HaniyaTsFnDesc) || !plainName(desc->name) || !desc->fn ||
        (desc->dts_sig && std::strpbrk(desc->dts_sig, "\r\n;")))
        return refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid HaniyaTsFnDesc");
    const std::string name = desc->name;
    for (const auto& f : self.services->nativeFunctions)
        if (f.name == name) return refuse(err, HANIYA_EXT_CONFLICT, "duplicate TS function: " + name);
    for (const auto& f : self.functions)
        if (f.name == name) return refuse(err, HANIYA_EXT_CONFLICT, "duplicate TS function: " + name);

    const HaniyaTsNativeFn fnPtr = desc->fn;
    void* user = desc->user;
    script::NativeFunction nf;
    nf.name = name;
    nf.dtsSig = desc->dts_sig ? desc->dts_sig : "";
    nf.invoke = [fnPtr, user, name](std::span<const script::NativeValue> args) -> Result<script::NativeValue> {
        std::vector<HaniyaValue> cArgs(args.size());
        for (std::size_t i = 0; i < args.size(); ++i) {
            const auto& a = args[i];
            auto& ca = cArgs[i];
            ca = {};
            switch (a.kind) {
            case script::NativeValue::Kind::None: ca.kind = HANIYA_ARG_NONE; break;
            case script::NativeValue::Kind::F64: ca.kind = HANIYA_ARG_F64; ca.as.f64 = a.f64; break;
            case script::NativeValue::Kind::Bool: ca.kind = HANIYA_ARG_BOOL; ca.as.b = a.b ? 1u : 0u; break;
            case script::NativeValue::Kind::String:
                ca.kind = HANIYA_ARG_STRING; ca.as.str.ptr = a.str.data(); ca.as.str.len = a.str.size(); break;
            case script::NativeValue::Kind::U64: ca.kind = HANIYA_ARG_U64; ca.as.u64 = a.u64; break;
            case script::NativeValue::Kind::Buffer:
                if (a.buf.writable) {
                    ca.kind = HANIYA_ARG_MUT_BUFFER;
                    ca.as.mut_buf = {a.buf.data, a.buf.count, static_cast<uint32_t>(a.buf.dtype), 0};
                } else {
                    ca.kind = HANIYA_ARG_BUFFER;
                    ca.as.buf = {a.buf.data, a.buf.count, static_cast<uint32_t>(a.buf.dtype), 0};
                }
                break;
            }
        }
        HaniyaValue out{};
        ErrorText text;
        const int32_t rc = fnPtr(user, cArgs.empty() ? nullptr : cArgs.data(),
                                 static_cast<uint32_t>(cArgs.size()), &out, &text.raw);
        if (rc != HANIYA_EXT_OK) return text.as(rc, "ext." + name);
        script::NativeValue ret;
        switch (out.kind) {
        case HANIYA_ARG_NONE: ret.kind = script::NativeValue::Kind::None; break;
        case HANIYA_ARG_F64:
            if (!std::isfinite(out.as.f64))
                return Error{ErrorCode::InvalidValue, "ext." + name, "extension returned non-finite number"};
            ret.kind = script::NativeValue::Kind::F64; ret.f64 = out.as.f64; break;
        case HANIYA_ARG_BOOL: ret.kind = script::NativeValue::Kind::Bool; ret.b = out.as.b != 0; break;
        case HANIYA_ARG_STRING:
            ret.kind = script::NativeValue::Kind::String;
            if (out.as.str.ptr && out.as.str.len) ret.str.assign(out.as.str.ptr, out.as.str.len);
            break;
        case HANIYA_ARG_U64: ret.kind = script::NativeValue::Kind::U64; ret.u64 = out.as.u64; break;
        case HANIYA_ARG_BUFFER:
        case HANIYA_ARG_MUT_BUFFER: {
            // The two views have the same layout.
            const auto& b = out.as.buf;
            if (b.dtype > HANIYA_DTYPE_U64 || (b.count && !b.data))
                return Error{ErrorCode::InvalidValue, "ext." + name, "returned a buffer without data or with an unknown type"};
            ret.kind = script::NativeValue::Kind::Buffer;
            ret.buf = {const_cast<void*>(b.data), b.count, static_cast<script::NativeDType>(b.dtype), false};
            break;
        }
        default:
            return Error{ErrorCode::Unsupported, "ext." + name, "unsupported native return value kind"};
        }
        return ret;
    };
    self.functions.push_back(std::move(nf));
    return HANIYA_EXT_OK;
}

int32_t registerSystem(void* host, const HaniyaSystemDesc* desc, HaniyaExtError* err) {
    auto& self = *static_cast<Staging*>(host);
    world::Phase phase{};
    if (!desc || desc->struct_size < sizeof(HaniyaSystemDesc) || !plainName(desc->name) || !desc->run || !mapPhase(desc->phase, phase))
        return refuse(err, HANIYA_EXT_INVALID_VALUE, "invalid HaniyaSystemDesc");
    world::System sys;
    sys.name = desc->name;
    if (std::any_of(self.systems.begin(), self.systems.end(),
                    [&](const world::System& s) { return s.name == sys.name; })) {
        return refuse(err, HANIYA_EXT_CONFLICT, "system already registered: " + sys.name);
    }
    sys.phase = phase;
    auto copyList = [](const char* const* arr, uint32_t n, std::vector<std::string>& dst) {
        for (uint32_t i = 0; i < n; ++i) if (arr && arr[i]) dst.emplace_back(arr[i]);
    };
    copyList(desc->reads, desc->read_count, sys.reads);
    copyList(desc->writes, desc->write_count, sys.writes);
    copyList(desc->after, desc->after_count, sys.after);
    copyList(desc->before, desc->before_count, sys.before);
    const HaniyaSystemRunFn runPtr = desc->run;
    void* user = desc->user;
    ExtensionManager::Impl* mgr = self.manager;
    const std::string sysName = sys.name;
    sys.run = [runPtr, user, mgr, sysName](world::StepContext& step) -> Status {
        struct SysEnv {
            world::StepContext* step;
            ExtensionManager::Impl* mgr;
        } env{&step, mgr};
        HaniyaSystemCtx cCtx{};
        cCtx.struct_size = sizeof(HaniyaSystemCtx);
        cCtx.tick = step.tick().value;
        cCtx.dt = step.dt();
        cCtx.entity_count = static_cast<uint32_t>(step.view().size());
        cCtx.ctx = &env;
        cCtx.set_metric = [](void* c, const char* name, double value) -> int32_t {
            auto* e = static_cast<SysEnv*>(c);
            if (!e || !name || !std::isfinite(value)) return HANIYA_EXT_INVALID_VALUE;
            e->mgr->metrics[name] = value;
            return HANIYA_EXT_OK;
        };
        cCtx.query_column = [](void* c, const char* comp, const char* field, uint32_t write,
                               HaniyaMutBufferView* outCol, HaniyaExtError* eBuf) -> int32_t {
            auto* e = static_cast<SysEnv*>(c);
            if (!e || !comp || !field || !outCol) return refuse(eBuf, HANIYA_EXT_INVALID_VALUE, "invalid query_column arguments");
            return give(script::Host::columnOf(*e->step, comp, field, write != 0), outCol, eBuf);
        };
        cCtx.query = [](void* c, const char* const* components, uint32_t count, HaniyaBatchFn run, void* data,
                        HaniyaExtError* eBuf) -> int32_t {
            auto* e = static_cast<SysEnv*>(c);
            if (!e || !components || !run) return refuse(eBuf, HANIYA_EXT_INVALID_VALUE, "invalid query arguments");
            if (!e->mgr->host) return refuse(eBuf, HANIYA_EXT_UNSUPPORTED, "queries need a running script host");
            int32_t own = HANIYA_EXT_OK;  // What run returned; its message is already in eBuf.
            const auto error = e->mgr->host->query(*e->step, {components, components + count}, [&](const script::NativeBatch& batch) -> Status {
                HaniyaBatch view{};
                view.struct_size = sizeof(view);
                view.count = static_cast<uint32_t>(batch.entities.size());
                view.entities = batch.entities.data();
                view.ctx = const_cast<script::NativeBatch*>(&batch);
                view.column = [](void* b, const char* comp, const char* field, HaniyaMutBufferView* out, HaniyaExtError* err2) -> int32_t {
                    if (!comp || !field || !out) return refuse(err2, HANIYA_EXT_INVALID_VALUE, "invalid column arguments");
                    return give(static_cast<const script::NativeBatch*>(b)->column(comp, field), out, err2);
                };
                own = run(data, &view, eBuf);
                return own == HANIYA_EXT_OK ? Status{} : Status{Error{ErrorCode::Script, "query", "stopped"}};
            });
            return own != HANIYA_EXT_OK ? own : error ? refuse(eBuf, codeOf(error->code), error->path + ": " + error->message) : HANIYA_EXT_OK;
        };
        cCtx.emit = [](void* c, const char* event, const HaniyaNamedValue* fields, uint32_t count, HaniyaExtError* eBuf) -> int32_t {
            return emitEvent(*static_cast<SysEnv*>(c)->step, event, fields, count, eBuf);
        };
        cCtx.events = [](void* c, const char* event, HaniyaEventFn run, void* data, HaniyaExtError* eBuf) -> int32_t {
            return readEvents(*static_cast<SysEnv*>(c)->step, event, run, data, eBuf);
        };
        ErrorText text;
        const int32_t rc = runPtr(user, &cCtx, &text.raw);
        if (rc != HANIYA_EXT_OK) return text.as(rc, sysName);
        return {};
    };
    self.systems.push_back(std::move(sys));
    return HANIYA_EXT_OK;
}

ExtensionManager::ExtensionManager() : impl_(std::make_unique<Impl>()) {}
ExtensionManager::~ExtensionManager() { unloadAll(); }

void ExtensionManager::unloadAll() {
    if (!impl_) return;
    for (auto it = impl_->records.rbegin(); it != impl_->records.rend(); ++it) {
        if (it->unregisterFn) it->unregisterFn(it->state);
        it->lib.close();
    }
    impl_->records.clear();
    impl_->infos.clear();
}

const std::vector<ExtensionInfo>& ExtensionManager::loaded() const noexcept { return impl_->infos; }
void ExtensionManager::attach(script::Host& host) { impl_->host = &host; }
std::map<std::string, double> ExtensionManager::metrics() const { return impl_->metrics; }

Status ExtensionManager::load(const std::filesystem::path& projectRoot, std::string_view relPath,
                              world::Simulation& simulation, content::Registry& registry,
                              assets::Importers& importers, script::Services& services) {
    if (simulation.started())
        return Error{ErrorCode::Locked, std::string(relPath), "cannot load extensions after simulation has started"};
    auto libRes = DynamicLib::open(projectRoot, relPath);
    if (auto* err = std::get_if<Error>(&libRes)) return *err;
    DynamicLib lib = std::get<DynamicLib>(std::move(libRes));

    // Asked first: nothing else can be called safely when the two sides disagree about the structs.
    const auto abiSym = reinterpret_cast<HaniyaExtensionAbiFn>(lib.symbol("haniya_extension_abi"));
    const auto regSym = reinterpret_cast<HaniyaExtensionRegisterFn>(lib.symbol("haniya_extension_register"));
    if (!regSym)
        return Error{ErrorCode::MissingInput, std::string(relPath), "missing required symbol 'haniya_extension_register'"};
    if (const auto version = abiSym ? abiSym() : 1u; version != HANIYA_EXT_ABI_VERSION)
        return Error{ErrorCode::Unsupported, std::string(relPath),
                     "built for extension ABI " + (abiSym ? std::to_string(version) : std::string("1 or without haniya_extension_abi")) +
                         ", but this engine has ABI " + std::to_string(HANIYA_EXT_ABI_VERSION) +
                         "; rebuild the extension with the haniya/ext.hpp of this engine"};
    auto unregSym = reinterpret_cast<HaniyaExtensionUnregisterFn>(lib.symbol("haniya_extension_unregister"));

    Staging staging;
    staging.manager = impl_.get();
    staging.path = std::string(relPath);
    staging.registry = &registry;
    staging.services = &services;
    staging.importers = &importers;
    const auto hostApi = staging.api();
    HaniyaExtensionDesc desc{};
    ErrorText text;
    const int32_t rc = regSym(&hostApi, &desc, &text.raw);
    bool registered = false;
    auto cleanupOnFail = [&] {
        if (registered && unregSym) unregSym(desc.state);
        lib.close();
    };
    if (rc != HANIYA_EXT_OK) {
        auto error = text.as(rc, relPath);
        cleanupOnFail();
        return error;
    }
    if (desc.struct_size < sizeof(HaniyaExtensionDesc)) {
        cleanupOnFail();
        return Error{ErrorCode::InvalidValue, std::string(relPath),
                     "extension HaniyaExtensionDesc.struct_size too small"};
    }
    registered = true;
    if (!desc.name || !*desc.name) {
        cleanupOnFail();
        return Error{ErrorCode::InvalidValue, std::string(relPath), "extension name is empty"};
    }

    ExtensionInfo info;
    info.name = desc.name;
    info.version = desc.version ? desc.version : "";
    info.license = desc.license ? desc.license : "";
    info.path = std::string(relPath);
    info.file = lib.file;
    info.digest = lib.digest;
    for (const auto& s : staging.systems) info.systems.push_back(s.name);
    for (auto& event : staging.events) {
        info.events.push_back(event.name);
        if (auto err = script::declareEvent(simulation, event.name, std::move(event.fields))) { cleanupOnFail(); return err; }
    }

    // Only events and systems can still fail; registering checked everything else.
    if (!staging.systems.empty())
        if (auto err = simulation.addSystems(std::move(staging.systems))) { cleanupOnFail(); return err; }
    for (auto& [name, op] : staging.operators) {
        info.operators.push_back(name);
        if (auto err = registry.add(name, std::move(op))) { cleanupOnFail(); return err; }
    }
    for (auto& format : staging.formats) {
        info.importers.emplace_back(format->name());
        (void)importers.add(std::move(format));
    }
    for (auto& fn : staging.functions) {
        info.functions.push_back(fn.name);
        services.nativeFunctions.push_back(std::move(fn));
    }
    for (auto& shader : staging.shaders) {
        info.gpuOperators.push_back(shader.name);
        services.gpuOperators.push_back(std::move(shader));
    }
    services.extraBindings.push_back({"extension", info.name, info.digest});

    impl_->infos.push_back(info);
    impl_->records.push_back({std::move(lib), unregSym, desc.state, std::move(info)});
    return {};
}

}  // namespace haniya::extensions
