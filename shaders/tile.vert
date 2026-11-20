#version 440
// One textured quad per tile, two triangles from the vertex index. Per-tile
// data comes from a per-instance vertex buffer:
//   a_rect: quad in GL-style clip space (x0, y0, x1, y1)
//   a_uv.xy: the fraction of the texture holding content (edge tiles use
//            only part of it)
// corr maps GL-style clip space to the backend's (QRhi::clipSpaceCorrMatrix).
layout(location = 0) in vec4 a_rect;
layout(location = 1) in vec4 a_uv;

layout(std140, binding = 0) uniform Frame {
    mat4 corr;
} frame;

layout(location = 0) out vec2 v_uv;

void main() {
    vec2 c[6] = vec2[6](vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0),
                        vec2(0.0, 1.0), vec2(1.0, 0.0), vec2(1.0, 1.0));
    vec2 p = c[gl_VertexIndex];
    v_uv = p * a_uv.xy;
    gl_Position = frame.corr * vec4(mix(a_rect.x, a_rect.z, p.x), mix(a_rect.y, a_rect.w, p.y), 0.0, 1.0);
}
