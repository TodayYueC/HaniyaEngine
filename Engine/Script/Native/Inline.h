/* What compiled scripts do in place, without a call into the runtime. Only the C code that `haniya build` writes
   includes it. */
#ifndef HANIYA_NATIVE_INLINE_H
#define HANIYA_NATIVE_INLINE_H
#include "Abi.h"
#include <math.h>

/* ---- Values. */

/* Functions, because a value written out has commas. */
HN_INLINE int HN_TAG(JSValueConst v) { return (int)JS_VALUE_GET_TAG(v); }
HN_INLINE HnObjectView* HN_VIEW(JSValueConst v) { return (HnObjectView*)JS_VALUE_GET_PTR(v); }
#define HN_SHAPE(s) ((const HnShape*)(s))
#define HN_COUNT(p) (((int*)(p))[-1])

HN_INLINE JSValue hnDup(JSValueConst v) {
    if (HN_TAG(v) < 0) ++HN_COUNT(JS_VALUE_GET_PTR(v));
    return v;
}
#define hnFree(U, v) do { JSValue hn_ = (v); if (HN_TAG(hn_) < 0) { \
    if (HN_COUNT(JS_VALUE_GET_PTR(hn_)) > 1) --HN_COUNT(JS_VALUE_GET_PTR(hn_)); else (U)->api->release((U)->ctx, hn_); } } while (0)

HN_INLINE int hnIsInt(double d, int32_t* i) {
    *i = d >= -2147483648.0 && d <= 2147483647.0 ? (int32_t)d : 0;
    return (double)*i == d;
}
HN_INLINE uint64_t hnBits(double d) { union { double d; uint64_t u; } x; x.d = d; return x.u; }
HN_INLINE double hnReal(uint64_t u) { union { double d; uint64_t u; } x; x.u = u; return x.d; }

/* A number as the interpreter would have it: small whole numbers are integers. */
HN_INLINE JSValue hnNumber(double d) {
    int32_t i;
    if (hnIsInt(d, &i) && (i || !(hnBits(d) >> 63))) return JS_MKVAL(JS_TAG_INT, i);
    return JS_NewFloat64(0, d);
}
HN_INLINE JSValue hnInt(int32_t i) { return JS_MKVAL(JS_TAG_INT, i); }
HN_INLINE JSValue hnUint(uint32_t u) { return u <= INT32_MAX ? hnInt((int32_t)u) : JS_NewFloat64(0, (double)u); }
HN_INLINE JSValue hnBool(int b) { return JS_MKVAL(JS_TAG_BOOL, b != 0); }

#define HN_IS_NUMBER(v) (HN_TAG(v) == JS_TAG_INT || JS_TAG_IS_FLOAT64(HN_TAG(v)))
HN_INLINE double hnToReal(JSValueConst v) {
    return HN_TAG(v) == JS_TAG_INT ? (double)JS_VALUE_GET_INT(v) : JS_VALUE_GET_FLOAT64(v);
}
/* Leaves for the label when v is not a number. */
/* HN_STRESS=n leaves every n-th time or so, to test that the interpreter can go on from anywhere. */
#ifdef HN_STRESS
static uint32_t hnTurn = 1;
#define HN_LEAVE(label) if (hnTurn = hnTurn * 1103515245u + 12345u, (hnTurn >> 16) % HN_STRESS == 0) goto label
#else
#define HN_LEAVE(label) (void)0
#endif
#define HN_REAL(out, v, label) do { HN_LEAVE(label); if (HN_LIKELY(JS_TAG_IS_FLOAT64(HN_TAG(v)))) out = JS_VALUE_GET_FLOAT64(v); \
    else if (HN_LIKELY(HN_TAG(v) == JS_TAG_INT)) out = (double)JS_VALUE_GET_INT(v); else goto label; } while (0)

