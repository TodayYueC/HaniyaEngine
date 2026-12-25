/* The end of the patched quickjs.c (cmake/QuickJs.cmake): what compiled scripts call, and how they are bound to
   the functions of a module. Everything here runs with the runtime's own functions. */
#include "Abi.h"
#include "Describe.h"

#define HN_SAME(type, field, view, name) _Static_assert(offsetof(type, field) == offsetof(view, name), #field)
HN_SAME(JSObject, class_id, HnObjectView, kind);
HN_SAME(JSObject, shape, HnObjectView, shape);
HN_SAME(JSObject, prop, HnObjectView, properties);
HN_SAME(JSObject, u.array.u, HnObjectView, u.array.data);
HN_SAME(JSObject, u.array.count, HnObjectView, u.array.count);
HN_SAME(JSObject, u.func.function_bytecode, HnObjectView, u.function.code);
HN_SAME(JSObject, u.func.var_refs, HnObjectView, u.function.variables);
HN_SAME(JSObject, u.cfunc.c_function, HnObjectView, u.native.function);
HN_SAME(JSShape, prop_count, HnShape, count);
HN_SAME(JSShape, proto, HnShape, proto);
HN_SAME(JSVarRef, pvalue, HnVarRef, pvalue);
HN_SAME(JSFunctionBytecode, native, HnCode, native);
HN_SAME(JSFunctionBytecode, native_unit, HnCode, unit);
HN_SAME(JSFunctionBytecode, native_bytes, HnCode, bytes);
HN_SAME(JSStackFrame, cur_func, HnFrame, function);
HN_SAME(JSStackFrame, arg_buf, HnFrame, arguments);
HN_SAME(JSStackFrame, var_buf, HnFrame, variables);
HN_SAME(JSStackFrame, var_refs, HnFrame, references);
HN_SAME(JSStackFrame, cur_pc, HnFrame, pc);
HN_SAME(JSStackFrame, var_ref_count, HnFrame, referenceCount);
HN_SAME(JSStackFrame, arg_count, HnFrame, argumentCount);
HN_SAME(JSStackFrame, is_strict_mode, HnFrame, strict);
HN_SAME(JSStackFrame, is_constructor, HnFrame, constructor);
HN_SAME(JSStackFrame, cur_sp, HnFrame, top);
HN_SAME(JSStackFrame, cur_gc_obj, HnFrame, owner);
_Static_assert(sizeof(JSStackFrame) == offsetof(HnFrame, unit), "JSStackFrame");
_Static_assert(sizeof(JSProperty) == sizeof(JSValue) && offsetof(JSProperty, u.value) == 0, "JSProperty");
_Static_assert(offsetof(JSMallocBlockHeader, user_data) - offsetof(JSMallocBlockHeader, ref_count) == sizeof(int), "ref_count");
_Static_assert((int)JS_CLASS_ARRAY == HN_ARRAY && (int)JS_CLASS_C_FUNCTION == HN_C_FUNCTION && (int)JS_CLASS_BYTECODE_FUNCTION == HN_FUNCTION &&
               (int)JS_CLASS_UINT8C_ARRAY == HN_U8C && (int)JS_CLASS_FLOAT32_ARRAY == HN_F32 && (int)JS_CLASS_FLOAT64_ARRAY == HN_F64 &&
               (int)JS_CLASS_MAP == HN_MAP && (int)JS_CLASS_SET == HN_SET, "class ids");

/* ---- Back to the interpreter. */

static JSValue hn_resume(HnFrame *f, HnRest rest, int thrown)
{
    f->rest = rest;
    f->thrown = thrown == 1;
    if (!thrown) {
        JSFunctionBytecode *b = (JSFunctionBytecode *)f->code;
        ++f->unit->rests;
        if (f->unit->ctx->rt->native_moved) { /* For good, so the function is better off interpreted from the start. */
            b->native = NULL;
            ++f->unit->retired;
        }
    }
    return JS_CallInternal(f->unit->ctx, JS_MKPTR(JS_TAG_INT, f), JS_UNDEFINED, JS_UNDEFINED,
                           0, NULL, JS_CALL_FLAG_NATIVE);
}

/* ---- Properties. */

static void hn_forget(JSRuntime *rt, HnIc *ic)
{
    if (ic->shape)
        js_free_shape(rt, ic->shape);
    if (ic->middle)
        js_free_shape(rt, ic->middle);
    if (ic->last)
        js_free_shape(rt, ic->last);
    ic->shape = ic->middle = ic->last = NULL;
    ic->holder = ic->between = NULL;
}

