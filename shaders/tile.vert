#version 440
// One textured quad per tile, two triangles from the vertex index. Per-tile
// data comes from a per-instance vertex buffer:
//   a_rect: quad in GL-style clip space (x0, y0, x1, y1)
//   a_uv.xy: the fraction of the texture holding content (edge tiles use
//            only part of it)
//   a_uv.z:  quarter turns clockwise the texture is shown at (0-3): the view's
//            rotation for slide and annotation tiles, 0 for overlays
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
    vec2 q = c[gl_VertexIndex];  // the corner on screen
    int r = int(a_uv.z + 0.5);
    // The texture corner shown there.
    vec2 p = r == 1 ? vec2(q.y, 1.0 - q.x) : r == 2 ? vec2(1.0 - q.x, 1.0 - q.y) : r == 3 ? vec2(1.0 - q.y, q.x) : q;
    v_uv = p * a_uv.xy;
    gl_Position = frame.corr * vec4(mix(a_rect.x, a_rect.z, q.x), mix(a_rect.y, a_rect.w, q.y), 0.0, 1.0);
}