HN_INLINE int32_t hnWrapSlow(double d) {
    const uint64_t u = hnBits(d);
    const int e = (int)(u >> 52 & 0x7ff) - 1075;
    uint64_t m = (u & 0xfffffffffffffull) | 0x10000000000000ull;
    if (e > 31) return 0; /* Also infinities and NaN. */
    m = e >= 0 ? m << e : m >> -e;
    return (int32_t)(uint32_t)(u >> 63 ? 0 - m : m);
}
/* ToInt32 */
HN_INLINE int32_t hnWrap(double d) {
    if (HN_LIKELY(d > -9.0e18 && d < 9.0e18)) return (int32_t)(uint32_t)(uint64_t)(int64_t)d;
    return hnWrapSlow(d);
}
#define HN_WRAP(out, v, label) do { HN_LEAVE(label); if (HN_LIKELY(HN_TAG(v) == JS_TAG_INT)) out = JS_VALUE_GET_INT(v); \
    else if (HN_LIKELY(JS_TAG_IS_FLOAT64(HN_TAG(v)))) out = hnWrap(JS_VALUE_GET_FLOAT64(v)); else goto label; } while (0)

/* A function: compilers refuse a constant divided by a constant zero. */
HN_INLINE double hnDivide(double a, double b) { return a / b; }
HN_INLINE int hnTruthOfReal(double d) { return d == d && d != 0; }
HN_INLINE int hnTruth(HnUnit* U, JSValueConst v) {
    const int tag = HN_TAG(v);
    if ((unsigned)tag <= JS_TAG_UNDEFINED) return JS_VALUE_GET_INT(v) != 0;
    if (JS_TAG_IS_FLOAT64(tag)) return hnTruthOfReal(JS_VALUE_GET_FLOAT64(v));
    return U->api->truth(U->ctx, hnDup(v));
}

/* ---- Arithmetic whose result has to be the interpreter's to the last bit. */

HN_INLINE double hnFloor(double d) {
    double t;
    if (!(d > -4503599627370496.0 && d < 4503599627370496.0)) return d;
    t = (double)(int64_t)d;
    return t == d ? d : t - (t > d);
}
HN_INLINE double hnTrunc(double d) {
    double t;
    if (!(d > -4503599627370496.0 && d < 4503599627370496.0)) return d;
    t = (double)(int64_t)d;
    return t == d ? d : hnReal(hnBits(t) | (hnBits(d) & 0x8000000000000000ull));
}
HN_INLINE double hnCeil(double d) { return hnReal(hnBits(hnFloor(-d)) ^ 0x8000000000000000ull); }
HN_INLINE double hnAbs(double d) { return hnReal(hnBits(d) & 0x7fffffffffffffffull); }
HN_INLINE double hnSign(double d) { return d != d || d == 0 ? d : d < 0 ? -1 : 1; }
HN_INLINE double hnMin(double a, double b) {
    if (a < b) return a;
    if (b < a) return b;
    if (a != a) return a;
    if (b != b) return b;
    return a == 0 ? hnReal(hnBits(a) | hnBits(b)) : a;
}
HN_INLINE double hnMax(double a, double b) {
    if (a > b) return a;
    if (b > a) return b;
    if (a != a) return a;
    if (b != b) return b;
    return a == 0 ? hnReal(hnBits(a) & hnBits(b)) : a;
}
HN_INLINE int32_t hnClz(uint32_t u) {
    int32_t n = 0;
    if (!u) return 32;
    while (!(u >> 31)) { u <<= 1; ++n; }
    return n;
}

HN_INLINE double hnMod(const HnUnit* U, double a, double b) {
    int32_t i, j;
    if (HN_LIKELY(hnIsInt(a, &i) && hnIsInt(b, &j)) && i > 0 && j > 0) return (double)(i % j);
    return U->api->real2[2](a, b);
}

/* ---- Properties and elements. */

