/* What compiled scripts and the script runtime know about each other. Read by the patched quickjs.c and by
   the C code that `haniya build` writes; Bridge.h checks every layout below against the runtime itself.

   Compiled code only handles the common case of an operation. For everything else it puts its variables back
   into a frame of the interpreter, which carries on from the same instruction, so that the meaning of a
   script is defined in one place. */
#ifndef HANIYA_NATIVE_ABI_H
#define HANIYA_NATIVE_ABI_H
#include <stddef.h>
#include "quickjs.h"
#include <stdint.h>

#define HN_ABI 2

#if defined(_MSC_VER) && !defined(__clang__)
#define HN_LIKELY(x) (x)
#define HN_UNLIKELY(x) (x)
#define HN_INLINE static __forceinline
#define HN_APART static __declspec(noinline)
#else
#define HN_LIKELY(x) __builtin_expect(!!(x), 1)
#define HN_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define HN_INLINE static inline __attribute__((always_inline))
#define HN_APART static __attribute__((noinline, unused))
#endif

typedef struct HnUnit HnUnit;
typedef struct HnFrame HnFrame;

typedef struct HnIc {
    struct JSShape* shape;   /* Held, so that its address is not used again. */
    struct JSShape* middle;  /* Of the prototype, when the property is one step further. */
    struct JSShape* last;    /* Of the object that has the property, or the shape after adding it. */
    JSObject* holder;        /* NULL: the object itself. */
    JSObject* between;
    uint32_t index;
    uint32_t misses;
    uint32_t prototypes;     /* HnUnit.prototypes when a property was added. */
} HnIc;

typedef struct HnRest {  /* Where the interpreter carries on. */
    uint32_t pc;
    int32_t depth;
} HnRest;

typedef struct HnApi {
    void (*release)(JSContext*, JSValue);
    int (*poll)(JSContext*);
    JSValue (*resume)(HnFrame*, HnRest, int thrown);
    int (*step)(HnFrame*, HnRest);
    /* What reads run no script: 0 when it would. For code that holds values nobody counts. */
    int (*find)(JSContext*, HnIc*, JSValueConst object, JSAtom, JSValue*);
    int (*findElement)(JSContext*, JSValueConst object, JSValueConst key, JSValue*);
    int (*findLength)(JSContext*, JSValueConst object, JSValue*);
    JSValue (*load)(JSContext*, HnIc*, JSValueConst object, JSAtom);
    int (*store)(JSContext*, HnIc*, JSValueConst object, JSAtom, JSValue);
    int (*define)(JSContext*, HnIc*, JSValueConst object, JSAtom, JSValue);
    JSValue (*element)(JSContext*, JSValueConst object, JSValue key);
    int (*setElement)(JSContext*, JSValueConst object, JSValue key, JSValue);
    JSValue (*global)(JSContext*, JSAtom);
    JSValue (*call)(JSContext*, JSValueConst function, JSValueConst self, int count, JSValueConst*);
    JSValue (*construct)(JSContext*, JSValueConst function, JSValueConst target, int count, JSValueConst*);
    int (*add)(JSContext*, JSValue* pair);
    int (*compare)(JSContext*, JSValue* pair, int op);  /* 0 < 1 <= 2 > 3 >= 4 == 5 != 6 === 7 !== */
    int (*truth)(JSContext*, JSValue);
    int (*typeOf)(JSContext*, JSValueConst);  /* 0 undefined, 1 function, 2 another type. */
    JSValue (*closure)(HnFrame*, JSValueConst code);
    void (*closeVariable)(HnFrame*, int);
    void (*leave)(HnFrame*);
    JSValue (*arrayIterator)(JSContext*, JSValue array, uint32_t index, JSValue* next);
    int (*iterate)(JSContext*, JSValue iterable, JSValue* iterator, JSValue* next);
    int (*following)(JSContext*, JSValue* iterator, JSValueConst next, JSValue* value);  /* 1 done, -1 thrown. */
    /* The value of a key, 0 without one. Not counted. */
    const JSValue* (*mapReal)(JSContext*, JSValueConst map, double key);
    const JSValue* (*mapAny)(JSContext*, JSValueConst map, const JSValue* key);
    int (*arrayNext)(JSContext*, JSValue* array, uint32_t* index, JSValue* value);  /* As following. */
    JSValue (*object)(JSContext*);
    JSValue (*array)(JSContext*, int count, JSValue*);  /* Takes the values. */
    JSValue (*lengthOf)(JSContext*, JSValueConst);
    int (*overflow)(JSContext*);  /* Throws; always 1. */
    double (*real[32])(double);
    double (*real2[3])(double, double);
} HnApi;

