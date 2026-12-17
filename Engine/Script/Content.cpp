#include "Internal.hpp"
#include <cmath>

namespace haniya::script {
namespace {

std::string jsStr(JSContext* ctx, JSValueConst v) {
    if (!JS_IsString(v)) return {};
    const char* s = JS_ToCString(ctx, v);
    std::string out = s ? s : "";
    if (s) JS_FreeCString(ctx, s);
    return out;
}

std::string nodeKeyOf(JSContext* ctx, JSValueConst v) {
    if (JS_IsString(v)) return jsStr(ctx, v);
    if (JS_IsObject(v)) {
        JSValue k = JS_GetPropertyStr(ctx, v, "__nodeKey");
        std::string s = jsStr(ctx, k);
        JS_FreeValue(ctx, k);
        return s;
    }
    return {};
}

JSValue makeNodeRef(JSContext* ctx, const std::string& key, const std::string& op) {
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "__nodeKey", JS_NewStringLen(ctx, key.data(), key.size()));
    JS_SetPropertyStr(ctx, o, "key", JS_NewStringLen(ctx, key.data(), key.size()));
    JS_SetPropertyStr(ctx, o, "op", JS_NewStringLen(ctx, op.data(), op.size()));
    return o;
}

Result<content::Lifetime> parseLifetime(JSContext* ctx, JSValueConst obj) {
    JSValue l = JS_GetPropertyStr(ctx, obj, "lifetime");
    if (JS_IsUndefined(l) || JS_IsNull(l)) { JS_FreeValue(ctx, l); return content::Lifetime::Static; }
    const std::string s = jsStr(ctx, l);
    JS_FreeValue(ctx, l);
    if (s == "static") return content::Lifetime::Static;
    if (s == "load") return content::Lifetime::Load;
    if (s == "dynamic") return content::Lifetime::Dynamic;
    return Error{ErrorCode::InvalidValue, "lifetime", "expected 'static', 'load', or 'dynamic'"};
}

JSValue jsGenOp(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv, int, JSValue* funcData) {
    (void)thisVal;
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->registering)
        return throwError(ctx, Error{ErrorCode::Locked, "gen", "content graph nodes must be declared at module load"});
    const std::string opName = jsStr(ctx, funcData[0]);
    const auto& ops = inst->host->registry.operators();
    auto oit = ops.find(opName);
    if (oit == ops.end())
        return throwError(ctx, Error{ErrorCode::MissingInput, opName, "unknown content operator"});

    content::Node node;
    node.op = opName;
    node.location = callerLocation(ctx);
    node.internal = true;

    int argIdx = 0;
    while (argIdx < argc) {
        const std::string ik = nodeKeyOf(ctx, argv[argIdx]);
        if (ik.empty()) break;
        node.inputs.push_back(ik);
        ++argIdx;
    }