static int hn_find(JSContext *ctx, HnIc *ic, JSValueConst obj, JSAtom atom, JSValue *out)
{
    JSObject *chain[3], *p;
    int n, object = JS_VALUE_GET_TAG(obj) == JS_TAG_OBJECT;
    if (__JS_AtomIsTaggedInt(atom))
        return 0;
    if (object) {
        p = JS_VALUE_GET_OBJ(obj);
    } else {  /* A method of a string or number. */
        JSValueConst proto;
        if (JS_IsNull(obj) || JS_IsUndefined(obj) || (JS_VALUE_GET_TAG(obj) == JS_TAG_STRING && atom == JS_ATOM_length))
            return 0;
        proto = JS_GetPrototypePrimitive(ctx, obj);
        if (JS_VALUE_GET_TAG(proto) != JS_TAG_OBJECT)
            return 0;
        p = JS_VALUE_GET_OBJ(proto);
    }
    for (n = 0; p; ++n, p = p->shape->proto) {
        JSProperty *pr;
        JSShapeProperty *prs = find_own_property(&pr, p, atom);
        if (n < 3)
            chain[n] = p;
        if (!prs) {
            if (p->is_exotic && p->class_id != JS_CLASS_ARRAY)
                return 0;
            continue;
        }
        if (prs->flags & JS_PROP_TMASK)
            return 0;
        if (object && n < 3 && p->shape->is_hashed && chain[0]->shape->is_hashed &&
            (n < 2 || chain[1]->shape->is_hashed) && ic->misses < 1000) {
            ++ic->misses;
            hn_forget(ctx->rt, ic);
            ic->index = pr - p->prop;
            ic->shape = js_dup_shape(chain[0]->shape);
            if (n) {
                ic->holder = p;
                ic->last = js_dup_shape(p->shape);
            }
            if (n == 2) {
                ic->between = chain[1];
                ic->middle = js_dup_shape(chain[1]->shape);
            }
        }
        *out = js_dup(pr->u.value);
        return 1;
    }
    *out = JS_UNDEFINED;
    return 1;
}

static JSValue hn_load(JSContext *ctx, HnIc *ic, JSValueConst obj, JSAtom atom)
{
    JSValue self, val;
    if (hn_find(ctx, ic, obj, atom, &val))
        return val;
    /* A getter may let go of the object. */
    self = js_dup(obj);
    val = JS_GetPropertyInternal(ctx, self, atom, self, false);
    JS_FreeValue(ctx, self);
    return val;
}

static int hn_find_element(JSContext *ctx, JSValueConst obj, JSValueConst key, JSValue *out)
{
    int tag = JS_VALUE_GET_TAG(key), found = 0;
    JSObject *p;
    JSAtom atom;
    if (tag != JS_TAG_INT && tag != JS_TAG_STRING && tag != JS_TAG_SYMBOL && !JS_TAG_IS_FLOAT64(tag))
        return 0;
    if (JS_VALUE_GET_TAG(obj) == JS_TAG_STRING) {
        if (tag != JS_TAG_INT || JS_VALUE_GET_INT(key) < 0 || (uint32_t)JS_VALUE_GET_INT(key) >= JS_VALUE_GET_STRING(obj)->len)
            return 0;
        *out = JS_GetPropertyValue(ctx, obj, js_dup(key));
        return !JS_IsException(*out);
    }
    if (JS_VALUE_GET_TAG(obj) != JS_TAG_OBJECT)
        return 0;
    atom = JS_ValueToAtom(ctx, key);
    if (atom == JS_ATOM_NULL) {
        JS_FreeValue(ctx, JS_GetException(ctx));
        return 0;
    }
    for (p = JS_VALUE_GET_OBJ(obj);; p = p->shape->proto) {
        JSProperty *pr;
        JSShapeProperty *prs;
        if (!p) {
            *out = JS_UNDEFINED;
            found = 1;
            break;
        }
        if (p->is_exotic && p->class_id != JS_CLASS_ARRAY)
            break;
        if (p->class_id == JS_CLASS_ARRAY && p->fast_array && __JS_AtomIsTaggedInt(atom) && __JS_AtomToUInt32(atom) < p->u.array.count) {
            *out = js_dup(p->u.array.u.values[__JS_AtomToUInt32(atom)]);
            found = 1;
            break;
        }
        prs = find_own_property(&pr, p, atom);
        if (!prs)
            continue;
        if (!(prs->flags & JS_PROP_TMASK)) {
            *out = js_dup(pr->u.value);
            found = 1;
        }
        break;
    }
    JS_FreeAtom(ctx, atom);
    return found;
}

