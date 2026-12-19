#pragma once

// eON (Virtual Programming's port layer) with its own 32-bit x86 to arm64 translator: where its code depends on the
// addresses it takes for granted, and how those places are moved. No Android or loader code here, so that a PC test can
// run it over a real game's files (tests/test_eon).
//
// A 32-bit pointer p of the Windows program is (1 << 46) | p in the process. Beside those 4 GiB lie, by the upper half
// of the address: 0x3FFC the translated code, 0x3FFD and 0x3FFE two tables with a byte for every address of the program,
// 0x3FFF the table of entry points; 0x4001 is the end. All are 4 GiB apart, so moving them together changes the upper
// half by one amount, and the base stays a single bit, as `orr x, x, #base` needs.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace machlator::engines::eon {

constexpr uint32_t kBuiltForBit = 46;                 // the base address eON is compiled with, 1 << 46
constexpr uint32_t kFirstUpper = 0x3FFC;              // of the translated code
constexpr uint32_t kTablesUpper = 0x3FFD;             // of the first of the three tables
constexpr uint32_t kEndUpper = 0x4001;                // the end of the program's 4 GiB
constexpr uint64_t kWindowBelow = uint64_t{4} << 32;  // the translated code and the tables, below the base
constexpr uint64_t kWindowSize = uint64_t{5} << 32;   // with the program's own 4 GiB

struct Move {
    uint32_t bit = kBuiltForBit;  // the new base is 1 << bit; 35 to 46

    uint64_t base() const { return uint64_t{1} << bit; }
    uint32_t less() const { return (uint32_t{1} << (kBuiltForBit - 32)) - (uint32_t{1} << (bit - 32)); }
    static bool ours(uint32_t upper) { return upper >= kFirstUpper && upper <= kEndUpper; }
    uint64_t address(uint64_t v) const {
        return ours(static_cast<uint32_t>(v >> 32)) ? v - (uint64_t{less()} << 32) : v;
    }
};

enum class Place { kNone, kOrBase, kUpperHalf, kEndOfRegion, kAboveBase };

// One arm64 instruction `w`, the one after it `next`: what it has to do with those addresses; `out` is its moved form.
inline Place move_instruction(uint32_t w, uint32_t next, const Move& m, uint32_t& out) {
    out = w;
    // ORR Xd, Xn, #(1 << 46); with Xn = XZR it is MOV Xd, #(1 << 46). One set bit: N = 1, imms = 0, immr = 64 - bit.
    if ((w & 0xFFFFFC00u) == (0xB2400000u | (64 - kBuiltForBit) << 16)) {
        out = (w & 0x3FFu) | 0xB2400000u | (64 - m.bit) << 16;
        return Place::kOrBase;
    }
    // LSR Xd, Xn, #46: "is it at the base or above?"
    if ((w & 0xFFFFFC00u) == (0xD340FC00u | kBuiltForBit << 16)) {
        out = (w & 0x3FFu) | 0xD340FC00u | m.bit << 16;
        return Place::kAboveBase;
    }
    // MOVZ / MOVK / MOVN Xd, #imm, LSL #32
    const uint32_t kind = w & 0xFFE00000u;
    if (kind != 0xD2C00000u && kind != 0xF2C00000u && kind != 0x92C00000u) return Place::kNone;
    const bool inverted = kind == 0x92C00000u;
    const uint32_t imm = (w >> 5) & 0xFFFFu;
    const uint32_t upper = inverted ? ~imm & 0xFFFFu : imm;
    if (!Move::ours(upper)) return Place::kNone;
    // MOVK of the same register, LSL #48, of something else than 0: a 64-bit number, not an address. Without one MOVN
    // leaves 0xFFFF there.
    const bool top_set = (next & 0xFFE0001Fu) == (0xF2E00000u | (w & 0x1Fu));
    const uint32_t top = top_set ? (next >> 5) & 0xFFFFu : inverted ? 0xFFFFu : 0;
    if (top != 0) return Place::kNone;
    const uint32_t moved = upper - m.less();
    out = kind | (w & 0x1Fu) | (inverted ? ~moved & 0xFFFFu : moved) << 5;
    return inverted ? Place::kEndOfRegion : Place::kUpperHalf;
}

