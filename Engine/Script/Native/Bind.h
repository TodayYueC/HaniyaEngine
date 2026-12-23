/* Second half of Bridge.h: describing compiled functions to the tools and giving them their machine code. */

static void hn_hash(uint64_t *h, const void *data, size_t size)
{
    const uint8_t *p = data;
    size_t i;
    for (i = 0; i < size; i++)
        *h = (*h ^ p[i]) * 0x100000001b3ull;
}

static void hn_hash_atom(JSContext *ctx, uint64_t *h, JSAtom atom)
{
    const char *text = atom == JS_ATOM_NULL ? NULL : JS_AtomToCString(ctx, atom);
    hn_hash(h, text ? text : "", text ? strlen(text) + 1 : 1);
    JS_FreeCString(ctx, text);
}

/* Atoms are numbers that differ from run to run: their text is what counts. */
static uint64_t hn_digest(JSContext *ctx, JSFunctionBytecode *b)
{
    uint64_t h = 0xcbf29ce484222325ull;
    int pos, i;
    const int shape[] = { b->arg_count, b->var_count, b->defined_arg_count, b->stack_size, b->var_ref_count,
                          b->closure_var_count, b->cpool_count, b->func_kind, b->is_strict_mode,
                          b->is_derived_class_constructor, b->byte_code_len };
    hn_hash(&h, shape, sizeof(shape));
    for (pos = 0; pos < b->byte_code_len; ) {
        const uint8_t *code = b->byte_code_buf + pos;
        const JSOpCode *info = &short_opcode_info(*code);
        switch (info->fmt) {
        case OP_FMT_atom:
        case OP_FMT_atom_u8:
        case OP_FMT_atom_u16:
        case OP_FMT_atom_label_u8:
        case OP_FMT_atom_label_u16:
            hn_hash(&h, code, 1);
            hn_hash_atom(ctx, &h, get_u32(code + 1));
            hn_hash(&h, code + 5, info->size - 5);
            break;
        default:
            hn_hash(&h, code, info->size);
        }
        pos += info->size;
    }
    for (i = 0; i < b->arg_count + b->var_count; i++) {
        const int flags[] = { b->vardefs[i].is_captured, b->vardefs[i].is_captured ? b->vardefs[i].var_ref_idx : 0 };
        hn_hash(&h, flags, sizeof(flags));
    }
    for (i = 0; i < b->closure_var_count; i++) {
        const int from[] = { b->closure_var[i].closure_type, b->closure_var[i].var_idx };
        hn_hash(&h, from, sizeof(from));
    }
    for (i = 0; i < b->cpool_count; i++) {
        JSValue v = b->cpool[i];
        const int tag = JS_VALUE_GET_NORM_TAG(v);
        hn_hash(&h, &tag, sizeof(tag));
        if (tag == JS_TAG_INT || tag == JS_TAG_FLOAT64) {
            const double d = tag == JS_TAG_INT ? JS_VALUE_GET_INT(v) : JS_VALUE_GET_FLOAT64(v);
            hn_hash(&h, &d, sizeof(d));
        }
    }
    return h;
}

typedef struct HnList { JSFunctionBytecode **items; int *parents; int count, size; } HnList;

static void hn_visit(JSContext *ctx, HnList *list, JSFunctionBytecode *b, int parent)
{
    int i, self = list->count;
    if (list->count == list->size) {
        list->size = list->size * 2 + 16;
        list->items = js_realloc(ctx, list->items, list->size * sizeof(*list->items));
        list->parents = js_realloc(ctx, list->parents, list->size * sizeof(*list->parents));
        if (!list->items || !list->parents)
            abort();
    }
    list->items[self] = b;
    list->parents[self] = parent;
    list->count++;
    for (i = 0; i < b->cpool_count; i++)
        if (JS_VALUE_GET_TAG(b->cpool[i]) == JS_TAG_FUNCTION_BYTECODE)
            hn_visit(ctx, list, JS_VALUE_GET_PTR(b->cpool[i]), self);
}

