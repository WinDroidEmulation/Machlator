// Which pipelines of a command buffer the GPU was lost in are worth their driver code in the next run's log.
// A lost device names addresses, not instructions: what the driver made of the shaders is needed to tell which of them
// could have formed such an address, and it can only be had by compiling them again (maybe_dump_driver_ir).
#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace machlator::gfx::metal {

// `trace`: the shaders of a command buffer as trace_cb collects them, "cs:<12 hex>", "vs:<12 hex>+fs:<12 hex>" and, for
// depth-only draws, "vs:<12 hex>+-", separated by spaces; other words are passed over. Added to `keys` until it holds
// `most`: one pipeline for each pixel shader first (its vertex shader comes with it), then the compute shaders, then
// the depth-only vertex shaders that are in none of the pipelines taken. Stand-ins ("(stub)") are left out.
inline void pick_lost_pipelines(std::string_view trace, size_t most, std::vector<std::string>& keys) {
    std::vector<std::string_view> words;
    for (size_t pos = 0; pos < trace.size();) {
        const size_t end = std::min(trace.find(' ', pos), trace.size());
        const std::string_view w = trace.substr(pos, end - pos);
        if (!w.empty() && w.find("(stub)") == std::string_view::npos) words.push_back(w);
        pos = end + 1;
    }
    const auto has = [&keys](std::string_view part) {
        return std::any_of(keys.begin(), keys.end(), [part](const std::string& k) { return k.find(part) != std::string::npos; });
    };
    const auto take = [&](std::string_view key, std::string_view part) {
        if (keys.size() < most && !has(part)) keys.emplace_back(key);
    };
    for (const std::string_view w : words) {
        const size_t fs = w.find("+fs:");
        if (w.starts_with("vs:") && fs != std::string_view::npos) take(w, w.substr(fs + 1));
    }
    for (const std::string_view w : words) {
        if (w.starts_with("cs:")) take(w, w);
    }
    for (const std::string_view w : words) {
        if (w.starts_with("vs:") && w.ends_with("+-")) take(w, w.substr(0, w.size() - 2));
    }
}

}  // namespace machlator::gfx::metal