struct ChunkStats {
    size_t pointers = 0, instructions = 0, code_bytes = 0;
};

constexpr uint8_t kCacheHeader[8] = {'K', 'G', 'C', 'C', 2, 0, 0, 0};  // the file's first 8 bytes: magic, version

// One block of the translated code's file (eonJitArm64.cache: the header above, then blocks of a 32-bit size and that
// many bytes). A block is a row of records, each a type byte and its fields; addresses of translated code are whole 64-bit
// pointers, and the code itself loads its own addresses with MOVZ / MOVK. Nothing is changed and false is returned when
// the block does not read as such a row: eON then refuses it by itself, as it would without us.
inline bool move_chunk(uint8_t* p, size_t size, const Move& m, ChunkStats& stats) {
    constexpr uint8_t kCode = 4;  // u64 address, u32 size, the code
    constexpr size_t kCodeHead = 13;
    constexpr uint8_t kRecordSize[11] = {10, 13, 21, 13, kCodeHead, 10, 9, 14, 13, 13, 9};
    constexpr uint8_t kPointerAt[11][2] = {{2, 0}, {5, 0}, {5, 13}, {1, 0}, {1, 0}, {1, 0},
                                           {0, 0}, {5, 0}, {5, 0},  {0, 0}, {0, 0}};
    const auto record_end = [&](size_t at) -> size_t {  // 0: not a record
        if (p[at] > 10 || kRecordSize[p[at]] > size - at) return 0;
        size_t end = at + kRecordSize[p[at]];
        if (p[at] == kCode) {
            uint32_t n;
            std::memcpy(&n, p + at + 9, sizeof(n));
            if (n > size - end) return 0;
            end += n;
        }
        return end;
    };
    for (size_t at = 0; at < size;) {
        at = record_end(at);
        if (at == 0) return false;
    }
    for (size_t at = 0; at < size;) {
        const uint8_t type = p[at];
        const size_t end = record_end(at);
        for (const uint8_t o : kPointerAt[type]) {
            if (o == 0) continue;
            uint64_t v;
            std::memcpy(&v, p + at + o, sizeof(v));
            const uint64_t moved = m.address(v);
            if (moved == v) continue;
            std::memcpy(p + at + o, &moved, sizeof(moved));
            ++stats.pointers;
        }
        if (type == kCode) {
            stats.code_bytes += end - at - kCodeHead;
            for (size_t i = at + kCodeHead; i + 4 <= end; i += 4) {
                uint32_t w, next = 0, out;
                std::memcpy(&w, p + i, sizeof(w));
                if (i + 8 <= end) std::memcpy(&next, p + i + 4, sizeof(next));
                if (move_instruction(w, next, m, out) == Place::kNone || out == w) continue;
                std::memcpy(p + i, &out, sizeof(out));
                ++stats.instructions;
            }
        }
        at = end;
    }
    return true;
}

// What eON reads of the file, as it reads it: the header, then for every block its size and its bytes, each with one
// read. Tells which bytes are a block.
class CacheReads {
public:
    // After read(fd, buf, wanted) = got: true when `buf` holds a whole block.
    bool is_block(int fd, const void* buf, size_t wanted, int64_t got) {
        // A block of 8 bytes cannot hold a record, so 8 bytes with this content are always the header.
        if (wanted == sizeof(kCacheHeader) && got == static_cast<int64_t>(wanted) &&
            std::memcmp(buf, kCacheHeader, sizeof(kCacheHeader)) == 0) {
            fd_ = fd;
            block_ = 0;
            return false;
        }
        if (fd != fd_) return false;
        if (got != static_cast<int64_t>(wanted)) {  // the end of the file, or an error
            fd_ = -1;
            return false;
        }
        if (block_ == 0) {
            if (wanted == sizeof(block_)) std::memcpy(&block_, buf, sizeof(block_));
            if (block_ == 0) fd_ = -1;  // not eON's way to read it
            return false;
        }
        const bool whole = wanted == block_;
        block_ = 0;
        return whole;
    }
    int fd() const { return fd_; }

private:
    int fd_ = -1;
    uint32_t block_ = 0;
};

}  // namespace machlator::engines::eon
