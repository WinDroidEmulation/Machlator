// The condition variable behind the game's pthread_cond_t (runtime/darwin/darwin_sync.cpp, CondVar): no signal is lost,
// deadlines hold on both clocks, short waits cost no system call, and a variable may be destroyed right after a
// broadcast. A lost signal shows as a hang: the watchdog ends the test.
//   g++ -std=c++20 -O2 -pthread tests/test_darwin/cond_var_test.cpp && ./a.out

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>

#include "../../runtime/darwin/darwin_sync.cpp"

namespace machlator {
void log_msg(LogLevel, const char*, const char*, ...) {}
}  // namespace machlator

using machlator::darwin::CondStats;
using machlator::darwin::CondVar;

static std::atomic<int> g_failed{0}, g_checks{0};
static std::atomic<const char*> g_part{"start"};
static std::atomic<int> g_parts{0};

static void part(const char* name) {
    g_part = name;
    ++g_parts;
}

#define CHECK(cond)                                                                             \
    do {                                                                                        \
        ++g_checks;                                                                             \
        if (!(cond)) {                                                                          \
            ++g_failed;                                                                         \
            std::printf("FAILED %s:%d (%s): %s\n", __FILE__, __LINE__, g_part.load(), #cond);   \
        }                                                                                       \
    } while (0)

static CondStats stats() { return machlator::darwin::sync_stats().cond; }
static double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
static void work_us(double us) {
    const double until = now_ms() + us / 1000.0;
    while (now_ms() < until) {
    }
}

struct Lock {
    pthread_mutex_t* m;
    explicit Lock(pthread_mutex_t* mutex) : m(mutex) { pthread_mutex_lock(m); }
    ~Lock() { pthread_mutex_unlock(m); }
};

// A producer hands over numbers one at a time and waits for each to be taken; `outside`: signals after the unlock.
static void ping_pong(int rounds, double pause_us, bool outside) {
    pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
    CondVar full, empty;
    int slot = 0;
    long sum = 0;
    std::thread consumer([&] {
        for (int i = 0; i < rounds; ++i) {
            pthread_mutex_lock(&m);
            while (slot == 0) CHECK(full.wait(&m, CLOCK_MONOTONIC, nullptr) == 0);
            sum += slot;
            slot = 0;
            if (!outside) empty.signal();
            pthread_mutex_unlock(&m);
            if (outside) empty.signal();
        }
    });
    for (int i = 1; i <= rounds; ++i) {
        if (pause_us > 0) work_us(pause_us);
        pthread_mutex_lock(&m);
        while (slot != 0) CHECK(empty.wait(&m, CLOCK_MONOTONIC, nullptr) == 0);
        slot = i;
        if (!outside) full.signal();
        pthread_mutex_unlock(&m);
        if (outside) full.signal();
    }
    consumer.join();
    CHECK(sum == static_cast<long>(rounds) * (rounds + 1) / 2);
}

// Many threads, one queue, signals for one and for all, timed and untimed waiters together.
static void crowd(int threads, int jobs) {
    pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
    CondVar cv;
    int todo = 0, done = 0;
    bool quit = false;
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) {
        pool.emplace_back([&, t] {
            Lock l(&m);
            for (;;) {
                while (todo == 0 && !quit) {
                    if (t % 3 == 0) {
                        timespec ts{};
                        const clockid_t clock = t % 2 ? CLOCK_REALTIME : CLOCK_MONOTONIC;
                        clock_gettime(clock, &ts);
                        ts.tv_sec += 60;  // never reached: a lost signal hangs
                        CHECK(cv.wait(&m, clock, &ts) == 0);
                    } else {
                        CHECK(cv.wait(&m, CLOCK_MONOTONIC, nullptr) == 0);
                    }
                }
                if (todo == 0) return;
                --todo;
                ++done;
            }
        });
    }
    for (int i = 0; i < jobs; ++i) {
        pthread_mutex_lock(&m);
        ++todo;
        if (i % 7 == 0) ++todo;
        pthread_mutex_unlock(&m);
        i % 7 == 0 ? cv.broadcast() : cv.signal();
        if (i % 50 == 0) work_us(120);
    }
    pthread_mutex_lock(&m);
    quit = true;
    cv.broadcast();
    pthread_mutex_unlock(&m);
    for (std::thread& t : pool) t.join();
    CHECK(todo == 0);
    CHECK(done == jobs + (jobs + 6) / 7);
}