    auto readParams = [&](JSValueConst obj) -> Status {
        JSPropertyEnum* props = nullptr;
        std::uint32_t count = 0;
        if (JS_GetOwnPropertyNames(ctx, &props, &count, obj, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0)
            return Error{ErrorCode::Script, opName, "failed reading operator params"};
        for (std::uint32_t i = 0; i < count; ++i) {
            const char* ks = JS_AtomToCString(ctx, props[i].atom);
            std::string k = ks ? ks : "";
            if (ks) JS_FreeCString(ctx, ks);
            JSValue v = JS_GetProperty(ctx, obj, props[i].atom);
            if (k == "key" || k == "lifetime" || k == "seed" || k == "member") {
                JS_FreeValue(ctx, v);
                continue;
            }
            if (JS_IsNumber(v)) {
                double d = 0;
                if (JS_ToFloat64(ctx, &d, v) != 0 || !std::isfinite(d)) {
                    JS_FreeValue(ctx, v);
                    JS_FreePropertyEnum(ctx, props, count);
                    return Error{ErrorCode::InvalidValue, opName + "." + k, "parameter must be finite"};
                }
                node.params[k] = d;
            } else if (JS_IsString(v)) {
                node.options[k] = jsStr(ctx, v);
            } else if (JS_IsArray(v)) {
                std::int64_t len = 0;
                JS_GetLength(ctx, v, &len);
                std::vector<double> arr;
                arr.reserve(static_cast<std::size_t>(len));
                for (std::int64_t j = 0; j < len; ++j) {
                    JSValue e = JS_GetPropertyUint32(ctx, v, static_cast<std::uint32_t>(j));
                    double d = 0;
                    const bool ok = JS_IsNumber(e) && JS_ToFloat64(ctx, &d, e) == 0 && std::isfinite(d);
                    JS_FreeValue(ctx, e);
                    if (!ok) {
                        JS_FreeValue(ctx, v);
                        JS_FreePropertyEnum(ctx, props, count);
                        return Error{ErrorCode::InvalidValue, opName + "." + k, "array parameter expects finite numbers"};
                    }
                    arr.push_back(d);
                }
                node.arrays[k] = std::move(arr);
            }
            JS_FreeValue(ctx, v);
        }
        JS_FreePropertyEnum(ctx, props, count);
        return {};
    };

    auto applyOpts = [&](JSValueConst obj) -> Status {
        JSValue kProp = JS_GetPropertyStr(ctx, obj, "key");
        if (JS_IsString(kProp)) {
            node.key = jsStr(ctx, kProp);
            node.internal = false;
        }
        JS_FreeValue(ctx, kProp);
        auto lt = parseLifetime(ctx, obj);
        if (auto* err = std::get_if<Error>(&lt)) return *err;
        node.lifetime = std::get<content::Lifetime>(lt);
        JSValue sProp = JS_GetPropertyStr(ctx, obj, "seed");
        if (!JS_IsUndefined(sProp) && !JS_IsNull(sProp)) {
            auto seed = unpackSeed64(ctx, sProp, opName + ".seed");
            JS_FreeValue(ctx, sProp);
            if (auto* err = std::get_if<Error>(&seed)) return *err;
            node.seed = std::get<std::uint64_t>(seed);
        } else JS_FreeValue(ctx, sProp);
        JSValue mProp = JS_GetPropertyStr(ctx, obj, "member");
        if (JS_IsArray(mProp)) {
            std::int64_t len = 0;
            JS_GetLength(ctx, mProp, &len);
            for (std::int64_t i = 0; i < len; ++i) {
                JSValue e = JS_GetPropertyUint32(ctx, mProp, static_cast<std::uint32_t>(i));
                node.memberPath.push_back(jsStr(ctx, e));
                JS_FreeValue(ctx, e);
            }
        }
        JS_FreeValue(ctx, mProp);
        return {};
    };

    if (argIdx < argc && JS_IsObject(argv[argIdx])) {
        if (auto err = readParams(argv[argIdx])) return throwError(ctx, *err);
        if (auto err = applyOpts(argv[argIdx])) return throwError(ctx, *err);
        ++argIdx;
    }
    if (argIdx < argc && JS_IsObject(argv[argIdx])) {
        if (auto err = applyOpts(argv[argIdx])) return throwError(ctx, *err);
    }

    if (node.key.empty()) node.key = "__n" + std::to_string(inst->contentNodes.size());
    if (node.memberPath.empty() && !node.internal) node.memberPath.push_back(node.key);
    const std::string key = node.key;
    inst->contentNodes.push_back(std::move(node));
    return makeNodeRef(ctx, key, opName);
}

JSValue jsDefineAsset(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->registering)
        return throwError(ctx, Error{ErrorCode::Locked, "defineAsset", "assets must be defined at module load"});
    if (argc < 2 || !JS_IsString(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "defineAsset", "expected defineAsset(key, nodeOrFn, opts?)"});
    const std::string key = jsStr(ctx, argv[0]);
    JSValue target = JS_UNDEFINED;
    if (JS_IsFunction(ctx, argv[1])) {
        target = JS_Call(ctx, argv[1], JS_UNDEFINED, 0, nullptr);
        if (JS_IsException(target)) return JS_EXCEPTION;
    } else {
        target = JS_DupValue(ctx, argv[1]);
    }
    const std::string srcKey = nodeKeyOf(ctx, target);
    JS_FreeValue(ctx, target);
    if (srcKey.empty())
        return throwError(ctx, Error{ErrorCode::InvalidValue, key, "defineAsset requires a content node"});

