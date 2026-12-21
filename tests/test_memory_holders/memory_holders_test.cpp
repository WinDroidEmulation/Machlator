// The search for what holds an object (runtime/game/memory_holders.hpp): objects of a made-up game in a queue, with tables
// of functions in front, as the runtime would find them in a real one.
#include "game/memory_holders.hpp"

#include <cstdlib>

using namespace machlator::holders;

namespace {

int g_checks = 0, g_failed = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) ++g_failed;
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
}

// The made-up game's file: "code" and two tables of functions, at 0x100000000 in it.
alignas(16) uint64_t g_game[64];
uint64_t game_address(uint64_t a) {
    const uint64_t lo = reinterpret_cast<uint64_t>(g_game);
    return a >= lo && a < lo + sizeof(g_game) ? 0x100000000ULL + (a - lo) : 0;
}

struct Texture {
    uint64_t filling[8];
};
struct Sample {  // 0x40 bytes of its own, then a small object with a table that holds the texture
    void* table;
    uint64_t filling[7];
    void* inner_table;
    Texture* texture;
};
struct QueueNode {
    QueueNode* next;
    Sample* sample;
};

}  // namespace

int main() {
    for (int i = 0; i < 8; ++i) g_game[16 + i] = g_game[32 + i] = reinterpret_cast<uint64_t>(&g_game[i]);  // into the "code"
    void* sample_table = &g_game[16];
    void* inner_table = &g_game[32];

    constexpr int kCount = 20;
    static QueueNode* head = nullptr;
    std::vector<uint64_t> roots;
    for (int i = 0; i < kCount; ++i) {
        auto* t = static_cast<Texture*>(std::calloc(1, sizeof(Texture)));
        auto* s = static_cast<Sample*>(std::calloc(1, sizeof(Sample)));
        s->table = sample_table;
        s->inner_table = inner_table;
        s->texture = t;
        auto* n = static_cast<QueueNode*>(std::calloc(1, sizeof(QueueNode)));
        n->next = head;
        n->sample = s;
        head = n;
        roots.push_back(veil(reinterpret_cast<uint64_t>(t)));
    }
    // A large reservation nobody has written to must not be read.
    void* reserved = ::mmap(nullptr, 64ULL << 30, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    check(reserved != MAP_FAILED, "64 GiB reserved");

    std::vector<std::string> lines;
    Options o;
    o.game_address = game_address;
    o.line = [&](const std::string& l) {
        lines.push_back(l);
        std::printf("     %s\n", l.c_str());
    };
    Search search(std::move(o));
    const uint64_t read = search.run(roots);
    std::printf("     %.1f MiB read\n", static_cast<double>(read) / (1 << 20));

    const auto has = [&](std::initializer_list<const char*> parts) {
        for (const std::string& l : lines) {
            bool all = true;
            for (const char* p : parts) all = all && l.find(p) != std::string::npos;
            if (all) return true;
        }
        return false;
    };
    check(has({"1.1: 20 of 20 objects, 20 pointers", "-0x8 0x100000100, -0x48 0x100000080"}),
          "the sample holds each texture, told by its two tables");
    check(has({"holds 1.1 (that pointer is 0x48 into it): 20 of 20 objects"}), "the queue's nodes hold the samples");
    check(has({"3."}), "a third level: the nodes hold one another");
    check(read > 0 && read < (512ULL << 20), "only memory in use was read");

    // Nothing holds it: said so, and the search's own lists are not taken for holders.
    lines.clear();
    Options alone;
    alone.game_address = game_address;
    alone.line = [&](const std::string& l) { lines.push_back(l); };
    auto* page = static_cast<uint64_t*>(::mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    page[0] = 1;
    const uint64_t lonely = veil(reinterpret_cast<uint64_t>(page) + 0x100);
    page = nullptr;
    Search(std::move(alone)).run({lonely});
    for (const std::string& l : lines) std::printf("     %s\n", l.c_str());
    check(lines.size() == 1 && lines[0].find("nothing points there") != std::string::npos, "an object nobody holds");

    uint64_t v = 0;
    check(!read_self(0x20000, &v, sizeof(v)), "an address that is not mapped is an error, not a fault");
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
