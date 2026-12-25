// Declaring content while modules load: gen.*, group and defineAsset.
#include "Internal.hpp"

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

// What gen.*, asset.* and defineAsset take besides parameters, without the key.
Status readNodeOptions(JSContext* ctx, JSValueConst obj, const std::string& where, content::Node& node) {
    auto lt = parseLifetimeOpt(ctx, obj);
    if (auto* err = std::get_if<Error>(&lt)) return *err;
    if (auto v = std::get<std::optional<content::Lifetime>>(lt)) node.lifetime = *v;
    JSValue seed = JS_GetPropertyStr(ctx, obj, "seed");
    if (!JS_IsUndefined(seed)) {
        auto value = unpackSeed64(ctx, seed, where + ".seed");
        JS_FreeValue(ctx, seed);
        if (auto* err = std::get_if<Error>(&value)) return *err;
        node.seed = std::get<std::uint64_t>(value);
    }
    JSValue member = JS_GetPropertyStr(ctx, obj, "member");
    if (!JS_IsUndefined(member)) {
        auto err = parseMemberPath(ctx, member, node.memberPath, where + ".member");
        JS_FreeValue(ctx, member);
        if (err) return err;
    }
    if (auto err = jsOptBool(ctx, obj, "onDemand", node.onDemand, where + ".onDemand")) return err;
    if (node.onDemand && node.lifetime == content::Lifetime::Dynamic)
        return Error{ErrorCode::InvalidValue, where + ".onDemand", "goes with the lifetimes static and load; dynamic content is made again with every step"};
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
        if (auto err = readNodeOptions(ctx, obj, opName, node)) return err;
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
        return throwError(ctx, keyTaken(*inst, node.key));
    if (node.memberPath.empty() && !node.internal) node.memberPath.push_back(node.key);
    const std::string key = node.key;
    addNode(ctx, *inst, std::move(node));
    return makeNodeRef(ctx, key, opName);
}

}  // namespace

namespace {
// What names a generator that waits has one of its own that waits.
void waitToo(Instance& inst, const std::string& key, const std::string& source) {
    const auto it = inst.waiting.find(source);
    if (it == inst.waiting.end()) return;
    auto also = it->second;
    also.about.key = key;
    also.about.through = JS_DupValue(inst.ctx, also.about.through);
    also.fn = JS_DupValue(inst.ctx, also.fn);
    also.options = JS_DupValue(inst.ctx, also.options);
    inst.waiting.emplace(key, std::move(also));
}

// The content node `source` with a name of its own and what the options of defineAsset say.
Result<content::Node> nameNode(JSContext* ctx, const Instance& inst, const std::string& key, const std::string& source, JSValueConst options) {
    if (source.empty()) return Error{ErrorCode::InvalidValue, key, "defineAsset requires a content node"};
    const content::Node* found = findNodeByKey(inst, source);
    if (!found) return Error{ErrorCode::MissingInput, key, "referenced content node not found"};
    content::Node copy = *found;
    copy.key = key;
    copy.internal = copy.onDemand = false;
    if (copy.memberPath.empty()) copy.memberPath = {key};
    if (JS_IsUndefined(options)) return copy;
    if (!JS_IsObject(options)) return Error{ErrorCode::InvalidValue, key, "defineAsset options must be an object"};
    if (auto err = readNodeOptions(ctx, options, key, copy)) return *err;
    return copy;
}
}  // namespace

Error keyTaken(const Instance& inst, const std::string& key) {
    const auto& first = inst.contentNodes[inst.contentKeys.at(key)];
    return {ErrorCode::Conflict, key, "duplicate asset key: " + (first.location.empty() ? first.op + " has it" : first.op + " at " + first.location + " has it") + "; meshes, images, sounds and models share their keys"};
}

JSValue defineAsset(JSContext* ctx, int argc, JSValueConst* argv, JSValueConst through, bool places) {
    auto* inst = static_cast<Instance*>(JS_GetContextOpaque(ctx));
    if (!inst || !inst->registering)
        return throwError(ctx, Error{ErrorCode::Locked, "defineAsset", "assets must be defined at module load"});
    if (argc < 2 || !JS_IsString(argv[0]))
        return throwError(ctx, Error{ErrorCode::InvalidValue, "defineAsset", "expected defineAsset(key, nodeOrFn, opts?)"});
    const std::string key = jsReadString(ctx, argv[0]);
    if (key.empty()) return throwError(ctx, Error{ErrorCode::InvalidValue, "defineAsset", "the key is empty"});
    if (hasNodeKey(*inst, key)) return throwError(ctx, keyTaken(*inst, key));
    JSValue target = JS_UNDEFINED;
    if (JS_IsFunction(ctx, argv[1])) {
        auto generator = readGenerator(ctx, key, argc >= 3 ? argv[2] : JS_UNDEFINED);
        if (auto* err = std::get_if<Error>(&generator)) return throwError(ctx, *err);
        auto& about = std::get<Generating>(generator);
        about.through = through;
        about.places = places;
        if (!JS_IsUndefined(through)) about.audited = about.lifetime == content::Lifetime::Static;
        if (about.onDemand && about.lifetime == content::Lifetime::Load && inst->defers) {
            // Runs when the game asks for the asset, in the heap of another thread, where this is found again by the module.
            const auto place = callerLocation(ctx);
            const auto options = argc >= 3 ? argv[2] : JS_UNDEFINED;
            about.through = JS_DupValue(ctx, through);
            content::Node node;
            node.key = key;
            node.location = callerSource(ctx);
            node.lifetime = content::Lifetime::Load;
            node.onDemand = true;
            node.memberPath = {key};
            inst->waiting.emplace(key, Instance::Waiting{about, place.substr(0, place.rfind(':', place.rfind(':') - 1)), JS_DupValue(ctx, argv[1]), JS_DupValue(ctx, options)});
            addNode(ctx, *inst, std::move(node));
            return makeNodeRef(ctx, key, {});
        }
        target = inst->build ? inst->build->generate(ctx, about, argv[1]) : runGenerator(ctx, *inst, about, argv[1]);
        if (JS_IsException(target)) return JS_EXCEPTION;
    } else {
        target = JS_DupValue(ctx, argv[1]);
    }
    const std::string srcKey = assetKeyOf(ctx, target);
    JS_FreeValue(ctx, target);
    auto named = nameNode(ctx, *inst, key, srcKey, argc >= 3 ? argv[2] : JS_UNDEFINED);
    if (auto* err = std::get_if<Error>(&named)) return throwError(ctx, *err);
    auto& node = std::get<content::Node>(named);
    const std::string op = node.op;
    inst->copiedFrom = srcKey;
    inst->copies.emplace(key, srcKey);
    if (node.op.empty()) waitToo(*inst, key, srcKey);
    addNode(ctx, *inst, std::move(node));
    return makeNodeRef(ctx, key, op);
}

