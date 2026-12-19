#pragma once

// The one kind of shell command line done here: sh -c "sleep 3.00; open /path/Some\ Game.app", with which a Mac game
// starts itself (or another app) again after it has quit. Found in Assassin's Creed Shadows (log 20261219_024632, a
// setting that needs a restart). Free of Android; tests/test_darwin/shell_open_test.cpp runs it on the PC.

#include <string>
#include <utility>
#include <vector>

namespace machlator::darwin {

// Splits `script` into its commands and their words (backslash, '...' and "..." quoting). False: something a real
// shell is needed for (variables, pipes, redirections, globs, background jobs, an open quote).
inline bool shell_split(const std::string& script, std::vector<std::vector<std::string>>* out) {
    std::vector<std::string> cmd;
    std::string word;
    bool in_word = false;
    const auto end_word = [&] {
        if (in_word) cmd.push_back(std::move(word));
        word.clear();
        in_word = false;
    };
    const auto end_cmd = [&] {
        end_word();
        if (!cmd.empty()) out->push_back(std::move(cmd));
        cmd.clear();
    };
    const size_t n = script.size();
    for (size_t i = 0; i < n; ++i) {
        const char c = script[i];
        if (c == '\\') {
            if (++i >= n) return false;
            word += script[i];
            in_word = true;
        } else if (c == '\'') {
            const size_t e = script.find('\'', i + 1);
            if (e == std::string::npos) return false;
            word.append(script, i + 1, e - i - 1);
            in_word = true;
            i = e;
        } else if (c == '"') {
            in_word = true;
            for (++i; i < n && script[i] != '"'; ++i) {
                if (script[i] == '$' || script[i] == '`') return false;
                if (script[i] == '\\' && i + 1 < n && (script[i + 1] == '"' || script[i + 1] == '\\' || script[i + 1] == '$' || script[i + 1] == '`')) ++i;
                word += script[i];
            }
            if (i >= n) return false;
        } else if (c == ' ' || c == '\t') {
            end_word();
        } else if (c == ';' || c == '\n') {
            end_cmd();
        } else if (c == '&' && i + 1 < n && script[i + 1] == '&') {
            end_cmd();
            ++i;
        } else if (std::string("$`|&<>()*?[]{}#~!").find(c) != std::string::npos) {
            return false;
        } else {
            word += c;
            in_word = true;
        }
    }
    end_cmd();
    return true;
}

// The words of the one `open` of a script made of `sleep`s and that `open`; empty for any other script. The waiting
// itself is not needed: the launcher starts the app once this one has ended.
inline std::vector<std::string> shell_open_command(const std::string& script) {
    std::vector<std::vector<std::string>> cmds;
    if (!shell_split(script, &cmds)) return {};
    std::vector<std::string> open;
    for (std::vector<std::string>& c : cmds) {
        if (c[0] == "sleep" || c[0] == "/bin/sleep") continue;
        if ((c[0] != "open" && c[0] != "/usr/bin/open") || !open.empty() || c.size() < 2) return {};
        open = std::move(c);
    }
    return open;
}

}  // namespace machlator::darwin