static int hn_find_length(JSContext *ctx, JSValueConst obj, JSValue *out)
{
    HnIc none = { 0 };
    if (JS_VALUE_GET_TAG(obj) == JS_TAG_STRING) {
        *out = js_uint32(JS_VALUE_GET_STRING(obj)->len);
        return 1;
    }
    none.misses = 1000;  /* Keeps nothing. */
    return hn_find(ctx, &none, obj, JS_ATOM_length, out);
}

static void hn_grown(JSContext *ctx, HnIc *ic, JSObject *p, JSShape *before)
{
    JSShape *sh = p->shape;
    if (ic->misses < 1000 && before->is_hashed && sh->is_hashed && sh != before && before->proto == sh->proto &&
        sh->prop_count == before->prop_count + 1 && sh->prop_size == before->prop_size &&
        !sh->deleted_prop_count && !before->deleted_prop_count) {
        ++ic->misses;
        hn_forget(ctx->rt, ic);
        ic->shape = js_dup_shape(before);
        ic->last = js_dup_shape(sh);
        ic->index = sh->prop_count - 1;
        ic->prototypes = ctx->rt->native_prototypes;
    }
}

static int hn_store(JSContext *ctx, HnIc *ic, JSValueConst obj, JSAtom atom, JSValue val)
{
    JSShape *before = NULL;
    JSObject *p = NULL;
    int ret;
    if (JS_VALUE_GET_TAG(obj) == JS_TAG_OBJECT) {
        JSProperty *pr;
        JSShapeProperty *prs;
        p = JS_VALUE_GET_OBJ(obj);
        prs = find_own_property(&pr, p, atom);
        if (prs && (prs->flags & (JS_PROP_TMASK | JS_PROP_WRITABLE | JS_PROP_LENGTH)) == JS_PROP_WRITABLE) {
            if (p->shape->is_hashed && ic->misses < 1000) {
                ++ic->misses;
                hn_forget(ctx->rt, ic);
                ic->shape = js_dup_shape(p->shape);
                ic->index = pr - p->prop;
            }
            set_value(ctx, &pr->u.value, val);
            return 0;
        }
        if (!prs && !p->is_exotic && p->extensible && !p->is_prototype)
            before = js_dup_shape(p->shape);
    }
    ret = JS_SetPropertyInternal2(ctx, obj, atom, val, obj, JS_PROP_THROW_STRICT);
    if (before) {
        if (ret >= 0)
            hn_grown(ctx, ic, p, before);
        js_free_shape(ctx->rt, before);
    }
    return ret < 0 ? -1 : 0;
}

static int hn_define(JSContext *ctx, HnIc *ic, JSValueConst obj, JSAtom atom, JSValue val)
{
    JSObject *p = JS_VALUE_GET_OBJ(obj);
    JSShape *before = p->is_exotic || p->is_prototype || !p->extensible ? NULL : js_dup_shape(p->shape);
    int ret = JS_DefinePropertyValue(ctx, obj, atom, val, JS_PROP_C_W_E | JS_PROP_THROW);
    if (before) {
        if (ret >= 0)
            hn_grown(ctx, ic, p, before);
        js_free_shape(ctx->rt, before);
    }
    return ret < 0 ? -1 : 0;
}

static int hn_set_element(JSContext *ctx, JSValueConst obj, JSValue key, JSValue val)
{
    return JS_SetPropertyValue(ctx, obj, key, val, JS_PROP_THROW_STRICT) < 0 ? -1 : 0;
}

static JSValue hn_global(JSContext *ctx, JSAtom atom)
{
    return JS_GetGlobalVar(ctx, atom, true);
}

/* ---- Calls and operators. */

static JSValue hn_call(JSContext *ctx, JSValueConst func, JSValueConst self, int argc, JSValueConst *argv)
{
    return JS_CallInternal(ctx, func, self, JS_UNDEFINED, argc, argv, JS_CALL_FLAG_COPY_ARGV);
}

static JSValue hn_construct(JSContext *ctx, JSValueConst func, JSValueConst target, int argc, JSValueConst *argv)
{
    return JS_CallConstructorInternal(ctx, func, target, argc, argv, JS_CALL_FLAG_COPY_ARGV);
}

