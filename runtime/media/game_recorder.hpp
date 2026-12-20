#pragma once

// The screen recorder's file: the phone's video encoder fed through a surface, the game's own sound encoded beside it, both
// written to an MP4. The frames are put into the surface by the Metal runtime (metal_runtime_recorder.inl), which also
// decides when a recording starts and ends; the sound is handed over by every output of the runtime (audio_shim.cpp,
// av_media.cpp) with tap_sound. Android only: elsewhere open() fails and nothing is tapped.

#include <atomic>
#include <cstdint>
#include <string>

struct ANativeWindow;

namespace machlator::media::recorder {

struct Format {
    std::string path;           // the MP4 to write
    uint32_t width = 0, height = 0;
    int turn = 0;               // degrees clockwise a player turns the picture by
    uint32_t fps = 60;          // expected; every frame carries its own time anyway
    uint32_t quality = 1;       // 0 small file, 1 good, 2 best
    bool hevc = false;
    bool microphone = false;    // the player's voice over the game's sound (the app holds RECORD_AUDIO)
};

// Starts the encoders. Returns the surface the frames go into (owned by the recorder, valid until close()), or null with the
// reason in *error. One recording at a time.
ANativeWindow* open(const Format& format, std::string* error);

// The frame shown at `shown_ns` was queued into the surface between `from_ns` and `to_ns` (CLOCK_MONOTONIC). The first
// one is the beginning of the file.
void frame_sent(int64_t from_ns, int64_t to_ns, int64_t shown_ns);

// "" while all is well; else why the recording cannot go on (an encoder or the storage failed).
std::string failure();
uint64_t bytes_written();
bool microphone_running();

// Ends the file: the encoders' last frames, the index. Blocks for as long as that takes (at most a few seconds). False with
// *error: there is no usable file (it has been removed).
bool close(std::string* error);

// --- sound, from any thread; costs one atomic load while nothing is recorded ---
extern std::atomic<bool> g_tapping;
// `frames` interleaved frames of `channels` the output `key` plays from now on. Never waits and never allocates.
void tap_sound_now(const void* key, const float* pcm, uint32_t frames, uint32_t channels, uint32_t rate);
inline void tap_sound(const void* key, const float* pcm, uint32_t frames, uint32_t channels, uint32_t rate) {
    if (g_tapping.load(std::memory_order_acquire)) tap_sound_now(key, pcm, frames, channels, rate);
}
void tap_sound_now(const void* key, const int16_t* pcm, uint32_t frames, uint32_t channels, uint32_t rate);
inline void tap_sound(const void* key, const int16_t* pcm, uint32_t frames, uint32_t channels, uint32_t rate) {
    if (g_tapping.load(std::memory_order_acquire)) tap_sound_now(key, pcm, frames, channels, rate);
}

}  // namespace machlator::media::recorder