static HnList hn_functions(JSContext *ctx, JSValueConst compiled)
{
    HnList list = { 0 };
    JSValueConst code = compiled;
    if (JS_VALUE_GET_TAG(code) == JS_TAG_MODULE)
        code = ((JSModuleDef *)JS_VALUE_GET_PTR(code))->func_obj;
    if (JS_VALUE_GET_TAG(code) == JS_TAG_OBJECT) /* Already linked. */
        hn_visit(ctx, &list, JS_VALUE_GET_OBJ(code)->u.func.function_bytecode, -1);
    else if (JS_VALUE_GET_TAG(code) == JS_TAG_FUNCTION_BYTECODE)
        hn_visit(ctx, &list, JS_VALUE_GET_PTR(code), -1);
    return list;
}

HnFunctionView *hnDescribe(JSContext *ctx, JSValueConst compiled, int *count)
{
    HnList list = hn_functions(ctx, compiled);
    HnFunctionView *views = js_mallocz(ctx, (list.count + 1) * sizeof(*views));
    int n, i, k, column;
    if (!views)
        abort();
    for (n = 0; n < list.count; n++) {
        JSFunctionBytecode *b = list.items[n];
        HnFunctionView *f = &views[n];
        f->parent = list.parents[n];
        f->name = b->func_name;
        f->code = b->byte_code_buf;
        f->size = b->byte_code_len;
        f->arguments = b->arg_count;
        f->variables = b->var_count;
        f->stack = b->stack_size;
        f->references = b->var_ref_count;
        f->outerCount = b->closure_var_count;
        f->constantCount = b->cpool_count;
        f->plain = b->func_kind == JS_FUNC_NORMAL;
        f->strict = b->is_strict_mode;
        f->line = find_line_num(ctx, b, 0, &column);
        f->digest = hn_digest(ctx, b);
        f->locals = js_mallocz(ctx, (b->arg_count + b->var_count + 1) * sizeof(*f->locals));
        f->outer = js_mallocz(ctx, (b->closure_var_count + 1) * sizeof(*f->outer));
        f->constants = js_mallocz(ctx, (b->cpool_count + 1) * sizeof(*f->constants));
        if (!f->locals || !f->outer || !f->constants)
            abort();
        for (i = 0; i < b->arg_count + b->var_count; i++) {
            f->locals[i].name = b->vardefs[i].var_name;
            f->locals[i].captured = b->vardefs[i].is_captured;
            f->locals[i].reference = b->vardefs[i].var_ref_idx;
        }
        for (i = 0; i < b->closure_var_count; i++) {
            const JSClosureVar *cv = &b->closure_var[i];
            f->outer[i].name = cv->var_name;
            f->outer[i].index = cv->var_idx;
            f->outer[i].from = cv->closure_type == JS_CLOSURE_LOCAL ? HN_FROM_LOCAL
                             : cv->closure_type == JS_CLOSURE_ARG ? HN_FROM_ARGUMENT
                             : cv->closure_type == JS_CLOSURE_REF ? HN_FROM_OUTER
                             : cv->closure_type == JS_CLOSURE_MODULE_DECL ? HN_FROM_MODULE
                             : cv->closure_type == JS_CLOSURE_MODULE_IMPORT ? HN_FROM_IMPORT : HN_FROM_ELSEWHERE;
        }
        for (i = 0; i < b->cpool_count; i++) {
            JSValue v = b->cpool[i];
            HnConstantView *c = &f->constants[i];
            switch (JS_VALUE_GET_NORM_TAG(v)) {
            case JS_TAG_INT: c->kind = HN_NUMBER; c->number = JS_VALUE_GET_INT(v); break;
            case JS_TAG_FLOAT64: c->kind = HN_NUMBER; c->number = JS_VALUE_GET_FLOAT64(v); break;
            case JS_TAG_STRING: c->kind = HN_STRING; break;
            case JS_TAG_FUNCTION_BYTECODE:
                c->kind = HN_CODE;
                for (k = n + 1; k < list.count && list.items[k] != JS_VALUE_GET_PTR(v); k++)
                    ;
                c->function = k;
                break;
            default: c->kind = HN_OTHER;
            }
        }
    }
    *count = list.count;
    js_free(ctx, list.items);
    js_free(ctx, list.parents);
    return views;
}