static int hn_add(JSContext *ctx, JSValue *pair)
{
    return js_add_slow(ctx, pair + 2) ? -1 : 0;
}

static int hn_compare(JSContext *ctx, JSValue *pair, int op)
{
    static const uint8_t ops[] = { OP_lt, OP_lte, OP_gt, OP_gte };
    int failed = op < 4 ? js_relational_slow(ctx, pair + 2, ops[op])
               : op < 6 ? js_eq_slow(ctx, pair + 2, op - 4)
                        : js_strict_eq_slow(ctx, pair + 2, op - 6);
    return failed ? -1 : JS_VALUE_GET_INT(pair[0]);
}

static int hn_type_of(JSContext *ctx, JSValueConst val)
{
    JSAtom atom = js_operator_typeof(ctx, val);
    return atom == JS_ATOM_undefined ? 0 : atom == JS_ATOM_function ? 1 : 2;
}

static JSValue hn_closure(HnFrame *f, JSValueConst code)
{
    JSObject *p = JS_VALUE_GET_OBJ(f->function);
    return js_closure(f->unit->ctx, js_dup(code), p->u.func.var_refs, (JSStackFrame *)f);
}

static void hn_close_variable(HnFrame *f, int index)
{
    close_lexical_var(f->unit->ctx, (JSFunctionBytecode *)f->code, (JSStackFrame *)f, index);
}

static void hn_leave(HnFrame *f)
{
    close_var_refs(f->unit->ctx->rt, (JSStackFrame *)f);
}

/* ---- Iteration. Plain arrays are walked by index; an iterator is only made when the interpreter needs one. */

static JSValue hn_array_iterator(JSContext *ctx, JSValue array, uint32_t index, JSValue *next)
{
    JSValue it;
    *next = js_dup(ctx->rt->native_next);
    if (JS_IsUndefined(array))
        return array;
    it = js_create_array_iterator(ctx, array, 0, NULL, JS_ITERATOR_KIND_VALUE);
    if (!JS_IsException(it))
        JS_VALUE_GET_OBJ(it)->u.array_iterator_data->idx = index;
    JS_FreeValue(ctx, array);
    return it;
}

static int hn_iterate(JSContext *ctx, JSValue iterable, JSValue *iterator, JSValue *next)
{
    JSValue pair[2];
    if (JS_VALUE_GET_TAG(iterable) == JS_TAG_OBJECT && !ctx->rt->native_moved) {
        JSObject *p = JS_VALUE_GET_OBJ(iterable);
        if (p->class_id == JS_CLASS_ARRAY && p->shape->prop_count == 1 &&
            p->shape->proto == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY])) {
            *iterator = iterable;
            *next = JS_UNINITIALIZED;
            return 0;
        }
    }
    pair[0] = iterable;
    pair[1] = JS_UNDEFINED;
    if (js_for_of_start(ctx, pair + 1, false)) {
        *iterator = pair[0];
        *next = JS_UNDEFINED;
        return -1;
    }
    *iterator = pair[0];
    *next = pair[1];
    return 0;
}

static int hn_following(JSContext *ctx, JSValue *iterator, JSValueConst next, JSValue *value)
{
    JSValue stack[4];
    int failed;
    stack[0] = *iterator;
    stack[1] = next;
    failed = js_for_of_next(ctx, stack + 2, -2);
    *iterator = stack[0];
    if (failed)
        return -1;
    *value = stack[2];
    return JS_VALUE_GET_INT(stack[3]);
}

static int hn_array_next(JSContext *ctx, JSValue *array, uint32_t *index, JSValue *value)
{
    uint32_t length;
    *value = JS_UNDEFINED;
    if (JS_IsUndefined(*array))
        return 1;
    if (js_get_length32(ctx, &length, *array))
        goto fail;
    if (*index >= length) {
        JS_FreeValue(ctx, *array);
        *array = JS_UNDEFINED;
        return 1;
    }
    *value = JS_GetPropertyUint32(ctx, *array, (*index)++);
    if (!JS_IsException(*value))
        return 0;
 fail:
    JS_FreeValue(ctx, *array);
    *array = JS_UNDEFINED;
    return -1;
}

/* The hash that map_hash_key gives a number. */
static inline uint32_t hn_hash_real(JSContext *ctx, double d)
{
    JSFloat64Union u;
    uint32_t h;
    u.d = d;
    h = (u.u32[0] ^ u.u32[1]) * 0x9E3779B1u;
    h ^= h >> 15;
    return h ^ ctx->hash_seed ^ hash32(JS_TAG_FLOAT64);
}

