#include "Internal.hpp"
#include <set>

namespace haniya::script {
void knowPacked(Instance& inst, std::span<const content::Packed> packed) {
    for (const auto& each : packed) {
        inst.contentKeys.emplace(each.node.key, inst.contentNodes.size());
        inst.contentNodes.push_back(each.node);
    }
    inst.packedNodes = inst.contentNodes.size();
}

std::string assetKeyOf(JSContext* ctx, JSValueConst v) {
    if (JS_IsString(v)) return jsReadString(ctx, v);
    if (JS_IsObject(v)) return jsReadStringProp(ctx, v, "__nodeKey");
    return {};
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

namespace {

}  // namespace

JSValue makeNodeRef(JSContext* ctx, const std::string& key, const std::string& op) {
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "__nodeKey", JS_NewStringLen(ctx, key.data(), key.size()));
    JS_SetPropertyStr(ctx, o, "key", JS_NewStringLen(ctx, key.data(), key.size()));
    JS_SetPropertyStr(ctx, o, "op", JS_NewStringLen(ctx, op.data(), op.size()));
    return o;
}

namespace {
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

bool hasNodeKey(const Instance& inst, const std::string& key) { return inst.contentKeys.contains(key); }

}  // namespace

const content::Node* findNodeByKey(const Instance& inst, const std::string& key) {
    const auto it = inst.contentKeys.find(key);
    return it == inst.contentKeys.end() ? nullptr : &inst.contentNodes[it->second];
}

namespace {
std::string freeKey(const Instance& inst) {
    auto number = inst.contentNodes.size();
    std::string key;
    do key = "__n" + std::to_string(number++);
    while (inst.packedNodes && hasNodeKey(inst, key));
    return key;
}

void addNode(JSContext* ctx, Instance& inst, content::Node node) {
    const auto key = node.key;
    inst.contentKeys.emplace(node.key, inst.contentNodes.size());
    inst.contentNodes.push_back(std::move(node));
    if (inst.build) inst.build->declared(ctx, BuildRun::Kind::Node, key);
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
    node.location = callerSource(ctx);
    node.internal = true;
    if (inst->generating) node.lifetime = inst->generating->lifetime;  // What a load generator makes is not static.

    int argIdx = 0;
    while (argIdx < argc) {
        const std::string ik = assetKeyOf(ctx, argv[argIdx]);
        if (ik.empty()) break;
        node.inputs.push_back(ik);
        ++argIdx;
    }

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
        if (auto err = readOperatorParams(ctx, argv[argIdx], opName, ops.at(opName), node)) return throwError(ctx, *err);
        if (auto err = applyOpts(argv[argIdx])) return throwError(ctx, *err);
        ++argIdx;
    }
    if (argIdx < argc && !JS_IsUndefined(argv[argIdx])) {
        if (!JS_IsObject(argv[argIdx]))
            return throwError(ctx, Error{ErrorCode::InvalidValue, opName, "expected options object"});
        if (auto err = applyOpts(argv[argIdx])) return throwError(ctx, *err);
    }

    if (node.key.empty()) {
        node.key = freeKey(*inst);
    } else if (const auto it = inst->contentKeys.find(node.key); it != inst->contentKeys.end() && it->second < inst->packedNodes &&
               opName.starts_with("asset.") && inst->contentNodes[it->second].op == opName && inst->contentNodes[it->second].options == node.options &&
               inst->contentNodes[it->second].params == node.params) {
        return makeNodeRef(ctx, node.key, opName);  // The build has loaded this file.
    } else if (hasNodeKey(*inst, node.key))
        return throwError(ctx, Error{ErrorCode::Conflict, node.key, "duplicate content node key"});
    if (node.memberPath.empty() && !node.internal) node.memberPath.push_back(node.key);
    const std::string key = node.key;
    addNode(ctx, *inst, std::move(node));
    return makeNodeRef(ctx, key, opName);
}

}  // namespace

JSValue defineAsset(JSContext* ctx, int argc, JSValueConst* argv, JSValueConst through, bool places) {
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
        auto generator = readGenerator(ctx, key, argc >= 3 ? argv[2] : JS_UNDEFINED);
        if (auto* err = std::get_if<Error>(&generator)) return throwError(ctx, *err);
        auto& about = std::get<Generating>(generator);
        about.through = through;
        about.places = places;
        if (!JS_IsUndefined(through)) about.audited = about.lifetime == content::Lifetime::Static;
        target = inst->build ? inst->build->generate(ctx, about, argv[1]) : runGenerator(ctx, *inst, about, argv[1]);
        if (JS_IsException(target)) return JS_EXCEPTION;
    } else {
        target = JS_DupValue(ctx, argv[1]);
    }
    const std::string srcKey = assetKeyOf(ctx, target);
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
    inst->copiedFrom = srcKey;
    addNode(ctx, *inst, std::move(copy));
    return makeNodeRef(ctx, key, op);
}

