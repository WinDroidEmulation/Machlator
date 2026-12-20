// recorder_time.hpp: the shown times of recorded frames and the mixed sound track.
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

#include "media/recorder_time.hpp"

using namespace machlator::media;

static int g_failed = 0, g_checks = 0;
#define CHECK(c)                                                  \
    do {                                                          \
        ++g_checks;                                               \
        if (!(c)) {                                               \
            ++g_failed;                                           \
            std::printf("FAIL line %d: %s\n", __LINE__, #c);      \
        }                                                         \
    } while (0)

static void times() {
    // 120 frames a second, handed over 2 to 14 ms late, stamped somewhere inside the hand-over, every seventh one lost.
    std::mt19937 rnd(7);
    auto in = [&](int64_t a, int64_t b) { return a + static_cast<int64_t>(rnd() % static_cast<uint32_t>(b - a)); };
    ShownTimes t;
    std::vector<int64_t> stamps, want;
    int64_t last_to = 0;
    for (int i = 0; i < 2000; ++i) {
        const int64_t shown = 1'000'000'000 + i * 8'333'333LL;
        const int64_t from = std::max(shown + in(2'000'000, 14'000'000), last_to + 2'100'000), to = from + in(50'000, 900'000);
        last_to = to;
        t.sent(from, to, shown);
        if (i % 7 == 3) continue;
        stamps.push_back(in(from, to) / 1000 * 1000);
        want.push_back(shown);
        if (stamps.size() == 5) {  // the encoder is a few frames behind
            int bad = 0;
            for (size_t k = 0; k < stamps.size(); ++k) bad += t.shown(stamps[k]) != want[k];
            CHECK(bad == 0);
            stamps.clear();
            want.clear();
        }
    }
    // A stamp nothing is known of stays as it is, and time never goes back.
    ShownTimes u;
    CHECK(u.shown(5'000'000'000) == 5'000'000'000);
    CHECK(u.shown(4'000'000'000) == 5'000'001'000);
    u.sent(6'000'000'000, 6'000'100'000, 5'990'000'000);
    CHECK(u.shown(6'000'050'000) == 5'990'000'000);
}

static constexpr double kPi = 3.14159265358979;

// Plays a 440 Hz tone at `rate` in blocks, `ppm` off the clock, with jittered callback times; returns the track.
static std::vector<float> play(uint32_t rate, uint32_t block, double ppm, double seconds, SoundTrack& track) {
    std::mt19937 rnd(3);
    SoundTrack::Voice v;
    std::vector<float> pcm(block * 2), out, part(4096 * 2);
    uint64_t n = 0;
    const double real = rate * (1.0 + ppm * 1e-6);
    while (static_cast<double>(n) / real < seconds) {
        const double at = static_cast<double>(n) / real + static_cast<double>(rnd() % 3000) * 1e-6;
        for (uint32_t f = 0; f < block; ++f, ++n) {
            pcm[f * 2] = pcm[f * 2 + 1] = 0.5f * static_cast<float>(std::sin(2 * kPi * 440.0 * static_cast<double>(n) / rate));
        }
        const int64_t now = static_cast<int64_t>(at * 1e9);
        track.add(v, now, pcm.data(), block, rate);
        for (uint32_t got; (got = track.take(part.data(), 4096, now - 250'000'000)) != 0;) {
            out.insert(out.end(), part.begin(), part.begin() + got * 2);
        }
    }
    return out;
}

// The largest difference from a sine of the same pitch over windows of 100 ms, the phase fitted.
static double worst_error(const std::vector<float>& x, size_t from) {
    double worst = 0.0;
    constexpr size_t kWin = 4800;
    for (size_t s = from; (s + kWin) * 2 < x.size(); s += kWin) {
        double a = 0, b = 0;
        for (size_t f = 0; f < kWin; ++f) {
            const double w = 2 * kPi * 440.0 * static_cast<double>(f) / SoundTrack::kRate;
            a += static_cast<double>(x[(s + f) * 2]) * std::sin(w);
            b += static_cast<double>(x[(s + f) * 2]) * std::cos(w);
        }
        a *= 2.0 / kWin;
        b *= 2.0 / kWin;
        for (size_t f = 0; f < kWin; ++f) {
            const double w = 2 * kPi * 440.0 * static_cast<double>(f) / SoundTrack::kRate;
            worst = std::max(worst, std::abs(static_cast<double>(x[(s + f) * 2]) - a * std::sin(w) - b * std::cos(w)));
        }
    }
    return worst;
}

static void sound() {
    for (uint32_t rate : {48000u, 44100u, 96000u, 24000u}) {
        SoundTrack track(0);
        const std::vector<float> x = play(rate, 480, 0.0, 5.0, track);
        CHECK(x.size() / 2 > 4.6 * 48000);
        const double e = worst_error(x, 4800);
        if (e > 0.01) std::printf("  rate %u: error %.4f\n", rate, e);
        CHECK(e < 0.01);  // no seam, no click
    }
    // A device clock 300 ppm off over ten minutes (180 ms): no jump, and at the end still beside the clock.
    {
        SoundTrack track(0);
        const std::vector<float> x = play(48000, 960, 300.0, 600.0, track);
        double jump = 0.0;
        for (size_t f = 9600; f + 1 < x.size() / 2; ++f) jump = std::max(jump, static_cast<double>(std::abs(x[f * 2 + 2] - x[f * 2])));
        CHECK(jump < 0.05);  // a 440 Hz tone of 0.5 moves by 0.029 a frame
    }
    // Two streams add up; a pause is silence and the stream comes back at the clock's place.
    {
        SoundTrack track(1'000'000'000);
        SoundTrack::Voice a, b;
        std::vector<float> one(480 * 2, 0.25f), out(48000 * 2);
        for (int i = 0; i < 20; ++i) {
            track.add(a, 1'000'000'000 + i * 10'000'000LL, one.data(), 480, 48000);
            track.add(b, 1'000'000'000 + i * 10'000'000LL, one.data(), 480, 48000);
        }
        for (int i = 60; i < 70; ++i) track.add(a, 1'000'000'000 + i * 10'000'000LL, one.data(), 480, 48000);
        const uint32_t n = track.take(out.data(), 48000, 2'000'000'000);
        CHECK(n == 48000);
        CHECK(std::abs(out[4800 * 2] - 0.5f) < 1e-4f);
        CHECK(out[20000 * 2] == 0.0f);
        CHECK(std::abs(out[31000 * 2] - 0.25f) < 1e-4f);
        CHECK(out[28700 * 2] == 0.0f);
        CHECK(track.take(out.data(), 48000, 2'000'000'000) == 0);
    }
    // What comes from before the beginning or too late is left out, loud sums are held at full scale.
    {
        SoundTrack track(0);
        SoundTrack::Voice a, b;
        std::vector<float> loud(4800 * 2, 0.9f), out(9600 * 2);
        track.add(a, -50'000'000, loud.data(), 4800, 48000);
        track.add(b, 0, loud.data(), 4800, 48000);
        CHECK(track.take(out.data(), 9600, 100'000'000) == 4800);
        float top = 0.0f;
        for (float s : out) top = std::max(top, std::abs(s));
        CHECK(top <= 1.0f && top > 0.99f);
        track.add(b, 0, loud.data(), 480, 48000);  // long taken
        CHECK(track.take(out.data(), 9600, 200'000'000) == 4800);
    }
}

int main() {
    times();
    sound();
    std::printf("recorder_time: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