    for (auto& n : inst->contentNodes) {
        if (n.key == srcKey) {
            const std::string oldKey = n.key;
            n.key = key;
            n.internal = false;
            if (n.memberPath.empty()) n.memberPath = {key};
            if (argc >= 3 && JS_IsObject(argv[2])) {
                auto lt = parseLifetime(ctx, argv[2]);
                if (auto* err = std::get_if<Error>(&lt)) return throwError(ctx, *err);
                n.lifetime = std::get<content::Lifetime>(lt);
                JSValue sProp = JS_GetPropertyStr(ctx, argv[2], "seed");
                if (!JS_IsUndefined(sProp) && !JS_IsNull(sProp)) {
                    auto seed = unpackSeed64(ctx, sProp, key + ".seed");
                    JS_FreeValue(ctx, sProp);
                    if (auto* err = std::get_if<Error>(&seed)) return throwError(ctx, *err);
                    n.seed = std::get<std::uint64_t>(seed);
                } else JS_FreeValue(ctx, sProp);
                JSValue mProp = JS_GetPropertyStr(ctx, argv[2], "member");
                if (JS_IsArray(mProp)) {
                    n.memberPath.clear();
                    std::int64_t len = 0;
                    JS_GetLength(ctx, mProp, &len);
                    for (std::int64_t i = 0; i < len; ++i) {
                        JSValue e = JS_GetPropertyUint32(ctx, mProp, static_cast<std::uint32_t>(i));
                        n.memberPath.push_back(jsStr(ctx, e));
                        JS_FreeValue(ctx, e);
                    }
                }
                JS_FreeValue(ctx, mProp);
            }
            for (auto& other : inst->contentNodes)
                for (auto& inp : other.inputs)
                    if (inp == oldKey) inp = key;
            return makeNodeRef(ctx, key, n.op);
        }
    }
    return throwError(ctx, Error{ErrorCode::MissingInput, key, "referenced content node not found"});
}

JSValue jsGroupAdd(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || argc < 2 || !JS_IsString(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "Group.add", "expected group.add(key, node)"});
    const std::string seg = jsStr(ctx, argv[0]);
    const std::string srcKey = nodeKeyOf(ctx, argv[1]);
    if (srcKey.empty())
        return throwError(ctx, Error{ErrorCode::InvalidValue, "Group.add", "expected content node"});
    JSValue pathArr = JS_GetPropertyStr(ctx, thisVal, "path");
    std::vector<std::string> fullPath;
    if (JS_IsArray(pathArr)) {
        std::int64_t len = 0;
        JS_GetLength(ctx, pathArr, &len);
        for (std::int64_t i = 0; i < len; ++i) {
            JSValue e = JS_GetPropertyUint32(ctx, pathArr, static_cast<std::uint32_t>(i));
            fullPath.push_back(jsStr(ctx, e));
            JS_FreeValue(ctx, e);
        }
    }
    JS_FreeValue(ctx, pathArr);
    fullPath.push_back(seg);
    std::string joined;
    for (std::size_t i = 0; i < fullPath.size(); ++i) {
        if (i) joined += '/';
        joined += fullPath[i];
    }
    for (auto& n : inst->contentNodes) {
        if (n.key == srcKey) {
            const std::string oldKey = n.key;
            n.key = joined;
            n.internal = false;
            n.memberPath = fullPath;
            for (auto& other : inst->contentNodes)
                for (auto& inp : other.inputs)
                    if (inp == oldKey) inp = joined;
            return makeNodeRef(ctx, joined, n.op);
        }
    }
    return throwError(ctx, Error{ErrorCode::MissingInput, joined, "content node not found"});
}

