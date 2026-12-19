// Where the instance variables of a game's class lie when its superclass is larger than the compiler took it for.
//
// The compiler lays a class out behind the superclass as it saw it: instance_start is that size. Variables declared in the
// superclass's own @implementation are not seen there, and a system class may be larger than in the SDK. So the code reads
// every offset from a word of __objc_ivar, and the ObjC runtime moves those words, and the size of an instance, when the
// class is loaded (objc4: reconcileInstanceVariables, moveIvars).
//
// Not done here before 2026-12-19: Unreal Engine's FMetalView (41 bytes) is a FCocoaTextView (49 bytes), so every window
// wrote 8 bytes past the end of its view, the last of them into whatever malloc had put behind it (RoboCop: a crash minutes
// later in a list that had nothing to do with it; found by MACHLATOR_HEAP_GUARD), and the two classes shared their variables.
//
// Nothing else is needed here, so tests/test_objc/objc_ivars_test.cpp runs it on a PC.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace machlator::objc {

// ivar_list_t, with `count` entries of `entsize` bytes after it, and its entry ivar_t.
struct RawObjcIvarList {
    uint32_t entsize;
    uint32_t count;
};
struct RawObjcIvar {
    uint64_t offset;  // int32_t* into __objc_ivar; 0 = an unnamed bit-field
    uint64_t name;
    uint64_t type;
    uint32_t alignment_log2;  // ~0 = a word's
    uint32_t size;
};

// Moves the variables in `ivars` (may be null) behind a superclass of `super_size` bytes. Returns by how many bytes: the
// instance grows by that much, 0 = the class lies right as it is.
inline uint32_t move_ivars(uint32_t instance_start, size_t super_size, const RawObjcIvarList* ivars) {
    if (super_size <= instance_start) return 0;
    const auto each = [ivars](auto&& fn) {
        if (!ivars || ivars->entsize < sizeof(RawObjcIvar)) return;
        const auto* p = reinterpret_cast<const uint8_t*>(ivars + 1);
        for (uint32_t i = 0; i < ivars->count; ++i, p += ivars->entsize) {
            const auto* v = reinterpret_cast<const RawObjcIvar*>(p);
            if (v->offset) fn(*v);
        }
    };
    uint32_t align = 1;
    each([&align](const RawObjcIvar& v) {
        align = std::max(align, v.alignment_log2 == ~0u ? 8u : 1u << std::min(v.alignment_log2, 12u));
    });
    const uint32_t by = (static_cast<uint32_t>(super_size) - instance_start + align - 1) & ~(align - 1);
    each([by](const RawObjcIvar& v) { *reinterpret_cast<int32_t*>(static_cast<uintptr_t>(v.offset)) += static_cast<int32_t>(by); });
    return by;
}

}  // namespace machlator::objc