/* The value is not counted: it lives as long as nothing else runs. Missing: the caller asks api->load. */
HN_INLINE int hnPeek(const HnIc* ic, JSValueConst object, JSValue* out) {
    const HnObjectView* p;
    if (HN_UNLIKELY(HN_TAG(object) != JS_TAG_OBJECT)) return 0;
    p = HN_VIEW(object);
    if (HN_UNLIKELY(p->shape != ic->shape)) return 0;
    if (ic->holder) {
        if (ic->between && ((HnObjectView*)ic->between)->shape != ic->middle) return 0;
        p = (const HnObjectView*)ic->holder;
        if (p->shape != ic->last) return 0;
    }
    *out = p->properties[ic->index];
    return 1;
}
/* An existing, writable property. The caller frees *old. */
HN_INLINE int hnPoke(const HnIc* ic, JSValueConst object, JSValue value, JSValue* old) {
    HnObjectView* p;
    if (HN_UNLIKELY(HN_TAG(object) != JS_TAG_OBJECT)) return 0;
    p = HN_VIEW(object);
    if (HN_UNLIKELY(p->shape != ic->shape) || ic->last) return 0;
    *old = p->properties[ic->index];
    p->properties[ic->index] = value;
    return 1;
}
/* A property added in the same order as before. */
HN_INLINE int hnGrow(const HnUnit* U, const HnIc* ic, JSValueConst object, JSValue value) {
    HnObjectView* p;
    if (HN_UNLIKELY(HN_TAG(object) != JS_TAG_OBJECT)) return 0;
    p = HN_VIEW(object);
    if (HN_UNLIKELY(p->shape != ic->shape) || !ic->last || ic->prototypes != *U->prototypes) return 0;
    ++HN_COUNT(ic->last);
    --HN_COUNT(p->shape); /* The cache holds it as well. */
    p->shape = ic->last;
    p->properties[ic->index] = value;
    return 1;
}

HN_INLINE int hnIndexOf(JSValueConst v, uint32_t* index) {
    int32_t i;
    if (HN_TAG(v) == JS_TAG_INT) i = JS_VALUE_GET_INT(v);
    else if (!JS_TAG_IS_FLOAT64(HN_TAG(v)) || !hnIsInt(JS_VALUE_GET_FLOAT64(v), &i)) return 0;
    *index = (uint32_t)i;
    return i >= 0;
}
HN_INLINE int hnIndexOfReal(double d, uint32_t* index) {
    int32_t i;
    if (!hnIsInt(d, &i)) return 0;
    *index = (uint32_t)i;
    return i >= 0;
}

