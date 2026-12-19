#pragma once

#include <cstddef>
#include <cstdint>

namespace machlator::darwin {

// free and realloc for the game. macOS keeps the pages of a freed large block mapped for a while (its large-allocation
// cache), so code that still reads the block reads memory. glibc unmaps a block it mapped (128 KiB and up) as soon as
// it is freed. Unity's Mono keeps its GC roots in malloc'd blocks, and Boehm pushes their ranges lazily onto its
// incremental mark stack: when Mono frees one in the middle of a cycle, the next mark step reads the unmapped range.
// DREDGE did, on its first Continue (a 256 KiB root; SIGSEGV in GC_mark_from of libmonobdwgc, 7 KiB into the range).
// With glibc, the range of such a block is mapped again, read-only and blank (nothing resident), and given back a
// minute later; other C libraries free as they do.
void free_keeping_readable(void* p);
void* realloc_keeping_readable(void* p, size_t size);

// For tests: the ranges kept now.
size_t freed_ranges_kept();

}  // namespace machlator::darwin

// In the run: frees (and moves or shrinks by realloc) of a block glibc had mapped, the ranges mapped again, and those
// that could not be (taken by someone else already).
extern "C" void darwin_freed_memory_stats(uint64_t* mapped_frees, uint64_t* kept, uint64_t* refused);
