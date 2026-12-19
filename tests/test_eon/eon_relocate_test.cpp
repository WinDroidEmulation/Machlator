// runtime/engines/eon/eon_relocate.hpp on this PC: every kind of place by hand, then (when the files of a real game are
// given) its whole program and its whole file of translated code. The files are only read.
//
//   eon_relocate_test [<arm64 slice of the program> <file offset of __text> <size of __text>] [<eonJitArm64.cache>]

#include "engines/eon/eon_relocate.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

using namespace machlator::engines::eon;

namespace {

int g_failed = 0, g_checked = 0;

void check(bool ok, const char* what) {
    ++g_checked;
    if (ok) return;
    ++g_failed;
    std::printf("FAILED: %s\n", what);
}

std::vector<uint8_t> file_bytes(const char* path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

Place moved(uint32_t w, uint32_t next, uint32_t bit, uint32_t& out) { return move_instruction(w, next, Move{bit}, out); }

void instructions() {
    uint32_t o;
    // The words of The Witcher's program, as the assembler writes them; the moved ones as llvm-mc writes them for 1 << 38.
    check(moved(0xB2520129, 0, 38, o) == Place::kOrBase && o == 0xB25A0129, "orr x9, x9, #0x400000000000 -> #0x4000000000");
    check(moved(0xB25203E9, 0, 38, o) == Place::kOrBase && o == 0xB25A03E9, "mov x9, #0x400000000000 written as orr");
    check(moved(0xD2C80009, 0, 38, o) == Place::kUpperHalf && o == 0xD2C00809, "mov x9, #0x400000000000 -> #0x4000000000");
    check(moved(0xD2C80028, 0, 38, o) == Place::kUpperHalf && o == 0xD2C00828, "mov x8, #0x400100000000 -> #0x4100000000");
    check(moved(0xF2C80009, 0, 38, o) == Place::kUpperHalf && o == 0xF2C00809, "movk x9, #0x4000, lsl #32");
    check(moved(0xD2C7FF80, 0, 38, o) == Place::kUpperHalf && o == 0xD2C00780, "mov x0, #0x3ffc00000000 -> #0x3c00000000");
    check(moved(0xF2C7FFE5, 0, 38, o) == Place::kUpperHalf && o == 0xF2C007E5, "movk x5, #0x3fff, lsl #32 -> #0x3f");
    check(moved(0x92D7FFE8, 0xF2E00008, 38, o) == Place::kEndOfRegion && o == 0x92DFF7E8, "mov x8, #0x4000ffffffff by movn + movk 0");
    check(moved(0x92D7FFE8, 0xF2E00009, 38, o) == Place::kNone && o == 0x92D7FFE8, "movn without its own movk 0 stays");
    check(moved(0xD36EFC08, 0, 38, o) == Place::kAboveBase && o == 0xD366FC08, "lsr x8, x0, #46 -> #38");
    check(moved(0xF2C80009, 0xF2E7FE09, 38, o) == Place::kNone, "movk of a 64-bit number stays");
    check(moved(0xF2C80009, 0xF2E7FE08, 38, o) == Place::kUpperHalf, "the next movk writes another register");
    check(moved(0xD2C80049, 0, 38, o) == Place::kNone, "0x4002 is past the region");
    check(moved(0xD2C7FF60, 0, 38, o) == Place::kNone, "0x3ffb is below the translated code");
    check(moved(0x52880009, 0, 38, o) == Place::kNone, "mov w9, #0x4000");
    check(moved(0xB2407C09, 0, 38, o) == Place::kNone, "orr of another mask");
    check(moved(0xB2520129, 0, 35, o) == Place::kOrBase && o == 0xB25D0129, "1 << 35");
    const Move m{38}, same{46};
    check(m.address(0x3FFC00001234) == 0x3C00001234 && m.address(0x400012345678) == 0x4012345678, "addresses move");
    check(m.address(0x100183244) == 0x100183244 && m.address(0x400200000000) == 0x400200000000, "others stay");
    check(m.address(m.address(0x3FFC00001234)) == 0x3C00001234, "a moved address stays where it is");
    check(same.less() == 0 && same.address(0x3FFC00001234) == 0x3FFC00001234, "the built-in place is no move");
}

template <class T>
void put(std::vector<uint8_t>& v, T x) {
    const auto* p = reinterpret_cast<const uint8_t*>(&x);
    v.insert(v.end(), p, p + sizeof(x));
}

void blocks() {
    std::vector<uint8_t> b, want;
    const auto both = [&](auto&& fill) {
        fill(b, uint64_t{0x3FFC00000000});
        fill(want, uint64_t{0x3C00000000});
    };
    both([](auto& v, uint64_t base) { v.push_back(0), v.push_back(2), put(v, base + 8); });
    both([](auto& v, uint64_t base) { v.push_back(1), put(v, 0x401000u), put(v, base + 0x10); });
    both([](auto& v, uint64_t base) { v.push_back(2), put(v, 0x401000u), put(v, base + 0x20), put(v, base + 0x30); });
    both([](auto& v, uint64_t base) { v.push_back(3), put(v, base + 0x40), put(v, 7u); });
    both([](auto& v, uint64_t base) {
        v.push_back(4), put(v, base + 0x50), put(v, 12u);
        put(v, 0x528F4381u), put(v, base == 0x3C00000000 ? 0xF2C00781u : 0xF2C7FF81u), put(v, 0xD61F0060u);
    });
    both([](auto& v, uint64_t base) { v.push_back(5), put(v, base + 0x60), v.push_back(1); });
    both([](auto& v, uint64_t) { v.push_back(6), put(v, 0x3FFCu), put(v, 0x3FFCu); });
    both([](auto& v, uint64_t base) { v.push_back(7), put(v, 0x401000u), put(v, base + 0x70), v.push_back(0); });
    both([](auto& v, uint64_t base) { v.push_back(8), put(v, 0x401000u), put(v, base + 0x80); });
    both([](auto& v, uint64_t) { v.push_back(9), put(v, 1u), put(v, 2u), put(v, 0x3FFCu); });
    both([](auto& v, uint64_t) { v.push_back(10), put(v, 1u), put(v, 0x4000u); });
    ChunkStats st;
    const std::vector<uint8_t> before = b;
    check(move_chunk(b.data(), b.size(), Move{38}, st) && b == want, "a block with every kind of record");
    check(st.pointers == 9 && st.instructions == 1 && st.code_bytes == 12, "what was counted");
    check(move_chunk(b.data(), b.size(), Move{38}, st) && b == want, "a block already moved stays as it is");
    for (size_t cut = 1; cut < before.size(); ++cut) {  // never past the end, and nothing half done
        std::vector<uint8_t> part(before.begin(), before.begin() + static_cast<long>(cut));
        const std::vector<uint8_t> copy = part;
        if (!move_chunk(part.data(), part.size(), Move{38}, st)) check(part == copy, "a cut block is left alone");
    }
    std::vector<uint8_t> unknown = before;
    unknown.push_back(11);
    const std::vector<uint8_t> copy = unknown;
    check(!move_chunk(unknown.data(), unknown.size(), Move{38}, st) && unknown == copy, "an unknown record: left alone");
}

void reads() {
    CacheReads r;
    const uint32_t size = 100;
    std::vector<uint8_t> block(size);
    check(!r.is_block(5, block.data(), size, size) && r.fd() == -1, "another file");
    check(!r.is_block(7, kCacheHeader, 8, 8) && r.fd() == 7, "the header");
    check(!r.is_block(7, &size, 4, 4) && !r.is_block(9, block.data(), size, size) && r.is_block(7, block.data(), size, size), "a block");
    check(!r.is_block(7, &size, 4, 4) && r.is_block(7, block.data(), size, size), "the next block");
    check(!r.is_block(7, &size, 4, 0) && r.fd() == -1, "the end of the file");
    check(!r.is_block(7, kCacheHeader, 8, 8) && !r.is_block(7, &size, 4, 4) && !r.is_block(7, block.data(), size, 50) && r.fd() == -1,
          "a cut file");
}

void program(const char* path, size_t text_at, size_t text_size) {
    std::vector<uint8_t> f = file_bytes(path);
    check(text_at + text_size <= f.size(), "the program's file");
    if (text_at + text_size > f.size()) return;
    auto* w = reinterpret_cast<uint32_t*>(f.data() + text_at);
    size_t n[5] = {};
    const size_t words = text_size / 4;
    const Move m{38};
    for (size_t i = 0; i < words; ++i) {
        uint32_t o;
        const Place p = move_instruction(w[i], i + 1 < words ? w[i + 1] : 0, m, o);
        ++n[static_cast<size_t>(p)];
        w[i] = o;
    }
    size_t left = 0;
    for (size_t i = 0; i < words; ++i) {
        uint32_t o;
        left += move_instruction(w[i], i + 1 < words ? w[i + 1] : 0, m, o) != Place::kNone;
    }
    std::printf("program: %zu pointer, %zu address, %zu end, %zu range places; left over %zu\n", n[1], n[2], n[3], n[4], left);
    check(n[1] > 100 && n[2] > 0 && left == 0, "every place of the program moved");
}

void cache(const char* path) {
    std::vector<uint8_t> f = file_bytes(path);
    check(f.size() > 8 && std::memcmp(f.data(), kCacheHeader, 8) == 0, "the translated code's file");
    ChunkStats st, again;
    size_t blocks = 0;
    for (size_t at = 8; at + 4 <= f.size();) {
        uint32_t n;
        std::memcpy(&n, f.data() + at, 4);
        at += 4;
        if (n > f.size() - at) break;
        check(move_chunk(f.data() + at, n, Move{38}, st), "a block of the file");
        check(move_chunk(f.data() + at, n, Move{38}, again), "the block once more");
        at += n;
        ++blocks;
    }
    std::printf("translated code: %zu blocks, %zu bytes of code, %zu addresses, %zu instructions\n", blocks, st.code_bytes,
                st.pointers, st.instructions);
    check(again.pointers == 0 && again.instructions == 0, "nothing is left to move");
    const char* out = std::getenv("EON_MOVED_CACHE");
    if (out) std::ofstream(out, std::ios::binary).write(reinterpret_cast<const char*>(f.data()), static_cast<std::streamsize>(f.size()));
}

}  // namespace

int main(int argc, char** argv) {
    instructions();
    blocks();
    reads();
    if (argc >= 4) program(argv[1], std::strtoull(argv[2], nullptr, 0), std::strtoull(argv[3], nullptr, 0));
    if (argc >= 5) cache(argv[4]);
    std::printf("%d checks, %d failed\n", g_checked, g_failed);
    return g_failed ? 1 : 0;
}