void hnForget(JSContext *ctx, HnFunctionView *views, int count)
{
    int i;
    for (i = 0; i < count; i++) {
        js_free(ctx, views[i].locals);
        js_free(ctx, views[i].outer);
        js_free(ctx, views[i].constants);
    }
    js_free(ctx, views);
}

const char *hnAtomText(JSContext *ctx, uint32_t atom)
{
    return atom == JS_ATOM_NULL ? NULL : JS_AtomToCString(ctx, atom);
}

/* ---- Built-in functions whose replacement compiled code has to notice. */

static void hn_watch(JSContext *ctx, JSValueConst obj, JSAtom atom)
{
    JSRuntime *rt = ctx->rt;
    JSObject *p = JS_VALUE_GET_OBJ(obj);
    JSProperty *pr;
    JSShapeProperty *prs;
    JSShape *sh;
    uint32_t h;
    int i;
    prs = find_own_property(&pr, p, atom);
    if (prs && (prs->flags & JS_PROP_TMASK) == JS_PROP_AUTOINIT) { /* It comes into being when first read. */
        if (JS_AutoInitProperty(ctx, p, atom, pr, prs))
            abort();
        prs = find_own_property(&pr, p, atom);
    }
    if (!prs || (prs->flags & JS_PROP_LENGTH))
        return;
    if (js_shape_prepare_update(ctx, p, &prs))
        abort();
    prs->flags |= JS_PROP_LENGTH; /* Keeps every write away from the short way, see HN_WATCHED. */
    sh = p->shape;
    h = shape_initial_hash(sh->proto);
    for (i = 0, prs = get_shape_prop(sh); i < sh->prop_count; i++, prs++) {
        h = shape_hash(h, prs->atom);
        h = shape_hash(h, prs->flags);
    }
    sh->hash = h;
    sh->is_hashed = true;
    js_shape_hash_link(rt, sh);
}

static void hn_watch_all(JSContext *ctx, JSValue *held)
{
    static const char *const maths[] = {
        "acos", "asin", "atan", "cos", "exp", "log", "sin", "tan", "cosh", "sinh", "tanh", "acosh", "asinh", "atanh",
        "expm1", "log1p", "log2", "log10", "cbrt", "round", "sqrt", "atan2", "pow", "floor", "ceil", "trunc", "abs",
        "sign", "fround", "min", "max", "imul", "clz32" }; /* Not random: games and packages replace it. */
    JSValue math = JS_GetPropertyStr(ctx, ctx->global_obj, "Math"), typed;
    size_t i;
    hn_watch(ctx, ctx->class_proto[JS_CLASS_ARRAY_ITERATOR], JS_ATOM_next);
    hn_watch(ctx, ctx->class_proto[JS_CLASS_ARRAY], JS_ATOM_Symbol_iterator);
    typed = JS_GetPrototype(ctx, ctx->class_proto[JS_CLASS_FLOAT32_ARRAY]);
    hn_watch(ctx, typed, JS_ATOM_length);
    JS_FreeValue(ctx, typed);
    for (i = 0; i < countof(maths); i++) {
        JSAtom atom = JS_NewAtom(ctx, maths[i]);
        hn_watch(ctx, math, atom);
        held[i + 1] = JS_GetProperty(ctx, math, atom);
        JS_FreeAtom(ctx, atom);
    }
    held[0] = math;
    {
        JSAtom atom = JS_NewAtom(ctx, "Math");
        hn_watch(ctx, ctx->global_obj, atom);
        JS_FreeAtom(ctx, atom);
    }
    ctx->rt->native_next = JS_GetProperty(ctx, ctx->class_proto[JS_CLASS_ARRAY_ITERATOR], JS_ATOM_next);
}

static void *hn_c_function(JSContext *ctx, JSValueConst obj, const char *name)
{
    JSValue f = JS_GetPropertyStr(ctx, obj, name);
    void *function = JS_VALUE_GET_TAG(f) == JS_TAG_OBJECT && JS_VALUE_GET_OBJ(f)->class_id == JS_CLASS_C_FUNCTION
                         ? *(void **)&JS_VALUE_GET_OBJ(f)->u.cfunc.c_function : NULL;
    JS_FreeValue(ctx, f);
    return function;
}