namespace {
JSValue jsDefineAsset(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) { return defineAsset(ctx, argc, argv, JS_UNDEFINED, false); }
// defineThrough(through, key, function, options, places)
JSValue jsDefineThrough(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    return defineAsset(ctx, argc > 3 && !JS_IsUndefined(argv[3]) ? 3 : 2, argv + 1, argv[0], argc > 4 && JS_ToBool(ctx, argv[4]));
}

JSValue jsGroupAdd(JSContext* ctx, JSValueConst thisVal, int argc, JSValueConst* argv) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->registering)
        return throwError(ctx, Error{ErrorCode::Locked, "Group.add", "assets must be defined at module load"});
    if (argc < 2 || !JS_IsString(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "Group.add", "expected group.add(key, node)"});
    const std::string seg = jsReadString(ctx, argv[0]);
    const std::string srcKey = assetKeyOf(ctx, argv[1]);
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
    inst->copiedFrom = srcKey;
    addNode(ctx, *inst, std::move(copy));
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

// Generated content ends up as render resources, so it shares their limit.
content::ByteLimit contentLimit(const Instance& inst) {
    const auto* resources = inst.host->services.resources;
    return {resources ? std::size_t(resources->limits().bytes) : std::size_t(1) << 30, "limits.resourceMemoryMiB"};
}

template<class Tag>
std::uint64_t packKey(render::Handle<Tag> h) noexcept {
    return (std::uint64_t(h.generation) << 32) | h.slot;
}

}  // namespace

JSValue declareNode(JSContext* ctx, Instance& inst, content::Node node) {
    node.key = freeKey(inst);
    node.internal = true;
    node.location = callerSource(ctx);
    if (inst.generating) node.lifetime = inst.generating->lifetime;
    const auto key = node.key, op = node.op;
    addNode(ctx, inst, std::move(node));
    return makeNodeRef(ctx, key, op);
}

void attachContentNatives(JSContext* ctx, JSValue native) {
    JS_SetPropertyStr(ctx, native, "defineAsset", JS_NewCFunction(ctx, jsDefineAsset, "defineAsset", 3));
    JS_SetPropertyStr(ctx, native, "compress", operatorFunction(ctx, "compress"));
    JS_SetPropertyStr(ctx, native, "defineThrough", JS_NewCFunction(ctx, jsDefineThrough, "defineThrough", 5));
}

void registerContentExports(JSContext* ctx, JSModuleDef* mod, Instance&) {
    for (const char* name : {"defineAsset", "group", "gen"}) JS_AddModuleExport(ctx, mod, name);
}

void attachContentModule(JSContext* ctx, JSModuleDef* mod, Instance& inst) {
    JS_SetModuleExport(ctx, mod, "defineAsset", JS_NewCFunction(ctx, jsDefineAsset, "defineAsset", 3));
    JS_SetModuleExport(ctx, mod, "group", JS_NewCFunction(ctx, jsCreateGroup, "group", 1));
    JSValue genObj = JS_NewObject(ctx);
    for (const auto& [opName, op] : inst.host->registry.operators()) {
        if (op.category == "scene") continue;
        JS_SetPropertyStr(ctx, genObj, opName.c_str(), operatorFunction(ctx, opName));
    }
    JS_SetModuleExport(ctx, mod, "gen", genObj);
}

JSValue operatorFunction(JSContext* ctx, std::string_view name) {
    JSValue text = JS_NewStringLen(ctx, name.data(), name.size());
    JSValue fn = JS_NewCFunctionData(ctx, jsGenOp, 2, 0, 1, &text);
    JS_FreeValue(ctx, text);
    return fn;
}

namespace {
// Calls each(key, asset) for the products of one type that `previous` does not have.
template<class T, class Each>
void changed(const Instance& inst, const Instance* previous, Each&& each) {
    if (!inst.contentGraph) return;
    const auto* before = previous && previous->contentGraph ? &previous->contentGraph->products() : nullptr;
    for (const auto& [key, product] : inst.contentGraph->products()) {
        const auto* asset = product.internal ? nullptr : std::get_if<T>(product.value.get());
        if (!asset) continue;
        if (before)
            if (const auto it = before->find(key); it != before->end() && it->second.value == product.value) continue;
        each(key, std::shared_ptr<const T>(product.value, asset));
    }
}
}  // namespace

