# The script runtime: QuickJS-ng with a few changes, made to a copy in the build directory so that the download
# stays as it was published. Every change names the text it expects and stops the build when it is not there.
#
# 1. Numbers get a hash that differs for small whole numbers: they all fell into a few buckets of a Map.
# 2. Functions can have machine code, and an interpreter frame can be entered in the middle
#    (Engine/Script/Native, Docs/Decisions/D-011-CompiledScripts.md).
# 3. The host is asked what time it is, and can set the state of Math.random, so that recordings repeat a game
#    (Engine/Script/Chance.cpp).
set(quickjs_patched_dir "${PROJECT_BINARY_DIR}/generated/quickjs")
set(quickjs_native_dir "${CMAKE_CURRENT_SOURCE_DIR}/Engine/Script/Native")
file(READ "${quickjs_SOURCE_DIR}/quickjs.c" quickjs_text)

function(haniya_quickjs_change old new)
  string(FIND "${quickjs_text}" "${old}" first)
  string(FIND "${quickjs_text}" "${old}" last REVERSE)
  if(first EQUAL -1 OR NOT first EQUAL last)
    message(FATAL_ERROR "quickjs.c is not the version these changes were written for: ${old}")
  endif()
  string(REPLACE "${old}" "${new}" text "${quickjs_text}")
  set(quickjs_text "${text}" PARENT_SCOPE)
endfunction()

haniya_quickjs_change("        h = (u.u32[0] ^ u.u32[1]) * 3163;
" "        h = (u.u32[0] ^ u.u32[1]) * 0x9E3779B1u; /* hn_hash_real in Bridge.h does the same. */
        h ^= h >> 15;
")

haniya_quickjs_change([=[static int64_t date_now(void) {
    return js__gettimeofday_us() / 1000;
}]=] [=[double (*hn_clock)(JSContext *ctx, double now);
static double hn_now(JSContext *ctx, double now) { return hn_clock ? hn_clock(ctx, now) : now; }
uint64_t hn_random(JSContext *ctx, uint64_t next)
{
    uint64_t before = ctx->random_state;
    if (next)
        ctx->random_state = next;
    return before;
}
static double date_now(JSContext *ctx) {
    return hn_now(ctx, (double)(js__gettimeofday_us() / 1000));
}]=])
haniya_quickjs_change("        val = date_now();" "        val = date_now(ctx);")
haniya_quickjs_change("    return js_int64(date_now());" "    return js_int64((int64_t)date_now(ctx));")
haniya_quickjs_change("    return js_float64(js__now_ms() - ctx->time_origin);" "    return js_float64(hn_now(ctx, js__now_ms() - ctx->time_origin));")

haniya_quickjs_change(
[=[    h = map_hash_key(ctx, key) & (s->hash_size - 1);
    list_for_each(el, &s->hash_table[h]) {
        mr = list_entry(el, JSMapRecord, hash_link);
        if (js_same_value_zero(ctx, mr->key, key))
            return mr;
    }
    return NULL;]=]
[=[    h = map_hash_key(ctx, key) & (s->hash_size - 1);
    /* Numbers and objects, by far the most common keys, need no call per record. */
    if (JS_VALUE_GET_TAG(key) == JS_TAG_OBJECT) {
        list_for_each(el, &s->hash_table[h]) {
            mr = list_entry(el, JSMapRecord, hash_link);
            if (JS_VALUE_GET_TAG(mr->key) == JS_TAG_OBJECT && JS_VALUE_GET_PTR(mr->key) == JS_VALUE_GET_PTR(key))
                return mr;
        }
        return NULL;
    }
    if (JS_VALUE_GET_TAG(key) == JS_TAG_INT || JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(key))) {
        double d = JS_VALUE_GET_TAG(key) == JS_TAG_INT ? JS_VALUE_GET_INT(key) : JS_VALUE_GET_FLOAT64(key);
        if (d == d) {
            list_for_each(el, &s->hash_table[h]) {
                mr = list_entry(el, JSMapRecord, hash_link);
                if (JS_VALUE_GET_TAG(mr->key) == JS_TAG_INT ? JS_VALUE_GET_INT(mr->key) == d :
                    JS_TAG_IS_FLOAT64(JS_VALUE_GET_TAG(mr->key)) && JS_VALUE_GET_FLOAT64(mr->key) == d)
                    return mr;
            }
            return NULL;
        }
    }
    list_for_each(el, &s->hash_table[h]) {
        mr = list_entry(el, JSMapRecord, hash_link);
        if (js_same_value_zero(ctx, mr->key, key))
            return mr;
    }
    return NULL;]=])
