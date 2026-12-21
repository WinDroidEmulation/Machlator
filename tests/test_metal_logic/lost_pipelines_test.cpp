// lost_pipelines.hpp: which pipelines of the command buffer a GPU was lost in get their driver code logged.
#include <cstdio>
#include <string>
#include <vector>

#include "graphics/metal/lost_pipelines.hpp"

using machlator::gfx::metal::pick_lost_pipelines;

static int g_ok = 0, g_fail = 0;
static void check(bool ok, const char* what) {
    ok ? ++g_ok : ++g_fail;
    if (!ok) std::printf("FAIL: %s\n", what);
}

int main() {
    using V = std::vector<std::string>;
    const std::string t =
        "#8278 frame=1737: cs:54d71096635c cs:bf1ab57fc7dc cs:54d71096635c vs:e73787224cc9+- vs:fba828569eb0+- "
        "vs:fba828569eb0+fs:2bbbb82b917b vs:a9d9039998a2+fs:94df518a2055 vs:a9d9039998a2+fs:2bbbb82b917b "
        "vs:fba828569eb0+fs:94df518a2055 vs:7a76ad74786e+fs:37c539c09052(stub) blit:64";
    {
        V k;
        pick_lost_pipelines(t, 48, k);
        check(k == V{"vs:fba828569eb0+fs:2bbbb82b917b", "vs:a9d9039998a2+fs:94df518a2055", "cs:54d71096635c",
                     "cs:bf1ab57fc7dc", "vs:e73787224cc9+-"},
              "one pipeline for each pixel shader, then compute, then the vertex shaders not seen yet");
        // The next command buffer adds only what is new.
        pick_lost_pipelines("vs:a9d9039998a2+fs:94df518a2055 cs:111111111111", 48, k);
        check(k.size() == 6 && k.back() == "cs:111111111111", "a second command buffer adds what is new");
    }
    {
        V k;
        pick_lost_pipelines(t, 3, k);
        check(k.size() == 3 && k[2] == "cs:54d71096635c", "no more than asked for, pixel shaders first");
        pick_lost_pipelines(t, 3, k);
        check(k.size() == 3, "full: nothing is added");
    }
    {
        // The breadcrumbs' suspect: the unfinished draw, then its render pass as the report words it, then the rest.
        V k;
        pick_lost_pipelines("vs:ba28b3c0d24d+fs:0d2d93a33070 count=0 indirect", 48, k);
        pick_lost_pipelines("render pass: [rt id=0x100007b3 fmt=122 640x360] {d=17 v=54} vs:f61431ffd3d1+fs:56b81f77eabd "
                            "vs:ba28b3c0d24d+fs:0d2d93a33070", 48, k);
        pick_lost_pipelines(t, 48, k);
        check(k.size() == 7 && k[0] == "vs:ba28b3c0d24d+fs:0d2d93a33070" && k[1] == "vs:f61431ffd3d1+fs:56b81f77eabd",
              "the unfinished draw first, its pass next, each once");
    }
    {
        V k;
        pick_lost_pipelines("", 48, k);
        pick_lost_pipelines("#1 frame=2: (no shaders)", 48, k);
        pick_lost_pipelines("   ", 48, k);
        check(k.empty(), "nothing in a command buffer without shaders");
    }
    std::printf("lost_pipelines: %d ok, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
