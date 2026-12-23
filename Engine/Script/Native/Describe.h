/* What the tools and the script host ask of the patched quickjs.c. Only C types, no runtime internals. */
#ifndef HANIYA_NATIVE_DESCRIBE_H
#define HANIYA_NATIVE_DESCRIBE_H
#include <quickjs.h>

#ifdef __cplusplus
extern "C" {
#endif
struct HnImage;

enum { HN_NUMBER, HN_STRING, HN_CODE, HN_OTHER };
typedef struct HnConstantView { int kind; double number; int function; } HnConstantView;  /* function: in the same list. */
typedef struct HnVariableView { uint32_t name; int captured, reference; } HnVariableView;
enum { HN_FROM_LOCAL, HN_FROM_ARGUMENT, HN_FROM_OUTER, HN_FROM_MODULE, HN_FROM_IMPORT, HN_FROM_ELSEWHERE };
typedef struct HnOuterView { uint32_t name; int from, index; } HnOuterView;

typedef struct HnFunctionView {
    int parent;  /* -1: the module itself. */
    uint32_t name;
    const uint8_t* code;
    int size, arguments, variables, stack, references, outerCount, constantCount;
    int plain, strict;  /* plain: neither a generator nor asynchronous. */
    int line;
    uint64_t digest;
    HnVariableView* locals;  /* Arguments first, then variables. */
    HnOuterView* outer;
    HnConstantView* constants;
} HnFunctionView;

/* The functions of a compiled module or script, outer ones first. */
HnFunctionView* hnDescribe(JSContext*, JSValueConst compiled, int* count);
void hnForget(JSContext*, HnFunctionView*, int count);
/* Free with JS_FreeCString. */
const char* hnAtomText(JSContext*, uint32_t atom);

/* Gives the functions of a module their machine code. The number of functions, or -1 when the image was made from
   other code or by another runtime. */
int hnBind(JSContext*, JSValueConst compiled, const char* name, const struct HnImage*);
/* How often compiled functions handed over to the interpreter, and how many were given up. */
void hnCounts(JSRuntime*, uint32_t* rests, uint32_t* retired);
/* What the allocator of the runtime returned for memory of js_malloc, or null when it holds more than that. */
void* hnBlockOf(void* data, size_t size);
/* Reads a bigint without making others on the way. 0 when it is not within 0 and 2^64 - 1. */
int hnUnsigned64(JSValueConst bigint, uint64_t* out);
#ifdef __cplusplus
}
#endif
#endif