static void deadlines() {
    pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
    CondVar cv;
    Lock l(&m);
    for (const clockid_t clock : {CLOCK_REALTIME, CLOCK_MONOTONIC}) {
        timespec ts{};
        clock_gettime(clock, &ts);
        ts.tv_nsec += 30'000'000;
        if (ts.tv_nsec >= 1'000'000'000) ts.tv_nsec -= 1'000'000'000, ++ts.tv_sec;
        const double from = now_ms();
        CHECK(cv.wait(&m, clock, &ts) == ETIMEDOUT);
        const double took = now_ms() - from;
        CHECK(took > 28.0 && took < 500.0);
        CHECK(cv.wait(&m, clock, &ts) == ETIMEDOUT);  // already past
        CHECK(pthread_mutex_trylock(&m) == EBUSY);    // and the mutex is ours again
    }
    timespec bad{1, 1'000'000'000};
    CHECK(cv.wait(&m, CLOCK_REALTIME, &bad) == EINVAL);
    CHECK(pthread_mutex_trylock(&m) == EBUSY);
}

// POSIX lets the variable go right after the broadcast, while its waiters are still on their way out.
static void destroyed_after_broadcast(int rounds) {
    for (int r = 0; r < rounds; ++r) {
        pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
        CondVar* cv = CondVar::take();
        bool go = false;
        int waiting = 0;
        std::vector<std::thread> pool;
        for (int t = 0; t < 4; ++t) {
            pool.emplace_back([&] {
                Lock l(&m);
                ++waiting;
                while (!go) cv->wait(&m, CLOCK_MONOTONIC, nullptr);
            });
        }
        for (;;) {
            Lock l(&m);
            if (waiting == 4) break;
        }
        pthread_mutex_lock(&m);
        go = true;
        cv->broadcast();
        pthread_mutex_unlock(&m);
        CondVar::give_back(cv);
        CondVar* next = CondVar::take();  // the same memory, in use again at once
        {
            Lock l(&m);
            timespec ts{};
            clock_gettime(CLOCK_MONOTONIC, &ts);
            ts.tv_nsec = ts.tv_nsec >= 999'000'000 ? (++ts.tv_sec, 0) : ts.tv_nsec + 1'000'000;
            const int got = next->wait(&m, CLOCK_MONOTONIC, &ts);
            CHECK(got == ETIMEDOUT || got == 0);
        }
        for (std::thread& t : pool) t.join();
        CondVar::give_back(next);
    }
}

int main() {
    std::thread([] {
        for (int seen = -1;;) {
            const int now = g_parts;
            if (now == seen) {
                std::printf("HANG in: %s\n", g_part.load());
                std::_Exit(2);
            }
            seen = now;
            std::this_thread::sleep_for(std::chrono::seconds(60));
        }
    }).detach();

    part("signal under the mutex");
    ping_pong(200'000, 0, false);
    part("signal after the unlock");
    ping_pong(200'000, 0, true);

    part("short waits stay awake");
    CondStats a = stats();
    ping_pong(20'000, 20, false);
    CondStats b = stats();
    std::printf("waits 20 us apart: %llu waits, %llu sleeps, %llu signals, %llu system calls\n",
                static_cast<unsigned long long>(b.waits - a.waits), static_cast<unsigned long long>(b.sleeps - a.sleeps),
                static_cast<unsigned long long>(b.signals - a.signals),
                static_cast<unsigned long long>(b.wake_calls - a.wake_calls));
    if (std::thread::hardware_concurrency() >= 4) CHECK((b.wake_calls - a.wake_calls) * 4 < b.signals - a.signals);

    part("long waits sleep");
    a = stats();
    ping_pong(300, 2000, false);
    b = stats();
    std::printf("waits 2 ms apart: %llu waits, %llu awake for a while, %llu sleeps\n",
                static_cast<unsigned long long>(b.waits - a.waits), static_cast<unsigned long long>(b.stayed - a.stayed),
                static_cast<unsigned long long>(b.sleeps - a.sleeps));
    CHECK((b.stayed - a.stayed) * 4 < b.waits - a.waits);

    part("a crowd");
    crowd(12, 60'000);
    part("deadlines");
    deadlines();
    part("destroyed after a broadcast");
    destroyed_after_broadcast(1500);

    std::printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "passed", g_checks.load(), g_failed.load());
    return g_failed != 0;
}
