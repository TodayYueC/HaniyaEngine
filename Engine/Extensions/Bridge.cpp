#include "Internal.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace haniya::extensions {
namespace {

bool hasForbiddenChar(std::string_view s, bool rejectSemi) {
    for (char c : s) {
        if (c == '\r' || c == '\n' || (rejectSemi && c == ';')) return true;
    }
    return false;
}

void setErrBuf(HaniyaExtError* err, int32_t code, std::string_view msg) {
    if (!err) return;
    err->code = code;
    if (err->message && err->capacity > 0) {
        const std::size_t n = std::min(msg.size(), static_cast<std::size_t>(err->capacity - 1));
        std::memcpy(err->message, msg.data(), n);
        err->message[n] = '\0';
    }
}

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

struct StagingHost {
    ExtensionManager::Impl* manager{};
    std::string extPath;
    std::vector<script::NativeFunction> functions;
    std::vector<std::pair<std::string, content::Operator>> operators;
    std::vector<world::System> systems;
    std::vector<std::string> fnNames, opNames, sysNames;
    const content::Registry* existingRegistry{};
    const script::Services* existingServices{};

    static int32_t regTsFn(void* host, const HaniyaTsFnDesc* desc, HaniyaExtError* err) {
        auto* self = static_cast<StagingHost*>(host);
        if (!self || !desc || desc->struct_size < sizeof(HaniyaTsFnDesc) || !desc->name || !*desc->name || !desc->fn ||
            hasForbiddenChar(desc->name, false) || (desc->dts_sig && hasForbiddenChar(desc->dts_sig, true))) {
            setErrBuf(err, HANIYA_EXT_INVALID_VALUE, "invalid HaniyaTsFnDesc");
            return HANIYA_EXT_INVALID_VALUE;
        }
        const std::string name = desc->name;
        for (const auto& f : self->existingServices->nativeFunctions)
            if (f.name == name) { setErrBuf(err, HANIYA_EXT_CONFLICT, "duplicate TS function: " + name); return HANIYA_EXT_CONFLICT; }
        for (const auto& f : self->functions)
            if (f.name == name) { setErrBuf(err, HANIYA_EXT_CONFLICT, "duplicate TS function: " + name); return HANIYA_EXT_CONFLICT; }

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
            char errBuf[512]{};
            HaniyaExtError extErr{0, errBuf, sizeof(errBuf)};
            const int32_t rc = fnPtr(user, cArgs.empty() ? nullptr : cArgs.data(),
                                     static_cast<uint32_t>(cArgs.size()), &out, &extErr);
            errBuf[sizeof(errBuf) - 1] = '\0';
            if (rc != HANIYA_EXT_OK) return mapExtError(rc, "ext." + name, errBuf);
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
            default:
                return Error{ErrorCode::Unsupported, "ext." + name, "unsupported native return value kind"};
            }
            return ret;
        };
        self->fnNames.push_back(name);
        self->functions.push_back(std::move(nf));
        return HANIYA_EXT_OK;
    }

    static int32_t regOp(void* host, const HaniyaOperatorDesc* desc, HaniyaExtError* err) {
        auto* self = static_cast<StagingHost*>(host);
        if (!self || !desc || desc->struct_size < sizeof(HaniyaOperatorDesc) || !desc->name || !*desc->name ||
            !desc->evaluate_mesh || hasForbiddenChar(desc->name, false)) {
            setErrBuf(err, HANIYA_EXT_INVALID_VALUE, "invalid HaniyaOperatorDesc");
            return HANIYA_EXT_INVALID_VALUE;
        }
        const std::string name = desc->name;
        if (self->existingRegistry->operators().contains(name) ||
            std::find(self->opNames.begin(), self->opNames.end(), name) != self->opNames.end()) {
            setErrBuf(err, HANIYA_EXT_CONFLICT, "operator already registered: " + name);
            return HANIYA_EXT_CONFLICT;
        }
        content::Operator op;
        op.version = desc->version ? desc->version : 1u;
        op.inputs = 0;
        op.outputKind = "model";
        op.owner = self->extPath;
        for (uint32_t i = 0; i < desc->default_count; ++i) {
            if (!desc->defaults || !desc->defaults[i].name || hasForbiddenChar(desc->defaults[i].name, false)) {
                setErrBuf(err, HANIYA_EXT_INVALID_VALUE, "invalid default parameter name");
                return HANIYA_EXT_INVALID_VALUE;
            }
            op.defaults[desc->defaults[i].name] = desc->defaults[i].default_value;
        }
        const HaniyaOperatorEvalMeshFn evalPtr = desc->evaluate_mesh;
        void* user = desc->user;
        op.evaluate = [evalPtr, user, name](const content::Request& req) -> Result<content::Value> {
            std::vector<HaniyaOpParamDesc> params;
            params.reserve(req.params.size());
            for (const auto& [k, v] : req.params) params.push_back({k.c_str(), v});
            std::vector<const char*> optKeys, optVals;
            if (req.options) {
                for (const auto& [k, v] : *req.options) { optKeys.push_back(k.c_str()); optVals.push_back(v.c_str()); }
            }
            HaniyaOpRequest cReq{
                sizeof(HaniyaOpRequest),
                params.empty() ? nullptr : params.data(), static_cast<uint32_t>(params.size()),
                optKeys.empty() ? nullptr : optKeys.data(), optVals.empty() ? nullptr : optVals.data(),
                static_cast<uint32_t>(optKeys.size()),
                req.seed, req.tick ? req.tick->value : 0ull, req.tick ? 1u : 0u, 0u};

            struct MeshSink {
                render::MeshData mesh;
                bool emitted{false};
            } sink;
            HaniyaMeshOutput outSink{};
            outSink.out_ctx = &sink;
            outSink.emit_mesh = [](void* ctx, const float* pos, uint32_t vCount, const float* norm,
                                   const float* uvs, const uint32_t* idx, uint32_t iCount) -> int32_t {
                auto* s = static_cast<MeshSink*>(ctx);
                if (!s || !pos || vCount == 0 || !idx || iCount == 0) return HANIYA_EXT_INVALID_VALUE;
                s->mesh.positions.resize(vCount);
                for (uint32_t i = 0; i < vCount; ++i)
                    s->mesh.positions[i] = {pos[i * 3], pos[i * 3 + 1], pos[i * 3 + 2]};
                if (norm) {
                    s->mesh.normals.resize(vCount);
                    for (uint32_t i = 0; i < vCount; ++i)
                        s->mesh.normals[i] = {norm[i * 3], norm[i * 3 + 1], norm[i * 3 + 2]};
                }
                if (uvs) {
                    s->mesh.uvs.resize(vCount);
                    for (uint32_t i = 0; i < vCount; ++i) s->mesh.uvs[i] = {uvs[i * 2], uvs[i * 2 + 1]};
                }
                s->mesh.indices.assign(idx, idx + iCount);
                s->emitted = true;
                return HANIYA_EXT_OK;
            };
            char errBuf[512]{};
            HaniyaExtError extErr{0, errBuf, sizeof(errBuf)};
            const int32_t rc = evalPtr(user, &cReq, &outSink, &extErr);
            errBuf[sizeof(errBuf) - 1] = '\0';
            if (rc != HANIYA_EXT_OK) return mapExtError(rc, "gen." + name, errBuf);
            if (!sink.emitted) return Error{ErrorCode::InvalidValue, "gen." + name, "operator did not emit a mesh"};
            if (sink.mesh.normals.empty()) {
                if (auto err2 = render::computeNormals(sink.mesh)) return *err2;
            }
            content::ModelAsset model;
            content::MaterialAsset mat;
            mat.key = "default"; mat.name = name;
            mat.data.baseColor = {0.8f, 0.8f, 0.8f, 1.0f};
            model.materials.push_back(std::move(mat));
            content::MeshAsset ma;
            ma.key = "mesh"; ma.name = name; ma.data = std::move(sink.mesh); ma.materials = {0};
            model.meshes.push_back(std::move(ma));
            content::NodeAsset node;
            node.key = "root"; node.name = name; node.meshes = {0};
            model.nodes.push_back(std::move(node));
            if (auto err2 = content::normalize(model)) return *err2;
            if (auto err2 = content::validate(model)) return *err2;
            return content::Value{std::move(model)};
        };
        self->opNames.push_back(name);
        self->operators.emplace_back(name, std::move(op));
        return HANIYA_EXT_OK;
    }

    static int32_t regSys(void* host, const HaniyaSystemDesc* desc, HaniyaExtError* err) {
        auto* self = static_cast<StagingHost*>(host);
        world::Phase phase{};
        if (!self || !desc || desc->struct_size < sizeof(HaniyaSystemDesc) || !desc->name || !*desc->name ||
            !desc->run || !mapPhase(desc->phase, phase)) {
            setErrBuf(err, HANIYA_EXT_INVALID_VALUE, "invalid HaniyaSystemDesc");
            return HANIYA_EXT_INVALID_VALUE;
        }
        world::System sys;
        sys.name = desc->name;
        if (std::any_of(self->systems.begin(), self->systems.end(),
                        [&](const world::System& s) { return s.name == sys.name; })) {
            setErrBuf(err, HANIYA_EXT_CONFLICT, "system already registered: " + sys.name);
            return HANIYA_EXT_CONFLICT;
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
        ExtensionManager::Impl* mgr = self->manager;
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
                if (!e || !comp || !field || !outCol) {
                    setErrBuf(eBuf, HANIYA_EXT_INVALID_VALUE, "invalid query_column arguments");
                    return HANIYA_EXT_INVALID_VALUE;
                }
                auto col = script::Host::columnOf(*e->step, comp, field, write != 0);
                if (auto* err2 = std::get_if<Error>(&col)) {
                    const int32_t code = err2->code == ErrorCode::Undeclared ? HANIYA_EXT_UNDECLARED
                        : (err2->code == ErrorCode::Unsupported ? HANIYA_EXT_UNSUPPORTED : HANIYA_EXT_MISSING);
                    setErrBuf(eBuf, code, err2->message);
                    return code;
                }
                const auto& cv = std::get<script::ColumnView>(col);
                outCol->data = cv.data;
                outCol->count = cv.count;
                outCol->dtype = static_cast<uint32_t>(cv.dtype);
                outCol->reserved = 0;
                return HANIYA_EXT_OK;
            };
            char errBuf[512]{};
            HaniyaExtError extErr{0, errBuf, sizeof(errBuf)};
            const int32_t rc = runPtr(user, &cCtx, &extErr);
            errBuf[sizeof(errBuf) - 1] = '\0';
            if (rc != HANIYA_EXT_OK) return mapExtError(rc, sysName, errBuf);
            return {};
        };
        self->sysNames.push_back(sys.name);
        self->systems.push_back(std::move(sys));
        return HANIYA_EXT_OK;
    }

    static void logMsg(void*, int32_t, const char* msg) {
        if (msg) std::fprintf(stderr, "[ext] %s\n", msg);
    }
};

}  // namespace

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
std::map<std::string, double> ExtensionManager::metrics() const { return impl_->metrics; }

