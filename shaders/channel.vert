#version 440
// Fluorescence channels: one quad per tile position and batch of up to four
// channels (see channel.frag). The quad as in tile.vert; per-instance data
// adds the batch's display settings, passed through unchanged:
//   a_info.x: channels in the batch (1-4); a_info.y: 1 to combine them by
//             maximum, 0 to add them
//   a_col[i]: channel i's color (r, g, b, 0-1) and window start (w)
//   a_end:    the four windows' ends
// Start and end are in the texture's normalized units (stored value / 255
// for 8-bit channels, / 65535 for 16-bit).
layout(location = 0) in vec4 a_rect;
layout(location = 1) in vec4 a_uv;
layout(location = 2) in vec4 a_info;
layout(location = 3) in vec4 a_col0;
layout(location = 4) in vec4 a_col1;
layout(location = 5) in vec4 a_col2;
layout(location = 6) in vec4 a_col3;
layout(location = 7) in vec4 a_end;

layout(std140, binding = 0) uniform Frame {
    mat4 corr;
} frame;

layout(location = 0) out vec2 v_uv;
layout(location = 1) flat out vec4 v_info;
layout(location = 2) flat out vec4 v_col0;
layout(location = 3) flat out vec4 v_col1;
layout(location = 4) flat out vec4 v_col2;
layout(location = 5) flat out vec4 v_col3;
layout(location = 6) flat out vec4 v_end;

void main() {
    vec2 c[6] = vec2[6](vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0),
                        vec2(0.0, 1.0), vec2(1.0, 0.0), vec2(1.0, 1.0));
    vec2 q = c[gl_VertexIndex];
    int r = int(a_uv.z + 0.5);
    vec2 p = r == 1 ? vec2(q.y, 1.0 - q.x) : r == 2 ? vec2(1.0 - q.x, 1.0 - q.y) : r == 3 ? vec2(1.0 - q.y, q.x) : q;
    v_uv = p * a_uv.xy;
    v_info = a_info;
    v_col0 = a_col0;
    v_col1 = a_col1;
    v_col2 = a_col2;
    v_col3 = a_col3;
    v_end = a_end;
    gl_Position = frame.corr * vec4(mix(a_rect.x, a_rect.z, q.x), mix(a_rect.y, a_rect.w, q.y), 0.0, 1.0);
}
