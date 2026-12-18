#version 440
// Up to four fluorescence channels of one tile, each a one-channel texture
// (R8 or R16), combined as wsireader's wr_render_composite does: each
// sample x maps through its window to v = clamp((x - start) / (end - start),
// 0, 1) (or, when end <= start, 1 at or above end, else 0) and contributes
// v * color; contributions add, or take the maximum per component. Batches
// after the first are blended onto the first the same way (additive or max
// blending), and the 8-bit target saturates as the library's min(255, ...).
layout(location = 0) in vec2 v_uv;
layout(location = 1) flat in vec4 v_info;
layout(location = 2) flat in vec4 v_col0;
layout(location = 3) flat in vec4 v_col1;
layout(location = 4) flat in vec4 v_col2;
layout(location = 5) flat in vec4 v_col3;
layout(location = 6) flat in vec4 v_end;
layout(location = 0) out vec4 fragColor;
layout(binding = 1) uniform sampler2D t0;
layout(binding = 2) uniform sampler2D t1;
layout(binding = 3) uniform sampler2D t2;
layout(binding = 4) uniform sampler2D t3;

float windowed(float x, float s, float e) {
    return e > s ? clamp((x - s) / (e - s), 0.0, 1.0) : (x >= e ? 1.0 : 0.0);
}

void main() {
    bool useMax = v_info.y > 0.5;
    vec3 c0 = windowed(texture(t0, v_uv).r, v_col0.w, v_end.x) * v_col0.rgb;
    vec3 c1 = windowed(texture(t1, v_uv).r, v_col1.w, v_end.y) * v_col1.rgb;
    vec3 c2 = windowed(texture(t2, v_uv).r, v_col2.w, v_end.z) * v_col2.rgb;
    vec3 c3 = windowed(texture(t3, v_uv).r, v_col3.w, v_end.w) * v_col3.rgb;
    vec3 acc = useMax ? max(max(c0, c1), max(c2, c3)) : c0 + c1 + c2 + c3;
    fragColor = vec4(min(acc, vec3(1.0)), 1.0);
}
