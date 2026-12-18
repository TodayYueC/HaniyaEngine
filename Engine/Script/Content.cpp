#include "Internal.hpp"
#include <cmath>
#include <set>

namespace haniya::script {
namespace {

std::string nodeKeyOf(JSContext* ctx, JSValueConst v) {
    if (JS_IsString(v)) return jsReadString(ctx, v);
    if (JS_IsObject(v)) return jsReadStringProp(ctx, v, "__nodeKey");
    return {};
}

JSValue makeNodeRef(JSContext* ctx, const std::string& key, const std::string& op) {
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "__nodeKey", JS_NewStringLen(ctx, key.data(), key.size()));
    JS_SetPropertyStr(ctx, o, "key", JS_NewStringLen(ctx, key.data(), key.size()));
    JS_SetPropertyStr(ctx, o, "op", JS_NewStringLen(ctx, op.data(), op.size()));
    return o;
}

Result<std::optional<content::Lifetime>> parseLifetimeOpt(JSContext* ctx, JSValueConst obj) {
    JSValue l = JS_GetPropertyStr(ctx, obj, "lifetime");
    if (JS_IsUndefined(l)) { JS_FreeValue(ctx, l); return std::optional<content::Lifetime>{}; }
    if (!JS_IsString(l)) {
        JS_FreeValue(ctx, l);
        return Error{ErrorCode::InvalidValue, "lifetime", "expected 'static', 'load', or 'dynamic'"};
    }
    const std::string s = jsReadString(ctx, l);
    JS_FreeValue(ctx, l);
    if (s == "static") return std::optional<content::Lifetime>{content::Lifetime::Static};
    if (s == "load") return std::optional<content::Lifetime>{content::Lifetime::Load};
    if (s == "dynamic") return std::optional<content::Lifetime>{content::Lifetime::Dynamic};
    return Error{ErrorCode::InvalidValue, "lifetime", "expected 'static', 'load', or 'dynamic'"};
}

Status parseMemberPath(JSContext* ctx, JSValueConst val, std::vector<std::string>& out, std::string_view path) {
    if (!JS_IsArray(val))
        return Error{ErrorCode::InvalidValue, std::string(path), "expected string array for member"};
    std::int64_t len = 0;
    JS_GetLength(ctx, val, &len);
    std::vector<std::string> res;
    res.reserve(static_cast<std::size_t>(len));
    for (std::int64_t i = 0; i < len; ++i) {
        JSValue e = JS_GetPropertyUint32(ctx, val, static_cast<std::uint32_t>(i));
        if (!JS_IsString(e)) {
            JS_FreeValue(ctx, e);
            return Error{ErrorCode::InvalidValue, std::string(path), "member segments must be strings"};
        }
        res.push_back(jsReadString(ctx, e));
        JS_FreeValue(ctx, e);
    }
    out = std::move(res);
    return {};
}

Status parseRings(JSContext* ctx, JSValueConst val, std::vector<content::Contour>& out, std::string_view path) {
    if (!JS_IsArray(val))
        return Error{ErrorCode::InvalidValue, std::string(path), "rings must be an array of number arrays"};
    std::int64_t ringCount = 0;
    JS_GetLength(ctx, val, &ringCount);
    out.clear();
    out.reserve(static_cast<std::size_t>(ringCount));
    for (std::int64_t r = 0; r < ringCount; ++r) {
        JSValue ringVal = JS_GetPropertyUint32(ctx, val, static_cast<std::uint32_t>(r));
        if (!JS_IsArray(ringVal)) {
            JS_FreeValue(ctx, ringVal);
            return Error{ErrorCode::InvalidValue, std::string(path), "each ring must be a flat [x0,y0,...] array"};
        }
        std::int64_t len = 0;
        JS_GetLength(ctx, ringVal, &len);
        if (len % 2 != 0) {
            JS_FreeValue(ctx, ringVal);
            return Error{ErrorCode::InvalidValue, std::string(path), "each ring must have an even number of coordinates"};
        }
        content::Contour contour;
        contour.reserve(static_cast<std::size_t>(len / 2));
        for (std::int64_t j = 0; j < len; j += 2) {
            JSValue vx = JS_GetPropertyUint32(ctx, ringVal, static_cast<std::uint32_t>(j));
            JSValue vy = JS_GetPropertyUint32(ctx, ringVal, static_cast<std::uint32_t>(j + 1));
            double x = 0, y = 0;
            const bool ok = jsReadNumber(ctx, vx, x) && jsReadNumber(ctx, vy, y);
            JS_FreeValue(ctx, vx);
            JS_FreeValue(ctx, vy);
            if (!ok) {
                JS_FreeValue(ctx, ringVal);
                return Error{ErrorCode::InvalidValue, std::string(path), "ring coordinates must be finite numbers"};
            }
            contour.push_back({static_cast<float>(x), static_cast<float>(y)});
        }
        JS_FreeValue(ctx, ringVal);
        out.push_back(std::move(contour));
    }
    return {};
}

bool hasNodeKey(const Instance& inst, std::string_view key) {
    for (const auto& n : inst.contentNodes)
        if (n.key == key) return true;
    return false;
}

const content::Node* findNodeByKey(const Instance& inst, std::string_view key) {
    for (const auto& n : inst.contentNodes)
        if (n.key == key) return &n;
    return nullptr;
}

JSValue jsGenOp(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv, int, JSValue* funcData) {
    (void)thisVal;
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->registering)
        return throwError(ctx, Error{ErrorCode::Locked, "gen", "content graph nodes must be declared at module load"});
    const std::string opName = jsReadString(ctx, funcData[0]);
    const auto& ops = inst->host->registry.operators();
    if (!ops.contains(opName))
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
            if (JS_IsUndefined(v) || k == "key" || k == "lifetime" || k == "seed" || k == "member") {
                JS_FreeValue(ctx, v);
                continue;
            }
            if (k == "rings") {
                auto err = parseRings(ctx, v, node.rings, opName + ".rings");
                JS_FreeValue(ctx, v);
                if (err) { JS_FreePropertyEnum(ctx, props, count); return err; }
                continue;
            }
            if (JS_IsNumber(v)) {
                double d = 0;
                if (!jsReadNumber(ctx, v, d)) {
                    JS_FreeValue(ctx, v); JS_FreePropertyEnum(ctx, props, count);
                    return Error{ErrorCode::InvalidValue, opName + "." + k, "parameter must be finite"};
                }
                node.params[k] = d;
            } else if (JS_IsString(v)) {
                node.options[k] = jsReadString(ctx, v);
            } else if (JS_IsArray(v)) {
                std::int64_t len = 0;
                JS_GetLength(ctx, v, &len);
                std::vector<double> arr;
                arr.reserve(static_cast<std::size_t>(len));
                for (std::int64_t j = 0; j < len; ++j) {
                    JSValue e = JS_GetPropertyUint32(ctx, v, static_cast<std::uint32_t>(j));
                    double d = 0;
                    const bool ok = jsReadNumber(ctx, e, d);
                    JS_FreeValue(ctx, e);
                    if (!ok) {
                        JS_FreeValue(ctx, v); JS_FreePropertyEnum(ctx, props, count);
                        return Error{ErrorCode::InvalidValue, opName + "." + k, "array parameter expects finite numbers"};
                    }
                    arr.push_back(d);
                }
                node.arrays[k] = std::move(arr);
            } else {
                JS_FreeValue(ctx, v); JS_FreePropertyEnum(ctx, props, count);
                return Error{ErrorCode::InvalidValue, opName + "." + k, "unsupported operator parameter value type"};
            }
            JS_FreeValue(ctx, v);
        }
        JS_FreePropertyEnum(ctx, props, count);
        return {};
    };

    auto applyOpts = [&](JSValueConst obj) -> Status {
        JSValue kProp = JS_GetPropertyStr(ctx, obj, "key");
        if (!JS_IsUndefined(kProp)) {
            if (!JS_IsString(kProp)) {
                JS_FreeValue(ctx, kProp);
                return Error{ErrorCode::InvalidValue, opName + ".key", "key must be a string"};
            }
            node.key = jsReadString(ctx, kProp);
            node.internal = false;
        }
        JS_FreeValue(ctx, kProp);
        auto lt = parseLifetimeOpt(ctx, obj);
        if (auto* err = std::get_if<Error>(&lt)) return *err;
        if (auto v = std::get<std::optional<content::Lifetime>>(lt)) node.lifetime = *v;
        JSValue sProp = JS_GetPropertyStr(ctx, obj, "seed");
        if (!JS_IsUndefined(sProp)) {
            auto seed = unpackSeed64(ctx, sProp, opName + ".seed");
            JS_FreeValue(ctx, sProp);
            if (auto* err = std::get_if<Error>(&seed)) return *err;
            node.seed = std::get<std::uint64_t>(seed);
        } else JS_FreeValue(ctx, sProp);
        JSValue mProp = JS_GetPropertyStr(ctx, obj, "member");
        if (!JS_IsUndefined(mProp)) {
            auto err = parseMemberPath(ctx, mProp, node.memberPath, opName + ".member");
            JS_FreeValue(ctx, mProp);
            if (err) return err;
        } else JS_FreeValue(ctx, mProp);
        return {};
    };

    if (argIdx < argc && !JS_IsUndefined(argv[argIdx])) {
        if (!JS_IsObject(argv[argIdx]))
            return throwError(ctx, Error{ErrorCode::InvalidValue, opName, "expected params object"});
        if (auto err = readParams(argv[argIdx])) return throwError(ctx, *err);
        if (auto err = applyOpts(argv[argIdx])) return throwError(ctx, *err);
        ++argIdx;
    }
    if (argIdx < argc && !JS_IsUndefined(argv[argIdx])) {
        if (!JS_IsObject(argv[argIdx]))
            return throwError(ctx, Error{ErrorCode::InvalidValue, opName, "expected options object"});
        if (auto err = applyOpts(argv[argIdx])) return throwError(ctx, *err);
    }

    if (node.key.empty()) node.key = "__n" + std::to_string(inst->contentNodes.size());
    else if (hasNodeKey(*inst, node.key))
        return throwError(ctx, Error{ErrorCode::Conflict, node.key, "duplicate content node key"});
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
    const std::string key = jsReadString(ctx, argv[0]);
    if (key.empty() || hasNodeKey(*inst, key))
        return throwError(ctx, Error{ErrorCode::Conflict, key, "empty or duplicate asset key"});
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

    const content::Node* found = findNodeByKey(*inst, srcKey);
    if (!found)
        return throwError(ctx, Error{ErrorCode::MissingInput, key, "referenced content node not found"});
    content::Node copy = *found;
    copy.key = key;
    copy.internal = false;
    if (copy.memberPath.empty()) copy.memberPath = {key};
    if (argc >= 3 && !JS_IsUndefined(argv[2])) {
        if (!JS_IsObject(argv[2]))
            return throwError(ctx, Error{ErrorCode::InvalidValue, key, "defineAsset options must be an object"});
        auto lt = parseLifetimeOpt(ctx, argv[2]);
        if (auto* err = std::get_if<Error>(&lt)) return throwError(ctx, *err);
        if (auto v = std::get<std::optional<content::Lifetime>>(lt)) copy.lifetime = *v;
        JSValue sProp = JS_GetPropertyStr(ctx, argv[2], "seed");
        if (!JS_IsUndefined(sProp)) {
            auto seed = unpackSeed64(ctx, sProp, key + ".seed");
            JS_FreeValue(ctx, sProp);
            if (auto* err = std::get_if<Error>(&seed)) return throwError(ctx, *err);
            copy.seed = std::get<std::uint64_t>(seed);
        } else JS_FreeValue(ctx, sProp);
        JSValue mProp = JS_GetPropertyStr(ctx, argv[2], "member");
        if (!JS_IsUndefined(mProp)) {
            auto err = parseMemberPath(ctx, mProp, copy.memberPath, key + ".member");
            JS_FreeValue(ctx, mProp);
            if (err) return throwError(ctx, *err);
        } else JS_FreeValue(ctx, mProp);
    }
    const std::string op = copy.op;
    inst->contentNodes.push_back(std::move(copy));
    return makeNodeRef(ctx, key, op);
}

