#pragma once

// RenderLoom is built as static component libraries. The macros stay in place so
// a shared build can be selected without touching call sites.

#if defined(_WIN32) && defined(RENDERLOOM_SHARED)
    #if defined(RENDERLOOM_BUILDING)
        #define RENDERLOOM_API __declspec(dllexport)
    #else
        #define RENDERLOOM_API __declspec(dllimport)
    #endif
#elif defined(RENDERLOOM_SHARED)
    #define RENDERLOOM_API __attribute__((visibility("default")))
#else
    #define RENDERLOOM_API
#endif
