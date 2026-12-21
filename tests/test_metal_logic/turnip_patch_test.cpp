// turnip_patch.hpp: the bit is changed in a driver that looks as expected, and any other file is left byte for byte.
// With file names as arguments it also patches copies of real drivers in memory and prints what it found.

#include <cstdio>
#include <vector>

#include "../../runtime/graphics/vulkan/turnip_patch.hpp"

using namespace machlator::gfx::vk::turnip_patch;

namespace {

int g_pass = 0, g_fail = 0;
void check(bool ok, const char* what) {
    ok ? ++g_pass : ++g_fail;
    if (!ok) std::printf("FAIL %s\n", what);
}

constexpr uint32_t kNop = 0xD503201Fu;
constexpr size_t kCode = 0x200;

template <typename T>
void put(std::vector<unsigned char>& b, size_t at, T v) {
    memcpy(b.data() + at, &v, sizeof(v));
}

// An ELF64 with one data segment (which holds the same words and must not be touched) and one executable one.
std::vector<unsigned char> image(const std::vector<uint32_t>& code) {
    std::vector<unsigned char> b(kCode + code.size() * 8, 0);
    memcpy(b.data(), "\x7f" "ELF\x02\x01\x01", 7);
    put<uint64_t>(b, 32, 64);
    put<uint16_t>(b, 54, 56);
    put<uint16_t>(b, 56, 2);
    for (int i = 0; i < 2; ++i) {
        const size_t ph = 64 + i * 56;
        put<uint32_t>(b, ph, 1);
        put<uint32_t>(b, ph + 4, i == 0 ? 5u : 4u);  // R+X, R
        put<uint64_t>(b, ph + 8, kCode + i * code.size() * 4);
        put<uint64_t>(b, ph + 32, code.size() * 4);
        for (size_t k = 0; k < code.size(); ++k) put<uint32_t>(b, kCode + (i * code.size() + k) * 4, code[k]);
    }
    return b;
}

uint32_t word(const std::vector<unsigned char>& b, size_t k) { return get<uint32_t>(b.data(), kCode + k * 4); }

// mov w1, #0xa980 ... orr w13, w13, #0x1000000 (18 later) and mov w12, #0xa980 / nop / orr w10, w11, #0x1000000
std::vector<uint32_t> driver_code() {
    std::vector<uint32_t> c(80, kNop);
    c[3] = 0x52953001u;
    c[21] = 0x320801ADu;
    c[60] = 0x5295300Cu;
    c[62] = 0x3208016Au;
    c[45] = 0x320801ADu;  // the same bit in other code
    return c;
}

int real_driver(const char* path) {
    std::FILE* f = std::fopen(path, "rb");
    if (!f) return 1;
    std::vector<unsigned char> b;
    unsigned char part[65536];
    for (size_t n; (n = std::fread(part, 1, sizeof(part), f)) > 0;) b.insert(b.end(), part, part + n);
    std::fclose(f);
    for (Waves m : {Waves::kNoOverlap, Waves::kOneWave}) {
        std::vector<unsigned char> c = b;
        int seen = 0, changed = 0;
        const int n = apply(c.data(), c.size(), m, &seen);
        for (size_t k = 0; k + 4 <= b.size(); k += 4) {
            if (memcmp(&b[k], &c[k], 4) == 0) continue;
            ++changed;
            std::printf("  %zx: %08x -> %08x\n", k, get<uint32_t>(b.data(), k), get<uint32_t>(c.data(), k));
        }
        std::printf("%s mode %u: %d of %d places, %d words differ\n", path, static_cast<unsigned>(m), n, seen, changed);
        if (n != 3 || seen != 3 || changed != 3) return 1;
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1) {
        int bad = 0;
        for (int i = 1; i < argc; ++i) bad += real_driver(argv[i]);
        std::printf("%d of %d drivers are not as expected\n", bad, argc - 1);
        return bad ? 1 : 0;
    }
    int seen = 0;
    const auto whole = image(driver_code());
    {
        auto b = whole;
        check(apply(b.data(), b.size(), Waves::kNoOverlap, &seen) == 2 && seen == 2, "both places are found");
        check(word(b, 21) == 0x2A0D03EDu, "orr w13, w13, #bit24 becomes mov w13, w13");
        check(word(b, 62) == 0x2A0B03EAu, "orr w10, w11, #bit24 becomes mov w10, w11");
        check(word(b, 45) == 0x320801ADu, "the same bit elsewhere in the code stays");
        size_t differ = 0;
        for (size_t k = 0; k < b.size() / 4; ++k) differ += memcmp(&b[k * 4], &whole[k * 4], 4) != 0;
        check(differ == 2, "nothing else changes, the data segment included");
        auto again = b;
        check(apply(again.data(), again.size(), Waves::kNoOverlap, &seen) == 0 && again == b, "a patched file is left alone");
    }
    {
        auto b = whole;
        check(apply(b.data(), b.size(), Waves::kOneWave, &seen) == 2, "one wave: both places");
        check(word(b, 21) == 0x320001ADu && word(b, 62) == 0x3200016Au, "one wave: bit 0 in place of bit 24");
    }
    {
        auto b = whole;
        check(apply(b.data(), b.size(), Waves::kAsDriver, &seen) == 0 && b == whole, "off: the file as it is");
    }
    const auto untouched = [&](std::vector<uint32_t> code, const char* what) {
        const auto before = image(code);
        auto b = before;
        check(apply(b.data(), b.size(), Waves::kNoOverlap, &seen) == 0 && b == before, what);
    };
    {
        auto c = driver_code();
        c[62] = kNop;
        untouched(c, "one place without its bit: nothing is changed, the good place neither");
        c = driver_code();
        c[10] = 0x320801ADu;
        untouched(c, "two candidates after one number: nothing is changed");
        c = driver_code();
        c[21] = kNop;
        c[3 + kReach + 1] = 0x320801ADu;
        untouched(c, "a bit out of reach does not count");
        untouched(std::vector<uint32_t>(40, kNop), "another driver: nothing is changed");
    }
    {
        auto b = whole;
        b.resize(kCode + 40);
        const auto before = b;
        check(apply(b.data(), b.size(), Waves::kNoOverlap, &seen) == 0 && b == before, "a cut file is left alone");
        std::vector<unsigned char> small(10, 0);
        check(apply(small.data(), small.size(), Waves::kNoOverlap, &seen) == 0, "a file that is no ELF");
    }
    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