JSValue jsGroupAdd(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->registering)
        return throwError(ctx, Error{ErrorCode::Locked, "Group.add", "assets must be defined at module load"});
    if (argc < 2 || !JS_IsString(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "Group.add", "expected group.add(key, node)"});
    const std::string seg = jsReadString(ctx, argv[0]);
    const std::string srcKey = nodeKeyOf(ctx, argv[1]);
    if (seg.empty() || srcKey.empty())
        return throwError(ctx, Error{ErrorCode::InvalidValue, "Group.add", "expected non-empty key and content node"});
    JSValue pathArr = JS_GetPropertyStr(ctx, thisVal, "path");
    std::vector<std::string> fullPath;
    if (JS_IsArray(pathArr)) {
        std::int64_t len = 0;
        JS_GetLength(ctx, pathArr, &len);
        for (std::int64_t i = 0; i < len; ++i) {
            JSValue e = JS_GetPropertyUint32(ctx, pathArr, static_cast<std::uint32_t>(i));
            fullPath.push_back(jsReadString(ctx, e));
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
    if (hasNodeKey(*inst, joined))
        return throwError(ctx, Error{ErrorCode::Conflict, joined, "duplicate group asset key"});
    const content::Node* found = findNodeByKey(*inst, srcKey);
    if (!found)
        return throwError(ctx, Error{ErrorCode::MissingInput, joined, "content node not found"});
    content::Node copy = *found;
    copy.key = joined;
    copy.internal = false;
    copy.memberPath = std::move(fullPath);
    const std::string op = copy.op;
    inst->contentNodes.push_back(std::move(copy));
    return makeNodeRef(ctx, joined, op);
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

template<class Tag>
std::uint64_t packKey(render::Handle<Tag> h) noexcept {
    return (std::uint64_t(h.generation) << 32) | h.slot;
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
    const auto* res = inst.host->services.resources;
    for (const auto& [key, product] : inst.contentGraph->products()) {
        if (product.internal || !product.value) continue;
        const UploadedAsset* prev = nullptr;
        if (previous) {
            if (auto pit = previous->find(key); pit != previous->end()) prev = &pit->second;
        }
        UploadedAsset asset;
        asset.key = key;
        if (const auto* model = std::get_if<content::ModelAsset>(product.value.get())) {
            if (auto err = content::validate(*model)) return err;
            const std::string prefix = key.empty() ? key : key + "/";
            for (std::size_t i = 0; i < model->images.size(); ++i) {
                if (prev && i < prev->textures.size() && res) {
                    const auto* existing = res->texture(prev->textures[i]);
                    if (existing) {
                        if (*existing != model->images[i].texture) {
                            if (auto err = tx->replace(prev->textures[i], model->images[i].texture)) return err;
                        }
                        asset.textures.push_back(prev->textures[i]);
                        continue;
                    }
                }
                auto th = tx->texture(model->images[i].texture, prefix + "image/" + std::to_string(i));
                if (auto* err = std::get_if<Error>(&th)) return *err;
                asset.textures.push_back(std::get<render::TextureHandle>(th));
            }
            for (std::size_t i = 0; i < model->materials.size(); ++i) {
                auto data = model->materials[i].data;
                for (const auto& slot : model->materials[i].textures) {
                    if (slot.role == "baseColor") data.baseTexture = asset.textures[slot.image];
                    else if (slot.role == "normal") data.normalTexture = asset.textures[slot.image];
                }
                if (prev && i < prev->materials.size() && res) {
                    const auto* existing = res->material(prev->materials[i]);
                    if (existing) {
                        if (*existing != data) {
                            if (auto err = tx->replace(prev->materials[i], std::move(data))) return err;
                        }
                        asset.materials.push_back(prev->materials[i]);
                        continue;
                    }
                }
                auto mh = tx->material(std::move(data), prefix + model->materials[i].key);
                if (auto* err = std::get_if<Error>(&mh)) return *err;
                asset.materials.push_back(std::get<render::MaterialHandle>(mh));
            }
            for (std::size_t i = 0; i < model->meshes.size(); ++i) {
                if (prev && i < prev->meshes.size() && res) {
                    const auto* existing = res->mesh(prev->meshes[i]);
                    if (existing) {
                        if (*existing != model->meshes[i].data) {
                            if (auto err = tx->replace(prev->meshes[i], model->meshes[i].data)) return err;
                        }
                        asset.meshes.push_back(prev->meshes[i]);
                        continue;
                    }
                }
                const std::string mname = !key.empty() && model->meshes.size() == 1 ? key : prefix + model->meshes[i].key;
                auto mh = tx->mesh(model->meshes[i].data, mname);
                if (auto* err = std::get_if<Error>(&mh)) return *err;
                asset.meshes.push_back(std::get<render::MeshHandle>(mh));
            }
        } else if (const auto* img = std::get_if<content::ImageAsset>(product.value.get())) {
            if (prev && !prev->textures.empty() && res) {
                const auto* existing = res->texture(prev->textures[0]);
                if (existing) {
                    if (*existing != img->texture) {
                        if (auto err = tx->replace(prev->textures[0], img->texture)) return err;
                    }
                    asset.textures.push_back(prev->textures[0]);
                    inst.uploadedAssets[key] = std::move(asset);
                    continue;
                }
            }
            auto th = tx->texture(img->texture, key);
            if (auto* err = std::get_if<Error>(&th)) return *err;
            asset.textures.push_back(std::get<render::TextureHandle>(th));
        }
        inst.uploadedAssets[key] = std::move(asset);
    }
    return {};
}

void releaseUnusedAssets(render::Resources& res, const std::map<std::string, UploadedAsset>& oldAssets,
                         const std::map<std::string, UploadedAsset>& newAssets) {
    std::set<std::uint64_t> keptMeshes, keptMaterials, keptTextures;
    for (const auto& [k, a] : newAssets) {
        (void)k;
        for (auto h : a.meshes) keptMeshes.insert(packKey(h));
        for (auto h : a.materials) keptMaterials.insert(packKey(h));
        for (auto h : a.textures) keptTextures.insert(packKey(h));
    }
    // Release meshes -> materials -> textures so no material still references a texture.
    for (const auto& [k, a] : oldAssets) {
        (void)k;
        for (auto h : a.meshes) if (!keptMeshes.contains(packKey(h))) (void)res.release(h);
    }
    for (const auto& [k, a] : oldAssets) {
        (void)k;
        for (auto h : a.materials) if (!keptMaterials.contains(packKey(h))) (void)res.release(h);
    }
    for (const auto& [k, a] : oldAssets) {
        (void)k;
        for (auto h : a.textures) if (!keptTextures.contains(packKey(h))) (void)res.release(h);
    }
}

}  // namespace haniya::script
