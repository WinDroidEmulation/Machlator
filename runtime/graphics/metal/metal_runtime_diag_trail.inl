// metal_runtime.cpp, part: Draw trail (MACHLATOR_DRAW_TRAIL=1, launcher's runtime switches, off by default).
// Included by metal_runtime.cpp inside its anonymous namespace, at this point of the file: one translation unit,
// so everything above in metal_runtime.cpp and its earlier parts is visible here.
//
// Names the draw a GPU hangs in when the forensic breadcrumbs (metal_runtime_diag_gpu.inl) make the hang go away. Those
// put barriers after passes and dispatches, flush compute writes and have every draw wait for its pipeline. Dead Island 2
// on an Adreno 825 with Turnip (2026-12-20) hung in five of five runs at higher settings without them and in none of three
// with them, and still hung with "syncdraw" (the GPU finishes a draw before it begins the next). The one run on
// Qualcomm's driver at the same settings did not hang.
//
// So the trail only adds one memory write of the command processor after each draw (top of pipe, no barrier, nothing
// between the passes), and the game runner adds syncdraw on Turnip, which then waits for the GPU to be idle before that
// write too (tu_CmdWriteBufferMarker2AMD -> tu6_emit_flushes): a number that arrived means that its draw is finished.
// Without syncdraw the command processor runs ahead of the shaders, and the draw named is too late.

std::string describe_draw_buffer(uint64_t base, uint64_t addr);

