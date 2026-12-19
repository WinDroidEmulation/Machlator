#version 450
// Metal indirect command buffers (metal_runtime_icb.inl): one execution of an ICB range. Vertex i copies command
// location + i of the ICB's records (written by the game's shaders, air_lower_builtins.cpp call_render_command, or
// reset by the CPU) into the Vulkan indirect command arrays the following vkCmdDraw*IndirectCount calls read:
//   out_draw  VkDrawIndirectCommand        for draws,
//   out_i16   VkDrawIndexedIndirectCommand for indexed draws with 16-bit indices,
//   out_i32   VkDrawIndexedIndirectCommand for indexed draws with 32-bit indices.
// Every array gets an entry for every command (all zero where the command is of another kind or empty), so the three
// draws keep the commands' order within their kind. An indexed command names its indices by address; Vulkan binds
// one index buffer per draw, so the CPU names one buffer per index size (base, size) and the command's first index is
// its offset there. A command whose indices lie elsewhere is left out and its address is kept in the header, from
// which the CPU takes that buffer for the next executions.
// Run as points with rasterization off, inside the game's render pass.
//
//   glslc --target-env=vulkan1.1 -O -mfmt=num icb_unpack.vert -o icb_unpack.spv.inc
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require

layout(buffer_reference, std430, buffer_reference_align = 4) buffer Words { uint w[]; };
layout(buffer_reference, std430, buffer_reference_align = 8) buffer Header {
    uint miss_n[2];      // left-out indexed commands since the CPU last looked: 16-bit, 32-bit
    uint pad[2];
    uint64_t miss_addr[2];  // the last one's index address
};

layout(push_constant) uniform Params {
    uint64_t records;   // the ICB's records, 32 bytes each
    uint64_t range;     // {location, length} in GPU memory, 0 = loc / len below
    uint64_t out_draw;
    uint64_t out_i16;
    uint64_t out_i32;
    uint64_t counts;    // uint: number of commands written
    uint64_t header;
    uint64_t base16;    // index buffer for 16-bit indices: device address and size (0 = none)
    uint64_t size16;
    uint64_t base32;
    uint64_t size32;
    uint max_cmds;      // the ICB's maxCommandCount
    uint loc;
    uint len;
    uint zero_tail;     // 1: entries [n, max_cmds) are written as zero (drawn without a count buffer)
} pc;

void put_draw(uint i, uint a, uint b, uint c, uint d) {
    Words o = Words(pc.out_draw + uint64_t(i) * 16u);
    o.w[0] = a;
    o.w[1] = b;
    o.w[2] = c;
    o.w[3] = d;
}
void put_indexed(uint64_t out_base, uint i, uint a, uint b, uint c, uint d, uint e) {
    Words o = Words(out_base + uint64_t(i) * 20u);
    o.w[0] = a;
    o.w[1] = b;
    o.w[2] = c;
    o.w[3] = d;
    o.w[4] = e;
}

void main() {
    const uint i = uint(gl_VertexIndex);
    uint loc = pc.loc, len = pc.len;
    if (pc.range != 0) {
        Words r = Words(pc.range);
        loc = r.w[0];
        len = r.w[1];
    }
    uint n = loc < pc.max_cmds ? min(len, pc.max_cmds - loc) : 0u;
    if (i == 0u) Words(pc.counts).w[0] = n;
    if (i >= pc.max_cmds) return;
    if (i >= n) {
        if (pc.zero_tail != 0u) {
            put_draw(i, 0u, 0u, 0u, 0u);
            put_indexed(pc.out_i16, i, 0u, 0u, 0u, 0u, 0u);
            put_indexed(pc.out_i32, i, 0u, 0u, 0u, 0u, 0u);
        }
        return;
    }
    Words rec = Words(pc.records + uint64_t(loc + i) * 32u);
    const uint kind = rec.w[0] & 0xFFu;
    const uint count = rec.w[1];
    const uint inst = count != 0u ? rec.w[2] : 0u;  // no vertices x many instances may hang Adreno (skip_empty_indirect)
    put_draw(i, kind == 1u ? count : 0u, kind == 1u ? inst : 0u, rec.w[3], rec.w[5]);
    uint fi = 0u, ok16 = 0u, ok32 = 0u;
    if (kind == 2u || kind == 3u) {
        const uint64_t addr = uint64_t(rec.w[6]) | (uint64_t(rec.w[7]) << 32);
        const uint64_t base = kind == 2u ? pc.base16 : pc.base32;
        const uint64_t size = kind == 2u ? pc.size16 : pc.size32;
        const uint esz = kind == 2u ? 2u : 4u;
        const uint64_t rel = addr - base;
        if (base != 0 && addr >= base && rel < size && (rel % esz) == 0 && rel / esz < 0xFFFFFFFFul) {
            fi = uint(rel / esz);
            if (kind == 2u) ok16 = 1u; else ok32 = 1u;
        } else if (count != 0u && inst != 0u) {
            Header h = Header(pc.header);
            atomicAdd(h.miss_n[kind - 2u], 1u);
            h.miss_addr[kind - 2u] = addr;
        }
    }
    put_indexed(pc.out_i16, i, ok16 != 0u ? count : 0u, ok16 != 0u ? inst : 0u, fi, rec.w[4], rec.w[5]);
    put_indexed(pc.out_i32, i, ok32 != 0u ? count : 0u, ok32 != 0u ? inst : 0u, fi, rec.w[4], rec.w[5]);
}
