// runtime/darwin/clock_wait.hpp: which clock reads count as busy waiting. Simulated time, no devices.
//   python tests/test_darwin/run_pure_logic_test.py
#include <cstdint>
#include <cstdio>

#include "../../runtime/darwin/clock_wait.hpp"

using machlator::darwin::ClockWait;

static int g_checks = 0, g_failed = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::fprintf(stderr, "FAIL: %s\n", what);
    }
}

struct Run {
    uint64_t sleeps = 0, slept_ns = 0, first_sleep = 0, end = 0;
};
// Reads every `step` ns from `t0` until `len` ns have passed; every `hiccup_every` ns one read comes `hiccup` ns late (an
// interrupt). A sleep takes `sleep_ns`.
static Run spin(ClockWait& w, uint64_t t0, uint64_t len, uint64_t step, uintptr_t from = 1, uint64_t hiccup_every = 0,
                uint64_t hiccup = 0, uint64_t sleep_ns = 100'000) {
    Run r;
    uint64_t next = t0 + hiccup_every;
    uint64_t t = t0;
    while (t < t0 + len) {
        if (w.read(t, from)) {
            if (!r.sleeps++) r.first_sleep = t - t0;
            t += sleep_ns;
            r.slept_ns += sleep_ns;
            w.slept(t);
        }
        t += step;
        if (hiccup_every && t >= next) {
            t += hiccup;
            next = t + hiccup_every;
        }
    }
    r.end = t;
    return r;
}

int main() {
    constexpr uint64_t kMs = 1'000'000, kT0 = 5'000'000'000;
    {
        ClockWait w;  // Terraria: ~8 ms of waiting in a 16.7 ms frame, a read every ~100 ns
        const Run r = spin(w, kT0, 8 * kMs, 100);
        check(r.sleeps > 0 && r.first_sleep >= ClockWait::kFirstNs && r.first_sleep < ClockWait::kFirstNs + 1000,
              "a wait sleeps after its first millisecond");
        check(r.slept_ns * 10 > 8 * kMs * 7, "most of an 8 ms wait is slept");
        check(r.end < kT0 + 8 * kMs + 101'000, "the wait ends at most one sleep late");
    }
    {
        ClockWait w;
        check(spin(w, kT0, 990'000, 100).sleeps == 0, "a wait under a millisecond never sleeps");
        check(spin(w, kT0 + 5 * kMs, 990'000, 100).sleeps == 0, "nor does the next one after a pause");
    }
    {
        ClockWait w;  // an interrupt of 5 us every 250 us does not hide the wait
        const Run r = spin(w, kT0, 8 * kMs, 100, 1, 250'000, 5'000);
        check(r.slept_ns * 2 > 8 * kMs, "interrupts do not hide a wait");
    }
    {
        ClockWait w;  // work that reads the clock every 2 us, or every 5 us
        check(spin(w, kT0, 50 * kMs, 2'000).sleeps == 0, "work that measures itself every 2 us is left alone");
        check(spin(w, kT0 + 100 * kMs, 50 * kMs, 5'000).sleeps == 0, "... every 5 us too");
    }
    {
        ClockWait w;  // a wait, then at once work with a read every 3 us from the same call site
        const Run a = spin(w, kT0, 5 * kMs, 100);
        const Run b = spin(w, a.end, 20 * kMs, 3'000);
        check(a.sleeps > 0 && b.sleeps == 0, "work right after a wait is not slept");
    }
    {
        ClockWait w;  // two call sites in turn: not one wait loop
        uint64_t sleeps = 0;
        for (uint64_t t = kT0; t < kT0 + 10 * kMs; t += 200) {
            sleeps += w.read(t, 1);
            sleeps += w.read(t + 100, 2);
        }
        check(sleeps == 0, "reads from changing call sites do not sleep");
    }
    std::printf("clock wait: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