haniya_quickjs_change("#include \"quickjs.h\"
" "#include \"quickjs.h\"
#include \"Abi.h\"
/* A property compiled code relies on: writes to it are noticed. The length of an array has the same flag. */
#define HN_WATCHED(p, prs, name) (((prs)->flags & JS_PROP_LENGTH) && !((name) == JS_ATOM_length && (p)->class_id == JS_CLASS_ARRAY))
")
haniya_quickjs_change("    JSRuntimeFinalizerState *finalizers;
};
" "    JSRuntimeFinalizerState *finalizers;
    HnUnit *native_unit;
    JSValue native_next;        /* %ArrayIteratorPrototype%.next */
    uint32_t native_prototypes; /* counts changes that decide where a new property goes */
    uint8_t native_moved;       /* a watched property was replaced */
};
")
haniya_quickjs_change("typedef struct JSFunctionBytecode {
    JSGCObjectHeader header; /* must come first */
" "typedef struct JSFunctionBytecode {
    JSGCObjectHeader header; /* must come first */
    HnEntry native;
    HnUnit *native_unit;
    uint8_t *native_bytes;
")

# Entering a function: its machine code, or a frame that machine code left behind.
haniya_quickjs_change("    if (unlikely(JS_VALUE_GET_TAG(func_obj) != JS_TAG_OBJECT)) {
        if (flags & JS_CALL_FLAG_GENERATOR) {
" "    if (unlikely(JS_VALUE_GET_TAG(func_obj) != JS_TAG_OBJECT)) {
        if (flags & JS_CALL_FLAG_NATIVE) {
            HnFrame *f = JS_VALUE_GET_PTR(func_obj);
            sf = (JSStackFrame *)f;
            func_obj = sf->cur_func;
            p = JS_VALUE_GET_OBJ(func_obj);
            b = p->u.func.function_bytecode;
            ctx = b->realm;
            var_refs = p->u.func.var_refs;
            local_buf = arg_buf = sf->arg_buf;
            var_buf = sf->var_buf;
            stack_buf = var_buf + b->var_count;
            sp = stack_buf + f->rest.depth;
            pc = b->byte_code_buf + f->rest.pc;
            this_obj = f->thisValue;
            new_target = f->target;
            argc = f->count;
            argv = f->given;
            if (f->thrown)
                goto exception;
            goto restart;
        }
        if (flags & JS_CALL_FLAG_GENERATOR) {
")
haniya_quickjs_change("    b = p->u.func.function_bytecode;

    if (unlikely(argc < b->arg_count || (flags & JS_CALL_FLAG_COPY_ARGV))) {
" "    b = p->u.func.function_bytecode;
    if (b->native)
        return b->native(b->native_unit, b->realm, func_obj, this_obj, new_target, argc, argv, flags);

    if (unlikely(argc < b->arg_count || (flags & JS_CALL_FLAG_COPY_ARGV))) {
")
haniya_quickjs_change("#define JS_CALL_FLAG_GENERATOR   (1 << 2)
" "#define JS_CALL_FLAG_GENERATOR   (1 << 2)
#define JS_CALL_FLAG_NATIVE      (1 << 3) /* func_obj is an HnFrame to carry on with */
")

# Writes to what compiled code relies on.
haniya_quickjs_change("        } else if (prs->flags & JS_PROP_LENGTH) {
            assert(p->class_id == JS_CLASS_ARRAY);
" "        } else if (HN_WATCHED(p1, prs, prop) && (prs->flags & (JS_PROP_TMASK | JS_PROP_WRITABLE)) == JS_PROP_WRITABLE) {
            ctx->rt->native_moved = 1;
            set_value(ctx, &pr->u.value, val);
            return true;
        } else if ((prs->flags & JS_PROP_LENGTH) && !HN_WATCHED(p1, prs, prop)) {
            assert(p->class_id == JS_CLASS_ARRAY);
")
haniya_quickjs_change("        /* the range of the Array length property is always tested before */
        if ((prs->flags & JS_PROP_LENGTH) && (flags & JS_PROP_HAS_VALUE)) {
" "        if (HN_WATCHED(p, prs, prop) && (flags & (JS_PROP_HAS_VALUE | JS_PROP_HAS_GET | JS_PROP_HAS_SET)))
            ctx->rt->native_moved = 1;
        if (p->is_prototype)
            ctx->rt->native_prototypes++;
        /* the range of the Array length property is always tested before */
        if ((prs->flags & JS_PROP_LENGTH) && (flags & JS_PROP_HAS_VALUE) && !HN_WATCHED(p, prs, prop)) {
")
haniya_quickjs_change("                } else if (prs->flags & JS_PROP_LENGTH) {
                    if (flags & JS_PROP_HAS_VALUE) {
" "                } else if ((prs->flags & JS_PROP_LENGTH) && !HN_WATCHED(p, prs, prop)) {
                    if (flags & JS_PROP_HAS_VALUE) {
")
haniya_quickjs_change("            if (!(pr->flags & JS_PROP_CONFIGURABLE))
                return false;
            /* realloc the shape if needed */
" "            if (!(pr->flags & JS_PROP_CONFIGURABLE))
                return false;
            if (HN_WATCHED(p, pr, atom))
                ctx->rt->native_moved = 1;
            /* realloc the shape if needed */
")
haniya_quickjs_change("    if (unlikely(p->is_prototype)) {
        /* track addition of small integer properties to
" "    if (unlikely(p->is_prototype)) {
        ctx->rt->native_prototypes++;
        if (prop == JS_ATOM_return) /* Leaving a loop early calls it, also for arrays. */
            ctx->rt->native_moved = 1;
        /* track addition of small integer properties to
")
haniya_quickjs_change("    if (p->is_prototype) {
        /* track modification of Array.prototype */
        if (unlikely(p == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY]))) {
" "    if (p->is_prototype) {
        ctx->rt->native_prototypes++;
        if (p == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY_ITERATOR]) ||
            p == JS_VALUE_GET_OBJ(ctx->iterator_proto))
            ctx->rt->native_moved = 1;
        /* track modification of Array.prototype */
        if (unlikely(p == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_ARRAY]))) {
")
haniya_quickjs_change("    rt->in_free = true;
    JS_FreeValueRT(rt, rt->current_exception);
" "    rt->in_free = true;
    hn_release(rt);
    JS_FreeValueRT(rt, rt->current_exception);
")
haniya_quickjs_change("static JSValue JS_CallInternal(JSContext *ctx, JSValueConst func_obj,
" "static void hn_release(JSRuntime *rt);
static JSValue JS_CallInternal(JSContext *ctx, JSValueConst func_obj,
")

string(REPLACE "ctx->std_array_prototype = false;" "ctx->std_array_prototype = false, ctx->rt->native_moved = 1;" quickjs_text "${quickjs_text}")

# What only the interpreter's loop called before hn_step came is still compiled into it. MSVC would otherwise give
# every call of a script more than twice the stack.
foreach(name JS_CheckDefineGlobalVar JS_DefineGlobalFunction JS_DefineGlobalVar JS_DefinePrivateField JS_DeleteGlobalVar
             JS_GetGlobalVar JS_GetGlobalVarRef JS_GetPrivateField JS_SetPrivateField JS_ThrowTypeErrorNotASymbol
             close_lexical_var js_find_loaded_module_by_name js_for_in_next js_for_of_next js_has_unscopable js_import_meta
             js_iterator_get_value_done js_operator_delete js_operator_in js_operator_instanceof js_symbol_to_atom)
  string(REGEX REPLACE "\nstatic ([^\n;(]*[ *])${name}\\(" "\nHN_INLINE \\1${name}(" quickjs_changed "${quickjs_text}")
  if(quickjs_changed STREQUAL quickjs_text)
    message(FATAL_ERROR "quickjs.c is not the version these changes were written for: ${name}")
  endif()
  set(quickjs_text "${quickjs_changed}")
endforeach()

# hn_step: the interpreter's own code for a single instruction, for the ones that are not worth compiling.
set(from " restart:
    for(;;) {
")
set(to "
    }
 exception:
")
string(FIND "${quickjs_text}" "${from}" first)
string(FIND "${quickjs_text}" "${to}" last)
string(LENGTH "${from}" size)
math(EXPR first "${first} + ${size}")
math(EXPR size "${last} - ${first}")
if(first LESS 1000 OR size LESS 50000)
  message(FATAL_ERROR "quickjs.c is not the version these changes were written for: JS_CallInternal")
endif()
string(SUBSTRING "${quickjs_text}" ${first} ${size} instructions)
string(APPEND quickjs_text "
#undef SWITCH
#undef CASE
#undef DEFAULT
#undef BREAK
#define SWITCH(pc) switch (opcode = *pc++)
#define CASE(op) case op
#define DEFAULT default
#define BREAK break
static int hn_step(HnFrame *f, HnRest rest)
{
    JSStackFrame *sf = (JSStackFrame *)f;
    JSValueConst func_obj = sf->cur_func, this_obj = f->thisValue, new_target = f->target;
    JSObject *p = JS_VALUE_GET_OBJ(func_obj);
    JSFunctionBytecode *b = p->u.func.function_bytecode;
    JSContext *ctx = b->realm, *caller_ctx = ctx;
    JSRuntime *rt = ctx->rt;
    JSVarRef **var_refs = p->u.func.var_refs;
    JSValue *arg_buf = sf->arg_buf, *var_buf = sf->var_buf, *stack_buf = var_buf + b->var_count;
    JSValue *sp = stack_buf + rest.depth, ret_val;
    JSValueConst *argv = f->given;
    const uint8_t *pc = b->byte_code_buf + rest.pc;
    int argc = f->count, opcode, i;
    {
${instructions}
    }
    f->top = sp;
    return 0;
 exception:
    f->top = sp;
    return -1;
 done:
 done_generator:
    abort(); /* Compiled code returns by itself. */
}
#include \"Bridge.h\"
")
file(CONFIGURE OUTPUT "${quickjs_patched_dir}/quickjs.c" CONTENT "${quickjs_text}" @ONLY NEWLINE_STYLE LF)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${quickjs_SOURCE_DIR}/quickjs.c")

# The instructions for the compiler, whose names C++ keeps for itself changed.
file(READ "${quickjs_SOURCE_DIR}/quickjs-opcode.h" quickjs_text)
foreach(word return throw goto import typeof delete catch and or xor not)
  string(REGEX REPLACE "(DEF\\( *)${word}," "\\1${word}_," quickjs_text "${quickjs_text}")
endforeach()
string(REPLACE "FMT(const)" "FMT(const_)" quickjs_text "${quickjs_text}")
string(REPLACE ", const)" ", const_)" quickjs_text "${quickjs_text}")
file(CONFIGURE OUTPUT "${quickjs_patched_dir}/Opcodes.inc" CONTENT "#define FMT_
#define DEF_
${quickjs_text}" @ONLY NEWLINE_STYLE LF)
