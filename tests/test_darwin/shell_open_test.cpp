// shell_open.hpp on the PC: which `sh -c` command lines are taken as "open an app", and how they are split.
#include <cstdio>

#include "../../runtime/darwin/shell_open.hpp"

using machlator::darwin::shell_open_command;
static int g_checks = 0, g_failed = 0;
static void check(const char* script, const std::vector<std::string>& want) {
    ++g_checks;
    if (shell_open_command(script) == want) return;
    ++g_failed;
    std::printf("FAILED: %s\n", script);
}
int main() {
    // The line of the log, word for word.
    check(R"(sleep 3.00; open /storage/emulated/0/Games/Assassin\'s\ Creed\ Shadows/Assassin\'s\ Creed\ Shadows.app)",
          {"open", "/storage/emulated/0/Games/Assassin's Creed Shadows/Assassin's Creed Shadows.app"});
    check(R"(open "/a b/C's.app")", {"open", "/a b/C's.app"});
    check(R"(sleep 1 && /usr/bin/open -n '/a b/C.app' --args -x "")", {"/usr/bin/open", "-n", "/a b/C.app", "--args", "-x", ""});
    check("open /a.app;", {"open", "/a.app"});
    check("sleep 3", {});
    check("", {});
    check("open", {});
    check("open /a.app; open /b.app", {});
    check("rm -rf /a; open /a.app", {});
    check("open $HOME/a.app", {});
    check(R"(open "$HOME/a.app")", {});
    check("open /a.app &", {});
    check("open /a.app > /dev/null", {});
    check("open '/a.app", {});
    check("open /a.app\\", {});
    std::printf("shell open: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
