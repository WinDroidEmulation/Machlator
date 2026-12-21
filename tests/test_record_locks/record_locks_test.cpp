// fcntl F_GETLK / F_SETLK / F_SETLKW and the F_OFD_* ones with Darwin's numbers and structure (darwin_errno_fs.cpp), between
// two processes, and the question SQLite asks before it opens the shared memory of a database in WAL mode.
#include <errno.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>

#include "core/logger.hpp"
#include "darwin/darwin_abi.hpp"

namespace machlator {
void log_msg(LogLevel, const char*, const char*, ...) {}
bool log_first_time(const char*) { return true; }
LogLevel min_log_level() { return LogLevel::Info; }
void flush_log() {}
}  // namespace machlator

extern "C" int darwin_fcntl_arg(int fd, int cmd, intptr_t arg);
extern "C" int* darwin___error();

namespace {
struct Flock {  // as the game lays it out
    int64_t start, len;
    int32_t pid;
    int16_t type, whence;
};
constexpr int kGet = 7, kSet = 8, kSetWait = 9, kOfdSet = 90, kOfdGet = 92;
constexpr int16_t kRead = 1, kUnlock = 2, kWrite = 3;
int g_failed = 0, g_checks = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) ++g_failed;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    std::fflush(stdout);
}
int lock(int fd, int cmd, Flock& f) { return darwin_fcntl_arg(fd, cmd, reinterpret_cast<intptr_t>(&f)); }
}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    const int fd = ::open(argv[1], O_RDWR | O_CREAT, 0600);
    if (fd < 0) return 2;

    // SQLite's unixLockSharedMemory: the structure says "write lock", a free file must answer "no lock" (2). Anything else
    // is SQLITE_BUSY, and the open is tried again later.
    Flock q{128, 1, 0, kWrite, 0};
    check(lock(fd, kGet, q) == 0 && q.type == kUnlock, "F_GETLK on a free file answers F_UNLCK");
    check(q.start == 128 && q.len == 1 && q.whence == 0, "... and leaves the range as it was");
    Flock w{128, 1, 0, kWrite, 0};
    check(lock(fd, kSet, w) == 0, "F_SETLK takes a write lock");
    check(lock(fd, kGet, q = Flock{128, 1, 0, kWrite, 0}) == 0 && q.type == kUnlock, "a process does not see its own lock");

    int up[2], down[2];
    if (::pipe(up) || ::pipe(down)) return 2;
    const pid_t child = ::fork();
    if (child == 0) {  // another process
        int bad = 0;
        const int cfd = ::open(argv[1], O_RDWR);
        Flock c{0, 0, 0, kRead, 0};
        if (lock(cfd, kGet, c) != 0 || c.type != kWrite || c.start != 128 || c.len != 1 || c.pid != ::getppid()) bad |= 1;
        Flock s{128, 1, 0, kWrite, 0};
        if (lock(cfd, kSet, s) != -1) bad |= 2;
        if (*darwin___error() != 35) bad |= 4;
        Flock o{200, 1, 0, kWrite, 0};
        if (lock(cfd, kSet, o) != 0) bad |= 8;
        (void)!::write(up[1], "x", 1);
        Flock p{128, 1, 0, kWrite, 0};
        if (lock(cfd, kSetWait, p) != 0) bad |= 16;  // until the parent lets go
        char ch;
        (void)!::write(up[1], "y", 1);
        (void)!::read(down[0], &ch, 1);
        ::_exit(bad);
    }
    char ch = 0;
    (void)!::read(up[0], &ch, 1);
    Flock u{128, 1, 0, kUnlock, 0};
    check(lock(fd, kSet, u) == 0, "F_SETLK gives the lock back");
    (void)!::read(up[0], &ch, 1);
    check(ch == 'y', "F_SETLKW of the other process gets it then");
    check(lock(fd, kGet, q = Flock{128, 1, 0, kWrite, 0}) == 0 && q.type == kWrite && q.pid == child,
          "F_GETLK names the process that holds it");
    (void)!::write(down[1], "z", 1);
    int st = 0;
    ::waitpid(child, &st, 0);
    const int bad = WIFEXITED(st) ? WEXITSTATUS(st) : 255;
    check(!(bad & 1), "the other process sees type, range and pid of the lock");
    check(!(bad & 6), "its F_SETLK fails with Darwin's EAGAIN (35)");
    check(!(bad & 8), "another byte of the file is free");
    check(!(bad & 16), "F_SETLKW ended without an error");
    check(lock(fd, kGet, q = Flock{0, 0, 0, kWrite, 0}) == 0 && q.type == kUnlock, "its end gave its locks back");

    // Open file description locks: two opens of one process exclude each other.
    const int fd2 = ::open(argv[1], O_RDWR);
    Flock a{0, 10, 77, kWrite, 0};
    check(lock(fd, kOfdSet, a) == 0, "F_OFD_SETLK takes a lock (a pid in the structure does not matter)");
    Flock b{0, 10, 0, kWrite, 0};
    check(lock(fd2, kOfdSet, b) == -1, "a second open of the file does not get it");
    check(lock(fd2, kOfdGet, b) == 0 && b.type == kWrite, "F_OFD_GETLK says so");

    Flock wrong{0, 0, 0, 0, 0};
    check(lock(fd, kSet, wrong) == -1 && *darwin___error() == EINVAL, "an unknown lock type is EINVAL");
    check(lock(-1, kSet, w) == -1 && *darwin___error() == EBADF, "a closed descriptor is EBADF");
    std::printf("record locks: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