static HnUnit *hn_unit(JSContext *ctx, const HnImage *image)
{
    JSRuntime *rt = ctx->rt;
    HnUnit *u = rt->native_unit;
    if (u)
        return u;
    u = js_mallocz_rt(rt, sizeof(*u));
    if (!u)
        return NULL;
    u->api = &hn_api;
    u->ctx = ctx;
    u->polls = &ctx->interrupt_counter;
    u->moved = &rt->native_moved;
    u->prototypes = &rt->native_prototypes;
    u->stackLimit = &rt->stack_limit;
    u->frames = (HnFrame **)&rt->current_stack_frame;
    u->ics = js_mallocz_rt(rt, (image->icCount + 1) * sizeof(*u->ics));
    u->atoms = js_mallocz_rt(rt, (image->atomCount + 1) * sizeof(*u->atoms));
    u->constants = js_mallocz_rt(rt, (image->constantCount + 1) * sizeof(*u->constants));
    u->result = JS_UNDEFINED;
    if (!u->ics || !u->atoms || !u->constants)
        return NULL;
    u->icCount = image->icCount;
    u->known[HN_MAP_GET] = hn_c_function(ctx, ctx->class_proto[JS_CLASS_MAP], "get");
    u->known[HN_ARRAY_PUSH] = hn_c_function(ctx, ctx->class_proto[JS_CLASS_ARRAY], "push");
    u->arrays = js_dup_shape(ctx->array_shape);
    hn_watch_all(ctx, u->maths);
    rt->native_unit = u;
    return u;
}

static void hn_release(JSRuntime *rt)
{
    HnUnit *u = rt->native_unit;
    uint32_t i;
    if (!u)
        return;
    for (i = 0; i < u->icCount; i++)
        hn_forget(rt, &u->ics[i]);
    for (i = 0; i < countof(u->maths); i++)
        JS_FreeValueRT(rt, u->maths[i]);
    js_free_shape(rt, u->arrays);
    JS_FreeValueRT(rt, rt->native_next);
    js_free_rt(rt, u->ics);
    js_free_rt(rt, u->atoms);
    js_free_rt(rt, u->constants);
    js_free_rt(rt, u);
    rt->native_unit = NULL;
}

int hnBind(JSContext *ctx, JSValueConst compiled, const char *name, const HnImage *image)
{
    const HnModule *module = NULL;
    HnUnit *u;
    HnList list;
    uint32_t m, i;
    int n, bound = 0;
    if (image->abi != HN_ABI || image->sizeOfApi != sizeof(HnApi) || strcmp(image->runtime, JS_GetVersion()))
        return -1;
    for (m = 0; m < image->moduleCount && !module; m++)
        if (!strcmp(image->modules[m].name, name))
            module = &image->modules[m];
    if (!module)
        return 0;
    u = hn_unit(ctx, image);
    if (!u)
        return -1;
    list = hn_functions(ctx, compiled);
    if (list.count != (int)module->count)
        bound = -1;
    for (n = 0; n < list.count && bound >= 0; n++) {
        const HnFunction *f = &image->functions[module->first + n];
        JSFunctionBytecode *b = list.items[n];
        if (!f->entry)
            continue;
        if (f->digest != hn_digest(ctx, b)) {
            bound = -1;
            break;
        }
        for (i = f->atoms; i < f->atoms + f->atomCount; i++)
            u->atoms[i] = get_u32(b->byte_code_buf + image->atoms[i]);
        for (i = f->constants; i < f->constants + f->constantCount; i++)
            u->constants[i] = b->cpool[image->constants[i]];
        b->native = f->entry;
        b->native_unit = u;
        b->native_bytes = b->byte_code_buf;
        ++bound;
    }
    if (bound < 0)
        for (n = 0; n < list.count; n++)
            list.items[n]->native = NULL;
    js_free(ctx, list.items);
    js_free(ctx, list.parents);
    return bound;
}

void hnCounts(JSRuntime *rt, uint32_t *rests, uint32_t *retired)
{
    *rests = rt->native_unit ? rt->native_unit->rests : 0;
    *retired = rt->native_unit ? rt->native_unit->retired : 0;
}
