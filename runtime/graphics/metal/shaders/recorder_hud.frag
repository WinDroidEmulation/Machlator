#version 450
// The launcher's HUD over a recorded picture (metal_runtime_recorder.inl): the card comes ready drawn in the video's own
// size, upright, premultiplied; here it is only turned as the pre-rotated picture is and blended over it, pixel for pixel.
//   glslc --target-env=vulkan1.1 -O -mfmt=num recorder_hud.frag -o recorder_hud.frag.spv.inc
layout(std430, set = 0, binding = 0) readonly buffer Card {
    uint texel[];  // RGBA8, rows of pc.card.z
} card;

layout(push_constant) uniform Params {
    ivec4 target;  // x = quarter turns clockwise of the picture, yz = the image's size
    ivec4 card;    // the card in the upright picture: x, y, width, height
} pc;

layout(location = 0) out vec4 o_color;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    if (pc.target.x == 1) p = ivec2(p.y, pc.target.y - 1 - p.x);
    else if (pc.target.x == 2) p = pc.target.yz - 1 - p;
    else if (pc.target.x == 3) p = ivec2(pc.target.z - 1 - p.y, p.x);
    p -= pc.card.xy;
    if (any(lessThan(p, ivec2(0))) || any(greaterThanEqual(p, pc.card.zw))) {
        o_color = vec4(0.0);
        return;
    }
    o_color = unpackUnorm4x8(card.texel[p.y * pc.card.z + p.x]);
}