JSValue jsCreateGroup(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    JSValue g = JS_NewObject(ctx);
    JSValue arr = JS_NewArray(ctx);
    if (argc > 0 && JS_IsString(argv[0])) {
        JS_SetPropertyUint32(ctx, arr, 0, JS_DupValue(ctx, argv[0]));
    } else if (argc > 0 && JS_IsArray(argv[0])) {
        std::int64_t len = 0;
        JS_GetLength(ctx, argv[0], &len);
        for (std::int64_t i = 0; i < len; ++i)
            JS_SetPropertyUint32(ctx, arr, static_cast<std::uint32_t>(i),
                                 JS_GetPropertyUint32(ctx, argv[0], static_cast<std::uint32_t>(i)));
    }
    JS_SetPropertyStr(ctx, g, "path", arr);
    JS_SetPropertyStr(ctx, g, "add", JS_NewCFunction(ctx, jsGroupAdd, "add", 2));
    return g;
}

}  // namespace

void registerContentExports(JSContext* ctx, JSModuleDef* mod, Instance&) {
    for (const char* name : {"defineAsset", "group", "gen"}) JS_AddModuleExport(ctx, mod, name);
}

void attachContentModule(JSContext* ctx, JSModuleDef* mod, Instance& inst) {
    JS_SetModuleExport(ctx, mod, "defineAsset", JS_NewCFunction(ctx, jsDefineAsset, "defineAsset", 3));
    JS_SetModuleExport(ctx, mod, "group", JS_NewCFunction(ctx, jsCreateGroup, "group", 1));
    JSValue genObj = JS_NewObject(ctx);
    for (const auto& [opName, op] : inst.host->registry.operators()) {
        (void)op;
        JSValue nameVal = JS_NewStringLen(ctx, opName.data(), opName.size());
        JSValue fn = JS_NewCFunctionData(ctx, jsGenOp, 2, 0, 1, &nameVal);
        JS_FreeValue(ctx, nameVal);
        JS_SetPropertyStr(ctx, genObj, opName.c_str(), fn);
    }
    JS_SetModuleExport(ctx, mod, "gen", genObj);
}

Status evaluateAndUploadContent(Instance& inst, render::Resources::Transaction* tx,
                                const std::map<std::string, UploadedAsset>* previous) {
    if (inst.contentNodes.empty()) return {};
    inst.contentGraph = std::make_unique<content::Graph>(inst.entry);
    if (auto err = inst.contentGraph->update(inst.host->registry, inst.contentNodes,
                                             inst.host->simulation->seed(), inst.host->simulation->tick(),
                                             inst.host->services.readFile))
        return err;
    if (!tx) return {};
    for (const auto& [key, product] : inst.contentGraph->products()) {
        if (product.internal || !product.value) continue;
        UploadedAsset asset;
        asset.key = key;
        if (const auto* model = std::get_if<content::ModelAsset>(product.value.get())) {
            auto up = content::upload(*model, *tx, key);
            if (auto* err = std::get_if<Error>(&up)) return *err;
            auto& u = std::get<content::Uploaded>(up);
            asset.textures = std::move(u.textures);
            asset.materials = std::move(u.materials);
            asset.meshes = std::move(u.meshes);
            if (previous) {
                if (auto pit = previous->find(key); pit != previous->end() &&
                    !pit->second.meshes.empty() && !model->meshes.empty()) {
                    if (auto err = tx->replace(pit->second.meshes.front(), model->meshes.front().data)) return err;
                    asset.meshes.front() = pit->second.meshes.front();
                }
            }
        } else if (const auto* img = std::get_if<content::ImageAsset>(product.value.get())) {
            auto th = tx->texture(img->texture, key);
            if (auto* err = std::get_if<Error>(&th)) return *err;
            asset.textures.push_back(std::get<render::TextureHandle>(th));
        }
        inst.uploadedAssets[key] = std::move(asset);
    }
    return {};
}

}  // namespace haniya::script