/* Kinds of arrays that are not worth code in every place. */
HN_APART int hnElementOf(const HnObjectView* p, uint32_t i, JSValue* out) {
    if (p->kind < HN_U8C || p->kind > HN_F64 || i >= p->u.array.count) return 0;
    switch (p->kind) {
    case HN_F64: *out = JS_NewFloat64(0, ((double*)p->u.array.data)[i]); return 1;
    case HN_I32: *out = hnInt(((int32_t*)p->u.array.data)[i]); return 1;
    case HN_U32: *out = hnUint(((uint32_t*)p->u.array.data)[i]); return 1;
    case HN_U8: case HN_U8C: *out = hnInt(((uint8_t*)p->u.array.data)[i]); return 1;
    case HN_I8: *out = hnInt(((int8_t*)p->u.array.data)[i]); return 1;
    case HN_U16: *out = hnInt(((uint16_t*)p->u.array.data)[i]); return 1;
    case HN_I16: *out = hnInt(((int16_t*)p->u.array.data)[i]); return 1;
    default: return 0;
    }
}
HN_APART int hnSetRealOf(HnObjectView* p, uint32_t i, double d) {
    if (p->kind < HN_U8C || p->kind > HN_F64 || i >= p->u.array.count) return 0;
    switch (p->kind) {
    case HN_F64: ((double*)p->u.array.data)[i] = d; return 1;
    case HN_I32: case HN_U32: ((int32_t*)p->u.array.data)[i] = hnWrap(d); return 1;
    case HN_I8: case HN_U8: ((uint8_t*)p->u.array.data)[i] = (uint8_t)hnWrap(d); return 1;
    case HN_I16: case HN_U16: ((uint16_t*)p->u.array.data)[i] = (uint16_t)hnWrap(d); return 1;
    default: return 0;
    }
}
/* Not counted, like hnPeek. */
HN_INLINE int hnElement(JSValueConst object, uint32_t i, JSValue* out) {
    const HnObjectView* p;
    if (HN_UNLIKELY(HN_TAG(object) != JS_TAG_OBJECT)) return 0;
    p = HN_VIEW(object);
    if (HN_LIKELY(p->kind == HN_ARRAY)) {
        if (HN_UNLIKELY(i >= p->u.array.count)) return 0;
        *out = ((JSValue*)p->u.array.data)[i];
        return 1;
    }
    if (HN_UNLIKELY(p->kind != HN_F32 || i >= p->u.array.count)) return hnElementOf(p, i, out);
    *out = JS_NewFloat64(0, ((float*)p->u.array.data)[i]);
    return 1;
}
HN_INLINE int hnSetReal(JSValueConst object, uint32_t i, double d) {
    HnObjectView* p;
    if (HN_UNLIKELY(HN_TAG(object) != JS_TAG_OBJECT)) return 0;
    p = HN_VIEW(object);
    if (HN_UNLIKELY(p->kind != HN_F32 || i >= p->u.array.count)) return hnSetRealOf(p, i, d);
    ((float*)p->u.array.data)[i] = (float)d;
    return 1;
}
/* An element of a plain array that is already there. The caller frees *old. */
HN_INLINE int hnSwap(JSValueConst object, uint32_t i, JSValue value, JSValue* old) {
    HnObjectView* p;
    if (HN_UNLIKELY(HN_TAG(object) != JS_TAG_OBJECT)) return 0;
    p = HN_VIEW(object);
    if (p->kind != HN_ARRAY || i >= p->u.array.count) return 0;
    *old = ((JSValue*)p->u.array.data)[i];
    ((JSValue*)p->u.array.data)[i] = value;
    return 1;
}
/* array.push(value), when it fits. */
HN_INLINE int hnPush(const HnUnit* U, JSValueConst function, JSValueConst array, JSValue value) {
    HnObjectView* p;
    if (HN_TAG(function) != JS_TAG_OBJECT || HN_TAG(array) != JS_TAG_OBJECT) return 0;
    if (HN_VIEW(function)->kind != HN_C_FUNCTION || HN_VIEW(function)->u.native.function != U->known[HN_ARRAY_PUSH]) return 0;
    p = HN_VIEW(array);
    if (p->shape != U->arrays || !(p->bits & HN_FAST_ARRAY) || !(p->bits & HN_EXTENSIBLE) || *U->moved) return 0;
    if (p->u.array.count >= p->u.array.a.size || HN_TAG(p->properties[0]) != JS_TAG_INT ||
        (uint32_t)JS_VALUE_GET_INT(p->properties[0]) != p->u.array.count) return 0;
    ((JSValue*)p->u.array.data)[p->u.array.count++] = value;
    p->properties[0] = hnInt((int32_t)p->u.array.count);
    return 1;
}
HN_INLINE int hnIsMapGet(const HnUnit* U, JSValueConst function, JSValueConst map) {
    return HN_TAG(function) == JS_TAG_OBJECT && HN_TAG(map) == JS_TAG_OBJECT && HN_VIEW(function)->kind == HN_C_FUNCTION &&
           HN_VIEW(function)->u.native.function == U->known[HN_MAP_GET] && HN_VIEW(map)->kind == HN_MAP;
}
/* a === b without a call; 2: ask api->compare. */
HN_INLINE int hnSame(JSValueConst a, JSValueConst b) {
    const int x = HN_TAG(a), y = HN_TAG(b);
    if (HN_LIKELY(x == JS_TAG_OBJECT && y == JS_TAG_OBJECT)) return JS_VALUE_GET_PTR(a) == JS_VALUE_GET_PTR(b);
    if (HN_IS_NUMBER(a) && HN_IS_NUMBER(b)) return hnToReal(a) == hnToReal(b);
    if (x == y) {
        if (x == JS_TAG_SYMBOL) return JS_VALUE_GET_PTR(a) == JS_VALUE_GET_PTR(b);
        if (x == JS_TAG_BOOL) return JS_VALUE_GET_INT(a) == JS_VALUE_GET_INT(b);
        if (x == JS_TAG_NULL || x == JS_TAG_UNDEFINED) return 1;
        return 2;
    }
    if (x == JS_TAG_OBJECT || y == JS_TAG_OBJECT || x == JS_TAG_UNDEFINED || y == JS_TAG_UNDEFINED || x == JS_TAG_NULL || y == JS_TAG_NULL) return 0;
    return 2;
}
/* length of arrays and, as long as nobody replaced it, of typed arrays. */
HN_INLINE int hnLength(const HnUnit* U, JSValueConst object, int32_t* out) {
    const HnObjectView* p;
    if (HN_UNLIKELY(HN_TAG(object) != JS_TAG_OBJECT)) return 0;
    p = HN_VIEW(object);
    if (p->kind == HN_ARRAY) {
        if (HN_TAG(p->properties[0]) != JS_TAG_INT) return 0;
        *out = JS_VALUE_GET_INT(p->properties[0]);
        return 1;
    }
    if (p->kind < HN_U8C || p->kind > HN_F64 || HN_SHAPE(p->shape)->count || *U->moved) return 0;
    *out = (int32_t)p->u.array.count;
    return 1;
}