Status ExtensionManager::load(const std::filesystem::path& projectRoot, std::string_view relPath,
                              world::Simulation& simulation, content::Registry& registry,
                              script::Services& services) {
    if (simulation.started())
        return Error{ErrorCode::Locked, std::string(relPath), "cannot load extensions after simulation has started"};
    auto libRes = DynamicLib::open(projectRoot, relPath);
    if (auto* err = std::get_if<Error>(&libRes)) return *err;
    DynamicLib lib = std::get<DynamicLib>(std::move(libRes));

    auto regSym = reinterpret_cast<HaniyaExtensionRegisterFn>(lib.symbol("haniya_extension_register"));
    if (!regSym)
        return Error{ErrorCode::MissingInput, std::string(relPath),
                     "missing required symbol 'haniya_extension_register'"};
    auto unregSym = reinterpret_cast<HaniyaExtensionUnregisterFn>(lib.symbol("haniya_extension_unregister"));

    StagingHost staging;
    staging.manager = impl_.get();
    staging.extPath = std::string(relPath);
    staging.existingRegistry = &registry;
    staging.existingServices = &services;

    HaniyaHostApi hostApi{
        HANIYA_EXT_ABI_VERSION, sizeof(HaniyaHostApi),
        StagingHost::regTsFn, StagingHost::regOp, StagingHost::regSys, StagingHost::logMsg, &staging};
    HaniyaExtensionDesc desc{};
    char errBuf[512]{};
    HaniyaExtError extErr{0, errBuf, sizeof(errBuf)};

    const int32_t rc = regSym(&hostApi, &desc, &extErr);
    errBuf[sizeof(errBuf) - 1] = '\0';
    bool registered = false;
    auto cleanupOnFail = [&] {
        if (registered && unregSym) unregSym(desc.state);
        lib.close();
    };
    if (rc != HANIYA_EXT_OK) {
        cleanupOnFail();
        return mapExtError(rc, relPath, errBuf[0] ? errBuf : "extension register returned non-zero");
    }
    if (desc.abi_version != HANIYA_EXT_ABI_VERSION) {
        cleanupOnFail();
        return Error{ErrorCode::Unsupported, std::string(relPath),
                     "extension ABI version mismatch: expected " + std::to_string(HANIYA_EXT_ABI_VERSION) +
                         ", got " + std::to_string(desc.abi_version)};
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

    // Commit systems atomically first; regOp already verified all Registry::add preconditions.
    if (!staging.systems.empty()) {
        if (auto err = simulation.addSystems(std::move(staging.systems))) { cleanupOnFail(); return err; }
    }
    for (auto& [opName, op] : staging.operators) {
        if (auto err = registry.add(opName, std::move(op))) { cleanupOnFail(); return err; }
    }
    for (auto& fn : staging.functions) services.nativeFunctions.push_back(std::move(fn));

    ExtensionInfo info;
    info.name = desc.name;
    info.version = desc.version ? desc.version : "";
    info.license = desc.license ? desc.license : "";
    info.path = std::string(relPath);
    info.digest = lib.digest;
    info.functions = std::move(staging.fnNames);
    info.operators = std::move(staging.opNames);
    info.systems = std::move(staging.sysNames);
    services.extraBindings.push_back({"extension", info.name, info.digest});

    impl_->infos.push_back(info);
    impl_->records.push_back({std::move(lib), unregSym, desc.state, std::move(info)});
    return {};
}

}  // namespace haniya::extensions
