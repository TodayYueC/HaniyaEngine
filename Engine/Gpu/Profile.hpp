#pragma once
// Profiling zones. With HANIYA_PROFILE (development builds only) they feed Tracy; otherwise they
// compile to nothing, so shipped players carry no profiler.
#if defined(HANIYA_PROFILE)
#include <tracy/Tracy.hpp>
#define HANIYA_ZONE(name) ZoneScopedN(name)
#define HANIYA_FRAME() FrameMark
#else
#define HANIYA_ZONE(name) ((void)0)
#define HANIYA_FRAME() ((void)0)
#endif
