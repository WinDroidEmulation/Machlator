#pragma once

#include <mutex>
#if !defined(_WIN32)
#include <pthread.h>
#endif

namespace machlator::audio {

#if defined(_WIN32)
using PiMutex = std::mutex;  // the tests on a PC
#else
// The AAudio data callback runs on a real-time thread and shares its state with ordinary game threads (every position or
// volume of a voice set by the game). With a plain mutex a game thread that is preempted while holding it stalls the
// callback until the scheduler gets back to that thread (priority inversion: an audible dropout under CPU load). A
// priority-inheriting mutex lends the holder the callback's priority for that moment.
class PiMutex {
public:
    PiMutex() {
        pthread_mutexattr_t attr;
        pthread_mutexattr_init(&attr);
        pthread_mutexattr_setprotocol(&attr, PTHREAD_PRIO_INHERIT);
        pthread_mutex_init(&m_, &attr);
        pthread_mutexattr_destroy(&attr);
    }
    ~PiMutex() { pthread_mutex_destroy(&m_); }
    PiMutex(const PiMutex&) = delete;
    PiMutex& operator=(const PiMutex&) = delete;
    void lock() { pthread_mutex_lock(&m_); }
    void unlock() { pthread_mutex_unlock(&m_); }

private:
    pthread_mutex_t m_;
};
#endif

}  // namespace machlator::audio
