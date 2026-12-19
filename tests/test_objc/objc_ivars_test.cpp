// objc_ivars.hpp: the variables of a class whose superclass is larger than the compiler took it for.
#include <cstdio>
#include <cstring>
#include <vector>

#include "runtime/objc/objc_ivars.hpp"

using namespace machlator::objc;

namespace {
int g_failed = 0, g_checks = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    std::printf("%s: %s\n", ok ? "ok" : "FAILED", what);
    if (!ok) ++g_failed;
}

struct Var {
    int32_t* offset;
    uint32_t alignment_log2;
    uint32_t size;
};
// As the list lies in __objc_const; `entsize` may be larger than the entry known here.
std::vector<uint64_t> list_of(const std::vector<Var>& vars, uint32_t entsize = sizeof(RawObjcIvar)) {
    std::vector<uint64_t> bytes((sizeof(RawObjcIvarList) + vars.size() * entsize + 7) / 8);
    auto* p = reinterpret_cast<uint8_t*>(bytes.data());
    const RawObjcIvarList head{entsize, static_cast<uint32_t>(vars.size())};
    std::memcpy(p, &head, sizeof(head));
    p += sizeof(head);
    for (const Var& v : vars) {
        const RawObjcIvar raw{reinterpret_cast<uintptr_t>(v.offset), 0, 0, v.alignment_log2, v.size};
        std::memcpy(p, &raw, sizeof(raw));
        p += entsize;
    }
    return bytes;
}
const RawObjcIvarList* as_list(const std::vector<uint64_t>& b) { return reinterpret_cast<const RawObjcIvarList*>(b.data()); }
}  // namespace

int main() {
    {   // Unreal Engine's FMetalView : FCocoaTextView (49 bytes), seen by the compiler as 40 bytes, with one BOOL of its own.
        int32_t flag = 40;
        const auto list = list_of({{&flag, 0, 1}});
        const uint32_t by = move_ivars(40, 49, as_list(list));
        check(by == 9 && flag == 49 && 41 + by == 50, "a BOOL goes right behind the superclass");
    }
    {
        int32_t pointer = 8, flag = 16;
        const auto list = list_of({{&pointer, 3, 8}, {&flag, 0, 1}});
        check(move_ivars(8, 49, as_list(list)) == 48 && pointer == 56 && flag == 64, "a pointer keeps its alignment, the rest goes with it");
    }
    {
        int32_t any = 8;
        const auto list = list_of({{&any, ~0u, 4}});
        check(move_ivars(8, 12, as_list(list)) == 8 && any == 16, "an alignment of ~0 is a word's");
    }
    {
        int32_t pointer = 16;
        const auto list = list_of({{&pointer, 3, 8}});
        check(move_ivars(16, 16, as_list(list)) == 0 && pointer == 16, "nothing moves behind a superclass of the expected size");
        check(move_ivars(16, 8, as_list(list)) == 0 && pointer == 16, "nor behind a smaller one");
    }
    {
        int32_t first = 8, second = 16;
        const auto list = list_of({{&first, 3, 8}, {nullptr, 0, 0}, {&second, 2, 4}}, sizeof(RawObjcIvar) + 8);
        check(move_ivars(8, 24, as_list(list)) == 16 && first == 24 && second == 32, "longer entries, and an unnamed bit-field is left alone");
    }
    check(move_ivars(8, 49, nullptr) == 41, "a class without variables only grows");
    std::printf("ivars: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