/* The same as above but never written out in place: for code that runs once and for the ways out. Long functions
   would otherwise take minutes to compile. */
HN_APART JSValue hnKeep(JSValueConst v) { return hnDup(v); }
HN_APART JSValue hnBoxed(double d) { return hnNumber(d); }
HN_APART void hnDrop(HnUnit* U, JSValue v) { hnFree(U, v); }
HN_APART int hnLook(const HnIc* ic, JSValueConst object, JSValue* out) { return hnPeek(ic, object, out); }
HN_APART int hnGrown(const HnUnit* U, const HnIc* ic, JSValueConst object, JSValue value) { return hnGrow(U, ic, object, value); }
HN_APART int hnFind(JSValueConst object, uint32_t i, JSValue* out) { return hnElement(object, i, out); }

HN_APART JSValue hnCall(HnUnit* U, JSValueConst function, JSValueConst self, int count, JSValueConst* arguments) {
    if (HN_TAG(function) == JS_TAG_OBJECT && HN_VIEW(function)->kind == HN_FUNCTION) {
        HnCode* code = HN_VIEW(function)->u.function.code;
        if (code->native) return code->native(code->unit, U->ctx, function, self, JS_UNDEFINED, count, arguments, 0);
    }
    return U->api->call(U->ctx, function, self, count, arguments);
}

/* Links the frame, so that errors and the interpreter find the function. */
HN_INLINE void hnEnter(HnFrame* f, HnUnit* U, JSValueConst self, JSValueConst thisValue, JSValueConst target,
                       int count, JSValueConst* given, JSValue* memory, int arguments, HnVarRef** references,
                       int referenceCount, int flags) {
    int i;
    f->previous = *U->frames;
    f->function = self;
    f->arguments = memory;
    f->variables = memory + arguments;
    f->references = references;
    f->pc = 0;
    f->referenceCount = (uint16_t)referenceCount;
    f->argumentCount = (uint16_t)arguments;
    f->strict = 1;
    f->constructor = (uint8_t)(flags & 1);
    f->top = 0;
    f->owner = 0;
    f->unit = U;
    f->code = HN_VIEW(self)->u.function.code;
    f->thisValue = thisValue;
    f->target = target;
    f->count = count;
    f->given = given;
    for (i = 0; i < referenceCount; ++i) references[i] = 0;
    *U->frames = f;
}
#define hnLeave(f, U) (*(U)->frames = (f).previous)
#endif
