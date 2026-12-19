/* Minimal stand-in for AOSP's <cutils/native_handle.h> (not in the NDK): only the type Mesa's Vulkan headers name. */
#ifndef MLR_CUTILS_NATIVE_HANDLE_H
#define MLR_CUTILS_NATIVE_HANDLE_H
typedef struct native_handle {
    int version;
    int numFds;
    int numInts;
    int data[0];
} native_handle_t;
#endif
