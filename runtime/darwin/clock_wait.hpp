#pragma once

// Busy waiting on a clock: when a thread that only asks for the time, over and over, should sleep a little instead.
// Free of Android and of system calls; tests/test_darwin/clock_wait_test.cpp runs it on the PC. Used by
// darwin_threads.cpp (the game's mach_absolute_time / clock_gettime).
//
// Games with a fixed time step wait for the next frame by reading the clock until it is time (FNA's and XNA's Game.Tick,
// many engines' frame limiters). On a Mac that costs little; on a phone it is one fast core at full load and heat.
// Found in Terraria (2026-12-19, log 024137): 81.5 % of the main thread's time in clock_gettime at 60 fps.
//
// Such a wait looks like this: reads from one call site, less than kDenseNs apart on average, for kFirstNs without a
// pause. Then each kSleepNs sleep needs kAgainNs of the same again, so a thread that goes back to work is not slept, and
// code that only measures itself often (a profiler around every small step) loses little. Waits shorter than kFirstNs
// keep their full precision.

#include <cstdint>

namespace machlator::darwin {

struct ClockWait {
    static constexpr uint64_t kGapNs = 20'000;      // a longer pause between two reads: the thread did something else
    static constexpr uint64_t kDenseNs = 1'000;     // average time between two reads of a wait
    static constexpr uint64_t kFirstNs = 1'000'000;
    static constexpr uint64_t kAgainNs = 10'000;
    static constexpr long kSleepNs = 50'000;

    uint64_t last = 0;       // the previous read, or the end of the sleep after it
    uint64_t start = 0;      // the window looked at: its first read
    uint64_t reads = 0;      // ... and the reads after that one
    uint64_t need = kFirstNs;
    uintptr_t caller = 0;

    // One read at `now`. True: sleep kSleepNs, then call slept().
    bool read(uint64_t now, uintptr_t from) {
        if (from != caller || now - last > kGapNs) {
            caller = from;
            restart(now, kFirstNs);
            return false;
        }
        last = now;
        ++reads;
        const uint64_t busy = now - start;
        if (busy < need) return false;
        if (busy <= reads * kDenseNs) return true;
        restart(now, kFirstNs);
        return false;
    }
    void slept(uint64_t now) { restart(now, kAgainNs); }

private:
    void restart(uint64_t now, uint64_t n) {
        last = start = now;
        reads = 0;
        need = n;
    }
};

}  // namespace machlator::darwin
