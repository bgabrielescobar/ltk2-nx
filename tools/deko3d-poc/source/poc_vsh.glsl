#version 460
// Fullscreen triangle feeding every varying location the game's fragment shaders read
// (scripts/deko3d_shaders.py: colours 0-1, coordinates 2-9, flat registers 10-13, fog 14).
layout(location=0) out vec4 gx_color0;
layout(location=1) out vec4 gx_color1;
layout(location=2) out vec4 gx_tex0;
layout(location=3) out vec4 gx_tex1;
layout(location=4) out vec4 gx_tex2;
layout(location=5) out vec4 gx_tex3;
layout(location=6) out vec4 gx_tex4;
layout(location=7) out vec4 gx_tex5;
layout(location=8) out vec4 gx_tex6;
layout(location=9) out vec4 gx_tex7;
layout(location=10) flat out vec4 gx_register0;
layout(location=11) flat out vec4 gx_register1;
layout(location=12) flat out vec4 gx_register2;
layout(location=13) flat out vec4 gx_register3;
layout(location=14) flat out float gx_fog;

void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.5, 1.0);
    gx_color0 = vec4(p, 1.0 - p.x, 1.0);
    gx_color1 = vec4(1.0 - p.y, p.x, p.y, 1.0);
    vec4 t = vec4(p * 2.0, 1.0, 1.0);
    gx_tex0 = t; gx_tex1 = t; gx_tex2 = t; gx_tex3 = t; gx_tex4 = t; gx_tex5 = t; gx_tex6 = t; gx_tex7 = t;
    gx_register0 = vec4(0.5); gx_register1 = vec4(0.25); gx_register2 = vec4(0.75); gx_register3 = vec4(1.0);
    gx_fog = 0.0;
}