Result<std::vector<std::function<void()>>> prepareFonts(const Instance& inst, const Instance* previous) {
    std::vector<std::function<void()>> publish;
    Status failed;
    changed<content::FontAsset>(inst, previous, [&](const std::string& key, const auto& font) {
        if (failed || !inst.host->services.prepareFont) return;
        auto ready = inst.host->services.prepareFont(key, *font);
        if (auto* err = std::get_if<Error>(&ready)) failed = *err;
        else publish.push_back(std::get<std::function<void()>>(std::move(ready)));
    });
    if (failed) return *failed;
    return publish;
}

void publishSounds(const Instance& inst, const Instance* previous) {
    if (inst.host->services.addSound)
        changed<content::SoundAsset>(inst, previous, inst.host->services.addSound);
}

namespace {
// After images, which they name. What scripts changed on a material stays until its description changes.
Status uploadSurfaces(Instance& inst, render::Resources::Transaction& tx, const Instance* replaced) {
    for (const auto& [key, product] : inst.contentGraph->products()) {
        const auto* surface = product.internal ? nullptr : std::get_if<content::SurfaceAsset>(product.value.get());
        if (!surface) continue;
        auto data = surface->data;
        for (const auto& t : surface->textures) {
            const auto image = inst.uploadedAssets.find(t.image);
            if (image == inst.uploadedAssets.end() || image->second.textures.empty()) return Error{ErrorCode::MissingInput, key + "." + t.name, "no image named " + t.image + " is defined"};
            (t.ofShader ? data.textures[t.name].texture : data.texture(*content::materialTexture(t.name))) = image->second.textures.front();
        }
        auto& asset = inst.uploadedAssets[key];
        asset.key = key;
        if (replaced) {
            const auto before = replaced->uploadedAssets.find(key);
            if (before != replaced->uploadedAssets.end() && before->second.materials.size() == 1 && inst.host->services.resources->material(before->second.materials[0])) {
                asset.materials = before->second.materials;
                if (replaced->contentGraph->products().at(key).value != product.value)
                    if (auto err = tx.replace(asset.materials[0], std::move(data))) return err;
                continue;
            }
        }
        auto made = tx.material(std::move(data), key);
        if (auto* err = std::get_if<Error>(&made)) return *err;
        asset.materials.push_back(std::get<render::MaterialHandle>(made));
    }
    return {};
}
}  // namespace

Status evaluateAndUploadContent(Instance& inst, render::Resources::Transaction* tx, const Instance* replaced) {
    if (inst.contentNodes.empty()) return {};
    const auto* previous = replaced ? &replaced->uploadedAssets : nullptr;
    inst.contentGraph = std::make_unique<content::Graph>(inst.entry, contentLimit(inst));
    if (replaced && replaced->contentGraph) inst.contentGraph->reuse(*replaced->contentGraph);
    if (inst.host->services.packed) inst.contentGraph->provide(*inst.host->services.packed);
    if (auto err = inst.contentGraph->update(inst.host->registry, inst.contentNodes,
                                             inst.host->simulation->seed(), inst.host->simulation->tick(),
                                             inst.host->services.readFile))
        return err;
    if (!tx) return {};
    if (inst.host->services.levels) inst.contentGraph->addLevels();
    const auto* res = inst.host->services.resources;
    for (const auto& [key, product] : inst.contentGraph->products()) {
        if (product.internal || !product.value) continue;
        const UploadedAsset* prev = nullptr;
        if (previous) {
            if (auto pit = previous->find(key); pit != previous->end()) prev = &pit->second;
        }
        UploadedAsset asset;
        asset.key = key;
        if (const auto* model = std::get_if<content::ModelAsset>(product.shown().get())) {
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
                auto data = content::bound(model->materials[i], asset.textures);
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
    return uploadSurfaces(inst, *tx, replaced);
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
    // Entities and script materials may still use them; the sweep frees each one after its last use.
    auto tx = res.begin();
    for (const auto& [k, a] : oldAssets) {
        for (auto h : a.meshes) if (!keptMeshes.contains(packKey(h))) (void)tx.release(h);
        for (auto h : a.materials) if (!keptMaterials.contains(packKey(h))) (void)tx.release(h);
        for (auto h : a.textures) if (!keptTextures.contains(packKey(h))) (void)tx.release(h);
    }
    (void)tx.commit();
}

}  // namespace haniya::script