// Runs the generators that wait among what `roots` are made of, and puts what they return in their place.
Status runWaiting(Instance& inst, const std::vector<std::string>& roots) {
    auto* ctx = inst.ctx;
    for (;;) {
        Instance::Waiting* next = nullptr;
        std::size_t place = 0;
        for (const auto i : madeOf(inst, roots))
            if (const auto it = inst.waiting.find(inst.contentNodes[i].key); it != inst.waiting.end() && inst.contentNodes[i].op.empty()) {
                next = &it->second, place = i;
                break;
            }
        if (!next) return {};
        const auto key = inst.contentNodes[place].key;
        const bool loading = std::exchange(inst.registering, true);
        inst.recipes.clear(), inst.sharedContent.clear();  // Each names what it makes for itself.
        JSValue made = runGenerator(ctx, inst, next->about, next->fn);
        inst.registering = loading;
        if (JS_IsException(made)) return formatException(ctx, inst, next->module);
        const auto source = assetKeyOf(ctx, made);
        JS_FreeValue(ctx, made);
        if (const auto* other = findNodeByKey(inst, source); other && other->op.empty())
            if (auto err = runWaiting(inst, {source})) return err;
        auto named = nameNode(ctx, inst, key, source, next->options);
        if (auto* err = std::get_if<Error>(&named)) return *err;
        inst.contentNodes[place] = std::get<content::Node>(std::move(named));
    }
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
        return throwError(ctx, keyTaken(*inst, joined));
    const content::Node* found = findNodeByKey(*inst, srcKey);
    if (!found)
        return throwError(ctx, Error{ErrorCode::MissingInput, joined, "content node not found"});
    content::Node copy = *found;
    copy.key = joined;
    copy.internal = false;
    inst->copies.emplace(joined, srcKey);
    if (copy.op.empty()) waitToo(*inst, joined, srcKey);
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

}  // namespace

std::vector<std::size_t> madeOf(const Instance& inst, const std::vector<std::string>& roots) {
    std::vector<std::size_t> out;
    std::vector<bool> seen(inst.contentNodes.size());
    struct Visit { std::size_t node, input = 0; };
    std::vector<Visit> open;
    const auto visit = [&](const std::string& key) {
        const auto it = inst.contentKeys.find(key);
        if (it == inst.contentKeys.end() || seen[it->second]) return;  // Graph says what is missing or goes in circles.
        seen[it->second] = true;
        open.push_back({it->second});
    };
    for (const auto& root : roots) {
        visit(root);
        while (!open.empty()) {
            auto& top = open.back();
            const auto& inputs = inst.contentNodes[top.node].inputs;
            if (top.input < inputs.size()) {
                visit(inputs[top.input++]);
            } else {
                out.push_back(top.node);
                open.pop_back();
            }
        }
    }
    return out;
}

std::vector<std::string> startRoots(const Instance& inst) {
    std::vector<std::string> out = inst.host->services.startContent;
    for (const auto& node : inst.contentNodes) if (!node.internal && !node.onDemand) out.push_back(node.key);
    return out;
}

void settleOnDemand(Instance& inst) {
    if (std::none_of(inst.contentNodes.begin(), inst.contentNodes.end(), [](const auto& n) { return n.onDemand; })) return;
    const auto file = [](const content::Node& n) { return n.op.starts_with("asset.") && !n.internal && !n.onDemand; };
    // What a name was given to counts like an input.
    const auto usedBy = [&](const auto& picks) {
        std::vector<std::string> roots;
        for (const auto& n : inst.contentNodes) if (picks(n)) roots.push_back(n.key);
        for (std::size_t i = 0; i < roots.size(); ++i)
            if (const auto from = inst.copies.find(roots[i]); from != inst.copies.end()) roots.push_back(from->second);
        std::set<std::size_t> out;
        for (const auto i : madeOf(inst, roots)) out.insert(i);
        return out;
    };
    const auto later = usedBy([](const auto& n) { return n.onDemand; });
    const auto first = usedBy([&](const auto& n) { return !n.internal && !n.onDemand && !file(n); });
    for (const auto i : later)
        if (file(inst.contentNodes[i]) && !first.contains(i)) inst.contentNodes[i].onDemand = true;
}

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
}  // namespace haniya::script