enum { HN_MAP_GET, HN_ARRAY_PUSH, HN_KNOWN };  /* Built-in functions that calls look for. */

struct HnUnit {
    const HnApi* api;
    JSContext* ctx;
    int* polls;            /* JSContext.interrupt_counter */
    const uint8_t* moved;  /* Set once a script replaces one of the built-in functions compiled code relies on. */
    const uint32_t* prototypes;  /* Counts changes to prototypes that decide where a new property goes. */
    const uintptr_t* stackLimit;
    HnFrame** frames;
    HnIc* ics;
    JSAtom* atoms;
    JSValue* constants;    /* Held by the functions they belong to. */
    void* known[HN_KNOWN];
    struct JSShape* arrays;  /* Of arrays without properties of their own. */
    JSValue maths[48];       /* Math and its functions, in the order of hn_watch_all. */
    uint32_t icCount;
    uint32_t rests, retired;  /* How often functions went back to the interpreter, and how many were given up. */
    JSValue result;        /* What a typed function returned when it does not fit its type. */
    int pending;           /* 1: thrown, 2: result holds a value. */
};

typedef JSValue (*HnEntry)(HnUnit*, JSContext*, JSValueConst self, JSValueConst thisValue, JSValueConst target,
                           int count, JSValueConst* arguments, int flags);

typedef struct HnFunction {
    HnEntry entry;
    uint64_t digest;  /* Of the instructions it was compiled from. */
    uint32_t atoms, atomCount;          /* In HnImage.atoms: where its instructions name them. */
    uint32_t constants, constantCount;  /* In HnImage.constants: which of its constants it uses. */
} HnFunction;

typedef struct HnModule {
    const char* name;
    uint32_t first, count;  /* In HnImage.functions, outer functions before inner ones. */
} HnModule;

typedef struct HnImage {
    uint32_t abi, sizeOfApi;
    const char* runtime;
    uint32_t moduleCount, functionCount, icCount, atomCount, constantCount;
    const HnModule* modules;
    const HnFunction* functions;
    const uint32_t* atoms;
    const uint32_t* constants;
} HnImage;

/* ---- The layout of the runtime. */

typedef struct HnVarRef { void* link[2]; uint8_t flags[8]; JSValue* pvalue; } HnVarRef;

typedef struct HnShape {
    void* link[2];
    uint8_t hashed;
    uint32_t hash, mask;
    int size, count, deleted;
    struct JSShape* next;
    JSObject* proto;
} HnShape;

typedef struct HnCode { void* link[2]; HnEntry native; HnUnit* unit; uint8_t* bytes; } HnCode;

typedef struct HnObjectView {
    void* link[2];
    uint8_t bits, more;
    uint16_t kind;
    struct JSShape* shape;
    JSValue* properties;
    void* weak;
    union {
        struct { union { uint32_t size; void* typed; } a; void* data; uint32_t count; } array;
        struct { HnCode* code; HnVarRef** variables; JSObject* home; } function;
        struct { JSContext* realm; void* function; } native;
        void* opaque;
    } u;
} HnObjectView;

enum { HN_EXTENSIBLE = 1 << 1, HN_FAST_ARRAY = 1 << 4 };
enum {
    HN_ARRAY = 2, HN_C_FUNCTION = 12, HN_FUNCTION = 13,
    HN_U8C = 22, HN_I8, HN_U8, HN_I16, HN_U16, HN_I32, HN_U32, HN_I64, HN_U64, HN_F16, HN_F32, HN_F64,
    HN_MAP = 36, HN_SET = 37
};

struct HnFrame {
    HnFrame* previous;  /* The runtime's own JSStackFrame starts here. */
    JSValue function;
    JSValue *arguments, *variables;
    HnVarRef** references;
    uint8_t* pc;
    uint16_t referenceCount, argumentCount;
    uint8_t strict, constructor;
    JSValue* top;
    void* owner;
    /* What only compiled code needs. */
    HnUnit* unit;
    HnCode* code;
    JSValueConst thisValue, target;
    int count;
    JSValueConst* given;
    HnRest rest;
    int thrown;
};
#endif