static const JSValue *hn_map_any(JSContext *ctx, JSValueConst map, const JSValue *key)
{
    JSMapRecord *mr = map_find_record(ctx, JS_VALUE_GET_OBJ(map)->u.map_state, map_normalize_key_const(ctx, *key));
    return mr ? &mr->value : NULL;
}

/* Written out: values that travel through memory in halves cost more than the search. */
static const JSValue *hn_map_real(JSContext *ctx, JSValueConst map, double key)
{
    JSMapState *s = JS_VALUE_GET_OBJ(map)->u.map_state;
    struct list_head *el, *head;
    if (key != key) {
        JSValue nan = js_float64(key);
        return hn_map_any(ctx, map, &nan);
    }
    head = &s->hash_table[hn_hash_real(ctx, key == 0 ? 0 : key) & (s->hash_size - 1)];
    list_for_each(el, head) {
        const JSMapRecord *mr = list_entry(el, JSMapRecord, hash_link);
        int64_t tag = JS_VALUE_GET_TAG(mr->key);
        if (tag == JS_TAG_INT ? JS_VALUE_GET_INT(mr->key) == key : JS_TAG_IS_FLOAT64(tag) && JS_VALUE_GET_FLOAT64(mr->key) == key)
            return &mr->value;
    }
    return NULL;
}

static JSValue hn_array(JSContext *ctx, int count, JSValue *values)
{
    return JS_NewArrayFrom(ctx, count, values);
}

static JSValue hn_length_of(JSContext *ctx, JSValueConst obj)
{
    JSValue self = js_dup(obj), length = JS_GetProperty(ctx, self, JS_ATOM_length);
    JS_FreeValue(ctx, self);
    return length;
}

static int hn_overflow(JSContext *ctx)
{
    JS_ThrowStackOverflow(ctx);
    return 1;
}

static const HnApi hn_api = {
    .release = JS_FreeValue, .poll = __js_poll_interrupts, .resume = hn_resume, .step = hn_step,
    .find = hn_find, .findElement = hn_find_element, .findLength = hn_find_length,
    .load = hn_load, .store = hn_store, .define = hn_define, .element = JS_GetPropertyValue, .setElement = hn_set_element,
    .global = hn_global, .call = hn_call, .construct = hn_construct, .add = hn_add, .compare = hn_compare,
    .truth = JS_ToBoolFree, .typeOf = hn_type_of, .closure = hn_closure, .closeVariable = hn_close_variable,
    .leave = hn_leave, .arrayIterator = hn_array_iterator, .iterate = hn_iterate, .following = hn_following,
    .arrayNext = hn_array_next, .mapReal = hn_map_real, .mapAny = hn_map_any, .object = JS_NewObject, .array = hn_array,
    .lengthOf = hn_length_of, .overflow = hn_overflow,
    /* In the order of `maths` in Calls.cpp. */
    .real = { js_math_acos, js_math_asin, js_math_atan, js_math_cos, js_math_exp, js_math_log, js_math_sin, js_math_tan,
              js_math_cosh, js_math_sinh, js_math_tanh, js_math_acosh, js_math_asinh, js_math_atanh, js_math_expm1,
              js_math_log1p, js_math_log2, js_math_log10, js_math_cbrt, js_math_round, js_math_sqrt },
    .real2 = { js_math_atan2, js_math_pow, fmod },
};

void *hnBlockOf(void *data, size_t size)
{
    /* Small ones share a block with others. */
    return size > JS_ARENA_MAX_SMALL_SIZE ? container_of(data, JSMallocBlockHeader, user_data) : NULL;
}

int hnUnsigned64(JSValueConst val, uint64_t *out)
{
    const JSBigInt *p;
    if (JS_VALUE_GET_TAG(val) == JS_TAG_SHORT_BIG_INT) {
        *out = (uint64_t)(int64_t)JS_VALUE_GET_SHORT_BIG_INT(val);
        return JS_VALUE_GET_SHORT_BIG_INT(val) >= 0;
    }
    p = JS_VALUE_GET_PTR(val);
    *out = p->tab[0] | (p->len > 1 ? (uint64_t)p->tab[1] << 32 : 0);
    return !(p->tab[p->len - 1] >> 31) && (p->len < 3 || (p->len == 3 && !p->tab[2]));
}

#include "Bind.h"