namespace trail {
constexpr uint32_t kSlots = 32768;   // marks kept, about ten frames
constexpr uint32_t kSubmits = 4096;  // command buffers kept

struct Rec {
    uint32_t seq = 0, cb = 0, pass = 0, sub = 0;
    uint32_t w = 0, h = 0;
    uint64_t frame = 0;
    char text[152] = "";
    uint64_t ib_base = 0, ib_off = 0, ib_count = 0, indirect = 0;
    uint32_t ib_bytes = 0;
    int64_t base_vertex = 0;
    uint32_t n_bufs = 0;
    struct Buf {
        uint8_t slot;
        uint64_t base, addr;
    } bufs[12]{};
};

bool g_on = false;  // set once, before the first draw
vk::VkAllocatedBuffer g_buf{};
std::atomic<uint32_t> g_seq{0}, g_pass{0}, g_cb{0};
std::mutex g_mtx;
std::vector<Rec>* g_recs = nullptr;  // guarded by g_mtx
struct Submit {
    uint32_t cb = 0;
    uint64_t seq = 0;
};
std::array<Submit, kSubmits> g_submits;  // guarded by g_mtx

void init() {
    const char* v = std::getenv("MACHLATOR_DRAW_TRAIL");
    if (!v || std::strcmp(v, "1") != 0) return;
    if (!g_vk->write_buffer_marker()) {
        MLR_LOGW(kTag, "Draw trail: not possible, the driver has no VK_AMD_buffer_marker");
        return;
    }
    if (!g_vk->create_buffer(kSlots * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, g_buf) ||
        !g_buf.mapped) {
        MLR_LOGW(kTag, "Draw trail: no buffer for it");
        g_buf = {};
        return;
    }
    std::memset(g_buf.mapped, 0, kSlots * 4);
    g_recs = new std::vector<Rec>(kSlots);
    const char* tu = std::getenv("TU_DEBUG");
    const bool sync = tu && std::strstr(tu, "syncdraw");
    g_on = true;
    MLR_LOGW(kTag, "Draw trail: on (MACHLATOR_DRAW_TRAIL), %u draws kept, %s", kSlots,
             sync ? "the GPU finishes each draw before the next (syncdraw): a lost GPU names its draw"
                  : "WITHOUT syncdraw: the draw a lost GPU names is only near the real one");
}

// A render pass begins in `cb` (its recording lock held).
void on_pass(MlrMTLRenderCommandEncoder* enc, MlrMTLCommandBuffer* cb) {
    if (!g_on) return;
    if (cb->trail_id == 0) cb->trail_id = g_cb.fetch_add(1, std::memory_order_relaxed) + 1;
    enc->trail_pass = g_pass.fetch_add(1, std::memory_order_relaxed) + 1;
}

// The command buffer has its submission number.
void on_commit(const MlrMTLCommandBuffer* cb) {
    if (!g_on || cb->trail_id == 0) return;
    std::lock_guard lock(g_mtx);
    g_submits[cb->trail_id % kSubmits] = {cb->trail_id, cb->submit_seq};
}

// The GPU writes the mark's number when it comes by. Under the recording lock of enc->rec, inside the pass.
void mark_locked(MlrMTLRenderCommandEncoder* enc, const char* kind, uint64_t count, uint64_t inst, uint64_t first,
                 int64_t base_vertex, const MlrMTLBuffer* ib, uint64_t ib_off, uint32_t ib_bytes, uint64_t indirect) {
    const MlrMTLRenderCommandEncoder* root = enc->parallel_child && enc->parallel_root ? enc->parallel_root : enc;
    if (!enc->rec || !enc->cmd_buf || enc->cmd_buf->trail_id == 0 || root->trail_pass == 0) return;
    Rec r;
    r.cb = enc->cmd_buf->trail_id;
    r.pass = root->trail_pass;
    r.sub = enc->rec == enc->cmd_buf ? 0 : enc->parallel_idx;  // drawn straight into the primary: in recording order
    r.w = root->pass_w;
    r.h = root->pass_h;
    r.frame = g_present_count.load(std::memory_order_relaxed);
    const MlrMTLRenderPipelineState* pso = enc->active_pso;
    std::snprintf(r.text, sizeof(r.text), "%s %s+%s count=%llu inst=%llu first=%llu baseVertex=%lld query=%s", kind,
                  pso ? trace_fn_tag(pso->vertex_fn).c_str() : "-", pso ? trace_fn_tag(pso->fragment_fn).c_str() : "-",
                  static_cast<unsigned long long>(count), static_cast<unsigned long long>(inst),
                  static_cast<unsigned long long>(first), static_cast<long long>(base_vertex),
                  enc->vis_active ? "counting" : "no");
    if (ib) {
        r.ib_base = ib->vk_buf.device_address;
        r.ib_off = ib_off;
        r.ib_count = count;
        r.ib_bytes = ib_bytes;
        r.base_vertex = base_vertex;
    }
    r.indirect = indirect;
    for (uint8_t i = 0; i < 32 && r.n_bufs < std::size(r.bufs); ++i) {
        if (enc->vs_args.buffers[i]) r.bufs[r.n_bufs++] = {i, enc->vs_buf_base[i], enc->vs_args.buffers[i]};
    }
    uint32_t seq = 0;
    do {
        seq = g_seq.fetch_add(1, std::memory_order_relaxed) + 1;
    } while (seq == 0);  // 0 = never written
    r.seq = seq;
    {
        std::lock_guard lock(g_mtx);
        (*g_recs)[seq % kSlots] = r;
    }
    g_vk->write_buffer_marker()(enc->rec->cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_buf.buffer,
                                static_cast<VkDeviceSize>(seq % kSlots) * 4, seq);
}

// Before a draw: the first one of an encoder gets a mark in front of it, which tells "the pass did not begin" from "its
// first draw did not end".
void before_draw_locked(MlrMTLRenderCommandEncoder* enc) {
    if (enc->trail_begun) return;
    enc->trail_begun = true;
    mark_locked(enc, "(before the first draw of the encoder)", 0, 0, 0, 0, nullptr, 0, 0, 0);
}

// The GPU is lost: where it stopped. Once a run, on the thread that found out.
void dump() {
    if (!g_on) return;
    static std::atomic<bool> s_done{false};
    if (s_done.exchange(true)) return;
    std::string suspect;
    {
        std::lock_guard lock(g_mtx);
        const auto* slots = static_cast<const uint32_t*>(g_buf.mapped);
        std::vector<draw_trail::Mark> all;
        all.reserve(kSlots);
        for (const Rec& r : *g_recs) {
            if (r.seq == 0) continue;
            const Submit& s = g_submits[r.cb % kSubmits];
            all.push_back({s.cb == r.cb ? s.seq : 0, r.pass, r.sub, r.seq,
                           __atomic_load_n(&slots[r.seq % kSlots], __ATOMIC_ACQUIRE) == r.seq});
        }
        const draw_trail::Stop stop = draw_trail::find_stop(all);
        if (stop.marks.empty()) {
            MLR_LOGE(kTag, "Draw trail: every draw submitted is finished (%zu marks): the GPU stopped outside render passes",
                     all.size());
            return;
        }
        MLR_LOGE(kTag, "Draw trail: the GPU stopped in command buffer #%llu: %zu of its %zu marks arrived%s",
                 static_cast<unsigned long long>(stop.marks.front().submit), stop.landed, stop.marks.size(),
                 stop.in_order() ? "" : " (NOT in order: the place below is uncertain)");
        const size_t from = stop.first_open > 6 ? stop.first_open - 6 : 0;
        const size_t to = std::min(stop.marks.size(), stop.first_open + 5);
        for (size_t i = from; i < to; ++i) {
            const Rec& r = (*g_recs)[stop.marks[i].seq % kSlots];
            MLR_LOGE(kTag, "  %s %zu: pass %u (%ux%u) sub %u frame %llu: %s",
                     i == stop.first_open ? "STOPPED IN " : stop.marks[i].landed ? "finished   " : "not reached", i + 1, r.pass,
                     r.w, r.h, r.sub, static_cast<unsigned long long>(r.frame), r.text);
            if (i + 1 != stop.first_open && i != stop.first_open) continue;  // the last finished one and the one it stopped in
            if (r.ib_bytes && !r.indirect) {
                MLR_LOGE(kTag, "      index buffer: %s",
                         describe_index_range(r.ib_base, r.ib_off, r.ib_count, r.ib_bytes, r.base_vertex).c_str());
            }
            if (r.indirect) {
                uint32_t a[5] = {};
                std::string label;
                const uint32_t words = r.ib_bytes ? 5 : 4;
                const bool ok = read_indirect_draw_args(r.indirect, words, a, &label);
                MLR_LOGE(kTag, "      indirect arguments at 0x%llx: %s%s %u %u %u %u %u",
                         static_cast<unsigned long long>(r.indirect), ok ? "" : "not readable ", label.c_str(), a[0], a[1], a[2],
                         a[3], a[4]);
            }
            for (uint32_t b = 0; b < r.n_bufs; ++b) {
                MLR_LOGE(kTag, "      vertex buffer(%u): %s", r.bufs[b].slot,
                         describe_draw_buffer(r.bufs[b].base, r.bufs[b].addr).c_str());
            }
        }
        suspect = (*g_recs)[stop.marks[stop.first_open].seq % kSlots].text;
    }
    // Its shaders into the dump folder; its pipeline first in the list the next start logs the driver's code of.
    for (const std::string& tok : breadcrumb_shader_tokens(suspect)) {
        for (const char* stage : {"vs:", "fs:"}) {
            const std::string tag = breadcrumb_stage_tag(tok, stage);
            if (!tag.empty()) dump_shader_by_tag(tag, "the draw the GPU stopped in (draw trail)");
        }
    }
    std::lock_guard tlock(g_trace_mtx);
    g_lost_suspect_trace = suspect + "\n" + g_lost_suspect_trace;
}
}  // namespace trail
