#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// GLSL that Apple's compiler takes and Mesa's does not. A shader's output declared with a value,
//     out vec4 v[2] = vec4[2](vec4(0.0), vec4(0.0));
// is refused by Mesa ("cannot initialize vertex shader output"), and the game then draws nothing with that program. The
// value goes to the start of main() instead, which is when a global's value is given anyway. Used by gl_entry.cpp and
// tests/test_gl_frames; no OpenGL in here.
namespace machlator::gfx::gl {

namespace shader_source_detail {

struct Edit {
    size_t at = 0, length = 0;  // what goes
    std::string text;           // what comes instead
};

inline bool is_word(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// The source with comments and preprocessor lines as spaces (line ends stay), so that every position is the source's.
inline std::string code_only(std::string_view s) {
    std::string out(s);
    const auto blank = [&](size_t from, size_t to) {
        for (size_t i = from; i < to && i < out.size(); ++i) {
            if (out[i] != '\n') out[i] = ' ';
        }
    };
    bool line_start = true;
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            const size_t end = s.find("*/", i + 2);
            const size_t stop = end == std::string_view::npos ? s.size() : end + 2;
            blank(i, stop);
            i = stop;
            continue;
        }
        const bool comment = c == '/' && i + 1 < s.size() && s[i + 1] == '/';
        if (comment || (c == '#' && line_start)) {
            size_t end = i;
            while (end < s.size() && (s[end] != '\n' || (end > 0 && s[end - 1] == '\\'))) ++end;
            blank(i, end);
            i = end;
            continue;
        }
        if (c == '\n') line_start = true;
        else if (c != ' ' && c != '\t' && c != '\r') line_start = false;
        ++i;
    }
    return out;
}

// A statement outside every function, [from, to) without its ';': one that declares outputs with values adds the edits
// that take the values away and says in `assign` what main() has to do.
inline void read_declaration(const std::string& code, size_t from, size_t to, std::vector<Edit>& edits,
                             std::string& assign) {
    int depth = 0;
    bool output = false;
    size_t name_from = 0, name_to = 0;  // the last word outside brackets: before '=', the name that is declared
    size_t value_from = 0, equals = 0;
    const auto end_of_one = [&](size_t end) {
        if (value_from) {
            assign += code.substr(name_from, name_to - name_from) + " = " + code.substr(value_from, end - value_from) + "; ";
            edits.push_back({equals, end - equals, {}});
        }
        value_from = 0;
    };
    for (size_t i = from; i < to; ++i) {
        const char c = code[i];
        if (c == '(' || c == '[' || c == '{') {
            // A block ("out Name { ... }") has no values, and a function's "out" parameters are no outputs.
            if (c == '{' || (c == '(' && output && !value_from)) return;
            ++depth;
        } else if (c == ')' || c == ']') {
            --depth;
        } else if (depth == 0 && !value_from && is_word(c)) {
            name_from = i;
            while (i < to && is_word(code[i])) ++i;
            name_to = i--;
            if (code.compare(name_from, name_to - name_from, "out") == 0) output = true;
        } else if (depth == 0 && !value_from && c == '=') {
            if (!output) return;
            equals = i;
            value_from = i + 1;
        } else if (depth == 0 && c == ',' && output) {
            end_of_one(i);
        }
    }
    end_of_one(to);
}

}  // namespace shader_source_detail

// The source with the values of its outputs given in main(), or an empty string where nothing has to change.
inline std::string outputs_set_in_main(std::string_view source) {
    using namespace shader_source_detail;
    if (source.find("out") == std::string_view::npos) return {};
    const std::string code = code_only(source);
    std::vector<Edit> edits;
    std::vector<size_t> mains;  // just after main()'s '{'
    std::string defines;        // what each declaration left to do, as macros: one inside an #if that is off leaves none
    int braces = 0, parens = 0, count = 0;
    size_t start = 0;  // of the statement
    for (size_t i = 0; i < code.size(); ++i) {
        const char c = code[i];
        if (c == '(') ++parens;
        if (c == ')') --parens;
        if (c == '{') {
            if (braces++ == 0) {
                size_t w = start;
                while (w < i && !(code.compare(w, 4, "main") == 0 && (w == 0 || !is_word(code[w - 1])) &&
                                  !is_word(code[w + 4]))) ++w;
                if (w < i && code.find('=', start) >= i) mains.push_back(i + 1);
            }
            continue;
        }
        if (c == '}') {
            // Also the end of a block that a ';' or a name still follows: that rest declares no value.
            if (--braces == 0) start = i + 1;
            continue;
        }
        if (c != ';' || braces != 0 || parens != 0) continue;
        std::string assign;
        read_declaration(code, start, i, edits, assign);
        if (!assign.empty()) {
            for (char& ch : assign) {
                if (ch == '\n' || ch == '\r') ch = ' ';
            }
            const std::string n = std::to_string(count++);
            edits.push_back({i + 1, 0, "\n#define mlr_set_out_" + n + " " + assign + "\n"});
            defines += "\n#ifdef mlr_set_out_" + n + "\nmlr_set_out_" + n + "\n#endif\n";
        }
        start = i + 1;
    }
    if (count == 0 || mains.empty()) return {};  // without main() here the host's own message stands
    for (const size_t at : mains) edits.push_back({at, 0, defines});

    std::string out;
    out.reserve(source.size() + edits.size() * 64 + defines.size());
    size_t done = 0;
    for (const Edit& e : edits) {
        if (e.at < done) return {};  // a main() above a declaration: the host's own message stands here too
        out.append(source.substr(done, e.at - done));
        out += e.text;
        done = e.at + e.length;
    }
    out.append(source.substr(done));
    return out;
}

}  // namespace machlator::gfx::gl
